/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the drive letters a directory has before it becomes the device map of a process
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"

#define STEP_FAILED      0x80000000
#define SYSTEM_MAPPED    0x001
#define SYSTEM_TO_PIPES  0x002
#define FREE_MAPPED      0x004
#define FREE_TO_VOLUME   0x008
#define FREE_SAME_TYPE   0x010
#define OTHER_UNMAPPED   0x020
#define DELETED_TO_LIVE  0x040
#define SECOND_TO_PIPES  0x080
#define AGAIN_TO_PIPES   0x100
#define EVERYTHING       0x1FF

static
BOOL
AddLink(HANDLE Directory, PCWSTR Name, PCWSTR Target, PHANDLE Link)
{
    OBJECT_ATTRIBUTES ObjectAttributes;
    UNICODE_STRING LinkName, LinkTarget;

    RtlInitUnicodeString(&LinkName, Name);
    RtlInitUnicodeString(&LinkTarget, Target);
    InitializeObjectAttributes(&ObjectAttributes, &LinkName, OBJ_CASE_INSENSITIVE, Directory, NULL);
    return NT_SUCCESS(NtCreateSymbolicLinkObject(Link, SYMBOLIC_LINK_ALL_ACCESS, &ObjectAttributes, &LinkTarget));
}

static
HANDLE
AddDirectory(VOID)
{
    OBJECT_ATTRIBUTES ObjectAttributes;
    HANDLE Directory;

    InitializeObjectAttributes(&ObjectAttributes, NULL, 0, NULL, NULL);
    return NT_SUCCESS(NtCreateDirectoryObject(&Directory, DIRECTORY_ALL_ACCESS, &ObjectAttributes)) ? Directory : NULL;
}

static
BOOL
UseMap(HANDLE Directory)
{
    return NT_SUCCESS(NtSetInformationProcess(NtCurrentProcess(), ProcessDeviceMap, &Directory, sizeof(Directory)));
}

