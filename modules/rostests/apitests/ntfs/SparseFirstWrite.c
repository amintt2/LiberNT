/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Check that the first write to an empty sparse file allocates only what it writes
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <winioctl.h>
#include <tempfile.h>

#define GAP (16 * 1024 * 1024)
#define DATA_SIZE 0x10000

static LONGLONG AllocatedSize(PCWSTR Name)
{
    ULARGE_INTEGER Size;

    SetLastError(NO_ERROR);
    Size.LowPart = GetCompressedFileSizeW(Name, &Size.HighPart);
    ok(Size.LowPart != INVALID_FILE_SIZE || GetLastError() == NO_ERROR, "GetCompressedFileSizeW failed with %lu\n", GetLastError());
    return Size.QuadPart;
}

static void TestWrite(BOOL Sparse, DWORD Flags)
{
    WCHAR Name[MAX_PATH];
    FILE_ALLOCATED_RANGE_BUFFER Query = { { { 0 } } }, Ranges[4];
    FILE_STANDARD_INFO Info;
    LARGE_INTEGER Offset;
    LONGLONG Allocated;
    PUCHAR Data;
    HANDLE File;
    DWORD Size;
    ULONG i;

    if (!CreateTestFile(L"spr", Name))
        return;
    Data = VirtualAlloc(NULL, DATA_SIZE, MEM_COMMIT, PAGE_READWRITE);
    File = CreateFileW(Name, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, Flags, NULL);
    ok(Data != NULL && File != INVALID_HANDLE_VALUE, "error %lu\n", GetLastError());
    if (!Data || File == INVALID_HANDLE_VALUE)
    {
        if (File != INVALID_HANDLE_VALUE)
            CloseHandle(File);
        if (Data)
            VirtualFree(Data, 0, MEM_RELEASE);
        DeleteFileW(Name);
        return;
    }
    if (Sparse)
        ok(DeviceIoControl(File, FSCTL_SET_SPARSE, NULL, 0, NULL, 0, &Size, NULL), "error %lu\n", GetLastError());

    memset(Data, 0x5a, DATA_SIZE);
    Offset.QuadPart = GAP;
    ok(SetFilePointerEx(File, Offset, NULL, FILE_BEGIN), "error %lu\n", GetLastError());
    ok(WriteFile(File, Data, DATA_SIZE, &Size, NULL) && Size == DATA_SIZE, "error %lu\n", GetLastError());
    ok(FlushFileBuffers(File), "error %lu\n", GetLastError());

    ok(GetFileInformationByHandleEx(File, FileStandardInfo, &Info, sizeof(Info)), "error %lu\n", GetLastError());
    ok(Info.EndOfFile.QuadPart == GAP + DATA_SIZE, "size %I64d\n", Info.EndOfFile.QuadPart);
    Allocated = AllocatedSize(Name);
    if (Sparse)
    {
        ok(Allocated == DATA_SIZE, "%I64d bytes allocated\n", Allocated);
        ok(Info.AllocationSize.QuadPart == DATA_SIZE, "%I64d bytes allocated\n", Info.AllocationSize.QuadPart);
        Query.Length.QuadPart = GAP + DATA_SIZE;
        ok(DeviceIoControl(File, FSCTL_QUERY_ALLOCATED_RANGES, &Query, sizeof(Query), Ranges, sizeof(Ranges), &Size, NULL),
           "error %lu\n", GetLastError());
        ok(Size == sizeof(Ranges[0]) && Ranges[0].FileOffset.QuadPart == GAP && Ranges[0].Length.QuadPart == DATA_SIZE,
           "%lu ranges, the first %I64d bytes at %I64d\n", (ULONG)(Size / sizeof(Ranges[0])),
           Ranges[0].Length.QuadPart, Ranges[0].FileOffset.QuadPart);
    }
    else
    {
        ok(Allocated >= GAP + DATA_SIZE, "%I64d bytes allocated\n", Allocated);
    }

    Offset.QuadPart = GAP - DATA_SIZE / 2;
    Offset.QuadPart &= ~(LONGLONG)0xffff;
    ok(SetFilePointerEx(File, Offset, NULL, FILE_BEGIN), "error %lu\n", GetLastError());
    ok(ReadFile(File, Data, DATA_SIZE, &Size, NULL) && Size == DATA_SIZE, "error %lu\n", GetLastError());
    for (i = 0; i < DATA_SIZE && !Data[i]; i++);
    ok(i == DATA_SIZE, "byte %lu of the gap is 0x%02x\n", i, Data[i % DATA_SIZE]);
    ok(ReadFile(File, Data, DATA_SIZE, &Size, NULL) && Size == DATA_SIZE, "error %lu\n", GetLastError());
    for (i = 0; i < DATA_SIZE && Data[i] == 0x5a; i++);
    ok(i == DATA_SIZE, "byte %lu of the data is 0x%02x\n", i, Data[i % DATA_SIZE]);

    CloseHandle(File);
    VirtualFree(Data, 0, MEM_RELEASE);
    ok(DeleteFileW(Name), "error %lu\n", GetLastError());
}

