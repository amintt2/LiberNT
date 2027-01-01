/*
 * PROJECT:     LiberNT RPC runtime
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     Fast binding handles, notifications about clients and questions about the current call
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include "windef.h"
#include "winbase.h"
#include "winerror.h"
#include "winuser.h"
#include "rpc.h"
#include "rpcndr.h"
#include "rpcasync.h"
#include "rpcdcep.h"

#include "wine/debug.h"
#include "wine/list.h"

#include "rpc_binding.h"
#include "rpc_assoc.h"
#include "rpc_server.h"

WINE_DEFAULT_DEBUG_CHANNEL(rpc);

/* Server functions take the call of the current thread for a missing handle. */
static RPC_STATUS get_server_binding(RPC_BINDING_HANDLE handle, RpcBinding **binding)
{
    if (!handle && !(handle = I_RpcGetCurrentCallHandle()))
        return RPC_S_NO_CALL_ACTIVE;

    *binding = handle;
    return (*binding)->FromConn ? RPC_S_OK : RPC_S_WRONG_KIND_OF_BINDING;
}

static RPC_STATUS get_client_binding(RPC_BINDING_HANDLE handle, RpcBinding **binding)
{
    if (!(*binding = handle))
        return RPC_S_INVALID_BINDING;
    return (*binding)->server ? RPC_S_WRONG_KIND_OF_BINDING : RPC_S_OK;
}

static RPC_STATUS check_template(ULONG version, ULONG flags, ULONG protseq, const void *reserved,
                                 const RPC_BINDING_HANDLE_OPTIONS_V1 *options)
{
    if (version != 1 || (flags & ~RPC_BHT_OBJECT_UUID_VALID) || reserved)
        return RPC_S_INVALID_ARG;
    if (options && options->Version != 1)
        return RPC_S_INVALID_ARG;
    /* Fast binding handles are for local calls only. */
    return protseq == RPC_PROTSEQ_LRPC ? RPC_S_OK : RPC_S_CANNOT_SUPPORT;
}

static RPC_STATUS set_template_options(RPC_BINDING_HANDLE binding, ULONG flags, UUID *object,
                                       const RPC_BINDING_HANDLE_OPTIONS_V1 *options)
{
    RPC_STATUS status = RPC_S_OK;

    if (flags & RPC_BHT_OBJECT_UUID_VALID)
        status = RpcBindingSetObject(binding, object);
    if (!options || status)
        return status;

    status = RpcMgmtSetComTimeout(binding, options->ComTimeout);
    if (!status && options->CallTimeout)
        status = RpcBindingSetOption(binding, RPC_C_OPT_CALL_TIMEOUT, options->CallTimeout);
    if (!status && (options->Flags & RPC_BHO_NONCAUSAL))
        status = RpcBindingSetOption(binding, RPC_C_OPT_BINDING_NONCAUSAL, TRUE);
    if (!status && (options->Flags & RPC_BHO_DONTLINGER))
        status = RpcBindingSetOption(binding, RPC_C_OPT_DONT_LINGER, TRUE);
    return status;
}

/***********************************************************************
 *             RpcBindingCreateW (RPCRT4.@)
 */
RPC_STATUS WINAPI RpcBindingCreateW(RPC_BINDING_HANDLE_TEMPLATE_V1_W *template,
                                    RPC_BINDING_HANDLE_SECURITY_V1_W *security,
                                    RPC_BINDING_HANDLE_OPTIONS_V1 *options, RPC_BINDING_HANDLE *binding)
{
    WCHAR protseq[] = L"ncalrpc";
    RPC_STATUS status;
    RPC_WSTR string;

    TRACE("(%p, %p, %p, %p)\n", template, security, options, binding);

    if (!template || !binding || (security && security->Version != 1))
        return RPC_S_INVALID_ARG;
    if ((status = check_template(template->Version, template->Flags, template->ProtocolSequence,
                                 template->u1.Reserved, options)))
        return status;

    if ((status = RpcStringBindingComposeW(NULL, protseq, template->NetworkAddress, template->StringEndpoint, NULL,
                                           &string)))
        return status;
    status = RpcBindingFromStringBindingW(string, binding);
    RpcStringFreeW(&string);
    if (status)
        return status;
    ((RpcBinding *)*binding)->fast = TRUE;

    status = set_template_options(*binding, template->Flags, &template->ObjectUuid, options);
    if (!status && security && security->AuthnSvc != RPC_C_AUTHN_NONE)
        status = RpcBindingSetAuthInfoExW(*binding, security->ServerPrincName, security->AuthnLevel,
                                          security->AuthnSvc, security->AuthIdentity, RPC_C_AUTHZ_NONE,
                                          security->SecurityQos);
    if (status)
        RpcBindingFree(binding);
    return status;
}

