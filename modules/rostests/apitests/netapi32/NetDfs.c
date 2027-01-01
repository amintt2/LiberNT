/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test that the DFS functions never report a success they did not have
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <wine/test.h>
#include <lm.h>
#include <disposable.h>

typedef NET_API_STATUS (WINAPI *PFN_ENUM)(PWSTR, DWORD, DWORD, PBYTE *, PDWORD, PDWORD);
typedef NET_API_STATUS (WINAPI *PFN_GET_INFO)(PWSTR, PWSTR, PWSTR, DWORD, PBYTE *);
typedef NET_API_STATUS (WINAPI *PFN_SET_INFO)(PWSTR, PWSTR, PWSTR, DWORD, PBYTE);
typedef NET_API_STATUS (WINAPI *PFN_ADD)(PWSTR, PWSTR, PWSTR, PWSTR, DWORD);
typedef NET_API_STATUS (WINAPI *PFN_REMOVE)(PWSTR, PWSTR, PWSTR);
typedef NET_API_STATUS (WINAPI *PFN_REMOVE_ROOT)(PWSTR, PWSTR, DWORD);
typedef NET_API_STATUS (WINAPI *PFN_ADD_TARGET)(PWSTR, PWSTR, ULONG, PWSTR, ULONG);
typedef NET_API_STATUS (WINAPI *PFN_VERSION)(int, PWSTR, PVOID *);

/* DFS_INFO_300 of lmdfs.h */
typedef struct _TEST_NAMESPACE
{
    DWORD Flags;
    PWSTR DfsName;
} TEST_NAMESPACE, *PTEST_NAMESPACE;

static HMODULE Module;

/* Every entry has the path of a namespace, inside of the one buffer that the caller frees */
static void CheckNamespaces(PBYTE Buffer, DWORD Count)
{
    PTEST_NAMESPACE Entries = (PTEST_NAMESPACE)Buffer;
    DWORD Index, Size = 0;

    ok(Buffer != NULL && Buffer != (PBYTE)(ULONG_PTR)0x5555, "%lu namespaces in buffer %p\n", Count, Buffer);
    if (Buffer == NULL || Buffer == (PBYTE)(ULONG_PTR)0x5555)
        return;
    ok(NetApiBufferSize(Buffer, &Size) == NERR_Success && Size / sizeof(*Entries) >= Count,
       "%lu namespaces in %lu bytes\n", Count, Size);
    for (Index = 0; Index < Count && Index < Size / sizeof(*Entries); Index++)
    {
        PBYTE Name = (PBYTE)Entries[Index].DfsName;

        ok(Name > Buffer && Name < Buffer + Size, "Namespace %lu has its name at %p\n", Index, Name);
        if (Name > Buffer && Name < Buffer + Size)
            ok(Entries[Index].DfsName[0] == L'\\', "Namespace %lu: %ls\n", Index, Entries[Index].DfsName);
    }
    NetApiBufferFree(Buffer);
}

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
        if (Count != 0)
            CheckNamespaces(Buffer, Count);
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
    NET_API_STATUS Status;
    PBYTE Buffer = NULL;

    Status = GetInfo(Link, NULL, NULL, 3, &Buffer);
    ok(Status != NERR_Success, "NetDfsGetInfo found a link that does not exist\n");
    Status = GetClientInfo(Link, NULL, NULL, 3, &Buffer);
    ok(Status != NERR_Success, "NetDfsGetClientInfo found a link that does not exist\n");
    if (is_reactos())
    {
        Status = GetInfo(Link, NULL, NULL, 300, &Buffer);
        ok(Status == ERROR_INVALID_LEVEL, "Level 300: %lu\n", Status);
    }
}

static void TestVersion(PWSTR Computer)
{
    PFN_VERSION GetVersion = (PFN_VERSION)GetProcAddress(Module, "NetDfsGetSupportedNamespaceVersion");
    NET_API_STATUS Status;
    PVOID Version = NULL;

    ok(GetVersion != NULL, "NetDfsGetSupportedNamespaceVersion is not exported\n");
    if (GetVersion == NULL)
        return;
    Status = GetVersion(1, Computer, &Version);
    ok((Status == NERR_Success) == (Version != NULL), "Version: %lu, %p\n", Status, Version);
    if (Status == NERR_Success)
        NetApiBufferFree(Version);
}

