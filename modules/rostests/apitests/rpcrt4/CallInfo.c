/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test for fast binding handles, notifications about clients and questions about the current call
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define WIN32_NO_STATUS
#include <apitest.h>
#include <stdio.h>
#include <winsock2.h>
#include <rpc.h>
#include <rpcasync.h>
#include <rpcdcep.h>
#undef WIN32_NO_STATUS
#include <ntstatus.h>

#include "callinfo_s.h"

#define TEST_TIMEOUT 20000

/* What the thread does that gets the APC about the client */
enum
{
    APC_LATE, /* it runs the APC long after the call */
    APC_LOST, /* it ends without running the APC */
    APC_REFUSED, /* it has ended before the client goes */
    APC_MODES
};

typedef struct _APC_TARGET
{
    HANDLE Thread, Go;
    BOOL Alertable;
    LONG Delivered;
    PRPC_ASYNC_STATE Argument;
    RPC_ASYNC_EVENT Event;
} APC_TARGET;

static HANDLE Subscribed, Finished, RunDown;
static APC_TARGET Target;
static RPC_BINDING_HANDLE ApcBinding;
static unsigned long ApcQueued;

static void NeverCalled(PRPC_ASYNC_STATE Async, void *Context, RPC_ASYNC_EVENT Event)
{
    ok(0, "event %d for %p\n", Event, Async);
}

typedef struct _WORKER
{
    RPC_BINDING_HANDLE Binding;
    RPC_NOTIFICATION_TYPES Type;
    RPC_ASYNC_NOTIFICATION_INFO Info;
    BOOL Subscribe;
    unsigned long Queued;
    RPC_STATUS Status;
} WORKER;

static DWORD WINAPI WorkerThread(void *Context)
{
    WORKER *Worker = Context;

    if (Worker->Subscribe)
    {
        Worker->Status = RpcServerSubscribeForNotification(Worker->Binding, RpcNotificationClientDisconnect,
                                                           Worker->Type, &Worker->Info);
    }
    else
    {
        Worker->Status = RpcServerUnsubscribeForNotification(Worker->Binding, RpcNotificationClientDisconnect,
                                                             &Worker->Queued);
    }
    return 0;
}

static RPC_STATUS RunWorker(WORKER *Worker)
{
    HANDLE Thread;

    Worker->Status = RPC_S_INTERNAL_ERROR;
    Worker->Queued = 0x5555;
    Thread = CreateThread(NULL, 0, WorkerThread, Worker, 0, NULL);
    ok(Thread != NULL, "CreateThread failed: %lu\n", GetLastError());
    if (Thread)
    {
        WaitForSingleObject(Thread, INFINITE);
        CloseHandle(Thread);
    }
    return Worker->Status;
}

/* The binding of a call means this call in every thread, so they share its only subscription. */
static void TestWorker(RPC_BINDING_HANDLE Binding)
{
    WORKER Worker = { Binding };
    unsigned long Queued;
    RPC_STATUS Status;
    unsigned int Type;
    HANDLE Event, Port;

    Event = CreateEventW(NULL, TRUE, FALSE, NULL);
    Port = CreateIoCompletionPort(INVALID_HANDLE_VALUE, NULL, 0, 1);
    for (Type = RpcNotificationTypeEvent; Type <= RpcNotificationTypeCallback; Type++)
    {
        memset(&Worker.Info, 0, sizeof(Worker.Info));
        Worker.Type = Type;
        Worker.Subscribe = TRUE;
        switch (Type)
        {
        case RpcNotificationTypeEvent:
            Worker.Info.hEvent = Event;
            break;
        case RpcNotificationTypeApc:
            Worker.Info.APC.NotificationRoutine = NeverCalled;
            break;
        case RpcNotificationTypeIoc:
            Worker.Info.IOC.hIOPort = Port;
            break;
        case RpcNotificationTypeHwnd:
            Worker.Info.HWND.hWnd = HWND_MESSAGE;
            break;
        default:
            Worker.Info.NotificationRoutine = NeverCalled;
            break;
        }
        Status = RunWorker(&Worker);
        ok(Status == RPC_S_OK, "type %u: the worker got %ld\n", Type, Status);
        Queued = 0x5555;
        Status = RpcServerUnsubscribeForNotification(Binding, RpcNotificationClientDisconnect, &Queued);
        ok(Status == RPC_S_OK, "type %u: the subscription of the worker is not there, %ld\n", Type, Status);
        ok(Queued == 0, "type %u: %lu notifications for a present client\n", Type, Queued);
    }

    memset(&Worker.Info, 0, sizeof(Worker.Info));
    Worker.Info.hEvent = Event;
    Worker.Subscribe = FALSE;
    Status = RpcServerSubscribeForNotification(Binding, RpcNotificationClientDisconnect, RpcNotificationTypeEvent,
                                               &Worker.Info);
    ok(Status == RPC_S_OK, "RpcServerSubscribeForNotification returned %ld\n", Status);
    Status = RunWorker(&Worker);
    ok(Status == RPC_S_OK, "the worker got %ld\n", Status);
    ok(Worker.Queued == 0, "%lu notifications for a present client\n", Worker.Queued);
    Status = RpcServerUnsubscribeForNotification(Binding, RpcNotificationClientDisconnect, &Queued);
    ok(Status != RPC_S_OK, "the worker did not remove the subscription\n");

    /* A worker dispatches no call, so it has to name the one that it means. */
    Worker.Binding = NULL;
    Status = RunWorker(&Worker);
    ok(Status == RPC_S_NO_CALL_ACTIVE, "the worker without a binding got %ld\n", Status);
    CloseHandle(Event);
    CloseHandle(Port);
}

