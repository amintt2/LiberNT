/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for the process and module functions that kernel32 exports for psapi
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <psapi.h>

static const HANDLE Wrong = (HANDLE)0x1235;

#define FAILS(Call, Error) \
    do { SetLastError(0); ok(!(Call), "%s succeeded\n", #Call); ok(GetLastError() == (Error), "%s: error %lu\n", #Call, GetLastError()); } while (0)

static BOOL CALLBACK OnFileW(PVOID Context, PENUM_PAGE_FILE_INFORMATION Info, LPCWSTR Name)
{
    ok(Info->cb == sizeof(*Info) && Info->TotalSize >= Info->TotalInUse, "size %lu, total %Iu, used %Iu\n", Info->cb, (UINT_PTR)Info->TotalSize, (UINT_PTR)Info->TotalInUse);
    ok(Name && wcschr(Name, L'\\'), "%s\n", wine_dbgstr_w(Name));
    ++*(int *)Context;
    return TRUE;
}

static BOOL CALLBACK OnFileA(PVOID Context, PENUM_PAGE_FILE_INFORMATION Info, LPCSTR Name)
{
    ok(Name && strchr(Name, '\\'), "%s\n", wine_dbgstr_a(Name));
    --*(int *)Context;
    return TRUE;
}

static void TestModules(void)
{
    HMODULE Modules[256], Kernel = GetModuleHandleW(L"kernel32.dll");
    WCHAR Path[MAX_PATH], Name[MAX_PATH];
    char PathA[MAX_PATH], NameA[MAX_PATH];
    DWORD Needed = 0, i, Found = 0;

    ok(K32EnumProcessModules(GetCurrentProcess(), Modules, sizeof(Modules), &Needed), "error %lu\n", GetLastError());
    ok(Modules[0] == GetModuleHandleW(NULL), "the first module is not the program\n");
    for (i = 0; i < min(Needed / sizeof(HMODULE), 256); i++) Found += Modules[i] == Kernel;
    ok_int(Found, 1);
    Found = 0;
    ok(K32EnumProcessModulesEx(GetCurrentProcess(), Modules, sizeof(Modules), &Needed, LIST_MODULES_ALL), "error %lu\n", GetLastError());
    for (i = 0; i < min(Needed / sizeof(HMODULE), 256); i++) Found += Modules[i] == Kernel;
    ok_int(Found, 1);
    FAILS(K32EnumProcessModules(Wrong, Modules, sizeof(Modules), &Needed), ERROR_INVALID_HANDLE);
    FAILS(K32EnumProcessModulesEx(Wrong, Modules, sizeof(Modules), &Needed, LIST_MODULES_ALL), ERROR_INVALID_HANDLE);

    GetModuleFileNameW(Kernel, Path, MAX_PATH);
    ok_int(K32GetModuleFileNameExW(GetCurrentProcess(), Kernel, Name, MAX_PATH), wcslen(Path));
    ok(!_wcsicmp(Name, Path), "%s\n", wine_dbgstr_w(Name));
    ok_int(K32GetModuleBaseNameW(GetCurrentProcess(), Kernel, Name, MAX_PATH), 12);
    ok(!_wcsicmp(Name, L"kernel32.dll"), "%s\n", wine_dbgstr_w(Name));
    GetModuleFileNameA(Kernel, PathA, MAX_PATH);
    ok_int(K32GetModuleFileNameExA(GetCurrentProcess(), Kernel, NameA, MAX_PATH), strlen(PathA));
    ok(!_stricmp(NameA, PathA), "%s\n", NameA);
    ok_int(K32GetModuleBaseNameA(GetCurrentProcess(), Kernel, NameA, MAX_PATH), 12);
    ok(!_stricmp(NameA, "kernel32.dll"), "%s\n", NameA);
    FAILS(K32GetModuleFileNameExW(GetCurrentProcess(), (HMODULE)0x10, Name, MAX_PATH), ERROR_INVALID_HANDLE);
    FAILS(K32GetModuleBaseNameW(Wrong, Kernel, Name, MAX_PATH), ERROR_INVALID_HANDLE);
    FAILS(K32GetModuleBaseNameA(Wrong, Kernel, NameA, MAX_PATH), ERROR_INVALID_HANDLE);

    /* The device form of the path of the module */
    ok(K32GetMappedFileNameA(GetCurrentProcess(), Kernel, NameA, MAX_PATH) > 12, "error %lu\n", GetLastError());
    ok(!_strnicmp(NameA, "\\Device\\", 8) && !_stricmp(NameA + strlen(NameA) - 13, "\\kernel32.dll"), "%s\n", NameA);
    ok(K32GetProcessImageFileNameW(GetCurrentProcess(), Name, MAX_PATH) > 8, "error %lu\n", GetLastError());
    GetModuleFileNameW(NULL, Path, MAX_PATH);
    ok(!_wcsnicmp(Name, L"\\Device\\", 8) && !_wcsicmp(wcsrchr(Name, L'\\'), wcsrchr(Path, L'\\')), "%s\n", wine_dbgstr_w(Name));
    FAILS(K32GetProcessImageFileNameW(Wrong, Name, MAX_PATH), ERROR_INVALID_HANDLE);
}

/* Windows 11 24H2 gives driver addresses only to a caller with this privilege */
static void EnableDebugPrivilege(void)
{
    TOKEN_PRIVILEGES Privileges = { 1, { { { 0 }, SE_PRIVILEGE_ENABLED } } };
    HANDLE Token;

    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES, &Token)) return;
    if (LookupPrivilegeValueW(NULL, L"SeDebugPrivilege", &Privileges.Privileges[0].Luid))
        AdjustTokenPrivileges(Token, FALSE, &Privileges, 0, NULL, NULL);
    CloseHandle(Token);
}

