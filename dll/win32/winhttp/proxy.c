/*
 * PROJECT:     LiberNT WinHTTP
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Proxy lists, bypass lists and the proxy of a request
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdarg.h>
#include <wchar.h>

#include "windef.h"
#include "winbase.h"
#include "winsock2.h"
#include "ws2ipdef.h"
#include "winhttp.h"

#include "wine/debug.h"
#include "winhttp_private.h"

WINE_DEFAULT_DEBUG_CHANNEL(winhttp);

static BOOL is_separator( WCHAR ch )
{
    return ch == ';' || ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
}

static const WCHAR *next_token( const WCHAR *str, size_t *len )
{
    size_t i;

    while (is_separator( *str )) str++;
    for (i = 0; str[i] && !is_separator( str[i] ); i++) ;
    *len = i;
    return i ? str : NULL;
}

static BOOL match_prefix( const WCHAR **str, size_t *len, const WCHAR *prefix )
{
    size_t prefix_len = wcslen( prefix );

    if (*len < prefix_len || wcsnicmp( *str, prefix, prefix_len )) return FALSE;
    *str += prefix_len;
    *len -= prefix_len;
    return TRUE;
}

static const WCHAR *find_char( const WCHAR *str, size_t len, WCHAR ch )
{
    for (; len; str++, len--)
        if (*str == ch) return str;
    return NULL;
}

void free_proxy_entries( WINHTTP_PROXY_RESULT_ENTRY *entries, DWORD count )
{
    DWORD i;

    for (i = 0; i < count; i++) free( entries[i].pwszProxy );
    free( entries );
}

DWORD add_proxy_entry( WINHTTP_PROXY_RESULT_ENTRY **entries, DWORD *count, INTERNET_SCHEME scheme, const WCHAR *server,
                       size_t len, BOOL bypass )
{
    INTERNET_PORT port = scheme == INTERNET_SCHEME_HTTPS ? INTERNET_DEFAULT_HTTPS_PORT :
                         scheme == INTERNET_SCHEME_SOCKS ? 1080 : INTERNET_DEFAULT_HTTP_PORT;
    const WCHAR *colon = NULL, *end = NULL, *ptr;
    WINHTTP_PROXY_RESULT_ENTRY *entry;
    unsigned int value = 0;
    WCHAR *name = NULL;

    if (server)
    {
        if (len && *server == '[') end = find_char( server, len, ']' );
        colon = end ? end + 1 : find_char( server, len, ':' );
        if (colon && (colon >= server + len || *colon != ':')) colon = NULL;
        if (colon)
        {
            for (ptr = colon + 1; ptr < server + len && *ptr >= '0' && *ptr <= '9' && value <= 0xffff; ptr++)
                value = value * 10 + *ptr - '0';
            if (ptr < server + len && *ptr != '/') return ERROR_INVALID_PARAMETER;
            if (value > 0xffff) return ERROR_INVALID_PARAMETER;
            if (value) port = value;
            len = colon - server;
        }
        else if ((ptr = find_char( server, len, '/' ))) len = ptr - server;
        if (!len) return ERROR_INVALID_PARAMETER;
        if (!(name = malloc( (len + 1) * sizeof(WCHAR) ))) return ERROR_NOT_ENOUGH_MEMORY;
        memcpy( name, server, len * sizeof(WCHAR) );
        name[len] = 0;
    }

    if (!(entry = realloc( *entries, (*count + 1) * sizeof(*entry) )))
    {
        free( name );
        return ERROR_NOT_ENOUGH_MEMORY;
    }
    *entries = entry;
    entry += (*count)++;
    memset( entry, 0, sizeof(*entry) );
    entry->fBypass = bypass;
    if (name)
    {
        entry->fProxy = TRUE;
        entry->ProxyScheme = scheme;
        entry->pwszProxy = name;
        entry->ProxyPort = port;
    }
    return ERROR_SUCCESS;
}

/* ([<scheme>=][<scheme>"://"]<server>[":"<port>]), separated by semicolons or white space */
DWORD parse_proxy_list( const WCHAR *list, BOOL secure, WINHTTP_PROXY_RESULT_ENTRY **entries, DWORD *count )
{
    DWORD ret;
    size_t len;

    while ((list = next_token( list, &len )))
    {
        const WCHAR *server = list;
        INTERNET_SCHEME scheme = INTERNET_SCHEME_HTTP;

        list += len;
        if (match_prefix( &server, &len, L"http=" ))
        {
            if (secure) continue;
        }
        else if (match_prefix( &server, &len, L"https=" ))
        {
            if (!secure) continue;
        }
        else if (find_char( server, len, '=' )) continue;

        if (match_prefix( &server, &len, L"https://" )) scheme = INTERNET_SCHEME_HTTPS;
        else if (!match_prefix( &server, &len, L"http://" ))
        {
            const WCHAR *slash = find_char( server, len, '/' );
            if (slash && slash > server && slash[-1] == ':') continue;
        }

        ret = add_proxy_entry( entries, count, scheme, server, len, FALSE );
        if (ret == ERROR_NOT_ENOUGH_MEMORY) return ret;
        if (ret) WARN( "ignoring proxy %s\n", debugstr_wn(server, len) );
    }
    return ERROR_SUCCESS;
}

