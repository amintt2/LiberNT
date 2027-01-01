/*
 * PROJECT:     LiberNT Credentials UI
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Authentication buffers that carry a user name and a password
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdarg.h>
#include <stdlib.h>
#include <windef.h>
#include <winbase.h>
#include <winnls.h>
#include <wincred.h>
#include <psdk/ntsecapi.h>

#include "authbuf.h"

#define PACK_VALID_FLAGS (CRED_PACK_PROTECTED_CREDENTIALS | CRED_PACK_WOW_BUFFER | CRED_PACK_GENERIC_CREDENTIALS | \
                          CRED_PACK_ID_PROVIDER_CREDENTIALS)

/* KERB_INTERACTIVE_LOGON as a 32-bit and as a 64-bit caller lays it out; the buffers are offsets */
typedef struct _PACKED_STRING32
{
    USHORT Length;
    USHORT MaximumLength;
    ULONG Buffer;
} PACKED_STRING32;

typedef struct _PACKED_LOGON32
{
    ULONG MessageType;
    PACKED_STRING32 Strings[3];
} PACKED_LOGON32;

typedef struct _PACKED_STRING64
{
    USHORT Length;
    USHORT MaximumLength;
    ULONG Padding;
    ULONGLONG Buffer;
} PACKED_STRING64;

typedef struct _PACKED_LOGON64
{
    ULONG MessageType;
    ULONG Padding;
    PACKED_STRING64 Strings[3];
} PACKED_LOGON64;

C_ASSERT(sizeof(PACKED_LOGON32) == 28);
C_ASSERT(sizeof(PACKED_LOGON64) == 56);

typedef struct _PACKED_TEXT
{
    const BYTE *Text;
    ULONG Chars;
} PACKED_TEXT;

enum { DomainText, UserText, PasswordText, TextCount };

static
BOOL
Fail(
    _In_ DWORD Error)
{
    SetLastError(Error);
    return FALSE;
}

static
VOID
FreeSecret(
    _In_opt_ PWSTR Text)
{
    if (Text)
        SecureZeroMemory(Text, wcslen(Text) * sizeof(WCHAR));
    free(Text);
}

static
BOOL
ReadLayout(
    _In_reads_bytes_(Size) const BYTE *Buffer,
    _In_ ULONG Size,
    _In_ BOOL Wide,
    _Out_writes_(TextCount) PACKED_TEXT *Texts)
{
    ULONG Header = Wide ? sizeof(PACKED_LOGON64) : sizeof(PACKED_LOGON32);
    ULONG Length, Maximum, Index;
    PACKED_LOGON64 Logon64;
    PACKED_LOGON32 Logon32;
    ULONGLONG Offset;

    if (Size < Header)
        return FALSE;
    if (Wide)
        CopyMemory(&Logon64, Buffer, sizeof(Logon64));
    else
        CopyMemory(&Logon32, Buffer, sizeof(Logon32));

    for (Index = 0; Index < TextCount; Index++)
    {
        Length = Wide ? Logon64.Strings[Index].Length : Logon32.Strings[Index].Length;
        Maximum = Wide ? Logon64.Strings[Index].MaximumLength : Logon32.Strings[Index].MaximumLength;
        Offset = Wide ? Logon64.Strings[Index].Buffer : Logon32.Strings[Index].Buffer;

        if (Length > Maximum || Length % sizeof(WCHAR))
            return FALSE;
        if ((Length || Offset) && (Offset < Header || Offset > Size || Length > Size - Offset))
            return FALSE;
        Texts[Index].Text = Buffer + Offset;
        Texts[Index].Chars = Length / sizeof(WCHAR);
    }
    return TRUE;
}

static
BOOL
ReadBuffer(
    _In_reads_bytes_(Size) const BYTE *Buffer,
    _In_ ULONG Size,
    _Out_writes_(TextCount) PACKED_TEXT *Texts)
{
    BOOL Native = sizeof(PVOID) == sizeof(ULONGLONG);
    ULONG Type;

    if (Size < sizeof(Type))
        return FALSE;
    CopyMemory(&Type, Buffer, sizeof(Type));
    if (Type != KerbInteractiveLogon && Type != KerbWorkstationUnlockLogon)
        return FALSE;
    return ReadLayout(Buffer, Size, Native, Texts) || ReadLayout(Buffer, Size, !Native, Texts);
}

static
PWSTR
CopyText(
    _In_ const PACKED_TEXT *Text)
{
    PWSTR Copy = calloc(Text->Chars + 1, sizeof(WCHAR));

    if (Copy)
        CopyMemory(Copy, Text->Text, Text->Chars * sizeof(WCHAR));
    return Copy;
}

