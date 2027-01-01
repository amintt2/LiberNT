/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The kernel knows since when no program asks for the display, however short the last request was
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include <ntoskrnl.h>
#include "ntos/po/podevice.c"
#include <hostrt.h>

#define SECOND 10000000ULL

static ULONG Notes;

VOID NTAPI PopNoteDisplayActivity(EXECUTION_STATE Reason) { Notes++; }

int main(void)
{
    ULONGLONG Time = 1000 * SECOND;
    PVOID First, Second;

    PopInitializeDevicePower();
    HostSetInterruptTime(Time);
    HOST_CHECK(PopQueryDisplayUnusedTime() == 1000000);

    First = PoRegisterSystemState(NULL, ES_DISPLAY_REQUIRED | ES_CONTINUOUS);
    HOST_CHECK(PopQueryDisplayUnusedTime() == 0);
    HostSetInterruptTime(Time += 50 * SECOND);
    HOST_CHECK(PopQueryDisplayUnusedTime() == 0);

    /* The last of two requests counts */
    Second = PoRegisterSystemState(NULL, ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED);
    PoUnregisterSystemState(First);
    HostSetInterruptTime(Time += 5 * SECOND);
    HOST_CHECK(PopQueryDisplayUnusedTime() == 0);
    PoRegisterSystemState(Second, ES_SYSTEM_REQUIRED);
    HostSetInterruptTime(Time += 7 * SECOND);
    HOST_CHECK(PopQueryDisplayUnusedTime() == 7000);

    /* The end of a request for the system alone changes nothing */
    PoUnregisterSystemState(Second);
    HOST_CHECK(PopQueryDisplayUnusedTime() == 7000);

    /* Asked and let go at once */
    PoUnregisterSystemState(PoRegisterSystemState(NULL, ES_DISPLAY_REQUIRED));
    HOST_CHECK(PopQueryDisplayUnusedTime() == 0);
    HostSetInterruptTime(Time += 3 * SECOND);
    HOST_CHECK(PopQueryDisplayUnusedTime() == 3000);

    /* A request that is not to stand counts when it comes, input does not */
    PoSetSystemState(ES_DISPLAY_REQUIRED);
    HostSetInterruptTime(Time += 2 * SECOND);
    PoSetSystemState(ES_USER_PRESENT);
    PoSetSystemState(ES_SYSTEM_REQUIRED);
    HOST_CHECK(PopQueryDisplayUnusedTime() == 2000 && Notes == 2);

    HostSetInterruptTime(Time + 100 * 86400 * SECOND);
    HOST_CHECK(PopQueryDisplayUnusedTime() == MAXULONG);
    return HOST_CHECK_DONE();
}
