/*
 * PROJECT:     LiberNT Robocopy
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Copies and deletes single files and folders
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define WIN32_NO_STATUS
#include "robocopy.h"

#include <winioctl.h>
#define NTOS_MODE_USER
#include <ndk/iofuncs.h>
#include <ndk/rtlfuncs.h>

#define RC_SECTOR 0x1000
#define RC_PACKET 0x10000
#define RC_SPACE_CHECK_DELAY 1000
#define RC_PARTIAL_TIME 119600064000000000LL
#define RC_MAX_EAS 0x10000
#define RC_SETTABLE_ATTRIBUTES                                                                                         \
    (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_ARCHIVE |                \
     FILE_ATTRIBUTE_TEMPORARY | FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_NOT_CONTENT_INDEXED)
#define RC_PROTECTING_ATTRIBUTES (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)
#define RC_SHARE_ALL (FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE)

typedef struct _RC_TRANSFER
{
    HANDLE Source;
    HANDLE Dest;
    PCWSTR DestPath;
    PUCHAR Buffer;
    ULONG Chunk;
    BOOL Unbuffered;
    BOOL Throttled;
    BOOL Report;
    ULONGLONG Size;
} RC_TRANSFER, *PRC_TRANSFER;

static SRWLOCK RateLock = SRWLOCK_INIT;
static ULONGLONG RateTick;

PWSTR
RcSystemPath(_In_ PCWSTR Path)
{
    PWSTR Result;
    SIZE_T Length;

    if (Options.On[OptShort] || !wcsncmp(Path, L"\\\\?\\", 4) || !wcsncmp(Path, L"\\\\.\\", 4))
        Result = RcFormat(L"%s", Path);
    else if (!wcsncmp(Path, L"\\\\", 2))
        Result = RcFormat(L"\\\\?\\UNC\\%s", Path + 2);
    else
        Result = RcFormat(L"\\\\?\\%s", Path);
    Length = wcslen(Result);
    if (Length > 1 && Result[Length - 1] == L'\\' && Result[Length - 2] != L':')
        Result[Length - 1] = UNICODE_NULL;
    return Result;
}

ULONGLONG
RcTicks(VOID)
{
    LARGE_INTEGER Counter, Frequency;

    QueryPerformanceCounter(&Counter);
    QueryPerformanceFrequency(&Frequency);
    return Counter.QuadPart / Frequency.QuadPart * 10000000 +
           Counter.QuadPart % Frequency.QuadPart * 10000000 / Frequency.QuadPart;
}

VOID
RcEnablePrivilege(_In_ PCWSTR Name)
{
    TOKEN_PRIVILEGES Privileges = { 1 };
    HANDLE Token;

    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES, &Token))
        return;
    Privileges.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    if (LookupPrivilegeValueW(NULL, Name, &Privileges.Privileges[0].Luid))
        AdjustTokenPrivileges(Token, FALSE, &Privileges, 0, NULL, NULL);
    else
        SetLastError(ERROR_PRIVILEGE_NOT_HELD);
    CloseHandle(Token);
}

static DWORD
RcReadHandleInfo(_In_ HANDLE Handle, _Out_ PRC_INFO Info)
{
    FILE_STANDARD_INFO Standard;
    FILE_BASIC_INFO Basic;

    if (!GetFileInformationByHandleEx(Handle, FileBasicInfo, &Basic, sizeof(Basic)) ||
        !GetFileInformationByHandleEx(Handle, FileStandardInfo, &Standard, sizeof(Standard)))
    {
        return GetLastError();
    }
    Info->Times.Created = Basic.CreationTime;
    Info->Times.Accessed = Basic.LastAccessTime;
    Info->Times.Written = Basic.LastWriteTime;
    Info->Times.Changed = Basic.ChangeTime;
    Info->Attributes = Basic.FileAttributes;
    Info->Size = Basic.FileAttributes & FILE_ATTRIBUTE_DIRECTORY ? 0 : Standard.EndOfFile.QuadPart;
    return ERROR_SUCCESS;
}

static HANDLE
RcOpenForInfo(_In_ PCWSTR Path, _In_ BOOL FollowLink)
{
    PWSTR System = RcSystemPath(Path);
    HANDLE Handle = CreateFileW(System, FILE_READ_ATTRIBUTES, RC_SHARE_ALL, NULL, OPEN_EXISTING,
                                FILE_FLAG_BACKUP_SEMANTICS | (FollowLink ? 0 : FILE_FLAG_OPEN_REPARSE_POINT), NULL);
    DWORD Error = GetLastError();

    free(System);
    SetLastError(Error);
    return Handle;
}

DWORD
RcReadInfo(_In_ PCWSTR Path, _In_ BOOL FollowLink, _Out_ PRC_INFO Info)
{
    HANDLE Handle = RcOpenForInfo(Path, FollowLink);
    DWORD Error = Handle == INVALID_HANDLE_VALUE ? GetLastError() : ERROR_SUCCESS;

    ZeroMemory(Info, sizeof(*Info));
    if (Error)
        return Error;
    Error = RcReadHandleInfo(Handle, Info);
    CloseHandle(Handle);
    return Error;
}

static ULONGLONG
RcHashFinalName(_In_ HANDLE Handle)
{
    DWORD Length = GetFinalPathNameByHandleW(Handle, NULL, 0, VOLUME_NAME_DOS), Written;
    ULONGLONG Hash = 0xCBF29CE484222325ULL;
    PWSTR Name, Next;

    if (!Length)
        return 0;
    Name = RcAlloc(Length * sizeof(WCHAR));
    Written = GetFinalPathNameByHandleW(Handle, Name, Length, VOLUME_NAME_DOS);
    if (!Written || Written >= Length)
    {
        free(Name);
        return 0;
    }
    for (Next = Name; *Next; ++Next)
        Hash = (Hash ^ towupper(*Next)) * 0x100000001B3ULL;
    free(Name);
    return Hash;
}

VOID
RcReadHandleIdentity(_In_ HANDLE Handle, _Out_ PRC_IDENTITY Identity)
{
    BY_HANDLE_FILE_INFORMATION Info;

    ZeroMemory(Identity, sizeof(*Identity));
    if (GetFileInformationByHandle(Handle, &Info))
    {
        Identity->Volume = Info.dwVolumeSerialNumber;
        Identity->File = (ULONGLONG)Info.nFileIndexHigh << 32 | Info.nFileIndexLow;
    }
    if (!Identity->File)
    {
        Identity->Named = TRUE;
        Identity->Volume = 0;
        Identity->File = RcHashFinalName(Handle);
    }
}

DWORD
RcReadIdentity(_In_ PCWSTR Path, _In_ BOOL FollowLink, _Out_ PRC_IDENTITY Identity)
{
    HANDLE Handle = RcOpenForInfo(Path, FollowLink);
    DWORD Error = Handle == INVALID_HANDLE_VALUE ? GetLastError() : ERROR_SUCCESS;

    ZeroMemory(Identity, sizeof(*Identity));
    if (Error)
        return Error;
    RcReadHandleIdentity(Handle, Identity);
    CloseHandle(Handle);
    return Identity->File ? ERROR_SUCCESS : ERROR_NOT_SUPPORTED;
}

BOOL
RcIsSame(_In_ const RC_IDENTITY *First, _In_ const RC_IDENTITY *Second)
{
    return First->File && First->File == Second->File && First->Volume == Second->Volume && First->Named == Second->Named;
}

static BOOL
RcIsSameFile(_In_ PCWSTR Source, _In_ PCWSTR Dest, _In_ BOOL FollowLink)
{
    RC_IDENTITY First, Second;

    RcReadIdentity(Source, FollowLink, &First);
    RcReadIdentity(Dest, FollowLink, &Second);
    return RcIsSame(&First, &Second);
}

/* What cannot be told apart may not be overwritten */
static BOOL
RcMayBeSameFile(_In_ PCWSTR Source, _In_ PCWSTR Dest, _In_ BOOL FollowLink)
{
    RC_IDENTITY First, Second;
    DWORD Error;

    if (!_wcsicmp(Source, Dest))
        return TRUE;
    Error = RcReadIdentity(Dest, FollowLink, &Second);
    if (Error == ERROR_FILE_NOT_FOUND || Error == ERROR_PATH_NOT_FOUND)
        return FALSE;
    return Error || RcReadIdentity(Source, FollowLink, &First) || RcIsSame(&First, &Second);
}

