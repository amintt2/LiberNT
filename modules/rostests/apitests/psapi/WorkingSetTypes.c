/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests which mapping types the working set and the system cache size count
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <psapi.h>
#include <ndk/exfuncs.h>

#define CACHE_FILE_SIZE     (32 * 1024 * 1024)
#define CACHE_VIEW_SIZE     (256 * 1024)

static DWORD PageSize;

#pragma data_seg(".wsdata")
static volatile UCHAR ImageData[3 * 4096] = { 1 };
#pragma data_seg()

static PPSAPI_WORKING_SET_INFORMATION QueryList(HANDLE Process)
{
    PPSAPI_WORKING_SET_INFORMATION List;
    DWORD Size = 1024 * 1024;

    for (;;)
    {
        List = HeapAlloc(GetProcessHeap(), 0, Size);
        if (!List)
            return NULL;
        if (QueryWorkingSet(Process, List, Size))
            return List;
        HeapFree(GetProcessHeap(), 0, List);
        if (GetLastError() != ERROR_BAD_LENGTH || Size >= 256 * 1024 * 1024)
            return NULL;
        Size *= 2;
    }
}

static BOOL FindPage(PPSAPI_WORKING_SET_INFORMATION List, volatile void *Address, PSAPI_WORKING_SET_BLOCK *Block)
{
    ULONG_PTR Index;

    for (Index = 0; Index < List->NumberOfEntries; Index++)
    {
        if (List->WorkingSetInfo[Index].VirtualPage == (ULONG_PTR)Address / PageSize)
        {
            *Block = List->WorkingSetInfo[Index];
            return TRUE;
        }
    }
    return FALSE;
}

static ULONG_PTR CountPrivate(PPSAPI_WORKING_SET_INFORMATION List)
{
    ULONG_PTR Index, Count = 0;

    for (Index = 0; Index < List->NumberOfEntries; Index++)
        Count += !List->WorkingSetInfo[Index].Shared;
    return Count;
}

static void CheckListed(volatile void *Address, BOOL Shared, DWORD Protection, const char *Name)
{
    PPSAPI_WORKING_SET_INFORMATION List = QueryList(GetCurrentProcess());
    PSAPI_WORKING_SET_BLOCK Block;
    BOOL Found;

    ok(List != NULL, "%s: QueryWorkingSet failed with %lu\n", Name, GetLastError());
    if (!List)
        return;
    Found = FindPage(List, Address, &Block);
    ok(Found, "%s: the touched page is not in the working set\n", Name);
    if (Found)
    {
        ok(Block.Shared == Shared, "%s: Shared is %u\n", Name, (UINT)Block.Shared);
        ok(Block.Protection == Protection, "%s: Protection is %#x (not measured on Windows)\n", Name, (UINT)Block.Protection);
    }
    HeapFree(GetProcessHeap(), 0, List);
}

static void CheckNotListed(volatile void *Address, const char *Name)
{
    PPSAPI_WORKING_SET_INFORMATION List = QueryList(GetCurrentProcess());
    PSAPI_WORKING_SET_EX_INFORMATION Info;
    PSAPI_WORKING_SET_BLOCK Block;

    ok(List != NULL, "%s: QueryWorkingSet failed with %lu\n", Name, GetLastError());
    if (!List)
        return;
    ok(!FindPage(List, Address, &Block), "%s: a nonpageable page is in the working set\n", Name);
    HeapFree(GetProcessHeap(), 0, List);

    Info.VirtualAddress = (PVOID)Address;
    Info.VirtualAttributes.Flags = 0;
    if (!QueryWorkingSetEx(GetCurrentProcess(), &Info, sizeof(Info)))
    {
        ok(FALSE, "%s: QueryWorkingSetEx failed with %lu\n", Name, GetLastError());
    }
    else
    {
        ok(Info.VirtualAttributes.Valid, "%s: the page is not valid (not measured on Windows)\n", Name);
        trace("%s: QueryWorkingSetEx Valid %u Shared %u Locked %u LargePage %u\n", Name,
              (UINT)Info.VirtualAttributes.Valid, (UINT)Info.VirtualAttributes.Shared,
              (UINT)Info.VirtualAttributes.Locked, (UINT)Info.VirtualAttributes.LargePage);
    }
}