/***********************************************************************
 *             RpcBindingCreateA (RPCRT4.@)
 */
RPC_STATUS WINAPI RpcBindingCreateA(RPC_BINDING_HANDLE_TEMPLATE_V1_A *template,
                                    RPC_BINDING_HANDLE_SECURITY_V1_A *security,
                                    RPC_BINDING_HANDLE_OPTIONS_V1 *options, RPC_BINDING_HANDLE *binding)
{
    unsigned char protseq[] = "ncalrpc";
    RPC_STATUS status;
    RPC_CSTR string;

    TRACE("(%p, %p, %p, %p)\n", template, security, options, binding);

    if (!template || !binding || (security && security->Version != 1))
        return RPC_S_INVALID_ARG;
    if ((status = check_template(template->Version, template->Flags, template->ProtocolSequence,
                                 template->u1.Reserved, options)))
        return status;

    if ((status = RpcStringBindingComposeA(NULL, protseq, template->NetworkAddress, template->StringEndpoint, NULL,
                                           &string)))
        return status;
    status = RpcBindingFromStringBindingA(string, binding);
    RpcStringFreeA(&string);
    if (status)
        return status;
    ((RpcBinding *)*binding)->fast = TRUE;

    status = set_template_options(*binding, template->Flags, &template->ObjectUuid, options);
    if (!status && security && security->AuthnSvc != RPC_C_AUTHN_NONE)
        status = RpcBindingSetAuthInfoExA(*binding, security->ServerPrincName, security->AuthnLevel,
                                          security->AuthnSvc, security->AuthIdentity, RPC_C_AUTHZ_NONE,
                                          security->SecurityQos);
    if (status)
        RpcBindingFree(binding);
    return status;
}

static RPC_STATUS complete_binding(RpcBinding *binding, RPC_IF_HANDLE if_spec)
{
    RPC_STATUS status;
    char *endpoint;

    if (binding->Assoc)
        return RPC_S_OK;
    if (!binding->Endpoint || !binding->Endpoint[0])
    {
        status = RpcEpResolveBinding(binding, if_spec);
        binding->endpoint_resolved = !status;
        return status;
    }

    /* RPCRT4_ResolveBinding frees the old endpoint first */
    if (!(endpoint = strdup(binding->Endpoint)))
        return RPC_S_OUT_OF_MEMORY;
    status = RPCRT4_ResolveBinding(binding, endpoint);
    free(endpoint);
    return status;
}

/***********************************************************************
 *             RpcBindingBind (RPCRT4.@)
 */
RPC_STATUS WINAPI RpcBindingBind(PRPC_ASYNC_STATE async, RPC_BINDING_HANDLE handle, RPC_IF_HANDLE if_spec)
{
    const RPC_CLIENT_INTERFACE *client_interface = if_spec;
    RpcConnection *connection;
    RpcBinding *binding;
    RPC_STATUS status;
    BOOL from_cache;

    TRACE("(%p, %p, %p)\n", async, handle, if_spec);

    if ((status = get_client_binding(handle, &binding)))
        return status;
    if (!binding->fast)
        return RPC_S_WRONG_KIND_OF_BINDING;
    if (!if_spec)
        return RPC_S_INVALID_ARG;
    if (async)
    {
        FIXME("Asynchronous binding is not implemented\n");
        return RPC_S_CANNOT_SUPPORT;
    }

    if ((status = complete_binding(binding, if_spec)))
        return status;

    /* The connection goes to the pool of the association, where the first call finds it. */
    binding->bound = TRUE;
    status = RPCRT4_OpenBinding(binding, &connection, &client_interface->TransferSyntax,
                                &client_interface->InterfaceId, &from_cache);
    if (status)
        binding->bound = FALSE;
    else
        RPCRT4_CloseBinding(binding, connection);
    return status;
}

/***********************************************************************
 *             RpcBindingUnbind (RPCRT4.@)
 */
RPC_STATUS WINAPI RpcBindingUnbind(RPC_BINDING_HANDLE handle)
{
    RpcBinding *binding;
    RPC_STATUS status;

    TRACE("(%p)\n", handle);

    if ((status = get_client_binding(handle, &binding)))
        return status;
    if (!binding->fast)
        return RPC_S_WRONG_KIND_OF_BINDING;
    if (!binding->bound)
        return RPC_S_INVALID_BINDING;

    /* The idle connections are closed with the last binding that uses the association. */
    binding->bound = FALSE;
    if (binding->Assoc)
        RpcAssoc_Release(binding->Assoc);
    binding->Assoc = NULL;
    if (binding->endpoint_resolved)
    {
        free(binding->Endpoint);
        binding->Endpoint = NULL;
        binding->endpoint_resolved = FALSE;
    }
    return RPC_S_OK;
}