DWORD
RcReadLinkStatus(_In_ PCWSTR Path, _Out_ PBOOL IsLink)
{
    HANDLE Handle = RcOpenForInfo(Path, FALSE);
    FILE_ATTRIBUTE_TAG_INFO Tag;
    DWORD Error = ERROR_SUCCESS;
    RC_INFO Info;

    *IsLink = FALSE;
    if (Handle == INVALID_HANDLE_VALUE)
        return GetLastError();
    /* Only a file system with links has to know the tag */
    Error = RcReadHandleInfo(Handle, &Info);
    if (!Error && (Info.Attributes & FILE_ATTRIBUTE_REPARSE_POINT))
    {
        if (GetFileInformationByHandleEx(Handle, FileAttributeTagInfo, &Tag, sizeof(Tag)))
            *IsLink = Tag.ReparseTag == IO_REPARSE_TAG_SYMLINK || Tag.ReparseTag == IO_REPARSE_TAG_MOUNT_POINT;
        else
            Error = GetLastError();
    }
    CloseHandle(Handle);
    return Error;
}

static VOID
RcWaitForSpace(_In_ PCWSTR Path, _In_ ULONG Needed)
{
    ULARGE_INTEGER Free, Total;
    ULONGLONG Floor;
    PWSTR Folder = RcFormat(L"%s", Path);
    BOOL Told = FALSE;

    *wcsrchr(Folder, L'\\') = UNICODE_NULL;
    while (GetDiskFreeSpaceExW(Folder, &Free, &Total, NULL))
    {
        Floor = Options.Floor ? Options.Floor : Total.QuadPart / 10;
        if (Free.QuadPart >= Floor + Needed || Floor >= Total.QuadPart)
            break;
        if (!Told)
            RcPrintResource(IDS_LOW_SPACE);
        Told = TRUE;
        Sleep(RC_SPACE_CHECK_DELAY);
    }
    if (Told)
        RcPrintResource(IDS_HOURS_DONE);
    free(Folder);
}