long s_Inspect(handle_t Binding, long Transport, long Tcp)
{
    RPC_ASYNC_NOTIFICATION_INFO Info = { { 0 } }, Callback = { { 0 } };
    unsigned long Size, Format, Queued;
    RPC_BINDING_HANDLE Current = NULL;
    struct sockaddr_in Address;
    unsigned int Type;
    RPC_STATUS Status;

    Status = RpcServerInqBindingHandle(&Current);
    ok(Status == RPC_S_OK, "RpcServerInqBindingHandle returned %ld\n", Status);
    ok(Current == Binding, "current handle %p, expected %p\n", Current, Binding);

    Type = 0x5555;
    Status = I_RpcServerInqTransportType(&Type);
    ok(Status == RPC_S_OK, "I_RpcServerInqTransportType returned %ld\n", Status);
    ok(Type == (unsigned int)Transport, "transport %u, expected %ld\n", Type, Transport);
    Type = 0x5555;
    Status = I_RpcBindingInqTransportType(Binding, &Type);
    ok(Status == RPC_S_OK, "I_RpcBindingInqTransportType returned %ld\n", Status);
    ok(Type == (unsigned int)Transport, "transport %u, expected %ld\n", Type, Transport);

    if (Tcp)
    {
        Size = sizeof(Address);
        Format = 0;
        memset(&Address, 0, sizeof(Address));
        Status = I_RpcServerInqLocalConnAddress(Binding, &Address, &Size, &Format);
        ok(Status == RPC_S_OK, "I_RpcServerInqLocalConnAddress returned %ld\n", Status);
        ok(Format == RPC_P_ADDR_FORMAT_TCP_IPV4, "format %lu\n", Format);
        ok(Address.sin_family == AF_INET, "family %u\n", Address.sin_family);
        ok(Address.sin_port == htons(53161), "port %u\n", ntohs(Address.sin_port));
        ok(Address.sin_addr.s_addr == htonl(INADDR_LOOPBACK), "address %lx\n", ntohl(Address.sin_addr.s_addr));
    }

    Info.hEvent = Finished;
    Status = RpcServerSubscribeForNotification(NULL, RpcNotificationClientDisconnect, RpcNotificationTypeNone, &Info);
    ok(Status == RPC_S_INVALID_ARG, "no type: %ld\n", Status);
    Status = RpcServerSubscribeForNotification(NULL, 0x10, RpcNotificationTypeEvent, &Info);
    ok(Status == RPC_S_CANNOT_SUPPORT, "unknown notification: %ld\n", Status);
    /* Cancel requests never arrive, so nobody may wait for them; the whole request fails. */
    Status = RpcServerSubscribeForNotification(NULL, RpcNotificationCallCancel, RpcNotificationTypeEvent, &Info);
    ok(Status == RPC_S_CANNOT_SUPPORT, "call cancel: %ld\n", Status);
    Callback.NotificationRoutine = NeverCalled;
    Status = RpcServerSubscribeForNotification(NULL, RpcNotificationClientDisconnect | RpcNotificationCallCancel,
                                               RpcNotificationTypeCallback, &Callback);
    ok(Status == RPC_S_CANNOT_SUPPORT, "both notifications: %ld\n", Status);
    Queued = 0x5555;
    Status = RpcServerUnsubscribeForNotification(NULL, RpcNotificationClientDisconnect, &Queued);
    ok(Status != RPC_S_OK, "the failed request left a subscription\n");
    Status = RpcServerSubscribeForNotification(NULL, RpcNotificationClientDisconnect, RpcNotificationTypeEvent, &Info);
    ok(Status == RPC_S_OK, "RpcServerSubscribeForNotification returned %ld\n", Status);
    Queued = 0x5555;
    Status = RpcServerUnsubscribeForNotification(NULL, RpcNotificationClientDisconnect, &Queued);
    ok(Status == RPC_S_OK, "RpcServerUnsubscribeForNotification returned %ld\n", Status);
    ok(Queued == 0, "%lu notifications for a present client\n", Queued);
    TestWorker(Binding);
    return 0x1234;
}

