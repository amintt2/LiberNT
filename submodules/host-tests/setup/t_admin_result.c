/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Setup frees each SAM result of the administrator account once, wherever it fails
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdlib.h>
#include <string.h>
#define WIN32_NO_STATUS
#include <windef.h>
#include <winbase.h>
#include <ndk/rtlfuncs.h>
#include <ntsecapi.h>
#include <ntsam.h>
#include <strsafe.h>
#include <hostcheck.h>

#define MAX_BLOCKS 16

static PVOID Blocks[MAX_BLOCKS];
static unsigned Live, Handles, Calls, FailAt;
static ULONG Control;
static BOOL PasswordSet;

static PVOID NewBlock(SIZE_T Size)
{
    HOST_CHECK(Live < MAX_BLOCKS);
    return Blocks[Live++] = calloc(1, Size);
}

static NTSTATUS FreeBlock(PVOID Block)
{
    unsigned i;

    for (i = 0; i < Live && Blocks[i] != Block; i++);
    HOST_CHECK_MSG(i < Live, "freed twice or never allocated");
    if (i == Live)
        return STATUS_INVALID_PARAMETER;
    Blocks[i] = Blocks[--Live];
    free(Block);
    return STATUS_SUCCESS;
}

static NTSTATUS Call(VOID)
{
    return ++Calls == FailAt ? STATUS_INSUFFICIENT_RESOURCES : STATUS_SUCCESS;
}

static NTSTATUS Open(PVOID *Handle)
{
    NTSTATUS Status = Call();

    if (NT_SUCCESS(Status))
        *Handle = (PVOID)(ULONG_PTR)++Handles;
    return Status;
}

NTSTATUS NTAPI LsaOpenPolicy(PLSA_UNICODE_STRING System, PLSA_OBJECT_ATTRIBUTES Attributes, ACCESS_MASK Access, PLSA_HANDLE Handle)
{
    return Open((PVOID *)Handle);
}

NTSTATUS NTAPI LsaQueryInformationPolicy(LSA_HANDLE Handle, POLICY_INFORMATION_CLASS Class, PVOID *Buffer)
{
    NTSTATUS Status = Call();

    if (NT_SUCCESS(Status))
        *Buffer = NewBlock(sizeof(POLICY_ACCOUNT_DOMAIN_INFO));
    return Status;
}

NTSTATUS NTAPI LsaClose(LSA_HANDLE Handle) { Handles--; return STATUS_SUCCESS; }
NTSTATUS NTAPI LsaFreeMemory(PVOID Buffer) { return FreeBlock(Buffer); }
NTSTATUS NTAPI SamCloseHandle(SAM_HANDLE Handle) { Handles--; return STATUS_SUCCESS; }
NTSTATUS NTAPI SamFreeMemory(PVOID Buffer) { return Buffer ? FreeBlock(Buffer) : STATUS_SUCCESS; }

NTSTATUS NTAPI SamConnect(PUNICODE_STRING Server, PSAM_HANDLE Handle, ACCESS_MASK Access, POBJECT_ATTRIBUTES Attributes)
{
    return Open((PVOID *)Handle);
}

NTSTATUS NTAPI SamOpenDomain(SAM_HANDLE Server, ACCESS_MASK Access, PSID Sid, PSAM_HANDLE Handle)
{
    return Open((PVOID *)Handle);
}

NTSTATUS NTAPI SamOpenUser(SAM_HANDLE Domain, ACCESS_MASK Access, ULONG Rid, PSAM_HANDLE Handle)
{
    HOST_CHECK(Rid == DOMAIN_USER_RID_ADMIN);
    return Open((PVOID *)Handle);
}

NTSTATUS NTAPI SamQueryInformationUser(SAM_HANDLE User, USER_INFORMATION_CLASS Class, PVOID *Buffer)
{
    static const WCHAR Name[] = L"Administrator";
    PUSER_ACCOUNT_NAME_INFORMATION NameInfo;
    PUSER_CONTROL_INFORMATION ControlInfo;
    NTSTATUS Status = Call();

    if (!NT_SUCCESS(Status))
        return Status;
    if (Class == UserAccountNameInformation)
    {
        /* As samlib.dll returns it: the name is a block of its own */
        NameInfo = NewBlock(sizeof(*NameInfo));
        NameInfo->UserName.Buffer = NewBlock(sizeof(Name));
        NameInfo->UserName.Length = sizeof(Name) - sizeof(WCHAR);
        NameInfo->UserName.MaximumLength = sizeof(Name);
        memcpy(NameInfo->UserName.Buffer, Name, sizeof(Name));
        *Buffer = NameInfo;
    }
    else
    {
        HOST_CHECK(Class == UserControlInformation);
        ControlInfo = NewBlock(sizeof(*ControlInfo));
        ControlInfo->UserAccountControl = USER_NORMAL_ACCOUNT | USER_ACCOUNT_DISABLED;
        *Buffer = ControlInfo;
    }
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI SamSetInformationUser(SAM_HANDLE User, USER_INFORMATION_CLASS Class, PVOID Buffer)
{
    NTSTATUS Status = Call();

    if (!NT_SUCCESS(Status))
        return Status;
    if (Class == UserControlInformation)
        Control = ((PUSER_CONTROL_INFORMATION)Buffer)->UserAccountControl;
    else
        PasswordSet = TRUE;
    return STATUS_SUCCESS;
}

VOID NTAPI RtlInitUnicodeString(PUNICODE_STRING String, PCWSTR Source)
{
    String->Buffer = (PWSTR)Source;
    String->Length = String->MaximumLength = 0;
}

#include "admin_result.h"

static NTSTATUS Run(unsigned Fail, SIZE_T cchName, PWSTR Name)
{
    NTSTATUS Status;

    Calls = Live = Handles = Control = 0;
    PasswordSet = FALSE;
    FailAt = Fail;
    Status = EnableTargetAdministrator(L"", Name, cchName);
    HOST_CHECK_MSG(Live == 0, "%u blocks kept when call %u fails", Live, Fail);
    HOST_CHECK_MSG(Handles == 0, "%u handles open when call %u fails", Handles, Fail);
    return Status;
}

int main(void)
{
    WCHAR Name[32];
    unsigned Fail, Count;

    HOST_CHECK(Run(0, RTL_NUMBER_OF(Name), Name) == STATUS_SUCCESS);
    HOST_CHECK(Name[0] == 'A' && Name[12] == 'r' && Name[13] == 0);
    HOST_CHECK(PasswordSet && Control == (USER_NORMAL_ACCOUNT | USER_DONT_EXPIRE_PASSWORD));
    Count = Calls;
    HOST_CHECK(Count == 9);
    for (Fail = 1; Fail <= Count; Fail++)
        HOST_CHECK(Run(Fail, RTL_NUMBER_OF(Name), Name) == STATUS_INSUFFICIENT_RESOURCES);
    HOST_CHECK(Run(0, 4, Name) == STATUS_BUFFER_TOO_SMALL);
    HOST_CHECK(!PasswordSet);
    return HOST_CHECK_DONE();
}
