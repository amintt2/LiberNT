/*
 * PROJECT:     LiberNT Win32k subsystem
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Pointer devices, synthetic pointers and windows that get the input of a pointer type
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <win32k.h>
#include <libernt/usertouch.h>
#include "pointersource.h"

#define POINTER_FIRST_SYNTHETIC 0x20004
#define POINTER_SYNTHETIC_STEP 4
#define POINTER_MAX_SYNTHETIC 16

typedef struct _POINTER_NOTIFY
{
    LIST_ENTRY ListEntry;
    HWND Window;
    BOOLEAN Range;
} POINTER_NOTIFY, *PPOINTER_NOTIFY;

static LIST_ENTRY gPointerSources = { &gPointerSources, &gPointerSources };
static LIST_ENTRY gPointerNotify = { &gPointerNotify, &gPointerNotify };
static ULONG gPointerNextCursor = POINTER_FIRST_DEVICE_CURSOR;
static ULONG gPointerNextSynthetic = POINTER_FIRST_SYNTHETIC;

/* A screen can attach before raw input knows it, so the handle is looked up when it is needed */
HANDLE
FASTCALL
PointerSourceDevice(
    _Inout_ PPOINTER_TOUCH_SOURCE Source)
{
    if (!Source->Device && Source->Hardware)
        Source->Device = RawInputFindHidHandle(&Source->Path);
    if (Source->Device)
        return Source->Device;
    return Source->Pen ? PEN_INJECTION_DEVICE : TOUCH_INJECTION_DEVICE;
}

static
VOID
PointerNotifyWindows(
    _In_ UINT Message,
    _In_ WPARAM wParam,
    _In_ LPARAM lParam)
{
    PLIST_ENTRY Entry, Next;
    PPOINTER_NOTIFY Notify;

    for (Entry = gPointerNotify.Flink; Entry != &gPointerNotify; Entry = Next)
    {
        Next = Entry->Flink;
        Notify = CONTAINING_RECORD(Entry, POINTER_NOTIFY, ListEntry);
        if (!ValidateHwndNoErr(Notify->Window))
        {
            RemoveEntryList(Entry);
            ExFreePoolWithTag(Notify, USERTAG_HIDDATA);
        }
        else if (Notify->Range || Message == WM_POINTERDEVICECHANGE)
        {
            UserPostMessage(Notify->Window, Message, wParam, lParam);
        }
    }
}

VOID
FASTCALL
PointerUpdateRange(
    _Inout_ PPOINTER_TOUCH_SOURCE Source)
{
    BOOLEAN InRange = FALSE;
    ULONG Index;

    for (Index = 0; Index < Source->Capacity && !InRange; Index++)
        InRange = Source->Slots[Index].Active;
    if (InRange == Source->InRange)
        return;
    Source->InRange = InRange;
    PointerNotifyWindows(InRange ? WM_POINTERDEVICEINRANGE : WM_POINTERDEVICEOUTOFRANGE, 0, (LPARAM)PointerSourceDevice(Source));
}

VOID
NTAPI
PointerAddHardware(
    _Inout_ PPOINTER_TOUCH_SOURCE Source,
    _In_ PCUNICODE_STRING Path,
    _In_ PCWSTR Product)
{
    ASSERT(UserIsEnteredExclusive());
    ASSERT(!Source->Hardware && !Source->Owner);

    Source->Path.Buffer = ExAllocatePoolWithTag(PagedPool, Path->Length, USERTAG_HIDDATA);
    if (Source->Path.Buffer)
    {
        RtlCopyMemory(Source->Path.Buffer, Path->Buffer, Path->Length);
        Source->Path.Length = Path->Length;
        Source->Path.MaximumLength = Path->Length;
    }
    RtlStringCchCopyW(Source->Product, RTL_NUMBER_OF(Source->Product), Product);
    Source->StartingCursor = gPointerNextCursor++;
    Source->Hardware = TRUE;
    InsertTailList(&gPointerSources, &Source->ListEntry);
    PointerNotifyWindows(WM_POINTERDEVICECHANGE, PDC_ARRIVAL, (LPARAM)PointerSourceDevice(Source));
}

