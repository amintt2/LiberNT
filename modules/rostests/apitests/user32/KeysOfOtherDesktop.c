/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Keys typed on another desktop, such as the lock screen, stay unknown to the programs of this one
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include "precomp.h"

#define WM_TYPE (WM_APP + 1)
#define WM_STOP (WM_APP + 2)
#define WM_RELEASE (WM_APP + 3)

/* What goes wrong in a run that only checks the clean-up */
typedef enum _FAULT
{
    FAULT_NONE,
    FAULT_SWITCH,
    FAULT_FIRST_RELEASE,
    FAULT_RELEASE_TIMEOUT
} FAULT;

typedef struct _OTHER_DESKTOP
{
    HDESK Desktop;
    HANDLE Ready;
    HWND Window;
    ULONG HotKeyPresses;
    BOOL SawKey, Released;
} OTHER_DESKTOP, *POTHER_DESKTOP;

static volatile BOOL IsDown[256], Stopping;
static volatile LONG FailingReleases;

static BOOL
SendKey(BYTE Vk, DWORD Flags)
{
    INPUT Input = { INPUT_KEYBOARD };
    BOOL Release = (Flags & KEYEVENTF_KEYUP) != 0;

    if (!Release && Stopping)
        return FALSE;
    if (Release && FailingReleases > 0)
    {
        FailingReleases--;
        return FALSE;
    }
    Input.ki.wVk = Vk;
    Input.ki.dwFlags = Flags;
    /* Before the key goes down, so that a thread that ends here leaves no unknown key */
    if (!Release)
        IsDown[Vk] = TRUE;
    if (SendInput(1, &Input, sizeof(Input)) != 1)
    {
        if (!Release)
            IsDown[Vk] = FALSE;
        return FALSE;
    }
    if (Release)
        IsDown[Vk] = FALSE;
    return TRUE;
}

static BOOL
ReleaseKeys(VOID)
{
    BOOL Released = TRUE;
    ULONG Vk;

    for (Vk = 0; Vk < ARRAYSIZE(IsDown); Vk++)
    {
        if (IsDown[Vk] && !SendKey((BYTE)Vk, KEYEVENTF_KEYUP))
            Released = FALSE;
    }
    return Released;
}

static BOOL
Press(BYTE Vk, BOOL Release)
{
    return SendKey(Vk, 0) && (!Release || SendKey(Vk, KEYEVENTF_KEYUP));
}

static BOOL
IsDownInState(BYTE Vk)
{
    BYTE Keys[256];

    return GetKeyboardState(Keys) && (Keys[Vk] & 0x80);
}

static ULONG
CountMessages(UINT Wanted, WPARAM wParam)
{
    ULONG Count = 0;
    MSG Message;

    while (PeekMessageW(&Message, NULL, 0, 0, PM_REMOVE))
    {
        if (Message.message == Wanted && Message.wParam == wParam)
            Count++;
        DispatchMessageW(&Message);
    }
    return Count;
}

static DWORD WINAPI
OtherDesktopThread(PVOID Parameter)
{
    POTHER_DESKTOP Other = Parameter;
    MSG Message;

    if (SetThreadDesktop(Other->Desktop))
        Other->Window = CreateWindowW(L"STATIC", L"Other", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 10, 10, 200, 100,
                                      NULL, NULL, NULL, NULL);
    PeekMessageW(&Message, NULL, 0, 0, PM_NOREMOVE);
    SetEvent(Other->Ready);
    while (Other->Window && !Stopping && GetMessageW(&Message, NULL, 0, 0) > 0)
    {
        if (Message.message == WM_TYPE)
        {
            SetForegroundWindow(Other->Window);
            SetFocus(Other->Window);
            Other->SawKey = Press('K', TRUE) && Press('J', TRUE) && Press('L', FALSE) && GetAsyncKeyState('L') < 0;
            Other->HotKeyPresses = CountMessages(WM_KEYDOWN, 'J');
            SetEvent(Other->Ready);
        }
        else if (Message.message == WM_RELEASE)
        {
            Other->Released = ReleaseKeys();
            SetEvent(Other->Ready);
        }
        else if (Message.message == WM_STOP)
        {
            break;
        }
        DispatchMessageW(&Message);
    }
    /* Only the desktop with the input can release its keys */
    ReleaseKeys();
    if (Other->Window)
        DestroyWindow(Other->Window);
    return 0;
}

