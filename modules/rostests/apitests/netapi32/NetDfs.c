/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test that the DFS functions never report a success they did not have
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <wine/test.h>
#include <lm.h>

typedef NET_API_STATUS (WINAPI *PFN_ENUM)(PWSTR, DWORD, DWORD, PBYTE *, PDWORD, PDWORD);
typedef NET_API_STATUS (WINAPI *PFN_GET_INFO)(PWSTR, PWSTR, PWSTR, DWORD, PBYTE *);
typedef NET_API_STATUS (WINAPI *PFN_SET_INFO)(PWSTR, PWSTR, PWSTR, DWORD, PBYTE);
typedef NET_API_STATUS (WINAPI *PFN_ADD)(PWSTR, PWSTR, PWSTR, PWSTR, DWORD);
typedef NET_API_STATUS (WINAPI *PFN_REMOVE)(PWSTR, PWSTR, PWSTR);
typedef NET_API_STATUS (WINAPI *PFN_REMOVE_ROOT)(PWSTR, PWSTR, DWORD);
typedef NET_API_STATUS (WINAPI *PFN_ADD_TARGET)(PWSTR, PWSTR, ULONG, PWSTR, ULONG);
typedef NET_API_STATUS (WINAPI *PFN_VERSION)(int, PWSTR, PVOID *);

static HMODULE Module;

static void TestEnum(PWSTR Root, PWSTR Computer)
{
    PFN_ENUM Enum = (PFN_ENUM)GetProcAddress(Module, "NetDfsEnum");
    NET_API_STATUS Status;
    DWORD Count, Resume = 0;
    PBYTE Buffer;

    Buffer = (PBYTE)(ULONG_PTR)0x5555;
    Count = 77;
    Status = Enum(Root, 1, MAX_PREFERRED_LENGTH, &Buffer, &Count, &Resume);
    ok(Status != NERR_Success, "A namespace that does not exist has %lu entries\n", Count);

    Buffer = (PBYTE)(ULONG_PTR)0x5555;
    Count = 77;
    Resume = 0;
    Status = Enum(Computer, 300, MAX_PREFERRED_LENGTH, &Buffer, &Count, &Resume);
    if (Status == NERR_Success)
    {
        ok(Count == 0 || Buffer != (PBYTE)(ULONG_PTR)0x5555, "%lu namespaces without a buffer\n", Count);
        if (Count != 0)
            NetApiBufferFree(Buffer);
    }
    else
    {
        trace("Namespaces of this computer: %lu\n", Status);
    }

    if (is_reactos())
    {
        Resume = 0;
        Status = Enum(Root, 7, MAX_PREFERRED_LENGTH, &Buffer, &Count, &Resume);
        ok(Status == ERROR_INVALID_LEVEL && Buffer == NULL && Count == 0,
           "Level 7: %lu, %p, %lu\n", Status, Buffer, Count);
        Status = Enum(NULL, 1, MAX_PREFERRED_LENGTH, &Buffer, &Count, &Resume);
        ok(Status == ERROR_INVALID_PARAMETER, "No name: %lu\n", Status);
        Status = Enum((PWSTR)L"\\\\", 1, MAX_PREFERRED_LENGTH, &Buffer, &Count, &Resume);
        ok(Status == ERROR_INVALID_PARAMETER, "No server: %lu\n", Status);
    }
}

