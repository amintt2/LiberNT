/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Check that a connection outlives its last RPC binding unless the client forbids it
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include <rpc.h>
#include <strsafe.h>

#ifndef RPC_C_OPT_DONT_LINGER
#define RPC_C_OPT_DONT_LINGER 13
#endif

static ULONG CountPipes(void)
{
    ULONG Count = 0, Handles = 0, Value;
    DWORD Flags;

    GetProcessHandleCount(GetCurrentProcess(), &Handles);
    for (Value = 4; Value < 0x4000 && Handles; Value += 4)
    {
        if (!GetHandleInformation(UlongToHandle(Value), &Flags))
            continue;
        Handles--;
        if (GetFileType(UlongToHandle(Value)) == FILE_TYPE_PIPE && GetNamedPipeInfo(UlongToHandle(Value), NULL, NULL, NULL, NULL))
            Count++;
    }
    return Count;
}

static RPC_BINDING_HANDLE Bind(void)
{
    RPC_BINDING_HANDLE Binding = NULL;
    RPC_WSTR String = NULL;

    ok_long(RpcStringBindingComposeW(NULL, (RPC_WSTR)L"ncacn_np", NULL, (RPC_WSTR)L"\\pipe\\ntsvcs", NULL, &String), RPC_S_OK);
    ok_long(RpcBindingFromStringBindingW(String, &Binding), RPC_S_OK);
    RpcStringFreeW(&String);
    return Binding;
}

static void Unbind(RPC_BINDING_HANDLE Binding, BOOL DontLinger)
{
    if (DontLinger)
        ok_long(RpcBindingSetOption(Binding, RPC_C_OPT_DONT_LINGER, TRUE), RPC_S_OK);
    ok_long(RpcBindingFree(&Binding), RPC_S_OK);
}

static void CallServer(BOOL DontLinger)
{
    RPC_BINDING_HANDLE Binding = Bind();

    if (!Binding)
        return;
    ok_long(RpcMgmtIsServerListening(Binding), RPC_S_OK);
    Unbind(Binding, DontLinger);
}

/* Enabling a privilege leaves the user and the logon as they are, and still makes it another identity */
static void ChangeToken(BOOL Enable)
{
    TOKEN_PRIVILEGES Privileges = { 1 };
    HANDLE Token = NULL;

    ok(OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &Token), "error %lu\n", GetLastError());
    Privileges.Privileges[0].Luid.LowPart = 12; /* SE_SYSTEMTIME_PRIVILEGE, a lookup by name would open a connection */
    Privileges.Privileges[0].Attributes = Enable ? SE_PRIVILEGE_ENABLED : 0;
    ok(AdjustTokenPrivileges(Token, FALSE, &Privileges, 0, NULL, NULL), "error %lu\n", GetLastError());
    ok_long(GetLastError(), ERROR_SUCCESS);
    CloseHandle(Token);
}

/* The binding takes an association with an idle connection, and the identity changes before the first call */
static void TestIdentityAtFirstCall(ULONG Before)
{
    RPC_BINDING_HANDLE Binding;

    CallServer(FALSE);
    ok_long(CountPipes(), Before + 1);
    Binding = Bind();
    ok(ImpersonateSelf(SecurityImpersonation), "error %lu\n", GetLastError());
    ok_long(RpcMgmtIsServerListening(Binding), RPC_S_OK);
    ok_long(CountPipes(), Before + 2);
    ok(RevertToSelf(), "error %lu\n", GetLastError());
    Unbind(Binding, TRUE);
    ok_long(CountPipes(), Before);

    CallServer(FALSE);
    Binding = Bind();
    ChangeToken(TRUE);
    ok_long(RpcMgmtIsServerListening(Binding), RPC_S_OK);
    ok_long(CountPipes(), Before + 2);
    ChangeToken(FALSE);
    Unbind(Binding, TRUE);
    ok_long(CountPipes(), Before);
}

static void TestTracking(ULONG Before, ULONG Tracking)
{
    RPC_SECURITY_QOS Qos = { RPC_C_SECURITY_QOS_VERSION, RPC_C_QOS_CAPABILITIES_DEFAULT, Tracking, RPC_C_IMP_LEVEL_IMPERSONATE };
    ULONG Changed = Before + (Tracking == RPC_C_QOS_IDENTITY_DYNAMIC ? 2 : 1);
    RPC_BINDING_HANDLE Binding = Bind();

    ok_long(RpcBindingSetAuthInfoExW(Binding, NULL, RPC_C_AUTHN_LEVEL_NONE, RPC_C_AUTHN_NONE, NULL, RPC_C_AUTHZ_NONE, &Qos), RPC_S_OK);
    ok_long(RpcMgmtIsServerListening(Binding), RPC_S_OK);
    ok_long(CountPipes(), Before + 1);
    ok(ImpersonateSelf(SecurityImpersonation), "error %lu\n", GetLastError());
    ok_long(RpcMgmtIsServerListening(Binding), RPC_S_OK);
    ok_long(CountPipes(), Changed);
    ok(RevertToSelf(), "error %lu\n", GetLastError());
    ok_long(RpcMgmtIsServerListening(Binding), RPC_S_OK);
    ok_long(CountPipes(), Changed);
    Unbind(Binding, TRUE);
    ok_long(CountPipes(), Before);
}