/* Whether the page is in the working set, -1 when that is unknown */
static int IsResident(void *Page)
{
    PSAPI_WORKING_SET_EX_INFORMATION Info = { Page };

    return K32QueryWorkingSetEx(GetCurrentProcess(), &Info, sizeof(Info)) ? (int)Info.VirtualAttributes.Valid : -1;
}

static void TestSystem(void)
{
    DWORD Ids[1024], Needed = 0, i, Found = 0;
    LPVOID Drivers[4];
    WCHAR Name[MAX_PATH];
    char NameA[MAX_PATH];
    PSAPI_WORKING_SET_INFORMATION Small = { 0 }, *Set = NULL;
    ULONG_PTR Entries;
    BOOL Queried = FALSE;
    void *Page = VirtualAlloc(NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    int Files = 0;

    ok(K32EnumProcesses(Ids, sizeof(Ids), &Needed), "error %lu\n", GetLastError());
    ok(Needed % sizeof(DWORD) == 0, "%lu bytes\n", Needed);
    for (i = 0; i < Needed / sizeof(DWORD); i++) Found += Ids[i] == GetCurrentProcessId();
    ok_int(Found, 1);

    /* The kernel is the first driver */
    Drivers[0] = (void *)1;
    ok(K32EnumDeviceDrivers(Drivers, sizeof(Drivers), &Needed), "error %lu\n", GetLastError());
    ok(Drivers[0] != (void *)1 && Needed > sizeof(Drivers), "%p, %lu bytes\n", Drivers[0], Needed);
    if (!Drivers[0])
        skip("The addresses need the debug privilege\n");
    else
    {
        ok(K32GetDeviceDriverBaseNameW(Drivers[0], Name, MAX_PATH) == 12 && !_wcsicmp(Name, L"ntoskrnl.exe"), "%s\n", wine_dbgstr_w(Name));
        ok(K32GetDeviceDriverBaseNameA(Drivers[0], NameA, MAX_PATH) == 12 && !_stricmp(NameA, "ntoskrnl.exe"), "%s\n", NameA);
        ok(K32GetDeviceDriverFileNameW(Drivers[0], Name, MAX_PATH) > 12 && !_wcsicmp(wcsrchr(Name, L'\\'), L"\\ntoskrnl.exe"), "%s\n", wine_dbgstr_w(Name));
        ok(K32GetDeviceDriverFileNameA(Drivers[0], NameA, MAX_PATH) > 12 && !_stricmp(strrchr(NameA, '\\'), "\\ntoskrnl.exe"), "%s\n", NameA);
    }
    FAILS(K32GetDeviceDriverBaseNameW((void *)0x10, Name, MAX_PATH), ERROR_INVALID_HANDLE);
    FAILS(K32GetDeviceDriverFileNameA((void *)0x10, NameA, MAX_PATH), ERROR_INVALID_HANDLE);

    /* A page that was just written is in the working set */
    FAILS(K32QueryWorkingSet(GetCurrentProcess(), &Small, sizeof(Small)), ERROR_BAD_LENGTH);
    ok(Small.NumberOfEntries > 1, "%Iu entries\n", (UINT_PTR)Small.NumberOfEntries);
    ok(Page != NULL, "error %lu\n", GetLastError());
    if (!Page) return;
    *(volatile char *)Page = 1;
    /* The set may grow between two calls */
    for (i = 0, Entries = Small.NumberOfEntries; i < 5 && !Queried; i++, Entries = Set->NumberOfEntries)
    {
        if (Set) HeapFree(GetProcessHeap(), 0, Set);
        Entries += 1000;
        Needed = FIELD_OFFSET(PSAPI_WORKING_SET_INFORMATION, WorkingSetInfo) + Entries * sizeof(PSAPI_WORKING_SET_BLOCK);
        Set = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, Needed);
        ok(Set != NULL, "no memory\n");
        if (!Set) break;
        Queried = K32QueryWorkingSet(GetCurrentProcess(), Set, Needed) && Set->NumberOfEntries <= Entries;
        if (!Queried && GetLastError() != ERROR_BAD_LENGTH) break;
    }
    ok(Queried, "error %lu\n", GetLastError());
    for (i = Found = 0; Queried && i < Set->NumberOfEntries; i++) Found += Set->WorkingSetInfo[i].VirtualPage == (ULONG_PTR)Page >> 12;
    ok_int(Found, 1);
    ok_int(IsResident(Page), 1);
    ok(K32EmptyWorkingSet(GetCurrentProcess()), "error %lu\n", GetLastError());
    ok_int(IsResident(Page), 0);
    ok_int(*(volatile char *)Page, 1);
    FAILS(K32EmptyWorkingSet(Wrong), ERROR_INVALID_HANDLE);
    if (Set) HeapFree(GetProcessHeap(), 0, Set);
    VirtualFree(Page, 0, MEM_RELEASE);

    /* Both character sets have the same page files. Without one this proves nothing. */
    ok(K32EnumPageFilesW(OnFileW, &Files), "error %lu\n", GetLastError());
    if (!Files) skip("No page file\n");
    ok(K32EnumPageFilesA(OnFileA, &Files), "error %lu\n", GetLastError());
    ok_int(Files, 0);
}

START_TEST(ProcessModules)
{
    EnableDebugPrivilege();
    TestModules();
    TestSystem();
}