static VOID
RcThrottle(_In_ ULONG Bytes)
{
    ULONGLONG Now = RcTicks(), Start;

    AcquireSRWLockExclusive(&RateLock);
    Start = max(Now, RateTick);
    RateTick = Start + Bytes * 10000000ULL / Options.IoRate;
    ReleaseSRWLockExclusive(&RateLock);
    if (Start > Now)
        Sleep((DWORD)((Start - Now + 9999) / 10000));
}

static BOOL
RcSeek(_In_ HANDLE File, _In_ ULONGLONG Offset)
{
    LARGE_INTEGER Position;

    Position.QuadPart = Offset;
    return SetFilePointerEx(File, Position, NULL, FILE_BEGIN);
}

static DWORD
RcCopyRange(_Inout_ PRC_TRANSFER Transfer, _In_ ULONGLONG Offset, _In_ ULONGLONG End)
{
    DWORD Read, Written, Length;

    if (!RcSeek(Transfer->Source, Offset) || !RcSeek(Transfer->Dest, Offset))
        return GetLastError();
    while (Offset < End)
    {
        Length = Transfer->Unbuffered ? Transfer->Chunk : (DWORD)min(End - Offset, Transfer->Chunk);
        if (!ReadFile(Transfer->Source, Transfer->Buffer, Length, &Read, NULL))
            return GetLastError();
        if (!Read)
            break;
        if (Options.On[OptLfsm])
            RcWaitForSpace(Transfer->DestPath, Read);
        if (Transfer->Throttled)
            RcThrottle(Read);
        Length = Read;
        if (Transfer->Unbuffered && Read % RC_SECTOR)
        {
            Length = (Read + RC_SECTOR - 1) & ~(RC_SECTOR - 1);
            ZeroMemory(Transfer->Buffer + Read, Length - Read);
        }
        if (!WriteFile(Transfer->Dest, Transfer->Buffer, Length, &Written, NULL))
            return GetLastError();
        if (Written != Length)
            return ERROR_DISK_FULL;
        Offset += Read;
        if (Transfer->Report)
            RcShowProgress(Offset, Transfer->Size);
        if (Options.On[OptIpg] && Offset < End)
            Sleep(Options.Number[OptIpg]);
    }
    return ERROR_SUCCESS;
}

static DWORD
RcCopyAllocatedRanges(_Inout_ PRC_TRANSFER Transfer)
{
    FILE_ALLOCATED_RANGE_BUFFER Query, Ranges[64];
    DWORD Size, Error, Index, Count;
    ULONGLONG Start, End;
    BOOL More;

    if (!DeviceIoControl(Transfer->Dest, FSCTL_SET_SPARSE, NULL, 0, NULL, 0, &Size, NULL))
        return RcCopyRange(Transfer, 0, Transfer->Size);
    Query.FileOffset.QuadPart = 0;
    do
    {
        Query.Length.QuadPart = Transfer->Size - Query.FileOffset.QuadPart;
        More = !DeviceIoControl(Transfer->Source, FSCTL_QUERY_ALLOCATED_RANGES, &Query, sizeof(Query), Ranges,
                                sizeof(Ranges), &Size, NULL);
        if (More && GetLastError() != ERROR_MORE_DATA)
            return RcCopyRange(Transfer, Query.FileOffset.QuadPart, Transfer->Size);
        Count = Size / sizeof(Ranges[0]);
        for (Index = 0; Index < Count; ++Index)
        {
            Start = Ranges[Index].FileOffset.QuadPart;
            End = min(Start + Ranges[Index].Length.QuadPart, Transfer->Size);
            Error = RcCopyRange(Transfer, Start, End);
            if (Error)
                return Error;
            Query.FileOffset.QuadPart = End;
        }
    } while (More && Count);
    return ERROR_SUCCESS;
}

static DWORD
RcCopyData(_Inout_ PRC_TRANSFER Transfer, _In_ BOOL Sparse, _In_ ULONGLONG Offset)
{
    FILE_END_OF_FILE_INFO EndOfFile;
    ULONGLONG Chunk = Options.On[OptIpg] ? RC_PACKET : RC_MEGABYTE;
    LARGE_INTEGER Size;
    DWORD Error;

    if (!GetFileSizeEx(Transfer->Source, &Size))
        return GetLastError();
    Transfer->Size = Size.QuadPart;
    Transfer->Throttled = Options.On[OptIorate] && (ULONGLONG)Size.QuadPart >= Options.Threshold;
    if (Options.IoMaxSize)
        Chunk = min(Chunk, Options.IoMaxSize);
    if (!Transfer->Unbuffered)
        Chunk = min(Chunk, max(Transfer->Size, 1));
    Transfer->Chunk = (ULONG)((Chunk + RC_SECTOR - 1) & ~(ULONGLONG)(RC_SECTOR - 1));
    Transfer->Buffer = VirtualAlloc(NULL, Transfer->Chunk, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!Transfer->Buffer)
        return ERROR_NOT_ENOUGH_MEMORY;

    Error = Sparse ? RcCopyAllocatedRanges(Transfer) : RcCopyRange(Transfer, Offset, Transfer->Size);
    VirtualFree(Transfer->Buffer, 0, MEM_RELEASE);
    if (!Error && (Sparse || Transfer->Unbuffered || Offset))
    {
        EndOfFile.EndOfFile = Size;
        if (!SetFileInformationByHandle(Transfer->Dest, FileEndOfFileInfo, &EndOfFile, sizeof(EndOfFile)))
            Error = GetLastError();
    }
    return Error;
}

