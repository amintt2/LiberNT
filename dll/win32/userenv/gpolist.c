/*
 * PROJECT:     LiberNT User Environment
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Lists of Group Policy objects
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include <lm.h>
#include <sddl.h>

#define NDEBUG
#include <debug.h>

#define HISTORY_KEY L"Software\\Microsoft\\Windows\\CurrentVersion\\Group Policy\\History"
#define LOCAL_GPO_NAME L"Local Group Policy"

enum { GpoDsPath, GpoFileSysPath, GpoDisplayName, GpoExtensions, GpoLink, GpoTextCount };

typedef struct _GPO_TEXTS
{
    PWSTR Texts[GpoTextCount];
    WCHAR Name[50];
    DWORD Options;
    DWORD Version;
    DWORD Link;
} GPO_TEXTS, *PGPO_TEXTS;

static
PGROUP_POLICY_OBJECTW
CreateGpo(
    _In_ const GPO_TEXTS *Source)
{
    SIZE_T Sizes[GpoTextCount], Size = sizeof(GROUP_POLICY_OBJECTW);
    PGROUP_POLICY_OBJECTW Gpo;
    PWSTR *Fields[GpoTextCount];
    PBYTE Next;
    ULONG Index;

    for (Index = 0; Index < GpoTextCount; Index++)
    {
        Sizes[Index] = Source->Texts[Index] ? (wcslen(Source->Texts[Index]) + 1) * sizeof(WCHAR) : 0;
        Size += Sizes[Index];
    }
    Gpo = LocalAlloc(LPTR, Size);
    if (Gpo == NULL)
        return NULL;

    Gpo->dwOptions = Source->Options;
    Gpo->dwVersion = Source->Version;
    Gpo->GPOLink = Source->Link;
    StringCchCopyW(Gpo->szGPOName, ARRAYSIZE(Gpo->szGPOName), Source->Name);
    Fields[GpoDsPath] = &Gpo->lpDSPath;
    Fields[GpoFileSysPath] = &Gpo->lpFileSysPath;
    Fields[GpoDisplayName] = &Gpo->lpDisplayName;
    Fields[GpoExtensions] = &Gpo->lpExtensions;
    Fields[GpoLink] = &Gpo->lpLink;
    Next = (PBYTE)(Gpo + 1);
    for (Index = 0; Index < GpoTextCount; Index++)
    {
        if (Sizes[Index] == 0)
            continue;
        *Fields[Index] = (PWSTR)Next;
        CopyMemory(Next, Source->Texts[Index], Sizes[Index]);
        Next += Sizes[Index];
    }
    return Gpo;
}

static
VOID
AppendGpo(
    _Inout_ PGROUP_POLICY_OBJECTW *List,
    _Inout_ PGROUP_POLICY_OBJECTW *Last,
    _In_ PGROUP_POLICY_OBJECTW Gpo)
{
    Gpo->pPrev = *Last;
    if (*Last)
        (*Last)->pNext = Gpo;
    else
        *List = Gpo;
    *Last = Gpo;
}

BOOL
WINAPI
FreeGPOListW(
    _In_ PGROUP_POLICY_OBJECTW pGPOList)
{
    PGROUP_POLICY_OBJECTW Next;

    for (; pGPOList != NULL; pGPOList = Next)
    {
        Next = pGPOList->pNext;
        LocalFree(pGPOList);
    }
    return TRUE;
}

BOOL
WINAPI
FreeGPOListA(
    _In_ PGROUP_POLICY_OBJECTA pGPOList)
{
    PGROUP_POLICY_OBJECTA Next;

    for (; pGPOList != NULL; pGPOList = Next)
    {
        Next = pGPOList->pNext;
        LocalFree(pGPOList);
    }
    return TRUE;
}

static
DWORD
ListToAnsi(
    _In_opt_ PGROUP_POLICY_OBJECTW Wide,
    _Out_ PGROUP_POLICY_OBJECTA *List)
{
    PGROUP_POLICY_OBJECTA Gpo, Last = NULL;
    PWSTR Texts[GpoTextCount];
    PSTR *Fields[GpoTextCount], Next;
    int Sizes[GpoTextCount];
    SIZE_T Size;
    ULONG Index;

    *List = NULL;
    for (; Wide != NULL; Wide = Wide->pNext)
    {
        Texts[GpoDsPath] = Wide->lpDSPath;
        Texts[GpoFileSysPath] = Wide->lpFileSysPath;
        Texts[GpoDisplayName] = Wide->lpDisplayName;
        Texts[GpoExtensions] = Wide->lpExtensions;
        Texts[GpoLink] = Wide->lpLink;
        Size = sizeof(*Gpo);
        for (Index = 0; Index < GpoTextCount; Index++)
        {
            Sizes[Index] = Texts[Index] ? WideCharToMultiByte(CP_ACP, 0, Texts[Index], -1, NULL, 0, NULL, NULL) : 0;
            Size += Sizes[Index];
        }
        Gpo = LocalAlloc(LPTR, Size);
        if (Gpo == NULL)
        {
            FreeGPOListA(*List);
            *List = NULL;
            return ERROR_NOT_ENOUGH_MEMORY;
        }

        Gpo->dwOptions = Wide->dwOptions;
        Gpo->dwVersion = Wide->dwVersion;
        Gpo->GPOLink = Wide->GPOLink;
        WideCharToMultiByte(CP_ACP, 0, Wide->szGPOName, -1, Gpo->szGPOName, sizeof(Gpo->szGPOName) - 1, NULL, NULL);
        Fields[GpoDsPath] = &Gpo->lpDSPath;
        Fields[GpoFileSysPath] = &Gpo->lpFileSysPath;
        Fields[GpoDisplayName] = &Gpo->lpDisplayName;
        Fields[GpoExtensions] = &Gpo->lpExtensions;
        Fields[GpoLink] = &Gpo->lpLink;
        Next = (PSTR)(Gpo + 1);
        for (Index = 0; Index < GpoTextCount; Index++)
        {
            if (Sizes[Index] == 0)
                continue;
            *Fields[Index] = Next;
            WideCharToMultiByte(CP_ACP, 0, Texts[Index], -1, Next, Sizes[Index], NULL, NULL);
            Next += Sizes[Index];
        }

        Gpo->pPrev = Last;
        if (Last)
            Last->pNext = Gpo;
        else
            *List = Gpo;
        Last = Gpo;
    }
    return ERROR_SUCCESS;
}

static
DWORD
ReadText(
    _In_ HKEY Key,
    _In_ PCWSTR Value,
    _Out_ PWSTR *Text)
{
    DWORD Error, Size = 0;

    *Text = NULL;
    Error = RegGetValueW(Key, NULL, Value, RRF_RT_REG_SZ, NULL, NULL, &Size);
    if (Error == ERROR_FILE_NOT_FOUND)
        return ERROR_SUCCESS;
    if (Error != ERROR_SUCCESS)
        return Error;
    *Text = LocalAlloc(LPTR, Size);
    if (*Text == NULL)
        return ERROR_NOT_ENOUGH_MEMORY;
    return RegGetValueW(Key, NULL, Value, RRF_RT_REG_SZ, NULL, *Text, &Size);
}

static
VOID
ReadNumber(
    _In_ HKEY Key,
    _In_ PCWSTR Value,
    _Out_ PDWORD Number)
{
    DWORD Size = sizeof(*Number);

    if (RegGetValueW(Key, NULL, Value, RRF_RT_REG_DWORD, NULL, Number, &Size) != ERROR_SUCCESS)
        *Number = 0;
}

static
DWORD
ReadHistoryEntry(
    _In_ HKEY Key,
    _Out_ PGROUP_POLICY_OBJECTW *Gpo)
{
    static const PCWSTR Values[GpoTextCount] = {L"DSPath", L"FileSysPath", L"DisplayName", L"Extensions", L"Link"};
    DWORD Size, Error = ERROR_SUCCESS;
    GPO_TEXTS Texts = {{NULL}};
    ULONG Index;

    *Gpo = NULL;
    ReadNumber(Key, L"Options", &Texts.Options);
    ReadNumber(Key, L"Version", &Texts.Version);
    ReadNumber(Key, L"GPOLink", &Texts.Link);
    Size = sizeof(Texts.Name);
    if (RegGetValueW(Key, NULL, L"GPOName", RRF_RT_REG_SZ, NULL, Texts.Name, &Size) != ERROR_SUCCESS)
        Texts.Name[0] = UNICODE_NULL;
    for (Index = 0; Index < GpoTextCount && Error == ERROR_SUCCESS; Index++)
        Error = ReadText(Key, Values[Index], &Texts.Texts[Index]);
    if (Error == ERROR_SUCCESS && (*Gpo = CreateGpo(&Texts)) == NULL)
        Error = ERROR_NOT_ENOUGH_MEMORY;
    for (Index = 0; Index < GpoTextCount; Index++)
        LocalFree(Texts.Texts[Index]);
    return Error;
}

static
DWORD
OpenHistory(
    _In_ DWORD Flags,
    _In_opt_ PCWSTR Machine,
    _In_opt_ PSID User,
    _In_ const GUID *Extension,
    _Out_ PHKEY Key)
{
    HKEY Root = (Flags & GPO_LIST_FLAG_MACHINE) ? HKEY_LOCAL_MACHINE : User ? HKEY_USERS : HKEY_CURRENT_USER;
    WCHAR Path[512], Guid[40];
    PWSTR Sid = NULL;
    HKEY Base = Root;
    DWORD Error;
    HRESULT hr;

    if (!StringFromGUID2(Extension, Guid, ARRAYSIZE(Guid)))
        return ERROR_INVALID_PARAMETER;
    if (Root == HKEY_USERS && !ConvertSidToStringSidW(User, &Sid))
        return GetLastError();
    hr = StringCchPrintfW(Path, ARRAYSIZE(Path), L"%s%s" HISTORY_KEY L"\\%s", Sid ? Sid : L"", Sid ? L"\\" : L"",
                          Guid);
    LocalFree(Sid);
    if (FAILED(hr))
        return ERROR_INVALID_PARAMETER;

    if (Machine && (Error = RegConnectRegistryW(Machine, Root, &Base)) != ERROR_SUCCESS)
        return Error;
    Error = RegOpenKeyExW(Base, Path, 0, KEY_READ, Key);
    if (Base != Root)
        RegCloseKey(Base);
    return Error;
}

DWORD
WINAPI
GetAppliedGPOListW(
    _In_ DWORD dwFlags,
    _In_ LPCWSTR pMachineName,
    _In_ PSID pSidUser,
    _In_ GUID *pGuidExtension,
    _Out_ PGROUP_POLICY_OBJECTW *ppGPOList)
{
    PGROUP_POLICY_OBJECTW Gpo, Last = NULL;
    WCHAR Name[16];
    DWORD Error, Index;
    HKEY Key, Entry;

    if (!pGuidExtension || !ppGPOList || (pMachineName && !(dwFlags & GPO_LIST_FLAG_MACHINE) && !pSidUser))
        return ERROR_INVALID_PARAMETER;
    *ppGPOList = NULL;

    Error = OpenHistory(dwFlags, pMachineName, pSidUser, pGuidExtension, &Key);
    if (Error != ERROR_SUCCESS)
        return Error == ERROR_FILE_NOT_FOUND ? ERROR_SUCCESS : Error;

    /* The entries are numbered in the order in which they were applied */
    for (Index = 0;; Index++)
    {
        StringCchPrintfW(Name, ARRAYSIZE(Name), L"%lu", Index);
        Error = RegOpenKeyExW(Key, Name, 0, KEY_QUERY_VALUE, &Entry);
        if (Error != ERROR_SUCCESS)
        {
            if (Error == ERROR_FILE_NOT_FOUND)
                Error = ERROR_SUCCESS;
            break;
        }
        Error = ReadHistoryEntry(Entry, &Gpo);
        RegCloseKey(Entry);
        if (Error != ERROR_SUCCESS)
            break;
        AppendGpo(ppGPOList, &Last, Gpo);
    }
    RegCloseKey(Key);

    if (Error != ERROR_SUCCESS)
    {
        FreeGPOListW(*ppGPOList);
        *ppGPOList = NULL;
    }
    return Error;
}

