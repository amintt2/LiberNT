/*
 * PROJECT:     LiberNT KernelBase
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The package that a dependency is resolved to, for all processes of a user
 * COPYRIGHT:   Copyright 2026 LiberNT
 *
 * A dependency stays resolved to one package until the last process of the user gives it up or ends. Each process
 * that uses a dependency has a value with the full name of the package in a volatile key of the user. The name of
 * the value holds the process ID and the start time of the process, so the value of a process that ended without
 * removing it is known as such, even when its ID is in use again.
 */

#define WIN32_NO_STATUS
#include <windows.h>
#undef WIN32_NO_STATUS
#include <ntstatus.h>
#include <winternl.h>
#include <appmodel.h>
#include <appxindex.h>
#include <strsafe.h>
#include "PackageResolution.h"

#define MODEL_KEY L"Software\\LiberNT\\AppModel"
#define RESOLUTION_KEY L"Resolved"
#define LOCK_NAMESPACE L"LiberNT.PackageResolution"
#define LOCK_NAME L"Resolutions"
#define NAMESPACE_ATTEMPTS 100
/* The lock is held for a few registry calls; a process that was suspended with it must not stop all others */
#define LOCK_TIMEOUT 30000
#define KEY_PATH_SIZE (APPX_INDEX_NAME_SIZE + 128)
#define VALUE_NAME_SIZE 32

/* ndk/iotypes.h, which the NDK headers of these include, clashes with winioctl.h */
#ifndef DIRECTORY_TRAVERSE
#define DIRECTORY_TRAVERSE 0x0002
#define DIRECTORY_CREATE_OBJECT 0x0004
#define DIRECTORY_ALL_ACCESS (STANDARD_RIGHTS_REQUIRED | 0xF)
#endif
NTSYSAPI PVOID NTAPI RtlCreateBoundaryDescriptor(PUNICODE_STRING Name, ULONG Flags);
NTSYSAPI NTSTATUS NTAPI RtlAddSIDToBoundaryDescriptor(PVOID *Boundary, PSID Sid);
NTSYSAPI VOID NTAPI RtlDeleteBoundaryDescriptor(PVOID Boundary);
NTSYSAPI NTSTATUS NTAPI NtCreatePrivateNamespace(PHANDLE Namespace, ACCESS_MASK Access, POBJECT_ATTRIBUTES Attributes,
                                                  PVOID Boundary);
NTSYSAPI NTSTATUS NTAPI NtOpenPrivateNamespace(PHANDLE Namespace, ACCESS_MASK Access, POBJECT_ATTRIBUTES Attributes,
                                                PVOID Boundary);

typedef struct _LOCK_SECURITY
{
    SECURITY_DESCRIPTOR Descriptor;
    union
    {
        ACL Acl;
        BYTE Space[sizeof(ACL) + 3 * (sizeof(ACCESS_ALLOWED_ACE) + SECURITY_MAX_SID_SIZE)];
    };
} LOCK_SECURITY, *PLOCK_SECURITY;

/* An elevated process would otherwise create objects that the other processes of the user cannot open */
static
LONG
BuildDescriptor(
    _In_ PSID User,
    _In_ ACCESS_MASK Access,
    _Out_ PLOCK_SECURITY Security)
{
    static const WELL_KNOWN_SID_TYPE Trusted[] = { WinLocalSystemSid, WinBuiltinAdministratorsSid };
    BYTE Group[SECURITY_MAX_SID_SIZE];
    ULONG Index;
    DWORD Size;

    if (!InitializeAcl(&Security->Acl, sizeof(*Security) - FIELD_OFFSET(LOCK_SECURITY, Acl), ACL_REVISION) ||
        !AddAccessAllowedAce(&Security->Acl, ACL_REVISION, Access, User))
    {
        return GetLastError();
    }
    for (Index = 0; Index < ARRAYSIZE(Trusted); Index++)
    {
        Size = sizeof(Group);
        if (!CreateWellKnownSid(Trusted[Index], NULL, Group, &Size) ||
            !AddAccessAllowedAce(&Security->Acl, ACL_REVISION, Access, Group))
        {
            return GetLastError();
        }
    }
    if (!InitializeSecurityDescriptor(&Security->Descriptor, SECURITY_DESCRIPTOR_REVISION) ||
        !SetSecurityDescriptorDacl(&Security->Descriptor, TRUE, &Security->Acl, FALSE))
    {
        return GetLastError();
    }
    return ERROR_SUCCESS;
}