long s_WaitForDisconnect(handle_t Binding)
{
    RPC_ASYNC_NOTIFICATION_INFO Info = { { 0 } };
    unsigned long Queued = 0x5555;
    RPC_STATUS Status;
    DWORD Wait;

    Info.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    ok(Info.hEvent != NULL, "CreateEventW failed: %lu\n", GetLastError());
    Status = RpcServerSubscribeForNotification(Binding, RpcNotificationClientDisconnect, RpcNotificationTypeEvent,
                                               &Info);
    ok(Status == RPC_S_OK, "RpcServerSubscribeForNotification returned %ld\n", Status);
    SetEvent(Subscribed);

    if (Status == RPC_S_OK)
    {
        Wait = WaitForSingleObject(Info.hEvent, TEST_TIMEOUT);
        ok(Wait == WAIT_OBJECT_0, "the client is gone, but the wait returned %lu\n", Wait);
        Status = RpcServerUnsubscribeForNotification(Binding, RpcNotificationClientDisconnect, &Queued);
        ok(Status == RPC_S_OK, "RpcServerUnsubscribeForNotification returned %ld\n", Status);
        ok(Queued == 1, "%lu notifications\n", Queued);
    }
    CloseHandle(Info.hEvent);
    SetEvent(Finished);
    return 0;
}

void __RPC_USER CLIENT_CONTEXT_rundown(CLIENT_CONTEXT Context)
{
    ok(Context == &Target, "context %p\n", Context);
    SetEvent(RunDown);
}

long s_OpenContext(handle_t Binding, CLIENT_CONTEXT *Context)
{
    *Context = &Target;
    return 0;
}

static void __RPC_USER CountApc(PRPC_ASYNC_STATE Async, void *Context, RPC_ASYNC_EVENT Event)
{
    Target.Argument = Async;
    Target.Event = Event;
    Target.Delivered++;
}

static DWORD WINAPI TargetThread(void *Context)
{
    WaitForSingleObject(Target.Go, INFINITE);
    if (Target.Alertable)
        SleepEx(TEST_TIMEOUT, TRUE);
    return 0;
}

/* A client that is gone is reported at once to the subscription that follows */
static BOOL WaitForClientExit(handle_t Binding)
{
    RPC_ASYNC_NOTIFICATION_INFO Info = { { 0 } };
    unsigned long Queued = 0;
    RPC_STATUS Status;
    DWORD Wait;

    Info.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    Status = RpcServerSubscribeForNotification(Binding, RpcNotificationClientDisconnect, RpcNotificationTypeEvent, &Info);
    ok(Status == RPC_S_OK, "RpcServerSubscribeForNotification returned %ld\n", Status);
    SetEvent(Subscribed);
    if (Status == RPC_S_OK)
    {
        Wait = WaitForSingleObject(Info.hEvent, TEST_TIMEOUT);
        ok(Wait == WAIT_OBJECT_0, "the client is gone, but the wait returned %lu\n", Wait);
        Status = RpcServerUnsubscribeForNotification(Binding, RpcNotificationClientDisconnect, &Queued);
        ok(Status == RPC_S_OK && Queued == 1, "status %ld, %lu notifications\n", Status, Queued);
    }
    CloseHandle(Info.hEvent);
    return Queued == 1;
}