static DWORD WINAPI
NewThread(PVOID Parameter)
{
    ok(GetKeyState('K') == 0, "A new thread sees K as 0x%x\n", GetKeyState('K'));
    ok(GetKeyState('L') == 0, "A new thread sees L as 0x%x\n", GetKeyState('L'));
    return 0;
}

static VOID
CheckHidden(BYTE Vk, SHORT Before)
{
    SHORT State;

    SetLastError(0xdeadbeef);
    State = GetAsyncKeyState(Vk);
    ok(State == 0, "GetAsyncKeyState(%c) is 0x%x\n", Vk, State);
    ok(GetLastError() == ERROR_ACCESS_DENIED, "GetAsyncKeyState(%c) gave error %lu\n", Vk, GetLastError());
    State = GetKeyState(Vk);
    ok(State == Before, "GetKeyState(%c) is 0x%x, expected 0x%x\n", Vk, State, Before);
}

static BOOL
Ask(POTHER_DESKTOP Other, DWORD ThreadId, UINT Message)
{
    BOOL Posted = PostThreadMessageW(ThreadId, Message, 0, 0);

    ok(Posted, "PostThreadMessageW failed with %lu\n", GetLastError());
    return Posted && WaitForSingleObject(Other->Ready, 10000) == WAIT_OBJECT_0;
}

/* Every return leaves the rest to the clean-up of RunTest */
static VOID
CheckKeys(POTHER_DESKTOP Other, DWORD ThreadId, HDESK Input)
{
    SHORT Before[3];
    HANDLE Second;
    BOOL Done;
    ULONG i;

    for (i = 0; i < ARRAYSIZE(Before); i++)
    {
        GetAsyncKeyState('J' + i);
        Before[i] = GetKeyState('J' + i);
    }

    /* Shift goes down here, where its message is taken, and up on the other desktop */
    ok(Press(VK_LSHIFT, FALSE), "SendInput failed with %lu\n", GetLastError());
    ok(CountMessages(WM_KEYDOWN, VK_SHIFT) == 1, "No message for Shift\n");
    ok(IsDownInState(VK_SHIFT), "Shift is not down\n");

    Done = SwitchDesktop(Other->Desktop);
    ok(Done, "SwitchDesktop failed with %lu\n", GetLastError());
    if (!Done)
        return;
    Done = Ask(Other, ThreadId, WM_TYPE);
    ok(Done, "The keys were not typed\n");
    if (!Done)
        return;
    ok(Other->SawKey, "The desktop with the input does not see its own key\n");
    ok(Other->HotKeyPresses == 1, "The window there got %lu presses of J\n", Other->HotKeyPresses);
    for (i = 0; i < ARRAYSIZE(Before); i++)
        CheckHidden('J' + i, Before[i]);
    ok(CountMessages(WM_HOTKEY, 1) == 0, "A hot key tells what is typed there\n");
    Second = CreateThread(NULL, 0, NewThread, NULL, 0, NULL);
    ok(Second && WaitForSingleObject(Second, 10000) == WAIT_OBJECT_0, "The new thread did not end\n");
    if (Second)
        CloseHandle(Second);

    Done = Ask(Other, ThreadId, WM_RELEASE) && Other->Released;
    ok(Done, "The keys were not released\n");
    if (!Done)
        return;
    Done = SwitchDesktop(Input);
    ok(Done, "SwitchDesktop back failed with %lu\n", GetLastError());
    if (!Done)
        return;
    for (i = 0; i < ARRAYSIZE(Before); i++)
    {
        ok(GetAsyncKeyState('J' + i) == 0, "%c is known after the switch back\n", (char)('J' + i));
        ok(!(GetKeyState('J' + i) & 0x8000), "%c is down after the switch back\n", (char)('J' + i));
    }
    ok(!IsDownInState(VK_LSHIFT) && !IsDownInState(VK_SHIFT), "Shift is stuck in GetKeyboardState\n");
    ok(GetKeyState(VK_LSHIFT) >= 0 && GetKeyState(VK_SHIFT) >= 0, "Shift is stuck in GetKeyState\n");
    ok(Press('J', TRUE), "SendInput failed with %lu\n", GetLastError());
    ok(GetAsyncKeyState('J') == 1, "GetAsyncKeyState does not work after the switch back\n");
    ok(CountMessages(WM_HOTKEY, 1) == 1, "The hot key does not work after the switch back\n");
}

