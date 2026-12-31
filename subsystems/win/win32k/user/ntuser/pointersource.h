/*
 * PROJECT:     LiberNT Win32k subsystem
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Sources of touch and pen contacts
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#define POINTER_INJECTED_TOUCH_CURSOR 1
#define POINTER_INJECTED_PEN_CURSOR 2
#define POINTER_FIRST_DEVICE_CURSOR 4
#define POINTER_PRODUCT_LENGTH 128

typedef struct _POINTER_TOUCH_SLOT
{
    BOOLEAN Active;
    BOOLEAN Primary;
    BOOLEAN Confidence;
    BOOLEAN Entering;
    BOOLEAN InRange;
    BOOLEAN Touching;
    UCHAR Event;
    ULONG ContactId;
    UINT32 PointerId;
    POINT Pt;
    HWND hwndTopLevel;
    HWND hwndHover;
    TOUCH_CONTACT_DETAIL Detail;
} POINTER_TOUCH_SLOT, *PPOINTER_TOUCH_SLOT;

typedef struct _POINTER_TOUCH_SOURCE
{
    LIST_ENTRY ListEntry;
    PPROCESSINFO Owner;
    HANDLE Synthetic;
    HANDLE Device;
    ULONG StartingCursor;
    BOOLEAN Pen;
    BOOLEAN Hardware;
    BOOLEAN InRange;
    UNICODE_STRING Path;
    WCHAR Product[POINTER_PRODUCT_LENGTH];
    ULONG Capacity;
    POINTER_TOUCH_SLOT Slots[ANYSIZE_ARRAY];
} POINTER_TOUCH_SOURCE, *PPOINTER_TOUCH_SOURCE;

struct _ROS_POINTER_CONTACT;

HANDLE FASTCALL PointerSourceDevice(PPOINTER_TOUCH_SOURCE Source);
VOID FASTCALL PointerRemoveSource(PPOINTER_TOUCH_SOURCE Source);
VOID FASTCALL PointerUpdateRange(PPOINTER_TOUCH_SOURCE Source);
HWND FASTCALL PointerGetTarget(const POINTER_TOUCH_SOURCE *Source);
BOOL FASTCALL PointerInjectContacts(PPOINTER_TOUCH_SOURCE Source, ULONG Count, const struct _ROS_POINTER_CONTACT *Contacts, POINT Origin);
BOOL FASTCALL PointerGetCursor(UINT32 PointerId, PULONG Cursor);
VOID FASTCALL PointerDestroySynthetic(PPROCESSINFO ppi);
