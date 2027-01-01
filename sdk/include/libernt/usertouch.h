/*
 * PROJECT:     LiberNT
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Private USER calls for touch and gesture messages
 * COPYRIGHT:   Copyright 2026 Ahmed Arif <arif.ing@outlook.com>
 */
#pragma once

#define ROS_TOUCH_REGISTER       0x1007
#define ROS_TOUCH_UNREGISTER     0x1008
#define ROS_TOUCH_QUERY          0x1009
#define ROS_TOUCH_REGISTERED     0x80000000UL
#define ROS_TOUCH_VALID_FLAGS    0x00000003UL

#define ROS_TOUCH_GETINPUT       0x1020
#define ROS_TOUCH_CLOSEINPUT     0x1021
#define ROS_GESTURE_GETINFO      0x1022
#define ROS_GESTURE_CLOSEINFO    0x1023
#define ROS_GESTURE_DEFAULT      0x1024
#define ROS_GESTURE_SETCONFIG    0x1025
#define ROS_GESTURE_GETCONFIG    0x1026

#define ROS_POINTER_GETDEVICES   0x1030
#define ROS_POINTER_GETDEVICE    0x1031
#define ROS_POINTER_GETCURSOR    0x1032
#define ROS_POINTER_CREATE       0x1033
#define ROS_POINTER_DESTROY      0x1034
#define ROS_POINTER_INJECT       0x1035
#define ROS_POINTER_SETTARGET    0x1036
#define ROS_POINTER_CLEARTARGET  0x1037
#define ROS_POINTER_NOTIFY       0x1038
#define ROS_POINTER_FAILED       0xFFFFFFFFUL

/* The gestures that a window wants, with the bits of GC_PAN and its flags in the middle */
#define ROS_GESTURE_ZOOM         0x00000001UL
#define ROS_GESTURE_PAN_SHIFT    1
#define ROS_GESTURE_PAN_MASK     0x0000003EUL
#define ROS_GESTURE_ROTATE       0x00000040UL
#define ROS_GESTURE_TWOFINGERTAP 0x00000080UL
#define ROS_GESTURE_PRESSANDTAP  0x00000100UL
#define ROS_GESTURE_ALL          0x000001FFUL
#define ROS_GESTURE_PAN_SET      0x40000000UL
#define ROS_GESTURE_SET          0x80000000UL
#define ROS_GESTURE_VALID        (ROS_GESTURE_ALL | ROS_GESTURE_PAN_SET)

/* These structures are the same for 32-bit and 64-bit callers */
typedef struct _ROS_TOUCH_POINT
{
    LONG X;
    LONG Y;
    ULONG Source;
    ULONG Id;
    ULONG Flags;
    ULONG Mask;
    ULONG Time;
    ULONG ExtraInfo;
    ULONG Width;
    ULONG Height;
} ROS_TOUCH_POINT, *PROS_TOUCH_POINT;

typedef struct _ROS_TOUCH_INPUT
{
    ULONG Count;
    ROS_TOUCH_POINT Points[ANYSIZE_ARRAY];
} ROS_TOUCH_INPUT, *PROS_TOUCH_INPUT;

typedef struct _ROS_GESTURE_INFO
{
    ULONGLONG Arguments;
    ULONG Flags;
    ULONG Id;
    ULONG Target;
    LONG X;
    LONG Y;
    ULONG Instance;
    ULONG Sequence;
    ULONG Reserved;
} ROS_GESTURE_INFO, *PROS_GESTURE_INFO;

typedef struct _ROS_POINTER_DEVICE
{
    ULONG Device;
    ULONG Type;
    ULONG Monitor;
    ULONG StartingCursor;
    ULONG CursorCount;
    ULONG MaxContacts;
    ULONG Hardware;
    WCHAR Product[128];
} ROS_POINTER_DEVICE, *PROS_POINTER_DEVICE;

/* Orientation is the rotation of a pen */
typedef struct _ROS_POINTER_CONTACT
{
    ULONG Type;
    ULONG Id;
    ULONG Flags;
    LONG X;
    LONG Y;
    ULONG Mask;
    LONG Left;
    LONG Top;
    LONG Right;
    LONG Bottom;
    ULONG Orientation;
    ULONG Pressure;
    ULONG PenFlags;
    LONG TiltX;
    LONG TiltY;
} ROS_POINTER_CONTACT, *PROS_POINTER_CONTACT;

typedef struct _ROS_POINTER_INPUT
{
    ULONG Count;
    ROS_POINTER_CONTACT Contacts[ANYSIZE_ARRAY];
} ROS_POINTER_INPUT, *PROS_POINTER_INPUT;

DWORD_PTR APIENTRY NtUserCallTwoParam(DWORD_PTR Param1, DWORD_PTR Param2, DWORD Routine);
