/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     No key stays down for a program when it went up while another desktop had the input
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include "subsystems/win/win32k/user/ntuser/msgqueue.c"
#define DbgDefaultChannel KeyboardDebugChannel
#include "subsystems/win/win32k/user/ntuser/keyboard.c"
#include <hostrt.h>

static DESKTOP UserDesktop, OtherDesktop;
static THREADINFO Thread, OtherThread;
static USER_MESSAGE_QUEUE Queue, OtherQueue;
static CLIENTTHREADINFO ClientThread;
static PROCESSINFO Process;
static USER_MESSAGE Older;
PDESKTOP gpdeskInputDesktop;

PVOID NTAPI PsGetCurrentThreadWin32Thread(VOID) { return &Thread; }
PVOID NTAPI PsGetCurrentProcessWin32Process(VOID) { return &Process; }
VOID FASTCALL UserEnterShared(VOID) { }
VOID FASTCALL UserEnterExclusive(VOID) { }
VOID FASTCALL UserLeave(VOID) { }
BOOL FASTCALL UserIsEnteredExclusive(VOID) { return TRUE; }
BOOLEAN FASTCALL UserDomainLockExclusive(ULONG Domain) { return TRUE; }
VOID FASTCALL UserDomainUnlockExclusive(ULONG Domain, BOOLEAN Locked) { }

/* As UpdateAsyncKeyState does for a real key */
static VOID Move(BYTE Vk, BOOL Down)
{
    if (Down && !IS_KEY_DOWN(gafAsyncKeyState, Vk))
        SET_KEY_LOCKED(gafAsyncKeyState, Vk, !IS_KEY_LOCKED(gafAsyncKeyState, Vk));
    SET_KEY_DOWN(gafAsyncKeyState, Vk, Down);
}

static VOID Take(BYTE Vk, BOOL Down)
{
    MSG Message = {NULL, Down ? WM_KEYDOWN : WM_KEYUP, Vk};

    UpdateKeyStateFromMsg(&Queue, &Message);
}

static VOID GiveInput(PDESKTOP Desktop)
{
    gpdeskInputDesktop = Desktop;
    UserForgetTypedKeys();
}

static BOOL IsDown(BYTE Vk)
{
    BYTE Keys[256];
    BOOL Down;

    HOST_CHECK(NtUserGetKeyboardState(Keys));
    Down = (Keys[Vk] & KS_DOWN_BIT) != 0;
    HOST_CHECK(Down == ((NtUserGetKeyState(Vk) & 0x8000) != 0));
    return Down;
}

static BOOL IsLocked(BYTE Vk)
{
    BYTE Keys[256];

    HOST_CHECK(NtUserGetKeyboardState(Keys));
    return (Keys[Vk] & KS_LOCK_BIT) != 0;
}

static VOID Begin(VOID)
{
    RtlZeroMemory(gafAsyncKeyState, sizeof(gafAsyncKeyState));
    RtlZeroMemory(&Queue, sizeof(Queue));
    InitializeListHead(&Queue.HardwareMessagesListHead);
    GiveInput(&UserDesktop);
}

static VOID TestModifier(BYTE Left, BYTE Right, BYTE Both)
{
    const BYTE Sides[] = {Left, Right};
    unsigned i;

    for (i = 0; i < 2; i++)
    {
        BYTE Side = Sides[i], Opposite = Sides[1 - i];

        /* The program takes the message and never asks for the state */
        Begin();
        Move(Side, TRUE);
        Move(Both, TRUE);
        Take(Side, TRUE);
        GiveInput(&OtherDesktop);
        Move(Side, FALSE);
        Move(Both, FALSE);
        GiveInput(&UserDesktop);
        HOST_CHECK(!IS_KEY_DOWN(Queue.afKeyState, Side) && !IS_KEY_DOWN(Queue.afKeyState, Both));
        HOST_CHECK(!IsDown(Side) && !IsDown(Both));

        /* Held all the time */
        Begin();
        Move(Side, TRUE);
        Move(Both, TRUE);
        Take(Side, TRUE);
        GiveInput(&OtherDesktop);
        GiveInput(&UserDesktop);
        HOST_CHECK(IsDown(Side) && IsDown(Both) && !IsDown(Opposite));
        Move(Side, FALSE);
        Move(Both, FALSE);
        Take(Side, FALSE);
        HOST_CHECK(!IsDown(Side) && !IsDown(Both));

        /* Both held, and one goes up elsewhere */
        Begin();
        Move(Side, TRUE);
        Move(Opposite, TRUE);
        Move(Both, TRUE);
        Take(Side, TRUE);
        Take(Opposite, TRUE);
        GiveInput(&OtherDesktop);
        Move(Side, FALSE);
        GiveInput(&UserDesktop);
        HOST_CHECK(!IsDown(Side) && IsDown(Opposite) && IsDown(Both));
    }
}

