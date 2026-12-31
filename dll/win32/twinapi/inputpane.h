/*
 * PROJECT:     LiberNT Immersive Shell API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Registered handlers of the input pane
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

typedef struct _INPUT_PANE_CLIENT
{
    struct _INPUT_PANE_CLIENT *Next;
    IFrameworkInputPaneHandler *Handler;
    DWORD Cookie;
} INPUT_PANE_CLIENT;

static inline DWORD
AllocateCookie(const INPUT_PANE_CLIENT *Clients, DWORD *LastCookie)
{
    const INPUT_PANE_CLIENT *Client;

    do
    {
        if (!++*LastCookie)
            ++*LastCookie;
        for (Client = Clients; Client && Client->Cookie != *LastCookie; Client = Client->Next)
            ;
    } while (Client);
    return *LastCookie;
}