static DWORD
RcCopyStream(_In_ PCWSTR Source, _In_ PCWSTR Dest, _In_ PCWSTR Name, _In_ DWORD Flags)
{
    PWSTR SourcePath = RcFormat(L"%s%s", Source, Name), DestPath = RcFormat(L"%s%s", Dest, Name);
    RC_TRANSFER Transfer = { INVALID_HANDLE_VALUE, INVALID_HANDLE_VALUE, Dest };
    DWORD Error;

    Transfer.Source = CreateFileW(SourcePath, GENERIC_READ, RC_SHARE_ALL, NULL, OPEN_EXISTING, Flags, NULL);
    if (Transfer.Source != INVALID_HANDLE_VALUE)
        Transfer.Dest = CreateFileW(DestPath, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, Flags, NULL);
    Error = Transfer.Dest == INVALID_HANDLE_VALUE ? GetLastError() : RcCopyData(&Transfer, FALSE, 0);
    if (Error == ERROR_INVALID_NAME)
        Error = ERROR_SUCCESS;
    if (Transfer.Source != INVALID_HANDLE_VALUE)
        CloseHandle(Transfer.Source);
    if (Transfer.Dest != INVALID_HANDLE_VALUE)
        CloseHandle(Transfer.Dest);
    free(SourcePath);
    free(DestPath);
    return Error;
}

static DWORD
RcCopyStreams(_In_ HANDLE Handle, _In_ PCWSTR Source, _In_ PCWSTR Dest, _In_ DWORD Flags)
{
    PFILE_STREAM_INFO Streams, Entry;
    DWORD Size = 0x1000, Error;
    PWSTR Name;

    for (;;)
    {
        Streams = RcAlloc(Size);
        if (GetFileInformationByHandleEx(Handle, FileStreamInfo, Streams, Size))
            break;
        Error = GetLastError();
        free(Streams);
        if (Error != ERROR_MORE_DATA && Error != ERROR_INSUFFICIENT_BUFFER)
            return ERROR_SUCCESS;
        Size *= 4;
    }
    for (Entry = Streams, Error = ERROR_SUCCESS; !Error;)
    {
        Name = RcFormat(L"%.*s", (int)(Entry->StreamNameLength / sizeof(WCHAR)), Entry->StreamName);
        if (*Name && wcsncmp(Name, L"::", 2))
            Error = RcCopyStream(Source, Dest, Name, Flags);
        free(Name);
        if (!Entry->NextEntryOffset)
            break;
        Entry = (PFILE_STREAM_INFO)((PUCHAR)Entry + Entry->NextEntryOffset);
    }
    free(Streams);
    return Error;
}

static DWORD
RcCopySecurity(_In_ PCWSTR Source, _In_ PCWSTR Dest, _In_ ULONG Flags)
{
    SECURITY_DESCRIPTOR_CONTROL Control = 0;
    SECURITY_INFORMATION Information = 0;
    PSECURITY_DESCRIPTOR Descriptor;
    DWORD Size = 0, Revision, Error = ERROR_SUCCESS;

    if (Flags & COPY_SECURITY)
        Information |= DACL_SECURITY_INFORMATION;
    if (Flags & COPY_OWNER)
        Information |= OWNER_SECURITY_INFORMATION | GROUP_SECURITY_INFORMATION;
    if (Flags & COPY_AUDITING)
        Information |= SACL_SECURITY_INFORMATION;
    if (!Information)
        return ERROR_SUCCESS;
    if (GetFileSecurityW(Source, Information, NULL, 0, &Size) || GetLastError() != ERROR_INSUFFICIENT_BUFFER)
        return GetLastError();
    Descriptor = RcAlloc(Size);
    if (!GetFileSecurityW(Source, Information, Descriptor, Size, &Size))
        Error = GetLastError();
    if (!Error && GetSecurityDescriptorControl(Descriptor, &Control, &Revision))
    {
        /* Without the request bits the system drops the mark of the inherited entries */
        Control = (Control & (SE_DACL_AUTO_INHERITED | SE_SACL_AUTO_INHERITED)) >> 2;
        SetSecurityDescriptorControl(Descriptor, Control, Control);
    }
    if (!Error && !SetFileSecurityW(Dest, Information, Descriptor))
        Error = GetLastError();
    free(Descriptor);
    return Error;
}

static DWORD
RcSetBasicInfo(_In_ HANDLE Handle, _In_opt_ const RC_TIMES *Times, _In_ BOOL Creation, _In_ ULONG Attributes)
{
    FILE_BASIC_INFO Basic = { { { 0 } } };

    if (Times)
    {
        if (Creation)
            Basic.CreationTime = Times->Created;
        Basic.LastWriteTime = Times->Written;
        Basic.ChangeTime = Times->Changed;
    }
    Basic.FileAttributes = Attributes;
    return SetFileInformationByHandle(Handle, FileBasicInfo, &Basic, sizeof(Basic)) ? ERROR_SUCCESS : GetLastError();
}

