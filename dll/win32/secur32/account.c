/*
 * PROJECT:     LiberNT Security Support Provider Interface
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Names and passwords of accounts, and the user of a logon session
 * COPYRIGHT:   Copyright 2026 Ahmed ARIF <arif.ing@outlook.com>
 */

#include "precomp.h"
#include <lm.h>
#include <ntsecapi.h>
#include <ntsecpkg.h>

static BOOL
IsNameFormat(EXTENDED_NAME_FORMAT Format)
{
    switch (Format)
    {
        case NameFullyQualifiedDN:
        case NameSamCompatible:
        case NameDisplay:
        case NameUniqueId:
        case NameCanonical:
        case NameUserPrincipal:
        case NameCanonicalEx:
        case NameServicePrincipal:
        case NameDnsDomain:
            return TRUE;
        default:
            return FALSE;
    }
}

/* Only a domain controller knows the other names of an account, and this system cannot join a domain. */
static BOOLEAN
TranslateAccountName(const void *Name, EXTENDED_NAME_FORMAT Format, EXTENDED_NAME_FORMAT Desired, const ULONG *Size)
{
    BOOL Valid = Name && Size && IsNameFormat(Desired) && (Format == NameUnknown || IsNameFormat(Format));

    SetLastError(Valid ? ERROR_NO_SUCH_DOMAIN : ERROR_INVALID_PARAMETER);
    return FALSE;
}

BOOLEAN WINAPI
TranslateNameA(LPCSTR lpAccountName, EXTENDED_NAME_FORMAT AccountNameFormat, EXTENDED_NAME_FORMAT DesiredNameFormat,
               LPSTR lpTranslatedName, PULONG nSize)
{
    return TranslateAccountName(lpAccountName, AccountNameFormat, DesiredNameFormat, nSize);
}

BOOLEAN WINAPI
TranslateNameW(LPCWSTR lpAccountName, EXTENDED_NAME_FORMAT AccountNameFormat, EXTENDED_NAME_FORMAT DesiredNameFormat,
               LPWSTR lpTranslatedName, PULONG nSize)
{
    return TranslateAccountName(lpAccountName, AccountNameFormat, DesiredNameFormat, nSize);
}

SECURITY_STATUS SEC_ENTRY
ChangeAccountPasswordW(SEC_WCHAR *pszPackageName, SEC_WCHAR *pszDomainName, SEC_WCHAR *pszAccountName,
                       SEC_WCHAR *pszOldPassword, SEC_WCHAR *pszNewPassword, BOOLEAN bImpersonating, ULONG dwReserved,
                       PSecBufferDesc pOutput)
{
    NET_API_STATUS Status;

    if (!pszPackageName || !SECUR32_findPackageW(pszPackageName))
        return SEC_E_SECPKG_NOT_FOUND;
    /* the passwords of the local accounts are those of NTLM */
    if (dwReserved || (lstrcmpiW(pszPackageName, L"NTLM") && lstrcmpiW(pszPackageName, L"Negotiate")))
        return SEC_E_UNSUPPORTED_FUNCTION;
    Status = NetUserChangePassword(pszDomainName, pszAccountName, pszOldPassword, pszNewPassword);
    if (Status == NERR_Success)
        return SEC_E_OK;
    return Status == ERROR_INVALID_PASSWORD ? SEC_E_LOGON_DENIED : HRESULT_FROM_WIN32(Status);
}

static BOOL
WidenString(LPCSTR String, LPWSTR *Wide)
{
    *Wide = String ? SECUR32_AllocWideFromMultiByte(String) : NULL;
    return !String || *Wide;
}

static VOID
FreePassword(LPWSTR Password)
{
    if (!Password)
        return;
    RtlSecureZeroMemory(Password, lstrlenW(Password) * sizeof(WCHAR));
    HeapFree(GetProcessHeap(), 0, Password);
}