static BOOL SetPrivilege(LPCWSTR Name, TOKEN_PRIVILEGES *Restore, TOKEN_PRIVILEGES *Previous)
{
    TOKEN_PRIVILEGES Privileges;
    DWORD Size = sizeof(*Previous);
    HANDLE Token;
    BOOL Result;

    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &Token))
        return FALSE;
    if (Restore)
    {
        Result = AdjustTokenPrivileges(Token, FALSE, Restore, 0, NULL, NULL);
    }
    else
    {
        Privileges.PrivilegeCount = 1;
        Privileges.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        Previous->PrivilegeCount = 0;
        Result = LookupPrivilegeValueW(NULL, Name, &Privileges.Privileges[0].Luid) &&
                 AdjustTokenPrivileges(Token, FALSE, &Privileges, sizeof(*Previous), Previous, &Size) &&
                 GetLastError() == ERROR_SUCCESS;
    }
    CloseHandle(Token);
    return Result;
}

static HANDLE CreateTestFile(WCHAR *Path, DWORD Flags)
{
    WCHAR Directory[MAX_PATH - 40];
    LARGE_INTEGER Counter;
    DWORD Length = GetTempPathW(RTL_NUMBER_OF(Directory), Directory);

    if (!Length || Length >= RTL_NUMBER_OF(Directory))
        return INVALID_HANDLE_VALUE;
    QueryPerformanceCounter(&Counter);
    _snwprintf(Path, MAX_PATH, L"%lswst%lx_%lx%lx.tmp", Directory, GetCurrentProcessId(), Counter.HighPart, Counter.LowPart);
    return CreateFileW(Path, GENERIC_READ | GENERIC_WRITE | DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                       CREATE_NEW, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE | Flags, NULL);
}

static void TestPrivate(void)
{
    PUCHAR Base = VirtualAlloc(NULL, PageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);

    ok(Base != NULL, "VirtualAlloc failed with %lu\n", GetLastError());
    if (!Base)
        return;
    *(volatile UCHAR *)Base = 1;
    CheckListed(Base, FALSE, 4, "private");
    VirtualFree(Base, 0, MEM_RELEASE);
}

static void TestImage(void)
{
    volatile UCHAR *Page = (volatile UCHAR *)(((ULONG_PTR)ImageData + PageSize - 1) & ~((ULONG_PTR)PageSize - 1));

    Page[0]++;
    CheckListed(Page, FALSE, 4, "image copy-on-write");
}

static void TestMappedFile(void)
{
    WCHAR Path[MAX_PATH];
    HANDLE File, Mapping;
    PUCHAR View;

    File = CreateTestFile(Path, 0);
    if (File == INVALID_HANDLE_VALUE)
    {
        skip("Cannot create a test file: %lu\n", GetLastError());
        return;
    }
    Mapping = CreateFileMappingW(File, NULL, PAGE_READWRITE, 0, PageSize, NULL);
    ok(Mapping != NULL, "CreateFileMapping failed with %lu\n", GetLastError());
    View = Mapping ? MapViewOfFile(Mapping, FILE_MAP_WRITE, 0, 0, 0) : NULL;
    ok(View != NULL, "MapViewOfFile failed with %lu\n", GetLastError());
    if (View)
    {
        *(volatile UCHAR *)View = 1;
        CheckListed(View, TRUE, 4, "mapped file");
        UnmapViewOfFile(View);
    }
    if (Mapping)
        CloseHandle(Mapping);
    CloseHandle(File);
}

static void TestLargePage(void)
{
    SIZE_T Size = GetLargePageMinimum();
    PUCHAR Base = Size ? VirtualAlloc(NULL, Size, MEM_RESERVE | MEM_COMMIT | MEM_LARGE_PAGES, PAGE_READWRITE) : NULL;

    if (!Base)
    {
        skip("No large page: %lu\n", GetLastError());
        return;
    }
    *(volatile UCHAR *)Base = 1;
    CheckNotListed(Base, "large page (documented, not measured on Windows)");
    VirtualFree(Base, 0, MEM_RELEASE);
}