/*
 * Opens the namespace of the user, which only a process with the SID of the user can create or open. A name that all
 * users share would let another one take it first. It stays open, so that the name cannot go while this process runs.
 */
static
LONG
OpenLockNamespace(
    _In_ PSID User,
    _Out_ PHANDLE Result)
{
    static HANDLE Shared;
    UNICODE_STRING Name = RTL_CONSTANT_STRING(LOCK_NAMESPACE);
    OBJECT_ATTRIBUTES Attributes;
    LOCK_SECURITY Security;
    HANDLE Namespace = NULL;
    PVOID Boundary;
    NTSTATUS Status;
    ULONG Attempt;
    LONG Error;

    if (!Shared)
    {
        Error = BuildDescriptor(User, DIRECTORY_ALL_ACCESS, &Security);
        if (Error != ERROR_SUCCESS)
            return Error;
        Boundary = RtlCreateBoundaryDescriptor(&Name, 0);
        if (!Boundary)
            return ERROR_NOT_ENOUGH_MEMORY;
        Status = RtlAddSIDToBoundaryDescriptor(&Boundary, User);
        InitializeObjectAttributes(&Attributes, NULL, 0, NULL, &Security.Descriptor);
        /* The last process that has it open can end between the two calls */
        for (Attempt = 0; NT_SUCCESS(Status) && !Namespace && Attempt < NAMESPACE_ATTEMPTS; Attempt++)
        {
            if (Attempt)
                SwitchToThread();
            Status = NtCreatePrivateNamespace(&Namespace, DIRECTORY_TRAVERSE | DIRECTORY_CREATE_OBJECT, &Attributes,
                                              Boundary);
            if (Status != STATUS_OBJECT_NAME_COLLISION)
                break;
            Status = NtOpenPrivateNamespace(&Namespace, DIRECTORY_TRAVERSE | DIRECTORY_CREATE_OBJECT, &Attributes,
                                            Boundary);
            if (Status == STATUS_OBJECT_PATH_NOT_FOUND || Status == STATUS_OBJECT_NAME_NOT_FOUND)
            {
                Namespace = NULL;
                Status = STATUS_SUCCESS;
            }
        }
        RtlDeleteBoundaryDescriptor(Boundary);
        if (!NT_SUCCESS(Status))
            return RtlNtStatusToDosError(Status);
        if (!Namespace)
            return ERROR_TIMEOUT;
        /* Another thread can have opened it at the same time */
        if (InterlockedCompareExchangePointer(&Shared, Namespace, NULL))
            NtClose(Namespace);
    }
    *Result = Shared;
    return ERROR_SUCCESS;
}

LONG
LockResolutions(
    _In_ PSID User,
    _Out_ PHANDLE Lock)
{
    UNICODE_STRING Name = RTL_CONSTANT_STRING(LOCK_NAME);
    OBJECT_ATTRIBUTES Attributes;
    LOCK_SECURITY Security;
    HANDLE Namespace, Mutex;
    NTSTATUS Status;
    DWORD Wait;
    LONG Error;

    *Lock = NULL;
    Error = OpenLockNamespace(User, &Namespace);
    if (Error == ERROR_SUCCESS)
        Error = BuildDescriptor(User, MUTEX_ALL_ACCESS, &Security);
    if (Error != ERROR_SUCCESS)
        return Error;
    InitializeObjectAttributes(&Attributes, &Name, OBJ_OPENIF, Namespace, &Security.Descriptor);
    Status = NtCreateMutant(&Mutex, SYNCHRONIZE, &Attributes, FALSE);
    if (!NT_SUCCESS(Status))
        return RtlNtStatusToDosError(Status);
    Wait = WaitForSingleObject(Mutex, LOCK_TIMEOUT);
    /* Every registry change stands for itself, so a holder that ended leaves nothing to repair */
    if (Wait != WAIT_OBJECT_0 && Wait != WAIT_ABANDONED)
    {
        Error = Wait == WAIT_TIMEOUT ? ERROR_TIMEOUT : GetLastError();
        CloseHandle(Mutex);
        return Error;
    }
    *Lock = Mutex;
    return ERROR_SUCCESS;
}

