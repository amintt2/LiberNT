/*
 * PROJECT:     LiberNT API Tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests pointer devices, synthetic pointers and pointer input targets
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include "touchhelp.h"

#define PEN_X 300
#define PEN_Y 250

typedef struct
{
    UINT Message;
    UINT32 Id;
    DWORD Type;
    POINTER_FLAGS Flags;
    POINTER_PEN_INFO Pen;
    BOOL HavePen;
    BOOL HaveTouch;
    UINT32 Cursor;
    HANDLE Device;
    POINT Point;
} RECORD;

static HSYNTHETICPOINTERDEVICE (WINAPI *pCreate)(POINTER_INPUT_TYPE, ULONG, POINTER_FEEDBACK_MODE);
static HSYNTHETICPOINTERDEVICE (WINAPI *pCreate2)(PVOID);
static VOID (WINAPI *pDestroy)(HSYNTHETICPOINTERDEVICE);
static BOOL (WINAPI *pInject)(HSYNTHETICPOINTERDEVICE, const POINTER_TYPE_INFO *, UINT32);
static BOOL (WINAPI *pGetDevice)(HANDLE, POINTER_DEVICE_INFO *);
static BOOL (WINAPI *pGetDevices)(UINT32 *, POINTER_DEVICE_INFO *);
static BOOL (WINAPI *pGetCursors)(HANDLE, UINT32 *, POINTER_DEVICE_CURSOR_INFO *);
static BOOL (WINAPI *pGetCursorId)(UINT32, UINT32 *);
static BOOL (WINAPI *pGetProperties)(HANDLE, UINT32 *, POINTER_DEVICE_PROPERTY *);
static BOOL (WINAPI *pNotify)(HWND, BOOL);
static BOOL (WINAPI *pSetTarget)(HWND, POINTER_INPUT_TYPE);
static BOOL (WINAPI *pClearTarget)(HWND, POINTER_INPUT_TYPE);

static RECORD Records[32];
static LONG RecordCount;
static LONG MouseDown, MouseUp, RightDown, RightUp;
static LONG InRange, OutOfRange;
static HANDLE RangeDevice;
static BOOL PassOn;
static HDESK SwitchOnDown;

static LRESULT CALLBACK
PointerProc(HWND Window, UINT Message, WPARAM wParam, LPARAM lParam)
{
    RECORD *Record;

    switch (Message)
    {
        case WM_POINTERENTER:
        case WM_POINTERDOWN:
        case WM_POINTERUPDATE:
        case WM_POINTERUP:
        case WM_POINTERLEAVE:
            if (LOWORD(wParam) == 1 || RecordCount >= (LONG)RTL_NUMBER_OF(Records))
                break;
            Record = &Records[RecordCount];
            Record->Message = Message;
            Record->Id = LOWORD(wParam);
            GetPointerType(Record->Id, &Record->Type);
            Record->HavePen = GetPointerPenInfo(Record->Id, &Record->Pen);
            if (!Record->HavePen)
            {
                POINTER_TOUCH_INFO Touch;

                Record->HaveTouch = GetPointerTouchInfo(Record->Id, &Touch);
                Record->Pen.pointerInfo = Touch.pointerInfo;
            }
            Record->Flags = Record->Pen.pointerInfo.pointerFlags;
            Record->Point = Record->Pen.pointerInfo.ptPixelLocation;
            Record->Device = Record->Pen.pointerInfo.sourceDevice;
            pGetCursorId(Record->Id, &Record->Cursor);
            RecordCount++;
            if (Message == WM_POINTERDOWN && SwitchOnDown)
            {
                ok(SwitchDesktop(SwitchOnDown), "SwitchDesktop failed with %lu\n", GetLastError());
                SwitchOnDown = NULL;
                break;
            }
            if (!PassOn)
                return 0;
            break;
        case WM_LBUTTONDOWN:
            MouseDown++;
            break;
        case WM_LBUTTONUP:
            MouseUp++;
            break;
        case WM_RBUTTONDOWN:
            RightDown++;
            break;
        case WM_RBUTTONUP:
            RightUp++;
            break;
        case WM_POINTERDEVICEINRANGE:
            InRange++;
            RangeDevice = (HANDLE)lParam;
            return 0;
        case WM_POINTERDEVICEOUTOFRANGE:
            OutOfRange++;
            return 0;
    }
    return DefWindowProcW(Window, Message, wParam, lParam);
}

static VOID
Reset(VOID)
{
    TouchDrain();
    ZeroMemory(Records, sizeof(Records));
    RecordCount = 0;
    MouseDown = MouseUp = RightDown = RightUp = InRange = OutOfRange = 0;
}

static BOOL
Pen(HSYNTHETICPOINTERDEVICE Device, LONG X, LONG Y, POINTER_FLAGS Flags, PEN_FLAGS PenFlags)
{
    POINTER_TYPE_INFO Info;

    ZeroMemory(&Info, sizeof(Info));
    Info.type = PT_PEN;
    Info.penInfo.pointerInfo.pointerType = PT_PEN;
    Info.penInfo.pointerInfo.pointerFlags = Flags;
    Info.penInfo.pointerInfo.ptPixelLocation.x = X - GetSystemMetrics(SM_XVIRTUALSCREEN);
    Info.penInfo.pointerInfo.ptPixelLocation.y = Y - GetSystemMetrics(SM_YVIRTUALSCREEN);
    Info.penInfo.penFlags = PenFlags;
    Info.penInfo.penMask = PEN_MASK_PRESSURE | PEN_MASK_ROTATION | PEN_MASK_TILT_X | PEN_MASK_TILT_Y;
    Info.penInfo.pressure = 512;
    Info.penInfo.rotation = 45;
    Info.penInfo.tiltX = -30;
    Info.penInfo.tiltY = 20;
    return pInject(Device, &Info, 1);
}

static VOID
CheckRecord(ULONG Line, LONG Index, UINT Message, POINTER_FLAGS Set, POINTER_FLAGS Clear)
{
    const RECORD *Record = &Records[Index];

    ok(Record->Message == Message, "Line %lu: message %ld is 0x%x, not 0x%x\n", Line, Index, Record->Message, Message);
    ok((Record->Flags & Set) == Set && !(Record->Flags & Clear), "Line %lu: flags of message %ld are 0x%lx\n", Line, Index,
       (ULONG)Record->Flags);
}
#define CHECK_RECORD(Index, Message, Set, Clear) CheckRecord(__LINE__, Index, Message, Set, Clear)

static VOID
TestParameters(HWND Window)
{
    HSYNTHETICPOINTERDEVICE Device;
    POINTER_DEVICE_CURSOR_INFO Cursors[4];
    POINTER_DEVICE_INFO Info;
    POINTER_TYPE_INFO Type;
    UINT32 Count;

    static const struct
    {
        POINTER_INPUT_TYPE Type;
        ULONG Count;
        POINTER_FEEDBACK_MODE Mode;
    } Bad[] =
    {
        { PT_POINTER, 1, POINTER_FEEDBACK_DEFAULT },
        { PT_MOUSE, 1, POINTER_FEEDBACK_DEFAULT },
        { PT_PEN, 0, POINTER_FEEDBACK_DEFAULT },
        { PT_PEN, 2, POINTER_FEEDBACK_DEFAULT },
        { PT_TOUCH, 0, POINTER_FEEDBACK_DEFAULT },
        { PT_TOUCH, MAX_TOUCH_COUNT + 1, POINTER_FEEDBACK_DEFAULT },
        { PT_TOUCH, 1, (POINTER_FEEDBACK_MODE)4 },
    };
    ULONG i;

    for (i = 0; i < RTL_NUMBER_OF(Bad); i++)
    {
        SetLastError(0xdeadbeef);
        Device = pCreate(Bad[i].Type, Bad[i].Count, Bad[i].Mode);
        ok(Device == NULL, "Case %lu made a device\n", i);
        ok(GetLastError() == ERROR_INVALID_PARAMETER, "Case %lu: error %lu\n", i, GetLastError());
        if (Device)
            pDestroy(Device);
    }
    ok(pCreate2(NULL) == NULL, "CreateSyntheticPointerDevice2 took NULL\n");

    ZeroMemory(&Type, sizeof(Type));
    Type.type = PT_PEN;
    Type.penInfo.pointerInfo.pointerType = PT_PEN;
    Type.penInfo.pointerInfo.pointerFlags = POINTER_FLAG_UPDATE | POINTER_FLAG_INRANGE;
    ok(!pInject((HSYNTHETICPOINTERDEVICE)(ULONG_PTR)0xdeadbeec, &Type, 1), "A device that does not exist took input\n");

    Device = pCreate(PT_TOUCH, 2, POINTER_FEEDBACK_NONE);
    ok(Device != NULL, "No touch device, error %lu\n", GetLastError());
    SetLastError(0xdeadbeef);
    ok(!pInject(Device, &Type, 1), "A touch device took a pen\n");
    ok(GetLastError() == ERROR_INVALID_PARAMETER, "Error %lu\n", GetLastError());
    ok(!pInject(Device, &Type, 0), "No contact was taken\n");
    ok(!pInject(Device, &Type, 3), "More contacts than the maximum were taken\n");
    pDestroy(Device);

    SetLastError(0xdeadbeef);
    ok(!pGetDevice((HANDLE)(ULONG_PTR)0xdeadbeef, &Info), "GetPointerDevice took a bad handle\n");
    ok(GetLastError() == ERROR_INVALID_HANDLE, "Error %lu\n", GetLastError());
    Count = RTL_NUMBER_OF(Cursors);
    ok(!pGetCursors((HANDLE)(ULONG_PTR)0xdeadbeef, &Count, Cursors), "GetPointerDeviceCursors took a bad handle\n");
    ok(Count == RTL_NUMBER_OF(Cursors), "The count changed to %u\n", Count);
    ok(!pGetCursorId(1, &Count), "The mouse has a cursor identifier\n");

    ok(!pNotify((HWND)(ULONG_PTR)0xdeadbeef, TRUE), "A bad window gets notifications\n");
    SetLastError(0xdeadbeef);
    ok(!pSetTarget(Window, PT_TOUCH), "A process without UI access gets all touch input\n");
    ok(GetLastError() == ERROR_ACCESS_DENIED, "Error %lu\n", GetLastError());
    SetLastError(0xdeadbeef);
    ok(!pClearTarget(Window, PT_TOUCH), "A process without UI access ends the redirection\n");
    ok(GetLastError() == ERROR_ACCESS_DENIED, "Error %lu\n", GetLastError());
}

static VOID
TestAttached(VOID)
{
    POINTER_DEVICE_INFO *Devices, Info;
    UINT32 Count = 0, Size, i;

    ok(pGetDevices(&Count, NULL), "GetPointerDevices failed with %lu\n", GetLastError());
    if (!Count)
    {
        skip("No pointer device is attached\n");
        return;
    }
    Devices = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, Count * sizeof(*Devices));
    if (!Devices)
        return;
    Size = Count;
    ok(pGetDevices(&Size, Devices), "GetPointerDevices failed with %lu\n", GetLastError());
    for (i = 0; i < Size; i++)
    {
        ok(Devices[i].maxActiveContacts > 0, "Device %u has no contacts\n", i);
        ok(pGetDevice(Devices[i].device, &Info), "GetPointerDevice failed with %lu\n", GetLastError());
        ok(Info.pointerDeviceType == Devices[i].pointerDeviceType, "Device %u has two types\n", i);
        ok(Info.startingCursorId == Devices[i].startingCursorId, "Device %u has two first cursors\n", i);
    }
    HeapFree(GetProcessHeap(), 0, Devices);
}

static VOID
CheckPenDevice(HANDLE Device, UINT32 Cursor)
{
    POINTER_DEVICE_CURSOR_INFO Cursors[4];
    POINTER_DEVICE_PROPERTY Properties[32];
    POINTER_DEVICE_INFO Info;
    UINT32 Count = 0, i;
    BOOL Tilt = FALSE;

    ok(pGetDevice(Device, &Info), "GetPointerDevice failed with %lu\n", GetLastError());
    ok(Info.device == Device, "Device is %p, not %p\n", Info.device, Device);
    ok(Info.pointerDeviceType == POINTER_DEVICE_TYPE_INTEGRATED_PEN || Info.pointerDeviceType == POINTER_DEVICE_TYPE_EXTERNAL_PEN,
       "Type is %d\n", Info.pointerDeviceType);
    ok(Info.maxActiveContacts == 1, "The pen has %u contacts\n", Info.maxActiveContacts);

    ok(pGetCursors(Device, &Count, NULL), "GetPointerDeviceCursors failed with %lu\n", GetLastError());
    ok(Count >= 1 && Count <= RTL_NUMBER_OF(Cursors), "The pen has %u cursors\n", Count);
    if (Count > 1)
    {
        i = 1;
        SetLastError(0xdeadbeef);
        ok(!pGetCursors(Device, &i, Cursors), "One entry was enough for %u cursors\n", Count);
        ok(GetLastError() == ERROR_INSUFFICIENT_BUFFER, "Error %lu\n", GetLastError());
    }
    Count = RTL_NUMBER_OF(Cursors);
    ok(pGetCursors(Device, &Count, Cursors), "GetPointerDeviceCursors failed with %lu\n", GetLastError());
    for (i = 0; i < Count && i < RTL_NUMBER_OF(Cursors) && Cursors[i].cursorId != Cursor; i++)
        ;
    ok(i < Count && i < RTL_NUMBER_OF(Cursors), "Cursor %u is not one of the device\n", Cursor);
    ok(Cursors[0].cursorId == Info.startingCursorId, "The first cursor is %u, not %lu\n", Cursors[0].cursorId, Info.startingCursorId);

    Count = RTL_NUMBER_OF(Properties);
    ok(pGetProperties(Device, &Count, Properties), "GetPointerDeviceProperties failed with %lu\n", GetLastError());
    for (i = 0; i < Count && i < RTL_NUMBER_OF(Properties); i++)
    {
        if (Properties[i].usagePageId == 0x0D && Properties[i].usageId == 0x3D)
            Tilt = Properties[i].logicalMin < 0 && Properties[i].logicalMax > 0;
    }
    ok(Tilt, "The pen has no tilt\n");
}

static VOID
TestPen(HWND Window)
{
    HSYNTHETICPOINTERDEVICE Device;
    UINT32 Tip;
    LONG i;

    Device = pCreate(PT_PEN, 1, POINTER_FEEDBACK_DEFAULT);
    ok(Device != NULL, "No pen, error %lu\n", GetLastError());
    if (!Device)
        return;
    ok(pNotify(Window, TRUE), "RegisterPointerDeviceNotifications failed with %lu\n", GetLastError());

    Reset();
    PassOn = FALSE;
    ok(Pen(Device, PEN_X, PEN_Y, POINTER_FLAG_UPDATE | POINTER_FLAG_INRANGE, 0), "Hover failed with %lu\n", GetLastError());
    ok(Pen(Device, PEN_X, PEN_Y, POINTER_FLAG_DOWN | TOUCH_ON, 0), "Down failed with %lu\n", GetLastError());
    ok(Pen(Device, PEN_X + 5, PEN_Y, POINTER_FLAG_UPDATE | TOUCH_ON, 0), "Move failed with %lu\n", GetLastError());
    ok(Pen(Device, PEN_X + 5, PEN_Y, POINTER_FLAG_UP | POINTER_FLAG_INRANGE, 0), "Up failed with %lu\n", GetLastError());
    ok(Pen(Device, PEN_X + 5, PEN_Y, POINTER_FLAG_UPDATE | POINTER_FLAG_INRANGE, PEN_FLAG_INVERTED), "Inverted hover failed with %lu\n",
       GetLastError());
    ok(Pen(Device, PEN_X + 5, PEN_Y, POINTER_FLAG_UPDATE, 0), "Leave failed with %lu\n", GetLastError());
    TouchPump(&RecordCount, 7);
    TouchPump(&OutOfRange, 1);

    ok(RecordCount == 7, "%ld pointer messages\n", RecordCount);
    if (RecordCount == 7)
    {
        CHECK_RECORD(0, WM_POINTERENTER, POINTER_FLAG_NEW | POINTER_FLAG_INRANGE, POINTER_FLAG_INCONTACT);
        CHECK_RECORD(1, WM_POINTERUPDATE, POINTER_FLAG_INRANGE | POINTER_FLAG_PRIMARY, POINTER_FLAG_INCONTACT);
        CHECK_RECORD(2, WM_POINTERDOWN, TOUCH_ON | POINTER_FLAG_DOWN | POINTER_FLAG_FIRSTBUTTON, POINTER_FLAG_NEW);
        CHECK_RECORD(3, WM_POINTERUPDATE, TOUCH_ON | POINTER_FLAG_UPDATE, POINTER_FLAG_NEW);
        CHECK_RECORD(4, WM_POINTERUP, POINTER_FLAG_UP | POINTER_FLAG_INRANGE, POINTER_FLAG_INCONTACT);
        CHECK_RECORD(5, WM_POINTERUPDATE, POINTER_FLAG_INRANGE, POINTER_FLAG_INCONTACT);
        CHECK_RECORD(6, WM_POINTERLEAVE, 0, POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT);
        for (i = 0; i < 7; i++)
        {
            ok(Records[i].Type == PT_PEN && Records[i].HavePen, "Message %ld has type %lu\n", i, Records[i].Type);
            ok(Records[i].Id == Records[0].Id, "Message %ld has pointer %u\n", i, Records[i].Id);
        }
        ok(Records[2].Point.x == PEN_X && Records[2].Point.y == PEN_Y, "Down at %ld,%ld\n", Records[2].Point.x, Records[2].Point.y);
        ok(Records[3].Point.x == PEN_X + 5, "Move to %ld\n", Records[3].Point.x);
        ok(Records[2].Pen.pressure == 512, "Pressure %u\n", Records[2].Pen.pressure);
        ok(Records[2].Pen.rotation == 45, "Rotation %u\n", Records[2].Pen.rotation);
        ok(Records[2].Pen.tiltX == -30 && Records[2].Pen.tiltY == 20, "Tilt %d,%d\n", Records[2].Pen.tiltX, Records[2].Pen.tiltY);
        ok(Records[5].Pen.penFlags & PEN_FLAG_INVERTED, "Pen flags 0x%x\n", Records[5].Pen.penFlags);
        Tip = Records[2].Cursor;
        ok(Tip != 0, "The tip has no cursor\n");
        ok(Records[5].Cursor != Tip, "The eraser has the cursor of the tip\n");
        CheckPenDevice(Records[2].Device, Tip);
        ok(RangeDevice == Records[2].Device, "Device %p came in range, not %p\n", RangeDevice, Records[2].Device);
    }
    ok(InRange == 1 && OutOfRange == 1, "In range %ld times, out of range %ld times\n", InRange, OutOfRange);
    ok(MouseDown == 0 && MouseUp == 0, "Handled input made %ld,%ld clicks\n", MouseDown, MouseUp);

    ok(pNotify(Window, FALSE), "RegisterPointerDeviceNotifications failed with %lu\n", GetLastError());
    Reset();
    PassOn = TRUE;
    ok(Pen(Device, PEN_X, PEN_Y, POINTER_FLAG_DOWN | TOUCH_ON, 0), "Down failed with %lu\n", GetLastError());
    ok(Pen(Device, PEN_X, PEN_Y, POINTER_FLAG_UP, 0), "Up failed with %lu\n", GetLastError());
    TouchPump(&MouseUp, 1);
    ok(MouseDown == 1 && MouseUp == 1, "The tip made %ld,%ld clicks\n", MouseDown, MouseUp);
    ok(RightDown == 0, "The tip made a right click\n");
    ok(InRange == 0 && OutOfRange == 0, "Range notifications without asking for them\n");

    Reset();
    ok(Pen(Device, PEN_X, PEN_Y, POINTER_FLAG_DOWN | TOUCH_ON, PEN_FLAG_BARREL), "Down failed with %lu\n", GetLastError());
    ok(Pen(Device, PEN_X, PEN_Y, POINTER_FLAG_UP, 0), "Up failed with %lu\n", GetLastError());
    TouchPump(&RightUp, 1);
    ok(RightDown == 1 && RightUp == 1, "The barrel button made %ld,%ld right clicks\n", RightDown, RightUp);
    ok(MouseDown == 0, "The barrel button made a left click\n");

    Reset();
    PassOn = FALSE;
    ok(Pen(Device, PEN_X, PEN_Y, POINTER_FLAG_DOWN | TOUCH_ON, 0), "Down failed with %lu\n", GetLastError());
    pDestroy(Device);
    TouchPump(&RecordCount, 4);
    ok(RecordCount == 4, "%ld pointer messages\n", RecordCount);
    if (RecordCount == 4)
    {
        CHECK_RECORD(2, WM_POINTERUP, POINTER_FLAG_UP | POINTER_FLAG_CANCELED, POINTER_FLAG_INCONTACT);
        CHECK_RECORD(3, WM_POINTERLEAVE, 0, POINTER_FLAG_INRANGE);
    }
    ok(!Pen(Device, PEN_X, PEN_Y, POINTER_FLAG_UPDATE | POINTER_FLAG_INRANGE, 0), "A destroyed pen took input\n");
}

static VOID
TestTouch(VOID)
{
    HSYNTHETICPOINTERDEVICE Device;
    POINTER_TYPE_INFO Info[2];
    LONG i;

    Device = pCreate(PT_TOUCH, 2, POINTER_FEEDBACK_NONE);
    ok(Device != NULL, "No touch device, error %lu\n", GetLastError());
    if (!Device)
        return;
    Reset();
    PassOn = FALSE;
    ZeroMemory(Info, sizeof(Info));
    for (i = 0; i < 2; i++)
    {
        Info[i].type = PT_TOUCH;
        TouchContact(&Info[i].touchInfo, i, PEN_X + i * 50 - GetSystemMetrics(SM_XVIRTUALSCREEN),
                     PEN_Y - GetSystemMetrics(SM_YVIRTUALSCREEN), POINTER_FLAG_DOWN | TOUCH_ON);
    }
    ok(pInject(Device, Info, 2), "Down failed with %lu\n", GetLastError());
    Info[0].touchInfo.pointerInfo.pointerFlags = Info[1].touchInfo.pointerInfo.pointerFlags = POINTER_FLAG_UP;
    ok(pInject(Device, Info, 2), "Up failed with %lu\n", GetLastError());
    TouchPump(&RecordCount, 8);
    ok(RecordCount == 8, "%ld pointer messages\n", RecordCount);
    for (i = 0; i < min(RecordCount, 8); i++)
        ok(Records[i].Type == PT_TOUCH && Records[i].HaveTouch, "Message %ld has type %lu\n", i, Records[i].Type);
    if (RecordCount == 8)
    {
        CHECK_RECORD(0, WM_POINTERENTER, POINTER_FLAG_NEW, 0);
        CHECK_RECORD(1, WM_POINTERDOWN, TOUCH_ON | POINTER_FLAG_PRIMARY, 0);
        CHECK_RECORD(3, WM_POINTERDOWN, TOUCH_ON, POINTER_FLAG_PRIMARY);
        CHECK_RECORD(4, WM_POINTERUP, POINTER_FLAG_UP, POINTER_FLAG_INCONTACT);
        ok(Records[3].Point.x == PEN_X + 50, "The second contact is at %ld\n", Records[3].Point.x);
    }
    pDestroy(Device);
}

static BOOL
Finger(HSYNTHETICPOINTERDEVICE Device, UINT32 Id, LONG X, POINTER_FLAGS Flags)
{
    POINTER_TYPE_INFO Info;

    ZeroMemory(&Info, sizeof(Info));
    Info.type = PT_TOUCH;
    TouchContact(&Info.touchInfo, Id, X - GetSystemMetrics(SM_XVIRTUALSCREEN), PEN_Y - GetSystemMetrics(SM_YVIRTUALSCREEN), Flags);
    return pInject(Device, &Info, 1);
}

/* A finger that hovers, touches, moves, is lifted, hovers on and leaves */
static VOID
HoverAndTap(HSYNTHETICPOINTERDEVICE Device)
{
    ok(Finger(Device, 0, PEN_X, POINTER_FLAG_UPDATE | POINTER_FLAG_INRANGE), "Hover failed with %lu\n", GetLastError());
    ok(Finger(Device, 0, PEN_X + 40, POINTER_FLAG_UPDATE | POINTER_FLAG_INRANGE), "Hover failed with %lu\n", GetLastError());
    ok(Finger(Device, 0, PEN_X + 40, POINTER_FLAG_DOWN | TOUCH_ON), "Down failed with %lu\n", GetLastError());
    ok(Finger(Device, 0, PEN_X + 42, POINTER_FLAG_UPDATE | TOUCH_ON), "Move failed with %lu\n", GetLastError());
    ok(Finger(Device, 0, PEN_X + 42, POINTER_FLAG_UP | POINTER_FLAG_INRANGE), "Up failed with %lu\n", GetLastError());
    ok(Finger(Device, 0, PEN_X + 80, POINTER_FLAG_UPDATE | POINTER_FLAG_INRANGE), "Hover failed with %lu\n", GetLastError());
    ok(Finger(Device, 0, PEN_X + 80, POINTER_FLAG_UPDATE), "Leave failed with %lu\n", GetLastError());
}