long s_WaitForApc(handle_t Binding, long Mode)
{
    RPC_ASYNC_NOTIFICATION_INFO Info = { { 0 } };
    RPC_STATUS Status;

    ApcBinding = Binding;
    ApcQueued = 0x5555;
    if (WaitForClientExit(Binding))
    {
        if (Mode == APC_REFUSED)
        {
            SetEvent(Target.Go);
            WaitForSingleObject(Target.Thread, INFINITE);
        }
        Info.APC.NotificationRoutine = CountApc;
        Info.APC.hThread = Target.Thread;
        Status = RpcServerSubscribeForNotification(Binding, RpcNotificationClientDisconnect, RpcNotificationTypeApc, &Info);
        ok(Status == RPC_S_OK, "mode %ld: RpcServerSubscribeForNotification returned %ld\n", Mode, Status);
        if (Status == RPC_S_OK)
        {
            Status = RpcServerUnsubscribeForNotification(Binding, RpcNotificationClientDisconnect, &ApcQueued);
            ok(Status == RPC_S_OK, "mode %ld: RpcServerUnsubscribeForNotification returned %ld\n", Mode, Status);
        }
    }
    SetEvent(Finished);
    return 0;
}

static RPC_STATUS CreateLocalBinding(PCWSTR Endpoint, RPC_BINDING_HANDLE *Binding)
{
    RPC_BINDING_HANDLE_TEMPLATE_V1_W Template = { 1 };
    RPC_BINDING_HANDLE_OPTIONS_V1 Options = { 1 };

    Template.ProtocolSequence = RPC_PROTSEQ_LRPC;
    Template.StringEndpoint = (RPC_WSTR)Endpoint;
    Options.ComTimeout = RPC_C_BINDING_DEFAULT_TIMEOUT;
    return RpcBindingCreateW(&Template, NULL, &Options, Binding);
}

static void CallInspect(RPC_BINDING_HANDLE Binding, long Transport, long Tcp)
{
    long Result;

    RpcTryExcept
    {
        Result = Inspect(Binding, Transport, Tcp);
        ok(Result == 0x1234, "the call returned %lx\n", Result);
    }
    RpcExcept(EXCEPTION_EXECUTE_HANDLER)
    {
        ok(0, "the call raised %lx\n", RpcExceptionCode());
    }
    RpcEndExcept;
}

/* Runs in another process, which is terminated during the call. */
static void RunClient(PCSTR Endpoint, PCSTR Mode)
{
    CLIENT_CONTEXT Context = NULL;
    RPC_BINDING_HANDLE Binding = NULL;
    WCHAR EndpointW[64];
    RPC_STATUS Status;

    MultiByteToWideChar(CP_ACP, 0, Endpoint, -1, EndpointW, ARRAYSIZE(EndpointW));
    Status = CreateLocalBinding(EndpointW, &Binding);
    ok(Status == RPC_S_OK, "RpcBindingCreateW returned %ld\n", Status);
    if (Status != RPC_S_OK)
        return;
    Status = RpcBindingBind(NULL, Binding, CallInfo_v1_0_c_ifspec);
    ok(Status == RPC_S_OK, "RpcBindingBind returned %ld\n", Status);
    RpcTryExcept
    {
        if (Mode)
        {
            OpenContext(Binding, &Context);
            WaitForApc(Binding, atoi(Mode));
        }
        else
        {
            WaitForDisconnect(Binding);
        }
    }
    RpcExcept(EXCEPTION_EXECUTE_HANDLER)
    {
        ok(0, "the call raised %lx\n", RpcExceptionCode());
    }
    RpcEndExcept;
    RpcBindingFree(&Binding);
}

