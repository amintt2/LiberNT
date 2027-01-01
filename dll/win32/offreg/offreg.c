/*
 * PROJECT:     LiberNT Offline Registry Library
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Exported functions
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "offreg_private.h"
#include <sddl.h>
#include <offreg.h>

#define VIRTUAL_FLAGS 0x0000000E

static const GENERIC_MAPPING KeyMapping = { KEY_READ, KEY_WRITE, KEY_EXECUTE, KEY_ALL_ACCESS };

static KEY *
LockKey(
    ORHKEY Handle,
    DWORD *Error)
{
    KEY *Key = Handle;

    *Error = ERROR_INVALID_HANDLE;
    if (!Key || Key->Tag != KEY_TAG)
        return NULL;

    AcquireSRWLockExclusive(&Key->Hive->Lock);
    if (Key->Deleted)
    {
        *Error = ERROR_KEY_DELETED;
        ReleaseSRWLockExclusive(&Key->Hive->Lock);
        return NULL;
    }

    *Error = ERROR_SUCCESS;
    return Key;
}

static VOID
UnlockHive(
    HIVE *Hive)
{
    ReleaseSRWLockExclusive(&Hive->Lock);
}

static VOID
Touch(
    KEY *Key)
{
    GetSystemTimeAsFileTime(&Key->Written);
}

static BOOL
NextName(
    PCWSTR *Path,
    PCWSTR *Name,
    ULONG *Length)
{
    while (**Path == L'\\')
        ++*Path;

    *Name = *Path;
    while (**Path && **Path != L'\\')
        ++*Path;

    *Length = (ULONG)(*Path - *Name);
    return *Length != 0;
}

static KEY *
WalkPath(
    KEY *Key,
    PCWSTR Path)
{
    PCWSTR Name;
    ULONG Length, Index;

    while (Path && NextName(&Path, &Name, &Length))
    {
        if (!FindKey(Key, Name, Length, &Index))
            return NULL;

        Key = Key->Keys[Index];
    }

    return Key;
}

static DWORD
CopyString(
    PCWSTR Source,
    ULONG Length,
    PWSTR Target,
    DWORD *Size)
{
    DWORD Space;

    if (!Target)
    {
        if (Size)
            *Size = Length;
        return ERROR_SUCCESS;
    }

    Space = *Size;
    *Size = Length;
    if (Space <= Length)
        return ERROR_MORE_DATA;

    if (Length)
        memcpy(Target, Source, Length * sizeof(WCHAR));

    Target[Length] = UNICODE_NULL;
    return ERROR_SUCCESS;
}

static PSECURITY_DESCRIPTOR
CombineSecurity(
    PSECURITY_DESCRIPTOR First,
    PSECURITY_DESCRIPTOR Second,
    SECURITY_INFORMATION FromSecond,
    SECURITY_INFORMATION Wanted,
    DWORD *Size)
{
    SECURITY_DESCRIPTOR Absolute;
    PSECURITY_DESCRIPTOR Source, Result;
    BOOL Defaulted, Present;
    PSID Sid;
    PACL Acl;

    InitializeSecurityDescriptor(&Absolute, SECURITY_DESCRIPTOR_REVISION);

    if (Wanted & OWNER_SECURITY_INFORMATION)
    {
        Source = FromSecond & OWNER_SECURITY_INFORMATION ? Second : First;
        if (Source && GetSecurityDescriptorOwner(Source, &Sid, &Defaulted) && Sid)
            SetSecurityDescriptorOwner(&Absolute, Sid, Defaulted);
    }

    if (Wanted & GROUP_SECURITY_INFORMATION)
    {
        Source = FromSecond & GROUP_SECURITY_INFORMATION ? Second : First;
        if (Source && GetSecurityDescriptorGroup(Source, &Sid, &Defaulted) && Sid)
            SetSecurityDescriptorGroup(&Absolute, Sid, Defaulted);
    }

    if (Wanted & DACL_SECURITY_INFORMATION)
    {
        Source = FromSecond & DACL_SECURITY_INFORMATION ? Second : First;
        if (Source && GetSecurityDescriptorDacl(Source, &Present, &Acl, &Defaulted) && Present)
        {
            SetSecurityDescriptorDacl(&Absolute, TRUE, Acl, Defaulted);
            Absolute.Control |= ((PISECURITY_DESCRIPTOR_RELATIVE)Source)->Control & (SE_DACL_AUTO_INHERITED | SE_DACL_PROTECTED);
        }
    }

    if (Wanted & SACL_SECURITY_INFORMATION)
    {
        Source = FromSecond & SACL_SECURITY_INFORMATION ? Second : First;
        if (Source && GetSecurityDescriptorSacl(Source, &Present, &Acl, &Defaulted) && Present)
        {
            SetSecurityDescriptorSacl(&Absolute, TRUE, Acl, Defaulted);
            Absolute.Control |= ((PISECURITY_DESCRIPTOR_RELATIVE)Source)->Control & (SE_SACL_AUTO_INHERITED | SE_SACL_PROTECTED);
        }
    }

    *Size = 0;
    MakeSelfRelativeSD(&Absolute, NULL, Size);
    Result = *Size ? Alloc(*Size) : NULL;
    if (Result && !MakeSelfRelativeSD(&Absolute, Result, Size))
    {
        Free(Result);
        return NULL;
    }

    return Result;
}

#define ALL_SECURITY (OWNER_SECURITY_INFORMATION | GROUP_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION | \
                      SACL_SECURITY_INFORMATION)

static SECURITY_INFORMATION
PartsOf(
    PSECURITY_DESCRIPTOR Descriptor)
{
    SECURITY_INFORMATION Parts = 0;
    BOOL Defaulted, Present;
    PSID Sid;
    PACL Acl;

    if (GetSecurityDescriptorOwner(Descriptor, &Sid, &Defaulted) && Sid)
        Parts |= OWNER_SECURITY_INFORMATION;
    if (GetSecurityDescriptorGroup(Descriptor, &Sid, &Defaulted) && Sid)
        Parts |= GROUP_SECURITY_INFORMATION;
    if (GetSecurityDescriptorDacl(Descriptor, &Present, &Acl, &Defaulted) && Present)
        Parts |= DACL_SECURITY_INFORMATION;
    if (GetSecurityDescriptorSacl(Descriptor, &Present, &Acl, &Defaulted) && Present)
        Parts |= SACL_SECURITY_INFORMATION;

    return Parts;
}

static DWORD
SecureNewKey(
    KEY *Key,
    const KEY *Parent,
    PSECURITY_DESCRIPTOR Descriptor)
{
    PSECURITY_DESCRIPTOR Inherited = NULL, Final;
    PSECURITY_DESCRIPTOR Source = Parent->Security ? (PSECURITY_DESCRIPTOR)Parent->Security->Descriptor : NULL;
    SECURITY *Security;
    DWORD Size, Error;

    if (!CreatePrivateObjectSecurityEx(Source, NULL, &Inherited, NULL, TRUE,
                                       SEF_DACL_AUTO_INHERIT | SEF_SACL_AUTO_INHERIT | SEF_AVOID_PRIVILEGE_CHECK |
                                       SEF_AVOID_OWNER_CHECK | SEF_DEFAULT_OWNER_FROM_PARENT |
                                       SEF_DEFAULT_GROUP_FROM_PARENT,
                                       NULL, (PGENERIC_MAPPING)&KeyMapping))
    {
        return GetLastError();
    }

    Final = CombineSecurity(Inherited, Descriptor, Descriptor ? PartsOf(Descriptor) : 0, ALL_SECURITY, &Size);
    Error = Final ? ERROR_SUCCESS : GetLastError();
    DestroyPrivateObjectSecurity(&Inherited);
    if (Error)
        return Error;

    Security = AddSecurity(Key->Hive, Final, Size);
    Free(Final);
    if (!Security)
        return ERROR_NOT_ENOUGH_MEMORY;

    SetSecurity(Key, Security);
    return ERROR_SUCCESS;
}

VOID
WINAPI
ORGetVersion(
    PDWORD pdwMajorVersion,
    PDWORD pdwMinorVersion)
{
    if (pdwMajorVersion)
        *pdwMajorVersion = 1;
    if (pdwMinorVersion)
        *pdwMinorVersion = 0;
}

DWORD
WINAPI
ORStart(VOID)
{
    return ERROR_SUCCESS;
}

DWORD
WINAPI
ORShutdown(VOID)
{
    return ERROR_SUCCESS;
}

DWORD
WINAPI
ORCreateHive(
    PORHKEY phkResult)
{
    /* INFO_NEEDED: the descriptor that Windows gives the root of a new hive */
    static const WCHAR Default[] = L"O:BAG:BAD:(A;CI;KA;;;SY)(A;CI;KA;;;BA)(A;CI;KR;;;WD)";
    PSECURITY_DESCRIPTOR Descriptor;
    SECURITY *Security;
    HIVE *Hive;
    ULONG Size;

    if (!phkResult)
        return ERROR_INVALID_PARAMETER;

    *phkResult = NULL;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(Default, SDDL_REVISION_1, &Descriptor, &Size))
        return GetLastError();

    Hive = NewHive();
    if (Hive)
        Hive->Root = NewKey(Hive, L"ROOT", 4);

    Security = Hive && Hive->Root ? AddSecurity(Hive, Descriptor, Size) : NULL;
    LocalFree(Descriptor);
    if (!Security)
    {
        if (Hive)
            FreeHive(Hive);
        return ERROR_NOT_ENOUGH_MEMORY;
    }

    SetSecurity(Hive->Root, Security);
    *phkResult = Hive->Root;
    return ERROR_SUCCESS;
}

