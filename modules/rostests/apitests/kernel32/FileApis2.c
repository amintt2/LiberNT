/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for CreateFile3, CreateDirectory2, DeleteFile2, RemoveDirectory2 and other newer file functions
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

/*
 * The expected values come from the public documentation of each function. For a
 * redirected path the page of CreateFile3 names ERROR_PATH_REDIRECTED, while
 * Windows 11 has been seen to give ERROR_REPARSE_POINT_ENCOUNTERED, the error of
 * the status OBJ_DONT_REPARSE is documented to return.
 */

#include "precomp.h"
#include <ndk/iofuncs.h>

#define DISALLOW_FILE_REDIRECTS 0x00010000
#define DISALLOW_DIRECTORY_REDIRECTS 0x00000001

typedef struct _FILE3_PARAMETERS
{
    DWORD Size;
    DWORD FileAttributes;
    DWORD FileFlags;
    DWORD SecurityQosFlags;
    LPSECURITY_ATTRIBUTES SecurityAttributes;
    HANDLE TemplateFile;
} FILE3_PARAMETERS;

typedef struct _SPACE_INFORMATION
{
    ULONGLONG ActualTotal;
    ULONGLONG ActualAvailable;
    ULONGLONG ActualPoolUnavailable;
    ULONGLONG CallerTotal;
    ULONGLONG CallerAvailable;
    ULONGLONG CallerPoolUnavailable;
    ULONGLONG Used;
    ULONGLONG TotalReserved;
    ULONGLONG VolumeStorageReserve;
    ULONGLONG AvailableCommitted;
    ULONGLONG PoolAvailable;
    DWORD SectorsPerUnit;
    DWORD BytesPerSector;
} SPACE_INFORMATION;

typedef struct _STAT_INFORMATION
{
    LARGE_INTEGER FileId;
    LARGE_INTEGER CreationTime;
    LARGE_INTEGER LastAccessTime;
    LARGE_INTEGER LastWriteTime;
    LARGE_INTEGER ChangeTime;
    LARGE_INTEGER AllocationSize;
    LARGE_INTEGER EndOfFile;
    ULONG FileAttributes;
    ULONG ReparseTag;
    ULONG NumberOfLinks;
    ACCESS_MASK EffectiveAccess;
} STAT_INFORMATION;

typedef struct _NOTIFY_EXTENDED
{
    DWORD NextEntryOffset;
    DWORD Action;
    LARGE_INTEGER CreationTime;
    LARGE_INTEGER LastModificationTime;
    LARGE_INTEGER LastChangeTime;
    LARGE_INTEGER LastAccessTime;
    LARGE_INTEGER AllocatedLength;
    LARGE_INTEGER FileSize;
    DWORD FileAttributes;
    DWORD ReparsePointTag;
    LARGE_INTEGER FileId;
    LARGE_INTEGER ParentFileId;
    DWORD FileNameLength;
    WCHAR FileName[1];
} NOTIFY_EXTENDED;

static HANDLE (WINAPI *pCreateFile3)(LPCWSTR, DWORD, DWORD, DWORD, FILE3_PARAMETERS *);
static HANDLE (WINAPI *pCreateDirectory2W)(LPCWSTR, DWORD, DWORD, ULONG, LPSECURITY_ATTRIBUTES);
static HANDLE (WINAPI *pCreateDirectory2A)(LPCSTR, DWORD, DWORD, ULONG, LPSECURITY_ATTRIBUTES);
static BOOL (WINAPI *pDeleteFile2W)(LPCWSTR, DWORD);
static BOOL (WINAPI *pDeleteFile2A)(LPCSTR, DWORD);
static BOOL (WINAPI *pRemoveDirectory2W)(LPCWSTR, ULONG);
static BOOL (WINAPI *pRemoveDirectory2A)(LPCSTR, ULONG);
static BOOL (WINAPI *pReadDirectoryChangesExW)(HANDLE, LPVOID, DWORD, BOOL, DWORD, LPDWORD, LPOVERLAPPED,
                                               LPOVERLAPPED_COMPLETION_ROUTINE, ULONG);
