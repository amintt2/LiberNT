/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The name lengths of a 32-bit rename or link request reach the native call unchanged
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdlib.h>
#include <string.h>
#include <hostcrt.h>
#include "ntstatus.h"
#define WIN32_NO_STATUS
#include "windef.h"
#include "winbase.h"
#include "winternl.h"
static struct { TEB Teb; TEB32 Teb32; } Thread;
#define NtCurrentTeb() (&Thread.Teb)
/* A pointer of this process has more than 32 bits: an argument is the index of one */
#define get_ptr ArgumentPointer
#include "dll/win32/wow64/wow64_private.h"
#undef get_ptr
static void *get_ptr(UINT **Values);
#include "dll/win32/wow64/file.c"
#include <hostcheck.h>

#define NATIVE_NAME FIELD_OFFSET(FILE_RENAME_INFORMATION, FileName)
#define GUEST_NAME FIELD_OFFSET(FILE_RENAME_INFORMATION32, FileName)
#define FILE_HANDLE 0x44
#define FOLDER_HANDLE 0x48
#define SYSTEM_HANDLE 0x4C
#define PREFIX L"\\??\\C:\\windows\\"

WCHAR wow64_windows_dir[MAX_PATH] = L"\\??\\C:\\windows";
WCHAR wow64_windows_prefix[MAX_PATH] = PREFIX;
WCHAR wow64_native_dir[MAX_PATH] = L"\\??\\C:\\windows\\system32";
WCHAR wow64_guest_dir[MAX_PATH] = L"\\??\\C:\\windows\\SysWOW64";
USHORT native_machine = IMAGE_FILE_MACHINE_TARGET_HOST, current_machine = IMAGE_FILE_MACHINE_I386;

static void *Pointers[2], *Blocks[8];
static ULONG BlockCount, Calls, Size, SeenNameLength;
static BOOL NoMemory;
static HANDLE SeenRoot;
static ULONG SeenFlags;
static PWCHAR SeenName;

static void *get_ptr(UINT **Values)
{
    return Pointers[*(*Values)++];
}

void *WINAPI Wow64AllocateTemp(SIZE_T Bytes)
{
    HOST_CHECK(BlockCount < RTL_NUMBER_OF(Blocks));
    return NoMemory ? NULL : (Blocks[BlockCount++] = malloc(Bytes));
}

NTSTATUS WINAPI NtQueryInformationFile(HANDLE File, PIO_STATUS_BLOCK Io, PVOID Buffer, ULONG Length, FILE_INFORMATION_CLASS Class)
{
    ((PFILE_INTERNAL_INFORMATION)Buffer)->IndexNumber.QuadPart = (LONG_PTR)File;
    return STATUS_SUCCESS;
}

NTSTATUS WINAPI NtQueryVolumeInformationFile(HANDLE File, PIO_STATUS_BLOCK Io, PVOID Buffer, ULONG Length, FS_INFORMATION_CLASS Class)
{
    ((PFILE_FS_VOLUME_INFORMATION)Buffer)->VolumeSerialNumber = 1;
    return STATUS_SUCCESS;
}

/* What the I/O manager checks, in its order */
NTSTATUS WINAPI NtSetInformationFile(HANDLE File, PIO_STATUS_BLOCK Io, PVOID Buffer, ULONG Length, FILE_INFORMATION_CLASS Class)
{
    PFILE_RENAME_INFORMATION Information = Buffer;
    NTSTATUS Status = STATUS_SUCCESS;

    Calls++;
    Size = Length;
    if (Length < sizeof(*Information))
        return STATUS_INFO_LENGTH_MISMATCH;
    if (File != (HANDLE)FILE_HANDLE)
        return STATUS_INVALID_HANDLE;
    SeenNameLength = Information->FileNameLength;
    SeenRoot = Information->RootDirectory;
    SeenFlags = Information->Flags;
    if (SeenNameLength == 0 || SeenNameLength % sizeof(WCHAR) || SeenNameLength > Length - NATIVE_NAME)
        return STATUS_INVALID_PARAMETER;
    SeenName = malloc(SeenNameLength);
    memcpy(SeenName, Information->FileName, SeenNameLength);
    Io->Status = Status;
    Io->Information = 0;
    return Status;
}

