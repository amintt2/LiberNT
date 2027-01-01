/*
 * PROJECT:     LiberNT Win32k subsystem
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Seldom used options of a window: shutdown reason, feedback, tooltip dismissal, boost, DDE quality
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <win32k.h>

#define USERTAG_WINDOWOPTIONS 'owsU'
#define MAXIMUM_BOOST_PROCESSES 32
#define FEEDBACK_FIRST FEEDBACK_TOUCH_CONTACTVISUALIZATION
#define FEEDBACK_LAST FEEDBACK_GESTURE_PRESSANDTAP

typedef struct _WINDOW_OPTIONS
{
    LIST_ENTRY ListEntry;
    HWND Window;
    PWSTR BlockReason;
    ULONG BlockReasonLength;
    ULONG FeedbackConfigured;
    ULONG FeedbackEnabled;
    BOOLEAN DismissTooltip;
    BOOLEAN DdeClient;
    BOOLEAN Boosted;
    BOOLEAN DdeQosSet;
    SECURITY_QUALITY_OF_SERVICE DdeQos;
    ULONG BoostCount;
    PEPROCESS Boost[MAXIMUM_BOOST_PROCESSES];
} WINDOW_OPTIONS, *PWINDOW_OPTIONS;

extern SECURITY_QUALITY_OF_SERVICE gqosDefault;

static LIST_ENTRY OptionsList = { &OptionsList, &OptionsList };
static HWND BoostedWindow;

static
PWINDOW_OPTIONS
IntGetWindowOptions(
    _In_ PWND Window)
{
    return (PWINDOW_OPTIONS)UserGetProp(Window, AtomWindowOptions, TRUE);
}

static
PWINDOW_OPTIONS
IntMakeWindowOptions(
    _In_ PWND Window)
{
    PWINDOW_OPTIONS Options = IntGetWindowOptions(Window);

    if (Options != NULL)
        return Options;

    Options = ExAllocatePoolZero(PagedPool, sizeof(*Options), USERTAG_WINDOWOPTIONS);
    if (Options != NULL && !UserSetProp(Window, AtomWindowOptions, (HANDLE)Options, TRUE))
    {
        ExFreePoolWithTag(Options, USERTAG_WINDOWOPTIONS);
        Options = NULL;
    }
    if (Options == NULL)
    {
        EngSetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    Options->Window = UserHMGetHandle(Window);
    InsertTailList(&OptionsList, &Options->ListEntry);
    return Options;
}

static
VOID
IntSetBoost(
    _In_ PWINDOW_OPTIONS Options,
    _In_ BOOLEAN Boost)
{
    PEPROCESS Foreground = gptiForeground ? gptiForeground->ppi->peProcess : NULL;
    ULONG Index;

    if (Options->Boosted == Boost)
        return;
    Options->Boosted = Boost;
    for (Index = 0; Index < Options->BoostCount; Index++)
    {
        if (Options->Boost[Index] != Foreground)
        {
            PsSetProcessPriorityByClass(Options->Boost[Index],
                                        Boost ? PsProcessPriorityForeground : PsProcessPriorityBackground);
        }
    }
}

static
VOID
IntClearBoost(
    _In_ PWINDOW_OPTIONS Options)
{
    IntSetBoost(Options, FALSE);
    while (Options->BoostCount != 0)
        ObDereferenceObject(Options->Boost[--Options->BoostCount]);
}

VOID
IntFreeWindowOptions(
    _In_ PWND Window)
{
    PWINDOW_OPTIONS Options = (PWINDOW_OPTIONS)UserRemoveProp(Window, AtomWindowOptions, TRUE);

    if (Options == NULL)
        return;
    IntClearBoost(Options);
    RemoveEntryList(&Options->ListEntry);
    if (Options->BlockReason != NULL)
        ExFreePoolWithTag(Options->BlockReason, USERTAG_WINDOWOPTIONS);
    ExFreePoolWithTag(Options, USERTAG_WINDOWOPTIONS);
}

VOID
IntUpdateForegroundBoost(
    _In_opt_ PWND Foreground)
{
    HWND Handle = Foreground ? UserHMGetHandle(Foreground) : NULL;
    PWINDOW_OPTIONS Options;
    PWND Previous;

    if (Handle == BoostedWindow)
        return;
    Previous = BoostedWindow ? ValidateHwndNoErr(BoostedWindow) : NULL;
    BoostedWindow = Handle;
    if (Previous != NULL && (Options = IntGetWindowOptions(Previous)) != NULL)
        IntSetBoost(Options, FALSE);
    if (Foreground != NULL && (Options = IntGetWindowOptions(Foreground)) != NULL)
        IntSetBoost(Options, TRUE);
}

static
VOID
IntDismissTooltips(VOID)
{
    PWINDOW_OPTIONS Options;
    PLIST_ENTRY Entry;

    for (Entry = OptionsList.Flink; Entry != &OptionsList; Entry = Entry->Flink)
    {
        Options = CONTAINING_RECORD(Entry, WINDOW_OPTIONS, ListEntry);
        if (!Options->DismissTooltip)
            continue;
        Options->DismissTooltip = FALSE;
        UserPostMessage(Options->Window, WM_TOOLTIPDISMISS, 0, 0);
    }
}

/* Ctrl pressed and released with no other key between, or Ctrl+Shift+F10 */
VOID
IntTooltipDismissKey(
    _In_ WORD Vk,
    _In_ BOOL IsDown)
{
    static BOOL ControlDown, ControlAlone;

    if (Vk == VK_CONTROL || Vk == VK_LCONTROL || Vk == VK_RCONTROL)
    {
        if (IsDown && !ControlDown)
            ControlAlone = TRUE;
        else if (!IsDown && ControlAlone)
            IntDismissTooltips();
        if (!IsDown)
            ControlAlone = FALSE;
        ControlDown = IsDown;
        return;
    }

    ControlAlone = FALSE;
    if (Vk == VK_F10 && IsDown && IS_KEY_DOWN(gafAsyncKeyState, VK_CONTROL) && IS_KEY_DOWN(gafAsyncKeyState, VK_SHIFT))
        IntDismissTooltips();
}