static BOOL match_pattern( const WCHAR *pattern, size_t len, const WCHAR *str )
{
    const WCHAR *star = NULL, *retry = NULL, *end = pattern + len;

    while (*str)
    {
        if (pattern < end && *pattern == '*')
        {
            star = ++pattern;
            retry = str;
        }
        else if (pattern < end && towlower( *pattern ) == towlower( *str ))
        {
            pattern++;
            str++;
        }
        else if (star)
        {
            pattern = star;
            str = ++retry;
        }
        else return FALSE;
    }
    while (pattern < end && *pattern == '*') pattern++;
    return pattern == end;
}

BOOL match_bypass_list( const WCHAR *list, const WCHAR *host )
{
    size_t len;

    if (!list) return FALSE;
    while ((list = next_token( list, &len )))
    {
        const WCHAR *pattern = list;

        list += len;
        if (len == 7 && !wcsnicmp( pattern, L"<local>", len ))
        {
            if (!wcschr( host, '.' ) && !wcschr( host, ':' )) return TRUE;
            continue;
        }
        if (!match_prefix( &pattern, &len, L"http://" )) match_prefix( &pattern, &len, L"https://" );
        if (match_pattern( pattern, len, host )) return TRUE;
    }
    return FALSE;
}

void free_proxy_config( struct proxy_config *config )
{
    free( config->server );
    free( config->bypass );
    memset( config, 0, sizeof(*config) );
}

static BOOL copy_proxy_config( struct proxy_config *dst, DWORD access, const WCHAR *server, const WCHAR *bypass )
{
    memset( dst, 0, sizeof(*dst) );
    dst->access = access;
    if (server && !(dst->server = wcsdup( server ))) return FALSE;
    if (bypass && !(dst->bypass = wcsdup( bypass )))
    {
        free_proxy_config( dst );
        return FALSE;
    }
    return TRUE;
}

/* The caller owns config, which is only written when the function succeeds */
DWORD read_proxy_info( const WINHTTP_PROXY_INFO *info, DWORD size, struct proxy_config *config )
{
    WINHTTP_PROXY_INFO defaults;
    BOOL ret;

    if (!info || size != sizeof(*info)) return ERROR_INSUFFICIENT_BUFFER;
    switch (info->dwAccessType)
    {
    case WINHTTP_ACCESS_TYPE_NO_PROXY:
    case WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY:
        ret = copy_proxy_config( config, info->dwAccessType, NULL, NULL );
        break;
    case WINHTTP_ACCESS_TYPE_NAMED_PROXY:
        if (!info->lpszProxy) return ERROR_INVALID_PARAMETER;
        ret = copy_proxy_config( config, info->dwAccessType, info->lpszProxy, info->lpszProxyBypass );
        break;
    case WINHTTP_ACCESS_TYPE_DEFAULT_PROXY:
        if (!WinHttpGetDefaultProxyConfiguration( &defaults )) return GetLastError();
        ret = copy_proxy_config( config, defaults.dwAccessType, defaults.lpszProxy, defaults.lpszProxyBypass );
        GlobalFree( defaults.lpszProxy );
        GlobalFree( defaults.lpszProxyBypass );
        break;
    default:
        return ERROR_INVALID_PARAMETER;
    }
    if (!ret) return ERROR_NOT_ENOUGH_MEMORY;
    config->set = TRUE;
    return ERROR_SUCCESS;
}

static BOOL global_dup( const WCHAR *src, WCHAR **dst )
{
    size_t size;

    *dst = NULL;
    if (!src) return TRUE;
    size = (wcslen( src ) + 1) * sizeof(WCHAR);
    if (!(*dst = GlobalAlloc( 0, size ))) return FALSE;
    memcpy( *dst, src, size );
    return TRUE;
}

DWORD write_proxy_info( DWORD access, const WCHAR *server, const WCHAR *bypass, WINHTTP_PROXY_INFO *info )
{
    info->dwAccessType = access;
    if (!global_dup( server, &info->lpszProxy )) return ERROR_NOT_ENOUGH_MEMORY;
    if (!global_dup( bypass, &info->lpszProxyBypass ))
    {
        GlobalFree( info->lpszProxy );
        info->lpszProxy = NULL;
        return ERROR_NOT_ENOUGH_MEMORY;
    }
    return ERROR_SUCCESS;
}

void get_session_proxy( struct session *session, DWORD *access, const WCHAR **server, const WCHAR **bypass )
{
    *access = session->access;
    *server = session->proxy_server;
    *bypass = session->proxy_bypass;
}

static INTERNET_PORT get_request_port( const struct request *request )
{
    if (request->connect->hostport) return request->connect->hostport;
    return request->hdr.flags & WINHTTP_FLAG_SECURE ? INTERNET_DEFAULT_HTTPS_PORT : INTERNET_DEFAULT_HTTP_PORT;
}

