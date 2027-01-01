/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Tests who may read the files of persisted keys and which files are believed
 * COPYRIGHT:   Copyright 2026 Ahmed ARIF <arif.ing@outlook.com>
 */

#include <apitest.h>
#include <stdio.h>
#include <ntstatus.h>
#define WIN32_NO_STATUS
#include <windef.h>
#include <winbase.h>
#include <winerror.h>
#include <sddl.h>
#include <bcrypt.h>
#include <ncrypt.h>

static NCRYPT_KEY_HANDLE
CreateKey(
    _In_ NCRYPT_PROV_HANDLE Provider,
    _In_ const WCHAR *Name,
    _In_ DWORD Flags)
{
    DWORD Length = 1024;
    NCRYPT_KEY_HANDLE Key = 0;
    SECURITY_STATUS Status;

    Status = NCryptCreatePersistedKey(Provider, &Key, NCRYPT_RSA_ALGORITHM, Name, 0, Flags);
    ok(Status == ERROR_SUCCESS, "%ls: create: %#lx\n", Name, Status);
    if (Status != ERROR_SUCCESS)
        return 0;
    NCryptSetProperty(Key, NCRYPT_LENGTH_PROPERTY, (BYTE *)&Length, sizeof(Length), 0);
    Status = NCryptFinalizeKey(Key, 0);
    ok(Status == ERROR_SUCCESS, "%ls: finalize: %#lx\n", Name, Status);
    if (Status == ERROR_SUCCESS)
        return Key;
    NCryptFreeObject(Key);
    return 0;
}

static BOOL
KeyFile(
    _In_ NCRYPT_KEY_HANDLE Key,
    _In_ DWORD Flags,
    _Out_writes_(MAX_PATH) WCHAR *Path)
{
    WCHAR Folder[MAX_PATH], Unique[128];
    DWORD Size;

    if (!GetEnvironmentVariableW(Flags & NCRYPT_MACHINE_KEY_FLAG ? L"ALLUSERSPROFILE" : L"APPDATA", Folder, MAX_PATH) ||
        NCryptGetProperty(Key, NCRYPT_UNIQUE_NAME_PROPERTY, (BYTE *)Unique, sizeof(Unique), &Size, 0))
        return FALSE;
    if (_snwprintf(Path, MAX_PATH, L"%ls\\Microsoft\\Crypto\\Keys\\%ls", Folder, Unique) < 0)
        return FALSE;
    Path[MAX_PATH - 1] = 0;
    return GetFileAttributesW(Path) != INVALID_FILE_ATTRIBUTES;
}

static BOOL
HasOwners(
    _In_ const WCHAR *Path)
{
    WCHAR Volume[MAX_PATH];
    DWORD Flags;

    return GetVolumePathNameW(Path, Volume, MAX_PATH) &&
           GetVolumeInformationW(Volume, NULL, 0, NULL, NULL, &Flags, NULL, 0) && (Flags & FILE_PERSISTENT_ACLS);
}

static PSECURITY_DESCRIPTOR
ReadSecurity(
    _In_ const WCHAR *Path)
{
    SECURITY_INFORMATION Information = OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION;
    PSECURITY_DESCRIPTOR Security;
    DWORD Size = 0;

    GetFileSecurityW(Path, Information, NULL, 0, &Size);
    if (!Size || !(Security = malloc(Size)))
        return NULL;
    if (GetFileSecurityW(Path, Information, Security, Size, &Size))
        return Security;
    free(Security);
    return NULL;
}

static PSID
CurrentUser(void)
{
    static ULONG_PTR Buffer[32];
    HANDLE Token;
    DWORD Size;
    BOOL Ret;

    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &Token))
        return NULL;
    Ret = GetTokenInformation(Token, TokenUser, Buffer, sizeof(Buffer), &Size);
    CloseHandle(Token);
    return Ret ? ((TOKEN_USER *)Buffer)->User.Sid : NULL;
}