DWORD
WINAPI
OROpenHiveByHandle(
    HANDLE FileHandle,
    PORHKEY phkResult)
{
    LARGE_INTEGER Size, Start = { { 0 } };
    HIVE *Hive;
    PBYTE File;
    DWORD Error, Done = 0;

    if (!phkResult)
        return ERROR_INVALID_PARAMETER;

    *phkResult = NULL;
    if (!GetFileSizeEx(FileHandle, &Size))
        return GetLastError();

    if (!Size.QuadPart)
        return ERROR_NOT_REGISTRY_FILE;

    if (Size.HighPart)
        return ERROR_FILE_TOO_LARGE;

    File = VirtualAlloc(NULL, Size.LowPart, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!File)
        return ERROR_NOT_ENOUGH_MEMORY;

    Error = ERROR_SUCCESS;
    if (!SetFilePointerEx(FileHandle, Start, NULL, FILE_BEGIN) || !ReadFile(FileHandle, File, Size.LowPart, &Done, NULL))
        Error = GetLastError();
    else if (Done != Size.LowPart)
        Error = ERROR_HANDLE_EOF;

    Hive = Error ? NULL : NewHive();
    if (!Error)
        Error = Hive ? LoadHive(Hive, File, Size.LowPart) : ERROR_NOT_ENOUGH_MEMORY;

    VirtualFree(File, 0, MEM_RELEASE);
    if (Error)
    {
        if (Hive)
            FreeHive(Hive);
        return Error;
    }

    *phkResult = Hive->Root;
    return ERROR_SUCCESS;
}