static void TestInfo(PWSTR Link)
{
    PFN_GET_INFO GetInfo = (PFN_GET_INFO)GetProcAddress(Module, "NetDfsGetInfo");
    PFN_GET_INFO GetClientInfo = (PFN_GET_INFO)GetProcAddress(Module, "NetDfsGetClientInfo");
    PFN_SET_INFO SetInfo = (PFN_SET_INFO)GetProcAddress(Module, "NetDfsSetInfo");
    PWSTR Comment = (PWSTR)L"comment";
    NET_API_STATUS Status;
    PBYTE Buffer = NULL;

    Status = GetInfo(Link, NULL, NULL, 3, &Buffer);
    ok(Status != NERR_Success, "NetDfsGetInfo found a link that does not exist\n");
    Status = GetClientInfo(Link, NULL, NULL, 3, &Buffer);
    ok(Status != NERR_Success, "NetDfsGetClientInfo found a link that does not exist\n");
    Status = SetInfo(Link, NULL, NULL, 100, (PBYTE)&Comment);
    ok(Status != NERR_Success, "NetDfsSetInfo changed a link that does not exist\n");
    if (is_reactos())
    {
        Status = GetInfo(Link, NULL, NULL, 300, &Buffer);
        ok(Status == ERROR_INVALID_LEVEL, "Level 300: %lu\n", Status);
        Status = SetInfo(Link, NULL, NULL, 3, (PBYTE)&Comment);
        ok(Status == ERROR_INVALID_LEVEL, "Level 3: %lu\n", Status);
    }
}

static void TestChange(PWSTR Root, PWSTR Link, PWSTR Computer)
{
    PFN_ADD Add = (PFN_ADD)GetProcAddress(Module, "NetDfsAdd");
    PFN_REMOVE Remove = (PFN_REMOVE)GetProcAddress(Module, "NetDfsRemove");
    PFN_REMOVE_ROOT RemoveRoot = (PFN_REMOVE_ROOT)GetProcAddress(Module, "NetDfsRemoveStdRoot");
    PFN_REMOVE_ROOT RemoveTarget = (PFN_REMOVE_ROOT)GetProcAddress(Module, "NetDfsRemoveRootTarget");
    PFN_ADD_TARGET AddTarget = (PFN_ADD_TARGET)GetProcAddress(Module, "NetDfsAddRootTarget");
    PFN_VERSION GetVersion = (PFN_VERSION)GetProcAddress(Module, "NetDfsGetSupportedNamespaceVersion");
    NET_API_STATUS Status;
    PVOID Version = NULL;

    Status = Add(Link, Computer, (PWSTR)L"nosuchshare", NULL, 0);
    ok(Status != NERR_Success, "NetDfsAdd added a link to a namespace that does not exist\n");
    Status = Remove(Link, NULL, NULL);
    ok(Status != NERR_Success, "NetDfsRemove removed a link that does not exist\n");
    Status = RemoveRoot(Computer, (PWSTR)L"nosuchroot", 0);
    ok(Status != NERR_Success, "NetDfsRemoveStdRoot removed a root that does not exist\n");

    ok(RemoveTarget != NULL && AddTarget != NULL && GetVersion != NULL, "A function is not exported\n");
    if (RemoveTarget == NULL || AddTarget == NULL || GetVersion == NULL)
        return;
    Status = RemoveTarget(Root, NULL, 0);
    ok(Status != NERR_Success, "NetDfsRemoveRootTarget removed a root that does not exist\n");
    if (is_reactos())
    {
        Status = AddTarget(Root, NULL, 1, NULL, 5);
        ok(Status == ERROR_INVALID_PARAMETER, "Flags: %lu\n", Status);
    }
    Status = GetVersion(1, Computer, &Version);
    ok((Status == NERR_Success) == (Version != NULL), "Version: %lu, %p\n", Status, Version);
    if (Status == NERR_Success)
        NetApiBufferFree(Version);
}

START_TEST(NetDfs)
{
    WCHAR Computer[MAX_COMPUTERNAME_LENGTH + 1], Root[64], Link[80];
    DWORD Length = _countof(Computer);

    Module = LoadLibraryW(L"netapi32.dll");
    GetComputerNameW(Computer, &Length);
    swprintf(Root, _countof(Root), L"\\\\%ls\\nosuchroot", Computer);
    swprintf(Link, _countof(Link), L"%ls\\link", Root);
    TestEnum(Root, Computer);
    TestInfo(Link);
    TestChange(Root, Link, Computer);
}