static VOID
TestTouchHover(VOID)
{
    HSYNTHETICPOINTERDEVICE Device;
    LONG i;

    Device = pCreate(PT_TOUCH, 2, POINTER_FEEDBACK_NONE);
    ok(Device != NULL, "No touch device, error %lu\n", GetLastError());
    if (!Device)
        return;

    Reset();
    PassOn = FALSE;
    HoverAndTap(Device);
    TouchPump(&RecordCount, 8);
    ok(RecordCount == 8, "%ld pointer messages\n", RecordCount);
    if (RecordCount == 8)
    {
        CHECK_RECORD(0, WM_POINTERENTER, POINTER_FLAG_NEW | POINTER_FLAG_INRANGE, POINTER_FLAG_INCONTACT);
        CHECK_RECORD(1, WM_POINTERUPDATE, POINTER_FLAG_INRANGE, POINTER_FLAG_INCONTACT);
        CHECK_RECORD(2, WM_POINTERUPDATE, POINTER_FLAG_INRANGE, POINTER_FLAG_INCONTACT | POINTER_FLAG_NEW);
        CHECK_RECORD(3, WM_POINTERDOWN, TOUCH_ON | POINTER_FLAG_DOWN | POINTER_FLAG_PRIMARY, POINTER_FLAG_NEW);
        CHECK_RECORD(4, WM_POINTERUPDATE, TOUCH_ON | POINTER_FLAG_UPDATE, POINTER_FLAG_NEW);
        CHECK_RECORD(5, WM_POINTERUP, POINTER_FLAG_UP | POINTER_FLAG_INRANGE, POINTER_FLAG_INCONTACT);
        CHECK_RECORD(6, WM_POINTERUPDATE, POINTER_FLAG_INRANGE, POINTER_FLAG_INCONTACT);
        CHECK_RECORD(7, WM_POINTERLEAVE, 0, POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT);
        for (i = 0; i < 8; i++)
        {
            ok(Records[i].Type == PT_TOUCH && Records[i].HaveTouch, "Message %ld has type %lu\n", i, Records[i].Type);
            ok(Records[i].Id == Records[0].Id, "Message %ld has pointer %u, not %u\n", i, Records[i].Id, Records[0].Id);
        }
    }

    /* A finger that never touches does not act as the mouse, however far it moves */
    Reset();
    PassOn = TRUE;
    ok(Finger(Device, 0, PEN_X, POINTER_FLAG_UPDATE | POINTER_FLAG_INRANGE), "Hover failed with %lu\n", GetLastError());
    ok(Finger(Device, 0, PEN_X + 60, POINTER_FLAG_UPDATE | POINTER_FLAG_INRANGE), "Hover failed with %lu\n", GetLastError());
    ok(Finger(Device, 0, PEN_X + 60, POINTER_FLAG_UPDATE), "Leave failed with %lu\n", GetLastError());
    TouchPump(&RecordCount, 4);
    TouchDrain();
    ok(RecordCount == 4, "%ld pointer messages\n", RecordCount);
    ok(MouseDown == 0 && MouseUp == 0 && RightDown == 0, "Hovering made %ld,%ld,%ld clicks\n", MouseDown, MouseUp, RightDown);

    /* The tap between two times of hovering is one click */
    Reset();
    HoverAndTap(Device);
    TouchPump(&RecordCount, 8);
    TouchPump(&MouseUp, 1);
    ok(MouseDown == 1 && MouseUp == 1 && RightDown == 0, "The tap made %ld,%ld,%ld clicks\n", MouseDown, MouseUp, RightDown);

    /* A hovering finger does not take the place of the first one that touches */
    Reset();
    PassOn = FALSE;
    {
        POINTER_TYPE_INFO Info[2];

        ZeroMemory(Info, sizeof(Info));
        for (i = 0; i < 2; i++)
        {
            Info[i].type = PT_TOUCH;
            TouchContact(&Info[i].touchInfo, i, PEN_X + i * 50 - GetSystemMetrics(SM_XVIRTUALSCREEN),
                         PEN_Y - GetSystemMetrics(SM_YVIRTUALSCREEN), POINTER_FLAG_UPDATE | POINTER_FLAG_INRANGE);
        }
        ok(pInject(Device, Info, 1), "Hover failed with %lu\n", GetLastError());
        Info[1].touchInfo.pointerInfo.pointerFlags = POINTER_FLAG_DOWN | TOUCH_ON;
        ok(pInject(Device, Info, 2), "Down failed with %lu\n", GetLastError());
        TouchPump(&RecordCount, 5);
        ok(RecordCount == 5, "%ld pointer messages\n", RecordCount);
        if (RecordCount == 5)
            CHECK_RECORD(4, WM_POINTERDOWN, TOUCH_ON | POINTER_FLAG_PRIMARY, 0);
    }
    pDestroy(Device);
    TouchDrain();
}

