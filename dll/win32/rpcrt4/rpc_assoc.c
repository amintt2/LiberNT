/*
 * Associations
 *
 * Copyright 2007 Robert Shearman (for CodeWeavers)
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301, USA
 *
 */

#include <stdarg.h>
#include <stdlib.h>
#include <assert.h>

#include "ntstatus.h"
#define WIN32_NO_STATUS
#include "windef.h"
#include "winbase.h"
#include "wine/winternl.h"

#include "rpc.h"
#include "rpcndr.h"

#include "wine/debug.h"

#include "rpc_binding.h"
#include "rpc_assoc.h"
#include "rpc_message.h"

WINE_DEFAULT_DEBUG_CHANNEL(rpc);

static CRITICAL_SECTION assoc_list_cs;
static CRITICAL_SECTION_DEBUG assoc_list_cs_debug =
{
    0, 0, &assoc_list_cs,
    { &assoc_list_cs_debug.ProcessLocksList, &assoc_list_cs_debug.ProcessLocksList },
      0, 0, { (DWORD_PTR)(__FILE__ ": assoc_list_cs") }
};
static CRITICAL_SECTION assoc_list_cs = { &assoc_list_cs_debug, -1, 0, 0, 0, 0 };

static struct list client_assoc_list = LIST_INIT(client_assoc_list);
static struct list server_assoc_list = LIST_INIT(server_assoc_list);

static LONG last_assoc_group_id;

#define LINGER_TIME 20000
#define LINGER_STACK_SIZE 0x10000
#define MAX_LINGERING_ASSOCS 16
#define MAX_FOREIGN_CONNECTIONS 4

static BOOL linger_thread_running; /* CS assoc_list_cs */
static unsigned int lingering_assocs; /* CS assoc_list_cs */

typedef struct _RpcContextHandle
{
    struct list entry;
    void *user_context;
    NDR_RUNDOWN rundown_routine;
    void *ctx_guard;
    UUID uuid;
    /* a call, not a thread, holds the lock: it may be answered by another thread */
    BOOL locked; /* CS RpcAssoc.cs */
    CONDITION_VARIABLE unlocked;
    unsigned int refs;
} RpcContextHandle;

static void RpcContextHandle_Destroy(RpcContextHandle *context_handle);

static RPC_STATUS RpcAssoc_Alloc(LPCSTR Protseq, LPCSTR NetworkAddr,
                                 LPCSTR Endpoint, LPCWSTR NetworkOptions,
                                 RpcAssoc **assoc_out)
{
    RpcAssoc *assoc;
    assoc = malloc(sizeof(*assoc));
    if (!assoc)
        return RPC_S_OUT_OF_RESOURCES;
    assoc->refs = 1;
    list_init(&assoc->free_connection_pool);
    list_init(&assoc->cancelled_connections);
    list_init(&assoc->context_handle_list);
    InitializeCriticalSectionEx(&assoc->cs, 0, RTL_CRITICAL_SECTION_FLAG_FORCE_DEBUG_INFO);
    assoc->cs.DebugInfo->Spare[0] = (DWORD_PTR)(__FILE__ ": RpcAssoc.cs");
    assoc->Protseq = strdup(Protseq);
    assoc->NetworkAddr = strdup(NetworkAddr);
    assoc->Endpoint = strdup(Endpoint);
    assoc->NetworkOptions = wcsdup(NetworkOptions);
    assoc->assoc_group_id = 0;
    assoc->connection_cnt = 0;
    assoc->can_linger = FALSE;
    assoc->linger_end = 0;
    UuidCreate(&assoc->http_uuid);
    list_init(&assoc->entry);
    *assoc_out = assoc;
    return RPC_S_OK;
}

static BOOL compare_networkoptions(LPCWSTR opts1, LPCWSTR opts2)
{
    if ((opts1 == NULL) && (opts2 == NULL))
        return TRUE;
    if ((opts1 == NULL) || (opts2 == NULL))
        return FALSE;
    return !wcscmp(opts1, opts2);
}