static
DWORD
ToWide(
    _In_opt_ PCSTR Text,
    _Out_ PWSTR *Wide)
{
    int Chars;

    *Wide = NULL;
    if (Text == NULL)
        return ERROR_SUCCESS;
    Chars = MultiByteToWideChar(CP_ACP, 0, Text, -1, NULL, 0);
    *Wide = LocalAlloc(LPTR, Chars * sizeof(WCHAR));
    if (*Wide == NULL)
        return ERROR_NOT_ENOUGH_MEMORY;
    MultiByteToWideChar(CP_ACP, 0, Text, -1, *Wide, Chars);
    return ERROR_SUCCESS;
}

DWORD
WINAPI
GetAppliedGPOListA(
    _In_ DWORD dwFlags,
    _In_ LPCSTR pMachineName,
    _In_ PSID pSidUser,
    _In_ GUID *pGuidExtension,
    _Out_ PGROUP_POLICY_OBJECTA *ppGPOList)
{
    PGROUP_POLICY_OBJECTW List;
    PWSTR Machine;
    DWORD Error;

    if (!ppGPOList)
        return ERROR_INVALID_PARAMETER;
    *ppGPOList = NULL;
    Error = ToWide(pMachineName, &Machine);
    if (Error != ERROR_SUCCESS)
        return Error;
    Error = GetAppliedGPOListW(dwFlags, Machine, pSidUser, pGuidExtension, &List);
    LocalFree(Machine);
    if (Error != ERROR_SUCCESS)
        return Error;
    Error = ListToAnsi(List, ppGPOList);
    FreeGPOListW(List);
    return Error;
}

