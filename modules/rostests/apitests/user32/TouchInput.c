/*
 * PROJECT:     LiberNT API Tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests WM_TOUCH, GetTouchInputInfo and CloseTouchInputHandle
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include "touchhelp.h"

static LONG Messages;
static LONG Gestures;
static UINT Counts[16];
static TOUCHINPUT Inputs[16][2];
static BOOL KeepHandle;
static HTOUCHINPUT LastHandle;

static LRESULT CALLBACK
TouchProc(HWND Window, UINT Message, WPARAM wParam, LPARAM lParam)
{
    if (Message == WM_GESTURE)
        Gestures++;
    if (Message != WM_TOUCH || Messages >= (LONG)RTL_NUMBER_OF(Inputs))
        return DefWindowProcW(Window, Message, wParam, lParam);

    LastHandle = (HTOUCHINPUT)lParam;
    Counts[Messages] = LOWORD(wParam);
    ok(GetTouchInputInfo(LastHandle, 2, Inputs[Messages], sizeof(TOUCHINPUT)), "GetTouchInputInfo failed with %lu\n", GetLastError());
    Messages++;
    if (KeepHandle)
        return 0;
    return DefWindowProcW(Window, Message, wParam, lParam);
}

static VOID
CheckInput(ULONG Line, LONG Index, UINT Entry, LONG X, LONG Y, DWORD Flags)
{
    const TOUCHINPUT *Input = &Inputs[Index][Entry];

    ok(Input->x == X * 100 && Input->y == Y * 100, "Line %lu: position (%ld,%ld)\n", Line, Input->x, Input->y);
    ok((Input->dwFlags & (TOUCHEVENTF_DOWN | TOUCHEVENTF_MOVE | TOUCHEVENTF_UP | TOUCHEVENTF_PRIMARY)) == Flags,
       "Line %lu: flags 0x%lx\n", Line, Input->dwFlags);
}
#define CHECK_INPUT(...) CheckInput(__LINE__, __VA_ARGS__)

START_TEST(TouchInput)
{
    TOUCHINPUT Input[2];
    HWND Window;

    SetLastError(0xdeadbeef);
    ok_int(GetTouchInputInfo(NULL, 1, Input, sizeof(TOUCHINPUT)), FALSE);
    ok_err(ERROR_INVALID_HANDLE);
    SetLastError(0xdeadbeef);
    ok_int(CloseTouchInputHandle(NULL), FALSE);
    ok_err(ERROR_INVALID_HANDLE);

    if (!InitializeTouchInjection(2, TOUCH_FEEDBACK_NONE))
    {
        skip("No touch injection, error %lu\n", GetLastError());
        return;
    }
    Window = TouchCreateWindow(L"TouchInputTest", TouchProc, 0);
    if (!Window)
        return;
    ok(RegisterTouchWindow(Window, TWF_WANTPALM), "RegisterTouchWindow failed with %lu\n", GetLastError());
    TouchDrain();

    KeepHandle = TRUE;
    ok(TouchOne(0, 200, 210, POINTER_FLAG_DOWN | TOUCH_ON), "Injection failed with %lu\n", GetLastError());
    TouchPump(&Messages, 1);
    ok_long(Messages, 1);
    ok_int(Counts[0], 1);
    CHECK_INPUT(0, 0, 200, 210, TOUCHEVENTF_DOWN | TOUCHEVENTF_PRIMARY);
    ok(Inputs[0][0].dwMask & TOUCHINPUTMASKF_TIMEFROMSYSTEM, "Mask 0x%lx\n", Inputs[0][0].dwMask);

    /* The handle lives until it is closed */
    SetLastError(0xdeadbeef);
    ok_int(GetTouchInputInfo(LastHandle, 1, Input, sizeof(TOUCHINPUT) - 1), FALSE);
    ok_err(ERROR_INVALID_PARAMETER);
    ok_int(GetTouchInputInfo(LastHandle, 1, Input, sizeof(TOUCHINPUT)), TRUE);
    ok_int(CloseTouchInputHandle(LastHandle), TRUE);
    SetLastError(0xdeadbeef);
    ok_int(GetTouchInputInfo(LastHandle, 1, Input, sizeof(TOUCHINPUT)), FALSE);
    ok_err(ERROR_INVALID_HANDLE);
    ok_int(CloseTouchInputHandle(LastHandle), FALSE);

    KeepHandle = FALSE;
    TouchOne(0, 220, 230, POINTER_FLAG_UPDATE | TOUCH_ON);
    TouchPump(&Messages, 2);
    ok_long(Messages, 2);
    CHECK_INPUT(1, 0, 220, 230, TOUCHEVENTF_MOVE | TOUCHEVENTF_PRIMARY);
    ok_long(Inputs[1][0].dwID, Inputs[0][0].dwID);
    /* DefWindowProc closed it */
    ok_int(GetTouchInputInfo(LastHandle, 1, Input, sizeof(TOUCHINPUT)), FALSE);

    TouchOne(0, 220, 230, POINTER_FLAG_UP);
    TouchPump(&Messages, 3);
    ok_long(Messages, 3);
    CHECK_INPUT(2, 0, 220, 230, TOUCHEVENTF_UP | TOUCHEVENTF_PRIMARY);
    ok(!(Inputs[2][0].dwFlags & TOUCHEVENTF_INRANGE), "Flags 0x%lx\n", Inputs[2][0].dwFlags);

    /* One message has all contacts of a frame */
    Messages = 0;
    TouchTwo(200, 200, POINTER_FLAG_DOWN | TOUCH_ON, 300, 200, POINTER_FLAG_DOWN | TOUCH_ON);
    TouchPump(&Messages, 1);
    ok_long(Messages, 1);
    ok_int(Counts[0], 2);
    CHECK_INPUT(0, 0, 200, 200, TOUCHEVENTF_DOWN | TOUCHEVENTF_PRIMARY);
    CHECK_INPUT(0, 1, 300, 200, TOUCHEVENTF_DOWN);
    ok(Inputs[0][0].dwID != Inputs[0][1].dwID, "Both contacts have the id %lu\n", Inputs[0][0].dwID);
    TouchTwo(200, 200, POINTER_FLAG_UP, 300, 200, POINTER_FLAG_UP);
    TouchPump(&Messages, 2);
    ok_long(Messages, 2);
    ok_int(Counts[1], 2);

    ok_long(Gestures, 0);
    DestroyWindow(Window);
    TouchDrain();
}
