/*
 * PROJECT:     LiberNT user32
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Seldom used options of windows and messages
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <user32.h>

#define DEFAULT_FLASH_TIME 100
#define MAXIMUM_FLASH_TIME 500

BOOL
WINAPI
ShutdownBlockReasonCreate(
    _In_ HWND hWnd,
    _In_ LPCWSTR pwszReason)
{
    WCHAR Reason[MAX_STR_BLOCKREASON + 1];
    UNICODE_STRING String;

    if (pwszReason == NULL)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    lstrcpynW(Reason, pwszReason, RTL_NUMBER_OF(Reason));
    RtlInitUnicodeString(&String, Reason);
    return NtUserShutdownBlockReasonCreate(hWnd, &String);
}

BOOL
WINAPI
ShutdownBlockReasonDestroy(
    _In_ HWND hWnd)
{
    return NtUserShutdownReasonDestroy(hWnd);
}

BOOL
WINAPI
ShutdownBlockReasonQuery(
    _In_ HWND hWnd,
    _Out_writes_opt_(*pcchBuff) LPWSTR pwszBuff,
    _Inout_ DWORD *pcchBuff)
{
    return NtUserShutdownBlockReasonQuery(hWnd, pwszBuff, pcchBuff);
}

BOOL
WINAPI
GetWindowFeedbackSetting(
    _In_ HWND hwnd,
    _In_ FEEDBACK_TYPE feedback,
    _In_ DWORD dwFlags,
    _Inout_ UINT32 *pSize,
    _Out_writes_bytes_opt_(*pSize) VOID *config)
{
    return NtUserGetWindowFeedbackSetting(hwnd, feedback, dwFlags, pSize, config);
}

BOOL
WINAPI
SetWindowFeedbackSetting(
    _In_ HWND hwnd,
    _In_ FEEDBACK_TYPE feedback,
    _In_ DWORD dwFlags,
    _In_ UINT32 size,
    _In_reads_bytes_opt_(size) const VOID *configuration)
{
    return NtUserSetWindowFeedbackSetting(hwnd, feedback, dwFlags, size, configuration);
}

BOOL
WINAPI
RegisterForTooltipDismissNotification(
    _In_ HWND hWnd,
    _In_ TOOLTIP_DISMISS_FLAGS tdFlags)
{
    return NtUserRegisterForTooltipDismissNotification(hWnd, tdFlags);
}

BOOL
WINAPI
SetAdditionalForegroundBoostProcesses(
    _In_ HWND topLevelWindow,
    _In_ DWORD processHandleCount,
    _In_reads_opt_(processHandleCount) HANDLE *processHandleArray)
{
    return NtUserSetAdditionalForegroundBoostProcesses(topLevelWindow, processHandleCount, processHandleArray);
}

BOOL
WINAPI
IsWow64Message(VOID)
{
    return (GetWin32ClientInfo()->CI_flags & CI_ROS_WOW64MESSAGE) != 0;
}

/* Touch input is not predicted, so the position of the message is the measured one */
DWORD
WINAPI
GetUnpredictedMessagePos(VOID)
{
    return GetMessagePos();
}

static
BOOL
InvertForAMoment(
    _In_opt_ HWND Window,
    _In_ DWORD Time)
{
    HDC Dc = Window ? GetWindowDC(Window) : GetDC(NULL);
    RECT Rect;

    if (Dc == NULL)
        return FALSE;
    if (Window != NULL)
    {
        GetWindowRect(Window, &Rect);
        OffsetRect(&Rect, -Rect.left, -Rect.top);
    }
    else
    {
        SetRect(&Rect, 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
    }
    if (Time == 0)
        Time = DEFAULT_FLASH_TIME;
    InvertRect(Dc, &Rect);
    GdiFlush();
    Sleep(min(Time, MAXIMUM_FLASH_TIME));
    InvertRect(Dc, &Rect);
    ReleaseDC(Window, Dc);
    return TRUE;
}

BOOL
WINAPI
SoundSentry(VOID)
{
    FLASHWINFO Flash = { sizeof(Flash), GetForegroundWindow(), FLASHW_CAPTION, 2, 0 };
    SOUNDSENTRYW Sentry = { sizeof(Sentry) };

    if (!SystemParametersInfoW(SPI_GETSOUNDSENTRY, sizeof(Sentry), &Sentry, 0))
        return FALSE;
    if (!(Sentry.dwFlags & SSF_SOUNDSENTRYON) || Sentry.iWindowsEffect == SSWF_NONE)
        return TRUE;

    switch (Sentry.iWindowsEffect)
    {
        case SSWF_TITLE:
            if (Flash.hwnd == NULL)
                return FALSE;
            FlashWindowEx(&Flash);
            return TRUE;

        case SSWF_WINDOW:
            return Flash.hwnd != NULL && InvertForAMoment(Flash.hwnd, Sentry.iWindowsEffectMSec);

        case SSWF_DISPLAY:
            return InvertForAMoment(NULL, Sentry.iWindowsEffectMSec);
    }

    SetLastError(ERROR_NOT_SUPPORTED);
    return FALSE;
}