VOID
UnlockResolutions(
    _In_ HANDLE Lock)
{
    ReleaseMutex(Lock);
    CloseHandle(Lock);
}

LONG
QueryProcesses(
    _Outptr_ PSYSTEM_PROCESS_INFORMATION *Processes)
{
    ULONG Size = 0x10000;
    PVOID Buffer;
    NTSTATUS Status;

    for (;;)
    {
        Buffer = HeapAlloc(GetProcessHeap(), 0, Size);
        if (!Buffer)
            return ERROR_NOT_ENOUGH_MEMORY;
        Status = NtQuerySystemInformation(SystemProcessInformation, Buffer, Size, NULL);
        if (NT_SUCCESS(Status))
        {
            *Processes = Buffer;
            return ERROR_SUCCESS;
        }
        HeapFree(GetProcessHeap(), 0, Buffer);
        if (Status != STATUS_INFO_LENGTH_MISMATCH || Size > MAXLONG / 2)
            return RtlNtStatusToDosError(Status);
        Size *= 2;
    }
}

static
VOID
FormatProcess(
    _Out_writes_(VALUE_NAME_SIZE) PWSTR Name,
    _In_ ULONG ProcessId,
    _In_ ULONG StartHigh,
    _In_ ULONG StartLow)
{
    StringCchPrintfW(Name, VALUE_NAME_SIZE, L"%08lx.%08lx%08lx", ProcessId, StartHigh, StartLow);
}

static
LONG
FormatOwnProcess(
    _Out_writes_(VALUE_NAME_SIZE) PWSTR Name)
{
    FILETIME Start, Exit, Kernel, User;

    if (!GetProcessTimes(GetCurrentProcess(), &Start, &Exit, &Kernel, &User))
        return GetLastError();
    FormatProcess(Name, GetCurrentProcessId(), Start.dwHighDateTime, Start.dwLowDateTime);
    return ERROR_SUCCESS;
}

static
BOOL
IsProcessRunning(
    _In_ PSYSTEM_PROCESS_INFORMATION Process,
    _In_ PCWSTR Name)
{
    WCHAR Current[VALUE_NAME_SIZE];

    for (;;)
    {
        FormatProcess(Current, HandleToUlong(Process->UniqueProcessId), Process->CreationTime.HighPart,
                      Process->CreationTime.LowPart);
        if (!wcscmp(Current, Name))
            return TRUE;
        if (!Process->NextEntryOffset)
            return FALSE;
        Process = (PSYSTEM_PROCESS_INFORMATION)((PBYTE)Process + Process->NextEntryOffset);
    }
}

static
LONG
OpenResolutions(
    _In_ PCWSTR Sid,
    _In_opt_ PCWSTR Id,
    _In_ REGSAM Access,
    _Out_ PHKEY Key)
{
    WCHAR Path[KEY_PATH_SIZE];

    if (FAILED(StringCchPrintfW(Path, ARRAYSIZE(Path), L"%s\\" MODEL_KEY L"\\" RESOLUTION_KEY L"%s%s", Sid,
                                Id ? L"\\" : L"", Id ? Id : L"")))
    {
        return ERROR_INVALID_PARAMETER;
    }
    return RegOpenKeyExW(HKEY_USERS, Path, 0, Access | KEY_WOW64_64KEY, Key);
}

/*
 * Gives the package that a running process of the user has for the dependency, or NULL. Names that the filter rejects
 * do not count: processes of another architecture can have another package, and the user can write anything here.
 * The caller holds the lock.
 */