/* Sends a request of Room name bytes that says its name has NameLength bytes; the name starts with Start */
static NTSTATUS Send(FILE_INFORMATION_CLASS Class, ULONG File, ULONG Root, PCWSTR Start, ULONG Room, ULONG NameLength)
{
    UINT Arguments[] = { File, 0, 1, GUEST_NAME + Room, Class };
    FILE_RENAME_INFORMATION32 *Request = malloc(GUEST_NAME + Room);
    IO_STATUS_BLOCK32 Io = { 0 };
    NTSTATUS Status;
    ULONG i;

    Request->Flags = 1;
    Request->RootDirectory = Root;
    Request->FileNameLength = NameLength;
    for (i = 0; i < Room / sizeof(WCHAR); i++)
        Request->FileName[i] = i < wcslen(Start) ? Start[i] : L'q';
    Pointers[0] = &Io;
    Pointers[1] = Request;
    free(SeenName);
    SeenName = NULL;
    Calls = Size = SeenNameLength = BlockCount = 0;
    Status = wow64_NtSetInformationFile(Arguments);
    for (i = 0; i < BlockCount; i++)
        free(Blocks[i]);
    free(Request);
    return Status;
}

static void Accepted(FILE_INFORMATION_CLASS Class, ULONG Root, PCWSTR Start, ULONG Room, ULONG NameLength, ULONG SeenAs, PCWSTR SeenStart, ULONG SeenIn)
{
    NTSTATUS Status = Send(Class, FILE_HANDLE, Root, Start, Room, NameLength);
    ULONG i, Length = (ULONG)wcslen(SeenStart);

    HOST_CHECK_MSG(Status == STATUS_SUCCESS && Calls == 1, "class %d, root %x, name %u of %u: status %x, %u calls", Class, Root, NameLength, Room, Status, Calls);
    HOST_CHECK_MSG(SeenNameLength == SeenAs && Size >= NATIVE_NAME + SeenAs, "class %d, root %x, name %u: seen %u in %u", Class, Root, NameLength, SeenNameLength, Size);
    HOST_CHECK(SeenRoot == ULongToHandle(SeenIn) && SeenFlags == 1);
    if (!SeenName || SeenNameLength != SeenAs)
        return;
    for (i = 0; i < SeenAs / sizeof(WCHAR); i++)
    {
        if (SeenName[i] != (i < Length ? SeenStart[i] : L'q'))
            break;
    }
    HOST_CHECK_MSG(i == SeenAs / sizeof(WCHAR), "class %d, root %x, name %u: character %u differs", Class, Root, NameLength, i);
}

static void Refused(FILE_INFORMATION_CLASS Class, ULONG Root, ULONG Room, ULONG NameLength)
{
    NTSTATUS Status = Send(Class, FILE_HANDLE, Root, L"", Room, NameLength);

    HOST_CHECK_MSG(Status == STATUS_INVALID_PARAMETER && Calls == 1 && SeenNameLength == NameLength,
                   "class %d, root %x, name %u of %u: status %x, %u calls, seen %u", Class, Root, NameLength, Room, Status, Calls, SeenNameLength);
    Status = Send(Class, 0x50, Root, L"", Room, NameLength);
    HOST_CHECK_MSG(Status == STATUS_INVALID_HANDLE, "class %d, name %u of %u, wrong handle: status %x", Class, NameLength, Room, Status);
}