static
DWORD
IsDomainMember(
    _Out_ PBOOL Member)
{
    NETSETUP_JOIN_STATUS Status;
    DWORD Error;
    PWSTR Name;

    Error = NetGetJoinInformation(NULL, &Name, &Status);
    if (Error != NERR_Success)
        return Error;
    NetApiBufferFree(Name);
    *Member = Status == NetSetupDomainName;
    return ERROR_SUCCESS;
}

static
DWORD
GetLocalGpo(
    _In_ BOOL Machine,
    _Out_ PGROUP_POLICY_OBJECTW *Gpo)
{
    WCHAR Folder[MAX_PATH], Path[MAX_PATH], Extensions[2048];
    GPO_TEXTS Texts = {{NULL}};
    UINT Length;

    *Gpo = NULL;
    Length = GetSystemDirectoryW(Folder, ARRAYSIZE(Folder));
    if (Length == 0 || Length >= ARRAYSIZE(Folder))
        return ERROR_PATH_NOT_FOUND;
    if (FAILED(StringCchCatW(Folder, ARRAYSIZE(Folder), L"\\GroupPolicy")) ||
        FAILED(StringCchPrintfW(Path, ARRAYSIZE(Path), L"%s\\gpt.ini", Folder)))
    {
        return ERROR_BUFFER_OVERFLOW;
    }

    /* The low word counts changes of the computer half, the high word those of the user half */
    Texts.Version = GetPrivateProfileIntW(L"General", L"Version", 0, Path);
    if ((Machine ? LOWORD(Texts.Version) : HIWORD(Texts.Version)) == 0)
        return ERROR_SUCCESS;
    GetPrivateProfileStringW(L"General", Machine ? L"gPCMachineExtensionNames" : L"gPCUserExtensionNames", L"",
                             Extensions, ARRAYSIZE(Extensions), Path);
    if (FAILED(StringCchPrintfW(Path, ARRAYSIZE(Path), L"%s\\%s", Folder, Machine ? L"Machine" : L"User")))
        return ERROR_BUFFER_OVERFLOW;

    Texts.Link = GPLinkMachine;
    StringCchCopyW(Texts.Name, ARRAYSIZE(Texts.Name), LOCAL_GPO_NAME);
    Texts.Texts[GpoDsPath] = L"LocalGPO";
    Texts.Texts[GpoFileSysPath] = Path;
    Texts.Texts[GpoDisplayName] = LOCAL_GPO_NAME;
    Texts.Texts[GpoExtensions] = Extensions[0] ? Extensions : NULL;
    Texts.Texts[GpoLink] = L"Local";
    *Gpo = CreateGpo(&Texts);
    return *Gpo ? ERROR_SUCCESS : ERROR_NOT_ENOUGH_MEMORY;
}

