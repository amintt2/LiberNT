/*
 * PROJECT:     LiberNT KernelBase
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Completion of the first run experience and customer experience program choice
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <windows.h>

#define SETUP_KEY L"SYSTEM\\Setup"
#define RETRY_INTERVAL (-5LL * 10000000)

typedef VOID (CALLBACK *OOBE_COMPLETED_CALLBACK)(PVOID CallbackContext);

typedef struct _OOBE_WAIT
{
    OOBE_COMPLETED_CALLBACK Callback;
    PVOID Context;
    PTP_WAIT Wait;
    HANDLE Event;
    HKEY Key;
    volatile LONG Closing;
    volatile LONG CallbackThread;
    BOOL FreeAfterCallback;
} OOBE_WAIT, *POOBE_WAIT;

static
BOOL
ReadFlag(
    _In_ PCWSTR Key,
    _In_ PCWSTR Name,
    _Out_ PDWORD Value)
{
    DWORD Size = sizeof(*Value);

    *Value = 0;
    return RegGetValueW(HKEY_LOCAL_MACHINE, Key, Name, RRF_RT_REG_DWORD, NULL, Value, &Size) == ERROR_SUCCESS;
}

static
BOOL
IsSetupOver(VOID)
{
    DWORD Setup, FirstRun;

    ReadFlag(SETUP_KEY, L"SystemSetupInProgress", &Setup);
    ReadFlag(SETUP_KEY, L"OOBEInProgress", &FirstRun);
    return Setup == 0 && FirstRun == 0;
}

static
VOID
FreeWait(
    _In_ POOBE_WAIT Wait)
{
    if (Wait->Wait != NULL)
        CloseThreadpoolWait(Wait->Wait);
    if (Wait->Key != NULL)
        RegCloseKey(Wait->Key);
    if (Wait->Event != NULL)
        CloseHandle(Wait->Event);
    HeapFree(GetProcessHeap(), 0, Wait);
}

static
VOID
CALLBACK
SetupKeyChanged(
    _Inout_ PTP_CALLBACK_INSTANCE Instance,
    _Inout_opt_ PVOID Context,
    _Inout_ PTP_WAIT PoolWait,
    _In_ TP_WAIT_RESULT WaitResult)
{
    POOBE_WAIT Wait = Context;
    LARGE_INTEGER Retry;
    LONG Error;

    if (Wait->Closing)
        return;

    /* Asked for before the values are read, so that no change is missed */
    Error = RegNotifyChangeKeyValue(Wait->Key, FALSE, REG_NOTIFY_CHANGE_LAST_SET | REG_NOTIFY_THREAD_AGNOSTIC,
                                    Wait->Event, TRUE);
    if (!IsSetupOver())
    {
        Retry.QuadPart = RETRY_INTERVAL;
        SetThreadpoolWait(PoolWait, Wait->Event, Error == ERROR_SUCCESS ? NULL : (PFILETIME)&Retry);
        return;
    }

    InterlockedExchange(&Wait->CallbackThread, GetCurrentThreadId());
    Wait->Callback(Wait->Context);
    InterlockedExchange(&Wait->CallbackThread, 0);
    if (Wait->FreeAfterCallback)
        FreeWait(Wait);
}

BOOL
WINAPI
OOBEComplete(
    _Out_ PBOOL isOOBEComplete)
{
    if (isOOBEComplete == NULL)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    *isOOBEComplete = IsSetupOver();
    return TRUE;
}

BOOL
WINAPI
RegisterWaitUntilOOBECompleted(
    _In_ OOBE_COMPLETED_CALLBACK OOBECompletedCallback,
    _In_opt_ PVOID CallbackContext,
    _Out_ PVOID *WaitHandle)
{
    POOBE_WAIT Wait;
    LONG Error;

    if (OOBECompletedCallback == NULL || WaitHandle == NULL)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    *WaitHandle = NULL;
    if (IsSetupOver())
    {
        SetLastError(ERROR_INVALID_STATE);
        return FALSE;
    }

    Wait = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*Wait));
    if (Wait == NULL)
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    Wait->Callback = OOBECompletedCallback;
    Wait->Context = CallbackContext;

    Error = RegOpenKeyExW(HKEY_LOCAL_MACHINE, SETUP_KEY, 0, KEY_NOTIFY, &Wait->Key);
    if (Error == ERROR_SUCCESS)
    {
        /* Signalled, so the first callback asks for the notification */
        Wait->Event = CreateEventW(NULL, FALSE, TRUE, NULL);
        if (Wait->Event != NULL)
            Wait->Wait = CreateThreadpoolWait(SetupKeyChanged, Wait, NULL);
        if (Wait->Wait == NULL)
            Error = GetLastError();
    }
    if (Error != ERROR_SUCCESS)
    {
        FreeWait(Wait);
        SetLastError(Error);
        return FALSE;
    }

    *WaitHandle = Wait;
    SetThreadpoolWait(Wait->Wait, Wait->Event, NULL);
    return TRUE;
}

BOOL
WINAPI
UnregisterWaitUntilOOBECompleted(
    _In_ PVOID WaitHandle)
{
    POOBE_WAIT Wait = WaitHandle;

    if (Wait == NULL)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if ((DWORD)Wait->CallbackThread == GetCurrentThreadId())
    {
        Wait->FreeAfterCallback = TRUE;
        return TRUE;
    }

    /* A callback that runs now may still set the wait again; one that starts later sees the flag */
    InterlockedExchange(&Wait->Closing, TRUE);
    WaitForThreadpoolWaitCallbacks(Wait->Wait, FALSE);
    SetThreadpoolWait(Wait->Wait, NULL, NULL);
    WaitForThreadpoolWaitCallbacks(Wait->Wait, TRUE);
    FreeWait(Wait);
    return TRUE;
}

BOOL
WINAPI
CeipIsOptedIn(VOID)
{
    DWORD Value;

    if (!ReadFlag(L"Software\\Policies\\Microsoft\\SQMClient\\Windows", L"CEIPEnable", &Value))
        ReadFlag(L"Software\\Microsoft\\SQMClient\\Windows", L"CEIPEnable", &Value);
    return Value == 1;
}