static void TestAwe(void)
{
    ULONG_PTR Frame, Count = 1;
    PUCHAR Base;

    if (!AllocateUserPhysicalPages(GetCurrentProcess(), &Count, &Frame) || Count != 1)
    {
        skip("No AWE page: %lu\n", GetLastError());
        return;
    }
    Base = VirtualAlloc(NULL, PageSize, MEM_RESERVE | MEM_PHYSICAL, PAGE_READWRITE);
    ok(Base != NULL, "VirtualAlloc(MEM_PHYSICAL) failed with %lu\n", GetLastError());
    if (Base)
    {
        BOOL Mapped = MapUserPhysicalPages(Base, 1, &Frame);

        ok(Mapped, "MapUserPhysicalPages failed with %lu\n", GetLastError());
        if (Mapped)
        {
            *(volatile UCHAR *)Base = 1;
            CheckNotListed(Base, "AWE (documented, not measured on Windows)");
            MapUserPhysicalPages(Base, 1, NULL);
        }
        VirtualFree(Base, 0, MEM_RELEASE);
    }
    FreeUserPhysicalPages(GetCurrentProcess(), &Count, &Frame);
}

static int __cdecl CompareAddress(const void *Left, const void *Right)
{
    ULONG_PTR First = *(const ULONG_PTR *)Left, Second = *(const ULONG_PTR *)Right;

    return (First > Second) - (First < Second);
}

static SIZE_T QueryCommit(HANDLE Process)
{
    PROCESS_MEMORY_COUNTERS_EX Counters;
    BOOL Result = GetProcessMemoryInfo(Process, (PPROCESS_MEMORY_COUNTERS)&Counters, sizeof(Counters));

    ok(Result, "GetProcessMemoryInfo failed with %lu\n", GetLastError());
    return Result ? Counters.PrivateUsage / PageSize : 0;
}

static void ReportPrivatePages(HANDLE Process)
{
    static PSAPI_WORKING_SET_EX_INFORMATION Pages[512];
    PPSAPI_WORKING_SET_INFORMATION List;
    MEMORY_BASIC_INFORMATION Region;
    PUCHAR Address = NULL;
    PULONG_PTR Listed;
    SIZE_T Before, After, Private = 0, InList = 0, Marked = 0, Unlisted = 0, MarkedListed = 0;
    ULONG_PTR Index, ListCount = 0, ListAfter;
    BOOL Complete = TRUE;

    Before = QueryCommit(Process);
    List = QueryList(Process);
    ok(List != NULL, "QueryWorkingSet failed with %lu\n", GetLastError());
    if (!List)
        return;
    Listed = HeapAlloc(GetProcessHeap(), 0, (List->NumberOfEntries + 1) * sizeof(*Listed));
    ok(Listed != NULL, "Out of memory\n");
    if (!Listed)
    {
        HeapFree(GetProcessHeap(), 0, List);
        return;
    }
    for (Index = 0; Index < List->NumberOfEntries; Index++)
    {
        if (!List->WorkingSetInfo[Index].Shared)
            Listed[ListCount++] = List->WorkingSetInfo[Index].VirtualPage;
    }
    HeapFree(GetProcessHeap(), 0, List);
    qsort(Listed, ListCount, sizeof(*Listed), CompareAddress);

    while (VirtualQueryEx(Process, Address, &Region, sizeof(Region)) == sizeof(Region))
    {
        SIZE_T Page = 0, Total = Region.State == MEM_FREE ? 0 : Region.RegionSize / PageSize;
        SIZE_T RegionMarked = 0, RegionUnlisted = 0;

        while (Page < Total)
        {
            DWORD Count = (DWORD)min(Total - Page, RTL_NUMBER_OF(Pages)), Entry;

            for (Entry = 0; Entry < Count; Entry++)
                Pages[Entry].VirtualAddress = (PUCHAR)Region.BaseAddress + (Page + Entry) * PageSize;
            if (!QueryWorkingSetEx(Process, Pages, Count * sizeof(Pages[0])))
            {
                trace("QueryWorkingSetEx failed at %p with %lu\n", Pages[0].VirtualAddress, GetLastError());
                Complete = FALSE;
                break;
            }
            for (Entry = 0; Entry < Count; Entry++)
            {
                PSAPI_WORKING_SET_EX_BLOCK Block = Pages[Entry].VirtualAttributes;
                ULONG_PTR Number = (ULONG_PTR)Pages[Entry].VirtualAddress / PageSize;
                BOOL Found, Mark;

                if (!Block.Valid || Block.Shared)
                    continue;
                Found = bsearch(&Number, Listed, ListCount, sizeof(*Listed), CompareAddress) != NULL;
                Mark = Block.Locked || Block.LargePage;
                Private++;
                InList += Found;
                Marked += Mark;
                MarkedListed += Mark && Found;
                RegionMarked += Mark;
                RegionUnlisted += !Found;
            }
            Page += Count;
        }
        Unlisted += RegionUnlisted;
        if (RegionMarked || RegionUnlisted)
        {
            trace("region %p pages %lu type %#lx protect %#lx: locked or large %lu, not in the list %lu\n",
                  Region.BaseAddress, (ULONG)Total, Region.Type, Region.Protect, (ULONG)RegionMarked,
                  (ULONG)RegionUnlisted);
        }
        if ((PUCHAR)Region.BaseAddress + Region.RegionSize <= Address)
            break;
        Address = (PUCHAR)Region.BaseAddress + Region.RegionSize;
    }

    List = QueryList(Process);
    ListAfter = List ? CountPrivate(List) : 0;
    if (List)
        HeapFree(GetProcessHeap(), 0, List);
    After = QueryCommit(Process);
    trace("private list %lu -> %lu, commit %lu -> %lu\n", (ULONG)ListCount, (ULONG)ListAfter, (ULONG)Before,
          (ULONG)After);
    trace("valid private %lu, listed %lu, not listed %lu, locked or large %lu, of these listed %lu\n", (ULONG)Private,
          (ULONG)InList, (ULONG)Unlisted, (ULONG)Marked, (ULONG)MarkedListed);
    ok(Complete, "The scan is incomplete, do not use its counts\n");
    if (Before != After || ListCount != ListAfter || InList != ListCount)
        skip("The process changed during the scan, run again while it is idle\n");
    else
        ok(ListCount <= Before, "%lu private pages exceed the commit of %lu pages\n", (ULONG)ListCount, (ULONG)Before);
    HeapFree(GetProcessHeap(), 0, Listed);
}

