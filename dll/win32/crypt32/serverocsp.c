/*
 * PROJECT:     LiberNT CryptoAPI
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     OCSP answers that a TLS server keeps ready for its own certificate
 * COPYRIGHT:   Copyright 2026 Ahmed ARIF <arif.ing@outlook.com>
 */

#include <stdarg.h>
#include <windef.h>
#include <winbase.h>
#include <wincrypt.h>
#include "crypt32_private.h"

#define SECOND 10000000ULL
#define MINUTE (60 * SECOND)
#define HOUR (60 * MINUTE)

/* Learn, CertOpenServerOcspResponse: defaults of the configuration values */
#define RETRIEVAL_TIMEOUT 15000
#define MAX_BEFORE_NEXT_UPDATE (4 * HOUR)
#define MIN_WAIT MINUTE
#define MAX_WAIT HOUR

typedef struct _OCSP_ANSWER
{
    CERT_SERVER_OCSP_RESPONSE_CONTEXT Context;
    LONG References;
    ULONGLONG NextUpdate;
} OCSP_ANSWER, *POCSP_ANSWER;

typedef struct _OCSP_SERVER
{
    LONG Handles;
    LONG References;
    PCCERT_CHAIN_CONTEXT Chain;
    HANDLE StopEvent;
    SRWLOCK Lock;
    POCSP_ANSWER Answer;
} OCSP_SERVER, *POCSP_SERVER;

static ULONGLONG
CurrentTime(void)
{
    ULARGE_INTEGER Value;
    FILETIME Now;

    GetSystemTimeAsFileTime(&Now);
    Value.LowPart = Now.dwLowDateTime;
    Value.HighPart = Now.dwHighDateTime;
    return Value.QuadPart;
}

static void
ReleaseAnswer(POCSP_ANSWER Answer)
{
    if (Answer && !InterlockedDecrement(&Answer->References))
    {
        LocalFree(Answer->Context.pbEncodedOcspResponse);
        CryptMemFree(Answer);
    }
}

static void
ReleaseServer(POCSP_SERVER Server)
{
    if (InterlockedDecrement(&Server->References))
        return;
    ReleaseAnswer(Server->Answer);
    CertFreeCertificateChain(Server->Chain);
    CloseHandle(Server->StopEvent);
    CryptMemFree(Server);
}

static DWORD
RetrieveAnswer(POCSP_SERVER Server)
{
    const CERT_SIMPLE_CHAIN *Chain = Server->Chain->rgpChain[0];
    POCSP_ANSWER Answer = CryptMemAlloc(sizeof(*Answer)), Old;
    ULARGE_INTEGER NextUpdate;
    CRYPT_DATA_BLOB Data = { 0 };
    FILETIME Time;
    DWORD Error;

    if (!Answer)
        return ERROR_OUTOFMEMORY;
    Error = I_CryptNetRetrieveOcspResponse(Chain->rgpElement[0]->pCertContext, Chain->rgpElement[1]->pCertContext,
                                           RETRIEVAL_TIMEOUT, &Data, &Time);
    if (Error)
    {
        CryptMemFree(Answer);
        return Error;
    }
    NextUpdate.LowPart = Time.dwLowDateTime;
    NextUpdate.HighPart = Time.dwHighDateTime;
    Answer->Context.cbSize = sizeof(Answer->Context);
    Answer->Context.pbEncodedOcspResponse = Data.pbData;
    Answer->Context.cbEncodedOcspResponse = Data.cbData;
    Answer->References = 1;
    Answer->NextUpdate = NextUpdate.QuadPart;
    if (Answer->NextUpdate <= CurrentTime())
    {
        ReleaseAnswer(Answer);
        return CRYPT_E_REVOCATION_OFFLINE;
    }
    AcquireSRWLockExclusive(&Server->Lock);
    Old = Server->Answer;
    Server->Answer = Answer;
    ReleaseSRWLockExclusive(&Server->Lock);
    ReleaseAnswer(Old);
    return ERROR_SUCCESS;
}

/* Only the refresh thread changes the answer while it runs, so it reads it without the lock */
static ULONGLONG
RefreshDelay(const OCSP_SERVER *Server)
{
    const ULONGLONG Now = CurrentTime();
    ULONGLONG Left;

    if (!Server->Answer || Server->Answer->NextUpdate <= Now)
        return 0;
    Left = Server->Answer->NextUpdate - Now;
    return Left - min(Left / 2, MAX_BEFORE_NEXT_UPDATE);
}

static DWORD WINAPI
RefreshThread(PVOID Argument)
{
    POCSP_SERVER Server = Argument;
    ULONGLONG Wait = RefreshDelay(Server), Retry = MIN_WAIT;

    /* A wait is at most one hour long, so that a changed clock is noticed */
    while (WaitForSingleObject(Server->StopEvent, (DWORD)(min(Wait, MAX_WAIT) / 10000)) == WAIT_TIMEOUT)
    {
        if (Wait > MAX_WAIT)
        {
            Wait = RefreshDelay(Server);
            continue;
        }
        if (!RetrieveAnswer(Server))
        {
            Retry = MIN_WAIT;
            Wait = max(RefreshDelay(Server), MIN_WAIT);
        }
        else
        {
            Wait = Retry;
            Retry = min(2 * Retry, MAX_WAIT);
        }
    }
    ReleaseServer(Server);
    FreeLibraryAndExitThread(hInstance, 0);
}

