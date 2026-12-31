/*
 * PROJECT:     LiberNT Internet Extensions
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     HTTP Strict Transport Security (RFC 6797)
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"

WINE_DEFAULT_DEBUG_CHANNEL(wininet);

#define FILETIME_SECOND 10000000ull
#define MAX_HSTS_AGE    (10ull * 366 * 24 * 60 * 60)

static const WCHAR hsts_key[] =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Internet Settings\\5.0\\Cache\\Hsts";

typedef struct
{
    ULONGLONG expires;
    DWORD subdomains;
    DWORD reserved;
} hsts_entry;

static BOOL normalize_host(substr_t host, WCHAR *name, size_t size)
{
    BOOL is_address = TRUE;
    size_t i;

    if (host.len && host.str[host.len - 1] == '.') host.len--;
    if (!host.len || host.len >= size) return FALSE;
    for (i = 0; i < host.len; i++)
    {
        if (host.str[i] == ':' || host.str[i] == '\\' || host.str[i] == '/') return FALSE;
        if (host.str[i] != '.' && (host.str[i] < '0' || host.str[i] > '9')) is_address = FALSE;
        name[i] = towlower(host.str[i]);
    }
    name[i] = 0;
    return !is_address;
}

static BOOL is_known_host(HKEY key, const WCHAR *name, BOOL is_parent, ULONGLONG now)
{
    DWORD type, size = sizeof(hsts_entry);
    hsts_entry entry;

    if (RegQueryValueExW(key, name, NULL, &type, (BYTE *)&entry, &size)) return FALSE;
    if (type != REG_BINARY || size != sizeof(entry)) return FALSE;
    return entry.expires > now && (!is_parent || entry.subdomains);
}

BOOL hsts_is_enabled(substr_t host)
{
    WCHAR name[256];
    const WCHAR *ptr;
    BOOL ret;
    FILETIME ft;
    ULONGLONG now;
    HKEY key;

    if (!normalize_host(host, name, ARRAY_SIZE(name))) return FALSE;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, hsts_key, 0, KEY_QUERY_VALUE, &key)) return FALSE;

    GetSystemTimeAsFileTime(&ft);
    now = (ULONGLONG)ft.dwHighDateTime << 32 | ft.dwLowDateTime;
    ret = is_known_host(key, name, FALSE, now);
    for (ptr = name; !ret && (ptr = wcschr(ptr, '.')); )
        ret = is_known_host(key, ++ptr, TRUE, now);
    RegCloseKey(key);
    return ret;
}

static substr_t trim(substr_t str)
{
    while (str.len && (*str.str == ' ' || *str.str == '\t')) str = substr(str.str + 1, str.len - 1);
    while (str.len && (str.str[str.len - 1] == ' ' || str.str[str.len - 1] == '\t')) str.len--;
    return str;
}

static BOOL parse_max_age(substr_t value, ULONGLONG *age)
{
    size_t i;

    if (value.len >= 2 && value.str[0] == '"' && value.str[value.len - 1] == '"')
        value = substr(value.str + 1, value.len - 2);
    if (!value.len) return FALSE;
    for (i = 0, *age = 0; i < value.len; i++)
    {
        if (value.str[i] < '0' || value.str[i] > '9') return FALSE;
        *age = min(*age * 10 + value.str[i] - '0', MAX_HSTS_AGE);
    }
    return TRUE;
}

static BOOL is_name(substr_t str, const WCHAR *name)
{
    return str.len == lstrlenW(name) && !wcsnicmp(str.str, name, str.len);
}

static const WCHAR *directive_end(const WCHAR *str)
{
    BOOL quoted = FALSE;

    for (; *str && (quoted || *str != ';'); str++)
    {
        if (*str == '"') quoted = !quoted;
        else if (quoted && *str == '\\' && str[1]) str++;
    }
    return str;
}

static BOOL parse_header(const WCHAR *header, ULONGLONG *age, BOOL *subdomains)
{
    BOOL has_age = FALSE;

    *subdomains = FALSE;
    for (;;)
    {
        const WCHAR *end = directive_end(header), *equal = wmemchr(header, '=', end - header);
        substr_t name = trim(substr(header, (equal ? equal : end) - header));

        if (is_name(name, L"max-age"))
        {
            if (has_age || !equal || !parse_max_age(trim(substr(equal + 1, end - equal - 1)), age)) return FALSE;
            has_age = TRUE;
        }
        else if (is_name(name, L"includeSubDomains"))
        {
            if (*subdomains || equal) return FALSE;
            *subdomains = TRUE;
        }
        if (!*end) return has_age;
        header = end + 1;
    }
}

void hsts_process_header(substr_t host, const WCHAR *header)
{
    hsts_entry entry = { 0 };
    WCHAR name[256];
    BOOL subdomains;
    ULONGLONG age;
    FILETIME now;
    HKEY key;

    if (!normalize_host(host, name, ARRAY_SIZE(name))) return;
    if (!parse_header(header, &age, &subdomains))
    {
        WARN("invalid header %s\n", debugstr_w(header));
        return;
    }
    if (RegCreateKeyExW(HKEY_CURRENT_USER, hsts_key, 0, NULL, 0, KEY_SET_VALUE, NULL, &key, NULL)) return;

    if (!age) RegDeleteValueW(key, name);
    else
    {
        GetSystemTimeAsFileTime(&now);
        entry.expires = ((ULONGLONG)now.dwHighDateTime << 32 | now.dwLowDateTime) + age * FILETIME_SECOND;
        entry.subdomains = subdomains;
        RegSetValueExW(key, name, 0, REG_BINARY, (BYTE *)&entry, sizeof(entry));
    }
    RegCloseKey(key);
}

/***********************************************************************
 *           HttpIsHostHstsEnabled (WININET.@)
 */
DWORD WINAPI HttpIsHostHstsEnabled(const WCHAR *url, BOOL *enabled)
{
    URL_COMPONENTSW components = { sizeof(components) };

    TRACE("(%s, %p)\n", debugstr_w(url), enabled);

    if (!url || !enabled) return ERROR_INVALID_PARAMETER;
    *enabled = FALSE;

    components.dwHostNameLength = 1;
    if (!InternetCrackUrlW(url, 0, 0, &components)) return GetLastError();
    if (!components.dwHostNameLength) return ERROR_INTERNET_INVALID_URL;
    *enabled = hsts_is_enabled(substr(components.lpszHostName, components.dwHostNameLength));
    return ERROR_SUCCESS;
}