/* One finger that hovers into another window does not repeat the input of the finger beside it */
static VOID
TestHoverBesideTouch(HWND Window)
{
    HSYNTHETICPOINTERDEVICE Device;
    POINTER_TYPE_INFO Info[2];
    LONG i, Count[3] = { 0 };
    UINT32 Second = 0;
    HWND Other;

    Other = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"PointerDevicesTest", L"Other", WS_POPUP | WS_VISIBLE,
                            500, 100, 100, 400, NULL, NULL, GetModuleHandleW(NULL), NULL);
    ok(Other != NULL, "CreateWindowExW failed with %lu\n", GetLastError());
    Device = pCreate(PT_TOUCH, 2, POINTER_FEEDBACK_NONE);
    ok(Device != NULL, "No touch device, error %lu\n", GetLastError());
    if (!Other || !Device)
        goto Cleanup;

    Reset();
    PassOn = FALSE;
    ZeroMemory(Info, sizeof(Info));
    Info[0].type = Info[1].type = PT_TOUCH;
    TouchContact(&Info[0].touchInfo, 0, PEN_X - GetSystemMetrics(SM_XVIRTUALSCREEN), PEN_Y - GetSystemMetrics(SM_YVIRTUALSCREEN),
                 POINTER_FLAG_UPDATE | POINTER_FLAG_INRANGE);
    ok(pInject(Device, Info, 1), "Hover failed with %lu\n", GetLastError());
    TouchContact(&Info[0].touchInfo, 0, 550 - GetSystemMetrics(SM_XVIRTUALSCREEN), PEN_Y - GetSystemMetrics(SM_YVIRTUALSCREEN),
                 POINTER_FLAG_UPDATE | POINTER_FLAG_INRANGE);
    TouchContact(&Info[1].touchInfo, 1, PEN_X + 50 - GetSystemMetrics(SM_XVIRTUALSCREEN), PEN_Y - GetSystemMetrics(SM_YVIRTUALSCREEN),
                 POINTER_FLAG_DOWN | TOUCH_ON);
    ok(pInject(Device, Info, 2), "Down failed with %lu\n", GetLastError());
    TouchPump(&RecordCount, 5);
    TouchDrain();

    for (i = 0; i < RecordCount; i++)
    {
        if (Records[i].Message == WM_POINTERDOWN)
            Second = Records[i].Id;
    }
    ok(Second != 0, "The second finger did not touch\n");
    for (i = 0; i < RecordCount; i++)
    {
        if (Records[i].Id != Second)
            continue;
        Count[0] += Records[i].Message == WM_POINTERENTER;
        Count[1] += Records[i].Message == WM_POINTERDOWN;
        Count[2] += Records[i].Message == WM_POINTERUPDATE;
    }
    ok(Count[0] == 1 && Count[1] == 1 && Count[2] == 0, "The second finger entered %ld, touched %ld and moved %ld times\n",
       Count[0], Count[1], Count[2]);