static BOOL
StartRefresh(POCSP_SERVER Server)
{
    HMODULE Self;
    HANDLE Thread;

    /* The thread can outlive the last handle by one retrieval; it keeps the library loaded */
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (PCWSTR)RefreshThread, &Self))
        return FALSE;
    InterlockedIncrement(&Server->References);
    Thread = CreateThread(NULL, 0, RefreshThread, Server, 0, NULL);
    if (!Thread)
    {
        const DWORD Error = GetLastError();

        InterlockedDecrement(&Server->References);
        FreeLibrary(Self);
        SetLastError(Error);
        return FALSE;
    }
    CloseHandle(Thread);
    return TRUE;
}

/* TODO: INFO_NEEDED: what the undocumented open parameters (directory, update callback) do */
HCERT_SERVER_OCSP_RESPONSE WINAPI
CertOpenServerOcspResponse(PCCERT_CHAIN_CONTEXT ChainContext, DWORD Flags, PCERT_SERVER_OCSP_RESPONSE_OPEN_PARA OpenPara)
{
    const CERT_SIMPLE_CHAIN *Chain;
    POCSP_SERVER Server;
    DWORD Error;

    if (!ChainContext || (Flags & ~CERT_SERVER_OCSP_RESPONSE_ASYNC_FLAG) || OpenPara || !ChainContext->cChain ||
        !ChainContext->rgpChain[0]->cElement)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    Chain = ChainContext->rgpChain[0];
    Error = I_CryptNetRetrieveOcspResponse(Chain->rgpElement[0]->pCertContext, NULL, 0, NULL, NULL);
    if (!Error && Chain->cElement < 2)
        Error = CRYPT_E_NO_REVOCATION_CHECK;
    if (Error)
    {
        SetLastError(Error);
        return NULL;
    }
    Server = CryptMemAlloc(sizeof(*Server));
    if (!Server)
    {
        SetLastError(ERROR_OUTOFMEMORY);
        return NULL;
    }
    Server->StopEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!Server->StopEvent)
    {
        CryptMemFree(Server);
        return NULL;
    }
    Server->Handles = Server->References = 1;
    Server->Chain = CertDuplicateCertificateChain(ChainContext);
    Server->Answer = NULL;
    InitializeSRWLock(&Server->Lock);

    /* Learn: a failed first retrieval still gives a handle, and the thread tries again */
    if (!(Flags & CERT_SERVER_OCSP_RESPONSE_ASYNC_FLAG))
        RetrieveAnswer(Server);
    if (!StartRefresh(Server))
    {
        Error = GetLastError();
        ReleaseServer(Server);
        SetLastError(Error);
        return NULL;
    }
    return Server;
}

void WINAPI
CertAddRefServerOcspResponse(HCERT_SERVER_OCSP_RESPONSE Handle)
{
    POCSP_SERVER Server = Handle;

    if (Server)
        InterlockedIncrement(&Server->Handles);
}

void WINAPI
CertCloseServerOcspResponse(HCERT_SERVER_OCSP_RESPONSE Handle, DWORD Flags)
{
    POCSP_SERVER Server = Handle;

    if (Server && !InterlockedDecrement(&Server->Handles))
    {
        SetEvent(Server->StopEvent);
        ReleaseServer(Server);
    }
}

PCCERT_SERVER_OCSP_RESPONSE_CONTEXT WINAPI
CertGetServerOcspResponseContext(HCERT_SERVER_OCSP_RESPONSE Handle, DWORD Flags, LPVOID Reserved)
{
    POCSP_SERVER Server = Handle;
    POCSP_ANSWER Answer;

    if (!Server || Flags || Reserved)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    AcquireSRWLockShared(&Server->Lock);
    Answer = Server->Answer;
    if (Answer && Answer->NextUpdate > CurrentTime())
        InterlockedIncrement(&Answer->References);
    else
        Answer = NULL;
    ReleaseSRWLockShared(&Server->Lock);
    if (!Answer)
    {
        SetLastError(CRYPT_E_REVOCATION_OFFLINE);
        return NULL;
    }
    return &Answer->Context;
}

void WINAPI
CertAddRefServerOcspResponseContext(PCCERT_SERVER_OCSP_RESPONSE_CONTEXT Context)
{
    if (Context)
        InterlockedIncrement(&CONTAINING_RECORD(Context, OCSP_ANSWER, Context)->References);
}

void WINAPI
CertFreeServerOcspResponseContext(PCCERT_SERVER_OCSP_RESPONSE_CONTEXT Context)
{
    if (Context)
        ReleaseAnswer(CONTAINING_RECORD(Context, OCSP_ANSWER, Context));
}