/***********************************************************************
 *             I_RpcBindingCopy (RPCRT4.@)
 */
RPC_STATUS WINAPI I_RpcBindingCopy(RPC_BINDING_HANDLE source, RPC_BINDING_HANDLE *dest)
{
    return RpcBindingCopy(source, dest);
}

/***********************************************************************
 *             I_RpcBindingIsServerLocal (RPCRT4.@)
 */
RPC_STATUS WINAPI I_RpcBindingIsServerLocal(RPC_BINDING_HANDLE handle, unsigned int *local)
{
    WCHAR name[MAX_COMPUTERNAME_LENGTH + 1];
    DWORD size = ARRAY_SIZE(name);
    const char *address;
    RpcBinding *binding;
    RPC_STATUS status;
    WCHAR *addressW;

    TRACE("(%p, %p)\n", handle, local);

    if (!local)
        return RPC_S_INVALID_ARG;
    if ((status = get_client_binding(handle, &binding)))
        return status;

    address = binding->NetworkAddr;
    *local = TRUE;
    if (!_stricmp(binding->Protseq, "ncalrpc") || !address || !*address)
        return RPC_S_OK;

    while (*address == '\\') address++;
    if (!strcmp(address, ".") || !strcmp(address, "127.0.0.1") || !strcmp(address, "::1") ||
        !_stricmp(address, "localhost"))
        return RPC_S_OK;

    if (!(addressW = RPCRT4_strdupAtoW(address)))
        return RPC_S_OUT_OF_MEMORY;
    *local = GetComputerNameW(name, &size) && !_wcsicmp(name, addressW);
    free(addressW);
    return RPC_S_OK;
}

static RPC_STATUS get_transport_type(const RpcBinding *binding, unsigned int *type)
{
    if (!binding->Protseq)
        return RPC_S_INVALID_BINDING;
    if (!_stricmp(binding->Protseq, "ncalrpc"))
        *type = TRANSPORT_TYPE_LPC;
    else if (!_strnicmp(binding->Protseq, "ncadg_", 6))
        *type = TRANSPORT_TYPE_DG;
    else
        *type = TRANSPORT_TYPE_CN;
    return RPC_S_OK;
}

/***********************************************************************
 *             I_RpcBindingInqTransportType (RPCRT4.@)
 */
RPC_STATUS WINAPI I_RpcBindingInqTransportType(RPC_BINDING_HANDLE handle, unsigned int *type)
{
    TRACE("(%p, %p)\n", handle, type);

    if (!handle)
        return I_RpcServerInqTransportType(type);
    return get_transport_type(handle, type);
}

/***********************************************************************
 *             I_RpcServerInqTransportType (RPCRT4.@)
 */
RPC_STATUS WINAPI I_RpcServerInqTransportType(unsigned int *type)
{
    RpcBinding *binding;
    RPC_STATUS status;

    TRACE("(%p)\n", type);

    if ((status = get_server_binding(NULL, &binding)))
        return status;
    return get_transport_type(binding, type);
}

/***********************************************************************
 *             I_RpcServerInqLocalConnAddress (RPCRT4.@)
 */
RPC_STATUS WINAPI I_RpcServerInqLocalConnAddress(RPC_BINDING_HANDLE handle, void *buffer, ULONG *size, ULONG *format)
{
    RpcBinding *binding;
    RPC_STATUS status;

    TRACE("(%p, %p, %p, %p)\n", handle, buffer, size, format);

    if ((status = get_server_binding(handle, &binding)))
        return status;
    return RPCRT4_InqConnectionAddress(binding->FromConn, FALSE, buffer, size, format);
}

/***********************************************************************
 *             I_RpcServerInqRemoteConnAddress (RPCRT4.@)
 */
RPC_STATUS WINAPI I_RpcServerInqRemoteConnAddress(RPC_BINDING_HANDLE handle, void *buffer, ULONG *size, ULONG *format)
{
    RpcBinding *binding;
    RPC_STATUS status;

    TRACE("(%p, %p, %p, %p)\n", handle, buffer, size, format);

    if ((status = get_server_binding(handle, &binding)))
        return status;
    return RPCRT4_InqConnectionAddress(binding->FromConn, TRUE, buffer, size, format);
}

