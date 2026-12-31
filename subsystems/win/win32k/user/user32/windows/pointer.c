/*
 * PROJECT:     ReactOS User32 - Vista+ APIs
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     Pointer device, auto-rotation and window arrangement queries
 * COPYRIGHT:   Adapted from corresponding Wine user32 implementations
 */

#include <user32.h>
#include <libernt/usertouch.h>

#if (NTDDI_VERSION < NTDDI_WIN10_RS5)
DECLARE_HANDLE(HSYNTHETICPOINTERDEVICE);
#endif

static
BOOL
PointerQuery(
    _In_ UINT32 pointerId,
    _In_ ULONG pointerType,
    _In_ SIZE_T entrySize,
    _Out_ PVOID info)
{
    ULONG EntriesCount = 1, PointerCount = 1;

    if (info == NULL)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    return NtUserGetPointerInfoList(pointerId, pointerType, 0, 0, entrySize, &EntriesCount, &PointerCount, info);
}

static
BOOL
PointerQueryFrame(
    _In_ UINT32 pointerId,
    _In_ ULONG pointerType,
    _In_ SIZE_T entrySize,
    _Inout_ UINT32 *pointerCount,
    _Out_ PVOID info)
{
    POINTER_TOUCH_INFO Pair[2];
    ULONG EntriesCount = 1, Count;

    if (pointerCount == NULL || (info != NULL && *pointerCount == 0))
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    if (info == NULL)
    {
        DWORD LastError = GetLastError();

        Count = RTL_NUMBER_OF(Pair);
        if (!NtUserGetPointerInfoList(pointerId, pointerType, 0, 0, entrySize, &EntriesCount, &Count, Pair))
        {
            if (GetLastError() != ERROR_INSUFFICIENT_BUFFER)
                return FALSE;
            SetLastError(LastError);
        }
        *pointerCount = Count;
        return TRUE;
    }

    Count = (*pointerCount > 1) ? *pointerCount : RTL_NUMBER_OF(Pair);
    if (!NtUserGetPointerInfoList(pointerId, pointerType, 0, 0, entrySize, &EntriesCount, &Count,
                                  (*pointerCount > 1) ? info : (PVOID)Pair))
    {
        if (GetLastError() == ERROR_INSUFFICIENT_BUFFER)
            *pointerCount = Count;
        return FALSE;
    }

    if (*pointerCount <= 1)
    {
        if (Count > *pointerCount)
        {
            *pointerCount = Count;
            SetLastError(ERROR_INSUFFICIENT_BUFFER);
            return FALSE;
        }
        RtlCopyMemory(info, Pair, entrySize);
    }

    *pointerCount = Count;
    return TRUE;
}

static
BOOL
PointerQueryHistory(
    _In_ UINT32 pointerId,
    _In_ ULONG pointerType,
    _In_ SIZE_T entrySize,
    _Inout_ UINT32 *entriesCount,
    _Inout_ UINT32 *pointerCount,
    _Out_opt_ PVOID info)
{
    if (entriesCount == NULL || (info != NULL && *entriesCount == 0))
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    if (!PointerQueryFrame(pointerId, pointerType, entrySize, pointerCount, info))
        return FALSE;
    *entriesCount = 1;
    return TRUE;
}

static
BOOL
PointerQueryOwnHistory(
    _In_ UINT32 pointerId,
    _In_ ULONG pointerType,
    _In_ SIZE_T entrySize,
    _Inout_ UINT32 *entriesCount,
    _Out_opt_ PVOID info)
{
    POINTER_TOUCH_INFO Scratch;

    if (entriesCount == NULL || (info != NULL && *entriesCount == 0))
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    if (!PointerQuery(pointerId, pointerType, entrySize, info != NULL ? info : &Scratch))
        return FALSE;
    *entriesCount = 1;
    return TRUE;
}