/* Leaves Shift and mostly L down, as a step that fails does */
static VOID
LeaveKeysDown(POTHER_DESKTOP Other, DWORD ThreadId, FAULT Fault)
{
    ok(Press(VK_LSHIFT, FALSE), "SendInput failed with %lu\n", GetLastError());
    if (Fault == FAULT_SWITCH)
        return;
    ok(SwitchDesktop(Other->Desktop), "SwitchDesktop failed with %lu\n", GetLastError());
    ok(Ask(Other, ThreadId, WM_TYPE), "The keys were not typed\n");
    ok(IsDown['L'] && IsDown[VK_LSHIFT], "The keys are not down\n");
    if (Fault == FAULT_RELEASE_TIMEOUT)
        return;
    FailingReleases = 1;
    ok(Ask(Other, ThreadId, WM_RELEASE) && !Other->Released, "The failed release was not told\n");
    ok(IsDown['L'] && !IsDown[VK_LSHIFT], "One failed release kept the other key down\n");
}

static VOID
RunTest(FAULT Fault)
{
    OTHER_DESKTOP Other = { 0 };
    HWND Window = NULL;
    DWORD ThreadId;
    HANDLE Thread;
    HDESK Input;

    Stopping = FALSE;
    FailingReleases = 0;
    Input = OpenInputDesktop(0, FALSE, DESKTOP_SWITCHDESKTOP);
    Other.Desktop = CreateDesktopW(L"KeysOfOtherDesktop", NULL, NULL, 0, GENERIC_ALL, NULL);
    Other.Ready = CreateEventW(NULL, FALSE, FALSE, NULL);
    ok(Input && Other.Desktop && Other.Ready, "No second desktop, error %lu\n", GetLastError());
    if (!Input || !Other.Desktop || !Other.Ready)
        goto Cleanup;
    Thread = CreateThread(NULL, 0, OtherDesktopThread, &Other, 0, &ThreadId);
    ok(Thread != NULL, "CreateThread failed with %lu\n", GetLastError());
    if (!Thread)
        goto Cleanup;
    if (WaitForSingleObject(Other.Ready, 10000) == WAIT_OBJECT_0 && Other.Window)
    {
        ok(RegisterHotKey(NULL, 1, 0, 'J'), "RegisterHotKey failed with %lu\n", GetLastError());
        Window = CreateWindowW(L"STATIC", L"Keys", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 10, 10, 200, 100,
                               NULL, NULL, NULL, NULL);
        SetForegroundWindow(Window);
        SetFocus(Window);
        CountMessages(WM_NULL, 0);
        if (Fault == FAULT_NONE)
            CheckKeys(&Other, ThreadId, Input);
        else
            LeaveKeysDown(&Other, ThreadId, Fault);
    }
    else
    {
        ok(FALSE, "No window on the other desktop\n");
    }

    /* No key goes down from here on. The thread ends first, while its desktop may still have the input. */
    Stopping = TRUE;
    PostThreadMessageW(ThreadId, WM_STOP, 0, 0);
    if (WaitForSingleObject(Thread, 10000) != WAIT_OBJECT_0)
    {
        /* The thread uses Other, which is on this stack */
        ok(FALSE, "The thread of the other desktop hangs\n");
        TerminateThread(Thread, 1);
        WaitForSingleObject(Thread, INFINITE);
    }
    CloseHandle(Thread);
    FailingReleases = 0;
    ok(SwitchDesktop(Input), "SwitchDesktop back failed with %lu\n", GetLastError());
    ok(ReleaseKeys(), "Keys are still down, error %lu\n", GetLastError());
    ok(GetAsyncKeyState('L') >= 0 && GetAsyncKeyState(VK_LSHIFT) >= 0, "Fault %u left a key down\n", Fault);
    if (Window)
    {
        UnregisterHotKey(NULL, 1);
        DestroyWindow(Window);
    }
    CountMessages(WM_NULL, 0);

Cleanup:
    if (Other.Ready)
        CloseHandle(Other.Ready);
    if (Other.Desktop)
        CloseDesktop(Other.Desktop);
    if (Input)
        CloseDesktop(Input);
}

START_TEST(KeysOfOtherDesktop)
{
    RunTest(FAULT_NONE);
    RunTest(FAULT_SWITCH);
    RunTest(FAULT_FIRST_RELEASE);
    RunTest(FAULT_RELEASE_TIMEOUT);
}