static void CheckPrivateAgainstCommit(HANDLE Process)
{
    PPSAPI_WORKING_SET_INFORMATION List = QueryList(Process);
    PROCESS_MEMORY_COUNTERS_EX Counters;
    ULONG_PTR Private;
    BOOL Result;

    ok(List != NULL, "QueryWorkingSet failed with %lu\n", GetLastError());
    if (!List)
        return;
    Private = CountPrivate(List);
    Result = GetProcessMemoryInfo(Process, (PPROCESS_MEMORY_COUNTERS)&Counters, sizeof(Counters));
    ok(Result, "GetProcessMemoryInfo failed with %lu\n", GetLastError());
    if (Result)
    {
        trace("working set %lu pages, listed %lu, private %lu, private commit %lu\n",
              (ULONG)(Counters.WorkingSetSize / PageSize), (ULONG)List->NumberOfEntries, (ULONG)Private,
              (ULONG)(Counters.PrivateUsage / PageSize));
        ok(Private <= Counters.PrivateUsage / PageSize, "%lu private pages exceed the commit of %lu pages\n",
           (ULONG)Private, (ULONG)(Counters.PrivateUsage / PageSize));
    }
    HeapFree(GetProcessHeap(), 0, List);
}

START_TEST(WorkingSetTypes)
{
    TOKEN_PRIVILEGES Previous;
    SYSTEM_INFO System;
    HANDLE Process;
    BOOL Enabled;
    char **Arguments;
    int Count = winetest_get_mainargs(&Arguments);

    GetSystemInfo(&System);
    PageSize = System.dwPageSize;

    if (Count >= 3)
    {
        Process = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, strtoul(Arguments[2], NULL, 0));
        ok(Process != NULL, "OpenProcess failed with %lu\n", GetLastError());
        if (Process)
        {
            ReportPrivatePages(Process);
            CloseHandle(Process);
        }
        return;
    }

    Enabled = SetPrivilege(L"SeLockMemoryPrivilege", NULL, &Previous);
    if (!Enabled)
        trace("SeLockMemoryPrivilege is not held, large pages and AWE are skipped\n");
    TestPrivate();
    TestImage();
    TestMappedFile();
    TestLargePage();
    TestAwe();
    if (Enabled && Previous.PrivilegeCount != 0)
        ok(SetPrivilege(NULL, &Previous, NULL), "Cannot restore the privilege: %lu\n", GetLastError());
    CheckPrivateAgainstCommit(GetCurrentProcess());
}