BOOL
WINAPI
GetPointerType(
    _In_ UINT32 pointerId,
    _Out_ POINTER_INPUT_TYPE *pointerType)
{
    POINTER_INFO Info;

    if (pointerId == 0 || pointerType == NULL)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    if (pointerId == 1)
    {
        *pointerType = PT_MOUSE;
        return TRUE;
    }

    if (!PointerQuery(pointerId, PT_POINTER, sizeof(Info), &Info))
        return FALSE;

    *pointerType = Info.pointerType;
    return TRUE;
}

BOOL
WINAPI
GetPointerInfo(
    _In_ UINT32 pointerId,
    _Out_ POINTER_INFO *pointerInfo)
{
    return PointerQuery(pointerId, PT_POINTER, sizeof(*pointerInfo), pointerInfo);
}

BOOL
WINAPI
GetPointerInfoHistory(
    _In_ UINT32 pointerId,
    _Inout_ UINT32 *entriesCount,
    _Out_writes_opt_(*entriesCount) POINTER_INFO *pointerInfo)
{
    return PointerQueryOwnHistory(pointerId, PT_POINTER, sizeof(*pointerInfo), entriesCount, pointerInfo);
}

BOOL
WINAPI
GetPointerFrameInfo(
    _In_ UINT32 pointerId,
    _Inout_ UINT32 *pointerCount,
    _Out_writes_opt_(*pointerCount) POINTER_INFO *pointerInfo)
{
    return PointerQueryFrame(pointerId, PT_POINTER, sizeof(*pointerInfo), pointerCount, pointerInfo);
}

BOOL
WINAPI
GetPointerFrameInfoHistory(
    _In_ UINT32 pointerId,
    _Inout_ UINT32 *entriesCount,
    _Inout_ UINT32 *pointerCount,
    _Out_writes_opt_(*entriesCount * *pointerCount) POINTER_INFO *pointerInfo)
{
    return PointerQueryHistory(pointerId, PT_POINTER, sizeof(*pointerInfo), entriesCount, pointerCount, pointerInfo);
}

BOOL
WINAPI
GetPointerTouchInfo(
    _In_ UINT32 pointerId,
    _Out_ POINTER_TOUCH_INFO *touchInfo)
{
    return PointerQuery(pointerId, PT_TOUCH, sizeof(*touchInfo), touchInfo);
}

BOOL
WINAPI
GetPointerTouchInfoHistory(
    _In_ UINT32 pointerId,
    _Inout_ UINT32 *entriesCount,
    _Out_writes_(*entriesCount) POINTER_TOUCH_INFO *touchInfo)
{
    return PointerQueryOwnHistory(pointerId, PT_TOUCH, sizeof(*touchInfo), entriesCount, touchInfo);
}

BOOL
WINAPI
GetPointerFrameTouchInfo(
    _In_ UINT32 pointerId,
    _Inout_ UINT32 *pointerCount,
    _Out_writes_opt_(*pointerCount) POINTER_TOUCH_INFO *touchInfo)
{
    return PointerQueryFrame(pointerId, PT_TOUCH, sizeof(*touchInfo), pointerCount, touchInfo);
}

BOOL
WINAPI
GetAutoRotationState(
    _Out_ PAR_STATE pState)
{
    if (pState == NULL)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    *pState = AR_NOT_SUPPORTED;
    return TRUE;
}

static
VOID
PointerConvertDevice(
    _In_ const ROS_POINTER_DEVICE *Source,
    _Out_ POINTER_DEVICE_INFO *Device)
{
    MONITORINFOEXW Monitor;
    DEVMODEW Mode;

    ZeroMemory(Device, sizeof(*Device));
    Device->device = UlongToHandle(Source->Device);
    Device->pointerDeviceType = Source->Type;
    Device->monitor = UlongToHandle(Source->Monitor);
    Device->startingCursorId = Source->StartingCursor;
    Device->maxActiveContacts = (USHORT)Source->MaxContacts;
    C_ASSERT(sizeof(Source->Product) <= sizeof(Device->productString));
    CopyMemory(Device->productString, Source->Product, sizeof(Source->Product));
    if (!Source->Hardware)
        return;

    Monitor.cbSize = sizeof(Monitor);
    ZeroMemory(&Mode, sizeof(Mode));
    Mode.dmSize = sizeof(Mode);
    if (GetMonitorInfoW(Device->monitor, (MONITORINFO *)&Monitor) &&
        EnumDisplaySettingsW(Monitor.szDevice, ENUM_CURRENT_SETTINGS, &Mode) && (Mode.dmFields & DM_DISPLAYORIENTATION))
    {
        Device->displayOrientation = DISPLAYCONFIG_ROTATION_IDENTITY + Mode.dmDisplayOrientation;
    }
    else
    {
        Device->displayOrientation = DISPLAYCONFIG_ROTATION_IDENTITY;
    }
}

