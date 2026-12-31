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

    status = set_template_options(*binding, template->Flags, &template->ObjectUuid, options);
    if (!status && security && security->AuthnSvc != RPC_C_AUTHN_NONE)
        status = RpcBindingSetAuthInfoExA(*binding, security->ServerPrincName, security->AuthnLevel,
                                          security->AuthnSvc, security->AuthIdentity, RPC_C_AUTHZ_NONE,
                                          security->SecurityQos);
    if (status)
        RpcBindingFree(binding);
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
    if (!if_spec)
        return RPC_S_INVALID_ARG;
    if (async)
    {
        FIXME("Asynchronous binding is not implemented\n");
        return RPC_S_CANNOT_SUPPORT;
    }

    if (!binding->Assoc && (status = RpcEpResolveBinding(handle, if_spec)))
        return status;

    /* The connection goes to the pool of the association, where the first call finds it. */
    status = RPCRT4_OpenBinding(binding, &connection, &client_interface->TransferSyntax,
                                &client_interface->InterfaceId, &from_cache);
    if (!status)
        RPCRT4_CloseBinding(binding, connection);
    return status;
}

/***********************************************************************
 *             RpcBindingUnbind (RPCRT4.@)
 */
RPC_STATUS WINAPI RpcBindingUnbind(RPC_BINDING_HANDLE handle)
{
    RpcBinding *binding;

    TRACE("(%p)\n", handle);

    return get_client_binding(handle, &binding);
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

    /* TODO: leave out the endpoints with another security descriptor */
    if (security)
        FIXME("The security descriptor is ignored\n");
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
    return RPC_S_OK;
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
    RpcConnection *connection;
    RPC_ASYNC_STATE *call; /* what the routine gets: the asynchronous call, or the binding of a synchronous one */
    RPC_NOTIFICATIONS event;
    RPC_NOTIFICATION_TYPES type;
    RPC_ASYNC_NOTIFICATION_INFO info;
    ULONG queued;
};

struct notification_apc
{
    PFN_RPCNOTIFICATION_ROUTINE routine;
    RPC_ASYNC_STATE *call;
    RPC_ASYNC_EVENT event;
};

static struct list notifications = LIST_INIT(notifications);
static SRWLOCK notifications_lock = SRWLOCK_INIT;

static void CALLBACK notification_apc_proc(ULONG_PTR param)
{
    struct notification_apc apc = *(struct notification_apc *)param;

    free((void *)param);
    apc.routine(apc.call, NULL, apc.event);
}

static void send_notification(const struct notification *notification)
{
    RPC_ASYNC_EVENT event = notification->event == RpcNotificationCallCancel ? RpcClientCancel : RpcClientDisconnect;
    const RPC_ASYNC_NOTIFICATION_INFO *info = &notification->info;
    struct notification_apc *apc;

    switch (notification->type)
    {
    case RpcNotificationTypeEvent:
        SetEvent(info->hEvent);
        break;
    case RpcNotificationTypeApc:
        if (!(apc = malloc(sizeof(*apc))))
            break;
        apc->routine = info->APC.NotificationRoutine;
        apc->call = notification->call;
        apc->event = event;
        if (!QueueUserAPC(notification_apc_proc, info->APC.hThread, (ULONG_PTR)apc))
            free(apc);
        break;
    case RpcNotificationTypeIoc:
        PostQueuedCompletionStatus(info->IOC.hIOPort, info->IOC.dwNumberOfBytesTransferred,
                                   info->IOC.dwCompletionKey, info->IOC.lpOverlapped);
        break;
    case RpcNotificationTypeHwnd:
        PostMessageW(info->HWND.hWnd, info->HWND.Msg, 0, 0);
        break;
    case RpcNotificationTypeCallback:
        info->NotificationRoutine(notification->call, NULL, event);
        break;
    default:
        break;
    }
}

/* Takes the next notification to send, so that callbacks run without the lock. */
static BOOL take_disconnect_notification(RpcConnection *connection, struct notification *copy)
{
    struct notification *notification;
    BOOL found = FALSE;

    AcquireSRWLockExclusive(&notifications_lock);
    connection->client_gone = TRUE;
    LIST_FOR_EACH_ENTRY(notification, &notifications, struct notification, entry)
    {
        if (notification->connection == connection && notification->event == RpcNotificationClientDisconnect &&
            !notification->queued)
        {
            notification->queued++;
            *copy = *notification;
            found = TRUE;
            break;
        }
    }
    ReleaseSRWLockExclusive(&notifications_lock);
    return found;
}

/* Called when nothing more can be read from a client. */
void RPCRT4_NotifyClientDisconnect(RpcConnection *connection)
{
    struct notification copy;

    while (take_disconnect_notification(connection, &copy))
        send_notification(&copy);
}

/* Called before a connection is freed: servers may forget to unsubscribe. */
void RPCRT4_DropNotifications(RpcConnection *connection)
{
    struct notification *notification, *next;

    AcquireSRWLockExclusive(&notifications_lock);
    LIST_FOR_EACH_ENTRY_SAFE(notification, next, &notifications, struct notification, entry)
    {
        if (notification->connection == connection)
        {
            list_remove(&notification->entry);
            free(notification);
        }
    }
    ReleaseSRWLockExclusive(&notifications_lock);
}

/***********************************************************************
 *             RpcServerSubscribeForNotification (RPCRT4.@)
 */