/***********************************************************************
 *             RpcServerInqBindingHandle (RPCRT4.@)
 */
RPC_STATUS WINAPI RpcServerInqBindingHandle(RPC_BINDING_HANDLE *binding)
{
    RPC_BINDING_HANDLE current = I_RpcGetCurrentCallHandle();

    TRACE("(%p)\n", binding);

    if (!current)
        return RPC_S_NO_CALL_ACTIVE;
    *binding = current;
    return RPC_S_OK;
}

/***********************************************************************
 *             RpcServerInqBindingsEx (RPCRT4.@)
 */
RPC_STATUS WINAPI RpcServerInqBindingsEx(void *security, RPC_BINDING_VECTOR **vector)
{
    TRACE("(%p, %p)\n", security, vector);

    /* The endpoints do not keep their security descriptor, so none of them can be chosen by it */
    if (security)
    {
        FIXME("Endpoints cannot be chosen by security descriptor\n");
        return RPC_S_CANNOT_SUPPORT;
    }
    return RpcServerInqBindings(vector);
}

/***********************************************************************
 *             RpcImpersonateClient2 (RPCRT4.@)
 */
RPC_STATUS WINAPI RpcImpersonateClient2(RPC_BINDING_HANDLE binding)
{
    return RpcImpersonateClient(binding);
}

/***********************************************************************
 *             RpcImpersonateClientContainer (RPCRT4.@)
 */
RPC_STATUS WINAPI RpcImpersonateClientContainer(RPC_BINDING_HANDLE binding)
{
    FIXME("(%p): clients do not send their container\n", binding);
    return RPC_S_CANNOT_SUPPORT;
}

/***********************************************************************
 *             RpcRevertContainerImpersonation (RPCRT4.@)
 */
RPC_STATUS WINAPI RpcRevertContainerImpersonation(void)
{
    /* No thread ever impersonates a container. */
    return RPC_S_OK;
}

/***********************************************************************
 *             RpcServerCompleteSecurityCallback (RPCRT4.@)
 */
RPC_STATUS WINAPI RpcServerCompleteSecurityCallback(RPC_BINDING_HANDLE binding, RPC_STATUS status)
{
    FIXME("(%p, %ld): security callbacks cannot be asynchronous\n", binding, status);
    return RPC_S_CANNOT_SUPPORT;
}

/***********************************************************************
 *             I_RpcSessionStrictContextHandle (RPCRT4.@)
 */
void WINAPI I_RpcSessionStrictContextHandle(void)
{
    /* TODO: accept context handles only on the interface which made them */
    FIXME("Context handles are not strict\n");
}

/***********************************************************************
 *             I_RpcTurnOnEEInfoPropagation (RPCRT4.@)
 */
RPC_STATUS WINAPI I_RpcTurnOnEEInfoPropagation(void)
{
    FIXME("Extended error information stays in this process\n");
    return RPC_S_CANNOT_SUPPORT;
}

/***********************************************************************
 *             RpcMgmtInqServerPrincNameW (RPCRT4.@)
 */
RPC_STATUS WINAPI RpcMgmtInqServerPrincNameW(RPC_BINDING_HANDLE binding, ULONG authn_service, RPC_WSTR *name)
{
    TRACE("(%p, %lu, %p)\n", binding, authn_service, name);

    if (!name)
        return RPC_S_INVALID_ARG;
    /* TODO: ask another server through its management interface */
    if (binding)
        return RPC_S_CANNOT_SUPPORT;
    return RpcServerInqDefaultPrincNameW(authn_service, name);
}

/***********************************************************************
 *             RpcMgmtInqServerPrincNameA (RPCRT4.@)
 */
RPC_STATUS WINAPI RpcMgmtInqServerPrincNameA(RPC_BINDING_HANDLE binding, ULONG authn_service, RPC_CSTR *name)
{
    TRACE("(%p, %lu, %p)\n", binding, authn_service, name);

    if (!name)
        return RPC_S_INVALID_ARG;
    if (binding)
        return RPC_S_CANNOT_SUPPORT;
    return RpcServerInqDefaultPrincNameA(authn_service, name);
}

/* What a server wants to know about the client of one call */
struct notification
{
    struct list entry;
    RpcBinding *binding; /* of the call, other calls can share the connection */
    RPC_ASYNC_STATE *async; /* what the routine gets: the asynchronous call, or the binding of a synchronous one */
    RPC_NOTIFICATION_TYPES type;
    RPC_ASYNC_NOTIFICATION_INFO info;
    HANDLE handle; /* our own handle to the event, the thread or the port */
    BOOL tried;
    ULONG queued; /* what the server will really get, so that it can wait for that */
};