static BOOL QueryFileCache(SYSTEM_FILECACHE_INFORMATION *Info)
{
    NTSTATUS Status = NtQuerySystemInformation(SystemFileCacheInformation, Info, sizeof(*Info), NULL);

    ok(NT_SUCCESS(Status), "SystemFileCacheInformation failed with %#lx\n", Status);
    return NT_SUCCESS(Status);
}

START_TEST(SystemCacheSize)
{
    SYSTEM_FILECACHE_INFORMATION Before, After;
    PERFORMANCE_INFORMATION Performance;
    WCHAR Path[MAX_PATH];
    HANDLE File, Cached;
    LARGE_INTEGER Offset;
    PUCHAR Buffer;
    DWORD Done, Position;
    BOOL Result = TRUE;
    UCHAR Byte;

    Result = GetPerformanceInfo(&Performance, sizeof(Performance));
    ok(Result, "GetPerformanceInfo failed with %lu\n", GetLastError());
    if (Result)
    {
        ok(Performance.SystemCache != 0, "SystemCache is 0\n");
        ok(Performance.SystemCache <= Performance.PhysicalTotal, "SystemCache %lu exceeds the %lu physical pages\n",
           (ULONG)Performance.SystemCache, (ULONG)Performance.PhysicalTotal);
    }

    Buffer = VirtualAlloc(NULL, 1024 * 1024, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    File = Buffer ? CreateTestFile(Path, FILE_FLAG_NO_BUFFERING) : INVALID_HANDLE_VALUE;
    if (File == INVALID_HANDLE_VALUE)
    {
        skip("Cannot create a test file: %lu\n", GetLastError());
        if (Buffer)
            VirtualFree(Buffer, 0, MEM_RELEASE);
        return;
    }
    Result = TRUE;
    for (Position = 0; Result && Position < CACHE_FILE_SIZE; Position += Done)
        Result = WriteFile(File, Buffer, 1024 * 1024, &Done, NULL) && Done == 1024 * 1024;

    Cached = CreateFileW(Path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                         OPEN_EXISTING, FILE_FLAG_RANDOM_ACCESS, NULL);
    if (!Result || Cached == INVALID_HANDLE_VALUE)
    {
        skip("Cannot prepare the test file: %lu\n", GetLastError());
    }
    else if (QueryFileCache(&Before))
    {
        for (Position = 0; Result && Position < CACHE_FILE_SIZE; Position += CACHE_VIEW_SIZE)
        {
            Offset.QuadPart = Position;
            Done = 0;
            Result = SetFilePointerEx(Cached, Offset, NULL, FILE_BEGIN) && ReadFile(Cached, &Byte, 1, &Done, NULL) &&
                     Done == 1;
        }
        ok(Result, "Cached read at %lu returned %lu bytes, error %lu\n", Position, Done, GetLastError());
        if (QueryFileCache(&After))
        {
            trace("One byte in each of %lu views: cache %lu -> %lu pages, with standby %lu -> %lu (whole system)\n",
                  (ULONG)(CACHE_FILE_SIZE / CACHE_VIEW_SIZE), (ULONG)(Before.CurrentSize / PAGE_SIZE),
                  (ULONG)(After.CurrentSize / PAGE_SIZE), (ULONG)Before.CurrentSizeIncludingTransitionInPages,
                  (ULONG)After.CurrentSizeIncludingTransitionInPages);
            ok(After.CurrentSize != 0, "The cache is empty after cached reads (not measured on Windows)\n");
        }
    }
    if (Cached != INVALID_HANDLE_VALUE)
        CloseHandle(Cached);
    CloseHandle(File);
    VirtualFree(Buffer, 0, MEM_RELEASE);
}