static DWORD set_target( struct request *request, const WCHAR *server, INTERNET_PORT port, BOOL use_proxy )
{
    struct target *target = &request->target;
    struct connect *connect = request->connect;
    WCHAR *name;

    if (!target->servername || wcsicmp( target->servername, server ))
    {
        if (!(name = wcsdup( server ))) return ERROR_OUTOFMEMORY;
        free( target->servername );
        target->servername = name;
        target->resolved = FALSE;
    }
    if (target->serverport != port) target->resolved = FALSE;
    target->serverport = port;
    target->use_proxy = use_proxy;
    if (!use_proxy && !target->resolved && connect->resolved && connect->serverport == port)
    {
        target->sockaddr = connect->sockaddr;
        target->resolved = TRUE;
    }
    return ERROR_SUCCESS;
}

static DWORD select_target( struct request *request )
{
    const WINHTTP_PROXY_RESULT_ENTRY *entry;

    if (request->proxy_index < request->num_proxies)
    {
        entry = &request->proxies[request->proxy_index];
        if (entry->fProxy) return set_target( request, entry->pwszProxy, entry->ProxyPort, TRUE );
    }
    return set_target( request, request->connect->hostname, get_request_port( request ), FALSE );
}

static BOOL is_loopback( const WCHAR *host )
{
    return !wcsicmp( host, L"localhost" ) || !wcsicmp( host, L"loopback" ) || !wcsncmp( host, L"127.", 4 ) ||
           !wcscmp( host, L"::1" ) || !wcscmp( host, L"[::1]" );
}

/* A request that finds no usable proxy goes to its host */
static DWORD find_automatic_proxies( struct request *request )
{
    WINHTTP_AUTOPROXY_OPTIONS options = { WINHTTP_AUTOPROXY_ALLOW_AUTOCONFIG | WINHTTP_AUTOPROXY_ALLOW_STATIC };
    BOOL secure = !!(request->hdr.flags & WINHTTP_FLAG_SECURE);
    const WCHAR *host = request->connect->hostname, *path = secure ? L"/" : request->path;
    BOOL brackets = wcschr( host, ':' ) && *host != '[';
    WINHTTP_PROXY_RESULT_ENTRY *entries;
    size_t len = wcslen( host ) + wcslen( path ) + ARRAY_SIZE(L"https://[]:65535");
    DWORD ret, count, i;
    WCHAR *url;

    if (is_loopback( host )) return ERROR_SUCCESS;
    if (!(url = malloc( len * sizeof(WCHAR) ))) return ERROR_OUTOFMEMORY;
    swprintf( url, len, L"%s://%s%s%s:%u%s", secure ? L"https" : L"http", brackets ? L"[" : L"", host,
              brackets ? L"]" : L"", get_request_port( request ), path );
    ret = resolve_proxies( url, &options, &entries, &count );
    free( url );
    if (ret)
    {
        WARN( "no proxy settings, error %lu\n", ret );
        return ret == ERROR_NOT_ENOUGH_MEMORY ? ERROR_OUTOFMEMORY : ERROR_SUCCESS;
    }
    for (i = 0; i < count; i++)
    {
        if (entries[i].fProxy && entries[i].ProxyScheme == INTERNET_SCHEME_SOCKS)
        {
            /* TODO: connect through SOCKS proxies */
            FIXME( "SOCKS proxy %s is skipped\n", debugstr_w(entries[i].pwszProxy) );
            free( entries[i].pwszProxy );
        }
        else entries[request->num_proxies++] = entries[i];
    }
    request->proxies = entries;
    return ERROR_SUCCESS;
}

DWORD set_request_target( struct request *request )
{
    BOOL secure = !!(request->hdr.flags & WINHTTP_FLAG_SECURE);
    struct session *session = request->connect->session;
    const WCHAR *server, *bypass;
    struct proxy_config config;
    DWORD access, ret;
    BOOL copied;

    if (request->proxy.set)
        copied = copy_proxy_config( &config, request->proxy.access, request->proxy.server, request->proxy.bypass );
    else
    {
        EnterCriticalSection( &session->cs );
        get_session_proxy( session, &access, &server, &bypass );
        copied = copy_proxy_config( &config, access, server, bypass );
        LeaveCriticalSection( &session->cs );
    }
    if (!copied) return ERROR_OUTOFMEMORY;

    free_proxy_entries( request->proxies, request->num_proxies );
    request->proxies = NULL;
    request->num_proxies = request->proxy_index = 0;

    ret = ERROR_SUCCESS;
    if (config.access == WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY) ret = find_automatic_proxies( request );
    else if (config.server && !match_bypass_list( config.bypass, request->connect->hostname ))
        ret = parse_proxy_list( config.server, secure, &request->proxies, &request->num_proxies );
    free_proxy_config( &config );
    return ret ? ret : select_target( request );
}

BOOL next_request_target( struct request *request, DWORD error )
{
    if (error != ERROR_WINHTTP_NAME_NOT_RESOLVED && error != ERROR_WINHTTP_CANNOT_CONNECT &&
        error != ERROR_WINHTTP_TIMEOUT) return FALSE;
    if (request->proxy_index + 1 >= request->num_proxies) return FALSE;
    request->proxy_index++;
    return !select_target( request );
}