SECURITY_STATUS SEC_ENTRY
ChangeAccountPasswordA(SEC_CHAR *pszPackageName, SEC_CHAR *pszDomainName, SEC_CHAR *pszAccountName,
                       SEC_CHAR *pszOldPassword, SEC_CHAR *pszNewPassword, BOOLEAN bImpersonating, ULONG dwReserved,
                       PSecBufferDesc pOutput)
{
    LPWSTR Package = NULL, Domain = NULL, Account = NULL, Old = NULL, New = NULL;
    SECURITY_STATUS Status = SEC_E_INSUFFICIENT_MEMORY;

    if (WidenString(pszPackageName, &Package) && WidenString(pszDomainName, &Domain) &&
        WidenString(pszAccountName, &Account) && WidenString(pszOldPassword, &Old) && WidenString(pszNewPassword, &New))
        Status = ChangeAccountPasswordW(Package, Domain, Account, Old, New, bImpersonating, dwReserved, pOutput);
    HeapFree(GetProcessHeap(), 0, Package);
    HeapFree(GetProcessHeap(), 0, Domain);
    HeapFree(GetProcessHeap(), 0, Account);
    FreePassword(Old);
    FreePassword(New);
    return Status;
}

static PBYTE
CopyString(PBYTE Position, const LSA_UNICODE_STRING *From, SECURITY_STRING *To)
{
    To->Buffer = (PWSTR)Position;
    To->Length = From->Length;
    To->MaximumLength = From->Length + sizeof(WCHAR);
    RtlCopyMemory(Position, From->Buffer, From->Length);
    return Position + To->MaximumLength;
}

/* The block is from the same allocator as the others that LsaFreeReturnBuffer frees. */
SECURITY_STATUS SEC_ENTRY
GetSecurityUserInfo(PLUID LogonId, ULONG Flags, PSecurityUserData *UserInformation)
{
    PSECURITY_LOGON_SESSION_DATA Session;
    TOKEN_STATISTICS Statistics;
    PSecurityUserData Data;
    DWORD SidLength, Size;
    NTSTATUS Status;
    HANDLE Token;
    PBYTE Position;
    BOOL Success;

    if (!UserInformation)
        return STATUS_INVALID_PARAMETER;
    *UserInformation = NULL;
    if (!LogonId)
    {
        if (!OpenThreadToken(GetCurrentThread(), TOKEN_QUERY, TRUE, &Token) &&
            !OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &Token))
            return STATUS_ACCESS_DENIED;
        Success = GetTokenInformation(Token, TokenStatistics, &Statistics, sizeof(Statistics), &Size);
        CloseHandle(Token);
        if (!Success)
            return STATUS_ACCESS_DENIED;
        LogonId = &Statistics.AuthenticationId;
    }
    Status = LsaGetLogonSessionData(LogonId, &Session);
    if (!NT_SUCCESS(Status))
        return Status;
    if (!Session)
        return STATUS_NO_SUCH_LOGON_SESSION;

    SidLength = Session->Sid ? GetLengthSid(Session->Sid) : 0;
    Data = VirtualAlloc(NULL, sizeof(*Data) + SidLength + Session->UserName.Length + Session->LogonDomain.Length +
                        Session->LogonServer.Length + 3 * sizeof(WCHAR), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (Data)
    {
        Position = (PBYTE)(Data + 1);
        if (SidLength)
        {
            Data->pSid = Position;
            RtlCopyMemory(Position, Session->Sid, SidLength);
            Position += SidLength;
        }
        Position = CopyString(Position, &Session->UserName, &Data->UserName);
        Position = CopyString(Position, &Session->LogonDomain, &Data->LogonDomainName);
        CopyString(Position, &Session->LogonServer, &Data->LogonServer);
        *UserInformation = Data;
    }
    LsaFreeReturnBuffer(Session);
    return Data ? STATUS_SUCCESS : STATUS_NO_MEMORY;
}