int main(void)
{
    static const FILE_INFORMATION_CLASS Classes[] =
    {
        FileRenameInformation, FileRenameInformationEx, FileLinkInformation, FileLinkInformationEx
    };
    static const ULONG Lengths[] = { 2, 4, 6, 510, 0xFFFC, 0xFFFE, 0x10000, 0x10002, 0x20008 };
    static const ULONG Wrong[] = { 0, 1, 3, 7, 10, 12, 0xFFFF, 0x10000, 0x10002, 0x10008, 0x80000000, 0xFFFFFFF4, 0xFFFFFFFE, 0xFFFFFFFF };
    const ULONG Prefix = (ULONG)wcslen(PREFIX) * sizeof(WCHAR), System = (ULONG)(wcslen(wow64_guest_dir) + 1) * sizeof(WCHAR);
    ULONG i, j, Root;

    windir_id.index.QuadPart = 1;
    sysdir_id.index.QuadPart = SYSTEM_HANDLE;
    windir_id.serial = sysdir_id.serial = 1;
    windir_id.valid = sysdir_id.valid = TRUE;

    for (i = 0; i < RTL_NUMBER_OF(Classes); i++)
    {
        for (Root = 0; Root <= FOLDER_HANDLE; Root += FOLDER_HANDLE)
        {
            for (j = 0; j < RTL_NUMBER_OF(Lengths); j++)
            {
                Accepted(Classes[i], Root, L"", max(Lengths[j], 4), Lengths[j], Lengths[j], L"", Root);
                Accepted(Classes[i], Root, L"", Lengths[j] + 12, Lengths[j], Lengths[j], L"", Root);
            }
            for (j = 0; j < RTL_NUMBER_OF(Wrong); j++)
                Refused(Classes[i], Root, 8, Wrong[j]);
            Refused(Classes[i], Root, 4, 6);
            Refused(Classes[i], Root, 0x10000, 0x10002);
        }

        /* redirected, then too long to be */
        Accepted(Classes[i], 0, PREFIX L"system32\\", 200, 200, 200, PREFIX L"SysWOW64\\", 0);
        Accepted(Classes[i], 0, PREFIX L"regedit.exe\\", 200, 200, 218, PREFIX L"SysWOW64\\regedit.exe\\", 0);
        Accepted(Classes[i], 0, PREFIX L"regedit.exe\\", 0xFFFC - 18, 0xFFFC - 18, 0xFFFC, PREFIX L"SysWOW64\\regedit.exe\\", 0);
        Accepted(Classes[i], 0, PREFIX L"regedit.exe\\", 0xFFFE - 18, 0xFFFE - 18, 0xFFFE - 18, PREFIX L"regedit.exe\\", 0);
        Accepted(Classes[i], 0, PREFIX L"regedit.exe\\", 0xFFF8, 0xFFF8, 0xFFF8, PREFIX L"regedit.exe\\", 0);
        Accepted(Classes[i], SYSTEM_HANDLE, L"", 4, 2, System + 2, L"\\??\\C:\\windows\\SysWOW64\\", 0);
        Accepted(Classes[i], SYSTEM_HANDLE, L"", 0xFFFC - System, 0xFFFC - System, 0xFFFC, L"\\??\\C:\\windows\\SysWOW64\\", 0);
        Accepted(Classes[i], SYSTEM_HANDLE, L"", 0xFFFE - System, 0xFFFE - System, 0xFFFE - System, L"", SYSTEM_HANDLE);
        Accepted(Classes[i], SYSTEM_HANDLE, L"", 0xFFF0, 0xFFF0, 0xFFF0, L"", SYSTEM_HANDLE);

        HOST_CHECK(Send(Classes[i], FILE_HANDLE, 0, L"", 2, 2) == STATUS_INVALID_PARAMETER_3 && Calls == 0);
        NoMemory = TRUE;
        HOST_CHECK(Send(Classes[i], FILE_HANDLE, 0, L"", 8, 8) == STATUS_NO_MEMORY && Calls == 0);
        NoMemory = FALSE;
    }
    free(SeenName);
    return HOST_CHECK_DONE();
}
