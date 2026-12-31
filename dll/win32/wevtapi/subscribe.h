/*
 * PROJECT:     LiberNT Windows Event Log API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Subscriptions to events and sessions
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

struct channel_handle;

typedef struct _SUBSCRIPTION SUBSCRIPTION, *PSUBSCRIPTION;

BOOL
CanReadSubscription(
    _In_ const SUBSCRIPTION *Subscription);

VOID
StopSubscription(
    _In_ PSUBSCRIPTION Subscription);

VOID
FreeSubscription(
    _In_opt_ PSUBSCRIPTION Subscription);

DWORD
CheckSession(
    _In_opt_ EVT_HANDLE Session);

LONG
GetSessionCancels(VOID);