RPC_STATUS WINAPI RpcServerSubscribeForNotification(RPC_BINDING_HANDLE handle, RPC_NOTIFICATIONS events,
                                                    RPC_NOTIFICATION_TYPES type, RPC_ASYNC_NOTIFICATION_INFO *info)
{
    const ULONG known = RpcNotificationClientDisconnect | RpcNotificationCallCancel;
    struct notification *notification, *added[2] = { NULL, NULL };
    RpcBinding *binding;
    RPC_STATUS status;
    RPC_ASYNC_STATE *call;
    BOOL gone;
    int i;

    TRACE("(%p, %d, %d, %p)\n", handle, events, type, info);

    if ((status = get_server_binding(handle, &binding)))
        return status;
    if (!events || (events & ~known))
        return RPC_S_CANNOT_SUPPORT;
    if (!info || type <= RpcNotificationTypeNone || type > RpcNotificationTypeCallback)
        return RPC_S_INVALID_ARG;
    if (type == RpcNotificationTypeEvent && events == known)
        return RPC_S_INVALID_ARG;

    if (!(call = binding->FromConn->server_async)) call = (RPC_ASYNC_STATE *)binding;

    /* TODO: a client does not send its cancel requests to the server yet */
    for (i = 0; i < 2; i++)
    {
        if (!(events & (1 << i)))
            continue;
        if (!(added[i] = calloc(1, sizeof(*added[i]))))
        {
            free(added[0]);
            return RPC_S_OUT_OF_MEMORY;
        }
        added[i]->connection = binding->FromConn;
        added[i]->call = call;
        added[i]->event = 1 << i;
        added[i]->type = type;
        added[i]->info = *info;
    }

    AcquireSRWLockExclusive(&notifications_lock);
    LIST_FOR_EACH_ENTRY(notification, &notifications, struct notification, entry)
    {
        if (notification->connection == binding->FromConn && (notification->event & events))
        {
            status = RPC_S_INVALID_ARG;
            break;
        }
    }
    for (i = 0; !status && i < 2; i++)
        if (added[i]) list_add_tail(&notifications, &added[i]->entry);
    gone = binding->FromConn->client_gone;
    ReleaseSRWLockExclusive(&notifications_lock);

    if (status)
    {
        free(added[0]);
        free(added[1]);
        return status;
    }

    if (gone) RPCRT4_NotifyClientDisconnect(binding->FromConn);
    return RPC_S_OK;
}

/***********************************************************************
 *             RpcServerUnsubscribeForNotification (RPCRT4.@)
 */
RPC_STATUS WINAPI RpcServerUnsubscribeForNotification(RPC_BINDING_HANDLE handle, RPC_NOTIFICATIONS event,
                                                      ULONG *queued)
{
    struct notification *notification;
    RpcBinding *binding;
    RPC_STATUS status;

    TRACE("(%p, %d, %p)\n", handle, event, queued);

    if (!queued)
        return RPC_S_INVALID_ARG;
    if ((status = get_server_binding(handle, &binding)))
        return status;
    if (event != RpcNotificationClientDisconnect && event != RpcNotificationCallCancel)
        return RPC_S_CANNOT_SUPPORT;

    status = RPC_S_INVALID_ARG;
    AcquireSRWLockExclusive(&notifications_lock);
    LIST_FOR_EACH_ENTRY(notification, &notifications, struct notification, entry)
    {
        if (notification->connection == binding->FromConn && notification->event == event)
        {
            *queued = notification->queued;
            list_remove(&notification->entry);
            free(notification);
            status = RPC_S_OK;
            break;
        }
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
    if (address)
        FIXME("Listening on every address, not only on %s\n", debugstr_w(address));
    return RpcServerUseProtseqExW(protseq, max_calls, security, policy);
}

/***********************************************************************
 *             I_RpcServerUseProtseq2A (RPCRT4.@)
 */
RPC_STATUS WINAPI I_RpcServerUseProtseq2A(RPC_CSTR address, RPC_CSTR protseq, unsigned int max_calls, void *security,
                                          void *policy)
{
    if (address)
        FIXME("Listening on every address, not only on %s\n", debugstr_a((char *)address));
    return RpcServerUseProtseqExA(protseq, max_calls, security, policy);
}

/***********************************************************************
 *             I_RpcServerUseProtseqEp2W (RPCRT4.@)
 */
RPC_STATUS WINAPI I_RpcServerUseProtseqEp2W(RPC_WSTR address, RPC_WSTR protseq, unsigned int max_calls,
                                            RPC_WSTR endpoint, void *security, void *policy)
{
    if (address)
        FIXME("Listening on every address, not only on %s\n", debugstr_w(address));
    return RpcServerUseProtseqEpExW(protseq, max_calls, endpoint, security, policy);
}

/***********************************************************************
 *             I_RpcServerUseProtseqEp2A (RPCRT4.@)
 */
RPC_STATUS WINAPI I_RpcServerUseProtseqEp2A(RPC_CSTR address, RPC_CSTR protseq, unsigned int max_calls,
                                            RPC_CSTR endpoint, void *security, void *policy)
{
    if (address)
        FIXME("Listening on every address, not only on %s\n", debugstr_a((char *)address));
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

#ifdef _WIN64
/***********************************************************************
 *             Ndr64AsyncServerCallAll (RPCRT4.@)
 *
 * Clients can only agree on NDR with this server, and the server information describes the calls in NDR.
 */
void WINAPI Ndr64AsyncServerCallAll(PRPC_MESSAGE msg)
{
    NdrAsyncServerCall(msg);
}
#endif