VOID
IntDdeMarkClient(
    _In_ PWND Client)
{
    PWINDOW_OPTIONS Options;

    if (Client->head.pti->ppi != gptiCurrent->ppi)
        return;
    Options = IntMakeWindowOptions(Client);
    if (Options != NULL)
        Options->DdeClient = TRUE;
}

BOOL
IntDdeGetClientQos(
    _In_ PWND Client,
    _Out_ PSECURITY_QUALITY_OF_SERVICE Qos)
{
    PWINDOW_OPTIONS Options = IntGetWindowOptions(Client);

    *Qos = Options != NULL && Options->DdeQosSet ? Options->DdeQos : gqosDefault;
    return Options != NULL && Options->DdeClient;
}

/* The window, when it belongs to the calling thread */
static
PWND
IntGetOwnWindow(
    _In_ HWND hWnd)
{
    PWND Window = UserGetWindowObject(hWnd);

    if (Window != NULL && Window->head.pti != gptiCurrent)
    {
        EngSetLastError(ERROR_ACCESS_DENIED);
        return NULL;
    }
    return Window;
}

/* The window, when it belongs to the calling process */
static
PWND
IntGetProcessWindow(
    _In_ HWND hWnd)
{
    PWND Window = UserGetWindowObject(hWnd);

    if (Window != NULL && Window->head.pti->ppi != gptiCurrent->ppi)
    {
        EngSetLastError(ERROR_ACCESS_DENIED);
        return NULL;
    }
    return Window;
}