static ULONG
RcFileAttributes(_In_ ULONG Source)
{
    ULONG Attributes;

    if (Options.CopyFlags & COPY_ATTRIBUTES)
        Attributes = ((Source & RC_SETTABLE_ATTRIBUTES) | Options.AddAttributes) & ~Options.RemoveAttributes;
    else
        Attributes = (Source & RC_PROTECTING_ATTRIBUTES) | FILE_ATTRIBUTE_ARCHIVE;
    Attributes &= RC_SETTABLE_ATTRIBUTES;
    return Attributes ? Attributes : FILE_ATTRIBUTE_NORMAL;
}

static DWORD
RcFinishFile(_In_ HANDLE Handle, _In_ const RC_JOB *Job, _In_ PCWSTR Source, _In_ PCWSTR Dest, _Out_ PUINT Verb)
{
    USHORT Format = COMPRESSION_FORMAT_DEFAULT;
    DWORD Error, Size;

    *Verb = IDS_VERB_SECURITY;
    Error = RcCopySecurity(Source, Dest, Options.CopyFlags);
    if (Error)
        return Error;
    *Verb = IDS_VERB_ATTRIBUTES;
    if ((Options.CopyFlags & COPY_ATTRIBUTES) && (Options.AddAttributes & FILE_ATTRIBUTE_COMPRESSED) &&
        !DeviceIoControl(Handle, FSCTL_SET_COMPRESSION, &Format, sizeof(Format), NULL, 0, &Size, NULL))
    {
        return GetLastError();
    }
    return RcSetBasicInfo(Handle, Options.CopyFlags & COPY_TIMES ? &Job->Info.Times : NULL, TRUE,
                          RcFileAttributes(Job->Info.Attributes));
}

static DWORD
RcCopyContents(_In_ const RC_JOB *Job, _In_ PCWSTR Source, _In_ PCWSTR Dest, _In_ BOOL Backup, _In_ BOOL Restart,
               _Out_ PUINT Verb)
{
    RC_TRANSFER Transfer = { INVALID_HANDLE_VALUE, INVALID_HANDLE_VALUE, Job->Dest };
    DWORD Flags = Backup ? FILE_FLAG_BACKUP_SEMANTICS : 0, Error = ERROR_SUCCESS;
    BOOL Sparse = (Job->Info.Attributes & FILE_ATTRIBUTE_SPARSE_FILE) && !Options.FillHoles && !Restart;
    ULONGLONG Offset = 0;
    RC_TIMES Partial = { { { 0 } } };

    *Verb = IDS_VERB_COPY;
    /* TODO: copy encrypted files without decrypting them, OpenEncryptedFileRawW is a stub */
    if (Options.On[OptEfsraw] && (Job->Info.Attributes & FILE_ATTRIBUTE_ENCRYPTED))
        return ERROR_NOT_SUPPORTED;
    /* Opening the destination would empty the source */
    if (Job->DestExists && RcMayBeSameFile(Job->Source, Job->Dest, TRUE))
        return ERROR_ALREADY_EXISTS;
    Transfer.Unbuffered = Options.On[OptUnbuffered] && !Restart;
    Transfer.Report = TRUE;
    Transfer.Source = CreateFileW(Source, GENERIC_READ, RC_SHARE_ALL, NULL, OPEN_EXISTING,
                                  Flags | (Transfer.Unbuffered ? FILE_FLAG_NO_BUFFERING : FILE_FLAG_SEQUENTIAL_SCAN),
                                  NULL);
    if (Transfer.Source == INVALID_HANDLE_VALUE)
        return GetLastError();

    if (Restart && Job->DestExists && Job->DestInfo.Times.Written.QuadPart == RC_PARTIAL_TIME &&
        Job->DestInfo.Times.Created.QuadPart == Job->Info.Times.Written.QuadPart &&
        Job->DestInfo.Size <= Job->Info.Size)
    {
        Offset = Job->DestInfo.Size & ~(ULONGLONG)(RC_MEGABYTE - 1);
    }
    if (Job->DestExists && (Job->DestInfo.Attributes & RC_PROTECTING_ATTRIBUTES) &&
        !SetFileAttributesW(Dest, FILE_ATTRIBUTE_NORMAL))
    {
        Error = GetLastError();
        *Verb = IDS_VERB_ATTRIBUTES;
        CloseHandle(Transfer.Source);
        return Error;
    }
    Transfer.Dest = CreateFileW(Dest, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, NULL,
                                Offset ? OPEN_EXISTING : Options.On[OptCreate] ? OPEN_ALWAYS : CREATE_ALWAYS,
                                Flags | (Transfer.Unbuffered ? FILE_FLAG_NO_BUFFERING : 0), NULL);
    if (Transfer.Dest == INVALID_HANDLE_VALUE)
    {
        Error = GetLastError();
        CloseHandle(Transfer.Source);
        return Error;
    }

    if (Restart)
    {
        Partial.Created = Job->Info.Times.Written;
        Partial.Written.QuadPart = RC_PARTIAL_TIME;
        Error = RcSetBasicInfo(Transfer.Dest, &Partial, TRUE, 0);
    }
    if (!Error && !Options.On[OptCreate])
    {
        Error = RcCopyData(&Transfer, Sparse, Offset);
        if (!Error && (Backup || !(Options.CopyFlags & COPY_NO_STREAMS)))
            Error = RcCopyStreams(Transfer.Source, Source, Dest, Flags);
    }
    if (Error)
    {
        CloseHandle(Transfer.Dest);
        if (!Restart && !(Options.On[OptCreate] && Job->DestExists))
            DeleteFileW(Dest);
    }
    else
    {
        Error = RcFinishFile(Transfer.Dest, Job, Source, Dest, Verb);
        if (!CloseHandle(Transfer.Dest) && !Error)
            Error = GetLastError();
    }
    CloseHandle(Transfer.Source);
    return Error;
}