Cleanup:
    if (Device)
        pDestroy(Device);
    TouchDrain();
    if (Other)
        DestroyWindow(Other);
    SetForegroundWindow(Window);
}

static VOID
TestDeviceLimit(VOID)
{
    HSYNTHETICPOINTERDEVICE Devices[64];
    ULONG Count, i;

    for (Count = 0; Count < RTL_NUMBER_OF(Devices); Count++)
    {
        SetLastError(0xdeadbeef);
        Devices[Count] = pCreate(PT_TOUCH, 1, POINTER_FEEDBACK_NONE);
        if (!Devices[Count])
            break;
    }
    if (Count < RTL_NUMBER_OF(Devices))
        ok(GetLastError() == ERROR_NOT_ENOUGH_MEMORY, "Error %lu after %lu devices\n", GetLastError(), Count);
    if (is_reactos())
        ok(Count < RTL_NUMBER_OF(Devices), "One process has %lu devices\n", Count);
    ok(Count > 1, "Only %lu devices\n", Count);
    for (i = 0; i < Count; i++)
        pDestroy(Devices[i]);
    Devices[0] = pCreate(PT_TOUCH, 1, POINTER_FEEDBACK_NONE);
    ok(Devices[0] != NULL, "No device after all were destroyed, error %lu\n", GetLastError());
    if (Devices[0])
        pDestroy(Devices[0]);
}

