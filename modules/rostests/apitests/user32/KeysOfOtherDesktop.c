/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Keys typed on another desktop, such as the lock screen, stay unknown to the programs of this one
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include "precomp.h"

#define WM_TYPE (WM_APP + 1)
#define WM_STOP (WM_APP + 2)

typedef struct _OTHER_DESKTOP
{
    HDESK Desktop;
    HANDLE Ready;
    HWND Window;
    ULONG HotKeyPresses;
    BOOL SawKey;
} OTHER_DESKTOP, *POTHER_DESKTOP;

static VOID
Press(BYTE Vk, BOOL Release)
{
    keybd_event(Vk, 0, 0, 0);
    if (Release)
        keybd_event(Vk, 0, KEYEVENTF_KEYUP, 0);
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
    while (Other->Window && GetMessageW(&Message, NULL, 0, 0) > 0)
    {
        if (Message.message == WM_TYPE)
        {
            SetForegroundWindow(Other->Window);
            SetFocus(Other->Window);
            Press('K', TRUE);
            Press('J', TRUE);
            Press('L', FALSE);
            Other->SawKey = GetAsyncKeyState('L') < 0;
            Other->HotKeyPresses = CountMessages(WM_KEYDOWN, 'J');
            SetEvent(Other->Ready);
        }
        else if (Message.message == WM_STOP)
        {
            break;
        }
        DispatchMessageW(&Message);
    }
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

START_TEST(KeysOfOtherDesktop)
{
    OTHER_DESKTOP Other = { 0 };
    SHORT Before[3];
    HANDLE Thread, Second;
    DWORD ThreadId;
    HDESK Input;
    ULONG i;

    Input = OpenInputDesktop(0, FALSE, DESKTOP_SWITCHDESKTOP);
    Other.Desktop = CreateDesktopW(L"KeysOfOtherDesktop", NULL, NULL, 0, GENERIC_ALL, NULL);
    Other.Ready = CreateEventW(NULL, FALSE, FALSE, NULL);
    ok(Input && Other.Desktop && Other.Ready, "No second desktop, error %lu\n", GetLastError());
    if (!Input || !Other.Desktop || !Other.Ready)
        return;
    Thread = CreateThread(NULL, 0, OtherDesktopThread, &Other, 0, &ThreadId);
    ok(Thread && WaitForSingleObject(Other.Ready, 10000) == WAIT_OBJECT_0 && Other.Window, "No window there\n");

    for (i = 0; i < ARRAYSIZE(Before); i++)
    {
        GetAsyncKeyState('J' + i);
        Before[i] = GetKeyState('J' + i);
    }
    ok(RegisterHotKey(NULL, 1, 0, 'J'), "RegisterHotKey failed with %lu\n", GetLastError());

    ok(SwitchDesktop(Other.Desktop), "SwitchDesktop failed with %lu\n", GetLastError());
    PostThreadMessageW(ThreadId, WM_TYPE, 0, 0);
    ok(WaitForSingleObject(Other.Ready, 10000) == WAIT_OBJECT_0, "The keys were not typed\n");
    ok(Other.SawKey, "The desktop with the input does not see its own key\n");
    ok(Other.HotKeyPresses == 1, "The window there got %lu presses of J\n", Other.HotKeyPresses);
    for (i = 0; i < ARRAYSIZE(Before); i++)
        CheckHidden('J' + i, Before[i]);
    ok(CountMessages(WM_HOTKEY, 1) == 0, "A hot key tells what is typed there\n");
    Second = CreateThread(NULL, 0, NewThread, NULL, 0, NULL);
    WaitForSingleObject(Second, 10000);
    CloseHandle(Second);

    keybd_event('L', 0, KEYEVENTF_KEYUP, 0);
    ok(SwitchDesktop(Input), "SwitchDesktop back failed with %lu\n", GetLastError());
    for (i = 0; i < ARRAYSIZE(Before); i++)
    {
        ok(GetAsyncKeyState('J' + i) == 0, "%c is known after the switch back\n", (char)('J' + i));
        ok(!(GetKeyState('J' + i) & 0x8000), "%c is down after the switch back\n", (char)('J' + i));
    }
    Press('J', TRUE);
    ok(GetAsyncKeyState('J') == 1, "GetAsyncKeyState does not work after the switch back\n");
    ok(CountMessages(WM_HOTKEY, 1) == 1, "The hot key does not work after the switch back\n");

    UnregisterHotKey(NULL, 1);
    PostThreadMessageW(ThreadId, WM_STOP, 0, 0);
    WaitForSingleObject(Thread, 10000);
    CloseHandle(Thread);
    CloseHandle(Other.Ready);
    CloseDesktop(Other.Desktop);
    CloseDesktop(Input);
}