LONG
ReadResolution(
    _In_ PCWSTR Sid,
    _In_ PCWSTR Id,
    _In_ PRESOLUTION_FILTER Filter,
    _In_ const VOID *Context,
    _Outptr_result_maybenull_ PWSTR *FullName)
{
    WCHAR Name[VALUE_NAME_SIZE], Data[APPX_FULL_NAME_SIZE];
    PSYSTEM_PROCESS_INFORMATION Processes;
    DWORD Index, NameLength, Size, Type;
    HKEY Key;
    LONG Error;

    *FullName = NULL;
    Error = OpenResolutions(Sid, Id, KEY_QUERY_VALUE | KEY_SET_VALUE, &Key);
    if (Error != ERROR_SUCCESS)
        return Error == ERROR_FILE_NOT_FOUND ? ERROR_SUCCESS : Error;
    Error = RegQueryInfoKeyW(Key, NULL, NULL, NULL, NULL, NULL, NULL, &Index, NULL, NULL, NULL, NULL);
    if (Error == ERROR_SUCCESS && Index)
        Error = QueryProcesses(&Processes);
    if (Error != ERROR_SUCCESS || !Index)
    {
        RegCloseKey(Key);
        return Error;
    }

    /* From the last value to the first, so that removing one does not move those still to come */
    while (Index-- && !*FullName && Error == ERROR_SUCCESS)
    {
        NameLength = ARRAYSIZE(Name);
        Size = sizeof(Data) - sizeof(UNICODE_NULL);
        ZeroMemory(Data, sizeof(Data));
        if (RegEnumValueW(Key, Index, Name, &NameLength, NULL, &Type, (PBYTE)Data, &Size) != ERROR_SUCCESS)
            continue;
        if (!IsProcessRunning(Processes, Name))
        {
            RegDeleteValueW(Key, Name);
        }
        else if (Type == REG_SZ && Filter(Data, Context))
        {
            *FullName = HeapAlloc(GetProcessHeap(), 0, sizeof(Data));
            if (*FullName)
                CopyMemory(*FullName, Data, sizeof(Data));
            else
                Error = ERROR_NOT_ENOUGH_MEMORY;
        }
    }
    HeapFree(GetProcessHeap(), 0, Processes);
    RegCloseKey(Key);
    return Error;
}

LONG
WriteResolution(
    _In_ PCWSTR Sid,
    _In_ PCWSTR Id,
    _In_ PCWSTR FullName)
{
    WCHAR Path[KEY_PATH_SIZE], Name[VALUE_NAME_SIZE];
    HKEY Model, Key;
    LONG Error;

    Error = FormatOwnProcess(Name);
    if (Error != ERROR_SUCCESS)
        return Error;
    if (FAILED(StringCchPrintfW(Path, ARRAYSIZE(Path), L"%s\\" MODEL_KEY, Sid)))
        return ERROR_INVALID_PARAMETER;
    /* This one is not volatile: the stored dependencies are below it, and they outlive a restart */
    Error = RegCreateKeyExW(HKEY_USERS, Path, 0, NULL, 0, KEY_CREATE_SUB_KEY | KEY_WOW64_64KEY, NULL, &Model, NULL);
    if (Error != ERROR_SUCCESS)
        return Error;
    if (FAILED(StringCchPrintfW(Path, ARRAYSIZE(Path), RESOLUTION_KEY L"\\%s", Id)))
        Error = ERROR_INVALID_PARAMETER;
    if (Error == ERROR_SUCCESS)
    {
        Error = RegCreateKeyExW(Model, Path, 0, NULL, REG_OPTION_VOLATILE, KEY_SET_VALUE | KEY_WOW64_64KEY, NULL,
                                &Key, NULL);
    }
    RegCloseKey(Model);
    if (Error != ERROR_SUCCESS)
        return Error;
    Error = RegSetValueExW(Key, Name, 0, REG_SZ, (const BYTE *)FullName, (lstrlenW(FullName) + 1) * sizeof(WCHAR));
    RegCloseKey(Key);
    return Error;
}

/* Gives up the use by this process. The caller holds the lock. What fails here ends with the process */
VOID
RemoveResolution(
    _In_ PCWSTR Sid,
    _In_ PCWSTR Id)
{
    WCHAR Name[VALUE_NAME_SIZE];
    DWORD Values = 1;
    HKEY Key;

    if (FormatOwnProcess(Name) != ERROR_SUCCESS ||
        OpenResolutions(Sid, Id, KEY_QUERY_VALUE | KEY_SET_VALUE, &Key) != ERROR_SUCCESS)
    {
        return;
    }
    RegDeleteValueW(Key, Name);
    RegQueryInfoKeyW(Key, NULL, NULL, NULL, NULL, NULL, NULL, &Values, NULL, NULL, NULL, NULL);
    RegCloseKey(Key);
    if (!Values && OpenResolutions(Sid, NULL, KEY_ENUMERATE_SUB_KEYS, &Key) == ERROR_SUCCESS)
    {
        RegDeleteKeyExW(Key, Id, KEY_WOW64_64KEY, 0);
        RegCloseKey(Key);
    }
}