static
PWSTR
ProtectPassword(
    _In_ PWSTR Password)
{
    CRED_PROTECTION_TYPE Type;
    DWORD Chars = 0, Length = wcslen(Password) + 1;
    PWSTR Protected;

    if (!CredProtectW(FALSE, Password, Length, NULL, &Chars, &Type) && GetLastError() != ERROR_INSUFFICIENT_BUFFER)
        return NULL;
    if (!(Protected = calloc(Chars + 1, sizeof(WCHAR))))
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    if (CredProtectW(FALSE, Password, Length, Protected, &Chars, &Type))
        return Protected;
    free(Protected);
    return NULL;
}

static
PWSTR
UnprotectPassword(
    _In_ PWSTR Password)
{
    DWORD Chars = 0, Length = wcslen(Password) + 1;
    PWSTR Plain;

    if (!CredUnprotectW(FALSE, Password, Length, NULL, &Chars) && GetLastError() != ERROR_INSUFFICIENT_BUFFER)
    {
        SetLastError(ERROR_NOT_CAPABLE);
        return NULL;
    }
    if (!(Plain = calloc(Chars + 1, sizeof(WCHAR))))
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    if (CredUnprotectW(FALSE, Password, Length, Plain, &Chars))
        return Plain;
    free(Plain);
    SetLastError(ERROR_NOT_CAPABLE);
    return NULL;
}

static
BOOL
IsCertificateName(
    _In_ PCWSTR UserName)
{
    CRED_MARSHAL_TYPE Type;
    PVOID Credential;

    if (!CredUnmarshalCredentialW(UserName, &Type, &Credential))
        return FALSE;
    CredFree(Credential);
    return Type == CertCredential;
}

static
BOOL
WriteBuffer(
    _In_ BOOL Wide,
    _In_reads_(TextCount) const PACKED_TEXT *Texts,
    _Out_writes_bytes_opt_(*Size) BYTE *Buffer,
    _Inout_ DWORD *Size)
{
    ULONG Header = Wide ? sizeof(PACKED_LOGON64) : sizeof(PACKED_LOGON32);
    ULONG Required = Header, Offset = Header, Available = *Size, Bytes, Index;
    PACKED_LOGON64 Logon64 = {KerbInteractiveLogon};
    PACKED_LOGON32 Logon32 = {KerbInteractiveLogon};

    for (Index = 0; Index < TextCount; Index++)
    {
        if (Texts[Index].Chars > UNICODE_STRING_MAX_CHARS)
            return Fail(ERROR_INVALID_PARAMETER);
        Required += Texts[Index].Chars * sizeof(WCHAR);
    }
    *Size = Required;
    if (!Buffer || Available < Required)
        return Fail(ERROR_INSUFFICIENT_BUFFER);

    for (Index = 0; Index < TextCount; Index++)
    {
        Bytes = Texts[Index].Chars * sizeof(WCHAR);
        Logon64.Strings[Index].Length = Logon64.Strings[Index].MaximumLength = Bytes;
        Logon64.Strings[Index].Buffer = Offset;
        Logon32.Strings[Index].Length = Logon32.Strings[Index].MaximumLength = Bytes;
        Logon32.Strings[Index].Buffer = Offset;
        CopyMemory(Buffer + Offset, Texts[Index].Text, Bytes);
        Offset += Bytes;
    }
    if (Wide)
        CopyMemory(Buffer, &Logon64, sizeof(Logon64));
    else
        CopyMemory(Buffer, &Logon32, sizeof(Logon32));
    return TRUE;
}

BOOL
PackAuthStrings(
    _In_ DWORD Flags,
    _In_ BOOL WholeName,
    _In_ PCWSTR UserName,
    _In_ PWSTR Password,
    _Out_writes_bytes_opt_(*Size) PBYTE Buffer,
    _Inout_ DWORD *Size)
{
    BOOL Wide = sizeof(PVOID) == sizeof(ULONGLONG) && !(Flags & CRED_PACK_WOW_BUFFER);
    PCWSTR Separator;
    PWSTR Protected = NULL;
    PACKED_TEXT Texts[TextCount] = {0};
    BOOL Result;

    if (IsCertificateName(UserName))
        return Fail(ERROR_NOT_SUPPORTED);

    Texts[DomainText].Text = Texts[UserText].Text = (const BYTE *)UserName;
    Texts[UserText].Chars = wcslen(UserName);
    if (!WholeName && (Separator = wcschr(UserName, L'\\')))
    {
        Texts[DomainText].Chars = Separator - UserName;
        Texts[UserText].Text = (const BYTE *)(Separator + 1);
        Texts[UserText].Chars = wcslen(Separator + 1);
    }

    if ((Flags & CRED_PACK_PROTECTED_CREDENTIALS) && *Password)
    {
        if (!(Protected = ProtectPassword(Password)))
            return FALSE;
        Password = Protected;
    }
    Texts[PasswordText].Text = (const BYTE *)Password;
    Texts[PasswordText].Chars = wcslen(Password);

    Result = WriteBuffer(Wide, Texts, Buffer, Size);
    free(Protected);
    return Result;
}

