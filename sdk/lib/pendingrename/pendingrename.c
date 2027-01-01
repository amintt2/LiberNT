/*
 * PROJECT:     LiberNT pending rename library
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The list of file operations that the session manager works through at the next start
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define WIN32_NO_STATUS
#define NTOS_MODE_USER

#include <windef.h>
#include <winbase.h>
#include <winreg.h>
#include <ndk/cmfuncs.h>
#include <ndk/exfuncs.h>
#include <ndk/obfuncs.h>
#include <ndk/rtlfuncs.h>
#include <libernt/pendingrename.h>

/*
 * Keeps other processes of all sessions from changing the list for the next boot between the read and the write. Only the
 * system and administrators can create a name in this directory, and they are also the ones who can write to the list. So
 * nobody else can take the name first or hold the lock. The session manager reads and deletes the list before the first
 * Win32 process runs. It does not take the lock, and must not have to.
 */
static NTSTATUS
LockPendingRenames(
    _Out_ PHANDLE Lock)
{
    static UNICODE_STRING LockName = RTL_CONSTANT_STRING(L"\\KernelObjects\\LiberNTPendingFileRenames");
    static SID_IDENTIFIER_AUTHORITY NtAuthority = {SECURITY_NT_AUTHORITY};
    UCHAR Administrators[SECURITY_MAX_SID_SIZE], System[SECURITY_MAX_SID_SIZE];
    UCHAR Buffer[sizeof(ACL) + 2 * (sizeof(ACCESS_ALLOWED_ACE) + SECURITY_MAX_SID_SIZE)];
    SECURITY_DESCRIPTOR Descriptor;
    OBJECT_ATTRIBUTES Attributes;
    PACL Dacl = (PACL)Buffer;
    LARGE_INTEGER Timeout;
    NTSTATUS Status;

    RtlInitializeSid(Administrators, &NtAuthority, 2);
    *RtlSubAuthoritySid(Administrators, 0) = SECURITY_BUILTIN_DOMAIN_RID;
    *RtlSubAuthoritySid(Administrators, 1) = DOMAIN_ALIAS_RID_ADMINS;
    RtlInitializeSid(System, &NtAuthority, 1);
    *RtlSubAuthoritySid(System, 0) = SECURITY_LOCAL_SYSTEM_RID;
    RtlCreateSecurityDescriptor(&Descriptor, SECURITY_DESCRIPTOR_REVISION);
    RtlCreateAcl(Dacl, sizeof(Buffer), ACL_REVISION);
    RtlAddAccessAllowedAce(Dacl, ACL_REVISION, MUTANT_ALL_ACCESS, Administrators);
    RtlAddAccessAllowedAce(Dacl, ACL_REVISION, MUTANT_ALL_ACCESS, System);
    RtlSetDaclSecurityDescriptor(&Descriptor, TRUE, Dacl, FALSE);

    InitializeObjectAttributes(&Attributes, &LockName, OBJ_CASE_INSENSITIVE | OBJ_OPENIF, NULL, &Descriptor);
    Status = NtCreateMutant(Lock, MUTANT_ALL_ACCESS, &Attributes, FALSE);
    if (!NT_SUCCESS(Status))
        return Status;

    /* The list is written by a single call, so an owner that ended has left no half change */
    Timeout.QuadPart = -30 * 10000000LL;
    Status = NtWaitForSingleObject(*Lock, FALSE, &Timeout);
    if (Status == STATUS_WAIT_0 || Status == STATUS_ABANDONED_WAIT_0)
        return STATUS_SUCCESS;
    NtClose(*Lock);
    return NT_SUCCESS(Status) ? STATUS_IO_TIMEOUT : Status;
}

static PWSTR
AppendName(
    _Out_ PWSTR Next,
    _In_opt_ PCUNICODE_STRING Name,
    _In_ BOOLEAN Replace)
{
    if (Name)
    {
        if (Replace)
            *Next++ = L'!';
        RtlCopyMemory(Next, Name->Buffer, Name->Length);
        Next += Name->Length / sizeof(WCHAR);
    }
    *Next++ = UNICODE_NULL;
    return Next;
}

NTSTATUS
AddPendingRenames(
    _In_reads_(Count) const PENDING_RENAME *Renames,
    _In_ ULONG Count)
{
    static UNICODE_STRING KeyName =
        RTL_CONSTANT_STRING(L"\\Registry\\Machine\\System\\CurrentControlSet\\Control\\Session Manager");
    static UNICODE_STRING ValueName = RTL_CONSTANT_STRING(L"PendingFileRenameOperations");
    PKEY_VALUE_PARTIAL_INFORMATION Value = NULL;
    ULONG Added, Size = 0, Needed = 0x400, i;
    OBJECT_ATTRIBUTES Attributes;
    HANDLE Key, Lock;
    NTSTATUS Status;
    PWSTR Next;

    InitializeObjectAttributes(&Attributes, &KeyName, OBJ_CASE_INSENSITIVE, NULL, NULL);
    /* TODO: write the operations inside the thread's current transaction (NtCreateKeyTransacted) */
    Status = NtOpenKey(&Key, KEY_QUERY_VALUE | KEY_SET_VALUE, &Attributes);
    if (!NT_SUCCESS(Status))
        return Status;
    Status = LockPendingRenames(&Lock);
    if (!NT_SUCCESS(Status))
    {
        NtClose(Key);
        return Status;
    }

    /* the end of the list, and for each pair both names, their terminators and the mark for a replacement */
    Added = sizeof(WCHAR);
    for (i = 0; i < Count; i++)
        Added += Renames[i].Existing->Length + (Renames[i].New ? Renames[i].New->Length : 0) + 3 * sizeof(WCHAR);
    do
    {
        if (Value)
            RtlFreeHeap(RtlGetProcessHeap(), 0, Value);
        Size = Needed;
        Value = RtlAllocateHeap(RtlGetProcessHeap(), 0, Size + Added);
        if (!Value)
        {
            Status = STATUS_NO_MEMORY;
            break;
        }
        Status = NtQueryValueKey(Key, &ValueName, KeyValuePartialInformation, Value, Size, &Needed);
    } while ((Status == STATUS_BUFFER_OVERFLOW || Status == STATUS_BUFFER_TOO_SMALL) && Needed > Size);

    if (Status == STATUS_OBJECT_NAME_NOT_FOUND)
    {
        Value->DataLength = 0;
        Status = STATUS_SUCCESS;
    }
    if (NT_SUCCESS(Status))
    {
        /* the new pairs take the place of the terminator of the list */
        if (Value->DataLength < sizeof(WCHAR))
            Next = (PWSTR)Value->Data;
        else
            Next = (PWSTR)(Value->Data + (Value->DataLength & ~1) - sizeof(WCHAR));
        for (i = 0; i < Count; i++)
        {
            Next = AppendName(Next, Renames[i].Existing, FALSE);
            Next = AppendName(Next, Renames[i].New, Renames[i].Replace);
        }
        *Next++ = UNICODE_NULL;
        /* a single write, so that all of them are in the list or none */
        Status = NtSetValueKey(Key, &ValueName, 0, REG_MULTI_SZ, Value->Data, (ULONG)((PUCHAR)Next - Value->Data));
    }

    if (Value)
        RtlFreeHeap(RtlGetProcessHeap(), 0, Value);
    NtReleaseMutant(Lock, NULL);
    NtClose(Lock);
    NtClose(Key);
    return Status;
}
