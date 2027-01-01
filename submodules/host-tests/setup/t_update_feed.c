/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Updates come from the feed of this product, never from a LiberNT address left in the registry
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

typedef int BOOL;
typedef uint32_t DWORD;
typedef wchar_t WCHAR, *PWSTR;

#define _Out_writes_(count)
#define ARRAYSIZE(array) (sizeof(array) / sizeof((array)[0]))
#define ERROR_SUCCESS 0
#define UNICODE_NULL L'\0'
#define _wcsnicmp wcsncasecmp
#define RegGetValueW(root, key, name, flags, type, data, size) \
    ((void)(size), Stored ? (wcscpy(data, Stored), ERROR_SUCCESS) : 2)

static const WCHAR *Stored;

#include "update_feed.h"

static int
Check(const WCHAR *Value, const WCHAR *Expected)
{
    WCHAR Feed[UPDATE_FEED_CHARS] = L"unset";
    BOOL Found;

    Stored = Value;
    Found = QueryUpdateFeed(Feed);
    if (Found == (Expected[0] != 0) && wcscmp(Feed, Expected) == 0)
        return 0;

    fprintf(stderr, "stored %ls: found %d, feed %ls\n", Value ? Value : L"nothing", Found, Feed);
    return 1;
}

int main(void)
{
    int Failures = Check(NULL, LIBERNT_UPDATE_FEED_W);
    Failures += Check(L"", LIBERNT_UPDATE_FEED_W);
    Failures += Check(L"https://libernt.com/api/update/", LIBERNT_UPDATE_FEED_W);
    Failures += Check(L"HTTPS://LiberNT.com/api/update/", LIBERNT_UPDATE_FEED_W);
    Failures += Check(L"https://updates.example.org/", L"https://updates.example.org/");
    return Failures != 0;
}