typedef struct
{
    HDESK Desktop;
    HANDLE Ready;
    HANDLE Stop;
    HSYNTHETICPOINTERDEVICE Pen;
    HSYNTHETICPOINTERDEVICE Touch;
    LONG Input;
} OTHER_DESKTOP;

static OTHER_DESKTOP OtherDesktop;

static LRESULT CALLBACK
OtherDesktopProc(HWND Window, UINT Message, WPARAM wParam, LPARAM lParam)
{
    if (Message == WM_LBUTTONDOWN || Message == WM_RBUTTONDOWN || Message == WM_POINTERDOWN)
        OtherDesktop.Input++;
    return DefWindowProcW(Window, Message, wParam, lParam);
}

static DWORD WINAPI
OtherDesktopThread(PVOID Parameter)
{
    WNDCLASSW Class = { 0 };
    HWND Window;
    BOOL Ret;
    MSG Msg;

    ok(SetThreadDesktop(OtherDesktop.Desktop), "SetThreadDesktop failed with %lu\n", GetLastError());

    /* This desktop is not the one on the screen, so its threads have no say in the input */
    SetLastError(0xdeadbeef);
    Ret = Pen(OtherDesktop.Pen, PEN_X, PEN_Y, POINTER_FLAG_DOWN | TOUCH_ON, 0);
    ok(!Ret, "A pen wrote on another desktop\n");
    ok(GetLastError() == ERROR_ACCESS_DENIED, "Pen: error %lu\n", GetLastError());
    SetLastError(0xdeadbeef);
    Ret = Finger(OtherDesktop.Touch, 0, PEN_X, POINTER_FLAG_DOWN | TOUCH_ON);
    ok(!Ret, "A synthetic finger touched another desktop\n");
    ok(GetLastError() == ERROR_ACCESS_DENIED, "Finger: error %lu\n", GetLastError());
    SetLastError(0xdeadbeef);
    Ret = TouchOne(0, PEN_X, PEN_Y, POINTER_FLAG_DOWN | TOUCH_ON);
    ok(!Ret, "InjectTouchInput touched another desktop\n");
    ok(GetLastError() == ERROR_ACCESS_DENIED, "InjectTouchInput: error %lu\n", GetLastError());

    Class.lpfnWndProc = OtherDesktopProc;
    Class.hInstance = GetModuleHandleW(NULL);
    Class.lpszClassName = L"PointerDevicesOther";
    ok(RegisterClassW(&Class) != 0, "RegisterClassW failed with %lu\n", GetLastError());
    Window = CreateWindowExW(WS_EX_TOPMOST, Class.lpszClassName, L"Other", WS_POPUP | WS_VISIBLE, 0, 0, GetSystemMetrics(SM_CXSCREEN),
                             GetSystemMetrics(SM_CYSCREEN), NULL, NULL, Class.hInstance, NULL);
    ok(Window != NULL, "CreateWindowExW failed with %lu\n", GetLastError());
    SetEvent(OtherDesktop.Ready);
    while (MsgWaitForMultipleObjects(1, &OtherDesktop.Stop, FALSE, INFINITE, QS_ALLINPUT) == WAIT_OBJECT_0 + 1)
    {
        while (PeekMessageW(&Msg, NULL, 0, 0, PM_REMOVE))
            DispatchMessageW(&Msg);
    }
    while (PeekMessageW(&Msg, NULL, 0, 0, PM_REMOVE))
        DispatchMessageW(&Msg);
    if (Window)
        DestroyWindow(Window);
    UnregisterClassW(Class.lpszClassName, Class.hInstance);
    return 0;
}