BOOL
WINAPI
CredPackAuthenticationBufferW(
    _In_ DWORD dwFlags,
    _In_ LPWSTR pszUserName,
    _In_ LPWSTR pszPassword,
    _Out_writes_bytes_opt_(*pcbPackedCredentials) PBYTE pPackedCredentials,
    _Inout_ DWORD *pcbPackedCredentials)
{
    if (!pszUserName || !pszPassword || !pcbPackedCredentials || (dwFlags & ~PACK_VALID_FLAGS))
        return Fail(ERROR_INVALID_PARAMETER);
    /* TODO: the layouts of generic and of online credentials, the first one is not documented */
    if (dwFlags & (CRED_PACK_GENERIC_CREDENTIALS | CRED_PACK_ID_PROVIDER_CREDENTIALS))
        return Fail(ERROR_NOT_SUPPORTED);
    return PackAuthStrings(dwFlags, FALSE, pszUserName, pszPassword, pPackedCredentials, pcbPackedCredentials);
}

static
BOOL
Unpack(
    _In_ DWORD Flags,
    _In_ PVOID Buffer,
    _In_ DWORD Size,
    _Out_writes_(TextCount) PWSTR *Strings)
{
    PACKED_TEXT Texts[TextCount];
    CRED_PROTECTION_TYPE Type;
    PWSTR Plain;
    ULONG Index;

    ZeroMemory(Strings, TextCount * sizeof(*Strings));
    if (!Buffer || (Flags & ~CRED_PACK_PROTECTED_CREDENTIALS))
        return Fail(ERROR_INVALID_PARAMETER);
    if (!ReadBuffer(Buffer, Size, Texts))
        return Fail(ERROR_NOT_SUPPORTED);

    for (Index = 0; Index < TextCount; Index++)
    {
        if (!(Strings[Index] = CopyText(&Texts[Index])))
        {
            FreeAuthStrings(Strings);
            return Fail(ERROR_NOT_ENOUGH_MEMORY);
        }
    }
    if (!(Flags & CRED_PACK_PROTECTED_CREDENTIALS) || !*Strings[PasswordText] ||
        !CredIsProtectedW(Strings[PasswordText], &Type) || Type == CredUnprotected)
    {
        return TRUE;
    }

    if (!(Plain = UnprotectPassword(Strings[PasswordText])))
    {
        DWORD Error = GetLastError();

        FreeAuthStrings(Strings);
        return Fail(Error);
    }
    FreeSecret(Strings[PasswordText]);
    Strings[PasswordText] = Plain;
    return TRUE;
}

VOID
FreeAuthStrings(
    _Inout_updates_(3) PWSTR *Strings)
{
    ULONG Index;

    for (Index = 0; Index < TextCount; Index++)
    {
        FreeSecret(Strings[Index]);
        Strings[Index] = NULL;
    }
}

BOOL
ReadAuthUserName(
    _In_ LPCVOID Buffer,
    _In_ ULONG Size,
    _Out_writes_(Chars) PWSTR UserName,
    _In_ ULONG Chars)
{
    PWSTR Strings[TextCount];
    BOOL Result;

    if (!Unpack(0, (PVOID)Buffer, Size, Strings))
        return FALSE;
    Result = wcslen(Strings[DomainText]) + 1 + wcslen(Strings[UserText]) < Chars;
    if (Result)
    {
        wcscpy(UserName, Strings[DomainText]);
        if (*UserName)
            wcscat(UserName, L"\\");
        wcscat(UserName, Strings[UserText]);
    }
    FreeAuthStrings(Strings);
    return Result || Fail(ERROR_INVALID_PARAMETER);
}

/* A missing domain needs no room at all */
static
ULONG
RequiredChars(
    _In_ ULONG Index,
    _In_ ULONG Length)
{
    return Index == DomainText && Length == 0 ? 0 : Length + 1;
}