/* Opens the root of a drive and tells what kind of device answered, and which volume it is */
static
DEVICE_TYPE
DeviceBehind(WCHAR Letter, PULONG Serial)
{
    WCHAR Path[] = L"\\??\\?:\\";
    UCHAR Buffer[sizeof(FILE_FS_VOLUME_INFORMATION) + 64 * sizeof(WCHAR)];
    PFILE_FS_VOLUME_INFORMATION Volume = (PFILE_FS_VOLUME_INFORMATION)Buffer;
    FILE_FS_DEVICE_INFORMATION Device;
    OBJECT_ATTRIBUTES ObjectAttributes;
    IO_STATUS_BLOCK IoStatusBlock;
    UNICODE_STRING Name;
    NTSTATUS Status;
    HANDLE File;

    *Serial = 0;
    Path[4] = Letter;
    RtlInitUnicodeString(&Name, Path);
    InitializeObjectAttributes(&ObjectAttributes, &Name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    Status = NtOpenFile(&File, FILE_READ_ATTRIBUTES | SYNCHRONIZE, &ObjectAttributes, &IoStatusBlock,
                        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, FILE_SYNCHRONOUS_IO_NONALERT);
    if (!NT_SUCCESS(Status))
        return 0;

    Status = NtQueryVolumeInformationFile(File, &IoStatusBlock, &Device, sizeof(Device), FileFsDeviceInformation);
    if (NT_SUCCESS(Status) && Device.DeviceType != FILE_DEVICE_NAMED_PIPE &&
        NT_SUCCESS(NtQueryVolumeInformationFile(File, &IoStatusBlock, Volume, sizeof(Buffer), FileFsVolumeInformation)))
    {
        *Serial = Volume->VolumeSerialNumber;
    }
    NtClose(File);
    return NT_SUCCESS(Status) ? Device.DeviceType : 0;
}

/* Runs in a process of its own, which loses its system drive on the way */
static
DWORD
RunChild(WCHAR System, WCHAR Free)
{
    WCHAR SystemName[] = L"?:", FreeName[] = L"?:", Target[MAX_PATH];
    HANDLE Directory, Second, SystemLink, FreeLink, OtherLink, SecondLink;
    PROCESS_DEVICEMAP_INFORMATION Before, After;
    ULONG LiveSerial, Serial;
    DEVICE_TYPE LiveType;
    DWORD Result = 0;

    SystemName[0] = System;
    FreeName[0] = Free;
    LiveType = DeviceBehind(System, &LiveSerial);
    if (!LiveType || !QueryDosDeviceW(SystemName, Target, ARRAYSIZE(Target)) ||
        !NT_SUCCESS(NtQueryInformationProcess(NtCurrentProcess(), ProcessDeviceMap, &Before, sizeof(Before.Query), NULL)))
    {
        return STEP_FAILED | 1;
    }

    Directory = AddDirectory();
    Second = AddDirectory();
    if (!Directory || !Second ||
        !AddLink(Directory, SystemName, L"\\Device\\NamedPipe", &SystemLink) ||
        !AddLink(Directory, FreeName, Target, &FreeLink) ||
        !AddLink(Directory, L"NoDrive:", Target, &OtherLink) ||
        !AddLink(Second, SystemName, L"\\Device\\NamedPipe", &SecondLink))
    {
        return STEP_FAILED | 2;
    }

    if (!UseMap(Directory))
        return STEP_FAILED | 3;
    if (!NT_SUCCESS(NtQueryInformationProcess(NtCurrentProcess(), ProcessDeviceMap, &After, sizeof(After.Query), NULL)))
        return STEP_FAILED | 4;

    if (After.Query.DriveMap & (1 << (System - L'A')))
        Result |= SYSTEM_MAPPED;
    if (After.Query.DriveMap & (1 << (Free - L'A')))
        Result |= FREE_MAPPED;
    if (After.Query.DriveType[Free - L'A'] == Before.Query.DriveType[System - L'A'])
        Result |= FREE_SAME_TYPE;
    if (After.Query.DriveMap == (Before.Query.DriveMap | (1 << (Free - L'A'))))
        Result |= OTHER_UNMAPPED;

    if (DeviceBehind(System, &Serial) == FILE_DEVICE_NAMED_PIPE)
        Result |= SYSTEM_TO_PIPES;
    if (DeviceBehind(Free, &Serial) == LiveType && Serial == LiveSerial)
        Result |= FREE_TO_VOLUME;

    /* Another map in its place, and back to the first one */
    if (!UseMap(Second))
        return STEP_FAILED | 5;
    if (DeviceBehind(System, &Serial) == FILE_DEVICE_NAMED_PIPE && DeviceBehind(Free, &Serial) == 0)
        Result |= SECOND_TO_PIPES;
    if (!UseMap(Directory))
        return STEP_FAILED | 6;
    if (DeviceBehind(System, &Serial) == FILE_DEVICE_NAMED_PIPE)
        Result |= AGAIN_TO_PIPES;

    /* The last handle takes the link with it */
    NtClose(SystemLink);
    if (DeviceBehind(System, &Serial) == LiveType && Serial == LiveSerial)
        Result |= DELETED_TO_LIVE;
    return Result;
}

START_TEST(DeviceMapLinks)
{
    WCHAR Program[MAX_PATH], WindowsDir[MAX_PATH], CommandLine[2 * MAX_PATH], System, Free;
    PROCESS_INFORMATION ProcessInfo;
    STARTUPINFOW StartupInfo = { sizeof(StartupInfo) };
    DWORD Drives, Result = STEP_FAILED;
    char **Arguments;

    if (winetest_get_mainargs(&Arguments) >= 4)
        ExitProcess(RunChild(Arguments[2][0], Arguments[3][0]));

    GetModuleFileNameW(NULL, Program, ARRAYSIZE(Program));
    GetWindowsDirectoryW(WindowsDir, ARRAYSIZE(WindowsDir));
    System = (WCHAR)(WindowsDir[0] & ~0x20);
    Drives = GetLogicalDrives();
    for (Free = L'Z'; Free > L'C' && (Drives & (1 << (Free - L'A'))); Free--);
    ok(Free > L'C', "All drive letters are in use\n");

    StringCchPrintfW(CommandLine, ARRAYSIZE(CommandLine), L"\"%s\" DeviceMapLinks %c %c", Program, System, Free);
    if (!CreateProcessW(Program, CommandLine, NULL, NULL, FALSE, 0, NULL, NULL, &StartupInfo, &ProcessInfo))
    {
        ok(FALSE, "CreateProcessW failed: %lu\n", GetLastError());
        return;
    }
    CloseHandle(ProcessInfo.hThread);
    WaitForSingleObject(ProcessInfo.hProcess, INFINITE);
    GetExitCodeProcess(ProcessInfo.hProcess, &Result);
    CloseHandle(ProcessInfo.hProcess);

    ok((Result & ~EVERYTHING) == 0, "The child stopped early: 0x%lx\n", Result);
    if (Result & ~EVERYTHING)
        return;
    ok(Result & SYSTEM_MAPPED, "The system drive is missing from the drive map\n");
    ok(Result & SYSTEM_TO_PIPES, "A link made before the map is passed over for the drive of the system\n");
    ok(Result & FREE_MAPPED, "A new letter is missing from the drive map\n");
    ok(Result & FREE_TO_VOLUME, "A new letter does not lead to its volume\n");
    ok(Result & FREE_SAME_TYPE, "A new letter does not have the type of its volume\n");
    ok(Result & OTHER_UNMAPPED, "The drive map has letters nobody defined\n");
    ok(Result & SECOND_TO_PIPES, "The second map does not answer for its own links only\n");
    ok(Result & AGAIN_TO_PIPES, "The first map lost its link when it was used again\n");
    ok(Result & DELETED_TO_LIVE, "A deleted link does not give the letter back to the system\n");
}
