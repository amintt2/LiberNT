/*
 * PROJECT:     LiberNT Internet Extensions
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Groups of URL cache entries
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"

#include <ntsecapi.h>

#include "cachegroup.h"

WINE_DEFAULT_DEBUG_CHANNEL(wininet);

#define CACHE_GROUP_FIND_MAGIC 0x47524350

typedef struct
{
    DWORD magic;
    DWORD count;
    DWORD next;
    GROUPID ids[1];
} group_find_handle;

static const WCHAR groups_key[] =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Internet Settings\\5.0\\Cache\\Groups";

static void group_key_name(GROUPID id, WCHAR name[17])
{
    static const WCHAR digits[] = L"0123456789abcdef";
    ULONGLONG value = id;
    int i;

    for (i = 15; i >= 0; i--, value >>= 4)
        name[i] = digits[value & 15];
    name[16] = 0;
}

static BOOL parse_group_name(const WCHAR *name, GROUPID *id)
{
    ULONGLONG value = 0;
    int i;

    for (i = 0; name[i]; i++)
    {
        if (i == 16) return FALSE;
        if (name[i] >= '0' && name[i] <= '9') value = value << 4 | (name[i] - '0');
        else if (name[i] >= 'a' && name[i] <= 'f') value = value << 4 | (name[i] - 'a' + 10);
        else return FALSE;
    }
    *id = value;
    return i == 16 && value;
}

static DWORD open_groups(REGSAM access, HKEY *key)
{
    return RegOpenKeyExW(HKEY_CURRENT_USER, groups_key, 0, access, key);
}

static DWORD open_group(GROUPID id, const WCHAR *subkey, REGSAM access, HKEY *key)
{
    WCHAR path[17 + 8];
    HKEY groups;
    DWORD res;

    if (!id) return ERROR_INVALID_PARAMETER;
    if ((res = open_groups(KEY_READ, &groups))) return res;
    group_key_name(id, path);
    if (subkey)
    {
        lstrcatW(path, L"\\");
        lstrcatW(path, subkey);
    }
    res = RegOpenKeyExW(groups, path, 0, access, key);
    RegCloseKey(groups);
    return res;
}

static void url_value_name(const char *url, WCHAR name[17])
{
    ULONGLONG hash = 0xcbf29ce484222325;

    while (*url)
        hash = (hash ^ (BYTE)*url++) * 0x100000001b3;
    group_key_name(hash, name);
}

static int __cdecl compare_urls(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

static DWORD add_url(cache_url_list *list, const char *url)
{
    char *copy;

    if (list->count == list->size)
    {
        DWORD size = list->size ? list->size * 2 : 16;
        char **urls;

        if (size > MAXDWORD / sizeof(*urls) || !(urls = realloc(list->urls, size * sizeof(*urls))))
            return ERROR_NOT_ENOUGH_MEMORY;
        list->urls = urls;
        list->size = size;
    }
    if (!(copy = strdup(url))) return ERROR_NOT_ENOUGH_MEMORY;
    list->urls[list->count++] = copy;
    return ERROR_SUCCESS;
}

static DWORD read_group_urls(GROUPID id, cache_url_list *list)
{
    DWORD index, res, type, name_len, size, max_size;
    WCHAR name[32];
    char *url;
    HKEY key;

    if ((res = open_group(id, L"Urls", KEY_QUERY_VALUE, &key)))
        return res == ERROR_FILE_NOT_FOUND ? ERROR_SUCCESS : res;

    res = RegQueryInfoKeyW(key, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, &max_size, NULL, NULL);
    if (!res && !(url = malloc((size_t)max_size + 1))) res = ERROR_NOT_ENOUGH_MEMORY;
    if (res)
    {
        RegCloseKey(key);
        return res;
    }

    for (index = 0; !res; index++)
    {
        name_len = ARRAY_SIZE(name);
        size = max_size;
        res = RegEnumValueW(key, index, name, &name_len, NULL, &type, (BYTE *)url, &size);
        if (res == ERROR_MORE_DATA)
        {
            res = ERROR_SUCCESS;
            continue;
        }
        if (res || type != REG_BINARY) continue;
        url[size] = 0;
        res = add_url(list, url);
    }
    free(url);
    RegCloseKey(key);
    return res == ERROR_NO_MORE_ITEMS ? ERROR_SUCCESS : res;
}

static DWORD group_flags(GROUPID id)
{
    DWORD type, flags = 0, size = sizeof(flags);
    HKEY key;

    if (open_group(id, NULL, KEY_QUERY_VALUE, &key)) return 0;
    if (RegQueryValueExW(key, L"Flags", NULL, &type, (BYTE *)&flags, &size) || type != REG_DWORD) flags = 0;
    RegCloseKey(key);
    return flags;
}

static DWORD enum_groups(group_find_handle **ret)
{
    group_find_handle *find;
    DWORD index, res, len, count;
    WCHAR name[32];
    HKEY key;

    *ret = NULL;
    if ((res = open_groups(KEY_READ, &key)))
        return res == ERROR_FILE_NOT_FOUND ? ERROR_NO_MORE_FILES : res;

    res = RegQueryInfoKeyW(key, NULL, NULL, NULL, &count, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
    if (!res && !(find = calloc(1, offsetof(group_find_handle, ids) + ((size_t)count + 1) * sizeof(GROUPID))))
        res = ERROR_NOT_ENOUGH_MEMORY;
    if (res)
    {
        RegCloseKey(key);
        return res;
    }

    find->magic = CACHE_GROUP_FIND_MAGIC;
    for (index = 0; find->count < count; index++)
    {
        len = ARRAY_SIZE(name);
        res = RegEnumKeyExW(key, index, name, &len, NULL, NULL, NULL, NULL);
        if (res == ERROR_MORE_DATA) continue;
        if (res) break;
        if (parse_group_name(name, &find->ids[find->count])) find->count++;
    }
    RegCloseKey(key);
    if (res == ERROR_NO_MORE_ITEMS) res = ERROR_SUCCESS;
    if (!res && !find->count) res = ERROR_NO_MORE_FILES;
    if (res)
    {
        free(find);
        return res;
    }
    *ret = find;
    return ERROR_SUCCESS;
}

DWORD cache_group_get_urls(GROUPID except, DWORD flags, cache_url_list *list)
{
    group_find_handle *groups;
    DWORD i, res;

    memset(list, 0, sizeof(*list));
    res = enum_groups(&groups);
    if (res) return res == ERROR_NO_MORE_FILES ? ERROR_SUCCESS : res;

    for (i = 0; !res && i < groups->count; i++)
    {
        if (groups->ids[i] == except || (group_flags(groups->ids[i]) & flags) != flags) continue;
        res = read_group_urls(groups->ids[i], list);
    }
    free(groups);
    if (res) cache_group_free_urls(list);
    else if (list->count) qsort(list->urls, list->count, sizeof(*list->urls), compare_urls);
    return res;
}

DWORD cache_group_get_members(GROUPID id, cache_url_list *list)
{
    HKEY key;
    DWORD res;

    memset(list, 0, sizeof(*list));
    if ((res = open_group(id, NULL, KEY_READ, &key))) return res;
    RegCloseKey(key);

    res = read_group_urls(id, list);
    if (res) cache_group_free_urls(list);
    else if (list->count) qsort(list->urls, list->count, sizeof(*list->urls), compare_urls);
    return res;
}

BOOL cache_group_has_url(const cache_url_list *list, const char *url)
{
    return list->count && bsearch(&url, list->urls, list->count, sizeof(*list->urls), compare_urls);
}

void cache_group_free_urls(cache_url_list *list)
{
    DWORD i;

    for (i = 0; i < list->count; i++) free(list->urls[i]);
    free(list->urls);
    memset(list, 0, sizeof(*list));
}

void cache_group_forget_url(const char *url)
{
    DWORD i, error = GetLastError();
    group_find_handle *groups;
    WCHAR name[17];
    HKEY key;

    if (!enum_groups(&groups))
    {
        url_value_name(url, name);
        for (i = 0; i < groups->count; i++)
        {
            if (open_group(groups->ids[i], L"Urls", KEY_SET_VALUE, &key)) continue;
            RegDeleteValueW(key, name);
            RegCloseKey(key);
        }
        free(groups);
    }
    SetLastError(error);
}

BOOL cache_group_find_close(HANDLE handle)
{
    group_find_handle *find = handle;

    if (find->magic != CACHE_GROUP_FIND_MAGIC) return FALSE;
    SecureZeroMemory(&find->magic, sizeof(find->magic));
    free(find);
    return TRUE;
}

static BOOL set_result(DWORD res)
{
    if (res) SetLastError(res);
    return !res;
}

/***********************************************************************
 *           CreateUrlCacheGroup (WININET.@)
 */