BOOL
WINAPI
GetGPOListW(
    _In_opt_ HANDLE hToken,
    _In_opt_ LPCWSTR lpName,
    _In_opt_ LPCWSTR lpHostName,
    _In_opt_ LPCWSTR lpComputerName,
    _In_ DWORD dwFlags,
    _Out_ PGROUP_POLICY_OBJECTW *pGPOList)
{
    BOOL Member = FALSE;
    DWORD Error;

    if (!pGPOList || (hToken ? lpName || lpHostName : !lpName || !lpHostName))
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    *pGPOList = NULL;

    Error = hToken ? IsDomainMember(&Member) : ERROR_NOT_SUPPORTED;
    /* TODO: search the directory for the policies of the site, the domain and the organizational units */
    if (Error == ERROR_SUCCESS && Member)
        Error = ERROR_NOT_SUPPORTED;
    if (Error == ERROR_SUCCESS && !(dwFlags & GPO_LIST_FLAG_SITEONLY))
        Error = GetLocalGpo((dwFlags & GPO_LIST_FLAG_MACHINE) != 0, pGPOList);
    if (Error != ERROR_SUCCESS)
        SetLastError(Error);
    return Error == ERROR_SUCCESS;
}

BOOL
WINAPI
GetGPOListA(
    _In_opt_ HANDLE hToken,
    _In_opt_ LPCSTR lpName,
    _In_opt_ LPCSTR lpHostName,
    _In_opt_ LPCSTR lpComputerName,
    _In_ DWORD dwFlags,
    _Out_ PGROUP_POLICY_OBJECTA *pGPOList)
{
    PWSTR Name = NULL, Host = NULL, Computer = NULL;
    PGROUP_POLICY_OBJECTW List;
    DWORD Error;

    if (!pGPOList)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    *pGPOList = NULL;
    Error = ToWide(lpName, &Name);
    if (Error == ERROR_SUCCESS)
        Error = ToWide(lpHostName, &Host);
    if (Error == ERROR_SUCCESS)
        Error = ToWide(lpComputerName, &Computer);
    if (Error == ERROR_SUCCESS && !GetGPOListW(hToken, Name, Host, Computer, dwFlags, &List))
        Error = GetLastError();
    else if (Error == ERROR_SUCCESS)
    {
        Error = ListToAnsi(List, pGPOList);
        FreeGPOListW(List);
    }
    LocalFree(Name);
    LocalFree(Host);
    LocalFree(Computer);
    if (Error != ERROR_SUCCESS)
        SetLastError(Error);
    return Error == ERROR_SUCCESS;
}