static void
CheckRights(
    _In_ const WCHAR *Path,
    _In_ BOOL Created)
{
    SECURITY_DESCRIPTOR_CONTROL Control = 0;
    PSECURITY_DESCRIPTOR Security = ReadSecurity(Path);
    BOOL Present = FALSE, Defaulted, System = FALSE, Administrators = FALSE, User = FALSE;
    PSID Sid, Owner = NULL, Current = CurrentUser();
    ACCESS_ALLOWED_ACE *Ace;
    DWORD Revision, i;
    PACL Dacl = NULL;
    WCHAR *Name;

    ok(Security != NULL, "%ls: no security, error %lu\n", Path, GetLastError());
    ok(Current != NULL, "no current user\n");
    if (!Security || !Current)
    {
        free(Security);
        return;
    }
    ok(GetSecurityDescriptorControl(Security, &Control, &Revision) && (Control & SE_DACL_PROTECTED),
       "%ls: rights of the folder can be inherited, control %#x\n", Path, Control);
    ok(GetSecurityDescriptorDacl(Security, &Present, &Dacl, &Defaulted) && Present && Dacl, "%ls: no DACL\n", Path);
    for (i = 0; Present && Dacl && i < Dacl->AceCount; i++)
    {
        if (!GetAce(Dacl, i, (void **)&Ace))
            break;
        Sid = &Ace->SidStart;
        ok(Ace->Header.AceType == ACCESS_ALLOWED_ACE_TYPE, "%ls: entry %lu has type %u\n", Path, i,
           Ace->Header.AceType);
        ok(!(Ace->Header.AceFlags & INHERITED_ACE), "%ls: entry %lu is inherited\n", Path, i);
        if (IsWellKnownSid(Sid, WinLocalSystemSid))
            System = TRUE;
        else if (IsWellKnownSid(Sid, WinBuiltinAdministratorsSid))
            Administrators = TRUE;
        else if (!EqualSid(Sid, Current))
        {
            Name = NULL;
            ConvertSidToStringSidW(Sid, &Name);
            ok(FALSE, "%ls: %ls has the rights %#lx\n", Path, Name ? Name : L"?", Ace->Mask);
            LocalFree(Name);
        }
        if (EqualSid(Sid, Current))
            User = TRUE;
    }
    ok(System, "%ls: SYSTEM has no rights\n", Path);
    ok(Administrators, "%ls: the administrators have no rights\n", Path);
    /* An administrator's file can belong to the group; once other rights were set it no longer names its creator */
    ok(GetSecurityDescriptorOwner(Security, &Owner, &Defaulted) && Owner, "%ls: no owner\n", Path);
    if (Created || !Owner || !IsWellKnownSid(Owner, WinBuiltinAdministratorsSid))
        ok(User, "%ls: the creator has no rights\n", Path);
    free(Security);
}

static BOOL
GrantsOwnerRights(
    _In_ const WCHAR *Path)
{
    PSECURITY_DESCRIPTOR Security = ReadSecurity(Path);
    BOOL Present = FALSE, Defaulted, Found = FALSE;
    ACCESS_ALLOWED_ACE *Ace;
    PACL Dacl = NULL;
    DWORD i;

    if (Security && GetSecurityDescriptorDacl(Security, &Present, &Dacl, &Defaulted) && Present && Dacl)
        for (i = 0; i < Dacl->AceCount && GetAce(Dacl, i, (void **)&Ace); i++)
            Found |= IsWellKnownSid(&Ace->SidStart, WinCreatorOwnerRightsSid);
    free(Security);
    return Found;
}

static BOOL
EnableRestore(void)
{
    TOKEN_PRIVILEGES Privileges = { 1 };
    HANDLE Token;
    BOOL Ret;

    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES, &Token))
        return FALSE;
    Privileges.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    Ret = LookupPrivilegeValueW(NULL, L"SeRestorePrivilege", &Privileges.Privileges[0].Luid) &&
          AdjustTokenPrivileges(Token, FALSE, &Privileges, 0, NULL, NULL) && GetLastError() == ERROR_SUCCESS;
    CloseHandle(Token);
    return Ret;
}