VOID
FASTCALL
PointerRemoveSource(
    _Inout_ PPOINTER_TOUCH_SOURCE Source)
{
    /* Injected touch is never in the list, and RemoveEntryList stops the system for an entry that is in none */
    if (!IsListEmpty(&Source->ListEntry))
    {
        RemoveEntryList(&Source->ListEntry);
        InitializeListHead(&Source->ListEntry);
    }
    if (Source->Hardware)
        PointerNotifyWindows(WM_POINTERDEVICECHANGE, PDC_REMOVAL, (LPARAM)PointerSourceDevice(Source));
    if (Source->Path.Buffer)
        ExFreePoolWithTag(Source->Path.Buffer, USERTAG_HIDDATA);
    RtlInitEmptyUnicodeString(&Source->Path, NULL, 0);
}

static
PPOINTER_TOUCH_SOURCE
PointerFindSynthetic(
    _In_ HANDLE Handle)
{
    PPROCESSINFO ppi = PsGetCurrentProcessWin32Process();
    PPOINTER_TOUCH_SOURCE Source;
    PLIST_ENTRY Entry;

    for (Entry = gPointerSources.Flink; Entry != &gPointerSources; Entry = Entry->Flink)
    {
        Source = CONTAINING_RECORD(Entry, POINTER_TOUCH_SOURCE, ListEntry);
        if (Source->Synthetic && Source->Synthetic == Handle && Source->Owner == ppi)
            return Source;
    }
    EngSetLastError(ERROR_INVALID_PARAMETER);
    return NULL;
}

VOID
FASTCALL
PointerDestroySynthetic(
    _In_ PPROCESSINFO ppi)
{
    PPOINTER_TOUCH_SOURCE Source;
    PLIST_ENTRY Entry, Next;

    ASSERT(UserIsEnteredExclusive());
    for (Entry = gPointerSources.Flink; Entry != &gPointerSources; Entry = Next)
    {
        Next = Entry->Flink;
        Source = CONTAINING_RECORD(Entry, POINTER_TOUCH_SOURCE, ListEntry);
        if (Source->Synthetic && Source->Owner == ppi)
            PointerDestroyTouchSource(Source);
    }
}