GROUPID WINAPI CreateUrlCacheGroup(DWORD flags, void *reserved)
{
    HKEY groups, group;
    DWORD res, created = 0;
    WCHAR name[17];
    GROUPID id;

    TRACE("(%lx, %p)\n", flags, reserved);

    if (reserved || (flags & ~(CACHEGROUP_FLAG_GIDONLY | CACHEGROUP_FLAG_NONPURGEABLE)))
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }

    res = RegCreateKeyExW(HKEY_CURRENT_USER, groups_key, 0, NULL, 0, KEY_READ | KEY_CREATE_SUB_KEY, NULL,
                          &groups, NULL);
    if (!set_result(res)) return 0;

    do
    {
        if (!RtlGenRandom(&id, sizeof(id)))
        {
            res = ERROR_GEN_FAILURE;
            break;
        }
        id &= MAXLONGLONG;
        if (!id) continue;
        group_key_name(id, name);
        if (flags & CACHEGROUP_FLAG_GIDONLY)
        {
            res = RegOpenKeyExW(groups, name, 0, KEY_READ, &group);
            if (!res) RegCloseKey(group);
            if (res != ERROR_FILE_NOT_FOUND) continue;
            res = ERROR_SUCCESS;
            break;
        }
        if ((res = RegCreateKeyExW(groups, name, 0, NULL, 0, KEY_SET_VALUE, NULL, &group, &created))) break;
        if (created == REG_CREATED_NEW_KEY)
            res = RegSetValueExW(group, L"Flags", 0, REG_DWORD, (BYTE *)&flags, sizeof(flags));
        RegCloseKey(group);
    } while (!res && created != REG_CREATED_NEW_KEY);

    RegCloseKey(groups);
    return set_result(res) ? id : 0;
}

