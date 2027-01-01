/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     A program on a desktop without the input learns nothing about the keys typed elsewhere
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include "subsystems/win/win32k/user/ntuser/keyboard.c"
#include <hostrt.h>

#define LOGON_THREAD ((PETHREAD)0x10)
#define USER_THREAD  ((PETHREAD)0x20)

static DESKTOP UserDesktop, SecureDesktop;
static THREADINFO UserThread, LogonThread, NewThread, *Current;
static USER_MESSAGE_QUEUE UserQueue, LogonQueue, NewQueue;
static PROCESSINFO Process;
static SERVERINFO Server;
static WND UserWindow;
static ULONG LastError, HotKeys;
PDESKTOP gpdeskInputDesktop;
PSERVERINFO gpsi = &Server;
PPROCESSINFO gppiLastInput;
SYSTEMCURICO gasyscur[32];

PVOID NTAPI PsGetCurrentThreadWin32Thread(VOID) { return Current; }
PVOID NTAPI PsGetCurrentProcessWin32Process(VOID) { return &Process; }
HANDLE NTAPI PsGetThreadProcessId(PETHREAD Thread) { return Thread; }
BOOLEAN FASTCALL UserIsLogonProcess(HANDLE Process) { return Process == LOGON_THREAD; }
VOID FASTCALL UserEnterShared(VOID) { }
VOID FASTCALL UserEnterExclusive(VOID) { }
VOID FASTCALL UserLeave(VOID) { }
BOOL FASTCALL UserIsEnteredExclusive(VOID) { return TRUE; }
BOOLEAN FASTCALL UserDomainLockExclusive(ULONG Domain) { return TRUE; }
VOID FASTCALL UserDomainUnlockExclusive(ULONG Domain, BOOLEAN Locked) { }
VOID APIENTRY EngSetLastError(ULONG Error) { LastError = Error; }
PWND FASTCALL ValidateHwndNoErr(HWND Window) { return NULL; }
PWINSTATION_OBJECT UserGetDisplayInputWindowStation(VOID) { static WINSTATION_OBJECT Station; return &Station; }
VOID FASTCALL IntSetLastInputProcess(PPROCESSINFO ppi) { }
BOOL FASTCALL UserPostThreadMessage(PTHREADINFO pti, UINT Message, WPARAM wParam, LPARAM lParam)
{
    HotKeys++;
    return TRUE;
}
BOOL FASTCALL UserPostMessage(HWND Window, UINT Message, WPARAM wParam, LPARAM lParam) { HotKeys++; return TRUE; }

static VOID Type(WORD Vk)
{
    UpdateAsyncKeyState(Vk, TRUE);
    UpdateAsyncKeyState(Vk, FALSE);
}

static VOID GiveInput(PDESKTOP Desktop)
{
    gpdeskInputDesktop = Desktop;
    UserForgetTypedKeys();
}

static SHORT Async(PTHREADINFO pti, INT Vk)
{
    Current = pti;
    LastError = 0;
    return NtUserGetAsyncKeyState(Vk);
}

static SHORT State(PTHREADINFO pti, INT Vk)
{
    Current = pti;
    return NtUserGetKeyState(Vk);
}

static BOOL HotKey(PTHREADINFO pti, PWND Window, WORD Vk)
{
    BOOL Taken;

    Current = pti;
    HotKeys = 0;
    HOST_CHECK(UserRegisterHotKey(Window, 7, 0, Vk));
    Taken = co_UserProcessHotKeys(Vk, TRUE, FALSE, 0);
    HOST_CHECK(Taken == (HotKeys == 1));
    HOST_CHECK(UserUnregisterHotKey(Window, 7));
    return Taken;
}