static BOOL is_thread_impersonating(void)
{
    RpcIdentity identity;

    RpcIdentity_Get(&identity);
    return !identity.known || identity.TokenType == TokenImpersonation;
}

/* The linger thread runs in this module until the last idle connection is closed */
static void keep_module_loaded(void)
{
    static LONG kept;
    HMODULE module;

    if (!InterlockedExchange(&kept, TRUE))
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                           (LPCWSTR)&kept, &module);
}

/* The association group belongs to one server process. It ends with the last connection, so a new server gets a new group. */
static void drop_closed_connections(RpcAssoc *assoc)
{
    RpcConnection *conn, *next;

    LIST_FOR_EACH_ENTRY_SAFE(conn, next, &assoc->free_connection_pool, RpcConnection, conn_pool_entry)
    {
        if (conn->ops->is_connected(conn))
            continue;
        list_remove(&conn->conn_pool_entry);
        RPCRT4_ReleaseConnection(conn);
    }
}

RPC_STATUS RPCRT4_GetAssociation(LPCSTR Protseq, LPCSTR NetworkAddr,
                                 LPCSTR Endpoint, LPCWSTR NetworkOptions,
                                 RpcAssoc **assoc_out)
{
    BOOL can_linger = !strcmp(Protseq, "ncalrpc") || !strcmp(Protseq, "ncacn_np");
    RpcAssoc *assoc;
    RPC_STATUS status;

    if (can_linger)
        keep_module_loaded();

    EnterCriticalSection(&assoc_list_cs);
    LIST_FOR_EACH_ENTRY(assoc, &client_assoc_list, RpcAssoc, entry)
    {
        if (!strcmp(Protseq, assoc->Protseq) &&
            !strcmp(NetworkAddr, assoc->NetworkAddr) &&
            !strcmp(Endpoint, assoc->Endpoint) &&
            compare_networkoptions(NetworkOptions, assoc->NetworkOptions))
        {
            if (!assoc->refs)
            {
                /* Its idle connections belong to the process, so this thread could not use them */
                if (is_thread_impersonating())
                    continue;
                lingering_assocs--;
                drop_closed_connections(assoc);
            }
            assoc->refs++;
            *assoc_out = assoc;
            LeaveCriticalSection(&assoc_list_cs);
            TRACE("using existing assoc %p\n", assoc);
            return RPC_S_OK;
        }
    }

    status = RpcAssoc_Alloc(Protseq, NetworkAddr, Endpoint, NetworkOptions, &assoc);
    if (status != RPC_S_OK)
    {
        LeaveCriticalSection(&assoc_list_cs);
        return status;
    }
    assoc->can_linger = can_linger;
    list_add_head(&client_assoc_list, &assoc->entry);
    *assoc_out = assoc;

    LeaveCriticalSection(&assoc_list_cs);

    TRACE("new assoc %p\n", assoc);

    return RPC_S_OK;
}

RPC_STATUS RpcServerAssoc_GetAssociation(LPCSTR Protseq, LPCSTR NetworkAddr,
                                         LPCSTR Endpoint, LPCWSTR NetworkOptions,
                                         ULONG assoc_gid,
                                         RpcAssoc **assoc_out)
{
    RpcAssoc *assoc;
    RPC_STATUS status;

    EnterCriticalSection(&assoc_list_cs);
    if (assoc_gid)
    {
        LIST_FOR_EACH_ENTRY(assoc, &server_assoc_list, RpcAssoc, entry)
        {
            /* FIXME: NetworkAddr shouldn't be NULL */
            if (assoc->assoc_group_id == assoc_gid &&
                !strcmp(Protseq, assoc->Protseq) &&
                (!NetworkAddr || !assoc->NetworkAddr || !strcmp(NetworkAddr, assoc->NetworkAddr)) &&
                !strcmp(Endpoint, assoc->Endpoint) &&
                ((!assoc->NetworkOptions == !NetworkOptions) &&
                 (!NetworkOptions || !wcscmp(NetworkOptions, assoc->NetworkOptions))))
            {
                assoc->refs++;
                *assoc_out = assoc;
                LeaveCriticalSection(&assoc_list_cs);
                TRACE("using existing assoc %p\n", assoc);
                return RPC_S_OK;
            }
        }
        *assoc_out = NULL;
        LeaveCriticalSection(&assoc_list_cs);
        return RPC_S_NO_CONTEXT_AVAILABLE;
    }

    status = RpcAssoc_Alloc(Protseq, NetworkAddr, Endpoint, NetworkOptions, &assoc);
    if (status != RPC_S_OK)
    {
        LeaveCriticalSection(&assoc_list_cs);
        return status;
    }
    assoc->assoc_group_id = InterlockedIncrement(&last_assoc_group_id);
    list_add_head(&server_assoc_list, &assoc->entry);
    *assoc_out = assoc;

    LeaveCriticalSection(&assoc_list_cs);

    TRACE("new assoc %p\n", assoc);

    return RPC_S_OK;
}