/* a file that another user put into the machine folder */
static void
TestUntrustedOwner(
    _In_ NCRYPT_PROV_HANDLE Provider,
    _In_ const WCHAR *Name,
    _In_ const WCHAR *Path)
{
    BYTE Guests[SECURITY_MAX_SID_SIZE];
    DWORD Size = sizeof(Guests);
    PSECURITY_DESCRIPTOR Before;
    SECURITY_DESCRIPTOR Security;
    NCRYPT_KEY_HANDLE Other = 0;
    SECURITY_STATUS Status;

    if (!EnableRestore() || !CreateWellKnownSid(WinBuiltinGuestsSid, NULL, Guests, &Size) ||
        !(Before = ReadSecurity(Path)))
    {
        skip("the owner of a file cannot be changed here\n");
        return;
    }
    InitializeSecurityDescriptor(&Security, SECURITY_DESCRIPTOR_REVISION);
    SetSecurityDescriptorOwner(&Security, Guests, FALSE);
    if (SetFileSecurityW(Path, OWNER_SECURITY_INFORMATION, &Security))
    {
        Status = NCryptOpenKey(Provider, &Other, Name, 0, NCRYPT_MACHINE_KEY_FLAG);
        ok(Status == NTE_BAD_KEYSET, "a machine key file owned by Guests: %#lx\n", Status);
        if (Status == ERROR_SUCCESS)
            NCryptFreeObject(Other);
        ok(SetFileSecurityW(Path, OWNER_SECURITY_INFORMATION, Before), "owner not restored: %lu\n", GetLastError());
        Other = 0;
        Status = NCryptOpenKey(Provider, &Other, Name, 0, NCRYPT_MACHINE_KEY_FLAG);
        ok(Status == ERROR_SUCCESS, "with its own owner again: %#lx\n", Status);
        if (Status == ERROR_SUCCESS)
            NCryptFreeObject(Other);
    }
    else
    {
        skip("the owner was not changed: %lu\n", GetLastError());
    }
    free(Before);
}

/* the rights that older versions left: everybody may read */
static void
TestOldRights(
    _In_ NCRYPT_PROV_HANDLE Provider,
    _In_ const WCHAR *Name,
    _In_ const WCHAR *Path)
{
    PSECURITY_DESCRIPTOR Security;
    NCRYPT_KEY_HANDLE Other = 0;
    SECURITY_STATUS Status;

    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:(A;;FA;;;SY)(A;;FA;;;BA)(A;;FR;;;WD)",
                                                              SDDL_REVISION_1, &Security, NULL))
        return;
    ok(SetFileSecurityW(Path, DACL_SECURITY_INFORMATION | UNPROTECTED_DACL_SECURITY_INFORMATION, Security),
       "setting open rights: %lu\n", GetLastError());
    LocalFree(Security);
    Status = NCryptOpenKey(Provider, &Other, Name, 0, NCRYPT_MACHINE_KEY_FLAG);
    ok(Status == ERROR_SUCCESS, "opening with open rights: %#lx\n", Status);
    if (Status == ERROR_SUCCESS)
        NCryptFreeObject(Other);
}

static void
TestKeyFile(
    _In_ NCRYPT_PROV_HANDLE Provider,
    _In_ DWORD Flags)
{
    PSECURITY_DESCRIPTOR Security;
    WCHAR Name[64], Path[MAX_PATH];
    NCRYPT_KEY_HANDLE Key;
    SECURITY_STATUS Status;

    swprintf(Name, ARRAYSIZE(Name), L"LiberNT.KeySecurity.%lx.%lu", Flags, GetCurrentProcessId());
    if (!(Key = CreateKey(Provider, Name, Flags)))
        return;
    ok(KeyFile(Key, Flags, Path), "%ls: key file not found\n", Name);
    if (KeyFile(Key, Flags, Path))
    {
        if (HasOwners(Path))
        {
            CheckRights(Path, TRUE);
            /* Windows applies the descriptor; success without an effect is the one wrong answer */
            if (ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;;FA;;;SY)(A;;FA;;;BA)(A;;FA;;;OW)",
                                                                     SDDL_REVISION_1, &Security, NULL))
            {
                Status = NCryptSetProperty(Key, NCRYPT_SECURITY_DESCR_PROPERTY, Security,
                                           GetSecurityDescriptorLength(Security), DACL_SECURITY_INFORMATION);
                ok(Status == NTE_NOT_SUPPORTED || (Status == ERROR_SUCCESS && GrantsOwnerRights(Path)),
                   "%ls: set security: %#lx, in the file %d\n", Name, Status, GrantsOwnerRights(Path));
                LocalFree(Security);
                if (Status == NTE_NOT_SUPPORTED)
                    CheckRights(Path, TRUE);
            }
            if (Flags & NCRYPT_MACHINE_KEY_FLAG)
            {
                TestUntrustedOwner(Provider, Name, Path);
                TestOldRights(Provider, Name, Path);
                CheckRights(Path, FALSE);
            }
        }
        else
        {
            skip("%ls is on a volume without rights\n", Path);
        }
    }
    Status = NCryptDeleteKey(Key, 0);
    ok(Status == ERROR_SUCCESS, "%ls: delete: %#lx\n", Name, Status);
    if (Status != ERROR_SUCCESS)
        NCryptFreeObject(Key);
}