DWORD
RcDeleteFile(_In_ PCWSTR Path, _In_ ULONG Attributes)
{
    PWSTR System = RcSystemPath(Path);
    DWORD Error = ERROR_SUCCESS;

    if (Attributes & RC_SETTABLE_ATTRIBUTES)
        SetFileAttributesW(System, FILE_ATTRIBUTE_NORMAL);
    if (!DeleteFileW(System))
        Error = GetLastError();
    free(System);
    return Error;
}

DWORD
RcDeleteDirectory(_In_ PCWSTR Path, _In_ ULONG Attributes)
{
    PWSTR System = RcSystemPath(Path);
    DWORD Error = ERROR_SUCCESS;

    if (Attributes & FILE_ATTRIBUTE_READONLY)
        SetFileAttributesW(System, Attributes & RC_SETTABLE_ATTRIBUTES & ~FILE_ATTRIBUTE_READONLY);
    if (!RemoveDirectoryW(System))
        Error = GetLastError();
    free(System);
    return Error;
}

static DWORD
RcCheckCopy(_In_ PCWSTR Source, _In_ PCWSTR Dest)
{
    RC_INFO From, To;
    DWORD Error = RcReadInfo(Source, TRUE, &From);

    if (!Error)
        Error = RcReadInfo(Dest, TRUE, &To);
    if (!Error && (From.Size != To.Size || RcIsSameFile(Source, Dest, TRUE)))
        Error = ERROR_WRITE_FAULT;
    return Error;
}

DWORD
RcCopyFile(_In_ const RC_JOB *Job, _Out_ PUINT Verb)
{
    PWSTR Source = RcSystemPath(Job->Source), Dest = RcSystemPath(Job->Dest);
    DWORD Error;

    *Verb = IDS_VERB_COPY;
    if (Job->CopyLink)
    {
        Error = RcCopyLink(Job->Source, Job->Dest, &Job->Info, FALSE);
    }
    else
    {
        Error = RcCopyContents(Job, Source, Dest, Options.On[OptBackup],
                               Options.On[OptRestart] || Options.On[OptRestartBackup], Verb);
        if (Error == ERROR_ACCESS_DENIED && Options.On[OptRestartBackup])
            Error = RcCopyContents(Job, Source, Dest, TRUE, FALSE, Verb);
    }
    if (!Error && (Options.CopyFlags & COPY_ATTRIBUTES) && (Options.AddAttributes & FILE_ATTRIBUTE_ENCRYPTED) &&
        !EncryptFileW(Dest))
    {
        *Verb = IDS_VERB_ATTRIBUTES;
        Error = GetLastError();
    }
    if (!Error && !Job->KeepSource && !Options.On[OptCreate] && (Options.On[OptMov] || Options.On[OptMove]))
    {
        *Verb = IDS_VERB_DELETE_SOURCE;
        if (!Job->CopyLink)
            Error = RcCheckCopy(Job->Source, Job->Dest);
        if (!Error)
            Error = RcDeleteFile(Job->Source, Job->Info.Attributes);
    }
    else if (!Error && Options.On[OptArchiveReset])
    {
        Error = Job->Info.Attributes & RC_SETTABLE_ATTRIBUTES & ~FILE_ATTRIBUTE_ARCHIVE;
        *Verb = IDS_VERB_ATTRIBUTES;
        Error = SetFileAttributesW(Source, Error ? Error : FILE_ATTRIBUTE_NORMAL) ? ERROR_SUCCESS : GetLastError();
    }
    free(Source);
    free(Dest);
    return Error;
}

DWORD
RcFixFile(_In_ const RC_JOB *Job, _In_ ULONG Flags, _Out_ PUINT Verb)
{
    PWSTR Source = RcSystemPath(Job->Source), Dest = RcSystemPath(Job->Dest);
    HANDLE Handle;
    DWORD Error;

    *Verb = IDS_VERB_SECURITY;
    Error = RcCopySecurity(Source, Dest, Flags);
    if (!Error && (Flags & (COPY_TIMES | COPY_ATTRIBUTES)))
    {
        *Verb = IDS_VERB_ATTRIBUTES;
        Handle = CreateFileW(Dest, FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES, RC_SHARE_ALL, NULL, OPEN_EXISTING,
                             FILE_FLAG_BACKUP_SEMANTICS, NULL);
        if (Handle == INVALID_HANDLE_VALUE)
        {
            Error = GetLastError();
        }
        else
        {
            Error = RcSetBasicInfo(Handle, Flags & COPY_TIMES ? &Job->Info.Times : NULL, TRUE,
                                   Flags & COPY_ATTRIBUTES ? RcFileAttributes(Job->Info.Attributes) : 0);
            CloseHandle(Handle);
        }
    }
    free(Source);
    free(Dest);
    return Error;
}

