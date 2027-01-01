/*
 * PROJECT:     LiberNT API Tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests WM_GESTURE, WM_GESTURENOTIFY, GetGestureInfo and the gesture configuration
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include "touchhelp.h"

static LONG Messages, Ends, Notifies, Wheels;
static WPARAM WheelData;
static GESTUREINFO Infos[32];
static BOOL Handle;
static HGESTUREINFO LastHandle;

static LRESULT CALLBACK
GestureProc(HWND Window, UINT Message, WPARAM wParam, LPARAM lParam)
{
    switch (Message)
    {
        case WM_GESTURENOTIFY:
            Notifies++;
            ok_int(((GESTURENOTIFYSTRUCT *)lParam)->cbSize, sizeof(GESTURENOTIFYSTRUCT));
            ok(((GESTURENOTIFYSTRUCT *)lParam)->hwndTarget == Window, "Wrong target\n");
            break;

        case WM_MOUSEWHEEL:
            Wheels++;
            WheelData = wParam;
            return 0;

        case WM_GESTURE:
            if (Messages >= (LONG)RTL_NUMBER_OF(Infos))
                break;
            LastHandle = (HGESTUREINFO)lParam;
            Infos[Messages].cbSize = sizeof(GESTUREINFO);
            ok(GetGestureInfo(LastHandle, &Infos[Messages]), "GetGestureInfo failed with %lu\n", GetLastError());
            ok(Infos[Messages].hwndTarget == Window, "Wrong target\n");
            ok_int(Infos[Messages].cbExtraArgs, 0);
            if (Infos[Messages].dwID == GID_END)
                Ends++;
            Messages++;
            if (!Handle)
                break;
            ok_int(CloseGestureInfoHandle(LastHandle), TRUE);
            return 0;
    }
    return DefWindowProcW(Window, Message, wParam, lParam);
}

static VOID
Reset(VOID)
{
    TouchDrain();
    Messages = Ends = Notifies = Wheels = 0;
    ZeroMemory(Infos, sizeof(Infos));
}

static VOID
CheckInfo(ULONG Line, LONG Index, DWORD Id, DWORD Flags, LONG X, LONG Y)
{
    const GESTUREINFO *Info = &Infos[Index];

    ok(Index < Messages, "Line %lu: only %ld messages\n", Line, Messages);
    ok(Info->dwID == Id && Info->dwFlags == Flags && Info->ptsLocation.x == X && Info->ptsLocation.y == Y,
       "Line %lu: gesture %lu 0x%lx (%d,%d)\n", Line, Info->dwID, Info->dwFlags, Info->ptsLocation.x, Info->ptsLocation.y);
}
#define CHECK_INFO(...) CheckInfo(__LINE__, __VA_ARGS__)

static VOID
CheckConfig(ULONG Line, HWND Window, DWORD Id, DWORD Want)
{
    GESTURECONFIG Config = { Id, 0xdead, 0xdead };
    UINT Count = 1;

    ok(GetGestureConfig(Window, 0, 0, &Count, &Config, sizeof(Config)), "Line %lu: error %lu\n", Line, GetLastError());
    ok(Config.dwWant == Want, "Line %lu: gesture %lu has 0x%lx\n", Line, Id, Config.dwWant);
    ok(!(Config.dwWant & Config.dwBlock), "Line %lu: want 0x%lx, block 0x%lx\n", Line, Config.dwWant, Config.dwBlock);
}
#define CHECK_CONFIG(...) CheckConfig(__LINE__, __VA_ARGS__)

static VOID
Test_Config(HWND Window)
{
    GESTURECONFIG Pan = { GID_PAN, GC_PAN | GC_PAN_WITH_SINGLE_FINGER_VERTICALLY,
                          GC_PAN_WITH_SINGLE_FINGER_HORIZONTALLY | GC_PAN_WITH_GUTTER | GC_PAN_WITH_INERTIA };
    GESTURECONFIG All = { 0, GC_ALLGESTURES, 0 }, None = { 0, 0, GC_ALLGESTURES };
    GESTURECONFIG Mixed[2] = { { 0, GC_ALLGESTURES, 0 }, { GID_ZOOM, GC_ZOOM, 0 } };
    GESTURECONFIG Unknown = { 99, 1, 0 };
    UINT Count = 1;

    /* Rotation is off until a program asks for it */
    CHECK_CONFIG(Window, GID_ZOOM, GC_ZOOM);
    CHECK_CONFIG(Window, GID_ROTATE, 0);

    ok_int(SetGestureConfig(Window, 0, 1, &Pan, sizeof(Pan)), TRUE);
    CHECK_CONFIG(Window, GID_PAN, GC_PAN | GC_PAN_WITH_SINGLE_FINGER_VERTICALLY);
    CHECK_CONFIG(Window, GID_ZOOM, GC_ZOOM);
    ok_int(SetGestureConfig(Window, 0, 1, &None, sizeof(None)), TRUE);
    CHECK_CONFIG(Window, GID_PAN, 0);
    CHECK_CONFIG(Window, GID_ZOOM, 0);
    CHECK_CONFIG(Window, GID_TWOFINGERTAP, 0);
    ok_int(SetGestureConfig(Window, 0, 1, &All, sizeof(All)), TRUE);
    CHECK_CONFIG(Window, GID_ROTATE, GC_ROTATE);
    CHECK_CONFIG(Window, GID_PRESSANDTAP, GC_PRESSANDTAP);

    SetLastError(0xdeadbeef);
    ok_int(SetGestureConfig(Window, 0, 1, &All, sizeof(All) - 1), FALSE);
    ok_err(ERROR_INVALID_PARAMETER);
    ok_int(SetGestureConfig(Window, 0, 2, Mixed, sizeof(Mixed[0])), FALSE);
    ok_int(SetGestureConfig(Window, 0, 1, &Unknown, sizeof(Unknown)), FALSE);
    SetLastError(0xdeadbeef);
    ok_int(GetGestureConfig(Window, 0, 0, &Count, &All, sizeof(All) + 1), FALSE);
    ok_err(ERROR_INVALID_PARAMETER);
}