static void TestTemplates(void)
{
    RPC_BINDING_HANDLE_TEMPLATE_V1_W Template = { 1 };
    RPC_BINDING_HANDLE Binding = NULL;
    UUID Object = { 0x12345678, 1, 2, { 3, 4, 5, 6, 7, 8, 9, 10 } }, Found;
    RPC_STATUS Status;

    Template.ProtocolSequence = RPC_PROTSEQ_TCP;
    Status = RpcBindingCreateW(&Template, NULL, NULL, &Binding);
    ok(Status == RPC_S_CANNOT_SUPPORT, "TCP: %ld\n", Status);

    Template.ProtocolSequence = RPC_PROTSEQ_LRPC;
    Template.StringEndpoint = (RPC_WSTR)L"LiberNTNoServer";
    Template.Flags = RPC_BHT_OBJECT_UUID_VALID;
    Template.ObjectUuid = Object;
    Status = RpcBindingCreateW(&Template, NULL, NULL, &Binding);
    ok(Status == RPC_S_OK, "RpcBindingCreateW returned %ld\n", Status);
    if (Status != RPC_S_OK)
        return;
    memset(&Found, 0, sizeof(Found));
    Status = RpcBindingInqObject(Binding, &Found);
    ok(Status == RPC_S_OK, "RpcBindingInqObject returned %ld\n", Status);
    ok(!memcmp(&Found, &Object, sizeof(Found)), "wrong object\n");
    Status = RpcBindingBind(NULL, Binding, CallInfo_v1_0_c_ifspec);
    ok(Status == RPC_S_SERVER_UNAVAILABLE, "no server: %ld\n", Status);
    RpcBindingFree(&Binding);
}

/* Without an endpoint only RpcBindingBind may look for a server */
static void TestUnbound(void)
{
    RPC_BINDING_HANDLE Binding = NULL;
    RPC_STATUS Status;
    ULONG Code = RPC_S_OK;

    Status = CreateLocalBinding(NULL, &Binding);
    ok(Status == RPC_S_OK, "RpcBindingCreateW returned %ld\n", Status);
    if (Status != RPC_S_OK)
        return;
    RpcTryExcept
    {
        Inspect(Binding, TRANSPORT_TYPE_LPC, FALSE);
    }
    RpcExcept(EXCEPTION_EXECUTE_HANDLER)
    {
        Code = RpcExceptionCode();
    }
    RpcEndExcept;
    ok(Code != RPC_S_OK && Code != EXCEPTION_ACCESS_VIOLATION, "a handle that was never bound: 0x%lx\n", Code);
    if (is_reactos())
        ok(Code == RPC_S_INVALID_BINDING, "a handle that was never bound: 0x%lx\n", Code);
    RpcBindingFree(&Binding);
}

static void TestMutex(void)
{
    I_RPC_MUTEX Mutex = NULL;

    I_RpcRequestMutex(&Mutex);
    ok(Mutex != NULL, "no mutex\n");
    I_RpcRequestMutex(&Mutex);
    I_RpcClearMutex(Mutex);
    I_RpcClearMutex(Mutex);
    I_RpcDeleteMutex(Mutex);
}

/* Returns TRUE when the server routine has seen the end of the client */
static BOOL RunDisconnect(PCWSTR Endpoint, PCSTR Mode)
{
    PROCESS_INFORMATION Process;
    STARTUPINFOA Startup = { sizeof(Startup) };
    char Command[MAX_PATH + 100];
    HANDLE Handles[2];
    char **Arguments;
    DWORD Wait;
    BOOL Ret;

    ResetEvent(Subscribed);
    ResetEvent(Finished);
    winetest_get_mainargs(&Arguments);
    snprintf(Command, sizeof(Command), "\"%s\" CallInfo %ls %s", Arguments[0], Endpoint, Mode);
    Ret = CreateProcessA(NULL, Command, NULL, NULL, FALSE, 0, NULL, NULL, &Startup, &Process);
    ok(Ret, "CreateProcessA failed: %lu\n", GetLastError());
    if (!Ret)
        return FALSE;

    Handles[0] = Subscribed;
    Handles[1] = Process.hProcess;
    Wait = WaitForMultipleObjects(2, Handles, FALSE, TEST_TIMEOUT);
    ok(Wait == WAIT_OBJECT_0, "the client did not call: %lu\n", Wait);
    TerminateProcess(Process.hProcess, 0);
    if (Wait == WAIT_OBJECT_0)
    {
        Wait = WaitForSingleObject(Finished, 2 * TEST_TIMEOUT);
        ok(Wait == WAIT_OBJECT_0, "the server routine did not end: %lu\n", Wait);
    }
    CloseHandle(Process.hThread);
    CloseHandle(Process.hProcess);
    return Wait == WAIT_OBJECT_0;
}