/* A user who comes with a new token for each call must not fill the pool */
static void TestManyIdentities(ULONG Before)
{
    RPC_SECURITY_QOS Qos = { RPC_C_SECURITY_QOS_VERSION, RPC_C_QOS_CAPABILITIES_DEFAULT, RPC_C_QOS_IDENTITY_DYNAMIC, RPC_C_IMP_LEVEL_IMPERSONATE };
    RPC_BINDING_HANDLE Binding = Bind();
    ULONG i;

    ok_long(RpcBindingSetAuthInfoExW(Binding, NULL, RPC_C_AUTHN_LEVEL_NONE, RPC_C_AUTHN_NONE, NULL, RPC_C_AUTHZ_NONE, &Qos), RPC_S_OK);
    for (i = 0; i < 20; i++)
    {
        ChangeToken(!(i & 1));
        ok_long(RpcMgmtIsServerListening(Binding), RPC_S_OK);
    }
    ok(CountPipes() <= Before + 8, "%lu connections\n", CountPipes() - Before);
    Unbind(Binding, TRUE);
    ok_long(CountPipes(), Before);
}

#define CHILD_EXIT_CODE 42

/* The idle connection must not keep a process whose last thread returns without ExitProcess */
static void TestExit(PCSTR Program)
{
    STARTUPINFOA Startup = { sizeof(Startup) };
    PROCESS_INFORMATION Process;
    CHAR CommandLine[MAX_PATH + 32];
    DWORD Start = GetTickCount(), ExitCode = 0, Wait;
    HRESULT hr;
    BOOL Created;

    hr = StringCchPrintfA(CommandLine, ARRAYSIZE(CommandLine), "\"%s\" RpcLinger child", Program);
    ok(hr == S_OK, "the command line does not fit: 0x%08lx\n", hr);
    if (FAILED(hr))
        return;
    Created = CreateProcessA(NULL, CommandLine, NULL, NULL, FALSE, 0, NULL, NULL, &Startup, &Process);
    ok(Created, "error %lu\n", GetLastError());
    if (!Created)
        return;
    Wait = WaitForSingleObject(Process.hProcess, 30000);
    ok_long(Wait, WAIT_OBJECT_0);
    if (Wait != WAIT_OBJECT_0)
    {
        TerminateProcess(Process.hProcess, 1);
        WaitForSingleObject(Process.hProcess, 5000);
    }
    ok(GetExitCodeProcess(Process.hProcess, &ExitCode), "error %lu\n", GetLastError());
    ok_long(ExitCode, CHILD_EXIT_CODE);
    ok(GetTickCount() - Start < 4000, "the process ran for %lu ms\n", GetTickCount() - Start);
    CloseHandle(Process.hThread);
    CloseHandle(Process.hProcess);
}

START_TEST(RpcLinger)
{
    ULONG Before, i;
    char **Arguments;

    if (winetest_get_mainargs(&Arguments) > 2)
    {
        CallServer(FALSE);
        ExitThread(CHILD_EXIT_CODE);
    }

    CallServer(TRUE);
    Before = CountPipes();

    CallServer(FALSE);
    ok_long(CountPipes(), Before + 1);
    for (i = 0; i < 8; i++)
        CallServer(FALSE);
    ok_long(CountPipes(), Before + 1);

    /* The option is for the association, so it also closes the connection that was kept */
    CallServer(TRUE);
    ok_long(CountPipes(), Before);

    ok(ImpersonateSelf(SecurityImpersonation), "error %lu\n", GetLastError());
    CallServer(FALSE);
    ok_long(CountPipes(), Before);
    ok(RevertToSelf(), "error %lu\n", GetLastError());

    CallServer(FALSE);
    ok_long(CountPipes(), Before + 1);
    ok(ImpersonateSelf(SecurityImpersonation), "error %lu\n", GetLastError());
    CallServer(FALSE);
    ok_long(CountPipes(), Before + 1);
    ok(RevertToSelf(), "error %lu\n", GetLastError());
    CallServer(TRUE);
    ok_long(CountPipes(), Before);

    TestIdentityAtFirstCall(Before);
    TestTracking(Before, RPC_C_QOS_IDENTITY_STATIC);
    TestTracking(Before, RPC_C_QOS_IDENTITY_DYNAMIC);
    TestManyIdentities(Before);
    /* The last thread may end before or after the one that waits for idle connections has started */
    for (i = 0; i < 32; i++)
        TestExit(Arguments[0]);
}