static void RpcAssoc_Destroy(RpcAssoc *assoc)
{
    RpcConnection *Connection, *cursor2;
    RpcContextHandle *context_handle, *context_handle_cursor;

    TRACE("destroying assoc %p\n", assoc);

    RPCRT4_AbandonCancelledCalls(assoc);
    LIST_FOR_EACH_ENTRY_SAFE(Connection, cursor2, &assoc->free_connection_pool, RpcConnection, conn_pool_entry)
    {
        list_remove(&Connection->conn_pool_entry);
        RPCRT4_ReleaseConnection(Connection);
    }

    LIST_FOR_EACH_ENTRY_SAFE(context_handle, context_handle_cursor, &assoc->context_handle_list, RpcContextHandle, entry)
        RpcContextHandle_Destroy(context_handle);

    free(assoc->NetworkOptions);
    free(assoc->Endpoint);
    free(assoc->NetworkAddr);
    free(assoc->Protseq);

    assoc->cs.DebugInfo->Spare[0] = 0;
    DeleteCriticalSection(&assoc->cs);

    free(assoc);
}

static HANDLE open_other_thread(void)
{
    HANDLE thread = NULL, next;

    while (!NtGetNextThread(GetCurrentProcess(), thread, SYNCHRONIZE | THREAD_QUERY_INFORMATION, 0, 0, &next))
    {
        if (thread)
            CloseHandle(thread);
        thread = next;
        if (GetThreadId(thread) != GetCurrentThreadId() && WaitForSingleObject(thread, 0) == WAIT_TIMEOUT)
            return thread;
    }
    if (thread)
        CloseHandle(thread);
    return NULL;
}

/* Returns the time until the next association expires, or 0 when none lingers any more */
static DWORD destroy_expired_assocs(void)
{
    struct list expired = LIST_INIT(expired);
    ULONGLONG now = GetTickCount64(), next = 0;
    RpcAssoc *assoc, *cursor;

    EnterCriticalSection(&assoc_list_cs);
    LIST_FOR_EACH_ENTRY_SAFE(assoc, cursor, &client_assoc_list, RpcAssoc, entry)
    {
        if (assoc->refs)
            continue;
        if (assoc->linger_end <= now)
        {
            list_remove(&assoc->entry);
            list_add_tail(&expired, &assoc->entry);
            lingering_assocs--;
        }
        else if (!next || assoc->linger_end < next)
            next = assoc->linger_end;
    }
    if (!next)
        linger_thread_running = FALSE;
    LeaveCriticalSection(&assoc_list_cs);

    LIST_FOR_EACH_ENTRY_SAFE(assoc, cursor, &expired, RpcAssoc, entry)
        RpcAssoc_Destroy(assoc);
    return next ? next - now : 0;
}

/* A process ends with its last thread. This one follows the others, starting with the one that created it, so it does
 * not keep the process and passes on the exit code of the last of them. */