/***********************************************************************
 *           DeleteUrlCacheGroup (WININET.@)
 */
BOOL WINAPI DeleteUrlCacheGroup(GROUPID id, DWORD flags, void *reserved)
{
    cache_url_list members, others;
    WCHAR name[17];
    DWORD i, res;
    HKEY groups;

    TRACE("(%s, %lx, %p)\n", wine_dbgstr_longlong(id), flags, reserved);

    if (reserved) return set_result(ERROR_INVALID_PARAMETER);
    if ((res = cache_group_get_members(id, &members))) return set_result(res);

    if (flags & CACHEGROUP_FLAG_FLUSHURL_ONDELETE)
    {
        if ((res = cache_group_get_urls(id, 0, &others)))
        {
            cache_group_free_urls(&members);
            return set_result(res);
        }
        for (i = 0; i < members.count; i++)
            if (!cache_group_has_url(&others, members.urls[i])) DeleteUrlCacheEntryA(members.urls[i]);
        cache_group_free_urls(&others);
    }
    cache_group_free_urls(&members);

    if ((res = open_groups(KEY_READ, &groups))) return set_result(res);
    group_key_name(id, name);
    res = RegDeleteTreeW(groups, name);
    RegCloseKey(groups);
    return set_result(res);
}

/***********************************************************************
 *           FindFirstUrlCacheGroup (WININET.@)
 */
HANDLE WINAPI FindFirstUrlCacheGroup(DWORD flags, DWORD filter, void *condition, DWORD condition_size,
                                     GROUPID *id, void *reserved)
{
    group_find_handle *find;

    TRACE("(%lx, %lx, %p, %lu, %p, %p)\n", flags, filter, condition, condition_size, id, reserved);

    if (flags || filter != CACHEGROUP_SEARCH_ALL || condition || condition_size || !id || reserved)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    if (!set_result(enum_groups(&find))) return NULL;
    *id = find->ids[find->next++];
    return find;
}