BOOL
WINAPI
GetPointerDevices(
    _Inout_ UINT32 *deviceCount,
    _Out_writes_opt_(*deviceCount) POINTER_DEVICE_INFO *pointerDevices)
{
    ROS_POINTER_DEVICE *Devices;
    ULONG Count, Capacity, Index;

    if (deviceCount == NULL)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    Count = (ULONG)NtUserCallTwoParam(0, 0, ROS_POINTER_GETDEVICES);
    if (pointerDevices == NULL)
    {
        *deviceCount = Count;
        return TRUE;
    }
    if (Count == 0)
    {
        SetLastError(ERROR_SYSTEM_DEVICE_NOT_FOUND);
        return FALSE;
    }

    Capacity = min(*deviceCount, Count);
    Devices = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, max(Capacity, 1) * sizeof(*Devices));
    if (Devices == NULL)
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    Count = (ULONG)NtUserCallTwoParam((DWORD_PTR)Devices, Capacity, ROS_POINTER_GETDEVICES);
    if (Count == ROS_POINTER_FAILED || Count > Capacity)
    {
        HeapFree(GetProcessHeap(), 0, Devices);
        if (Count != ROS_POINTER_FAILED)
        {
            *deviceCount = Count;
            SetLastError(ERROR_INSUFFICIENT_BUFFER);
        }
        return FALSE;
    }
    for (Index = 0; Index < Count; Index++)
        PointerConvertDevice(&Devices[Index], &pointerDevices[Index]);
    *deviceCount = Count;
    HeapFree(GetProcessHeap(), 0, Devices);
    return TRUE;
}

BOOL
WINAPI
GetPointerDevice(
    _In_ HANDLE device,
    _Out_ POINTER_DEVICE_INFO *pointerDevice)
{
    ROS_POINTER_DEVICE Device;

    if (pointerDevice == NULL)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!NtUserCallTwoParam((DWORD_PTR)device, (DWORD_PTR)&Device, ROS_POINTER_GETDEVICE))
        return FALSE;
    PointerConvertDevice(&Device, pointerDevice);
    return TRUE;
}

BOOL
WINAPI
GetPointerDeviceCursors(
    _In_ HANDLE device,
    _Inout_ UINT32 *cursorCount,
    _Out_writes_opt_(*cursorCount) POINTER_DEVICE_CURSOR_INFO *deviceCursors)
{
    ROS_POINTER_DEVICE Device;
    UINT32 Index, Capacity;

    if (cursorCount == NULL)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!NtUserCallTwoParam((DWORD_PTR)device, (DWORD_PTR)&Device, ROS_POINTER_GETDEVICE))
        return FALSE;

    Capacity = *cursorCount;
    *cursorCount = Device.CursorCount;
    if (deviceCursors == NULL)
        return TRUE;
    if (Capacity < Device.CursorCount)
    {
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return FALSE;
    }
    for (Index = 0; Index < Device.CursorCount; Index++)
    {
        deviceCursors[Index].cursorId = Device.StartingCursor + Index;
        deviceCursors[Index].cursor = Index ? POINTER_DEVICE_CURSOR_TYPE_ERASER : POINTER_DEVICE_CURSOR_TYPE_TIP;
    }
    return TRUE;
}

BOOL
WINAPI
RegisterPointerDeviceNotifications(
    _In_ HWND window,
    _In_ BOOL notifyRange)
{
    return (BOOL)NtUserCallTwoParam((DWORD_PTR)window, notifyRange, ROS_POINTER_NOTIFY);
}

