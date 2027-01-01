/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test requests for a procedure behind the end of a dispatch table
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include <apitest.h>
#define COBJMACROS
#define CONST_VTABLE
#include <objbase.h>
#include <rpcproxy.h>

#define PROCEDURE_COUNT 2
#define METHOD_COUNT 5
#define GUARD_TIMEOUT 10000

static volatile LONG InsideCalls, OutsideCalls;

static void __RPC_STUB InsideProcedure(PRPC_MESSAGE Message)
{
    InterlockedIncrement(&InsideCalls);
    Message->BufferLength = 0;
    I_RpcGetBuffer(Message);
}

static void __RPC_STUB OutsideProcedure(PRPC_MESSAGE Message)
{
    InterlockedIncrement(&OutsideCalls);
    Message->BufferLength = 0;
    I_RpcGetBuffer(Message);
}

/* The entry behind the count is what an unchecked request would call */
static RPC_DISPATCH_FUNCTION Procedures[PROCEDURE_COUNT + 1] = { InsideProcedure, InsideProcedure, OutsideProcedure };
static RPC_DISPATCH_TABLE DispatchTable = { PROCEDURE_COUNT, Procedures };

#define TEST_INTERFACE { { 0x5b0f5a9e, 0x6c1d, 0x4d0b, { 0x9a, 0x41, 0x27, 0x83, 0x1e, 0x5c, 0x70, 0xd4 } }, { 1, 0 } }
#define NDR_SYNTAX { { 0x8a885d04, 0x1ceb, 0x11c9, { 0x9f, 0xe8, 0x08, 0x00, 0x2b, 0x10, 0x48, 0x60 } }, { 2, 0 } }

static RPC_SERVER_INTERFACE ServerInterface =
{
    sizeof(RPC_SERVER_INTERFACE), TEST_INTERFACE, NDR_SYNTAX, &DispatchTable
};
static RPC_CLIENT_INTERFACE ClientInterface =
{
    sizeof(RPC_CLIENT_INTERFACE), TEST_INTERFACE, NDR_SYNTAX
};

static RPC_STATUS Request(RPC_BINDING_HANDLE Binding, ULONG Procedure)
{
    RPC_MESSAGE Message = { 0 };
    RPC_STATUS Status;

    Message.Handle = Binding;
    Message.DataRepresentation = NDR_LOCAL_DATA_REPRESENTATION;
    Message.ProcNum = Procedure;
    Message.RpcInterfaceInformation = &ClientInterface;
    Status = I_RpcGetBuffer(&Message);
    ok(Status == RPC_S_OK, "I_RpcGetBuffer returned %ld\n", Status);
    if (Status != RPC_S_OK)
        return Status;
    Status = I_RpcSendReceive(&Message);
    if (Status == RPC_S_OK)
        I_RpcFreeBuffer(&Message);
    return Status;
}

static DWORD WINAPI Unregister(PVOID Parameter)
{
    return RpcServerUnregisterIf(&ServerInterface, NULL, TRUE);
}