/***********************************************************************
 *           FindNextUrlCacheGroup (WININET.@)
 */
BOOL WINAPI FindNextUrlCacheGroup(HANDLE handle, GROUPID *id, void *reserved)
{
    group_find_handle *find = handle;

    TRACE("(%p, %p, %p)\n", handle, id, reserved);

    if (!find || find->magic != CACHE_GROUP_FIND_MAGIC) return set_result(ERROR_INVALID_HANDLE);
    if (!id || reserved) return set_result(ERROR_INVALID_PARAMETER);
    if (find->next == find->count) return set_result(ERROR_NO_MORE_FILES);
    *id = find->ids[find->next++];
    return TRUE;
}

static DWORD read_dword(HKEY key, const WCHAR *name)
{
    DWORD type, value, size = sizeof(value);

    if (RegQueryValueExW(key, name, NULL, &type, (BYTE *)&value, &size) || type != REG_DWORD) return 0;
    return value;
}

static DWORD group_disk_usage(GROUPID id, DWORD *usage)
{
    cache_url_list members;
    ULONGLONG total = 0;
    DWORD i, res;

    if ((res = cache_group_get_members(id, &members))) return res;
    for (i = 0; i < members.count; i++)
    {
        INTERNET_CACHE_ENTRY_INFOA *info;
        DWORD size = 0;

        if (GetUrlCacheEntryInfoA(members.urls[i], NULL, &size) || GetLastError() != ERROR_INSUFFICIENT_BUFFER)
            continue;
        if (!(info = malloc(size)))
        {
            res = ERROR_NOT_ENOUGH_MEMORY;
            break;
        }
        if (GetUrlCacheEntryInfoA(members.urls[i], info, &size))
            total += (ULONGLONG)info->dwSizeHigh << 32 | info->dwSizeLow;
        free(info);
    }
    cache_group_free_urls(&members);
    total = (total + 1023) / 1024;
    *usage = min(total, MAXDWORD);
    return res;
}

static DWORD get_group_info(GROUPID id, DWORD attributes, INTERNET_CACHE_GROUP_INFOW *info)
{
    static const DWORD known = CACHEGROUP_ATTRIBUTE_BASIC | CACHEGROUP_ATTRIBUTE_FLAG | CACHEGROUP_READWRITE_MASK;
    DWORD res, size;
    HKEY key;

    if (!attributes || (attributes != CACHEGROUP_ATTRIBUTE_GET_ALL && (attributes & ~known)))
        return ERROR_INVALID_PARAMETER;
    if ((res = open_group(id, NULL, KEY_QUERY_VALUE, &key))) return res;

    memset(info, 0, sizeof(*info));
    if (attributes & (CACHEGROUP_ATTRIBUTE_BASIC | CACHEGROUP_ATTRIBUTE_FLAG))
        info->dwGroupFlags = read_dword(key, L"Flags");
    if (attributes & (CACHEGROUP_ATTRIBUTE_BASIC | CACHEGROUP_ATTRIBUTE_TYPE))
        info->dwGroupType = read_dword(key, L"Type");
    if (attributes & (CACHEGROUP_ATTRIBUTE_BASIC | CACHEGROUP_ATTRIBUTE_QUOTA))
        info->dwDiskQuota = read_dword(key, L"Quota");
    if (attributes & CACHEGROUP_ATTRIBUTE_STORAGE)
    {
        size = sizeof(info->dwOwnerStorage);
        if (RegQueryValueExW(key, L"Storage", NULL, NULL, (BYTE *)info->dwOwnerStorage, &size)
            || size != sizeof(info->dwOwnerStorage))
            memset(info->dwOwnerStorage, 0, sizeof(info->dwOwnerStorage));
    }
    if (attributes & CACHEGROUP_ATTRIBUTE_GROUPNAME)
    {
        size = sizeof(info->szGroupName) - sizeof(WCHAR);
        if (RegQueryValueExW(key, L"Name", NULL, NULL, (BYTE *)info->szGroupName, &size))
            info->szGroupName[0] = 0;
    }
    RegCloseKey(key);

    if (attributes & CACHEGROUP_ATTRIBUTE_BASIC) res = group_disk_usage(id, &info->dwDiskUsage);
    return res;
}