static VOID TestWaitingMessage(VOID)
{
    /* The message for the key is still in the queue when the input comes back */
    Begin();
    Move(VK_LSHIFT, TRUE);
    Move(VK_SHIFT, TRUE);
    Older.QS_Flags = QS_KEY;
    InsertTailList(&Queue.HardwareMessagesListHead, &Older.ListEntry);
    GiveInput(&OtherDesktop);
    Move(VK_LSHIFT, FALSE);
    Move(VK_SHIFT, FALSE);
    GiveInput(&UserDesktop);
    Take(VK_LSHIFT, TRUE);
    HOST_CHECK(IsDown(VK_LSHIFT) && IsDown(VK_SHIFT));
    RemoveEntryList(&Older.ListEntry);
    HOST_CHECK(!IsDown(VK_LSHIFT) && !IsDown(VK_SHIFT));
    Take(VK_LSHIFT, TRUE);
    HOST_CHECK(IsDown(VK_LSHIFT));

    /* The next look for messages is enough */
    Begin();
    InsertTailList(&Queue.HardwareMessagesListHead, &Older.ListEntry);
    GiveInput(&OtherDesktop);
    GiveInput(&UserDesktop);
    Take(VK_LSHIFT, TRUE);
    RemoveEntryList(&Older.ListEntry);
    HOST_CHECK(!co_MsqPeekHardwareMessage(&Thread, TRUE, NULL, 0, 0, QS_INPUT, NULL));
    HOST_CHECK(!IS_KEY_DOWN(Queue.afKeyState, VK_LSHIFT) && !IS_KEY_DOWN(Queue.afKeyState, VK_SHIFT));
}

static VOID TestOtherState(VOID)
{
    BYTE Keys[256] = {[VK_LCONTROL] = KS_DOWN_BIT, [VK_CAPITAL] = KS_LOCK_BIT};

    /* Caps Lock goes on here and off there */
    Begin();
    Move(VK_CAPITAL, TRUE);
    Take(VK_CAPITAL, TRUE);
    Move(VK_CAPITAL, FALSE);
    Take(VK_CAPITAL, FALSE);
    GiveInput(&OtherDesktop);
    GiveInput(&UserDesktop);
    HOST_CHECK(IsLocked(VK_CAPITAL));
    GiveInput(&OtherDesktop);
    Move(VK_CAPITAL, TRUE);
    Move(VK_CAPITAL, FALSE);
    GiveInput(&UserDesktop);
    HOST_CHECK(!IsLocked(VK_CAPITAL));

    /* A state that the program sets stays, also with a reset still to come */
    Begin();
    InsertTailList(&Queue.HardwareMessagesListHead, &Older.ListEntry);
    GiveInput(&UserDesktop);
    HOST_CHECK(NtUserSetKeyboardState(Keys));
    RemoveEntryList(&Older.ListEntry);
    HOST_CHECK(IsDown(VK_LCONTROL) && IsLocked(VK_CAPITAL));

    /* Without the input, a program learns nothing from the reset */
    Begin();
    InsertTailList(&Queue.HardwareMessagesListHead, &Older.ListEntry);
    GiveInput(&UserDesktop);
    GiveInput(&OtherDesktop);
    RemoveEntryList(&Older.ListEntry);
    Move('S', TRUE);
    HOST_CHECK(!IsDown('S'));
}

int main(void)
{
    Thread.rpdesk = &UserDesktop;
    Thread.MessageQueue = &Queue;
    Thread.pcti = &ClientThread;
    OtherThread.rpdesk = &OtherDesktop;
    OtherThread.MessageQueue = &OtherQueue;
    InitializeListHead(&OtherQueue.HardwareMessagesListHead);
    InitializeListHead(&UserDesktop.PtiList);
    InitializeListHead(&OtherDesktop.PtiList);
    InsertTailList(&UserDesktop.PtiList, &Thread.PtiLink);
    InsertTailList(&OtherDesktop.PtiList, &OtherThread.PtiLink);

    TestModifier(VK_LSHIFT, VK_RSHIFT, VK_SHIFT);
    TestModifier(VK_LCONTROL, VK_RCONTROL, VK_CONTROL);
    TestModifier(VK_LMENU, VK_RMENU, VK_MENU);
    TestWaitingMessage();
    TestOtherState();
    return HOST_CHECK_DONE();
}
