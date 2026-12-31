/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the UUID helpers, binding handles and protocol sequences of the RPC runtime
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <rpc.h>
#include <rpcdce.h>

/* The value of the Windows SDK */
#ifndef DCE_C_ERROR_STRING_LEN
#define DCE_C_ERROR_STRING_LEN 256
#endif

#define ok_rpc(Call, Expected) \
    do \
    { \
        RPC_STATUS Status_ = (Call); \
        ok(Status_ == (Expected), "%s: %ld, expected %ld\n", #Call, Status_, (RPC_STATUS)(Expected)); \
    } while (0)

static UUID Low = { 0x00000001, 2, 3, { 4, 5, 6, 7, 8, 9, 10, 11 } };
static UUID High = { 0xf0000001, 2, 3, { 4, 5, 6, 7, 8, 9, 10, 11 } };
static UUID Node = { 0x00000001, 2, 3, { 4, 5, 6, 7, 8, 9, 10, 12 } };

static void TestUuid(void)
{
    UUID Uuid, Copy = Low, Node2;
    ULONG i;
    RPC_STATUS Status = 99;
    unsigned short Hash;

    memset(&Uuid, 0xff, sizeof(Uuid));
    ok_rpc(UuidCreateNil(&Uuid), RPC_S_OK);
    ok_int(UuidIsNil(&Uuid, &Status), TRUE);

    /* The first field is compared without a sign */
    ok_int(UuidCompare(&Low, &Copy, &Status), 0);
    ok_int(Status, RPC_S_OK);
    ok_int(UuidCompare(&Low, &High, &Status), -1);
    ok_int(UuidCompare(&High, &Low, &Status), 1);
    ok_int(UuidCompare(&Low, &Node, &Status), -1);
    ok_int(UuidCompare(NULL, &Uuid, &Status), 0);
    ok_int(UuidCompare(NULL, &Low, &Status), -1);
    ok_int(UuidCompare(&Low, NULL, &Status), 1);

    Status = 99;
    Hash = UuidHash(&Low, &Status);
    ok_int(Status, RPC_S_OK);
    ok_int(UuidHash(&Copy, &Status), Hash);
    /* Two UUIDs can have the same hash, but not all of them */
    for (i = 0, Node2 = Low; i < 64 && UuidHash(&Node2, &Status) == Hash; i++)
        Node2.Data1 = i * 0x01234567 + 2;
    ok(i < 64, "64 UUIDs have the hash %u\n", Hash);
}

static void TestBinding(void)
{
    RPC_BINDING_HANDLE Binding = NULL, Copy = NULL;
    RPC_WSTR Text = NULL;
    UUID Uuid;

    ok_rpc(RpcBindingFromStringBindingW((RPC_WSTR)L"ncalrpc:[uuidtest]", &Binding), RPC_S_OK);
    memset(&Uuid, 0xff, sizeof(Uuid));
    ok_rpc(RpcBindingInqObject(Binding, &Uuid), RPC_S_OK);
    ok(IsEqualGUID(&Uuid, &GUID_NULL), "an object without having been set\n");
    ok_rpc(RpcBindingSetObject(Binding, &Low), RPC_S_OK);
    ok_rpc(RpcBindingInqObject(Binding, &Uuid), RPC_S_OK);
    ok(IsEqualGUID(&Uuid, &Low), "another object\n");

    ok_rpc(RpcBindingCopy(Binding, &Copy), RPC_S_OK);
    ok_rpc(RpcBindingSetObject(Binding, NULL), RPC_S_OK);
    ok_rpc(RpcBindingInqObject(Binding, &Uuid), RPC_S_OK);
    ok(IsEqualGUID(&Uuid, &GUID_NULL), "the object is still there\n");
    ok_rpc(RpcBindingFree(&Binding), RPC_S_OK);
    ok_rpc(RpcBindingToStringBindingW(Copy, &Text), RPC_S_OK);
    ok_wstr((WCHAR *)Text, L"00000001-0002-0003-0405-060708090a0b@ncalrpc:[uuidtest]");
    RpcStringFreeW(&Text);

    /* A null pointer means that the caller does not want the string */
    ok_rpc(RpcBindingToStringBindingA(Copy, NULL), RPC_S_OK);
    ok_rpc(RpcBindingToStringBindingW(Copy, NULL), RPC_S_OK);
    ok_rpc(RpcStringBindingComposeA(NULL, (RPC_CSTR)"ncalrpc", NULL, (RPC_CSTR)"uuidtest", NULL, NULL), RPC_S_OK);
    ok_rpc(RpcStringBindingComposeW(NULL, (RPC_WSTR)L"ncalrpc", NULL, (RPC_WSTR)L"uuidtest", NULL, NULL), RPC_S_OK);
    RpcBindingFree(&Copy);

    ok_rpc(RpcBindingInqObject(NULL, &Uuid), RPC_S_INVALID_BINDING);
    ok_rpc(RpcBindingSetObject(NULL, &Low), RPC_S_INVALID_BINDING);
    ok_rpc(RpcBindingCopy(NULL, &Copy), RPC_S_INVALID_BINDING);
}

static void TestProtocols(void)
{
    RPC_PROTSEQ_VECTORW *Wide = NULL;
    RPC_PROTSEQ_VECTORA *Ansi = NULL;
    BOOL Found = FALSE;
    WCHAR Name[64];
    unsigned int i;

    ok_rpc(RpcNetworkIsProtseqValidW((RPC_WSTR)L"ncalrpc"), RPC_S_OK);
    ok_rpc(RpcNetworkIsProtseqValidW((RPC_WSTR)L"ncacn_ip_tcp"), RPC_S_OK);
    ok_rpc(RpcNetworkIsProtseqValidW((RPC_WSTR)L"foo"), RPC_S_INVALID_RPC_PROTSEQ);

    ok_rpc(RpcNetworkInqProtseqsW(&Wide), RPC_S_OK);
    ok_rpc(RpcNetworkInqProtseqsA(&Ansi), RPC_S_OK);
    ok(Wide && Ansi, "vectors %p and %p\n", Wide, Ansi);
    if (Wide && Ansi)
    {
        ok(Wide->Count == Ansi->Count, "%u and %u sequences\n", Wide->Count, Ansi->Count);
        for (i = 0; i < Wide->Count && i < Ansi->Count; i++)
        {
            MultiByteToWideChar(CP_ACP, 0, (char *)Ansi->Protseq[i], -1, Name, ARRAYSIZE(Name));
            ok(!wcscmp((WCHAR *)Wide->Protseq[i], Name), "sequence %u is %ls and %ls\n", i, (WCHAR *)Wide->Protseq[i], Name);
        }
        for (i = 0; i < Wide->Count; i++)
        {
            ok_rpc(RpcNetworkIsProtseqValidW(Wide->Protseq[i]), RPC_S_OK);
            if (!wcscmp((WCHAR *)Wide->Protseq[i], L"ncacn_ip_tcp")) Found = TRUE;
        }
        ok(Found, "no TCP\n");
        for (Found = FALSE, i = 0; i < Ansi->Count; i++)
            if (!strcmp((char *)Ansi->Protseq[i], "ncacn_ip_tcp")) Found = TRUE;
        ok(Found, "no TCP\n");
    }
    ok_rpc(RpcProtseqVectorFreeW(&Wide), RPC_S_OK);
    ok(Wide == NULL, "the pointer is not cleared\n");
    ok_rpc(RpcProtseqVectorFreeA(&Ansi), RPC_S_OK);
    ok(Ansi == NULL, "the pointer is not cleared\n");
}

static ULONG CountBindings(const WCHAR *Start)
{
    RPC_BINDING_VECTOR *Bindings = NULL;
    ULONG i, Count = 0;
    RPC_WSTR Text;

    if (RpcServerInqBindings(&Bindings) != RPC_S_OK)
        return 0;
    for (i = 0; i < Bindings->Count; i++)
    {
        Text = NULL;
        RpcBindingToStringBindingW(Bindings->BindingH[i], &Text);
        if (Text && wcsstr((WCHAR *)Text, Start)) Count++;
        RpcStringFreeW(&Text);
    }
    RpcBindingVectorFree(&Bindings);
    return Count;
}

/* The documentation has both errors and does not say which one an unknown sequence gives */
static void CheckProtseq(int Line, RPC_STATUS Status)
{
    ok_(__FILE__, Line)(Status == RPC_S_PROTSEQ_NOT_SUPPORTED || Status == RPC_S_INVALID_RPC_PROTSEQ, "status %ld\n", Status);
}
#define ok_protseq(Status) CheckProtseq(__LINE__, Status)

static void TestServer(void)
{
    static RPC_SERVER_INTERFACE Interface =
    {
        sizeof(RPC_SERVER_INTERFACE),
        { { 0x21c0a4d1, 0x77b1, 0x4a5e, { 0x8f, 0x01, 0x6b, 0x2d, 0x3c, 0x4e, 0x5f, 0x60 } }, { 1, 0 } },
        { { 0x8a885d04, 0x1ceb, 0x11c9, { 0x9f, 0xe8, 0x08, 0x00, 0x2b, 0x10, 0x48, 0x60 } }, { 2, 0 } }
    };
    static int Marker;
    RPC_POLICY Policy = { sizeof(Policy) };
    RPC_BINDING_VECTOR *Bindings = NULL;
    RPC_WSTR Text;
    RPC_MGR_EPV *Manager = NULL;
    BOOL Found = FALSE;
    ULONG i, Before;

    ok_rpc(RpcServerRegisterIf2(&Interface, NULL, &Marker, 0, 10, 1000, NULL), RPC_S_OK);
    ok_rpc(RpcServerInqIf(&Interface, NULL, &Manager), RPC_S_OK);
    ok(Manager == (void *)&Marker, "another manager\n");
    ok_rpc(RpcServerUnregisterIf(&Interface, NULL, FALSE), RPC_S_OK);
    ok_rpc(RpcServerInqIf(&Interface, NULL, &Manager), RPC_S_UNKNOWN_IF);
    ok_rpc(RpcServerRegisterIf3(&Interface, NULL, &Marker, 0, 10, 1000, NULL, NULL), RPC_S_OK);
    ok_rpc(RpcServerInqIf(&Interface, NULL, &Manager), RPC_S_OK);
    ok(Manager == (void *)&Marker, "another manager\n");
    ok_rpc(RpcServerUnregisterIf(&Interface, NULL, FALSE), RPC_S_OK);

    /* Dynamic endpoints */
    Before = CountBindings(L"ncalrpc:");
    ok_rpc(RpcServerUseProtseqExA((RPC_CSTR)"ncalrpc", 10, NULL, &Policy), RPC_S_OK);
    ok(CountBindings(L"ncalrpc:") > Before, "no endpoint was made\n");
    ok_rpc(RpcServerUseProtseqW((RPC_WSTR)L"ncalrpc", 10, NULL), RPC_S_OK);
    ok_rpc(RpcServerInqBindings(&Bindings), RPC_S_OK);
    ok(Bindings && Bindings->Count >= 1, "no binding\n");
    RpcBindingVectorFree(&Bindings);

    ok_protseq(RpcServerUseProtseqW((RPC_WSTR)L"foo", 10, NULL));
    ok_protseq(RpcServerUseProtseqExA((RPC_CSTR)"foo", 10, NULL, &Policy));
    ok_protseq(RpcServerUseProtseqEpExA((RPC_CSTR)"foo", 10, (RPC_CSTR)"x", NULL, &Policy));
    ok_protseq(RpcServerUseProtseqEpExW((RPC_WSTR)L"foo", 10, (RPC_WSTR)L"x", NULL, &Policy));
    ok_rpc(RpcServerUseProtseqEpExA((RPC_CSTR)"ncalrpc", 10, (RPC_CSTR)"uuidtest_a", NULL, &Policy), RPC_S_OK);
    ok_rpc(RpcServerUseProtseqEpExW((RPC_WSTR)L"ncalrpc", 10, (RPC_WSTR)L"uuidtest_w", NULL, &Policy), RPC_S_OK);
    ok_rpc(RpcServerInqBindings(&Bindings), RPC_S_OK);
    for (i = 0; Bindings && i < Bindings->Count; i++)
    {
        Text = NULL;
        RpcBindingToStringBindingW(Bindings->BindingH[i], &Text);
        if (Text && wcsstr((WCHAR *)Text, L"[uuidtest_a]")) Found |= 1;
        if (Text && wcsstr((WCHAR *)Text, L"[uuidtest_w]")) Found |= 2;
        RpcStringFreeW(&Text);
    }
    ok_int(Found, 3);
    RpcBindingVectorFree(&Bindings);
}

static LONG Raised;

static LONG CALLBACK OnException(EXCEPTION_POINTERS *Pointers)
{
    Raised = Pointers->ExceptionRecord->ExceptionCode;
    ExitThread(7);
}

static DWORD WINAPI RaiseThread(void *Parameter)
{
    RpcRaiseException(RPC_S_CALL_FAILED);
    return 0;
}

static void TestErrors(void)
{
    WCHAR Text[DCE_C_ERROR_STRING_LEN] = L"", Expected[DCE_C_ERROR_STRING_LEN] = L"";
    void *Handler;
    HANDLE Thread;
    DWORD Code = 0;

    FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, RPC_S_INVALID_BINDING, 0, Expected, DCE_C_ERROR_STRING_LEN, NULL);
    ok_rpc(DceErrorInqTextW(RPC_S_INVALID_BINDING, (RPC_WSTR)Text), RPC_S_OK);
    ok(Text[0] && !wcscmp(Text, Expected), "\"%ls\", expected \"%ls\"\n", Text, Expected);

    Handler = AddVectoredExceptionHandler(1, OnException);
    Thread = CreateThread(NULL, 0, RaiseThread, NULL, 0, NULL);
    WaitForSingleObject(Thread, 10000);
    GetExitCodeThread(Thread, &Code);
    CloseHandle(Thread);
    RemoveVectoredExceptionHandler(Handler);
    ok_int(Code, 7);
    ok_int(Raised, RPC_S_CALL_FAILED);
}

START_TEST(UuidAndBinding)
{
    TestUuid();
    TestBinding();
    TestProtocols();
    TestServer();
    TestErrors();
}