static VOID
TestOtherDesktop(VOID)
{
    HDESK Input = OpenInputDesktop(0, FALSE, DESKTOP_SWITCHDESKTOP);
    HANDLE Thread = NULL;
    WCHAR Name[64];

    wsprintfW(Name, L"PointerDevices%lu", GetCurrentProcessId());
    OtherDesktop.Desktop = CreateDesktopW(Name, NULL, NULL, 0, GENERIC_ALL, NULL);
    OtherDesktop.Ready = CreateEventW(NULL, TRUE, FALSE, NULL);
    OtherDesktop.Stop = CreateEventW(NULL, TRUE, FALSE, NULL);
    OtherDesktop.Pen = pCreate(PT_PEN, 1, POINTER_FEEDBACK_NONE);
    OtherDesktop.Touch = pCreate(PT_TOUCH, 1, POINTER_FEEDBACK_NONE);
    ok(InitializeTouchInjection(1, TOUCH_FEEDBACK_NONE), "InitializeTouchInjection failed with %lu\n", GetLastError());
    ok(Input && OtherDesktop.Desktop && OtherDesktop.Ready && OtherDesktop.Stop && OtherDesktop.Pen && OtherDesktop.Touch,
       "Setup failed with %lu\n", GetLastError());
    if (!Input || !OtherDesktop.Desktop || !OtherDesktop.Ready || !OtherDesktop.Stop || !OtherDesktop.Pen || !OtherDesktop.Touch)
        goto Cleanup;

    Reset();
    PassOn = FALSE;
    Thread = CreateThread(NULL, 0, OtherDesktopThread, NULL, 0, NULL);
    ok(Thread != NULL, "CreateThread failed with %lu\n", GetLastError());
    if (!Thread)
        goto Cleanup;
    ok(WaitForSingleObject(OtherDesktop.Ready, 10000) == WAIT_OBJECT_0, "The other desktop is not ready\n");
    TouchDrain();
    ok(RecordCount == 0, "%ld pointer messages from the other desktop\n", RecordCount);

    /* The window gets its message, the desktop changes, and only then the default handling makes a click of it */
    SwitchOnDown = OtherDesktop.Desktop;
    ok(Pen(OtherDesktop.Pen, PEN_X, PEN_Y, POINTER_FLAG_DOWN | TOUCH_ON, 0), "Down failed with %lu\n", GetLastError());
    TouchPump(&RecordCount, 2);
    ok(SwitchOnDown == NULL, "The pen did not touch\n");
    SetLastError(0xdeadbeef);
    ok(!Pen(OtherDesktop.Pen, PEN_X, PEN_Y, POINTER_FLAG_UP, 0), "A pen was lifted on another desktop\n");
    ok(GetLastError() == ERROR_ACCESS_DENIED, "Error %lu\n", GetLastError());
    SetEvent(OtherDesktop.Stop);
    ok(WaitForSingleObject(Thread, 10000) == WAIT_OBJECT_0, "The thread of the other desktop did not end\n");
    ok(OtherDesktop.Input == 0, "The other desktop got %ld clicks\n", OtherDesktop.Input);

Cleanup:
    SwitchOnDown = NULL;
    if (Input)
    {
        ok(SwitchDesktop(Input), "SwitchDesktop back failed with %lu\n", GetLastError());
        CloseDesktop(Input);
    }
    if (Thread)
        CloseHandle(Thread);
    if (OtherDesktop.Pen)
        pDestroy(OtherDesktop.Pen);
    if (OtherDesktop.Touch)
        pDestroy(OtherDesktop.Touch);
    if (OtherDesktop.Ready)
        CloseHandle(OtherDesktop.Ready);
    if (OtherDesktop.Stop)
        CloseHandle(OtherDesktop.Stop);
    if (OtherDesktop.Desktop)
        CloseDesktop(OtherDesktop.Desktop);
    TouchDrain();
}