BOOL
WINAPI
RegisterPointerInputTarget(
    _In_ HWND hwnd,
    _In_ POINTER_INPUT_TYPE pointerType)
{
    return (BOOL)NtUserCallTwoParam((DWORD_PTR)hwnd, pointerType, ROS_POINTER_SETTARGET);
}

BOOL
WINAPI
RegisterPointerInputTargetEx(
    _In_ HWND hwnd,
    _In_ POINTER_INPUT_TYPE pointerType,
    _In_ BOOL fObserve)
{
    if (fObserve)
    {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    return RegisterPointerInputTarget(hwnd, pointerType);
}

BOOL
WINAPI
UnregisterPointerInputTarget(
    _In_ HWND hwnd,
    _In_ POINTER_INPUT_TYPE pointerType)
{
    return (BOOL)NtUserCallTwoParam((DWORD_PTR)hwnd, pointerType, ROS_POINTER_CLEARTARGET);
}

BOOL
WINAPI
UnregisterPointerInputTargetEx(
    _In_ HWND hwnd,
    _In_ POINTER_INPUT_TYPE pointerType)
{
    return UnregisterPointerInputTarget(hwnd, pointerType);
}

HSYNTHETICPOINTERDEVICE
WINAPI
CreateSyntheticPointerDevice(
    _In_ POINTER_INPUT_TYPE pointerType,
    _In_ ULONG maxCount,
    _In_ POINTER_FEEDBACK_MODE mode)
{
    if (mode != POINTER_FEEDBACK_DEFAULT && mode != POINTER_FEEDBACK_INDIRECT && mode != POINTER_FEEDBACK_NONE)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    return (HSYNTHETICPOINTERDEVICE)NtUserCallTwoParam(pointerType, maxCount, ROS_POINTER_CREATE);
}

/* TODO: the physical size of the device and touchpads */
HSYNTHETICPOINTERDEVICE
WINAPI
CreateSyntheticPointerDevice2(
    _In_ SYNTHETIC_DEVICE_CREATION_PARAMS *pParams)
{
    MONITORINFO Monitor = { sizeof(Monitor) };

    if (pParams == NULL || (pParams->options & ~(SDCO_PHYSICAL_SIZE | SDCO_TOUCHPAD_GESTURE_ONLY)))
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    if (pParams->pointerType == PT_TOUCHPAD)
    {
        SetLastError(ERROR_NOT_SUPPORTED);
        return NULL;
    }
    if (pParams->hMonitor != NULL && !GetMonitorInfoW(pParams->hMonitor, &Monitor))
        return NULL;
    return CreateSyntheticPointerDevice(pParams->pointerType, pParams->maxCount, pParams->feedbackMode);
}

VOID
WINAPI
DestroySyntheticPointerDevice(
    _In_ HSYNTHETICPOINTERDEVICE device)
{
    NtUserCallTwoParam((DWORD_PTR)device, 0, ROS_POINTER_DESTROY);
}

BOOL
WINAPI
InjectSyntheticPointerInput(
    _In_ HSYNTHETICPOINTERDEVICE device,
    _In_reads_(count) const POINTER_TYPE_INFO *pointerInfo,
    _In_ UINT32 count)
{
    ROS_POINTER_CONTACT *Contact;
    ROS_POINTER_INPUT *Input;
    UINT32 Index;
    BOOL Ret;

    if (pointerInfo == NULL || count == 0 || count > MAX_TOUCH_COUNT)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    Input = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, FIELD_OFFSET(ROS_POINTER_INPUT, Contacts[count]));
    if (Input == NULL)
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    Input->Count = count;
    for (Index = 0; Index < count; Index++)
    {
        const POINTER_TOUCH_INFO *Touch = &pointerInfo[Index].touchInfo;
        const POINTER_PEN_INFO *Pen = &pointerInfo[Index].penInfo;

        Contact = &Input->Contacts[Index];
        Contact->Type = pointerInfo[Index].type;
        Contact->Id = Touch->pointerInfo.pointerId;
        Contact->Flags = Touch->pointerInfo.pointerFlags;
        Contact->X = Touch->pointerInfo.ptPixelLocation.x;
        Contact->Y = Touch->pointerInfo.ptPixelLocation.y;
        if (Contact->Type == PT_PEN)
        {
            Contact->Mask = Pen->penMask;
            Contact->PenFlags = Pen->penFlags;
            Contact->Pressure = Pen->pressure;
            Contact->Orientation = Pen->rotation;
            Contact->TiltX = Pen->tiltX;
            Contact->TiltY = Pen->tiltY;
        }
        else
        {
            Contact->Mask = Touch->touchMask;
            Contact->Left = Touch->rcContact.left;
            Contact->Top = Touch->rcContact.top;
            Contact->Right = Touch->rcContact.right;
            Contact->Bottom = Touch->rcContact.bottom;
            Contact->Orientation = Touch->orientation;
            Contact->Pressure = Touch->pressure;
        }
    }
    Ret = (BOOL)NtUserCallTwoParam((DWORD_PTR)device, (DWORD_PTR)Input, ROS_POINTER_INJECT);
    HeapFree(GetProcessHeap(), 0, Input);
    return Ret;
}