/***********************************************************************
 *           GetUrlCacheGroupAttributeW (WININET.@)
 */
BOOL WINAPI GetUrlCacheGroupAttributeW(GROUPID id, DWORD flags, DWORD attributes,
                                       INTERNET_CACHE_GROUP_INFOW *info, DWORD *size, void *reserved)
{
    INTERNET_CACHE_GROUP_INFOW result;
    DWORD res;

    TRACE("(%s, %lx, %lx, %p, %p, %p)\n", wine_dbgstr_longlong(id), flags, attributes, info, size, reserved);

    if (flags || !size || reserved) return set_result(ERROR_INVALID_PARAMETER);
    if ((res = get_group_info(id, attributes, &result))) return set_result(res);
    if (!info || *size < sizeof(*info))
    {
        *size = sizeof(*info);
        return set_result(ERROR_INSUFFICIENT_BUFFER);
    }
    result.dwGroupSize = *size = sizeof(*info);
    *info = result;
    return TRUE;
}

/***********************************************************************
 *           GetUrlCacheGroupAttributeA (WININET.@)
 */
BOOL WINAPI GetUrlCacheGroupAttributeA(GROUPID id, DWORD flags, DWORD attributes,
                                       INTERNET_CACHE_GROUP_INFOA *info, DWORD *size, void *reserved)
{
    INTERNET_CACHE_GROUP_INFOW result;
    DWORD res;

    TRACE("(%s, %lx, %lx, %p, %p, %p)\n", wine_dbgstr_longlong(id), flags, attributes, info, size, reserved);

    if (flags || !size || reserved) return set_result(ERROR_INVALID_PARAMETER);
    if ((res = get_group_info(id, attributes, &result))) return set_result(res);
    if (!info || *size < sizeof(*info))
    {
        *size = sizeof(*info);
        return set_result(ERROR_INSUFFICIENT_BUFFER);
    }

    info->dwGroupSize = *size = sizeof(*info);
    info->dwGroupFlags = result.dwGroupFlags;
    info->dwGroupType = result.dwGroupType;
    info->dwDiskUsage = result.dwDiskUsage;
    info->dwDiskQuota = result.dwDiskQuota;
    memcpy(info->dwOwnerStorage, result.dwOwnerStorage, sizeof(info->dwOwnerStorage));
    memset(info->szGroupName, 0, sizeof(info->szGroupName));
    if (!WideCharToMultiByte(CP_ACP, 0, result.szGroupName, -1, info->szGroupName, sizeof(info->szGroupName),
                             NULL, NULL))
        info->szGroupName[sizeof(info->szGroupName) - 1] = 0;
    return TRUE;
}

static DWORD write_dword(HKEY key, const WCHAR *name, DWORD value)
{
    return RegSetValueExW(key, name, 0, REG_DWORD, (BYTE *)&value, sizeof(value));
}

/***********************************************************************
 *           SetUrlCacheGroupAttributeW (WININET.@)
 */