BOOL
WINAPI
CredUnPackAuthenticationBufferW(
    _In_ DWORD dwFlags,
    _In_reads_bytes_(cbAuthBuffer) PVOID pAuthBuffer,
    _In_ DWORD cbAuthBuffer,
    _Out_writes_opt_(*pcchMaxUserName) LPWSTR pszUserName,
    _Inout_opt_ DWORD *pcchMaxUserName,
    _Out_writes_opt_(*pcchMaxDomainName) LPWSTR pszDomainName,
    _Inout_opt_ DWORD *pcchMaxDomainName,
    _Out_writes_opt_(*pcchMaxPassword) LPWSTR pszPassword,
    _Inout_opt_ DWORD *pcchMaxPassword)
{
    PWSTR Strings[TextCount], Outputs[TextCount] = {pszDomainName, pszUserName, pszPassword};
    DWORD *Sizes[TextCount] = {pcchMaxDomainName, pcchMaxUserName, pcchMaxPassword};
    ULONG Required[TextCount], Index;
    BOOL Fits = TRUE;

    if (!Unpack(dwFlags, pAuthBuffer, cbAuthBuffer, Strings))
        return FALSE;

    for (Index = 0; Index < TextCount; Index++)
    {
        Required[Index] = RequiredChars(Index, wcslen(Strings[Index]));
        if (Sizes[Index] && Required[Index] && (!Outputs[Index] || *Sizes[Index] < Required[Index]))
            Fits = FALSE;
    }
    for (Index = 0; Index < TextCount; Index++)
    {
        if (!Sizes[Index])
            continue;
        if (Fits && Outputs[Index] && *Sizes[Index])
            CopyMemory(Outputs[Index], Strings[Index], (wcslen(Strings[Index]) + 1) * sizeof(WCHAR));
        *Sizes[Index] = Required[Index];
    }
    FreeAuthStrings(Strings);
    return Fits || Fail(ERROR_INSUFFICIENT_BUFFER);
}

PWSTR
AnsiToWide(
    _In_opt_ PCSTR Text)
{
    PWSTR Wide;
    int Chars;

    if (!Text || !(Chars = MultiByteToWideChar(CP_ACP, 0, Text, -1, NULL, 0)))
        return NULL;
    if ((Wide = calloc(Chars, sizeof(WCHAR))))
        MultiByteToWideChar(CP_ACP, 0, Text, -1, Wide, Chars);
    return Wide;
}

BOOL
WINAPI
CredPackAuthenticationBufferA(
    _In_ DWORD dwFlags,
    _In_ LPSTR pszUserName,
    _In_ LPSTR pszPassword,
    _Out_writes_bytes_opt_(*pcbPackedCredentials) PBYTE pPackedCredentials,
    _Inout_ DWORD *pcbPackedCredentials)
{
    PWSTR User, Password;
    BOOL Result = FALSE;
    DWORD Error;

    if (!pszUserName || !pszPassword)
        return Fail(ERROR_INVALID_PARAMETER);
    User = AnsiToWide(pszUserName);
    Password = AnsiToWide(pszPassword);
    if (User && Password)
    {
        Result = CredPackAuthenticationBufferW(dwFlags, User, Password, pPackedCredentials, pcbPackedCredentials);
        Error = GetLastError();
    }
    else
    {
        Error = ERROR_NOT_ENOUGH_MEMORY;
    }
    free(User);
    FreeSecret(Password);
    return Result || Fail(Error);
}

BOOL
WINAPI
CredUnPackAuthenticationBufferA(
    _In_ DWORD dwFlags,
    _In_reads_bytes_(cbAuthBuffer) PVOID pAuthBuffer,
    _In_ DWORD cbAuthBuffer,
    _Out_writes_opt_(*pcchlMaxUserName) LPSTR pszUserName,
    _Inout_opt_ DWORD *pcchlMaxUserName,
    _Out_writes_opt_(*pcchMaxDomainName) LPSTR pszDomainName,
    _Inout_opt_ DWORD *pcchMaxDomainName,
    _Out_writes_opt_(*pcchMaxPassword) LPSTR pszPassword,
    _Inout_opt_ DWORD *pcchMaxPassword)
{
    PSTR Outputs[TextCount] = {pszDomainName, pszUserName, pszPassword};
    DWORD *Sizes[TextCount] = {pcchMaxDomainName, pcchlMaxUserName, pcchMaxPassword};
    ULONG Required[TextCount], Index, Bytes;
    PWSTR Strings[TextCount];
    BOOL Fits = TRUE;

    if (!Unpack(dwFlags, pAuthBuffer, cbAuthBuffer, Strings))
        return FALSE;

    for (Index = 0; Index < TextCount; Index++)
    {
        Bytes = WideCharToMultiByte(CP_ACP, 0, Strings[Index], -1, NULL, 0, NULL, NULL);
        Required[Index] = RequiredChars(Index, Bytes - 1);
        if (Sizes[Index] && Required[Index] && (!Outputs[Index] || *Sizes[Index] < Required[Index]))
            Fits = FALSE;
    }
    for (Index = 0; Index < TextCount; Index++)
    {
        if (!Sizes[Index])
            continue;
        if (Fits && Outputs[Index] && *Sizes[Index])
            WideCharToMultiByte(CP_ACP, 0, Strings[Index], -1, Outputs[Index], *Sizes[Index], NULL, NULL);
        *Sizes[Index] = Required[Index];
    }
    FreeAuthStrings(Strings);
    return Fits || Fail(ERROR_INSUFFICIENT_BUFFER);
}