static DWORD CALLBACK linger_thread_proc(void *arg)
{
    DWORD timeout, exit_code = 0;
    HANDLE other = arg;

    while ((timeout = destroy_expired_assocs()))
    {
        if (WaitForSingleObject(other, timeout) == WAIT_TIMEOUT)
            continue;
        GetExitCodeThread(other, &exit_code);
        CloseHandle(other);
        if (!(other = open_other_thread()))
            return exit_code;
    }
    CloseHandle(other);
    return 0;
}

static BOOL start_linger_thread(void)
{
    HANDLE thread, creator;

    if (linger_thread_running)
        return TRUE;
    if (!DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &creator,
                         SYNCHRONIZE | THREAD_QUERY_INFORMATION, FALSE, 0))
        return FALSE;
    thread = CreateThread(NULL, LINGER_STACK_SIZE, linger_thread_proc, creator, STACK_SIZE_PARAM_IS_A_RESERVATION, NULL);
    if (!thread)
    {
        CloseHandle(creator);
        return FALSE;
    }
    CloseHandle(thread);
    return linger_thread_running = TRUE;
}

/* Returns the association to destroy, which is another one when too many linger. CS assoc_list_cs */
static RpcAssoc *RpcAssoc_Linger(RpcAssoc *assoc)
{
    RpcAssoc *oldest = NULL, *cursor;

    if (!assoc->can_linger || list_empty(&assoc->free_connection_pool))
        return assoc;

    if (!start_linger_thread())
        return assoc;

    assoc->linger_end = GetTickCount64() + LINGER_TIME;
    if (++lingering_assocs <= MAX_LINGERING_ASSOCS)
        return NULL;

    LIST_FOR_EACH_ENTRY(cursor, &client_assoc_list, RpcAssoc, entry)
    {
        if (!cursor->refs && (!oldest || cursor->linger_end < oldest->linger_end))
            oldest = cursor;
    }
    lingering_assocs--;
    return oldest;
}

RpcAssoc *RpcAssoc_AddRef(RpcAssoc *assoc)
{
    EnterCriticalSection(&assoc_list_cs);
    assoc->refs++;
    LeaveCriticalSection(&assoc_list_cs);
    return assoc;
}

ULONG RpcAssoc_Release(RpcAssoc *assoc)
{
    RpcAssoc *unused = NULL;
    ULONG refs;

    EnterCriticalSection(&assoc_list_cs);
    refs = --assoc->refs;
    if (!refs)
        unused = RpcAssoc_Linger(assoc);
    if (unused)
        list_remove(&unused->entry);
    LeaveCriticalSection(&assoc_list_cs);

    if (unused)
        RpcAssoc_Destroy(unused);

    return refs;
}

#define ROUND_UP(value, alignment) (((value) + ((alignment) - 1)) & ~((alignment)-1))