/* All of these have to fail, but a wrong one would change the namespaces of the machine */
static void TestChange(PWSTR Root, PWSTR Link, PWSTR Computer)
{
    PFN_GET_INFO GetInfo = (PFN_GET_INFO)GetProcAddress(Module, "NetDfsGetInfo");
    PFN_SET_INFO SetInfo = (PFN_SET_INFO)GetProcAddress(Module, "NetDfsSetInfo");
    PWSTR Comment = (PWSTR)L"comment";
    PBYTE Buffer = NULL;
    PFN_ADD Add = (PFN_ADD)GetProcAddress(Module, "NetDfsAdd");
    PFN_REMOVE Remove = (PFN_REMOVE)GetProcAddress(Module, "NetDfsRemove");
    PFN_REMOVE_ROOT RemoveRoot = (PFN_REMOVE_ROOT)GetProcAddress(Module, "NetDfsRemoveStdRoot");
    PFN_REMOVE_ROOT RemoveTarget = (PFN_REMOVE_ROOT)GetProcAddress(Module, "NetDfsRemoveRootTarget");
    PFN_ADD_TARGET AddTarget = (PFN_ADD_TARGET)GetProcAddress(Module, "NetDfsAddRootTarget");
    NET_API_STATUS Status;

    if (!IsDisposableMachine())
        return;
    if (GetInfo(Root, NULL, NULL, 1, &Buffer) == NERR_Success)
    {
        NetApiBufferFree(Buffer);
        skip("%ls exists\n", Root);
        return;
    }

    Status = SetInfo(Link, NULL, NULL, 100, (PBYTE)&Comment);
    ok(Status != NERR_Success, "NetDfsSetInfo changed a link that does not exist\n");
    if (is_reactos())
    {
        Status = SetInfo(Link, NULL, NULL, 3, (PBYTE)&Comment);
        ok(Status == ERROR_INVALID_LEVEL, "Level 3: %lu\n", Status);
    }
    Status = Add(Link, Computer, (PWSTR)L"nosuchshare", NULL, 0);
    ok(Status != NERR_Success, "NetDfsAdd added a link to a namespace that does not exist\n");
    Status = Remove(Link, NULL, NULL);
    ok(Status != NERR_Success, "NetDfsRemove removed a link that does not exist\n");
    Status = RemoveRoot(Computer, wcsrchr(Root, L'\\') + 1, 0);
    ok(Status != NERR_Success, "NetDfsRemoveStdRoot removed a root that does not exist\n");

    ok(RemoveTarget != NULL && AddTarget != NULL, "A function is not exported\n");
    if (RemoveTarget == NULL || AddTarget == NULL)
        return;
    Status = RemoveTarget(Root, NULL, 0);
    ok(Status != NERR_Success, "NetDfsRemoveRootTarget removed a root that does not exist\n");
    if (is_reactos())
    {
        Status = AddTarget(Root, NULL, 1, NULL, 5);
        ok(Status == ERROR_INVALID_PARAMETER, "Flags: %lu\n", Status);
    }
}

START_TEST(NetDfs)
{
    WCHAR Computer[MAX_COMPUTERNAME_LENGTH + 1], Root[64], Link[80];
    DWORD Length = _countof(Computer);

    Module = LoadLibraryW(L"netapi32.dll");
    GetComputerNameW(Computer, &Length);
    swprintf(Root, _countof(Root), L"\\\\%ls\\nosuchroot-%lx-%lx", Computer,
             GetCurrentProcessId(), GetTickCount());
    swprintf(Link, _countof(Link), L"%ls\\link", Root);
    TestEnum(Root, Computer);
    TestInfo(Link);
    TestVersion(Computer);
    TestChange(Root, Link, Computer);
}