int main(void)
{
    BYTE Keys[256] = {[VK_CAPITAL] = 1};
    WORD Vk;

    UserThread.rpdesk = UserWindow.head.rpdesk = &UserDesktop;
    UserThread.MessageQueue = &UserQueue;
    UserThread.pEThread = USER_THREAD;
    LogonThread.rpdesk = &SecureDesktop;
    LogonThread.MessageQueue = &LogonQueue;
    LogonThread.pEThread = LOGON_THREAD;
    UserThread.ppi = LogonThread.ppi = &Process;
    UserWindow.head.pti = &UserThread;
    InitializeListHead(&UserDesktop.PtiList);
    InitializeListHead(&SecureDesktop.PtiList);
    InsertTailList(&UserDesktop.PtiList, &UserThread.PtiLink);
    InsertTailList(&SecureDesktop.PtiList, &LogonThread.PtiLink);
    InitializeListHead(&UserQueue.HardwareMessagesListHead);
    InitializeListHead(&LogonQueue.HardwareMessagesListHead);

    GiveInput(&UserDesktop);
    Type('A');
    HOST_CHECK(Async(&UserThread, 'A') == 1 && Async(&UserThread, 'A') == 0);
    HOST_CHECK(State(&UserThread, 'A') == 1);
    HOST_CHECK(HotKey(&UserThread, NULL, 'H') && HotKey(&UserThread, &UserWindow, 'H'));
    HOST_CHECK(HotKey(&LogonThread, NULL, 'L'));
    HOST_CHECK(Async(NULL, 'A') == 0 && LastError == ERROR_ACCESS_DENIED);

    /* The lock screen has the input */
    GiveInput(&SecureDesktop);
    for (Vk = 'A'; Vk <= 'Z'; Vk += 2)
        Type(Vk);
    UpdateAsyncKeyState('Q', TRUE);
    Type(VK_CAPITAL);
    for (Vk = 1; Vk < 256; Vk++)
    {
        HOST_CHECK(Async(&UserThread, Vk) == 0 && LastError == ERROR_ACCESS_DENIED);
        HOST_CHECK(State(&UserThread, Vk) == (Vk == 'A'));
    }
    HOST_CHECK(Async(&LogonThread, 'C') == 1 && Async(&LogonThread, 'Q') == (SHORT)0x8001);
    HOST_CHECK(State(&LogonThread, 'C') == 1 && State(&LogonThread, VK_CAPITAL) == 1);
    HOST_CHECK(!HotKey(&UserThread, NULL, 'H') && !HotKey(&UserThread, &UserWindow, 'H'));
    HOST_CHECK(HotKey(&LogonThread, NULL, 'L'));

    /* Neither do a new queue and a set state tell; the lights of the keyboard are no secret */
    HOST_CHECK(MsqInitializeMessageQueue(&UserThread, &NewQueue));
    for (Vk = 1; Vk < 256; Vk++)
    {
        HOST_CHECK(!IS_KEY_DOWN(NewQueue.afKeyState, Vk) && !IS_KEY_DOWN(NewQueue.afKeyStateSync, Vk));
        HOST_CHECK(IS_KEY_LOCKED(NewQueue.afKeyState, Vk) == (Vk == VK_CAPITAL));
    }
    Current = &UserThread;
    HOST_CHECK(NtUserSetKeyboardState(Keys));

    /* Back on the desktop of the user */
    UpdateAsyncKeyState('Q', FALSE);
    GiveInput(&UserDesktop);
    for (Vk = 1; Vk < 256; Vk++)
    {
        HOST_CHECK(Async(&UserThread, Vk) == 0 && LastError == 0);
        HOST_CHECK(State(&UserThread, Vk) == (Vk == VK_CAPITAL));
    }
    Type('B');
    HOST_CHECK(Async(&UserThread, 'B') == 1 && State(&UserThread, 'B') == 1);

    /* A key held while a thread starts is not down for it. Its queue is older than its desktop */
    UpdateAsyncKeyState('X', TRUE);
    RtlZeroMemory(&NewQueue, sizeof(NewQueue));
    NewThread.MessageQueue = &NewQueue;
    HOST_CHECK(MsqInitializeMessageQueue(&NewThread, &NewQueue));
    NewThread.rpdesk = &UserDesktop;
    MsqInitKeyStates(&NewThread, &NewQueue);
    HOST_CHECK(State(&NewThread, 'X') >= 0);
    UpdateAsyncKeyState('X', FALSE);
    HOST_CHECK(State(&NewThread, 'X') >= 0);
    UpdateAsyncKeyState('X', TRUE);
    HOST_CHECK(State(&NewThread, 'X') < 0);
    UpdateAsyncKeyState('X', FALSE);
    return HOST_CHECK_DONE();
}