BOOL
WINAPI
GetPointerDeviceRects(
    _In_ HANDLE device,
    _Out_ RECT *deviceRect,
    _Out_ RECT *displayRect)
{
    if (device == NULL || deviceRect == NULL || displayRect == NULL)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    return NtUserGetPointerDeviceRects(device, deviceRect, displayRect);
}

BOOL
WINAPI
GetPointerFrameTouchInfoHistory(
    _In_ UINT32 pointerId,
    _Inout_ UINT32 *entriesCount,
    _Inout_ UINT32 *pointerCount,
    _Out_writes_(*entriesCount * *pointerCount) POINTER_TOUCH_INFO *touchInfo)
{
    return PointerQueryHistory(pointerId, PT_TOUCH, sizeof(*touchInfo), entriesCount, pointerCount, touchInfo);
}

BOOL
WINAPI
GetPointerPenInfo(
    _In_ UINT32 pointerId,
    _Out_ POINTER_PEN_INFO *penInfo)
{
    return PointerQuery(pointerId, PT_PEN, sizeof(*penInfo), penInfo);
}

BOOL
WINAPI
GetPointerPenInfoHistory(
    _In_ UINT32 pointerId,
    _Inout_ UINT32 *entriesCount,
    _Out_writes_(*entriesCount) POINTER_PEN_INFO *penInfo)
{
    return PointerQueryOwnHistory(pointerId, PT_PEN, sizeof(*penInfo), entriesCount, penInfo);
}

BOOL
WINAPI
InitializeTouchInjection(
    _In_ UINT32 maxCount,
    _In_ DWORD dwMode)
{
    return NtUserInitializeTouchInjection(maxCount, dwMode);
}

BOOL
WINAPI
InjectTouchInput(
    _In_ UINT32 count,
    _In_reads_(count) const POINTER_TOUCH_INFO *contacts)
{
    return NtUserInjectTouchInput(count, contacts);
}

/* TODO: the messages of the other pointers of the frame */
BOOL
WINAPI
SkipPointerFrameMessages(
    _In_ UINT32 pointerId)
{
    POINTER_INFO Info;

    return GetPointerInfo(pointerId, &Info);
}

BOOL
WINAPI
GetPointerCursorId(
    _In_ UINT32 pointerId,
    _Out_ UINT32 *cursorId)
{
    ULONG Cursor;

    if (cursorId == NULL)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!NtUserCallTwoParam(pointerId, (DWORD_PTR)&Cursor, ROS_POINTER_GETCURSOR))
        return FALSE;
    *cursorId = Cursor;
    return TRUE;
}

BOOL
WINAPI
IsWindowArranged(
    _In_ HWND hwnd)
{
    if (!IsWindow(hwnd))
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    return FALSE;
}