BOOL
APIENTRY
NtUserShutdownBlockReasonCreate(
    _In_ HWND hWnd,
    _In_ PUNICODE_STRING Reason)
{
    PWINDOW_OPTIONS Options;
    UNICODE_STRING String;
    NTSTATUS Status;
    PWSTR Copy;
    ULONG Length;
    PWND Window;
    BOOL Result = FALSE;

    Status = MmCopyFromCaller(&String, Reason, sizeof(String));
    if (!NT_SUCCESS(Status) || String.Buffer == NULL)
    {
        EngSetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    Length = min(String.Length / sizeof(WCHAR), MAX_STR_BLOCKREASON);

    Copy = ExAllocatePoolZero(PagedPool, (Length + 1) * sizeof(WCHAR), USERTAG_WINDOWOPTIONS);
    if (Copy == NULL)
    {
        EngSetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    Status = MmCopyFromCaller(Copy, String.Buffer, Length * sizeof(WCHAR));
    if (!NT_SUCCESS(Status))
    {
        ExFreePoolWithTag(Copy, USERTAG_WINDOWOPTIONS);
        SetLastNtError(Status);
        return FALSE;
    }

    UserEnterExclusive();
    Window = IntGetOwnWindow(hWnd);
    Options = Window ? IntMakeWindowOptions(Window) : NULL;
    if (Options != NULL)
    {
        PWSTR Old = Options->BlockReason;

        Options->BlockReason = Copy;
        Options->BlockReasonLength = Length;
        Copy = Old;
        Result = TRUE;
    }
    UserLeave();

    if (Copy != NULL)
        ExFreePoolWithTag(Copy, USERTAG_WINDOWOPTIONS);
    return Result;
}

BOOL
APIENTRY
NtUserShutdownReasonDestroy(
    _In_ HWND hWnd)
{
    PWINDOW_OPTIONS Options;
    PWND Window;

    UserEnterExclusive();
    Window = IntGetOwnWindow(hWnd);
    Options = Window ? IntGetWindowOptions(Window) : NULL;
    if (Options != NULL && Options->BlockReason != NULL)
    {
        ExFreePoolWithTag(Options->BlockReason, USERTAG_WINDOWOPTIONS);
        Options->BlockReason = NULL;
        Options->BlockReasonLength = 0;
    }
    UserLeave();
    return Window != NULL;
}

BOOL
APIENTRY
NtUserShutdownBlockReasonQuery(
    _In_ HWND hWnd,
    _Out_writes_opt_(*Count) PWSTR Buffer,
    _Inout_ PDWORD Count)
{
    WCHAR Reason[MAX_STR_BLOCKREASON + 1];
    PWINDOW_OPTIONS Options;
    ULONG Length = 0, Size;
    BOOL Found = FALSE, Result = TRUE;
    NTSTATUS Status;
    PWND Window;

    Status = MmCopyFromCaller(&Size, Count, sizeof(Size));
    if (!NT_SUCCESS(Status))
    {
        EngSetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    UserEnterShared();
    /* The screen that stops a shutdown shows the reasons of all programs */
    Window = (gptiCurrent->TIF_flags & TIF_CSRSSTHREAD) ? UserGetWindowObject(hWnd) : IntGetOwnWindow(hWnd);
    Options = Window ? IntGetWindowOptions(Window) : NULL;
    if (Options != NULL && Options->BlockReason != NULL)
    {
        Length = Options->BlockReasonLength;
        RtlCopyMemory(Reason, Options->BlockReason, (Length + 1) * sizeof(WCHAR));
        Found = TRUE;
    }
    UserLeave();

    if (!Found)
    {
        if (Window != NULL)
            EngSetLastError(ERROR_NOT_FOUND);
        return FALSE;
    }

    if (Buffer == NULL)
    {
        Length++;
    }
    else if (Size <= Length)
    {
        EngSetLastError(ERROR_INSUFFICIENT_BUFFER);
        Result = FALSE;
    }
    else
    {
        Length++;
        Status = MmCopyToCaller(Buffer, Reason, Length * sizeof(WCHAR));
    }
    if (NT_SUCCESS(Status))
        Status = MmCopyToCaller(Count, &Length, sizeof(Length));
    if (!NT_SUCCESS(Status))
    {
        SetLastNtError(Status);
        return FALSE;
    }
    return Result;
}

BOOL
APIENTRY
NtUserSetWindowFeedbackSetting(
    _In_ HWND hWnd,
    _In_ ULONG Feedback,
    _In_ DWORD Flags,
    _In_ UINT32 Size,
    _In_reads_bytes_opt_(Size) const VOID *Configuration)
{
    PWINDOW_OPTIONS Options = NULL;
    BOOL Enabled = FALSE;
    PWND Window;

    if (Feedback < FEEDBACK_FIRST || Feedback > FEEDBACK_LAST || Flags != 0 ||
        Size != (Configuration ? sizeof(BOOL) : 0) ||
        (Configuration && !NT_SUCCESS(MmCopyFromCaller(&Enabled, Configuration, sizeof(Enabled)))))
    {
        EngSetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    UserEnterExclusive();
    Window = IntGetProcessWindow(hWnd);
    if (Window != NULL)
        Options = IntMakeWindowOptions(Window);
    if (Options != NULL)
    {
        Options->FeedbackConfigured &= ~(1u << Feedback);
        Options->FeedbackEnabled &= ~(1u << Feedback);
        if (Configuration != NULL)
            Options->FeedbackConfigured |= 1u << Feedback;
        if (Enabled)
            Options->FeedbackEnabled |= 1u << Feedback;
    }
    UserLeave();
    return Options != NULL;
}

BOOL
APIENTRY
NtUserGetWindowFeedbackSetting(
    _In_ HWND hWnd,
    _In_ ULONG Feedback,
    _In_ DWORD Flags,
    _Inout_ UINT32 *Size,
    _Out_writes_bytes_opt_(*Size) PVOID Configuration)
{
    PWINDOW_OPTIONS Options;
    BOOL Found = FALSE, Enabled = FALSE;
    UINT32 Length;
    PWND Window;

    if (Feedback < FEEDBACK_FIRST || Feedback > FEEDBACK_LAST || (Flags & ~GWFS_INCLUDE_ANCESTORS) ||
        !NT_SUCCESS(MmCopyFromCaller(&Length, Size, sizeof(Length))) || Length != sizeof(BOOL))
    {
        EngSetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    UserEnterShared();
    for (Window = UserGetWindowObject(hWnd); Window != NULL && !Found; Window = Window->spwndParent)
    {
        Options = IntGetWindowOptions(Window);
        if (Options != NULL && (Options->FeedbackConfigured & (1u << Feedback)))
        {
            Found = TRUE;
            Enabled = (Options->FeedbackEnabled & (1u << Feedback)) != 0;
        }
        if (!(Flags & GWFS_INCLUDE_ANCESTORS))
            break;
    }
    UserLeave();

    if (Found && Configuration != NULL && !NT_SUCCESS(MmCopyToCaller(Configuration, &Enabled, sizeof(Enabled))))
    {
        EngSetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    return Found;
}

BOOL
APIENTRY
NtUserRegisterForTooltipDismissNotification(
    _In_ HWND hWnd,
    _In_ ULONG Flags)
{
    PWINDOW_OPTIONS Options;
    BOOL Changed = FALSE;
    PWND Window;

    if (Flags != TDF_REGISTER && Flags != TDF_UNREGISTER)
    {
        EngSetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    UserEnterExclusive();
    Window = IntGetProcessWindow(hWnd);
    if (Window != NULL)
    {
        Options = Flags == TDF_REGISTER ? IntMakeWindowOptions(Window) : IntGetWindowOptions(Window);
        if (Options != NULL)
        {
            Changed = Options->DismissTooltip != (Flags == TDF_REGISTER);
            Options->DismissTooltip = Flags == TDF_REGISTER;
        }
    }
    UserLeave();
    return Changed;
}

BOOL
APIENTRY
NtUserSetAdditionalForegroundBoostProcesses(
    _In_ HWND hWnd,
    _In_ DWORD Count,
    _In_reads_opt_(Count) PHANDLE Handles)
{
    PEPROCESS Processes[MAXIMUM_BOOST_PROCESSES];
    HANDLE Captured[MAXIMUM_BOOST_PROCESSES];
    PWINDOW_OPTIONS Options = NULL;
    NTSTATUS Status = STATUS_SUCCESS;
    ULONG Referenced = 0;
    PWND Window;

    if (Count > MAXIMUM_BOOST_PROCESSES || (Count != 0) != (Handles != NULL))
    {
        EngSetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (Count != 0)
        Status = MmCopyFromCaller(Captured, Handles, Count * sizeof(HANDLE));
    while (NT_SUCCESS(Status) && Referenced < Count)
    {
        Status = ObReferenceObjectByHandle(Captured[Referenced], PROCESS_SET_INFORMATION, *PsProcessType, UserMode,
                                           (PVOID *)&Processes[Referenced], NULL);
        if (NT_SUCCESS(Status))
            Referenced++;
    }
    if (!NT_SUCCESS(Status))
    {
        while (Referenced != 0)
            ObDereferenceObject(Processes[--Referenced]);
        SetLastNtError(Status);
        return FALSE;
    }

    UserEnterExclusive();
    Window = IntGetProcessWindow(hWnd);
    if (Window != NULL && (Window->style & WS_CHILD))
        EngSetLastError(ERROR_INVALID_PARAMETER);
    else if (Window != NULL)
        Options = IntMakeWindowOptions(Window);
    if (Options != NULL)
    {
        IntClearBoost(Options);
        RtlCopyMemory(Options->Boost, Processes, Referenced * sizeof(PEPROCESS));
        Options->BoostCount = Referenced;
        Referenced = 0;
        if (gpqForeground != NULL && gpqForeground->spwndActive == Window)
        {
            BoostedWindow = UserHMGetHandle(Window);
            IntSetBoost(Options, TRUE);
        }
    }
    UserLeave();

    while (Referenced != 0)
        ObDereferenceObject(Processes[--Referenced]);
    return Options != NULL;
}

BOOL
APIENTRY
NtUserDdeSetQualityOfService(
    _In_ HWND hwndClient,
    _In_ PSECURITY_QUALITY_OF_SERVICE pqosNew,
    _Out_opt_ PSECURITY_QUALITY_OF_SERVICE pqosPrev)
{
    SECURITY_QUALITY_OF_SERVICE New, Previous;
    PWINDOW_OPTIONS Options = NULL;
    NTSTATUS Status;
    PWND Window;

    Status = MmCopyFromCaller(&New, pqosNew, sizeof(New));
    if (!NT_SUCCESS(Status) || New.Length != sizeof(New) || !VALID_IMPERSONATION_LEVEL(New.ImpersonationLevel))
    {
        EngSetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    UserEnterExclusive();
    Window = IntGetProcessWindow(hwndClient);
    if (Window != NULL)
        Options = IntMakeWindowOptions(Window);
    if (Options != NULL)
    {
        IntDdeGetClientQos(Window, &Previous);
        Options->DdeQos = New;
        Options->DdeQosSet = TRUE;
    }
    UserLeave();
    if (Options == NULL)
        return FALSE;

    if (pqosPrev != NULL)
    {
        Status = MmCopyToCaller(pqosPrev, &Previous, sizeof(Previous));
        if (!NT_SUCCESS(Status))
        {
            SetLastNtError(Status);
            return FALSE;
        }
    }
    return TRUE;
}

/* Tells the thread whether the message it takes was sent by a 32-bit program */
VOID
UserSetWow64Message(
    _In_ PTHREADINFO pti,
    _In_ BOOL Wow64)
{
    if (!pti->pClientInfo)
        return;

    if (Wow64)
        pti->pClientInfo->CI_flags |= CI_ROS_WOW64MESSAGE;
    else
        pti->pClientInfo->CI_flags &= ~(ULONG_PTR)CI_ROS_WOW64MESSAGE;

#ifdef _WIN64
    if (PsGetCurrentProcessWow64Process())
    {
        _SEH2_TRY
        {
            PTEB Teb = NtCurrentTeb();
            LONG Offset = *(volatile LONG *)&Teb->WowTebOffset;

            if (Offset > 0)
            {
                PCLIENTINFO32 ClientInfo = (PCLIENTINFO32)((PTEB32)((PUCHAR)Teb + Offset))->Win32ClientInfo;

                ProbeForWrite(&ClientInfo->CI_flags, sizeof(ClientInfo->CI_flags), sizeof(ULONG));
                if (Wow64)
                    ClientInfo->CI_flags |= CI_ROS_WOW64MESSAGE;
                else
                    ClientInfo->CI_flags &= ~CI_ROS_WOW64MESSAGE;
            }
        }
        _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
        {
            NOTHING;
        }
        _SEH2_END;
    }
#endif
}
