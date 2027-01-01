/*
 * PROJECT:     LiberNT Credentials UI
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Single logon credentials and the ANSI prompts
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdarg.h>
#include <stdlib.h>
#include <ntstatus.h>
#define WIN32_NO_STATUS
#include <windef.h>
#include <winbase.h>
#include <winnls.h>
#include <wincred.h>
#include <rpc.h>
#include <sspi.h>

#include "authbuf.h"

#define SSO_PREFIX L"SsoRealm:"

static
PWSTR
RealmTarget(
    _In_opt_ PCWSTR Realm)
{
    SIZE_T Chars = ARRAYSIZE(SSO_PREFIX) + (Realm ? wcslen(Realm) : 0);
    PWSTR Target = calloc(Chars, sizeof(WCHAR));

    if (Target)
    {
        wcscpy(Target, SSO_PREFIX);
        if (Realm)
            wcscat(Target, Realm);
    }
    return Target;
}

DWORD
WINAPI
CredUIStoreSSOCredW(
    _In_opt_ PCWSTR pszRealm,
    _In_ PCWSTR pszUsername,
    _In_ PCWSTR pszPassword,
    _In_ BOOL bPersist)
{
    CREDENTIALW Credential = {0};
    DWORD Error = ERROR_SUCCESS;

    if (!pszUsername || !pszPassword)
        return ERROR_INVALID_PARAMETER;
    if (!(Credential.TargetName = RealmTarget(pszRealm)))
        return ERROR_NOT_ENOUGH_MEMORY;

    Credential.Type = CRED_TYPE_GENERIC;
    Credential.Persist = bPersist ? CRED_PERSIST_ENTERPRISE : CRED_PERSIST_SESSION;
    Credential.UserName = (PWSTR)pszUsername;
    Credential.CredentialBlob = (PBYTE)pszPassword;
    Credential.CredentialBlobSize = wcslen(pszPassword) * sizeof(WCHAR);
    if (!CredWriteW(&Credential, 0))
        Error = GetLastError();
    free(Credential.TargetName);
    return Error;
}

DWORD
WINAPI
CredUIReadSSOCredW(
    _In_opt_ PCWSTR pszRealm,
    _Outptr_ PWSTR *ppszUsername)
{
    PCREDENTIALW Credential;
    DWORD Error = ERROR_SUCCESS;
    PWSTR Target;
    SIZE_T Size;

    if (!ppszUsername)
        return ERROR_INVALID_PARAMETER;
    *ppszUsername = NULL;
    if (!(Target = RealmTarget(pszRealm)))
        return ERROR_NOT_ENOUGH_MEMORY;

    if (!CredReadW(Target, CRED_TYPE_GENERIC, 0, &Credential))
        Error = GetLastError();
    free(Target);
    if (Error)
        return Error;

    if (!Credential->UserName)
    {
        CredFree(Credential);
        return ERROR_NOT_FOUND;
    }
    Size = (wcslen(Credential->UserName) + 1) * sizeof(WCHAR);
    if ((*ppszUsername = LocalAlloc(LMEM_FIXED, Size)))
        CopyMemory(*ppszUsername, Credential->UserName, Size);
    else
        Error = ERROR_NOT_ENOUGH_MEMORY;
    CredFree(Credential);
    return Error;
}

DWORD
WINAPI
CredUIStoreSSOCredA(
    _In_opt_ PCSTR pszRealm,
    _In_ PCSTR pszUsername,
    _In_ PCSTR pszPassword,
    _In_ BOOL bPersist)
{
    PWSTR Strings[3] = {AnsiToWide(pszRealm), AnsiToWide(pszUsername), AnsiToWide(pszPassword)};
    DWORD Error;

    if (!pszUsername || !pszPassword)
        Error = ERROR_INVALID_PARAMETER;
    else if ((pszRealm && !Strings[0]) || !Strings[1] || !Strings[2])
        Error = ERROR_NOT_ENOUGH_MEMORY;
    else
        Error = CredUIStoreSSOCredW(Strings[0], Strings[1], Strings[2], bPersist);
    FreeAuthStrings(Strings);
    return Error;
}

DWORD
WINAPI
CredUIReadSSOCredA(
    _In_opt_ PCSTR pszRealm,
    _Outptr_ PSTR *ppszUsername)
{
    PWSTR Realm, User;
    DWORD Error;
    int Size;

    if (!ppszUsername)
        return ERROR_INVALID_PARAMETER;
    *ppszUsername = NULL;
    Realm = AnsiToWide(pszRealm);
    if (pszRealm && !Realm)
        return ERROR_NOT_ENOUGH_MEMORY;
    Error = CredUIReadSSOCredW(Realm, &User);
    free(Realm);
    if (Error)
        return Error;

    Size = WideCharToMultiByte(CP_ACP, 0, User, -1, NULL, 0, NULL, NULL);
    if ((*ppszUsername = LocalAlloc(LMEM_FIXED, Size)))
        WideCharToMultiByte(CP_ACP, 0, User, -1, *ppszUsername, Size, NULL, NULL);
    else
        Error = ERROR_NOT_ENOUGH_MEMORY;
    LocalFree(User);
    return Error;
}

static
BOOL
WideInfo(
    _In_opt_ const CREDUI_INFOA *Info,
    _Out_ PCREDUI_INFOW Wide)
{
    ZeroMemory(Wide, sizeof(*Wide));
    if (!Info)
        return TRUE;
    Wide->cbSize = sizeof(*Wide);
    Wide->hwndParent = Info->hwndParent;
    Wide->hbmBanner = Info->hbmBanner;
    Wide->pszMessageText = AnsiToWide(Info->pszMessageText);
    Wide->pszCaptionText = AnsiToWide(Info->pszCaptionText);
    return (!Info->pszMessageText || Wide->pszMessageText) && (!Info->pszCaptionText || Wide->pszCaptionText);
}

static
VOID
FreeInfo(
    _In_ PCREDUI_INFOW Wide)
{
    free((PVOID)Wide->pszMessageText);
    free((PVOID)Wide->pszCaptionText);
}

DWORD
WINAPI
CredUIPromptForWindowsCredentialsA(
    _In_opt_ PCREDUI_INFOA pUiInfo,
    _In_ DWORD dwAuthError,
    _Inout_ ULONG *pulAuthPackage,
    _In_reads_bytes_opt_(ulInAuthBufferSize) LPCVOID pvInAuthBuffer,
    _In_ ULONG ulInAuthBufferSize,
    _Outptr_result_bytebuffer_(*pulOutAuthBufferSize) LPVOID *ppvOutAuthBuffer,
    _Out_ ULONG *pulOutAuthBufferSize,
    _Inout_opt_ BOOL *pfSave,
    _In_ DWORD dwFlags)
{
    DWORD Error = ERROR_NOT_ENOUGH_MEMORY;
    CREDUI_INFOW Info;

    if (WideInfo(pUiInfo, &Info))
    {
        Error = CredUIPromptForWindowsCredentialsW(pUiInfo ? &Info : NULL, dwAuthError, pulAuthPackage,
                                                   pvInAuthBuffer, ulInAuthBufferSize, ppvOutAuthBuffer,
                                                   pulOutAuthBufferSize, pfSave, dwFlags);
    }
    FreeInfo(&Info);
    return Error;
}

DWORD
WINAPI
CredUIPromptForCredentialsA(
    _In_opt_ PCREDUI_INFOA pUiInfo,
    _In_ PCSTR pszTargetName,
    _In_opt_ PCtxtHandle pContext,
    _In_ DWORD dwAuthError,
    _Inout_updates_(ulUserNameBufferSize) PSTR pszUserName,
    _In_ ULONG ulUserNameBufferSize,
    _Inout_updates_(ulPasswordBufferSize) PSTR pszPassword,
    _In_ ULONG ulPasswordBufferSize,
    _Inout_opt_ BOOL *save,
    _In_ DWORD dwFlags)
{
    PWSTR Target, User = NULL, Password = NULL;
    DWORD Error = ERROR_NOT_ENOUGH_MEMORY;
    CREDUI_INFOW Info;

    if (!pszTargetName || !pszUserName || !ulUserNameBufferSize || !pszPassword || !ulPasswordBufferSize)
        return ERROR_INVALID_PARAMETER;

    Target = AnsiToWide(pszTargetName);
    if (!WideInfo(pUiInfo, &Info) || !Target || !(User = calloc(ulUserNameBufferSize, sizeof(WCHAR))) ||
        !(Password = calloc(ulPasswordBufferSize, sizeof(WCHAR))))
    {
        goto Done;
    }
    MultiByteToWideChar(CP_ACP, 0, pszUserName, -1, User, ulUserNameBufferSize);
    MultiByteToWideChar(CP_ACP, 0, pszPassword, -1, Password, ulPasswordBufferSize);
    User[ulUserNameBufferSize - 1] = Password[ulPasswordBufferSize - 1] = UNICODE_NULL;

    Error = CredUIPromptForCredentialsW(pUiInfo ? &Info : NULL, Target, pContext, dwAuthError, User,
                                        ulUserNameBufferSize, Password, ulPasswordBufferSize, save, dwFlags);
    if (!Error && (!WideCharToMultiByte(CP_ACP, 0, User, -1, pszUserName, ulUserNameBufferSize, NULL, NULL) ||
                   !WideCharToMultiByte(CP_ACP, 0, Password, -1, pszPassword, ulPasswordBufferSize, NULL, NULL)))
    {
        SecureZeroMemory(pszPassword, ulPasswordBufferSize);
        pszUserName[0] = ANSI_NULL;
        Error = ERROR_INSUFFICIENT_BUFFER;
    }
Done:
    if (Password)
        SecureZeroMemory(Password, ulPasswordBufferSize * sizeof(WCHAR));
    free(Password);
    free(User);
    free(Target);
    FreeInfo(&Info);
    return Error;
}

ULONG
SEC_ENTRY
SspiPromptForCredentialsA(
    _In_ PCSTR pszTargetName,
    _In_opt_ PVOID pUiInfo,
    _In_ ULONG dwAuthError,
    _In_ PCSTR pszPackage,
    _In_opt_ PSEC_WINNT_AUTH_IDENTITY_OPAQUE pInputAuthIdentity,
    _Outptr_ PSEC_WINNT_AUTH_IDENTITY_OPAQUE *ppAuthIdentity,
    _Inout_opt_ int *pfSave,
    _In_ ULONG dwFlags)
{
    PWSTR Target = AnsiToWide(pszTargetName), Package = AnsiToWide(pszPackage);
    ULONG Error = ERROR_NOT_ENOUGH_MEMORY;
    CREDUI_INFOW Info;

    if (WideInfo(pUiInfo, &Info) && (!pszTargetName || Target) && (!pszPackage || Package))
    {
        Error = SspiPromptForCredentialsW(Target, pUiInfo ? &Info : NULL, dwAuthError, Package, pInputAuthIdentity,
                                          ppAuthIdentity, pfSave, dwFlags);
    }
    FreeInfo(&Info);
    free(Target);
    free(Package);
    return Error;
}

BOOLEAN
SEC_ENTRY
SspiIsPromptingNeeded(
    _In_ ULONG ErrorOrNtStatus)
{
    switch (ErrorOrNtStatus)
    {
        case ERROR_ACCESS_DENIED:
        case ERROR_LOGON_FAILURE:
        case ERROR_WRONG_PASSWORD:
        case ERROR_NO_SUCH_USER:
        case ERROR_ACCOUNT_RESTRICTION:
        case ERROR_INVALID_LOGON_HOURS:
        case ERROR_INVALID_WORKSTATION:
        case ERROR_PASSWORD_EXPIRED:
        case ERROR_PASSWORD_MUST_CHANGE:
        case ERROR_ACCOUNT_DISABLED:
        case ERROR_ACCOUNT_EXPIRED:
        case ERROR_ACCOUNT_LOCKED_OUT:
        case ERROR_NO_SUCH_LOGON_SESSION:
        case STATUS_ACCESS_DENIED:
        case STATUS_LOGON_FAILURE:
        case STATUS_WRONG_PASSWORD:
        case STATUS_NO_SUCH_USER:
        case STATUS_ACCOUNT_RESTRICTION:
        case STATUS_INVALID_LOGON_HOURS:
        case STATUS_INVALID_WORKSTATION:
        case STATUS_PASSWORD_EXPIRED:
        case STATUS_PASSWORD_MUST_CHANGE:
        case STATUS_ACCOUNT_DISABLED:
        case STATUS_ACCOUNT_EXPIRED:
        case STATUS_ACCOUNT_LOCKED_OUT:
        case STATUS_NO_SUCH_LOGON_SESSION:
        case SEC_E_NO_CREDENTIALS:
        case SEC_E_LOGON_DENIED:
        case SEC_E_UNKNOWN_CREDENTIALS:
        case SEC_E_INCOMPLETE_CREDENTIALS:
            return TRUE;
        default:
            return FALSE;
    }
}