static RPC_STATUS RpcAssoc_BindConnection(const RpcAssoc *assoc, RpcConnection *conn,
                                          const RPC_SYNTAX_IDENTIFIER *InterfaceId,
                                          const RPC_SYNTAX_IDENTIFIER *TransferSyntax)
{
    RpcPktHdr *hdr;
    RpcPktHdr *response_hdr;
    RPC_MESSAGE msg;
    RPC_STATUS status;
    unsigned char *auth_data = NULL;
    ULONG auth_length;

    TRACE("sending bind request to server\n");

    hdr = RPCRT4_BuildBindHeader(NDR_LOCAL_DATA_REPRESENTATION,
                                 RPC_MAX_PACKET_SIZE, RPC_MAX_PACKET_SIZE,
                                 assoc->assoc_group_id,
                                 InterfaceId, TransferSyntax);

    status = RPCRT4_Send(conn, hdr, NULL, 0);
    free(hdr);
    if (status != RPC_S_OK)
        return status;

    status = RPCRT4_ReceiveWithAuth(conn, &response_hdr, &msg, &auth_data, &auth_length);
    if (status != RPC_S_OK)
    {
        ERR("receive failed with error %ld\n", status);
        return status;
    }

    switch (response_hdr->common.ptype)
    {
    case PKT_BIND_ACK:
    {
        RpcAddressString *server_address = msg.Buffer;
        if ((msg.BufferLength >= FIELD_OFFSET(RpcAddressString, string[0])) ||
            (msg.BufferLength >= ROUND_UP(FIELD_OFFSET(RpcAddressString, string[server_address->length]), 4)))
        {
            unsigned short remaining = msg.BufferLength -
            ROUND_UP(FIELD_OFFSET(RpcAddressString, string[server_address->length]), 4);
            RpcResultList *results = (RpcResultList*)((ULONG_PTR)server_address +
                ROUND_UP(FIELD_OFFSET(RpcAddressString, string[server_address->length]), 4));
            if ((results->num_results == 1) &&
                (remaining >= FIELD_OFFSET(RpcResultList, results[results->num_results])))
            {
                switch (results->results[0].result)
                {
                case RESULT_ACCEPT:
                    /* respond to authorization request */
                    if (auth_length > sizeof(RpcAuthVerifier))
                        status = RPCRT4_ClientConnectionAuth(conn,
                                                             auth_data + sizeof(RpcAuthVerifier),
                                                             auth_length);
                    if (status == RPC_S_OK)
                    {
                        conn->assoc_group_id = response_hdr->bind_ack.assoc_gid;
                        conn->MaxTransmissionSize = response_hdr->bind_ack.max_tsize;
                        conn->ActiveInterface = *InterfaceId;
                    }
                    break;
                case RESULT_PROVIDER_REJECTION:
                    switch (results->results[0].reason)
                    {
                    case REASON_ABSTRACT_SYNTAX_NOT_SUPPORTED:
                        ERR("syntax %s, %d.%d not supported\n",
                            debugstr_guid(&InterfaceId->SyntaxGUID),
                            InterfaceId->SyntaxVersion.MajorVersion,
                            InterfaceId->SyntaxVersion.MinorVersion);
                        status = RPC_S_UNKNOWN_IF;
                        break;
                    case REASON_TRANSFER_SYNTAXES_NOT_SUPPORTED:
                        ERR("transfer syntax not supported\n");
                        status = RPC_S_SERVER_UNAVAILABLE;
                        break;
                    case REASON_NONE:
                    default:
                        status = RPC_S_CALL_FAILED_DNE;
                    }
                    break;
                case RESULT_USER_REJECTION:
                default:
                    ERR("rejection result %d\n", results->results[0].result);
                    status = RPC_S_CALL_FAILED_DNE;
                }
            }
            else
            {
                ERR("incorrect results size\n");
                status = RPC_S_CALL_FAILED_DNE;
            }
        }
        else
        {
            ERR("bind ack packet too small (%d)\n", msg.BufferLength);
            status = RPC_S_PROTOCOL_ERROR;
        }
        break;
    }
    case PKT_BIND_NACK:
        switch (response_hdr->bind_nack.reject_reason)
        {
        case REJECT_LOCAL_LIMIT_EXCEEDED:
        case REJECT_TEMPORARY_CONGESTION:
            ERR("server too busy\n");
            status = RPC_S_SERVER_TOO_BUSY;
            break;
        case REJECT_PROTOCOL_VERSION_NOT_SUPPORTED:
            ERR("protocol version not supported\n");
            status = RPC_S_PROTOCOL_ERROR;
            break;
        case REJECT_UNKNOWN_AUTHN_SERVICE:
            ERR("unknown authentication service\n");
            status = RPC_S_UNKNOWN_AUTHN_SERVICE;
            break;
        case REJECT_INVALID_CHECKSUM:
            ERR("invalid checksum\n");
            status = RPC_S_ACCESS_DENIED;
            break;
        default:
            ERR("rejected bind for reason %d\n", response_hdr->bind_nack.reject_reason);
            status = RPC_S_CALL_FAILED_DNE;
        }
        break;
    default:
        ERR("wrong packet type received %d\n", response_hdr->common.ptype);
        status = RPC_S_PROTOCOL_ERROR;
        break;
    }

    I_RpcFree(msg.Buffer);
    free(response_hdr);
    free(auth_data);
    return status;
}