/* An APC on its way. It is independent of the subscription and can outlive the call. */
struct notification_apc
{
    struct list entry;
    PFN_RPCNOTIFICATION_ROUTINE routine;
    RPC_ASYNC_STATE *async;
    RpcBinding *binding; /* keeps the argument of the routine valid; NULL when the routine must not run */
    HANDLE thread;
    BOOL counted; /* the server knows from its unsubscription that the APC comes, and may wait for it */
};

static struct list notifications = LIST_INIT(notifications);
static struct list queued_apcs = LIST_INIT(queued_apcs);
static SRWLOCK notifications_lock = SRWLOCK_INIT; /* for both lists */

static void free_notification(struct notification *notification)
{
    if (notification->handle) CloseHandle(notification->handle);
    free(notification);
}

static void free_apc(struct notification_apc *apc)
{
    if (apc->binding) RPCRT4_ReleaseBinding(apc->binding);
    CloseHandle(apc->thread);
    free(apc);
}

/* Takes the APCs out of the list that will never run because their thread has ended. Needs the lock. */
static void take_lost_apcs(struct list *lost)
{
    struct notification_apc *apc, *next;

    LIST_FOR_EACH_ENTRY_SAFE(apc, next, &queued_apcs, struct notification_apc, entry)
    {
        if (WaitForSingleObject(apc->thread, 0) != WAIT_OBJECT_0) continue;
        list_remove(&apc->entry);
        list_add_tail(lost, &apc->entry);
    }
}

/* Without the lock */
static void free_lost_apcs(struct list *lost)
{
    struct notification_apc *apc, *next;

    LIST_FOR_EACH_ENTRY_SAFE(apc, next, lost, struct notification_apc, entry)
        free_apc(apc);
}

static void CALLBACK notification_apc_proc(ULONG_PTR param)
{
    struct notification_apc *apc = (struct notification_apc *)param;
    RpcConnection *connection = NULL;

    /* The thread runs, so nobody else takes the APC out of the list */
    AcquireSRWLockExclusive(&notifications_lock);
    list_remove(&apc->entry);
    if (apc->binding && !apc->binding->call_ended) connection = RPCRT4_GrabConnection(apc->binding->FromConn);
    ReleaseSRWLockExclusive(&notifications_lock);

    if (apc->binding) apc->routine(apc->async, NULL, RpcClientDisconnect);
    free_apc(apc);
    if (connection) RPCRT4_ReleaseConnection(connection);
}

static BOOL queue_notification_apc(struct notification *notification)
{
    struct notification_apc *apc = calloc(1, sizeof(*apc));

    if (!apc) return FALSE;
    apc->routine = notification->info.APC.NotificationRoutine;
    apc->async = notification->async;
    apc->binding = notification->binding;
    apc->thread = notification->handle;
    list_add_tail(&queued_apcs, &apc->entry);
    if (!QueueUserAPC(notification_apc_proc, apc->thread, (ULONG_PTR)apc))
    {
        list_remove(&apc->entry);
        free(apc);
        return FALSE;
    }
    /* The APC cannot pass the lock before this. A subscription notifies once, so the APC takes its handle. */
    RPCRT4_AddRefBinding(apc->binding);
    notification->handle = NULL;
    return TRUE;
}

/* Nothing here waits or runs code of the server, so it is done with the lock held. */
static BOOL send_notification(struct notification *notification)
{
    const RPC_ASYNC_NOTIFICATION_INFO *info = &notification->info;

    switch (notification->type)
    {
    case RpcNotificationTypeEvent:
        return SetEvent(notification->handle);
    case RpcNotificationTypeApc:
        return queue_notification_apc(notification);
    case RpcNotificationTypeIoc:
        return PostQueuedCompletionStatus(notification->handle, info->IOC.dwNumberOfBytesTransferred,
                                          info->IOC.dwCompletionKey, info->IOC.lpOverlapped);
    case RpcNotificationTypeHwnd:
        return PostMessageW(info->HWND.hWnd, info->HWND.Msg, 0, 0);
    default:
        return FALSE;
    }
}