static VOID
Test_Pan(VOID)
{
    GESTUREINFO Info = { sizeof(Info) };

    Reset();
    Handle = TRUE;
    TouchOne(0, 200, 300, POINTER_FLAG_DOWN | TOUCH_ON);
    TouchPump(&Notifies, 1);
    ok_long(Notifies, 1);
    TouchOne(0, 200, 270, POINTER_FLAG_UPDATE | TOUCH_ON);
    TouchPump(&Messages, 3);
    TouchOne(0, 200, 240, POINTER_FLAG_UPDATE | TOUCH_ON);
    TouchPump(&Messages, 4);
    TouchOne(0, 200, 240, POINTER_FLAG_UP);
    TouchPump(&Ends, 1);
    ok_long(Messages, 6);
    CHECK_INFO(0, GID_BEGIN, 0, 200, 300);
    CHECK_INFO(1, GID_PAN, GF_BEGIN, 200, 300);
    CHECK_INFO(2, GID_PAN, 0, 200, 270);
    CHECK_INFO(3, GID_PAN, 0, 200, 240);
    CHECK_INFO(4, GID_PAN, GF_END, 200, 240);
    CHECK_INFO(5, GID_END, 0, 200, 240);
    ok_long(Infos[5].dwSequenceID, Infos[0].dwSequenceID);
    ok_long(Wheels, 0);

    SetLastError(0xdeadbeef);
    ok_int(GetGestureInfo(LastHandle, &Info), FALSE);
    ok_err(ERROR_INVALID_HANDLE);
    ok_int(CloseGestureInfoHandle(LastHandle), FALSE);
    Info.cbSize = 0;
    SetLastError(0xdeadbeef);
    ok_int(GetGestureInfo(LastHandle, &Info), FALSE);
    ok_err(ERROR_INVALID_PARAMETER);
}

static VOID
Test_Zoom(VOID)
{
    /* DefWindowProc turns the wheel with the CTRL key */
    Reset();
    Handle = FALSE;
    TouchTwo(250, 300, POINTER_FLAG_DOWN | TOUCH_ON, 350, 300, POINTER_FLAG_DOWN | TOUCH_ON);
    TouchDrain();
    TouchTwo(230, 300, POINTER_FLAG_UPDATE | TOUCH_ON, 370, 300, POINTER_FLAG_UPDATE | TOUCH_ON);
    TouchPump(&Wheels, 1);
    TouchTwo(230, 300, POINTER_FLAG_UP, 370, 300, POINTER_FLAG_UP);
    TouchPump(&Ends, 1);
    ok_long(Messages, 5);
    CHECK_INFO(1, GID_ZOOM, GF_BEGIN, 300, 300);
    ok_long((LONG)Infos[1].ullArguments, 100);
    CHECK_INFO(2, GID_ZOOM, 0, 300, 300);
    ok_long((LONG)Infos[2].ullArguments, 140);
    CHECK_INFO(3, GID_ZOOM, GF_END, 300, 300);
    ok_long(Wheels, 1);
    ok_int(LOWORD(WheelData), MK_CONTROL);
    ok_int(GET_WHEEL_DELTA_WPARAM(WheelData), WHEEL_DELTA);
}

static VOID
Test_TwoFingerTap(VOID)
{
    Reset();
    Handle = TRUE;
    TouchTwo(250, 300, POINTER_FLAG_DOWN | TOUCH_ON, 350, 300, POINTER_FLAG_DOWN | TOUCH_ON);
    TouchTwo(250, 300, POINTER_FLAG_UP, 350, 300, POINTER_FLAG_UP);
    TouchPump(&Ends, 1);
    ok_long(Messages, 3);
    CHECK_INFO(1, GID_TWOFINGERTAP, GF_BEGIN | GF_END, 300, 300);
    ok_long((LONG)Infos[1].ullArguments, 100);
}

START_TEST(Gesture)
{
    HWND Window;

    Window = TouchCreateWindow(L"GestureTest", GestureProc, 0);
    if (!Window)
        return;
    TouchDrain();
    Test_Config(Window);
    if (InitializeTouchInjection(2, TOUCH_FEEDBACK_NONE))
    {
        Test_Pan();
        Test_Zoom();
        Test_TwoFingerTap();
    }
    else
    {
        skip("No touch injection, error %lu\n", GetLastError());
    }
    DestroyWindow(Window);
    TouchDrain();
}