static RpcConnection *RpcAssoc_GetIdleConnection(RpcAssoc *assoc,
                                                 const RPC_SYNTAX_IDENTIFIER *InterfaceId,
                                                 const RPC_SYNTAX_IDENTIFIER *TransferSyntax,
                                                 const RpcIdentity *identity, const RpcAuthInfo *AuthInfo,
                                                 const RpcQualityOfService *QOS)
{
    RpcConnection *Connection;
    EnterCriticalSection(&assoc->cs);
    /* try to find a compatible connection from the connection pool */
    LIST_FOR_EACH_ENTRY(Connection, &assoc->free_connection_pool, RpcConnection, conn_pool_entry)
    {
        if (!memcmp(&Connection->ActiveInterface, InterfaceId,
                    sizeof(RPC_SYNTAX_IDENTIFIER)) &&
            RpcIdentity_IsEqual(&Connection->identity, identity) &&
            RpcAuthInfo_IsEqual(Connection->AuthInfo, AuthInfo) &&
            RpcQualityOfService_IsEqual(Connection->QOS, QOS))
        {
            list_remove(&Connection->conn_pool_entry);
            LeaveCriticalSection(&assoc->cs);
            TRACE("got connection from pool %p\n", Connection);
            return Connection;
        }
    }

    LeaveCriticalSection(&assoc->cs);
    return NULL;
}

/* Each identity that is gone would leave its idle connections in the pool. Only called while a connection is in use. */
static void close_foreign_connection(RpcAssoc *assoc, const RpcIdentity *identity)
{
    RpcConnection *conn, *oldest = NULL;
    unsigned int count = 0;

    EnterCriticalSection(&assoc->cs);
    LIST_FOR_EACH_ENTRY(conn, &assoc->free_connection_pool, RpcConnection, conn_pool_entry)
    {
        if (RpcIdentity_IsEqual(&conn->identity, identity))
            continue;
        oldest = conn;
        count++;
    }
    if (count > MAX_FOREIGN_CONNECTIONS)
        list_remove(&oldest->conn_pool_entry);
    LeaveCriticalSection(&assoc->cs);

    if (count > MAX_FOREIGN_CONNECTIONS)
        RPCRT4_ReleaseConnection(oldest);
}

#ifdef __LIBERNT__
static BOOL is_expected_server(RpcConnection *connection, ULONG expected)
{
    ULONG pid;

    return connection->ops->inquire_server_pid &&
           connection->ops->inquire_server_pid(connection, &pid) == RPC_S_OK &&
           pid == expected;
}
#endif