/* Delivers what it can, and returns TRUE with the next routine to call without the lock. The caller releases binding. */
static BOOL deliver_notifications(RpcConnection *connection, PFN_RPCNOTIFICATION_ROUTINE *routine,
                                  RPC_ASYNC_STATE **async, RpcBinding **binding)
{
    struct notification *notification;
    BOOL found = FALSE;

    AcquireSRWLockExclusive(&notifications_lock);
    connection->client_gone = TRUE;
    LIST_FOR_EACH_ENTRY(notification, &notifications, struct notification, entry)
    {
        if (notification->binding->FromConn != connection || notification->tried)
            continue;
        notification->tried = TRUE;
        if (notification->type == RpcNotificationTypeCallback)
        {
            notification->queued = 1;
            *routine = notification->info.NotificationRoutine;
            *async = notification->async;
            *binding = notification->binding;
            RPCRT4_AddRefBinding(*binding);
            found = TRUE;
            break;
        }
        notification->queued = send_notification(notification);
    }
    ReleaseSRWLockExclusive(&notifications_lock);
    return found;
}

/* Called when nothing more can be read from a client. The caller holds the connection. */
void RPCRT4_NotifyClientDisconnect(RpcConnection *connection)
{
    PFN_RPCNOTIFICATION_ROUTINE routine;
    RPC_ASYNC_STATE *async;
    RpcBinding *binding;

    /* A synchronous call can end while its routine runs, and the routine gets its binding */
    while (deliver_notifications(connection, &routine, &async, &binding))
    {
        routine(async, NULL, RpcClientDisconnect);
        RPCRT4_ReleaseBinding(binding);
    }
}

/* Called before a call ends, and its connection with it: servers may forget to unsubscribe. */
void RPCRT4_EndCallNotifications(RpcBinding *binding)
{
    struct notification *notification, *next;
    struct list lost = LIST_INIT(lost);
    struct notification_apc *apc;
    RpcAssoc *assoc = NULL;
    BOOL keep = FALSE;

    AcquireSRWLockExclusive(&notifications_lock);
    binding->call_ended = TRUE;
    LIST_FOR_EACH_ENTRY_SAFE(notification, next, &notifications, struct notification, entry)
    {
        if (notification->binding == binding)
        {
            list_remove(&notification->entry);
            free_notification(notification);
        }
    }

    take_lost_apcs(&lost);
    LIST_FOR_EACH_ENTRY(apc, &queued_apcs, struct notification_apc, entry)
    {
        if (apc->binding != binding) continue;
        if (apc->counted)
        {
            keep = TRUE;
            continue;
        }
        /* The server did not unsubscribe and expects nothing. The call has its own reference, so this is not the last. */
        apc->binding = NULL;
        RPCRT4_ReleaseBinding(binding);
    }
    if (keep)
    {
        /* The thread may never run its APC. Until then the binding is only a name: the contexts of the client must go. */
        assoc = binding->Assoc;
        binding->Assoc = NULL;
        binding->FromConn = NULL;
        binding->Interface = NULL;
    }
    ReleaseSRWLockExclusive(&notifications_lock);

    free_lost_apcs(&lost);
    if (assoc) RpcAssoc_Release(assoc);
}

/* Every thread of the server may ask about a call until the call is answered, but only a call has a client. */
static RPC_STATUS get_call_binding(RPC_BINDING_HANDLE handle, RpcBinding **binding)
{
    RPC_STATUS status = get_server_binding(handle, binding);

    if (!status && !(*binding)->call)
        status = RPC_S_INVALID_BINDING;
    return status;
}

static RPC_STATUS set_notification_target(struct notification *notification)
{
    HANDLE process = GetCurrentProcess(), source;

    switch (notification->type)
    {
    case RpcNotificationTypeEvent:
        source = notification->info.hEvent;
        break;
    case RpcNotificationTypeApc:
        source = notification->info.APC.hThread ? notification->info.APC.hThread : GetCurrentThread();
        /* The wait tells when the thread has ended. The handle of the server may not allow it. */
        if (DuplicateHandle(process, source, process, &notification->handle, THREAD_SET_CONTEXT | SYNCHRONIZE, FALSE, 0))
            return RPC_S_OK;
        break;
    case RpcNotificationTypeIoc:
        source = notification->info.IOC.hIOPort;
        break;
    default:
        return RPC_S_OK;
    }

    /* The server may close its handle while the notification is on its way. */
    if (!source || !DuplicateHandle(process, source, process, &notification->handle, 0, FALSE, DUPLICATE_SAME_ACCESS))
    {
        notification->handle = NULL;
        return RPC_S_INVALID_ARG;
    }
    return RPC_S_OK;
}

/***********************************************************************
 *             RpcServerSubscribeForNotification (RPCRT4.@)
 */