/* The volume named NTFSTEST is small enough to be written full */
static BOOL FindSmallVolume(PWSTR Root)
{
    WCHAR Label[MAX_PATH + 1], FileSystem[MAX_PATH + 1];
    ULARGE_INTEGER Available;

    for (Root[0] = L'C'; Root[0] <= L'Z'; Root[0]++)
    {
        if (GetVolumeInformationW(Root, Label, ARRAYSIZE(Label), NULL, NULL, NULL, FileSystem, ARRAYSIZE(FileSystem)) &&
            !wcscmp(Label, L"NTFSTEST") && !wcscmp(FileSystem, L"NTFS") &&
            GetDiskFreeSpaceExW(Root, &Available, NULL, NULL))
            return Available.QuadPart > 2 * GAP && Available.QuadPart < 0x20000000;
    }
    return FALSE;
}

static void CheckEmptyFile(int Line, HANDLE File, PCWSTR Name)
{
    BY_HANDLE_FILE_INFORMATION Info;
    FILE_STANDARD_INFO Standard;
    LONGLONG Allocated;

    ok_(__FILE__, Line)(GetFileInformationByHandle(File, &Info), "error %lu\n", GetLastError());
    ok_(__FILE__, Line)(Info.dwFileAttributes & FILE_ATTRIBUTE_SPARSE_FILE, "attributes 0x%lx\n", Info.dwFileAttributes);
    ok_(__FILE__, Line)(GetFileInformationByHandleEx(File, FileStandardInfo, &Standard, sizeof(Standard)), "error %lu\n", GetLastError());
    ok_(__FILE__, Line)(Standard.EndOfFile.QuadPart == 0, "size %I64d\n", Standard.EndOfFile.QuadPart);
    ok_(__FILE__, Line)(Standard.AllocationSize.QuadPart == 0, "%I64d bytes allocated\n", Standard.AllocationSize.QuadPart);
    Allocated = AllocatedSize(Name);
    ok_(__FILE__, Line)(Allocated == 0, "%I64d bytes allocated\n", Allocated);
}

/* Takes all free clusters, also those that the volume does not report as free */
static HANDLE FillVolume(PCWSTR Name)
{
    LARGE_INTEGER End = { { 0 } }, Next;
    LONGLONG Step;
    HANDLE File;

    File = CreateFileW(Name, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_FLAG_DELETE_ON_CLOSE, NULL);
    ok(File != INVALID_HANDLE_VALUE, "%ls: error %lu\n", Name, GetLastError());
    if (File == INVALID_HANDLE_VALUE)
        return File;
    for (Step = 4 * GAP; Step >= 512;)
    {
        Next.QuadPart = End.QuadPart + Step;
        if (SetFilePointerEx(File, Next, NULL, FILE_BEGIN) && SetEndOfFile(File))
            End = Next;
        else
            Step /= 2;
    }
    ok(GetLastError() == ERROR_DISK_FULL, "error %lu\n", GetLastError());
    return File;
}