DWORD
WINAPI
OROpenHive(
    PCWSTR lpHivePath,
    PORHKEY phkResult)
{
    HANDLE File;
    DWORD Error;

    if (!lpHivePath || !phkResult)
        return ERROR_INVALID_PARAMETER;

    *phkResult = NULL;
    File = CreateFileW(lpHivePath, FILE_READ_DATA | FILE_READ_ATTRIBUTES | SYNCHRONIZE, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                       FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (File == INVALID_HANDLE_VALUE)
        return GetLastError();

    Error = OROpenHiveByHandle(File, phkResult);
    CloseHandle(File);
    return Error;
}

DWORD
WINAPI
ORCloseHive(
    ORHKEY Handle)
{
    DWORD Error;
    KEY *Key = LockKey(Handle, &Error);
    HIVE *Hive;

    if (!Key)
        return Error;

    Hive = Key->Hive;
    UnlockHive(Hive);
    if (Key->Parent)
        return ERROR_INVALID_PARAMETER;

    FreeHive(Hive);
    return ERROR_SUCCESS;
}

static BOOL
IsKnownSystem(
    DWORD Major,
    DWORD Minor)
{
    return (Major == 5 && (Minor == 1 || Minor == 2)) || (Major == 6 && Minor <= 3) || (Major == 10 && Minor == 0);
}

DWORD
WINAPI
ORSaveHive(
    ORHKEY Handle,
    PCWSTR lpHivePath,
    DWORD dwOsMajorVersion,
    DWORD dwOsMinorVersion)
{
    FILE_DISPOSITION_INFO Delete = { TRUE };
    HANDLE Target;
    PBYTE File;
    SIZE_T Size, Position;
    DWORD Error, Done;
    KEY *Key;

    if (!lpHivePath || !IsKnownSystem(dwOsMajorVersion, dwOsMinorVersion))
        return ERROR_INVALID_PARAMETER;

    Key = LockKey(Handle, &Error);
    if (!Key)
        return Error;

    Error = BuildHive(Key, &File, &Size);
    UnlockHive(Key->Hive);
    if (Error)
        return Error;

    Target = CreateFileW(lpHivePath, GENERIC_WRITE | DELETE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (Target == INVALID_HANDLE_VALUE)
    {
        Error = GetLastError();
        Free(File);
        return Error == ERROR_FILE_EXISTS ? ERROR_ALREADY_EXISTS : Error;
    }

    for (Position = 0; Position < Size && !Error; Position += Done)
    {
        if (!WriteFile(Target, File + Position, (DWORD)min(Size - Position, 0x1000000), &Done, NULL))
            Error = GetLastError();
        else if (!Done)
            Error = ERROR_WRITE_FAULT;
    }

    if (!Error && !FlushFileBuffers(Target))
        Error = GetLastError();

    if (Error)
        SetFileInformationByHandle(Target, FileDispositionInfo, &Delete, sizeof(Delete));

    CloseHandle(Target);
    Free(File);
    return Error;
}

DWORD
WINAPI
OROpenKey(
    ORHKEY Handle,
    PCWSTR lpSubKeyName,
    PORHKEY phkResult)
{
    DWORD Error;
    KEY *Key, *Found;

    if (!phkResult)
        return ERROR_INVALID_PARAMETER;

    *phkResult = NULL;
    Key = LockKey(Handle, &Error);
    if (!Key)
        return Error;

    Found = WalkPath(Key, lpSubKeyName);
    if (!Found)
    {
        Error = ERROR_FILE_NOT_FOUND;
    }
    else if (!Found->Parent)
    {
        Error = ERROR_INVALID_PARAMETER;
    }
    else
    {
        Found->Handles++;
        *phkResult = Found;
    }

    UnlockHive(Key->Hive);
    return Error;
}

static DWORD
CreatePath(
    KEY *Key,
    PCWSTR Path,
    PCWSTR Class,
    PSECURITY_DESCRIPTOR Descriptor,
    KEY **Result,
    BOOL *Created)
{
    PCWSTR Name;
    ULONG Length, Index;
    DWORD Error;

    while (NextName(&Path, &Name, &Length))
    {
        BOOL Last = !Path[wcsspn(Path, L"\\")];
        KEY *Child;

        if (Length > MAX_KEY_NAME)
            return ERROR_INVALID_PARAMETER;

        if (FindKey(Key, Name, Length, &Index))
        {
            Key = Key->Keys[Index];
            *Created = FALSE;
            continue;
        }

        Child = NewKey(Key->Hive, Name, Length);
        if (!Child)
            return ERROR_NOT_ENOUGH_MEMORY;

        Error = SecureNewKey(Child, Key, Last ? Descriptor : NULL);
        if (!Error && Last && Class && *Class)
        {
            Child->ClassLength = (ULONG)wcslen(Class);
            Child->Class = CopyName(Class, Child->ClassLength);
            if (!Child->Class)
                Error = ERROR_NOT_ENOUGH_MEMORY;
        }

        if (!Error)
            Error = LinkKey(Key, Child);

        if (Error)
        {
            FreeKey(Child);
            return Error;
        }

        Touch(Key);
        Key = Child;
        *Created = TRUE;
    }

    *Result = Key;
    return ERROR_SUCCESS;
}

static ULONG
PathDepth(
    PCWSTR Path)
{
    PCWSTR Name;
    ULONG Length, Depth = 0;

    while (NextName(&Path, &Name, &Length))
        Depth++;

    return Depth;
}

DWORD
WINAPI
ORCreateKey(
    ORHKEY Handle,
    PCWSTR lpSubKey,
    PWSTR lpClass,
    DWORD dwOptions,
    PSECURITY_DESCRIPTOR pSecurityDescriptor,
    PORHKEY phkResult,
    PDWORD pdwDisposition)
{
    BOOL Created = FALSE;
    DWORD Error;
    KEY *Key, *Result = NULL, *Above;
    ULONG Depth;

    if (!phkResult)
        return ERROR_INVALID_PARAMETER;

    *phkResult = NULL;
    if (!lpSubKey || (dwOptions & ~REG_OPTION_CREATE_LINK) || (lpClass && wcslen(lpClass) > 0x7FFF) ||
        (pSecurityDescriptor && !IsValidSecurityDescriptor(pSecurityDescriptor)))
    {
        return ERROR_INVALID_PARAMETER;
    }

    Key = LockKey(Handle, &Error);
    if (!Key)
        return Error;

    Depth = PathDepth(lpSubKey);
    for (Above = Key; Above->Parent; Above = Above->Parent)
        Depth++;

    if (Depth > MAX_DEPTH || PathDepth(lpSubKey) > 32)
        Error = ERROR_INVALID_PARAMETER;
    else
        Error = CreatePath(Key, lpSubKey, lpClass, pSecurityDescriptor, &Result, &Created);

    if (!Error && !Result->Parent)
        Error = ERROR_INVALID_PARAMETER;

    if (!Error && (dwOptions & REG_OPTION_CREATE_LINK))
    {
        if (Created)
            Result->Flags |= NODE_LINK;
        else if (!(Result->Flags & NODE_LINK))
            Error = ERROR_ALREADY_EXISTS;
    }

    if (!Error)
    {
        Result->Handles++;
        *phkResult = Result;
        if (pdwDisposition)
            *pdwDisposition = Created ? REG_CREATED_NEW_KEY : REG_OPENED_EXISTING_KEY;
    }

    UnlockHive(Key->Hive);
    return Error;
}

DWORD
WINAPI
ORCloseKey(
    ORHKEY Handle)
{
    KEY *Key = Handle, **Link;
    HIVE *Hive;
    DWORD Error = ERROR_SUCCESS;

    if (!Key || Key->Tag != KEY_TAG)
        return ERROR_INVALID_HANDLE;

    Hive = Key->Hive;
    AcquireSRWLockExclusive(&Hive->Lock);
    if (Key == Hive->Root)
    {
        Error = ERROR_INVALID_PARAMETER;
    }
    else if (!Key->Handles)
    {
        Error = ERROR_INVALID_HANDLE;
    }
    else if (!--Key->Handles && Key->Deleted)
    {
        /* Deleted keys are chained through the parent field */
        for (Link = &Hive->Orphans; *Link; Link = &(*Link)->Parent)
        {
            if (*Link == Key)
            {
                *Link = Key->Parent;
                break;
            }
        }
        FreeKey(Key);
    }

    UnlockHive(Hive);
    return Error;
}

DWORD
WINAPI
ORDeleteKey(
    ORHKEY Handle,
    PCWSTR lpSubKey)
{
    DWORD Error;
    KEY *Key = LockKey(Handle, &Error), *Found;
    HIVE *Hive;

    if (!Key)
        return Error;

    Hive = Key->Hive;
    Found = WalkPath(Key, lpSubKey);
    if (!Found)
    {
        Error = ERROR_FILE_NOT_FOUND;
    }
    else if (!Found->Parent)
    {
        Error = ERROR_INVALID_PARAMETER;
    }
    else if (Found->KeyCount)
    {
        Error = ERROR_KEY_HAS_CHILDREN;
    }
    else
    {
        Touch(Found->Parent);
        UnlinkKey(Found);
        if (Found->Handles)
        {
            Found->Deleted = TRUE;
            Found->Parent = Hive->Orphans;
            Hive->Orphans = Found;
        }
        else
        {
            FreeKey(Found);
        }
    }

    UnlockHive(Hive);
    return Error;
}

DWORD
WINAPI
ORRenameKey(
    ORHKEY Handle,
    PCWSTR lpNewName)
{
    DWORD Error;
    KEY *Key, *Parent;
    PWSTR Name;
    ULONG Length, Index;

    if (!lpNewName || !*lpNewName || wcschr(lpNewName, L'\\') || wcslen(lpNewName) > MAX_KEY_NAME)
        return ERROR_INVALID_PARAMETER;

    Key = LockKey(Handle, &Error);
    if (!Key)
        return Error;

    Parent = Key->Parent;
    Length = (ULONG)wcslen(lpNewName);
    if (!Parent)
    {
        Error = ERROR_INVALID_PARAMETER;
    }
    else if (FindKey(Parent, lpNewName, Length, &Index) && Parent->Keys[Index] != Key)
    {
        Error = ERROR_ALREADY_EXISTS;
    }
    else if (!(Name = CopyName(lpNewName, Length)))
    {
        Error = ERROR_NOT_ENOUGH_MEMORY;
    }
    else
    {
        UnlinkKey(Key);
        Free(Key->Name);
        Key->Name = Name;
        Key->NameLength = Length;
        Error = LinkKey(Parent, Key);
        Touch(Key);
        Touch(Parent);
    }

    UnlockHive(Key->Hive);
    return Error;
}

DWORD
WINAPI
OREnumKey(
    ORHKEY Handle,
    DWORD dwIndex,
    PWSTR lpName,
    PDWORD lpcName,
    PWSTR lpClass,
    PDWORD lpcClass,
    PFILETIME lpftLastWriteTime)
{
    DWORD Error;
    KEY *Key, *Child;

    if (!lpName || !lpcName || (lpClass && !lpcClass))
        return ERROR_INVALID_PARAMETER;

    Key = LockKey(Handle, &Error);
    if (!Key)
        return Error;

    if (dwIndex >= Key->KeyCount)
    {
        UnlockHive(Key->Hive);
        return ERROR_NO_MORE_ITEMS;
    }

    Child = Key->Keys[dwIndex];
    Error = CopyString(Child->Name, Child->NameLength, lpName, lpcName);
    if (!Error)
        Error = CopyString(Child->Class, Child->ClassLength, lpClass, lpcClass);
    if (!Error && lpftLastWriteTime)
        *lpftLastWriteTime = Child->Written;

    UnlockHive(Key->Hive);
    return Error;
}

DWORD
WINAPI
ORQueryInfoKey(
    ORHKEY Handle,
    PWSTR lpClass,
    PDWORD lpcClass,
    PDWORD lpcSubKeys,
    PDWORD lpcMaxSubKeyLen,
    PDWORD lpcMaxClassLen,
    PDWORD lpcValues,
    PDWORD lpcMaxValueNameLen,
    PDWORD lpcMaxValueLen,
    PDWORD lpcbSecurityDescriptor,
    PFILETIME lpftLastWriteTime)
{
    ULONG MaxName = 0, MaxClass = 0, MaxValueName = 0, MaxValue = 0, i;
    DWORD Error;
    KEY *Key;

    if (lpClass && !lpcClass)
        return ERROR_INVALID_PARAMETER;

    Key = LockKey(Handle, &Error);
    if (!Key)
        return Error;

    for (i = 0; i < Key->KeyCount; i++)
    {
        MaxName = max(MaxName, Key->Keys[i]->NameLength);
        MaxClass = max(MaxClass, Key->Keys[i]->ClassLength);
    }

    for (i = 0; i < Key->ValueCount; i++)
    {
        MaxValueName = max(MaxValueName, Key->Values[i].NameLength);
        MaxValue = max(MaxValue, Key->Values[i].Size);
    }

    if (lpcSubKeys)
        *lpcSubKeys = Key->KeyCount;
    if (lpcMaxSubKeyLen)
        *lpcMaxSubKeyLen = MaxName;
    if (lpcMaxClassLen)
        *lpcMaxClassLen = MaxClass;
    if (lpcValues)
        *lpcValues = Key->ValueCount;
    if (lpcMaxValueNameLen)
        *lpcMaxValueNameLen = MaxValueName;
    if (lpcMaxValueLen)
        *lpcMaxValueLen = MaxValue;
    if (lpcbSecurityDescriptor)
        *lpcbSecurityDescriptor = Key->Security ? Key->Security->Size : 0;
    if (lpftLastWriteTime)
        *lpftLastWriteTime = Key->Written;

    Error = CopyString(Key->Class, Key->ClassLength, lpClass, lpcClass);
    UnlockHive(Key->Hive);
    return Error;
}

DWORD
WINAPI
ORGetKeySecurity(
    ORHKEY Handle,
    SECURITY_INFORMATION SecurityInformation,
    PSECURITY_DESCRIPTOR pSecurityDescriptor,
    PDWORD lpcbSecurityDescriptor)
{
    PSECURITY_DESCRIPTOR Part;
    DWORD Error, Size, Space;
    KEY *Key;

    if (!lpcbSecurityDescriptor)
        return ERROR_INVALID_PARAMETER;

    Key = LockKey(Handle, &Error);
    if (!Key)
        return Error;

    Part = CombineSecurity(Key->Security ? (PSECURITY_DESCRIPTOR)Key->Security->Descriptor : NULL, NULL, 0,
                           SecurityInformation, &Size);
    Error = Part ? ERROR_SUCCESS : GetLastError();
    UnlockHive(Key->Hive);
    if (Error)
        return Error;

    Space = *lpcbSecurityDescriptor;
    *lpcbSecurityDescriptor = Size;
    if (!pSecurityDescriptor || Space < Size)
        Error = ERROR_INSUFFICIENT_BUFFER;
    else
        memcpy(pSecurityDescriptor, Part, Size);

    Free(Part);
    return Error;
}

DWORD
WINAPI
ORSetKeySecurity(
    ORHKEY Handle,
    SECURITY_INFORMATION SecurityInformation,
    PSECURITY_DESCRIPTOR pSecurityDescriptor)
{
    PSECURITY_DESCRIPTOR Final;
    SECURITY *Security;
    DWORD Error, Size;
    KEY *Key;

    if (!SecurityInformation || !pSecurityDescriptor || !IsValidSecurityDescriptor(pSecurityDescriptor))
        return ERROR_INVALID_PARAMETER;

    /* A key always has an owner and a group */
    if ((SecurityInformation & (OWNER_SECURITY_INFORMATION | GROUP_SECURITY_INFORMATION)) & ~PartsOf(pSecurityDescriptor))
        return ERROR_INVALID_PARAMETER;

    Key = LockKey(Handle, &Error);
    if (!Key)
        return Error;

    Final = CombineSecurity(Key->Security ? (PSECURITY_DESCRIPTOR)Key->Security->Descriptor : NULL, pSecurityDescriptor,
                            SecurityInformation, ALL_SECURITY, &Size);
    if (!Final)
    {
        Error = GetLastError();
    }
    else
    {
        Security = AddSecurity(Key->Hive, Final, Size);
        Free(Final);
        if (Security)
        {
            SetSecurity(Key, Security);
            Touch(Key);
        }
        else
        {
            Error = ERROR_NOT_ENOUGH_MEMORY;
        }
    }

    UnlockHive(Key->Hive);
    return Error;
}

DWORD
WINAPI
ORGetVirtualFlags(
    ORHKEY Handle,
    PDWORD pdwFlags)
{
    DWORD Error;
    KEY *Key;

    if (!pdwFlags)
        return ERROR_INVALID_PARAMETER;

    Key = LockKey(Handle, &Error);
    if (!Key)
        return Error;

    *pdwFlags = Key->VirtualFlags & VIRTUAL_FLAGS;
    UnlockHive(Key->Hive);
    return ERROR_SUCCESS;
}

DWORD
WINAPI
ORSetVirtualFlags(
    ORHKEY Handle,
    DWORD dwFlags)
{
    DWORD Error;
    KEY *Key;

    if (dwFlags & ~VIRTUAL_FLAGS)
        return ERROR_INVALID_PARAMETER;

    Key = LockKey(Handle, &Error);
    if (!Key)
        return Error;

    Key->VirtualFlags = (Key->VirtualFlags & ~VIRTUAL_FLAGS) | (BYTE)dwFlags;
    UnlockHive(Key->Hive);
    return ERROR_SUCCESS;
}

static ULONG
MissingTerminator(
    const VALUE *Value)
{
    if (Value->Type != REG_SZ && Value->Type != REG_EXPAND_SZ && Value->Type != REG_MULTI_SZ)
        return 0;

    if (Value->Size >= sizeof(WCHAR) && !(Value->Size & 1) &&
        !*(const UNALIGNED WCHAR *)(Value->Data + Value->Size - sizeof(WCHAR)))
    {
        return 0;
    }

    return sizeof(WCHAR) + (Value->Size & 1);
}

DWORD
WINAPI
ORGetValue(
    ORHKEY Handle,
    PCWSTR lpSubKey,
    PCWSTR lpValue,
    PDWORD pdwType,
    PVOID pvData,
    PDWORD pcbData)
{
    DWORD Error, Space, Needed;
    ULONG Index;
    KEY *Key, *Found;
    const VALUE *Value;

    if (pvData && !pcbData)
        return ERROR_INVALID_PARAMETER;

    Key = LockKey(Handle, &Error);
    if (!Key)
        return Error;

    Found = WalkPath(Key, lpSubKey);
    if (!Found || !FindValue(Found, lpValue ? lpValue : L"", lpValue ? (ULONG)wcslen(lpValue) : 0, &Index))
    {
        UnlockHive(Key->Hive);
        return ERROR_FILE_NOT_FOUND;
    }

    Value = &Found->Values[Index];
    if (pdwType)
        *pdwType = Value->Type;

    if (pcbData)
    {
        Space = *pcbData;
        Needed = Value->Size + MissingTerminator(Value);
        *pcbData = Needed;
        if (pvData && Space < Needed)
        {
            Error = ERROR_MORE_DATA;
        }
        else if (pvData)
        {
            memcpy(pvData, Value->Data, Value->Size);
            memset((PBYTE)pvData + Value->Size, 0, Needed - Value->Size);
        }
    }

    UnlockHive(Key->Hive);
    return Error;
}

DWORD
WINAPI
ORSetValue(
    ORHKEY Handle,
    PCWSTR lpValueName,
    DWORD dwType,
    const BYTE *lpData,
    DWORD cbData)
{
    PCWSTR Name = lpValueName ? lpValueName : L"";
    ULONG Length = (ULONG)wcslen(Name), Index;
    DWORD Error;
    PBYTE Data;
    KEY *Key;

    if (Length > MAX_VALUE_NAME || (cbData && !lpData))
        return ERROR_INVALID_PARAMETER;

    Key = LockKey(Handle, &Error);
    if (!Key)
        return Error;

    if (!FindValue(Key, Name, Length, &Index))
    {
        Error = AddValue(Key, Name, Length, dwType, lpData, cbData);
    }
    else if (!(Data = Alloc(cbData ? cbData : 1)))
    {
        Error = ERROR_NOT_ENOUGH_MEMORY;
    }
    else
    {
        if (cbData)
            memcpy(Data, lpData, cbData);
        Free(Key->Values[Index].Data);
        Key->Values[Index].Data = Data;
        Key->Values[Index].Size = cbData;
        Key->Values[Index].Type = dwType;
    }

    if (!Error)
        Touch(Key);

    UnlockHive(Key->Hive);
    return Error;
}

DWORD
WINAPI
ORDeleteValue(
    ORHKEY Handle,
    PCWSTR lpValueName)
{
    PCWSTR Name = lpValueName ? lpValueName : L"";
    ULONG Index;
    DWORD Error;
    KEY *Key = LockKey(Handle, &Error);

    if (!Key)
        return Error;

    if (!FindValue(Key, Name, (ULONG)wcslen(Name), &Index))
    {
        Error = ERROR_FILE_NOT_FOUND;
    }
    else
    {
        Free(Key->Values[Index].Name);
        Free(Key->Values[Index].Data);
        Key->ValueCount--;
        memmove(&Key->Values[Index], &Key->Values[Index + 1], (Key->ValueCount - Index) * sizeof(*Key->Values));
        Touch(Key);
    }

    UnlockHive(Key->Hive);
    return Error;
}

DWORD
WINAPI
OREnumValue(
    ORHKEY Handle,
    DWORD dwIndex,
    PWSTR lpValueName,
    PDWORD lpcValueName,
    PDWORD lpType,
    PBYTE lpData,
    PDWORD lpcbData)
{
    DWORD Error, Space;
    KEY *Key;
    const VALUE *Value;

    if (!lpValueName || !lpcValueName || (lpData && !lpcbData))
        return ERROR_INVALID_PARAMETER;

    Key = LockKey(Handle, &Error);
    if (!Key)
        return Error;

    if (dwIndex >= Key->ValueCount)
    {
        UnlockHive(Key->Hive);
        return ERROR_NO_MORE_ITEMS;
    }

    Value = &Key->Values[dwIndex];
    Error = CopyString(Value->Name, Value->NameLength, lpValueName, lpcValueName);
    if (lpType)
        *lpType = Value->Type;

    if (lpcbData)
    {
        Space = *lpcbData;
        *lpcbData = Value->Size;
        if (lpData && Space < Value->Size)
            Error = ERROR_MORE_DATA;
        else if (lpData)
            memcpy(lpData, Value->Data, Value->Size);
    }

    UnlockHive(Key->Hive);
    return Error;
}

static DWORD
MergeKey(
    KEY *Target,
    const KEY *Source)
{
    SECURITY *Security;
    ULONG i, Index;
    DWORD Error;
    PBYTE Data;

    if (Source->Security)
    {
        Security = AddSecurity(Target->Hive, Source->Security->Descriptor, Source->Security->Size);
        if (!Security)
            return ERROR_NOT_ENOUGH_MEMORY;
        SetSecurity(Target, Security);
    }

    if (Source->Class && !Target->Class)
    {
        Target->Class = CopyName(Source->Class, Source->ClassLength);
        if (!Target->Class)
            return ERROR_NOT_ENOUGH_MEMORY;
        Target->ClassLength = Source->ClassLength;
    }

    Target->Flags |= Source->Flags;
    Target->UserFlags = Source->UserFlags;
    Target->VirtualFlags = Source->VirtualFlags;
    Target->Written = Source->Written;

    for (i = 0; i < Source->ValueCount; i++)
    {
        const VALUE *Value = &Source->Values[i];

        if (!FindValue(Target, Value->Name, Value->NameLength, &Index))
        {
            Error = AddValue(Target, Value->Name, Value->NameLength, Value->Type, Value->Data, Value->Size);
            if (Error)
                return Error;
            continue;
        }

        Data = Alloc(Value->Size ? Value->Size : 1);
        if (!Data)
            return ERROR_NOT_ENOUGH_MEMORY;

        memcpy(Data, Value->Data, Value->Size);
        Free(Target->Values[Index].Data);
        Target->Values[Index].Data = Data;
        Target->Values[Index].Size = Value->Size;
        Target->Values[Index].Type = Value->Type;
    }

    for (i = 0; i < Source->KeyCount; i++)
    {
        const KEY *Child = Source->Keys[i];
        KEY *Copy;

        if (FindKey(Target, Child->Name, Child->NameLength, &Index))
        {
            Copy = Target->Keys[Index];
        }
        else
        {
            Copy = NewKey(Target->Hive, Child->Name, Child->NameLength);
            Error = Copy ? LinkKey(Target, Copy) : ERROR_NOT_ENOUGH_MEMORY;
            if (Error)
            {
                if (Copy)
                    FreeKey(Copy);
                return Error;
            }
        }

        Error = MergeKey(Copy, Child);
        if (Error)
            return Error;
    }

    return ERROR_SUCCESS;
}

/* INFO_NEEDED: which hive wins when two hold the same value; here it is the later one */
DWORD
WINAPI
ORMergeHives(
    PORHKEY HiveHandles,
    ULONG HiveCount,
    PORHKEY phkResult)
{
    HIVE *Hive;
    KEY *Source;
    ULONG i;
    DWORD Error = ERROR_SUCCESS;

    if (!phkResult)
        return ERROR_INVALID_PARAMETER;

    *phkResult = NULL;
    if (!HiveHandles || !HiveCount)
        return ERROR_INVALID_PARAMETER;

    for (i = 0; i < HiveCount && !Error; i++)
    {
        Source = LockKey(HiveHandles[i], &Error);
        if (!Source)
            return Error;
        if (Source->Parent)
            Error = ERROR_INVALID_PARAMETER;
        UnlockHive(Source->Hive);
    }

    if (Error)
        return Error;

    Source = HiveHandles[0];
    Hive = NewHive();
    if (Hive)
        Hive->Root = NewKey(Hive, Source->Name, Source->NameLength);
    if (!Hive || !Hive->Root)
    {
        if (Hive)
            FreeHive(Hive);
        return ERROR_NOT_ENOUGH_MEMORY;
    }

    for (i = 0; i < HiveCount && !Error; i++)
    {
        Source = LockKey(HiveHandles[i], &Error);
        if (Source)
        {
            Error = MergeKey(Hive->Root, Source);
            UnlockHive(Source->Hive);
        }
    }

    if (Error)
    {
        FreeHive(Hive);
        return Error;
    }

    *phkResult = Hive->Root;
    return ERROR_SUCCESS;
}