RPC_STATUS RpcAssoc_GetClientConnection(RpcAssoc *assoc,
                                        const RPC_SYNTAX_IDENTIFIER *InterfaceId,
                                        const RPC_SYNTAX_IDENTIFIER *TransferSyntax, const RpcIdentity *identity,
                                        RpcAuthInfo *AuthInfo, RpcQualityOfService *QOS, LPCWSTR CookieAuth,
#ifdef __LIBERNT__
                                        ULONG ServerPid,
#endif
                                        RpcConnection **Connection, BOOL *from_cache)
{
    RpcConnection *NewConnection;
    RPC_STATUS status;
    BOOL first_connection;

    *Connection = RpcAssoc_GetIdleConnection(assoc, InterfaceId, TransferSyntax, identity, AuthInfo, QOS);
#ifdef __LIBERNT__
    /* The pool is shared with bindings that take any server */
    if (*Connection && ServerPid && !is_expected_server(*Connection, ServerPid)) {
        RPCRT4_ReleaseConnection(*Connection);
        *Connection = NULL;
    }
#endif
    if (*Connection) {
        TRACE("return idle connection %p for association %p\n", *Connection, assoc);
        if (from_cache) *from_cache = TRUE;
        return RPC_S_OK;
    }

    EnterCriticalSection(&assoc->cs);
    first_connection = !assoc->assoc_group_id;
    if (!first_connection)
        LeaveCriticalSection(&assoc->cs);

    /* create a new connection */
    status = RPCRT4_CreateConnection(&NewConnection, FALSE /* is this a server connection? */,
        assoc->Protseq, assoc->NetworkAddr,
        assoc->Endpoint, assoc->NetworkOptions,
        AuthInfo, QOS, CookieAuth);
    if (status != RPC_S_OK)
        goto done;

    NewConnection->assoc = assoc;
    RpcIdentity_Get(&NewConnection->identity);
    if (!NewConnection->identity.known || NewConnection->identity.TokenType == TokenImpersonation)
        assoc->can_linger = FALSE;
    status = RPCRT4_OpenClientConnection(NewConnection);
    if (status != RPC_S_OK)
    {
        RPCRT4_ReleaseConnection(NewConnection);
        goto done;
    }

#ifdef __LIBERNT__
    /* Anybody can create a pipe of this name, so look before the first byte is sent */
    if (ServerPid && !is_expected_server(NewConnection, ServerPid))
    {
        ERR("endpoint %s is not served by process %lu\n", debugstr_a(assoc->Endpoint), ServerPid);
        NewConnection->assoc = NULL; /* not counted yet */
        RPCRT4_ReleaseConnection(NewConnection);
        status = RPC_S_ACCESS_DENIED;
        goto done;
    }
#endif

    status = RpcAssoc_BindConnection(assoc, NewConnection, InterfaceId, TransferSyntax);
    if (status != RPC_S_OK)
    {
        RPCRT4_ReleaseConnection(NewConnection);
        goto done;
    }

    if (first_connection)
        assoc->assoc_group_id = NewConnection->assoc_group_id;
    InterlockedIncrement(&assoc->connection_cnt);
    close_foreign_connection(assoc, &NewConnection->identity);

    TRACE("return new connection %p for association %p\n", *Connection, assoc);
    *Connection = NewConnection;
    if (from_cache) *from_cache = FALSE;

done:
    if (first_connection)
        LeaveCriticalSection(&assoc->cs);
    return status;
}

void RpcAssoc_ReleaseIdleConnection(RpcAssoc *assoc, RpcConnection *Connection)
{
    assert(!Connection->server);
    Connection->async_state = NULL;
    EnterCriticalSection(&assoc->cs);
    if (!assoc->assoc_group_id) assoc->assoc_group_id = Connection->assoc_group_id;
    list_add_head(&assoc->free_connection_pool, &Connection->conn_pool_entry);
    LeaveCriticalSection(&assoc->cs);
}

void RpcAssoc_ConnectionReleased(RpcAssoc *assoc)
{
    if (InterlockedDecrement(&assoc->connection_cnt))
        return;

    TRACE("Last %p connection released\n", assoc);
    assoc->assoc_group_id = 0;
}

RPC_STATUS RpcServerAssoc_AllocateContextHandle(RpcAssoc *assoc, void *CtxGuard,
                                                NDR_SCONTEXT *SContext)
{
    RpcContextHandle *context_handle;

    context_handle = calloc(1, sizeof(*context_handle));
    if (!context_handle)
        return RPC_S_OUT_OF_MEMORY;

    context_handle->ctx_guard = CtxGuard;
    InitializeConditionVariable(&context_handle->unlocked);
    context_handle->refs = 1;

    /* lock here to mirror unmarshall, so we don't need to special-case the
     * freeing of a non-marshalled context handle */
    context_handle->locked = TRUE;

    EnterCriticalSection(&assoc->cs);
    list_add_tail(&assoc->context_handle_list, &context_handle->entry);
    LeaveCriticalSection(&assoc->cs);

    *SContext = (NDR_SCONTEXT)context_handle;
    return RPC_S_OK;
}

BOOL RpcContextHandle_IsGuardCorrect(NDR_SCONTEXT SContext, void *CtxGuard)
{
    RpcContextHandle *context_handle = (RpcContextHandle *)SContext;
    return context_handle->ctx_guard == CtxGuard;
}