DWORD
RcCreatePath(_In_ PCWSTR Path)
{
    PWSTR Parent, Last, System = RcSystemPath(Path);
    DWORD Error = CreateDirectoryW(System, NULL) ? ERROR_SUCCESS : GetLastError();

    if (Error == ERROR_PATH_NOT_FOUND)
    {
        Parent = RcFormat(L"%s", Path);
        Last = Parent + wcslen(Parent);
        if (Last > Parent && Last[-1] == L'\\')
            Last[-1] = UNICODE_NULL;
        Last = wcsrchr(Parent, L'\\');
        if (Last && Last > Parent + 2)
        {
            Last[1] = UNICODE_NULL;
            if (!RcCreatePath(Parent))
                Error = CreateDirectoryW(System, NULL) ? ERROR_SUCCESS : GetLastError();
        }
        free(Parent);
    }
    free(System);
    return Error == ERROR_ALREADY_EXISTS ? ERROR_SUCCESS : Error;
}

static DWORD
RcReadLink(_In_ PCWSTR Path, _Out_ PREPARSE_DATA_BUFFER Data, _Out_ PDWORD Size)
{
    HANDLE Handle = RcOpenForInfo(Path, FALSE);
    DWORD Error = ERROR_SUCCESS;

    *Size = 0;
    if (Handle == INVALID_HANDLE_VALUE)
        return GetLastError();
    if (!DeviceIoControl(Handle, FSCTL_GET_REPARSE_POINT, NULL, 0, Data, MAXIMUM_REPARSE_DATA_BUFFER_SIZE, Size, NULL))
        Error = GetLastError();
    CloseHandle(Handle);
    return Error;
}

/* The tag and the target must be those of the source, in another file */
static DWORD
RcCheckLink(_In_ PCWSTR Source, _In_ PCWSTR Link, _In_ const REPARSE_DATA_BUFFER *Data, _In_ DWORD Size)
{
    PREPARSE_DATA_BUFFER Written = RcAlloc(MAXIMUM_REPARSE_DATA_BUFFER_SIZE);
    DWORD WrittenSize, Error = RcReadLink(Link, Written, &WrittenSize);

    if (!Error && (WrittenSize != Size || memcmp(Data, Written, Size) || RcIsSameFile(Source, Link, FALSE)))
        Error = ERROR_WRITE_FAULT;
    free(Written);
    return Error;
}

