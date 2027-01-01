/*
 * PROJECT:     LiberNT API Tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Helpers that inject touch contacts into a window and collect messages
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#define TOUCH_WAIT 5000
#define TOUCH_ON (POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT)

static inline VOID
TouchContact(POINTER_TOUCH_INFO *Touch, UINT32 Id, LONG X, LONG Y, POINTER_FLAGS Flags)
{
    ZeroMemory(Touch, sizeof(*Touch));
    Touch->pointerInfo.pointerType = PT_TOUCH;
    Touch->pointerInfo.pointerId = Id;
    Touch->pointerInfo.ptPixelLocation.x = X;
    Touch->pointerInfo.ptPixelLocation.y = Y;
    Touch->pointerInfo.pointerFlags = Flags;
}

static inline BOOL
TouchOne(UINT32 Id, LONG X, LONG Y, POINTER_FLAGS Flags)
{
    POINTER_TOUCH_INFO Touch;

    TouchContact(&Touch, Id, X, Y, Flags);
    return InjectTouchInput(1, &Touch);
}

static inline BOOL
TouchTwo(LONG X1, LONG Y1, POINTER_FLAGS Flags1, LONG X2, LONG Y2, POINTER_FLAGS Flags2)
{
    POINTER_TOUCH_INFO Touch[2];

    TouchContact(&Touch[0], 0, X1, Y1, Flags1);
    TouchContact(&Touch[1], 1, X2, Y2, Flags2);
    return InjectTouchInput(2, Touch);
}

static inline VOID
TouchDrain(VOID)
{
    MSG Msg;

    while (PeekMessageW(&Msg, NULL, 0, 0, PM_REMOVE))
        DispatchMessageW(&Msg);
}

/* Dispatches messages until the counter has the expected value. The limit only ends a failing test. */
static inline VOID
TouchPump(const volatile LONG *Counter, LONG Expected)
{
    DWORD Start = GetTickCount();

    TouchDrain();
    while (*Counter < Expected && GetTickCount() - Start < TOUCH_WAIT)
    {
        MsgWaitForMultipleObjects(0, NULL, FALSE, 100, QS_ALLINPUT);
        TouchDrain();
    }
}

static inline HWND
TouchCreateWindow(LPCWSTR Name, WNDPROC Proc, DWORD Style)
{
    WNDCLASSW Class = { 0 };
    HWND Window;

    Class.lpfnWndProc = Proc;
    Class.hInstance = GetModuleHandleW(NULL);
    Class.lpszClassName = Name;
    RegisterClassW(&Class);
    Window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, Name, Name, WS_POPUP | WS_VISIBLE | Style, 100, 100, 400, 400,
                             NULL, NULL, Class.hInstance, NULL);
    ok(Window != NULL, "CreateWindowExW failed with %lu\n", GetLastError());
    return Window;
}
