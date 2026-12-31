/*
 * PROJECT:     LiberNT Internet Extensions
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Groups of URL cache entries
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

typedef struct
{
    char **urls;
    DWORD count;
    DWORD size;
} cache_url_list;

DWORD cache_group_get_urls(GROUPID except, DWORD flags, cache_url_list *list);
DWORD cache_group_get_members(GROUPID id, cache_url_list *list);
BOOL cache_group_has_url(const cache_url_list *list, const char *url);
void cache_group_free_urls(cache_url_list *list);
void cache_group_forget_url(const char *url);
BOOL cache_group_find_close(HANDLE handle);