static void TestServer(void)
{
    WCHAR Endpoint[64];
    RPC_BINDING_HANDLE Binding = NULL;
    RPC_WSTR String = NULL;
    RPC_STATUS Status;
    HANDLE Thread;
    DWORD Wait, Result = MAXDWORD;

    _snwprintf(Endpoint, _countof(Endpoint), L"DispatchBounds_%lu", GetCurrentProcessId());
    Status = RpcServerUseProtseqEpW((RPC_WSTR)L"ncalrpc", RPC_C_PROTSEQ_MAX_REQS_DEFAULT, (RPC_WSTR)Endpoint, NULL);
    ok(Status == RPC_S_OK, "RpcServerUseProtseqEpW returned %ld\n", Status);
    if (Status != RPC_S_OK)
        return;
    Status = RpcServerRegisterIfEx(&ServerInterface, NULL, NULL, RPC_IF_AUTOLISTEN, RPC_C_LISTEN_MAX_CALLS_DEFAULT,
                                   NULL);
    ok(Status == RPC_S_OK, "RpcServerRegisterIfEx returned %ld\n", Status);
    if (Status != RPC_S_OK)
        return;

    Status = RpcStringBindingComposeW(NULL, (RPC_WSTR)L"ncalrpc", NULL, (RPC_WSTR)Endpoint, NULL, &String);
    ok(Status == RPC_S_OK, "RpcStringBindingComposeW returned %ld\n", Status);
    Status = RpcBindingFromStringBindingW(String, &Binding);
    ok(Status == RPC_S_OK, "RpcBindingFromStringBindingW returned %ld\n", Status);
    RpcStringFreeW(&String);

    if (Status == RPC_S_OK)
    {
        Status = Request(Binding, PROCEDURE_COUNT - 1);
        ok(Status == RPC_S_OK, "The last procedure returned %ld\n", Status);
        ok(InsideCalls == 1, "%ld calls\n", InsideCalls);

        Status = Request(Binding, PROCEDURE_COUNT);
        ok(Status == RPC_S_PROCNUM_OUT_OF_RANGE, "The procedure behind the table returned %ld\n", Status);
        ok(OutsideCalls == 0, "The entry behind the table was called\n");

        Status = Request(Binding, 0);
        ok(Status == RPC_S_OK, "A request after the refused one returned %ld\n", Status);
        ok(InsideCalls == 2, "%ld calls\n", InsideCalls);
        RpcBindingFree(&Binding);
    }

    /* This waits for ever when the refused request still holds the interface */
    Thread = CreateThread(NULL, 0, Unregister, NULL, 0, NULL);
    ok(Thread != NULL, "CreateThread failed: %lu\n", GetLastError());
    if (!Thread)
        return;
    Wait = WaitForSingleObject(Thread, GUARD_TIMEOUT);
    ok(Wait == WAIT_OBJECT_0, "The interface is still in use: %lu\n", Wait);
    if (Wait == WAIT_OBJECT_0)
    {
        GetExitCodeThread(Thread, &Result);
        ok(Result == RPC_S_OK, "RpcServerUnregisterIf returned %lu\n", Result);
    }
    CloseHandle(Thread);
}

static ULONG StubCalls, WrongStubCalls;

static void __RPC_STUB InsideMethod(IRpcStubBuffer *This, IRpcChannelBuffer *Channel, PRPC_MESSAGE Message,
                                    DWORD *Phase)
{
    StubCalls++;
}

static void __RPC_STUB OutsideMethod(IRpcStubBuffer *This, IRpcChannelBuffer *Channel, PRPC_MESSAGE Message,
                                     DWORD *Phase)
{
    WrongStubCalls++;
}

/* Three entries for IUnknown, two methods and one entry behind the table */
static const PRPC_STUB_FUNCTION Methods[METHOD_COUNT + 1] =
{
    OutsideMethod, OutsideMethod, OutsideMethod, InsideMethod, InsideMethod, OutsideMethod
};

static void TestStub(void)
{
    static const HRESULT Refused = __HRESULT_FROM_WIN32(RPC_S_PROCNUM_OUT_OF_RANGE);
    CInterfaceStubVtbl Vtbl = { { &IID_IPersist, NULL, METHOD_COUNT, Methods } };
    CStdStubBuffer Stub = { 0 };
    ULONG Method;

    Stub.lpVtbl = &Vtbl.Vtbl;
    Stub.RefCount = 1;
    for (Method = 0; Method <= METHOD_COUNT; Method++)
    {
        BOOL Inside = Method >= 3 && Method < METHOD_COUNT;
        RPCOLEMESSAGE Message = { 0 };
        HRESULT hr;

        StubCalls = WrongStubCalls = 0;
        Message.iMethod = Method;
        hr = CStdStubBuffer_Invoke((IRpcStubBuffer *)&Stub, &Message, NULL);
        if (Inside)
            ok(hr == S_OK, "Method %lu returned %#lx\n", Method, hr);
        else
            ok(FAILED(hr), "Method %lu returned %#lx\n", Method, hr);
        if (!Inside && hr != Refused)
            trace("Method %lu is refused with %#lx\n", Method, hr);
        ok(StubCalls == (Inside ? 1 : 0), "Method %lu: %lu calls\n", Method, StubCalls);
        ok(WrongStubCalls == 0, "Method %lu called an entry outside the table\n", Method);
    }
}

START_TEST(DispatchBounds)
{
    TestServer();
    TestStub();
}