START_TEST(PointerDevices)
{
    HMODULE User32 = GetModuleHandleW(L"user32.dll");
    HWND Window;

#define LOAD(Pointer, Name) \
    Pointer = (PVOID)GetProcAddress(User32, Name); \
    ok(Pointer != NULL, "%s is missing\n", Name); \
    if (!Pointer) \
        return

    LOAD(pCreate, "CreateSyntheticPointerDevice");
    LOAD(pDestroy, "DestroySyntheticPointerDevice");
    LOAD(pInject, "InjectSyntheticPointerInput");
    LOAD(pCreate2, "CreateSyntheticPointerDevice2");
    LOAD(pGetDevice, "GetPointerDevice");
    LOAD(pGetDevices, "GetPointerDevices");
    LOAD(pGetCursors, "GetPointerDeviceCursors");
    LOAD(pGetCursorId, "GetPointerCursorId");
    LOAD(pGetProperties, "GetPointerDeviceProperties");
    LOAD(pNotify, "RegisterPointerDeviceNotifications");
    LOAD(pSetTarget, "RegisterPointerInputTarget");
    LOAD(pClearTarget, "UnregisterPointerInputTarget");
#undef LOAD

    Window = TouchCreateWindow(L"PointerDevicesTest", PointerProc, 0);
    if (!Window)
        return;
    TouchDrain();
    TestParameters(Window);
    TestAttached();
    TestPen(Window);
    TestTouch();
    TestTouchHover();
    TestHoverBesideTouch(Window);
    TestDeviceLimit();
    TestOtherDesktop();
    DestroyWindow(Window);
}
