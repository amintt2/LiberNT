/*
 * PROJECT:     LiberNT Setup
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The server that offers updates of this product, if there is one
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#include <libernt/version.h>

#define UPDATE_FEED_CHARS       512
#define UPDATE_FOREIGN_FEED     L"https://libernt.com/"

/* An installation that was upgraded from LiberNT still has the address of its server in the registry */
static __inline BOOL
QueryUpdateFeed(
    _Out_writes_(UPDATE_FEED_CHARS) PWSTR Feed)
{
    DWORD Size = UPDATE_FEED_CHARS * sizeof(WCHAR);

    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\LiberNT\\Update", L"Server", RRF_RT_REG_SZ, NULL, Feed,
                     &Size) != ERROR_SUCCESS ||
        !Feed[0] || _wcsnicmp(Feed, UPDATE_FOREIGN_FEED, ARRAYSIZE(UPDATE_FOREIGN_FEED) - 1) == 0)
    {
        wcscpy(Feed, LIBERNT_UPDATE_FEED_W);
    }
    return Feed[0] != UNICODE_NULL;
}