BOOL
WINAPI
GetPointerFramePenInfo(
    _In_ UINT32 pointerId,
    _Inout_ UINT32 *pointerCount,
    _Out_writes_opt_(*pointerCount) POINTER_PEN_INFO *penInfo)
{
    return PointerQueryFrame(pointerId, PT_PEN, sizeof(*penInfo), pointerCount, penInfo);
}

BOOL
WINAPI
GetPointerFramePenInfoHistory(
    _In_ UINT32 pointerId,
    _Inout_ UINT32 *entriesCount,
    _Inout_ UINT32 *pointerCount,
    _Out_writes_opt_(*entriesCount * *pointerCount) POINTER_PEN_INFO *penInfo)
{
    return PointerQueryHistory(pointerId, PT_PEN, sizeof(*penInfo), entriesCount, pointerCount, penInfo);
}

BOOL
WINAPI
GetPointerInputTransform(
    _In_ UINT32 pointerId,
    _In_ UINT32 historyCount,
    _Out_writes_(historyCount) INPUT_TRANSFORM *inputTransform)
{
    POINTER_INFO Info;

    if (historyCount == 0 || inputTransform == NULL)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!GetPointerInfo(pointerId, &Info))
        return FALSE;
    if (!(Info.pointerFlags & POINTER_FLAG_HASTRANSFORM))
    {
        SetLastError(ERROR_NO_DATA);
        return FALSE;
    }
    return NtUserGetPointerInputTransform(pointerId, historyCount, inputTransform);
}

#define HID_USAGE_PAGE_GENERIC 0x01
#define HID_USAGE_PAGE_DIGITIZER 0x0D
#define HID_USAGE_PAGE_VENDOR 0xFF00
#define HID_UNIT_INCH 0x33
#define HID_EXPONENT_HUNDREDTH 14

static
VOID
TouchDeviceProperty(
    _Out_ POINTER_DEVICE_PROPERTY *Property,
    _In_ USHORT Page,
    _In_ USHORT Usage,
    _In_ INT32 LogicalMax,
    _In_ INT32 PhysicalMax)
{
    Property->logicalMin = 0;
    Property->logicalMax = LogicalMax;
    Property->physicalMin = 0;
    Property->physicalMax = PhysicalMax;
    Property->unit = PhysicalMax ? HID_UNIT_INCH : 0;
    Property->unitExponent = PhysicalMax ? HID_EXPONENT_HUNDREDTH : 0;
    Property->usagePageId = Page;
    Property->usageId = Usage;
}