RPC_STATUS WINAPI RpcServerSubscribeForNotification(RPC_BINDING_HANDLE handle, RPC_NOTIFICATIONS events,
                                                    RPC_NOTIFICATION_TYPES type, RPC_ASYNC_NOTIFICATION_INFO *info)
{
    struct notification *notification, *other;
    struct list lost = LIST_INIT(lost);
    RpcConnection *connection;
    RpcBinding *binding;
    RPC_STATUS status;
    BOOL gone;

    TRACE("(%p, %d, %d, %p)\n", handle, events, type, info);

    if ((status = get_call_binding(handle, &binding)))
        return status;
    /* TODO: clients do not send their cancel requests, so RpcNotificationCallCancel would never arrive */
    if (events != RpcNotificationClientDisconnect)
        return RPC_S_CANNOT_SUPPORT;
    if (!info || type <= RpcNotificationTypeNone || type > RpcNotificationTypeCallback)
        return RPC_S_INVALID_ARG;

    if (!(notification = calloc(1, sizeof(*notification))))
        return RPC_S_OUT_OF_MEMORY;
    connection = binding->FromConn;
    notification->binding = binding;
    notification->async = binding->call_async ? binding->call_async : (RPC_ASYNC_STATE *)binding;
    notification->type = type;
    notification->info = *info;
    status = set_notification_target(notification);

    AcquireSRWLockExclusive(&notifications_lock);
    /* Nothing would remove a subscription of a call that is over. */
    if (!status && binding->call_ended) status = RPC_S_NO_CALL_ACTIVE;
    LIST_FOR_EACH_ENTRY(other, &notifications, struct notification, entry)
    {
        if (other->binding == binding)
        {
            status = RPC_S_INVALID_ARG;
            break;
        }
    }
    if (!status) list_add_tail(&notifications, &notification->entry);
    take_lost_apcs(&lost);
    /* The routine may answer the call, which takes its connection along. */
    gone = !status && connection->client_gone;
    if (gone) RPCRT4_GrabConnection(connection);
    ReleaseSRWLockExclusive(&notifications_lock);
    free_lost_apcs(&lost);

    if (status)
    {
        free_notification(notification);
        return status;
    }

    if (gone)
    {
        RPCRT4_NotifyClientDisconnect(connection);
        RPCRT4_ReleaseConnection(connection);
    }
    return RPC_S_OK;
}

/***********************************************************************
 *             RpcServerUnsubscribeForNotification (RPCRT4.@)
 */
RPC_STATUS WINAPI RpcServerUnsubscribeForNotification(RPC_BINDING_HANDLE handle, RPC_NOTIFICATIONS event,
                                                      ULONG *queued)
{
    struct notification *notification;
    struct notification_apc *apc;
    RpcBinding *binding;
    RPC_STATUS status;

    TRACE("(%p, %d, %p)\n", handle, event, queued);

    if (!queued)
        return RPC_S_INVALID_ARG;
    if ((status = get_call_binding(handle, &binding)))
        return status;
    if (event != RpcNotificationClientDisconnect)
        return RPC_S_CANNOT_SUPPORT;

    status = RPC_S_INVALID_ARG;
    AcquireSRWLockExclusive(&notifications_lock);
    LIST_FOR_EACH_ENTRY(notification, &notifications, struct notification, entry)
    {
        if (notification->binding == binding)
        {
            *queued = notification->queued;
            list_remove(&notification->entry);
            free_notification(notification);
            status = RPC_S_OK;
            break;
        }
    }
    LIST_FOR_EACH_ENTRY(apc, &queued_apcs, struct notification_apc, entry)
    {
        if (apc->binding == binding) apc->counted = TRUE;
    }
    ReleaseSRWLockExclusive(&notifications_lock);
    return status;
}

/***********************************************************************
 *             I_RpcServerSubscribeForDisconnectNotification (RPCRT4.@)
 */
RPC_STATUS WINAPI I_RpcServerSubscribeForDisconnectNotification(RPC_BINDING_HANDLE binding, void *event)
{
    RPC_ASYNC_NOTIFICATION_INFO info;

    memset(&info, 0, sizeof(info));
    info.hEvent = event;
    return RpcServerSubscribeForNotification(binding, RpcNotificationClientDisconnect, RpcNotificationTypeEvent,
                                             &info);
}

/***********************************************************************
 *             I_RpcServerUseProtseq2W (RPCRT4.@)
 */
RPC_STATUS WINAPI I_RpcServerUseProtseq2W(RPC_WSTR address, RPC_WSTR protseq, unsigned int max_calls, void *security,
                                          void *policy)
{
    if (address && *address)
    {
        /* An endpoint listens on every address, which is more than the server asked for */
        FIXME("Cannot listen on %s only\n", debugstr_w(address));
        return RPC_S_CANNOT_SUPPORT;
    }
    return RpcServerUseProtseqExW(protseq, max_calls, security, policy);
}