static DWORD
RcWriteLink(_In_ PCWSTR Link, _In_ PREPARSE_DATA_BUFFER Data, _In_ DWORD Size, _In_ const RC_INFO *Info, _In_ BOOL Directory)
{
    PWSTR System = RcSystemPath(Link);
    DWORD Returned, Error = ERROR_SUCCESS;
    HANDLE Handle;

    if (Directory && !CreateDirectoryW(System, NULL))
    {
        Error = GetLastError();
        free(System);
        return Error;
    }
    Handle = CreateFileW(System, GENERIC_WRITE, 0, NULL, Directory ? OPEN_EXISTING : CREATE_NEW,
                         FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (Handle == INVALID_HANDLE_VALUE)
    {
        Error = GetLastError();
        if (Directory)
            RemoveDirectoryW(System);
        free(System);
        return Error;
    }
    if (!DeviceIoControl(Handle, FSCTL_SET_REPARSE_POINT, Data, Size, NULL, 0, &Returned, NULL))
        Error = GetLastError();
    else
        Error = RcSetBasicInfo(Handle, &Info->Times,
                               !Directory || Options.On[OptMove] || (Options.DirFlags & COPY_TIMES),
                               Info->Attributes & RC_SETTABLE_ATTRIBUTES);
    /* A move removes the source next. Not every file system can flush a folder */
    if (!Error && (Options.On[OptMov] || Options.On[OptMove]))
        FlushFileBuffers(Handle);
    CloseHandle(Handle);
    if (Error && Directory)
        RemoveDirectoryW(System);
    else if (Error)
        DeleteFileW(System);
    free(System);
    return Error;
}

static DWORD
RcDeleteLink(_In_ PCWSTR Link, _In_ ULONG Attributes, _In_ BOOL Directory)
{
    return Directory ? RcDeleteDirectory(Link, Attributes) : RcDeleteFile(Link, Attributes);
}

static DWORD
RcRename(_In_ PCWSTR From, _In_ PCWSTR To)
{
    PWSTR FromPath = RcSystemPath(From), ToPath = RcSystemPath(To);
    DWORD Error = MoveFileExW(FromPath, ToPath, 0) ? ERROR_SUCCESS : GetLastError();

    free(FromPath);
    free(ToPath);
    return Error;
}

static VOID
RcReportLeft(_In_ DWORD Error, _In_ PCWSTR Path)
{
    if (!Error)
        return;
    RcLock();
    RcPrintError(Error, IDS_VERB_DEST, Path);
    RcWrite(L"\n");
    RcUnlock();
}

/* A folder cannot be replaced in one step, so the old entry waits under another name until the new one is in place */
static DWORD
RcReplaceWithLink(_In_ PCWSTR Source, _In_ PCWSTR New, _In_ PCWSTR Dest, _In_ const REPARSE_DATA_BUFFER *Data,
                  _In_ DWORD Size, _In_ ULONG OldAttributes, _In_ BOOL Directory)
{
    PWSTR Old = RcFormat(L"%s.%08lx.old", Dest, GetCurrentProcessId());
    DWORD Error = RcRename(Dest, Old);

    if (!Error)
    {
        Error = RcRename(New, Dest);
        if (!Error)
        {
            Error = RcCheckLink(Source, Dest, Data, Size);
            if (!Error)
                Error = RcDeleteLink(Old, OldAttributes, Directory);
            if (Error)
                RcReportLeft(RcRename(Dest, New), Dest);
        }
        if (Error)
            RcReportLeft(RcRename(Old, Dest), Old);
    }
    free(Old);
    return Error;
}

DWORD
RcCopyLink(_In_ PCWSTR Source, _In_ PCWSTR Dest, _In_ const RC_INFO *Info, _In_ BOOL Directory)
{
    PREPARSE_DATA_BUFFER Data = RcAlloc(MAXIMUM_REPARSE_DATA_BUFFER_SIZE);
    DWORD Size, Error = RcReadLink(Source, Data, &Size);
    PWSTR New = NULL;
    PCWSTR Written;
    RC_INFO Old;

    if (!Error)
    {
        Error = RcReadInfo(Dest, FALSE, &Old);
        if (!Error)
        {
            if (((Old.Attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) != Directory ||
                (Directory && !(Old.Attributes & FILE_ATTRIBUTE_REPARSE_POINT)) || RcMayBeSameFile(Source, Dest, FALSE))
            {
                Error = ERROR_ALREADY_EXISTS;
            }
            else
                New = RcFormat(L"%s.%08lx.new", Dest, GetCurrentProcessId());
        }
        else if (Error == ERROR_FILE_NOT_FOUND || Error == ERROR_PATH_NOT_FOUND)
            Error = ERROR_SUCCESS;
    }
    Written = New ? New : Dest;
    if (!Error)
        Error = RcWriteLink(Written, Data, Size, Info, Directory);
    if (!Error)
    {
        Error = RcCheckLink(Source, Written, Data, Size);
        if (!Error && New)
            Error = RcReplaceWithLink(Source, New, Dest, Data, Size, Old.Attributes, Directory);
        if (Error)
            RcReportLeft(RcDeleteLink(Written, Info->Attributes, Directory), Written);
    }
    free(New);
    free(Data);
    return Error;
}

static DWORD
RcCopyEas(_In_ HANDLE Source, _In_ HANDLE Dest)
{
    PVOID Buffer = RcAlloc(RC_MAX_EAS);
    IO_STATUS_BLOCK IoStatus;
    NTSTATUS Status;

    Status = NtQueryEaFile(Source, &IoStatus, Buffer, RC_MAX_EAS, FALSE, NULL, 0, NULL, TRUE);
    if (NT_SUCCESS(Status) && IoStatus.Information)
        Status = NtSetEaFile(Dest, &IoStatus, Buffer, (ULONG)IoStatus.Information);
    else
        Status = STATUS_SUCCESS;
    free(Buffer);
    return NT_SUCCESS(Status) ? ERROR_SUCCESS : RtlNtStatusToDosError(Status);
}

DWORD
RcFinishDirectory(_In_ PCWSTR Source, _In_ PCWSTR Dest, _In_ const RC_INFO *Info, _In_ BOOL New, _Out_ PUINT Verb)
{
    PWSTR SourcePath = RcSystemPath(Source), DestPath = RcSystemPath(Dest);
    ULONG Flags = Options.DirFlags, Attributes = 0;
    HANDLE From = INVALID_HANDLE_VALUE, To;
    DWORD Error = ERROR_SUCCESS;

    *Verb = IDS_VERB_DIR_SECURITY;
    if (New || Options.On[OptSecfix])
        Error = RcCopySecurity(SourcePath, DestPath, Options.CopyFlags);
    if (Error || (!New && !Flags))
        goto Done;

    *Verb = IDS_VERB_DIR_TIMES;
    To = CreateFileW(DestPath, FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES | (Flags & COPY_EAS ? FILE_WRITE_EA : 0),
                     RC_SHARE_ALL, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (To == INVALID_HANDLE_VALUE)
    {
        Error = GetLastError();
        goto Done;
    }
    if (Flags & (COPY_DATA | COPY_EAS))
    {
        From = CreateFileW(SourcePath, FILE_READ_ATTRIBUTES | (Flags & COPY_EAS ? FILE_READ_EA : 0), RC_SHARE_ALL, NULL,
                           OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
        if (From == INVALID_HANDLE_VALUE)
            Error = GetLastError();
        if (!Error && (Flags & COPY_DATA) && !(Flags & COPY_NO_STREAMS))
            Error = RcCopyStreams(From, SourcePath, DestPath, FILE_FLAG_BACKUP_SEMANTICS);
        if (!Error && (Flags & COPY_EAS))
            Error = RcCopyEas(From, To);
        if (From != INVALID_HANDLE_VALUE)
            CloseHandle(From);
    }
    if (New || (Flags & COPY_ATTRIBUTES))
    {
        Attributes = Info->Attributes & RC_SETTABLE_ATTRIBUTES;
        Attributes = Attributes ? Attributes : FILE_ATTRIBUTE_NORMAL;
    }
    if (!Error)
        Error = RcSetBasicInfo(To, &Info->Times, (Flags & COPY_TIMES) || Options.On[OptMove], Attributes);
    CloseHandle(To);

Done:
    free(SourcePath);
    free(DestPath);
    return Error;
}