BOOL
WINAPI
GetPointerDeviceProperties(
    _In_ HANDLE device,
    _Inout_ UINT32 *propertyCount,
    _Out_writes_opt_(*propertyCount) POINTER_DEVICE_PROPERTY *pointerProperties)
{
    POINTER_DEVICE_PROPERTY Properties[11];
    ROS_POINTER_DEVICE Device;
    UINT32 Count, Capacity;
    INT32 Width, Height;
    HDC Screen;

    if (device == NULL || propertyCount == NULL)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!NtUserCallTwoParam((DWORD_PTR)device, (DWORD_PTR)&Device, ROS_POINTER_GETDEVICE))
        return FALSE;

    Count = Device.Type == POINTER_DEVICE_TYPE_TOUCH ? 10 : 11;
    Capacity = *propertyCount;
    *propertyCount = Count;
    if (pointerProperties == NULL)
        return TRUE;
    if (Capacity < Count)
    {
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return FALSE;
    }

    Screen = GetDC(NULL);
    Width = GetDeviceCaps(Screen, HORZSIZE) * 1000 / 254;
    Height = GetDeviceCaps(Screen, VERTSIZE) * 1000 / 254;
    ReleaseDC(NULL, Screen);

    if (Device.Type != POINTER_DEVICE_TYPE_TOUCH)
    {
        TouchDeviceProperty(&Properties[0], HID_USAGE_PAGE_GENERIC, 0x30, GetSystemMetrics(SM_CXVIRTUALSCREEN), Width);
        TouchDeviceProperty(&Properties[1], HID_USAGE_PAGE_GENERIC, 0x31, GetSystemMetrics(SM_CYVIRTUALSCREEN), Height);
        TouchDeviceProperty(&Properties[2], HID_USAGE_PAGE_DIGITIZER, 0x30, 1024, 0);
        TouchDeviceProperty(&Properties[3], HID_USAGE_PAGE_DIGITIZER, 0x41, 359, 0);
        TouchDeviceProperty(&Properties[4], HID_USAGE_PAGE_DIGITIZER, 0x3D, 90, 0);
        TouchDeviceProperty(&Properties[5], HID_USAGE_PAGE_DIGITIZER, 0x3E, 90, 0);
        TouchDeviceProperty(&Properties[6], HID_USAGE_PAGE_DIGITIZER, 0x42, 1, 0);
        TouchDeviceProperty(&Properties[7], HID_USAGE_PAGE_DIGITIZER, 0x44, 1, 0);
        TouchDeviceProperty(&Properties[8], HID_USAGE_PAGE_DIGITIZER, 0x3C, 1, 0);
        TouchDeviceProperty(&Properties[9], HID_USAGE_PAGE_DIGITIZER, 0x45, 1, 0);
        TouchDeviceProperty(&Properties[10], HID_USAGE_PAGE_DIGITIZER, 0x32, 1, 0);
        Properties[4].logicalMin = -90;
        Properties[5].logicalMin = -90;
        CopyMemory(pointerProperties, Properties, Count * sizeof(*Properties));
        return TRUE;
    }

    TouchDeviceProperty(&Properties[0], HID_USAGE_PAGE_DIGITIZER, 0x51, 1, Height);
    TouchDeviceProperty(&Properties[1], HID_USAGE_PAGE_DIGITIZER, 0x3F, 359, Height);
    TouchDeviceProperty(&Properties[2], HID_USAGE_PAGE_DIGITIZER, 0x48, 32768, Height);
    TouchDeviceProperty(&Properties[3], HID_USAGE_PAGE_DIGITIZER, 0x49, 32768, Height);
    TouchDeviceProperty(&Properties[4], HID_USAGE_PAGE_DIGITIZER, 0x30, 1024, Height);
    TouchDeviceProperty(&Properties[5], HID_USAGE_PAGE_GENERIC, 0x30, GetSystemMetrics(SM_CXVIRTUALSCREEN), Width);
    TouchDeviceProperty(&Properties[6], HID_USAGE_PAGE_GENERIC, 0x31, GetSystemMetrics(SM_CYVIRTUALSCREEN), Height);
    TouchDeviceProperty(&Properties[7], HID_USAGE_PAGE_VENDOR, 0xCF, 1, 0);
    TouchDeviceProperty(&Properties[8], HID_USAGE_PAGE_DIGITIZER, 0x42, 1, 0);
    TouchDeviceProperty(&Properties[9], HID_USAGE_PAGE_DIGITIZER, 0x32, 1, 0);
    CopyMemory(pointerProperties, Properties, Count * sizeof(*Properties));
    return TRUE;
}

BOOL
WINAPI
GetRawPointerDeviceData(
    _In_ UINT32 pointerId,
    _In_ UINT32 historyCount,
    _In_ UINT32 propertiesCount,
    _In_reads_(propertiesCount) POINTER_DEVICE_PROPERTY *pProperties,
    _Out_writes_(historyCount * propertiesCount) LONG *pValues)
{
    return NtUserGetRawPointerDeviceData(pointerId, historyCount, propertiesCount, pProperties, pValues);
}

BOOL
WINAPI
RegisterTouchPadCapable(
    _In_ BOOL Capable)
{
    UNREFERENCED_PARAMETER(Capable);

    return TRUE;
}

NTSTATUS
WINAPI
User32CallDelegateProcFromKernel(PVOID Arguments, ULONG ArgumentLength)
{
    PDELEGATEPROC_CALLBACK_ARGUMENTS Common = Arguments;
    INT Result;

    if (ArgumentLength != sizeof(*Common))
        return STATUS_INFO_LENGTH_MISMATCH;

    Result = Common->Proc(&Common->Msg, Common->Context);
    return ZwCallbackReturn(&Result, sizeof(Result), STATUS_SUCCESS);
}