/* the provider keeps a handle under this name; a stored value with the same name must stay plain data */
static void
TestHandleName(
    _In_ NCRYPT_PROV_HANDLE Provider,
    _In_ DWORD Size)
{
    BYTE Value[8], Read[8] = { 0 };
    WCHAR Name[64];
    NCRYPT_KEY_HANDLE Key;
    SECURITY_STATUS Status;
    DWORD Result = 0;

    memset(Value, 0x41, sizeof(Value));
    swprintf(Name, ARRAYSIZE(Name), L"LiberNT.HandleName.%lu.%lu", Size, GetCurrentProcessId());
    if (!(Key = CreateKey(Provider, Name, 0)))
        return;
    Status = NCryptSetProperty(Key, NCRYPT_PROVIDER_HANDLE_PROPERTY, Value, Size, NCRYPT_PERSIST_ONLY_FLAG);
    ok(Status == ERROR_SUCCESS, "%lu bytes: set: %#lx\n", Size, Status);
    Status = NCryptFreeObject(Key);
    ok(Status == ERROR_SUCCESS, "%lu bytes: free: %#lx\n", Size, Status);

    Key = 0;
    Status = NCryptOpenKey(Provider, &Key, Name, 0, 0);
    ok(Status == ERROR_SUCCESS, "%lu bytes: reopen: %#lx\n", Size, Status);
    if (Status != ERROR_SUCCESS)
        return;
    Status = NCryptGetProperty(Key, NCRYPT_PROVIDER_HANDLE_PROPERTY, Read, sizeof(Read), &Result,
                               NCRYPT_PERSIST_ONLY_FLAG);
    ok(Status == ERROR_SUCCESS && Result == Size && !memcmp(Read, Value, Size), "%lu bytes: get: %#lx size %lu\n", Size,
       Status, Result);
    Status = NCryptFreeObject(Key);
    ok(Status == ERROR_SUCCESS, "%lu bytes: free after reopening: %#lx\n", Size, Status);

    Key = 0;
    Status = NCryptOpenKey(Provider, &Key, Name, 0, 0);
    ok(Status == ERROR_SUCCESS, "%lu bytes: the provider does not work any more: %#lx\n", Size, Status);
    if (Status == ERROR_SUCCESS && NCryptDeleteKey(Key, 0) != ERROR_SUCCESS)
        NCryptFreeObject(Key);
}

START_TEST(KeySecurity)
{
    NCRYPT_PROV_HANDLE Provider;
    SECURITY_STATUS Status;

    Status = NCryptOpenStorageProvider(&Provider, MS_KEY_STORAGE_PROVIDER, 0);
    ok(Status == ERROR_SUCCESS, "NCryptOpenStorageProvider: %#lx\n", Status);
    if (Status != ERROR_SUCCESS)
        return;
    TestKeyFile(Provider, 0);
    TestKeyFile(Provider, NCRYPT_MACHINE_KEY_FLAG);
    TestHandleName(Provider, 8);
    TestHandleName(Provider, 1);
    NCryptFreeObject(Provider);
}