static BOOL (WINAPI *pGetFileInformationByName)(PCWSTR, ULONG, PVOID, ULONG);
static HRESULT (WINAPI *pGetDiskSpaceInformationW)(LPCWSTR, SPACE_INFORMATION *);
static HRESULT (WINAPI *pGetDiskSpaceInformationA)(LPCSTR, SPACE_INFORMATION *);
static ULONG (WINAPI *pGetCommPorts)(PULONG, ULONG, PULONG);
static HANDLE (WINAPI *pOpenCommPort)(ULONG, DWORD, DWORD);

static WCHAR Base[MAX_PATH], Target[MAX_PATH], Junction[MAX_PATH];

static VOID
Load(VOID)
{
    HMODULE Module = GetModuleHandleW(L"kernelbase.dll");
    HMODULE Kernel32 = GetModuleHandleW(L"kernel32.dll");

#define LOAD(Name) \
    do { \
        p##Name = (PVOID)GetProcAddress(Kernel32, #Name); \
        if (!p##Name && Module) \
            p##Name = (PVOID)GetProcAddress(Module, #Name); \
    } while (0)
    LOAD(CreateFile3);
    LOAD(CreateDirectory2W);
    LOAD(CreateDirectory2A);
    LOAD(DeleteFile2W);
    LOAD(DeleteFile2A);
    LOAD(RemoveDirectory2W);
    LOAD(RemoveDirectory2A);
    LOAD(ReadDirectoryChangesExW);
    LOAD(GetFileInformationByName);
    LOAD(GetDiskSpaceInformationW);
    LOAD(GetDiskSpaceInformationA);
    LOAD(GetCommPorts);
    LOAD(OpenCommPort);
#undef LOAD
}

static PCWSTR
Join(
    _Out_writes_(MAX_PATH) PWSTR Buffer,
    _In_ PCWSTR Directory,
    _In_ PCWSTR Name)
{
    StringCchPrintfW(Buffer, MAX_PATH, L"%s\\%s", Directory, Name);
    return Buffer;
}

static BOOL
MakeFile(
    _In_ PCWSTR Name)
{
    DWORD Written;
    BOOL Result;
    HANDLE File = CreateFileW(Name, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);

    if (File == INVALID_HANDLE_VALUE)
        return FALSE;
    Result = WriteFile(File, "12345", 5, &Written, NULL);
    CloseHandle(File);
    return Result;
}

/* FALSE when the name does not survive the conversion, so it may name another file */
static BOOL
ToAnsi(
    _In_ PCWSTR Name,
    _Out_writes_(MAX_PATH) PSTR NameA)
{
    WCHAR Back[MAX_PATH];

    return WideCharToMultiByte(CP_ACP, 0, Name, -1, NameA, MAX_PATH, NULL, NULL) != 0 &&
           MultiByteToWideChar(CP_ACP, 0, NameA, -1, Back, ARRAYSIZE(Back)) != 0 &&
           !wcscmp(Back, Name);
}

static BOOL
Exists(
    _In_ PCWSTR Name)
{
    return GetFileAttributesW(Name) != INVALID_FILE_ATTRIBUTES;
}

/* TRUE only when this call made the junction; a failure leaves nothing behind */
static BOOL
MakeJunction(
    _In_ PCWSTR Directory,
    _In_ PCWSTR To)
{
    UCHAR Buffer[FIELD_OFFSET(REPARSE_DATA_BUFFER, MountPointReparseBuffer.PathBuffer) +
                 (MAX_PATH + 6) * sizeof(WCHAR)] = { 0 };
    PREPARSE_DATA_BUFFER Reparse = (PREPARSE_DATA_BUFFER)Buffer;
    WCHAR NtName[MAX_PATH + 4];
    USHORT Length;
    DWORD Returned;
    HANDLE Handle;
    BOOL Result;

    StringCchPrintfW(NtName, ARRAYSIZE(NtName), L"\\??\\%s", To);
    Length = (USHORT)(wcslen(NtName) * sizeof(WCHAR));
    if (!CreateDirectoryW(Directory, NULL))
        return FALSE;
    Handle = CreateFileW(Directory, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
                         FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (Handle == INVALID_HANDLE_VALUE)
    {
        RemoveDirectoryW(Directory);
        return FALSE;
    }

    Reparse->ReparseTag = IO_REPARSE_TAG_MOUNT_POINT;
    Reparse->MountPointReparseBuffer.SubstituteNameLength = Length;
    Reparse->MountPointReparseBuffer.PrintNameOffset = Length + sizeof(WCHAR);
    RtlCopyMemory(Reparse->MountPointReparseBuffer.PathBuffer, NtName, Length);
    Reparse->ReparseDataLength = (USHORT)(FIELD_OFFSET(REPARSE_DATA_BUFFER, MountPointReparseBuffer.PathBuffer) -
                                          FIELD_OFFSET(REPARSE_DATA_BUFFER, GenericReparseBuffer) + Length +
                                          2 * sizeof(WCHAR));
    Result = DeviceIoControl(Handle, FSCTL_SET_REPARSE_POINT, Reparse,
                             FIELD_OFFSET(REPARSE_DATA_BUFFER, GenericReparseBuffer) + Reparse->ReparseDataLength,
                             NULL, 0, &Returned, NULL);
    CloseHandle(Handle);
    if (!Result)
        RemoveDirectoryW(Directory);
    return Result;
}

#define ok_redirected(Failed) \
    do { \
        BOOL Failed_ = (Failed); \
        DWORD Error_ = GetLastError(); \
        ok(Failed_, "The junction was followed\n"); \
        ok(Error_ != ERROR_SUCCESS && Error_ != 0xdeadbeef && Error_ != ERROR_INVALID_PARAMETER && \
               Error_ != ERROR_MR_MID_NOT_FOUND, \
           "Wrong error %lu\n", Error_); \
        if (Error_ != ERROR_REPARSE_POINT_ENCOUNTERED) \
            trace("A redirected path gives error %lu\n", Error_); \
    } while (0)

static VOID
TestCreateFile3(
    _In_ BOOL HaveJunction)
{
    FILE3_PARAMETERS Parameters = { sizeof(Parameters) };
    WCHAR Name[MAX_PATH];
    HANDLE File;

    if (!pCreateFile3)
    {
        skip("CreateFile3 is missing\n");
        return;
    }

    Join(Name, Target, L"three");
    File = pCreateFile3(Name, GENERIC_WRITE, 0, CREATE_NEW, NULL);
    ok(File != INVALID_HANDLE_VALUE, "CreateFile3 without parameters failed: %lu\n", GetLastError());
    CloseHandle(File);

    SetLastError(0xdeadbeef);
    File = pCreateFile3(Name, GENERIC_WRITE, 0, CREATE_NEW, &Parameters);
    ok(File == INVALID_HANDLE_VALUE, "An existing file was created again\n");
    ok_err(ERROR_FILE_EXISTS);

    Parameters.Size = sizeof(Parameters) - 1;
    SetLastError(0xdeadbeef);
    File = pCreateFile3(Name, GENERIC_READ, 0, OPEN_EXISTING, &Parameters);
    ok(File == INVALID_HANDLE_VALUE, "A wrong size was accepted\n");
    ok_err(ERROR_INVALID_PARAMETER);
    Parameters.Size = sizeof(Parameters);

    /* The attributes and the flags have fields of their own */
    Parameters.FileAttributes = FILE_ATTRIBUTE_HIDDEN;
    Parameters.FileFlags = FILE_FLAG_DELETE_ON_CLOSE;
    Join(Name, Target, L"hidden");
    File = pCreateFile3(Name, GENERIC_WRITE | DELETE, FILE_SHARE_READ | FILE_SHARE_DELETE, CREATE_NEW, &Parameters);
    ok(File != INVALID_HANDLE_VALUE, "CreateFile3 failed: %lu\n", GetLastError());
    ok(GetFileAttributesW(Name) != INVALID_FILE_ATTRIBUTES && (GetFileAttributesW(Name) & FILE_ATTRIBUTE_HIDDEN),
       "Wrong attributes 0x%lx\n", GetFileAttributesW(Name));
    CloseHandle(File);
    ok(!Exists(Name), "FILE_FLAG_DELETE_ON_CLOSE had no effect\n");

    Parameters.FileAttributes = FILE_ATTRIBUTE_NORMAL;
    Parameters.FileFlags = DISALLOW_FILE_REDIRECTS;
    Join(Name, Target, L"three");
    File = pCreateFile3(Name, GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING, &Parameters);
    ok(File != INVALID_HANDLE_VALUE, "A path without a junction failed: %lu\n", GetLastError());
    CloseHandle(File);

    SetLastError(0xdeadbeef);
    File = pCreateFile3(Join(Name, Target, L"none"), GENERIC_READ, 0, OPEN_EXISTING, &Parameters);
    ok(File == INVALID_HANDLE_VALUE, "A missing file was opened\n");
    ok_err(ERROR_FILE_NOT_FOUND);

    if (!HaveJunction)
        return;

    Join(Name, Junction, L"three");
    SetLastError(0xdeadbeef);
    File = pCreateFile3(Name, GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING, &Parameters);
    ok_redirected(File == INVALID_HANDLE_VALUE);

    Parameters.FileFlags = 0;
    File = pCreateFile3(Name, GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING, &Parameters);
    ok(File != INVALID_HANDLE_VALUE, "The junction was not followed: %lu\n", GetLastError());
    CloseHandle(File);
}

static VOID
TestDirectories(
    _In_ BOOL HaveJunction)
{
    BY_HANDLE_FILE_INFORMATION Information;
    CHAR NameA[MAX_PATH];
    WCHAR Name[MAX_PATH];
    HANDLE Directory;

    if (!pCreateDirectory2W || !pCreateDirectory2A || !pRemoveDirectory2W || !pRemoveDirectory2A)
    {
        skip("CreateDirectory2 or RemoveDirectory2 is missing\n");
        return;
    }

    Join(Name, Target, L"dir");
    Directory = pCreateDirectory2W(Name, GENERIC_READ, FILE_SHARE_READ, 0, NULL);
    ok(Directory != INVALID_HANDLE_VALUE && Directory != NULL, "CreateDirectory2W failed: %lu\n", GetLastError());
    ok(GetFileInformationByHandle(Directory, &Information), "The handle is no use: %lu\n", GetLastError());
    ok(Information.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY, "Not a directory\n");

    /* The handle does not share deletion */
    SetLastError(0xdeadbeef);
    ok(!pRemoveDirectory2W(Name, 0), "A directory in use was removed\n");
    ok_err(ERROR_SHARING_VIOLATION);
    CloseHandle(Directory);

    SetLastError(0xdeadbeef);
    Directory = pCreateDirectory2W(Name, GENERIC_READ, FILE_SHARE_READ, 0, NULL);
    ok(Directory == INVALID_HANDLE_VALUE || Directory == NULL, "An existing directory was created again\n");
    ok_err(ERROR_ALREADY_EXISTS);

    ok(pRemoveDirectory2W(Name, DISALLOW_DIRECTORY_REDIRECTS), "RemoveDirectory2W failed: %lu\n", GetLastError());
    ok(!Exists(Name), "The directory is still there\n");

    SetLastError(0xdeadbeef);
    ok(!pRemoveDirectory2W(Name, 0), "A missing directory was removed\n");
    ok_err(ERROR_FILE_NOT_FOUND);

    SetLastError(0xdeadbeef);
    Directory = pCreateDirectory2W(Join(Name, Target, L"none\\below"), GENERIC_READ, 0, 0, NULL);
    ok(Directory == INVALID_HANDLE_VALUE || Directory == NULL, "A directory without a parent was created\n");
    ok_err(ERROR_PATH_NOT_FOUND);

    if (ToAnsi(Join(Name, Target, L"dirA"), NameA))
    {
        Directory = pCreateDirectory2A(NameA, GENERIC_READ, FILE_SHARE_READ, DISALLOW_DIRECTORY_REDIRECTS, NULL);
        ok(Directory != INVALID_HANDLE_VALUE && Directory != NULL, "CreateDirectory2A failed: %lu\n", GetLastError());
        if (Directory != INVALID_HANDLE_VALUE && Directory != NULL)
        {
            CloseHandle(Directory);
            ok(pRemoveDirectory2A(NameA, 0), "RemoveDirectory2A failed: %lu\n", GetLastError());
            ok(!Exists(Name), "The directory is still there\n");
        }
    }
    else
    {
        skip("The temporary path has no ANSI name\n");
    }

    if (!HaveJunction)
        return;

    Join(Name, Junction, L"redirected");
    SetLastError(0xdeadbeef);
    Directory = pCreateDirectory2W(Name, GENERIC_READ, FILE_SHARE_READ, DISALLOW_DIRECTORY_REDIRECTS, NULL);
    ok_redirected(Directory == INVALID_HANDLE_VALUE || Directory == NULL);
    ok(!Exists(Name), "The directory was created all the same\n");

    ok(CreateDirectoryW(Name, NULL), "CreateDirectoryW failed: %lu\n", GetLastError());
    SetLastError(0xdeadbeef);
    ok_redirected(!pRemoveDirectory2W(Name, DISALLOW_DIRECTORY_REDIRECTS));
    ok(Exists(Name), "The directory was removed all the same\n");
    ok(pRemoveDirectory2W(Name, 0), "RemoveDirectory2W failed: %lu\n", GetLastError());
}

static VOID
TestDeleteFile2(
    _In_ BOOL HaveJunction)
{
    CHAR NameA[MAX_PATH];
    WCHAR Name[MAX_PATH];

    if (!pDeleteFile2W || !pDeleteFile2A)
    {
        skip("DeleteFile2 is missing\n");
        return;
    }

    Join(Name, Target, L"delete");
    ok(MakeFile(Name), "No file: %lu\n", GetLastError());
    ok(pDeleteFile2W(Name, DISALLOW_FILE_REDIRECTS), "DeleteFile2W failed: %lu\n", GetLastError());
    ok(!Exists(Name), "The file is still there\n");
    SetLastError(0xdeadbeef);
    ok(!pDeleteFile2W(Name, 0), "A missing file was deleted\n");
    ok_err(ERROR_FILE_NOT_FOUND);

    if (ToAnsi(Name, NameA))
    {
        ok(MakeFile(Name), "No file: %lu\n", GetLastError());
        ok(pDeleteFile2A(NameA, 0), "DeleteFile2A failed: %lu\n", GetLastError());
        ok(!Exists(Name), "The file is still there\n");
    }
    else
    {
        skip("The temporary path has no ANSI name\n");
    }

    if (!HaveJunction)
        return;

    ok(MakeFile(Name), "No file: %lu\n", GetLastError());
    Join(Name, Junction, L"delete");
    SetLastError(0xdeadbeef);
    ok_redirected(!pDeleteFile2W(Name, DISALLOW_FILE_REDIRECTS));
    ok(Exists(Name), "The file was deleted all the same\n");
    ok(pDeleteFile2W(Name, 0), "DeleteFile2W failed: %lu\n", GetLastError());
}

static VOID
TestInformationByName(VOID)
{
    BY_HANDLE_FILE_INFORMATION Expected;
    STAT_INFORMATION Stat;
    ULARGE_INTEGER Id;
    WCHAR Name[MAX_PATH];
    HANDLE File;

    if (!pGetFileInformationByName)
    {
        skip("GetFileInformationByName is missing\n");
        return;
    }

    Join(Name, Target, L"stat");
    ok(MakeFile(Name), "No file: %lu\n", GetLastError());
    File = CreateFileW(Name, FILE_READ_ATTRIBUTES, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    ok(GetFileInformationByHandle(File, &Expected), "GetFileInformationByHandle failed: %lu\n", GetLastError());
    CloseHandle(File);

    RtlFillMemory(&Stat, sizeof(Stat), 0xcc);
    ok(pGetFileInformationByName(Name, 0 /* FileStatByNameInfo */, &Stat, sizeof(Stat)),
       "GetFileInformationByName failed: %lu\n", GetLastError());
    Id.LowPart = Expected.nFileIndexLow;
    Id.HighPart = Expected.nFileIndexHigh;
    ok(Stat.FileId.QuadPart == (LONGLONG)Id.QuadPart, "Wrong file ID %I64x\n", Stat.FileId.QuadPart);
    ok(Stat.EndOfFile.QuadPart == 5, "Wrong size %I64d\n", Stat.EndOfFile.QuadPart);
    ok(Stat.NumberOfLinks == 1, "Wrong number of links %lu\n", Stat.NumberOfLinks);
    ok(Stat.FileAttributes == Expected.dwFileAttributes, "Wrong attributes 0x%lx\n", Stat.FileAttributes);
    ok(!memcmp(&Stat.LastWriteTime, &Expected.ftLastWriteTime, sizeof(FILETIME)), "Wrong write time\n");
    ok(!memcmp(&Stat.CreationTime, &Expected.ftCreationTime, sizeof(FILETIME)), "Wrong creation time\n");

    SetLastError(0xdeadbeef);
    ok(!pGetFileInformationByName(Name, 0, &Stat, sizeof(Stat) - sizeof(LARGE_INTEGER)), "A short buffer passed\n");
    ok(GetLastError() != 0xdeadbeef && GetLastError() != ERROR_SUCCESS, "No error was set\n");

    SetLastError(0xdeadbeef);
    ok(!pGetFileInformationByName(Name, 1000, &Stat, sizeof(Stat)), "An unknown class passed\n");
    ok_err(ERROR_INVALID_PARAMETER);

    DeleteFileW(Name);
    SetLastError(0xdeadbeef);
    ok(!pGetFileInformationByName(Name, 0, &Stat, sizeof(Stat)), "A missing file has information\n");
    ok_err(ERROR_FILE_NOT_FOUND);
}

static VOID
TestDirectoryChanges(
    _In_ ULONG Class)
{
    union
    {
        NOTIFY_EXTENDED Entry;
        UCHAR Bytes[2048];
    } Buffer;
    OVERLAPPED Overlapped = { 0 };
    WCHAR Name[MAX_PATH];
    HANDLE Directory;
    DWORD Bytes = 0, Error;
    ULONG NameLength;
    BOOL Ret;

    if (!pReadDirectoryChangesExW)
    {
        skip("ReadDirectoryChangesExW is missing\n");
        return;
    }

    Directory = CreateFileW(Target, FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                            OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, NULL);
    Overlapped.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    ok(Directory != INVALID_HANDLE_VALUE, "No directory: %lu\n", GetLastError());

    RtlZeroMemory(&Buffer, sizeof(Buffer));
    Ret = pReadDirectoryChangesExW(Directory, &Buffer, sizeof(Buffer), FALSE, FILE_NOTIFY_CHANGE_FILE_NAME, NULL,
                                   &Overlapped, NULL, Class);
    Error = GetLastError();
    if (!Ret && Class == 3 && Error == ERROR_INVALID_PARAMETER && !is_reactos())
        skip("Class 3 came with a later Windows 11\n");
    else
        ok(Ret, "Class %lu: ReadDirectoryChangesExW failed: %lu\n", Class, Error);
    if (!Ret)
    {
        CloseHandle(Overlapped.hEvent);
        CloseHandle(Directory);
        return;
    }
    Join(Name, Target, L"changed");
    ok(MakeFile(Name), "No file: %lu\n", GetLastError());
    if (WaitForSingleObject(Overlapped.hEvent, 5000) == WAIT_OBJECT_0)
    {
        ok(GetOverlappedResult(Directory, &Overlapped, &Bytes, FALSE), "The request failed: %lu\n", GetLastError());
        ok(Bytes >= FIELD_OFFSET(NOTIFY_EXTENDED, FileName) + 7 * sizeof(WCHAR), "Only %lu bytes\n", Bytes);
        ok(Buffer.Entry.Action == FILE_ACTION_ADDED, "Wrong action %lu\n", Buffer.Entry.Action);
        /* Class 3 has flags of the name in the upper half */
        NameLength = Class == 3 ? LOWORD(Buffer.Entry.FileNameLength) : Buffer.Entry.FileNameLength;
        ok(NameLength == 7 * sizeof(WCHAR), "Class %lu: wrong length %lu\n", Class, NameLength);
        ok(!wcsncmp(Buffer.Entry.FileName, L"changed", 7), "Wrong name\n");
        ok(Buffer.Entry.FileId.QuadPart != 0, "No file ID\n");
        ok(Buffer.Entry.ParentFileId.QuadPart != 0 &&
               Buffer.Entry.ParentFileId.QuadPart != Buffer.Entry.FileId.QuadPart, "Wrong parent\n");
        ok(!(Buffer.Entry.FileAttributes & FILE_ATTRIBUTE_DIRECTORY), "The file is a directory\n");
    }
    else
    {
        ok(FALSE, "The change was not reported\n");
        CancelIo(Directory);
        GetOverlappedResult(Directory, &Overlapped, &Bytes, TRUE);
    }
    DeleteFileW(Name);

    SetLastError(0xdeadbeef);
    ok(!pReadDirectoryChangesExW(Directory, &Buffer, sizeof(Buffer), FALSE, FILE_NOTIFY_CHANGE_FILE_NAME, NULL,
                                 &Overlapped, NULL, 1000), "An unknown class passed\n");
    ok_err(ERROR_INVALID_PARAMETER);
    CloseHandle(Overlapped.hEvent);
    CloseHandle(Directory);
}

static VOID
TestDiskSpace(VOID)
{
    SPACE_INFORMATION Space, SpaceA;
    DWORD Sectors, Bytes, Free, Total;
    CHAR RootA[4];
    WCHAR Root[4];
    HRESULT Result;

    if (!pGetDiskSpaceInformationW || !pGetDiskSpaceInformationA)
    {
        skip("GetDiskSpaceInformation is missing\n");
        return;
    }

    StringCchCopyNW(Root, ARRAYSIZE(Root), Base, 3);
    ok(GetDiskFreeSpaceW(Root, &Sectors, &Bytes, &Free, &Total), "GetDiskFreeSpaceW failed: %lu\n", GetLastError());
    RtlFillMemory(&Space, sizeof(Space), 0xcc);
    Result = pGetDiskSpaceInformationW(Root, &Space);
    ok(Result == S_OK, "GetDiskSpaceInformationW gives 0x%lx\n", Result);
    if (Result == S_OK)
    {
        ok(Space.SectorsPerUnit == Sectors, "%lu sectors, expected %lu\n", Space.SectorsPerUnit, Sectors);
        ok(Space.BytesPerSector == Bytes, "%lu bytes, expected %lu\n", Space.BytesPerSector, Bytes);
        ok(Space.CallerTotal <= Space.ActualTotal, "The caller has more than the volume\n");
        ok(Space.CallerAvailable <= Space.CallerTotal, "More is free than there is\n");
        ok(Space.ActualAvailable <= Space.ActualTotal, "More is free than there is\n");
        ok(Space.Used != 0 && Space.Used <= Space.ActualTotal, "Wrong used size %I64u\n", Space.Used);
        if (Space.CallerTotal < MAXULONG)
            ok(Space.CallerTotal == Total, "%I64u units, expected %lu\n", Space.CallerTotal, Total);
    }

    StringCchPrintfA(RootA, ARRAYSIZE(RootA), "%c:\\", (CHAR)Root[0]);
    Result = pGetDiskSpaceInformationA(RootA, &SpaceA);
    ok(Result == S_OK, "GetDiskSpaceInformationA gives 0x%lx\n", Result);
    ok(SpaceA.ActualTotal == Space.ActualTotal, "The two functions differ\n");

    Result = pGetDiskSpaceInformationW(Target, &Space);
    ok(FAILED(Result), "A directory that is no root gives 0x%lx\n", Result);
}

static VOID
TestCommPorts(VOID)
{
    WCHAR Name[64], Port[64];
    ULONG Ports[64], Found, Again, Expected = 0, Index, Result, Free;
    DWORD NameLength, PortSize, Type;
    BOOL Missing;
    HANDLE Handle;
    HKEY Key;

    if (!pGetCommPorts || !pOpenCommPort)
    {
        skip("GetCommPorts or OpenCommPort is missing\n");
        return;
    }

    if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DEVICEMAP\\SERIALCOMM", 0, KEY_QUERY_VALUE, &Key))
    {
        for (Index = 0;; Index++)
        {
            NameLength = ARRAYSIZE(Name);
            PortSize = sizeof(Port) - sizeof(WCHAR);
            RtlZeroMemory(Port, sizeof(Port));
            if (RegEnumValueW(Key, Index, Name, &NameLength, NULL, &Type, (PBYTE)Port, &PortSize))
                break;
            if (Type == REG_SZ && !_wcsnicmp(Port, L"COM", 3) && _wtoi(Port + 3) > 0)
                Expected++;
        }
        RegCloseKey(Key);
    }

    Found = 0xdeadbeef;
    Result = pGetCommPorts(Ports, ARRAYSIZE(Ports), &Found);
    if (!Expected)
    {
        ok(Result == ERROR_FILE_NOT_FOUND, "Without a port the result is %lu\n", Result);
        Found = 0;
    }
    else
    {
        ok(Result == ERROR_SUCCESS, "GetCommPorts gives %lu\n", Result);
        ok(Found == Expected, "%lu ports, expected %lu\n", Found, Expected);

        Result = pGetCommPorts(Ports, Expected - 1, &Again);
        ok(Result == ERROR_MORE_DATA, "A short buffer gives %lu\n", Result);
        ok(Again == Expected, "%lu ports are needed, expected %lu\n", Again, Expected);
        pGetCommPorts(Ports, ARRAYSIZE(Ports), &Found);
    }

    for (Free = 200; Free < 256; Free++)
    {
        for (Index = 0, Missing = TRUE; Index < Found && Index < ARRAYSIZE(Ports); Index++)
            Missing = Missing && Ports[Index] != Free;
        if (Missing)
            break;
    }
    SetLastError(0xdeadbeef);
    Handle = pOpenCommPort(Free, GENERIC_READ | GENERIC_WRITE, FILE_FLAG_OVERLAPPED);
    ok(Handle == INVALID_HANDLE_VALUE, "COM%lu does not exist but was opened\n", Free);
    ok_err(ERROR_FILE_NOT_FOUND);
}

START_TEST(FileApis2)
{
    WCHAR Temp[MAX_PATH], Name[MAX_PATH];
    BOOL HaveJunction;
    DWORD Length;

    Load();
    Length = GetTempPathW(ARRAYSIZE(Temp), Temp);
    if (Length != 0 && Length < ARRAYSIZE(Temp))
        Length = GetLongPathNameW(Temp, Temp, ARRAYSIZE(Temp));
    /* The names below Base are at most 40 characters long */
    if (Length == 0 || Length >= ARRAYSIZE(Temp) ||
        FAILED(StringCchPrintfW(Base, ARRAYSIZE(Base) - 40, L"%sfileapis2_%lu_%lu", Temp, GetCurrentProcessId(), GetTickCount())))
    {
        skip("No usable temporary path: %lu\n", GetLastError());
        return;
    }
    Join(Target, Base, L"target");
    Join(Junction, Base, L"junction");
    if (!CreateDirectoryW(Base, NULL))
    {
        skip("No directory for the test: %lu\n", GetLastError());
        return;
    }
    if (!CreateDirectoryW(Target, NULL))
    {
        skip("No target directory for the test: %lu\n", GetLastError());
        RemoveDirectoryW(Base);
        return;
    }
    HaveJunction = MakeJunction(Junction, Target);
    if (!HaveJunction)
        skip("The volume has no junctions: %lu\n", GetLastError());

    TestCreateFile3(HaveJunction);
    TestDirectories(HaveJunction);
    TestDeleteFile2(HaveJunction);
    TestInformationByName();
    TestDirectoryChanges(2); /* ReadDirectoryNotifyExtendedInformation */
    TestDirectoryChanges(3); /* ReadDirectoryNotifyFullInformation */
    TestDiskSpace();
    TestCommPorts();

    DeleteFileW(Join(Name, Target, L"three"));
    if (HaveJunction)
        RemoveDirectoryW(Junction);
    RemoveDirectoryW(Target);
    ok(RemoveDirectoryW(Base), "Something was left behind: %lu\n", GetLastError());
}