/* A write that does not fit leaves the file empty and sparse, so a small write after it takes up one cluster */
static void TestDiskFull(PCWSTR Root)
{
    WCHAR Name[MAX_PATH], FillerName[MAX_PATH];
    HANDLE File, Filler;
    LARGE_INTEGER Offset;
    LONGLONG Allocated;
    PUCHAR Data;
    DWORD Size;
    BOOL Ret;

    _snwprintf(Name, ARRAYSIZE(Name), L"%sSparseFull.tmp", Root);
    _snwprintf(FillerName, ARRAYSIZE(FillerName), L"%sFiller.tmp", Root);
    Data = VirtualAlloc(NULL, DATA_SIZE, MEM_COMMIT, PAGE_READWRITE);
    File = CreateFileW(Name, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_NEW, FILE_FLAG_NO_BUFFERING, NULL);
    ok(Data != NULL && File != INVALID_HANDLE_VALUE, "%ls: error %lu\n", Name, GetLastError());
    Filler = Data && File != INVALID_HANDLE_VALUE ? FillVolume(FillerName) : INVALID_HANDLE_VALUE;
    if (Filler != INVALID_HANDLE_VALUE)
    {
        ok(DeviceIoControl(File, FSCTL_SET_SPARSE, NULL, 0, NULL, 0, &Size, NULL), "error %lu\n", GetLastError());
        Offset.QuadPart = GAP;
        ok(SetFilePointerEx(File, Offset, NULL, FILE_BEGIN), "error %lu\n", GetLastError());
        SetLastError(0xdeadbeef);
        Ret = WriteFile(File, Data, DATA_SIZE, &Size, NULL);
        ok(!Ret && GetLastError() == ERROR_DISK_FULL, "returned %d, error %lu\n", Ret, GetLastError());
        CheckEmptyFile(__LINE__, File, Name);
        CloseHandle(File);

        File = CreateFileW(Name, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
        ok(File != INVALID_HANDLE_VALUE, "error %lu\n", GetLastError());
        CheckEmptyFile(__LINE__, File, Name);
        CloseHandle(Filler);
        ok(SetFilePointerEx(File, Offset, NULL, FILE_BEGIN), "error %lu\n", GetLastError());
        ok(WriteFile(File, "abcd", 4, &Size, NULL) && Size == 4, "error %lu\n", GetLastError());
        ok(FlushFileBuffers(File), "error %lu\n", GetLastError());
        Allocated = AllocatedSize(Name);
        ok(Allocated > 0 && Allocated <= DATA_SIZE, "%I64d bytes allocated\n", Allocated);
    }
    /* Only files that this run created get here */
    if (File != INVALID_HANDLE_VALUE)
    {
        CloseHandle(File);
        ok(DeleteFileW(Name), "error %lu\n", GetLastError());
    }
    if (Data)
        VirtualFree(Data, 0, MEM_RELEASE);
}

START_TEST(SparseFirstWrite)
{
    WCHAR Path[MAX_PATH], FileSystem[16], Small[] = L"?:\\";
    WCHAR Root[MAX_PATH];

    if (FindSmallVolume(Small))
        TestDiskFull(Small);
    else
        skip("No small NTFS volume with the label NTFSTEST\n");

    GetTempPathW(ARRAYSIZE(Path), Path);
    if (!GetVolumePathNameW(Path, Root, ARRAYSIZE(Root)) ||
        !GetVolumeInformationW(Root, NULL, 0, NULL, NULL, NULL, FileSystem, ARRAYSIZE(FileSystem)) ||
        _wcsicmp(FileSystem, L"NTFS"))
    {
        skip("The temporary folder is not on NTFS\n");
        return;
    }
    TestWrite(TRUE, 0);
    TestWrite(TRUE, FILE_FLAG_NO_BUFFERING);
    TestWrite(FALSE, 0);
}