RPC_STATUS RpcServerAssoc_FindContextHandle(RpcAssoc *assoc, const UUID *uuid,
                                            void *CtxGuard, BOOL lock, NDR_SCONTEXT *SContext, BOOL *locked)
{
    RpcContextHandle *context_handle;

    EnterCriticalSection(&assoc->cs);
    LIST_FOR_EACH_ENTRY(context_handle, &assoc->context_handle_list, RpcContextHandle, entry)
    {
        if (RpcContextHandle_IsGuardCorrect((NDR_SCONTEXT)context_handle, CtxGuard) &&
            !memcmp(&context_handle->uuid, uuid, sizeof(*uuid)))
        {
            *SContext = (NDR_SCONTEXT)context_handle;
            if (context_handle->refs++)
            {
                *locked = lock && !RPCRT4_IsThreadContextHandleLocked(*SContext);
                if (*locked)
                {
                    while (context_handle->locked)
                        SleepConditionVariableCS(&context_handle->unlocked, &assoc->cs, INFINITE);
                    context_handle->locked = TRUE;
                }
                LeaveCriticalSection(&assoc->cs);
                TRACE("found %p\n", context_handle);
                return RPC_S_OK;
            }
        }
    }
    LeaveCriticalSection(&assoc->cs);

    ERR("no context handle found for uuid %s, guard %p\n",
        debugstr_guid(uuid), CtxGuard);
    return ERROR_INVALID_HANDLE;
}

RPC_STATUS RpcServerAssoc_UpdateContextHandle(RpcAssoc *assoc,
                                              NDR_SCONTEXT SContext,
                                              void *CtxGuard,
                                              NDR_RUNDOWN rundown_routine)
{
    RpcContextHandle *context_handle = (RpcContextHandle *)SContext;
    RPC_STATUS status;

    if (!RpcContextHandle_IsGuardCorrect((NDR_SCONTEXT)context_handle, CtxGuard))
        return ERROR_INVALID_HANDLE;

    EnterCriticalSection(&assoc->cs);
    if (UuidIsNil(&context_handle->uuid, &status))
    {
        status = UuidCreate(&context_handle->uuid);
        if (status != RPC_S_OK)
        {
            LeaveCriticalSection(&assoc->cs);
            return status;
        }
        /* add a ref for the data being valid */
        context_handle->refs++;
        context_handle->rundown_routine = rundown_routine;
        TRACE("allocated uuid %s for context handle %p\n",
              debugstr_guid(&context_handle->uuid), context_handle);
    }
    LeaveCriticalSection(&assoc->cs);

    return RPC_S_OK;
}

void RpcContextHandle_GetUuid(NDR_SCONTEXT SContext, UUID *uuid)
{
    RpcContextHandle *context_handle = (RpcContextHandle *)SContext;
    *uuid = context_handle->uuid;
}

static void RpcContextHandle_Destroy(RpcContextHandle *context_handle)
{
    TRACE("freeing %p\n", context_handle);

    if (context_handle->user_context && context_handle->rundown_routine)
    {
        TRACE("calling rundown routine %p with user context %p\n",
              context_handle->rundown_routine, context_handle->user_context);
        context_handle->rundown_routine(context_handle->user_context);
    }

    free(context_handle);
}

unsigned int RpcServerAssoc_ReleaseContextHandle(RpcAssoc *assoc, NDR_SCONTEXT SContext, BOOL release_lock)
{
    RpcContextHandle *context_handle = (RpcContextHandle *)SContext;
    unsigned int refs;

    EnterCriticalSection(&assoc->cs);
    if (release_lock)
    {
        assert(context_handle->locked);
        context_handle->locked = FALSE;
        WakeConditionVariable(&context_handle->unlocked);
    }
    assert(context_handle->refs != 0);
    refs = --context_handle->refs;
    if (!refs)
        list_remove(&context_handle->entry);
    LeaveCriticalSection(&assoc->cs);

    if (!refs)
        RpcContextHandle_Destroy(context_handle);

    return refs;
}