static
DWORD_PTR
PointerCreateSynthetic(
    _In_ ULONG Type,
    _In_ ULONG MaxCount)
{
    PPROCESSINFO ppi = PsGetCurrentProcessWin32Process();
    PPOINTER_TOUCH_SOURCE Source;
    PLIST_ENTRY Entry;
    ULONG Owned = 0;

    if ((Type != PT_TOUCH && Type != PT_PEN) || !MaxCount || MaxCount > (Type == PT_PEN ? 1 : MAX_TOUCH_COUNT))
    {
        EngSetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    for (Entry = gPointerSources.Flink; Entry != &gPointerSources; Entry = Entry->Flink)
    {
        Source = CONTAINING_RECORD(Entry, POINTER_TOUCH_SOURCE, ListEntry);
        if (Source->Synthetic && Source->Owner == ppi)
            Owned++;
    }
    /* The devices take memory that is never paged out */
    Source = Owned < POINTER_MAX_SYNTHETIC ? PointerCreateTouchSource(MaxCount) : NULL;
    if (!Source)
    {
        EngSetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return 0;
    }
    Source->Owner = ppi;
    Source->Pen = Type == PT_PEN;
    Source->StartingCursor = Source->Pen ? POINTER_INJECTED_PEN_CURSOR : POINTER_INJECTED_TOUCH_CURSOR;
    Source->Synthetic = UlongToHandle(gPointerNextSynthetic);
    gPointerNextSynthetic += POINTER_SYNTHETIC_STEP;
    if (gPointerNextSynthetic < POINTER_FIRST_SYNTHETIC)
        gPointerNextSynthetic = POINTER_FIRST_SYNTHETIC;
    InsertTailList(&gPointerSources, &Source->ListEntry);
    return (DWORD_PTR)Source->Synthetic;
}

static
BOOL
PointerInjectSynthetic(
    _In_ HANDLE Handle,
    _In_ const ROS_POINTER_INPUT *Input)
{
    PPOINTER_TOUCH_SOURCE Source = PointerFindSynthetic(Handle);
    PROS_POINTER_CONTACT Contacts = NULL;
    NTSTATUS Status = STATUS_SUCCESS;
    ULONG Count = 0;
    POINT Origin;
    BOOL Ret;

    if (!Source)
        return FALSE;
    _SEH2_TRY
    {
        ProbeForRead(Input, sizeof(*Input), sizeof(ULONG));
        Count = *(volatile const ULONG *)&Input->Count;
        if (Count && Count <= Source->Capacity)
        {
            ProbeForRead(Input->Contacts, Count * sizeof(*Contacts), sizeof(ULONG));
            Contacts = ExAllocatePoolWithTag(PagedPool, Count * sizeof(*Contacts), USERTAG_HIDDATA);
            if (Contacts)
                RtlCopyMemory(Contacts, Input->Contacts, Count * sizeof(*Contacts));
        }
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        Status = _SEH2_GetExceptionCode();
    }
    _SEH2_END;

    if (!NT_SUCCESS(Status) || !Contacts)
    {
        if (Contacts)
            ExFreePoolWithTag(Contacts, USERTAG_HIDDATA);
        if (!NT_SUCCESS(Status))
            EngSetLastError(ERROR_NOACCESS);
        else
            EngSetLastError(Count && Count <= Source->Capacity ? ERROR_NOT_ENOUGH_MEMORY : ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    Origin.x = UserGetSystemMetrics(SM_XVIRTUALSCREEN);
    Origin.y = UserGetSystemMetrics(SM_YVIRTUALSCREEN);
    Ret = PointerInjectContacts(Source, Count, Contacts, Origin);
    ExFreePoolWithTag(Contacts, USERTAG_HIDDATA);
    return Ret;
}

static
VOID
PointerFillDevice(
    _In_ HANDLE Handle,
    _Inout_opt_ PPOINTER_TOUCH_SOURCE Source,
    _Out_ PROS_POINTER_DEVICE Device)
{
    PMONITOR Monitor = UserGetPrimaryMonitor();
    BOOLEAN Pen = Source ? Source->Pen : Handle == PEN_INJECTION_DEVICE;

    RtlZeroMemory(Device, sizeof(*Device));
    Device->Device = HandleToUlong(Handle);
    Device->Type = Pen ? POINTER_DEVICE_TYPE_INTEGRATED_PEN : POINTER_DEVICE_TYPE_TOUCH;
    Device->Monitor = Monitor ? HandleToUlong(UserHMGetHandle(Monitor)) : 0;
    Device->CursorCount = Pen ? 2 : 1;
    if (Source)
    {
        Device->Hardware = TRUE;
        Device->StartingCursor = Source->StartingCursor;
        Device->MaxContacts = Source->Capacity;
        RtlCopyMemory(Device->Product, Source->Product, sizeof(Device->Product));
    }
    else
    {
        Device->StartingCursor = Pen ? POINTER_INJECTED_PEN_CURSOR : POINTER_INJECTED_TOUCH_CURSOR;
        Device->MaxContacts = Pen ? 1 : MAX_TOUCH_COUNT;
    }
}

static
BOOLEAN
PointerCopyDevice(
    _In_ const ROS_POINTER_DEVICE *Device,
    _Out_ PROS_POINTER_DEVICE Buffer)
{
    BOOLEAN Success = TRUE;

    _SEH2_TRY
    {
        ProbeForWrite(Buffer, sizeof(*Buffer), sizeof(ULONG));
        *Buffer = *Device;
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        EngSetLastError(ERROR_NOACCESS);
        Success = FALSE;
    }
    _SEH2_END;
    return Success;
}

static
ULONG
PointerListDevices(
    _Out_writes_opt_(Capacity) PROS_POINTER_DEVICE Buffer,
    _In_ ULONG Capacity)
{
    PPOINTER_TOUCH_SOURCE Source;
    ROS_POINTER_DEVICE Device;
    PLIST_ENTRY Entry;
    ULONG Count = 0;

    for (Entry = gPointerSources.Flink; Entry != &gPointerSources; Entry = Entry->Flink)
    {
        Source = CONTAINING_RECORD(Entry, POINTER_TOUCH_SOURCE, ListEntry);
        if (!Source->Hardware)
            continue;
        if (Buffer && Count < Capacity)
        {
            PointerFillDevice(PointerSourceDevice(Source), Source, &Device);
            if (!PointerCopyDevice(&Device, &Buffer[Count]))
                return ROS_POINTER_FAILED;
        }
        Count++;
    }
    return Count;
}

static
BOOL
PointerQueryDevice(
    _In_ HANDLE Handle,
    _Out_ PROS_POINTER_DEVICE Buffer)
{
    PPOINTER_TOUCH_SOURCE Source = NULL;
    ROS_POINTER_DEVICE Device;
    PLIST_ENTRY Entry;

    for (Entry = gPointerSources.Flink; Entry != &gPointerSources; Entry = Entry->Flink)
    {
        Source = CONTAINING_RECORD(Entry, POINTER_TOUCH_SOURCE, ListEntry);
        if (Source->Hardware && PointerSourceDevice(Source) == Handle)
            break;
    }
    if (Entry == &gPointerSources)
        Source = NULL;
    if (!Source && Handle != TOUCH_INJECTION_DEVICE && Handle != PEN_INJECTION_DEVICE)
    {
        EngSetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    }
    PointerFillDevice(Handle, Source, &Device);
    return PointerCopyDevice(&Device, Buffer);
}

static
BOOL
PointerSetNotify(
    _In_ PWND Window,
    _In_ BOOLEAN Range)
{
    PPOINTER_NOTIFY Notify = NULL;
    PLIST_ENTRY Entry, Next;
    HWND Handle = UserHMGetHandle(Window);

    if (Window->head.pti->ppi != PsGetCurrentProcessWin32Process())
    {
        EngSetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    for (Entry = gPointerNotify.Flink; Entry != &gPointerNotify; Entry = Next)
    {
        PPOINTER_NOTIFY Item = CONTAINING_RECORD(Entry, POINTER_NOTIFY, ListEntry);

        Next = Entry->Flink;
        if (Item->Window == Handle)
        {
            Notify = Item;
        }
        else if (!ValidateHwndNoErr(Item->Window))
        {
            RemoveEntryList(Entry);
            ExFreePoolWithTag(Item, USERTAG_HIDDATA);
        }
    }
    if (!Notify)
    {
        Notify = ExAllocatePoolZero(PagedPool, sizeof(*Notify), USERTAG_HIDDATA);
        if (!Notify)
        {
            EngSetLastError(ERROR_NOT_ENOUGH_MEMORY);
            return FALSE;
        }
        Notify->Window = Handle;
        InsertTailList(&gPointerNotify, &Notify->ListEntry);
    }
    Notify->Range = Range;
    return TRUE;
}

static
BOOLEAN
PointerHasUIAccess(VOID)
{
    ULONG UIAccess = 0, Length;
    HANDLE Token;
    NTSTATUS Status;

    Status = ZwOpenProcessTokenEx(NtCurrentProcess(), TOKEN_QUERY, OBJ_KERNEL_HANDLE, &Token);
    if (!NT_SUCCESS(Status))
        return FALSE;
    Status = ZwQueryInformationToken(Token, TokenUIAccess, &UIAccess, sizeof(UIAccess), &Length);
    ZwClose(Token);
    return NT_SUCCESS(Status) && UIAccess;
}

static
BOOL
PointerSetTarget(
    _In_ HWND Handle,
    _In_ ULONG Type,
    _In_ BOOLEAN Register)
{
    PWND Window;
    HWND *Target;

    if (!PointerHasUIAccess())
    {
        EngSetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    if (Type != PT_TOUCH && Type != PT_PEN)
    {
        EngSetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    Window = UserGetWindowObject(Handle);
    if (!Window)
        return FALSE;
    if (Window->head.pti != PsGetCurrentThreadWin32Thread() || !Window->head.rpdesk)
    {
        EngSetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }

    Target = &Window->head.rpdesk->PointerTargets[Type == PT_PEN];
    if (!Register)
    {
        if (*Target == Handle)
            *Target = NULL;
        return TRUE;
    }
    if (*Target && ValidateHwndNoErr(*Target))
    {
        EngSetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    *Target = Handle;
    return TRUE;
}

/* What the owner of the window injects goes its normal way */
HWND
FASTCALL
PointerGetTarget(
    _In_ const POINTER_TOUCH_SOURCE *Source)
{
    HWND Target = gpdeskInputDesktop ? gpdeskInputDesktop->PointerTargets[Source->Pen] : NULL;
    PWND Window = Target ? ValidateHwndNoErr(Target) : NULL;

    return Window && Window->head.pti->ppi != Source->Owner ? Target : NULL;
}

static
BOOL
PointerCopyCursor(
    _In_ UINT32 PointerId,
    _Out_ PULONG Buffer)
{
    BOOL Success = TRUE;
    ULONG Cursor;

    if (!PointerGetCursor(PointerId, &Cursor))
        return FALSE;
    _SEH2_TRY
    {
        ProbeForWrite(Buffer, sizeof(*Buffer), sizeof(ULONG));
        *Buffer = Cursor;
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        EngSetLastError(ERROR_NOACCESS);
        Success = FALSE;
    }
    _SEH2_END;
    return Success;
}

DWORD_PTR
FASTCALL
UserPointerRoutine(
    _In_ DWORD_PTR Param1,
    _In_ DWORD_PTR Param2,
    _In_ DWORD Routine)
{
    PPOINTER_TOUCH_SOURCE Source;
    PWND Window;

    ASSERT(UserIsEnteredExclusive());
    switch (Routine)
    {
        case ROS_POINTER_GETDEVICES:
            return PointerListDevices((PROS_POINTER_DEVICE)Param1, (ULONG)Param2);

        case ROS_POINTER_GETDEVICE:
            return PointerQueryDevice((HANDLE)Param1, (PROS_POINTER_DEVICE)Param2);

        case ROS_POINTER_GETCURSOR:
            return PointerCopyCursor((UINT32)Param1, (PULONG)Param2);

        case ROS_POINTER_CREATE:
            return PointerCreateSynthetic((ULONG)Param1, (ULONG)Param2);

        case ROS_POINTER_DESTROY:
            Source = PointerFindSynthetic((HANDLE)Param1);
            if (!Source)
                return FALSE;
            PointerDestroyTouchSource(Source);
            return TRUE;

        case ROS_POINTER_INJECT:
            return PointerInjectSynthetic((HANDLE)Param1, (const ROS_POINTER_INPUT *)Param2);

        case ROS_POINTER_SETTARGET:
        case ROS_POINTER_CLEARTARGET:
            return PointerSetTarget((HWND)Param1, (ULONG)Param2, Routine == ROS_POINTER_SETTARGET);

        case ROS_POINTER_NOTIFY:
            Window = UserGetWindowObject((HWND)Param1);
            return Window ? PointerSetNotify(Window, Param2 != 0) : FALSE;
    }
    return FALSE;
}