/* The server may wait for every notification that was reported to it, also after its call. */
static void TestApc(PCWSTR Endpoint, long Mode)
{
    char ModeText[16];
    DWORD Wait;

    memset(&Target, 0, sizeof(Target));
    Target.Alertable = Mode == APC_LATE;
    Target.Go = CreateEventW(NULL, TRUE, FALSE, NULL);
    Target.Thread = CreateThread(NULL, 0, TargetThread, NULL, 0, NULL);
    ok(Target.Thread != NULL, "CreateThread failed: %lu\n", GetLastError());
    if (!Target.Thread)
    {
        CloseHandle(Target.Go);
        return;
    }

    ResetEvent(RunDown);
    snprintf(ModeText, sizeof(ModeText), "%ld", Mode);
    if (RunDisconnect(Endpoint, ModeText))
    {
        /* The APC still waits for its thread. It must not keep the contexts of the client. */
        Wait = WaitForSingleObject(RunDown, TEST_TIMEOUT);
        ok(Wait == WAIT_OBJECT_0, "mode %ld: the context was not run down: %lu\n", Mode, Wait);
        ok(Target.Delivered == 0, "mode %ld: the thread did not wait, but got %ld\n", Mode, Target.Delivered);
        SetEvent(Target.Go);
        WaitForSingleObject(Target.Thread, INFINITE);

        if (is_reactos())
            ok(ApcQueued == (Mode != APC_REFUSED), "mode %ld: %lu notifications\n", Mode, ApcQueued);
        if (Mode == APC_LATE)
        {
            ok(Target.Delivered == (LONG)ApcQueued, "%ld of %lu notifications came\n", Target.Delivered, ApcQueued);
            if (Target.Delivered)
            {
                ok(Target.Argument == (PRPC_ASYNC_STATE)ApcBinding, "argument %p, expected %p\n", Target.Argument, ApcBinding);
                ok(Target.Event == RpcClientDisconnect, "event %d\n", Target.Event);
            }
        }
        else
        {
            ok(Target.Delivered == 0, "mode %ld: %ld notifications came\n", Mode, Target.Delivered);
        }
    }
    else
    {
        SetEvent(Target.Go);
        WaitForSingleObject(Target.Thread, INFINITE);
    }
    CloseHandle(Target.Thread);
    CloseHandle(Target.Go);
}

