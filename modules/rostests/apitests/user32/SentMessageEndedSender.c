/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Take a sent message whose sender has ended in the meantime
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include "precomp.h"

#define WM_FROM_ENDED (WM_APP + 1)
#define WM_END_THREAD (WM_APP + 2)
#define ROUNDS 20

static HWND Receiver;
static HWND SenderWindow;
static HANDLE Ready, Go;
static ULONG Received;
static WPARAM LastValue;
static DWORD SendState;

static
LRESULT
CALLBACK
WindowProc(
    _In_ HWND Window,
    _In_ UINT Message,
    _In_ WPARAM wParam,
    _In_ LPARAM lParam)
{
    if (Message == WM_FROM_ENDED)
    {
        Received++;
        LastValue = wParam;
        SendState = InSendMessageEx(NULL);
        return 1;
    }
    if (Message == WM_END_THREAD)
        ExitThread(0);
    return DefWindowProcW(Window, Message, wParam, lParam);
}

static
DWORD
WINAPI
NotifyThread(
    _In_ PVOID Parameter)
{
    return SendNotifyMessageW(Receiver, WM_FROM_ENDED, (WPARAM)Parameter, 0);
}

/* Ends in its window procedure, while its own message still waits for the receiver */
static
DWORD
WINAPI
SendThread(
    _In_ PVOID Parameter)
{
    SenderWindow = CreateWindowW(L"SentMessageEndedSender", NULL, 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, NULL, NULL);
    SetEvent(Ready);
    WaitForSingleObject(Go, 10000);
    SendMessageW(Receiver, WM_FROM_ENDED, (WPARAM)Parameter, 0);
    return 1;
}

static
VOID
TakeMessages(VOID)
{
    MSG Message;

    while (PeekMessageW(&Message, NULL, 0, 0, PM_REMOVE))
        DispatchMessageW(&Message);
}

/* Waits without taking messages, and lets go of the thread so that nothing of it is left */
static
DWORD
EndThread(
    _In_ HANDLE Thread)
{
    DWORD Code = 0xdead;

    ok(WaitForSingleObject(Thread, 10000) == WAIT_OBJECT_0, "The sender is still running\n");
    GetExitCodeThread(Thread, &Code);
    CloseHandle(Thread);
    Sleep(20);
    return Code;
}

START_TEST(SentMessageEndedSender)
{
    WNDCLASSW Class = { 0 };
    HANDLE Thread;
    DWORD Code;
    ULONG_PTR i;

    Class.lpfnWndProc = WindowProc;
    Class.hInstance = GetModuleHandleW(NULL);
    Class.lpszClassName = L"SentMessageEndedSender";
    ok(RegisterClassW(&Class) != 0, "RegisterClass failed: %lu\n", GetLastError());
    Receiver = CreateWindowW(Class.lpszClassName, NULL, 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, Class.hInstance, NULL);
    Ready = CreateEventW(NULL, FALSE, FALSE, NULL);
    Go = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (!Receiver || !Ready || !Go)
    {
        skip("No window or event\n");
        return;
    }
    TakeMessages();

    for (i = 1; i <= ROUNDS; i++)
    {
        Received = 0;
        LastValue = 0;
        SendState = 0xdead;
        Thread = CreateThread(NULL, 0, NotifyThread, (PVOID)i, 0, NULL);
        if (!Thread)
        {
            skip("No thread\n");
            break;
        }
        Code = EndThread(Thread);
        ok(Code == TRUE, "Round %lu: SendNotifyMessage returned %lu\n", (ULONG)i, Code);
        ok(Received == 0, "Round %lu: the message came too early\n", (ULONG)i);
        TakeMessages();
        ok(Received == 1, "Round %lu: %lu messages\n", (ULONG)i, Received);
        ok(LastValue == i, "Round %lu: wParam %Iu\n", (ULONG)i, (SIZE_T)LastValue);
        ok(SendState == ISMEX_NOTIFY, "Round %lu: InSendMessageEx returned %lx\n", (ULONG)i, SendState);
    }

    for (i = 1; i <= ROUNDS; i++)
    {
        Thread = CreateThread(NULL, 0, SendThread, (PVOID)i, 0, NULL);
        if (!Thread)
        {
            skip("No thread\n");
            break;
        }
        ok(WaitForSingleObject(Ready, 10000) == WAIT_OBJECT_0, "The sender is not ready\n");
        ok(SendNotifyMessageW(SenderWindow, WM_END_THREAD, 0, 0), "SendNotifyMessage failed: %lu\n", GetLastError());
        SetEvent(Go);
        Code = EndThread(Thread);
        ok(Code == 0, "Round %lu: the sender ended with %lu\n", (ULONG)i, Code);
        /* Whether the message still comes is not checked, only that taking it does no harm */
        TakeMessages();
    }

    CloseHandle(Go);
    CloseHandle(Ready);
    DestroyWindow(Receiver);
    UnregisterClassW(Class.lpszClassName, Class.hInstance);
}
