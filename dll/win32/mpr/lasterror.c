/*
 * PROJECT:     LiberNT Multiple Provider Router
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Errors that network providers report
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"

#include <winnls.h>

#include "wnetpriv.h"

typedef struct _PROVIDER_ERROR
{
    DWORD Code;
    LPWSTR Text;
    LPWSTR Provider;
} PROVIDER_ERROR;

static DWORD ErrorSlot = TLS_OUT_OF_INDEXES;

static void FreeError(PROVIDER_ERROR *Error)
{
    if (!Error)
        return;
    free(Error->Text);
    free(Error->Provider);
    free(Error);
}

BOOL errorInit(void)
{
    ErrorSlot = TlsAlloc();
    return ErrorSlot != TLS_OUT_OF_INDEXES;
}

void errorThreadDetach(void)
{
    FreeError(TlsGetValue(ErrorSlot));
    TlsSetValue(ErrorSlot, NULL);
}

void errorFree(void)
{
    errorThreadDetach();
    TlsFree(ErrorSlot);
    ErrorSlot = TLS_OUT_OF_INDEXES;
}

LPWSTR strdupFromAnsi(LPCSTR String)
{
    LPWSTR Wide;
    int Length;

    if (!String)
        return NULL;
    Length = MultiByteToWideChar(CP_ACP, 0, String, -1, NULL, 0);
    Wide = malloc(Length * sizeof(WCHAR));
    if (Wide)
        MultiByteToWideChar(CP_ACP, 0, String, -1, Wide, Length);
    return Wide;
}

VOID WINAPI WNetSetLastErrorW(DWORD err, LPWSTR lpError, LPWSTR lpProviders)
{
    PROVIDER_ERROR *Error = calloc(1, sizeof(*Error));

    if (!Error)
        return;
    Error->Code = err;
    if (lpError)
        Error->Text = _wcsdup(lpError);
    if (lpProviders)
        Error->Provider = _wcsdup(lpProviders);

    FreeError(TlsGetValue(ErrorSlot));
    if (!TlsSetValue(ErrorSlot, Error))
        FreeError(Error);
}

VOID WINAPI WNetSetLastErrorA(DWORD err, LPSTR lpError, LPSTR lpProviders)
{
    LPWSTR Text = strdupFromAnsi(lpError);
    LPWSTR Provider = strdupFromAnsi(lpProviders);

    WNetSetLastErrorW(err, Text, Provider);
    free(Text);
    free(Provider);
}

DWORD WINAPI WNetGetLastErrorW(LPDWORD lpError, LPWSTR lpErrorBuf, DWORD nErrorBufSize, LPWSTR lpNameBuf, DWORD nNameBufSize)
{
    const PROVIDER_ERROR *Error;

    if (!lpError || !lpErrorBuf || !nErrorBufSize || !lpNameBuf || !nNameBufSize)
    {
        SetLastError(ERROR_INVALID_ADDRESS);
        return ERROR_INVALID_ADDRESS;
    }

    Error = TlsGetValue(ErrorSlot);
    *lpError = Error ? Error->Code : NO_ERROR;
    lstrcpynW(lpErrorBuf, Error && Error->Text ? Error->Text : L"", nErrorBufSize);
    lstrcpynW(lpNameBuf, Error && Error->Provider ? Error->Provider : L"", nNameBufSize);
    return NO_ERROR;
}

static BOOL CopyToAnsi(LPCWSTR Source, LPSTR Target, DWORD Size)
{
    int Length = WideCharToMultiByte(CP_ACP, 0, Source, -1, NULL, 0, NULL, NULL);
    LPSTR Ansi = malloc(Length);

    if (!Ansi)
        return FALSE;
    WideCharToMultiByte(CP_ACP, 0, Source, -1, Ansi, Length, NULL, NULL);
    lstrcpynA(Target, Ansi, Size);
    free(Ansi);
    return TRUE;
}

DWORD WINAPI WNetGetLastErrorA(LPDWORD lpError, LPSTR lpErrorBuf, DWORD nErrorBufSize, LPSTR lpNameBuf, DWORD nNameBufSize)
{
    const PROVIDER_ERROR *Error;

    if (!lpError || !lpErrorBuf || !nErrorBufSize || !lpNameBuf || !nNameBufSize)
    {
        SetLastError(ERROR_INVALID_ADDRESS);
        return ERROR_INVALID_ADDRESS;
    }

    Error = TlsGetValue(ErrorSlot);
    *lpError = Error ? Error->Code : NO_ERROR;
    if (!CopyToAnsi(Error && Error->Text ? Error->Text : L"", lpErrorBuf, nErrorBufSize) ||
        !CopyToAnsi(Error && Error->Provider ? Error->Provider : L"", lpNameBuf, nNameBufSize))
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return ERROR_NOT_ENOUGH_MEMORY;
    }
    return NO_ERROR;
}