/***********************************************************************
 *             I_RpcServerUseProtseq2A (RPCRT4.@)
 */
RPC_STATUS WINAPI I_RpcServerUseProtseq2A(RPC_CSTR address, RPC_CSTR protseq, unsigned int max_calls, void *security,
                                          void *policy)
{
    if (address && *address)
    {
        /* An endpoint listens on every address, which is more than the server asked for */
        FIXME("Cannot listen on %s only\n", debugstr_a((char *)address));
        return RPC_S_CANNOT_SUPPORT;
    }
    return RpcServerUseProtseqExA(protseq, max_calls, security, policy);
}

/***********************************************************************
 *             I_RpcServerUseProtseqEp2W (RPCRT4.@)
 */
RPC_STATUS WINAPI I_RpcServerUseProtseqEp2W(RPC_WSTR address, RPC_WSTR protseq, unsigned int max_calls,
                                            RPC_WSTR endpoint, void *security, void *policy)
{
    if (address && *address)
    {
        /* An endpoint listens on every address, which is more than the server asked for */
        FIXME("Cannot listen on %s only\n", debugstr_w(address));
        return RPC_S_CANNOT_SUPPORT;
    }
    return RpcServerUseProtseqEpExW(protseq, max_calls, endpoint, security, policy);
}

/***********************************************************************
 *             I_RpcServerUseProtseqEp2A (RPCRT4.@)
 */
RPC_STATUS WINAPI I_RpcServerUseProtseqEp2A(RPC_CSTR address, RPC_CSTR protseq, unsigned int max_calls,
                                            RPC_CSTR endpoint, void *security, void *policy)
{
    if (address && *address)
    {
        /* An endpoint listens on every address, which is more than the server asked for */
        FIXME("Cannot listen on %s only\n", debugstr_a((char *)address));
        return RPC_S_CANNOT_SUPPORT;
    }
    return RpcServerUseProtseqEpExA(protseq, max_calls, endpoint, security, policy);
}

/***********************************************************************
 *             I_RpcRequestMutex (RPCRT4.@)
 *
 * The first request creates the mutex.
 */
void WINAPI I_RpcRequestMutex(I_RPC_MUTEX *mutex)
{
    CRITICAL_SECTION *cs = InterlockedCompareExchangePointer(mutex, NULL, NULL), *other;

    if (!cs)
    {
        if (!(cs = malloc(sizeof(*cs))))
            RpcRaiseException(RPC_S_OUT_OF_MEMORY);
        InitializeCriticalSection(cs);
        if ((other = InterlockedCompareExchangePointer(mutex, cs, NULL)))
        {
            DeleteCriticalSection(cs);
            free(cs);
            cs = other;
        }
    }
    EnterCriticalSection(cs);
}

/***********************************************************************
 *             I_RpcClearMutex (RPCRT4.@)
 */
void WINAPI I_RpcClearMutex(I_RPC_MUTEX mutex)
{
    LeaveCriticalSection(mutex);
}

/***********************************************************************
 *             I_RpcDeleteMutex (RPCRT4.@)
 */
void WINAPI I_RpcDeleteMutex(I_RPC_MUTEX mutex)
{
    if (!mutex)
        return;
    DeleteCriticalSection(mutex);
    free(mutex);
}

/***********************************************************************
 *             NdrClientInitialize (RPCRT4.@)
 */
void WINAPI NdrClientInitialize(PRPC_MESSAGE msg, PMIDL_STUB_MESSAGE stub_msg, PMIDL_STUB_DESC stub_desc,
                                unsigned int proc)
{
    NdrClientInitializeNew(msg, stub_msg, stub_desc, proc);
}

/***********************************************************************
 *             NdrServerInitialize (RPCRT4.@)
 */
unsigned char * WINAPI NdrServerInitialize(PRPC_MESSAGE msg, PMIDL_STUB_MESSAGE stub_msg, PMIDL_STUB_DESC stub_desc)
{
    return NdrServerInitializeNew(msg, stub_msg, stub_desc);
}

/***********************************************************************
 *             NdrGetDcomProtocolVersion (RPCRT4.@)
 */
RPC_STATUS WINAPI NdrGetDcomProtocolVersion(PMIDL_STUB_MESSAGE msg, RPC_VERSION *version)
{
    TRACE("(%p, %p)\n", msg, version);

    /* COM_MAJOR_VERSION and COM_MINOR_VERSION */
    version->MajorVersion = 5;
    version->MinorVersion = 7;
    return RPC_S_OK;
}