START_TEST(CallInfo)
{
    RPC_BINDING_HANDLE Binding = NULL;
    RPC_WSTR StringBinding = NULL;
    WCHAR Endpoint[64];
    RPC_STATUS Status;
    unsigned int Value;
    ULONG Code;
    char **Arguments;
    long Mode;
    int Count;

    Count = winetest_get_mainargs(&Arguments);
    if (Count > 2)
    {
        RunClient(Arguments[2], Count > 3 ? Arguments[3] : NULL);
        return;
    }

    Status = RpcServerInqBindingHandle(&Binding);
    ok(Status == RPC_S_NO_CALL_ACTIVE, "no call: %ld\n", Status);
    Status = I_RpcServerInqTransportType(&Value);
    ok(Status == RPC_S_NO_CALL_ACTIVE, "no call: %ld\n", Status);
    TestMutex();
    TestTemplates();
    TestUnbound();

    Subscribed = CreateEventW(NULL, TRUE, FALSE, NULL);
    Finished = CreateEventW(NULL, TRUE, FALSE, NULL);
    RunDown = CreateEventW(NULL, TRUE, FALSE, NULL);
    swprintf(Endpoint, ARRAYSIZE(Endpoint), L"LiberNTCallInfo%lu", GetCurrentProcessId());
    Status = RpcServerUseProtseqEpW((RPC_WSTR)L"ncalrpc", RPC_C_PROTSEQ_MAX_REQS_DEFAULT, (RPC_WSTR)Endpoint, NULL);
    ok(Status == RPC_S_OK, "ncalrpc: %ld\n", Status);
    Status = RpcServerUseProtseqEpW((RPC_WSTR)L"ncacn_ip_tcp", RPC_C_PROTSEQ_MAX_REQS_DEFAULT, (RPC_WSTR)L"53161",
                                    NULL);
    ok(Status == RPC_S_OK, "ncacn_ip_tcp: %ld\n", Status);
    /* A server that wants one address must not listen on all of them. */
    Status = I_RpcServerUseProtseqEp2W((RPC_WSTR)L"127.0.0.1", (RPC_WSTR)L"ncacn_ip_tcp",
                                       RPC_C_PROTSEQ_MAX_REQS_DEFAULT, (RPC_WSTR)L"53163", NULL, NULL);
    ok(Status == RPC_S_CANNOT_SUPPORT, "one address: %ld\n", Status);
    Status = RpcServerRegisterIfEx(s_CallInfo_v1_0_s_ifspec, NULL, NULL, RPC_IF_ALLOW_CALLBACKS_WITH_NO_AUTH,
                                   RPC_C_LISTEN_MAX_CALLS_DEFAULT, NULL);
    ok(Status == RPC_S_OK, "RpcServerRegisterIfEx returned %ld\n", Status);
    Status = RpcServerListen(1, RPC_C_LISTEN_MAX_CALLS_DEFAULT, TRUE);
    ok(Status == RPC_S_OK, "RpcServerListen returned %ld\n", Status);

    Status = CreateLocalBinding(Endpoint, &Binding);
    ok(Status == RPC_S_OK, "RpcBindingCreateW returned %ld\n", Status);
    if (Status == RPC_S_OK)
    {
        Status = RpcBindingBind(NULL, Binding, CallInfo_v1_0_c_ifspec);
        ok(Status == RPC_S_OK, "RpcBindingBind returned %ld\n", Status);
        Value = 0x5555;
        Status = I_RpcBindingIsServerLocal(Binding, &Value);
        ok(Status == RPC_S_OK && Value == TRUE, "local server: %ld, flag %u\n", Status, Value);
        CallInspect(Binding, TRANSPORT_TYPE_LPC, FALSE);
        Status = RpcBindingUnbind(Binding);
        ok(Status == RPC_S_OK, "RpcBindingUnbind returned %ld\n", Status);
        Status = RpcBindingUnbind(Binding);
        ok(Status != RPC_S_OK, "the handle was unbound twice\n");
        Code = RPC_S_OK;
        RpcTryExcept
        {
            Inspect(Binding, TRANSPORT_TYPE_LPC, FALSE);
        }
        RpcExcept(EXCEPTION_EXECUTE_HANDLER)
        {
            Code = RpcExceptionCode();
        }
        RpcEndExcept;
        ok(Code != RPC_S_OK && Code != EXCEPTION_ACCESS_VIOLATION, "a call with an unbound handle: 0x%lx\n", Code);
        if (is_reactos())
            ok(Code == RPC_S_INVALID_BINDING, "a call with an unbound handle: 0x%lx\n", Code);
        Status = RpcBindingBind(NULL, Binding, CallInfo_v1_0_c_ifspec);
        ok(Status == RPC_S_OK, "the second RpcBindingBind returned %ld\n", Status);
        CallInspect(Binding, TRANSPORT_TYPE_LPC, FALSE);
        RpcBindingFree(&Binding);
    }

    Status = RpcStringBindingComposeW(NULL, (RPC_WSTR)L"ncacn_ip_tcp", (RPC_WSTR)L"127.0.0.1", (RPC_WSTR)L"53161",
                                      NULL, &StringBinding);
    ok(Status == RPC_S_OK, "RpcStringBindingComposeW returned %ld\n", Status);
    Status = RpcBindingFromStringBindingW(StringBinding, &Binding);
    ok(Status == RPC_S_OK, "RpcBindingFromStringBindingW returned %ld\n", Status);
    RpcStringFreeW(&StringBinding);
    if (Status == RPC_S_OK)
    {
        CallInspect(Binding, TRANSPORT_TYPE_CN, TRUE);
        RpcBindingFree(&Binding);
    }

    RunDisconnect(Endpoint, "");
    for (Mode = 0; Mode < APC_MODES; Mode++)
        TestApc(Endpoint, Mode);

    Status = RpcMgmtStopServerListening(NULL);
    ok(Status == RPC_S_OK, "RpcMgmtStopServerListening returned %ld\n", Status);
    Status = RpcMgmtWaitServerListen();
    ok(Status == RPC_S_OK, "RpcMgmtWaitServerListen returned %ld\n", Status);
    Status = RpcServerUnregisterIf(s_CallInfo_v1_0_s_ifspec, NULL, TRUE);
    ok(Status == RPC_S_OK, "RpcServerUnregisterIf returned %ld\n", Status);
    CloseHandle(Subscribed);
    CloseHandle(Finished);
    CloseHandle(RunDown);
}