BOOL WINAPI SetUrlCacheGroupAttributeW(GROUPID id, DWORD flags, DWORD attributes,
                                       INTERNET_CACHE_GROUP_INFOW *info, void *reserved)
{
    DWORD len = 0, res;
    HKEY key;

    TRACE("(%s, %lx, %lx, %p, %p)\n", wine_dbgstr_longlong(id), flags, attributes, info, reserved);

    if (flags || !info || reserved || !attributes
        || (attributes & ~(CACHEGROUP_ATTRIBUTE_FLAG | CACHEGROUP_READWRITE_MASK)))
        return set_result(ERROR_INVALID_PARAMETER);
    if (attributes & CACHEGROUP_ATTRIBUTE_GROUPNAME)
    {
        while (len < GROUPNAME_MAX_LENGTH && info->szGroupName[len]) len++;
        if (len == GROUPNAME_MAX_LENGTH) return set_result(ERROR_INVALID_PARAMETER);
    }

    if ((res = open_group(id, NULL, KEY_SET_VALUE, &key))) return set_result(res);
    if (attributes & CACHEGROUP_ATTRIBUTE_FLAG)
        res = write_dword(key, L"Flags", info->dwGroupFlags & CACHEGROUP_FLAG_NONPURGEABLE);
    if (!res && (attributes & CACHEGROUP_ATTRIBUTE_TYPE)) res = write_dword(key, L"Type", info->dwGroupType);
    if (!res && (attributes & CACHEGROUP_ATTRIBUTE_QUOTA)) res = write_dword(key, L"Quota", info->dwDiskQuota);
    if (!res && (attributes & CACHEGROUP_ATTRIBUTE_STORAGE))
        res = RegSetValueExW(key, L"Storage", 0, REG_BINARY, (BYTE *)info->dwOwnerStorage,
                             sizeof(info->dwOwnerStorage));
    if (!res && (attributes & CACHEGROUP_ATTRIBUTE_GROUPNAME))
        res = RegSetValueExW(key, L"Name", 0, REG_SZ, (BYTE *)info->szGroupName, (len + 1) * sizeof(WCHAR));
    RegCloseKey(key);
    return set_result(res);
}

/***********************************************************************
 *           SetUrlCacheGroupAttributeA (WININET.@)
 */
BOOL WINAPI SetUrlCacheGroupAttributeA(GROUPID id, DWORD flags, DWORD attributes,
                                       INTERNET_CACHE_GROUP_INFOA *info, void *reserved)
{
    INTERNET_CACHE_GROUP_INFOW infoW = { 0 };

    if (!info) return set_result(ERROR_INVALID_PARAMETER);

    infoW.dwGroupFlags = info->dwGroupFlags;
    infoW.dwGroupType = info->dwGroupType;
    infoW.dwDiskQuota = info->dwDiskQuota;
    memcpy(infoW.dwOwnerStorage, info->dwOwnerStorage, sizeof(infoW.dwOwnerStorage));
    if (attributes & CACHEGROUP_ATTRIBUTE_GROUPNAME)
    {
        if (!memchr(info->szGroupName, 0, sizeof(info->szGroupName))
            || !MultiByteToWideChar(CP_ACP, 0, info->szGroupName, -1, infoW.szGroupName, GROUPNAME_MAX_LENGTH))
            return set_result(ERROR_INVALID_PARAMETER);
    }
    return SetUrlCacheGroupAttributeW(id, flags, attributes, &infoW, reserved);
}

/***********************************************************************
 *           SetUrlCacheEntryGroupA (WININET.@)
 */
BOOL WINAPI SetUrlCacheEntryGroupA(const char *url, DWORD flags, GROUPID id, BYTE *attributes,
                                   DWORD attributes_size, void *reserved)
{
    DWORD res, size = 0;
    HKEY group, urls;
    WCHAR name[17];

    TRACE("(%s, %lx, %s, %p, %lu, %p)\n", debugstr_a(url), flags, wine_dbgstr_longlong(id), attributes,
          attributes_size, reserved);

    if (!url || flags > INTERNET_CACHE_GROUP_REMOVE || attributes || attributes_size || reserved)
        return set_result(ERROR_INVALID_PARAMETER);

    if (!GetUrlCacheEntryInfoA(url, NULL, &size) && GetLastError() != ERROR_INSUFFICIENT_BUFFER) return FALSE;

    if ((res = open_group(id, NULL, KEY_READ | KEY_CREATE_SUB_KEY, &group))) return set_result(res);
    res = RegCreateKeyExW(group, L"Urls", 0, NULL, 0, KEY_SET_VALUE, NULL, &urls, NULL);
    RegCloseKey(group);
    if (res) return set_result(res);

    url_value_name(url, name);
    if (flags == INTERNET_CACHE_GROUP_REMOVE) res = RegDeleteValueW(urls, name);
    else res = RegSetValueExW(urls, name, 0, REG_BINARY, (const BYTE *)url, strlen(url));
    RegCloseKey(urls);
    return set_result(res);
}
