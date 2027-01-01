/*
 * PROJECT:     LiberNT WinHTTP
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Proxy resolver handles, stored proxy settings and their change notifications
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdarg.h>
#include <wchar.h>

#include "windef.h"
#include "winbase.h"
#include "winsock2.h"
#include "ws2ipdef.h"
#include "winhttp.h"
#include "winreg.h"

#include "wine/debug.h"
#include "winhttp_private.h"

WINE_DEFAULT_DEBUG_CHANNEL(winhttp);

#define SETTINGS_MAGIC 0x46
#ifndef REG_NOTIFY_THREAD_AGNOSTIC
#define REG_NOTIFY_THREAD_AGNOSTIC 0x10000000
#endif

static const WCHAR connections_path[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Internet Settings\\Connections";
static const WCHAR policy_path[] = L"Software\\Policies\\Microsoft\\Windows\\CurrentVersion\\Internet Settings";
static const WCHAR default_connection[] = L"DefaultConnectionSettings";

struct stored_settings
{
    DWORD version;
    DWORD flags;
    WCHAR *proxy;
    WCHAR *bypass;
    WCHAR *autoconfig_url;
    WCHAR *connection;
};

struct resolver
{
    struct object_header hdr;
    struct session *session;
    struct queue queue;
    SRWLOCK lock;
    BOOL have_proxies;
    WINHTTP_PROXY_RESULT_ENTRY *proxies;
    DWORD num_proxies;
    BOOL have_settings;
    struct stored_settings settings;
};

struct resolver_task
{
    struct task_header task_hdr;
    DWORD_PTR context;
    DWORD api;
    WINHTTP_AUTOPROXY_OPTIONS options;
    WCHAR *text;
    WCHAR buffer[1];
};

static void free_settings( struct stored_settings *settings )
{
    free( settings->proxy );
    free( settings->bypass );
    free( settings->autoconfig_url );
    free( settings->connection );
    memset( settings, 0, sizeof(*settings) );
}

static BOOL duplicate( const WCHAR *src, WCHAR **dst )
{
    *dst = NULL;
    return !src || (*dst = wcsdup( src ));
}

static DWORD read_dword( const BYTE **ptr, const BYTE *end, DWORD *value )
{
    if (end - *ptr < sizeof(*value)) return ERROR_INVALID_DATA;
    memcpy( value, *ptr, sizeof(*value) );
    *ptr += sizeof(*value);
    return ERROR_SUCCESS;
}

static DWORD read_text( const BYTE **ptr, const BYTE *end, WCHAR **text )
{
    DWORD ret, size, len;

    if ((ret = read_dword( ptr, end, &size ))) return ret;
    if (size > end - *ptr) return ERROR_INVALID_DATA;
    if (size)
    {
        len = MultiByteToWideChar( CP_UTF8, 0, (const char *)*ptr, size, NULL, 0 );
        if (!(*text = malloc( (len + 1) * sizeof(WCHAR) ))) return ERROR_NOT_ENOUGH_MEMORY;
        MultiByteToWideChar( CP_UTF8, 0, (const char *)*ptr, size, *text, len );
        (*text)[len] = 0;
    }
    *ptr += size;
    return ERROR_SUCCESS;
}

static HKEY settings_root(void)
{
    DWORD per_user = 1, size = sizeof(per_user);

    if (RegGetValueW( HKEY_LOCAL_MACHINE, policy_path, L"ProxySettingsPerUser", RRF_RT_REG_DWORD, NULL, &per_user, &size ))
        return HKEY_CURRENT_USER;
    return per_user ? HKEY_CURRENT_USER : HKEY_LOCAL_MACHINE;
}

static DWORD read_value( HKEY root, const WCHAR *name, BYTE **data, DWORD *size )
{
    DWORD ret;

    *data = NULL;
    *size = 0;
    do
    {
        free( *data );
        *data = NULL;
        if ((ret = RegGetValueW( root, connections_path, name, RRF_RT_REG_BINARY, NULL, NULL, size ))) return ret;
        if (!(*data = malloc( *size + 1 ))) return ERROR_NOT_ENOUGH_MEMORY;
        ret = RegGetValueW( root, connections_path, name, RRF_RT_REG_BINARY, NULL, *data, size );
    } while (ret == ERROR_MORE_DATA);
    if (ret)
    {
        free( *data );
        *data = NULL;
    }
    return ret;
}

static DWORD read_settings( const WCHAR *name, struct stored_settings *settings )
{
    DWORD ret, size, magic;
    const BYTE *ptr, *end;
    BYTE *data;

    memset( settings, 0, sizeof(*settings) );
    if ((ret = read_value( settings_root(), name, &data, &size ))) return ret;
    ptr = data;
    end = data + size;
    if (!(ret = read_dword( &ptr, end, &magic )) && magic != SETTINGS_MAGIC) ret = ERROR_INVALID_DATA;
    if (!ret) ret = read_dword( &ptr, end, &settings->version );
    if (!ret) ret = read_dword( &ptr, end, &settings->flags );
    if (!ret) ret = read_text( &ptr, end, &settings->proxy );
    if (!ret) ret = read_text( &ptr, end, &settings->bypass );
    if (!ret) ret = read_text( &ptr, end, &settings->autoconfig_url );
    if (ret) free_settings( settings );
    free( data );
    return ret;
}

static DWORD read_current_settings( struct stored_settings *settings )
{
    DWORD ret = read_settings( default_connection, settings );

    if (!ret || ret == ERROR_NOT_ENOUGH_MEMORY) return ret;
    settings->flags = WINHTTP_PROXY_TYPE_DIRECT | WINHTTP_PROXY_TYPE_AUTO_DETECT;
    return ERROR_SUCCESS;
}

/* The result of FindProxyForURL: "PROXY a:80; SOCKS b:1080; DIRECT" */
static DWORD parse_script_text( const char *text, WINHTTP_PROXY_RESULT_ENTRY **entries, DWORD *count )
{
    static const struct
    {
        const char *name;
        INTERNET_SCHEME scheme;
    } types[] =
    {
        { "PROXY",  INTERNET_SCHEME_HTTP },
        { "HTTP",   INTERNET_SCHEME_HTTP },
        { "HTTPS",  INTERNET_SCHEME_HTTPS },
        { "SOCKS",  INTERNET_SCHEME_SOCKS },
        { "SOCKS4", INTERNET_SCHEME_SOCKS },
        { "SOCKS5", INTERNET_SCHEME_SOCKS },
    };
    const char *ptr = text;
    WCHAR server[MAX_PATH];
    DWORD ret, i, len;
    size_t size;

    while (*(ptr += strspn( ptr, "; \t\r\n" )))
    {
        size = strcspn( ptr, "; \t\r\n" );
        if (size == 6 && !_strnicmp( ptr, "DIRECT", size ))
        {
            if ((ret = add_proxy_entry( entries, count, INTERNET_SCHEME_HTTP, NULL, 0, FALSE ))) return ret;
            ptr += size;
            continue;
        }
        for (i = 0; i < ARRAY_SIZE(types); i++)
            if (strlen( types[i].name ) == size && !_strnicmp( ptr, types[i].name, size )) break;
        ptr += size;
        ptr += strspn( ptr, " \t" );
        size = strcspn( ptr, "; \t\r\n" );
        if (i < ARRAY_SIZE(types) && size &&
            (len = MultiByteToWideChar( CP_ACP, 0, ptr, size, server, ARRAY_SIZE(server) )))
        {
            ret = add_proxy_entry( entries, count, types[i].scheme, server, len, FALSE );
            if (ret == ERROR_NOT_ENOUGH_MEMORY) return ret;
        }
        ptr += size;
    }
    return *count ? ERROR_SUCCESS : ERROR_WINHTTP_BAD_AUTO_PROXY_SCRIPT;
}

static DWORD resolve_with_script( const WCHAR *script_url, const WCHAR *url, DWORD flags,
                                  WINHTTP_PROXY_RESULT_ENTRY **entries, DWORD *count )
{
    char *text;
    DWORD ret;

    if ((ret = run_proxy_script( script_url, url, flags, &text ))) return ret;
    ret = parse_script_text( text, entries, count );
    GlobalFree( text );
    return ret;
}

static DWORD resolve_with_detection( DWORD detect_flags, const WCHAR *url, DWORD flags,
                                     WINHTTP_PROXY_RESULT_ENTRY **entries, DWORD *count )
{
    WCHAR *script_url;
    DWORD ret;

    if (!WinHttpDetectAutoProxyConfigUrl( detect_flags, &script_url )) return GetLastError();
    ret = resolve_with_script( script_url, url, flags, entries, count );
    GlobalFree( script_url );
    return ret;
}

static DWORD resolve_with_list( const WCHAR *url, const WCHAR *proxy, const WCHAR *bypass,
                                WINHTTP_PROXY_RESULT_ENTRY **entries, DWORD *count )
{
    URL_COMPONENTSW uc = { sizeof(uc) };
    BOOL skip = FALSE;
    WCHAR *host;
    DWORD ret;

    if (proxy)
    {
        uc.dwHostNameLength = ~0u;
        if (!WinHttpCrackUrl( url, 0, 0, &uc )) return GetLastError();
        if (!(host = malloc( (uc.dwHostNameLength + 1) * sizeof(WCHAR) ))) return ERROR_NOT_ENOUGH_MEMORY;
        memcpy( host, uc.lpszHostName, uc.dwHostNameLength * sizeof(WCHAR) );
        host[uc.dwHostNameLength] = 0;
        skip = match_bypass_list( bypass, host );
        free( host );
        if (!skip && (ret = parse_proxy_list( proxy, uc.nScheme == INTERNET_SCHEME_HTTPS, entries, count ))) return ret;
    }
    return *count ? ERROR_SUCCESS : add_proxy_entry( entries, count, INTERNET_SCHEME_HTTP, NULL, 0, skip );
}

static DWORD resolve_with_static( const WCHAR *url, const struct stored_settings *settings,
                                  WINHTTP_PROXY_RESULT_ENTRY **entries, DWORD *count )
{
    WINHTTP_PROXY_INFO info;
    DWORD ret;

    if (settings->flags & WINHTTP_PROXY_TYPE_PROXY && settings->proxy)
        return resolve_with_list( url, settings->proxy, settings->bypass, entries, count );
    if (!WinHttpGetDefaultProxyConfiguration( &info )) return GetLastError();
    ret = resolve_with_list( url, info.lpszProxy, info.lpszProxyBypass, entries, count );
    GlobalFree( info.lpszProxy );
    GlobalFree( info.lpszProxyBypass );
    return ret;
}

DWORD resolve_proxies( const WCHAR *url, const WINHTTP_AUTOPROXY_OPTIONS *options, WINHTTP_PROXY_RESULT_ENTRY **entries,
                       DWORD *count )
{
    DWORD ret = ERROR_WINHTTP_AUTO_PROXY_SERVICE_ERROR, flags = options->dwFlags, error;
    struct stored_settings settings;

    *entries = NULL;
    *count = 0;
    if (flags & WINHTTP_AUTOPROXY_AUTO_DETECT)
        ret = resolve_with_detection( options->dwAutoDetectFlags, url, flags, entries, count );
    if (ret && flags & WINHTTP_AUTOPROXY_CONFIG_URL)
        ret = resolve_with_script( options->lpszAutoConfigUrl, url, flags, entries, count );
    if (ret && flags & (WINHTTP_AUTOPROXY_ALLOW_AUTOCONFIG | WINHTTP_AUTOPROXY_ALLOW_STATIC))
    {
        if ((error = read_current_settings( &settings ))) return error;
        if (flags & WINHTTP_AUTOPROXY_ALLOW_AUTOCONFIG)
        {
            if (settings.flags & WINHTTP_PROXY_TYPE_AUTO_DETECT)
                ret = resolve_with_detection( WINHTTP_AUTO_DETECT_TYPE_DHCP | WINHTTP_AUTO_DETECT_TYPE_DNS_A, url, flags,
                                              entries, count );
            if (ret && settings.flags & WINHTTP_PROXY_TYPE_AUTO_PROXY_URL && settings.autoconfig_url)
                ret = resolve_with_script( settings.autoconfig_url, url, flags, entries, count );
        }
        if (ret && flags & WINHTTP_AUTOPROXY_ALLOW_STATIC) ret = resolve_with_static( url, &settings, entries, count );
        free_settings( &settings );
    }
    if (ret)
    {
        free_proxy_entries( *entries, *count );
        *entries = NULL;
        *count = 0;
    }
    return ret;
}

static void resolver_handle_closing( struct object_header *hdr )
{
    struct resolver *resolver = (struct resolver *)hdr;

    cancel_queue( &resolver->queue );
}

static void resolver_destroy( struct object_header *hdr )
{
    struct resolver *resolver = (struct resolver *)hdr;

    TRACE( "%p\n", resolver );

    stop_queue( &resolver->queue );
    free_proxy_entries( resolver->proxies, resolver->num_proxies );
    free_settings( &resolver->settings );
    release_object( &resolver->session->hdr );
    free( resolver );
}

static const struct object_vtbl resolver_vtbl =
{
    resolver_handle_closing,
    resolver_destroy,
    NULL,
    NULL
};

static DWORD grab_typed( HINTERNET handle, DWORD type, void *object )
{
    struct object_header *hdr = grab_object( handle );

    if (!hdr) return ERROR_INVALID_HANDLE;
    if (hdr->type != type)
    {
        release_object( hdr );
        return ERROR_WINHTTP_INCORRECT_HANDLE_TYPE;
    }
    *(struct object_header **)object = hdr;
    return ERROR_SUCCESS;
}

/***********************************************************************
 *          WinHttpCreateProxyResolver (winhttp.@)
 */
DWORD WINAPI WinHttpCreateProxyResolver( HINTERNET hsession, HINTERNET *hresolver )
{
    struct resolver *resolver;
    struct session *session;
    HINTERNET handle;
    DWORD ret;

    TRACE( "%p, %p\n", hsession, hresolver );

    if (!hresolver) return ERROR_INVALID_PARAMETER;
    if ((ret = grab_typed( hsession, WINHTTP_HANDLE_TYPE_SESSION, &session ))) return ret;
    if (!(session->hdr.flags & WINHTTP_FLAG_ASYNC))
    {
        release_object( &session->hdr );
        return ERROR_WINHTTP_INCORRECT_HANDLE_TYPE;
    }
    if (!(resolver = calloc( 1, sizeof(*resolver) )))
    {
        release_object( &session->hdr );
        return ERROR_NOT_ENOUGH_MEMORY;
    }
    resolver->hdr.type = WINHTTP_HANDLE_TYPE_PROXY_RESOLVER;
    resolver->hdr.vtbl = &resolver_vtbl;
    resolver->hdr.refs = 1;
    resolver->hdr.flags = session->hdr.flags;
    resolver->hdr.callback = session->hdr.callback;
    resolver->hdr.notify_mask = session->hdr.notify_mask;
    resolver->hdr.context = session->hdr.context;
    resolver->session = session;
    InitializeSRWLock( &resolver->lock );
    init_queue( &resolver->queue );

    if ((handle = alloc_handle( &resolver->hdr )))
    {
        *hresolver = handle;
        send_callback( &session->hdr, WINHTTP_CALLBACK_STATUS_HANDLE_CREATED, &handle, sizeof(handle) );
    }
    release_object( &resolver->hdr );
    return handle ? ERROR_SUCCESS : ERROR_NOT_ENOUGH_MEMORY;
}

static void complete_task( struct resolver_task *task, DWORD status, DWORD error )
{
    struct object_header *hdr = task->task_hdr.obj;
    WINHTTP_ASYNC_RESULT result;

    hdr->context = task->context;
    if (error)
    {
        result.dwResult = task->api;
        result.dwError = error;
        send_callback( hdr, WINHTTP_CALLBACK_STATUS_REQUEST_ERROR, &result, sizeof(result) );
    }
    else send_callback( hdr, status, NULL, 0 );
}

static DWORD start_task( struct resolver *resolver, TASK_CALLBACK callback, DWORD api, const WCHAR *text,
                         const WINHTTP_AUTOPROXY_OPTIONS *options, DWORD_PTR context )
{
    size_t text_len = text ? wcslen( text ) + 1 : 0, url_len = 0;
    struct resolver_task *task;
    DWORD ret;

    if (options && options->dwFlags & WINHTTP_AUTOPROXY_CONFIG_URL) url_len = wcslen( options->lpszAutoConfigUrl ) + 1;
    if (!(task = calloc( 1, sizeof(*task) + (text_len + url_len) * sizeof(WCHAR) ))) return ERROR_NOT_ENOUGH_MEMORY;
    task->context = context;
    task->api = api;
    if (options) task->options = *options;
    if (text) task->text = memcpy( task->buffer, text, text_len * sizeof(WCHAR) );
    if (url_len)
        task->options.lpszAutoConfigUrl = memcpy( task->buffer + text_len, options->lpszAutoConfigUrl, url_len * sizeof(WCHAR) );
    if ((ret = queue_task( &resolver->queue, callback, &task->task_hdr, &resolver->hdr )))
    {
        free( task );
        return ret;
    }
    return ERROR_IO_PENDING;
}

static void task_get_proxy( void *ctx, BOOL abort )
{
    struct resolver_task *task = ctx;
    struct resolver *resolver = (struct resolver *)task->task_hdr.obj;
    WINHTTP_PROXY_RESULT_ENTRY *entries, *old;
    DWORD ret, count, old_count;

    if (abort)
    {
        complete_task( task, 0, ERROR_WINHTTP_OPERATION_CANCELLED );
        return;
    }

    ret = resolve_proxies( task->text, &task->options, &entries, &count );
    AcquireSRWLockExclusive( &resolver->lock );
    old = resolver->proxies;
    old_count = resolver->num_proxies;
    resolver->proxies = entries;
    resolver->num_proxies = count;
    resolver->have_proxies = !ret;
    ReleaseSRWLockExclusive( &resolver->lock );
    free_proxy_entries( old, old_count );
    if (task_needs_completion( &task->task_hdr )) complete_task( task, WINHTTP_CALLBACK_STATUS_GETPROXYFORURL_COMPLETE, ret );
}

/***********************************************************************
 *          WinHttpGetProxyForUrlEx2 (winhttp.@)
 */
DWORD WINAPI WinHttpGetProxyForUrlEx2( HINTERNET hresolver, const WCHAR *url, WINHTTP_AUTOPROXY_OPTIONS *options,
                                       DWORD selection_len, BYTE *selection, DWORD_PTR ctx )
{
    static const DWORD sources = WINHTTP_AUTOPROXY_AUTO_DETECT | WINHTTP_AUTOPROXY_CONFIG_URL |
                                 WINHTTP_AUTOPROXY_ALLOW_AUTOCONFIG | WINHTTP_AUTOPROXY_ALLOW_STATIC | WINHTTP_AUTOPROXY_ALLOW_CM;
    URL_COMPONENTSW uc = { sizeof(uc) };
    struct resolver *resolver;
    DWORD ret;

    TRACE( "%p, %s, %p, %lu, %p, %Ix\n", hresolver, debugstr_w(url), options, selection_len, selection, ctx );

    if ((ret = grab_typed( hresolver, WINHTTP_HANDLE_TYPE_PROXY_RESOLVER, &resolver ))) return ret;
    if (!url || !options || !(options->dwFlags & sources) || (selection_len && !selection) ||
        (options->dwFlags & WINHTTP_AUTOPROXY_AUTO_DETECT && !options->dwAutoDetectFlags) ||
        (options->dwFlags & WINHTTP_AUTOPROXY_CONFIG_URL && !options->lpszAutoConfigUrl))
        ret = ERROR_INVALID_PARAMETER;
    else if (!WinHttpCrackUrl( url, 0, 0, &uc )) ret = GetLastError();
    else
    {
        /* TODO: use the interface in the selection context */
        if (selection_len) FIXME( "interface selection is ignored\n" );
        ret = start_task( resolver, task_get_proxy, API_GET_PROXY_FOR_URL, url, options, ctx );
    }
    release_object( &resolver->hdr );
    return ret;
}

/***********************************************************************
 *          WinHttpGetProxyForUrlEx (winhttp.@)
 */
DWORD WINAPI WinHttpGetProxyForUrlEx( HINTERNET hresolver, const WCHAR *url, WINHTTP_AUTOPROXY_OPTIONS *options,
                                      DWORD_PTR ctx )
{
    return WinHttpGetProxyForUrlEx2( hresolver, url, options, 0, NULL, ctx );
}

static DWORD copy_proxies( HINTERNET hresolver, WINHTTP_PROXY_RESULT_ENTRY **entries, DWORD *count )
{
    struct resolver *resolver;
    DWORD ret, i;

    *entries = NULL;
    *count = 0;
    if ((ret = grab_typed( hresolver, WINHTTP_HANDLE_TYPE_PROXY_RESOLVER, &resolver ))) return ret;
    AcquireSRWLockShared( &resolver->lock );
    if (!resolver->have_proxies) ret = ERROR_WINHTTP_INCORRECT_HANDLE_STATE;
    else if (!(*entries = calloc( resolver->num_proxies, sizeof(**entries) ))) ret = ERROR_NOT_ENOUGH_MEMORY;
    for (i = 0; !ret && i < resolver->num_proxies; i++)
    {
        (*entries)[i] = resolver->proxies[i];
        if (!duplicate( resolver->proxies[i].pwszProxy, &(*entries)[i].pwszProxy )) ret = ERROR_NOT_ENOUGH_MEMORY;
        (*count)++;
    }
    ReleaseSRWLockShared( &resolver->lock );
    release_object( &resolver->hdr );
    if (ret)
    {
        free_proxy_entries( *entries, *count );
        *entries = NULL;
        *count = 0;
    }
    return ret;
}

/***********************************************************************
 *          WinHttpGetProxyResult (winhttp.@)
 */
DWORD WINAPI WinHttpGetProxyResult( HINTERNET hresolver, WINHTTP_PROXY_RESULT *result )
{
    TRACE( "%p, %p\n", hresolver, result );

    if (!result) return ERROR_INVALID_PARAMETER;
    return copy_proxies( hresolver, &result->pEntries, &result->cEntries );
}

/***********************************************************************
 *          WinHttpGetProxyResultEx (winhttp.@)
 */
DWORD WINAPI WinHttpGetProxyResultEx( HINTERNET hresolver, WINHTTP_PROXY_RESULT_EX *result )
{
    TRACE( "%p, %p\n", hresolver, result );

    if (!result) return ERROR_INVALID_PARAMETER;
    result->hProxyDetectionHandle = NULL;
    result->dwProxyInterfaceAffinity = 0;
    return copy_proxies( hresolver, &result->pEntries, &result->cEntries );
}

/***********************************************************************
 *          WinHttpFreeProxyResult (winhttp.@)
 */
void WINAPI WinHttpFreeProxyResult( WINHTTP_PROXY_RESULT *result )
{
    TRACE( "%p\n", result );

    if (!result) return;
    free_proxy_entries( result->pEntries, result->cEntries );
    memset( result, 0, sizeof(*result) );
}

/***********************************************************************
 *          WinHttpFreeProxyResultEx (winhttp.@)
 */
void WINAPI WinHttpFreeProxyResultEx( WINHTTP_PROXY_RESULT_EX *result )
{
    TRACE( "%p\n", result );

    if (!result) return;
    free_proxy_entries( result->pEntries, result->cEntries );
    memset( result, 0, sizeof(*result) );
}

/***********************************************************************
 *          WinHttpResetAutoProxy (winhttp.@)
 */
DWORD WINAPI WinHttpResetAutoProxy( HINTERNET hsession, DWORD flags )
{
    struct session *session;
    DWORD ret;

    TRACE( "%p, %#lx\n", hsession, flags );

    if ((ret = grab_typed( hsession, WINHTTP_HANDLE_TYPE_SESSION, &session ))) return ret;
    reset_proxy_script_cache( flags & (WINHTTP_RESET_ALL | WINHTTP_RESET_NOTIFY_NETWORK_CHANGED) &
                              ~WINHTTP_RESET_SCRIPT_CACHE,
                              flags & (WINHTTP_RESET_STATE | WINHTTP_RESET_SCRIPT_CACHE | WINHTTP_RESET_NOTIFY_NETWORK_CHANGED) );
    release_object( &session->hdr );
    return ERROR_SUCCESS;
}

/***********************************************************************
 *          WinHttpGetProxySettingsVersion (winhttp.@)
 */
DWORD WINAPI WinHttpGetProxySettingsVersion( HINTERNET hsession, DWORD *version )
{
    struct stored_settings settings;
    struct session *session;
    DWORD ret;

    TRACE( "%p, %p\n", hsession, version );

    if (!version) return ERROR_INVALID_PARAMETER;
    if ((ret = grab_typed( hsession, WINHTTP_HANDLE_TYPE_SESSION, &session ))) return ret;
    if (!(ret = read_current_settings( &settings )))
    {
        *version = settings.version;
        free_settings( &settings );
    }
    release_object( &session->hdr );
    return ret;
}

/***********************************************************************
 *          WinHttpReadProxySettings (winhttp.@)
 */
DWORD WINAPI WinHttpReadProxySettings( HINTERNET hsession, const WCHAR *connection, BOOL use_defaults,
                                       BOOL set_autodiscover, DWORD *version, BOOL *defaults_returned,
                                       WINHTTP_PROXY_SETTINGS *settings )
{
    struct stored_settings stored;
    struct session *session;
    BOOL defaults = FALSE;
    DWORD ret;

    TRACE( "%p, %s, %d, %d, %p, %p, %p\n", hsession, debugstr_w(connection), use_defaults, set_autodiscover,
           version, defaults_returned, settings );

    if (!version || !defaults_returned || !settings) return ERROR_INVALID_PARAMETER;
    if ((ret = grab_typed( hsession, WINHTTP_HANDLE_TYPE_SESSION, &session ))) return ret;
    release_object( &session->hdr );

    ret = read_settings( connection ? connection : default_connection, &stored );
    if (ret && ret != ERROR_NOT_ENOUGH_MEMORY && use_defaults)
    {
        defaults = TRUE;
        ret = connection ? read_settings( default_connection, &stored ) : ERROR_FILE_NOT_FOUND;
        if (ret && ret != ERROR_NOT_ENOUGH_MEMORY)
        {
            stored.flags = WINHTTP_PROXY_TYPE_DIRECT;
            ret = ERROR_SUCCESS;
        }
        if (set_autodiscover) stored.flags |= WINHTTP_PROXY_TYPE_AUTO_DETECT;
    }
    if (!ret && !duplicate( connection, &stored.connection ))
    {
        free_settings( &stored );
        ret = ERROR_NOT_ENOUGH_MEMORY;
    }
    if (ret) return ret;

    memset( settings, 0, sizeof(*settings) );
    settings->dwStructSize = sizeof(*settings);
    settings->dwFlags = stored.flags;
    settings->dwCurrentSettingsVersion = stored.version;
    settings->pwszConnectionName = stored.connection;
    settings->pwszProxy = stored.proxy;
    settings->pwszProxyBypass = stored.bypass;
    settings->pwszAutoconfigUrl = stored.autoconfig_url;
    *version = stored.version;
    *defaults_returned = defaults;
    return ERROR_SUCCESS;
}

/***********************************************************************
 *          WinHttpFreeProxySettings (winhttp.@)
 */
void WINAPI WinHttpFreeProxySettings( WINHTTP_PROXY_SETTINGS *settings )
{
    TRACE( "%p\n", settings );

    if (!settings) return;
    free( settings->pwszConnectionName );
    free( settings->pwszProxy );
    free( settings->pwszProxyBypass );
    free( settings->pwszAutoconfigUrl );
    memset( settings, 0, sizeof(*settings) );
}

/***********************************************************************
 *          WinHttpSetProxySettingsPerUser (winhttp.@)
 */
DWORD WINAPI WinHttpSetProxySettingsPerUser( BOOL per_user )
{
    DWORD ret, value = !!per_user;
    HKEY key;

    TRACE( "%d\n", per_user );

    if ((ret = RegCreateKeyExW( HKEY_LOCAL_MACHINE, policy_path, 0, NULL, 0, KEY_SET_VALUE, NULL, &key, NULL ))) return ret;
    ret = RegSetValueExW( key, L"ProxySettingsPerUser", 0, REG_DWORD, (const BYTE *)&value, sizeof(value) );
    RegCloseKey( key );
    return ret;
}

static void task_get_settings( void *ctx, BOOL abort )
{
    struct resolver_task *task = ctx;
    struct resolver *resolver = (struct resolver *)task->task_hdr.obj;
    struct stored_settings settings, old;
    DWORD ret = ERROR_FILE_NOT_FOUND;

    if (abort)
    {
        complete_task( task, 0, ERROR_WINHTTP_OPERATION_CANCELLED );
        return;
    }

    if (task->text) ret = read_settings( task->text, &settings );
    if (ret && ret != ERROR_NOT_ENOUGH_MEMORY) ret = read_current_settings( &settings );
    if (!ret && !duplicate( task->text, &settings.connection ))
    {
        free_settings( &settings );
        ret = ERROR_NOT_ENOUGH_MEMORY;
    }
    AcquireSRWLockExclusive( &resolver->lock );
    old = resolver->settings;
    resolver->settings = settings;
    resolver->have_settings = !ret;
    ReleaseSRWLockExclusive( &resolver->lock );
    free_settings( &old );
    if (task_needs_completion( &task->task_hdr )) complete_task( task, WINHTTP_CALLBACK_STATUS_GETPROXYSETTINGS_COMPLETE, ret );
}

static BOOL is_settings_type( WINHTTP_PROXY_SETTINGS_TYPE type )
{
    return type == WinHttpProxySettingsTypeWsl || type == WinHttpProxySettingsTypeWsa || type == WinHttpProxySettingsTypeXBox;
}

/***********************************************************************
 *          WinHttpGetProxySettingsEx (winhttp.@)
 */
DWORD WINAPI WinHttpGetProxySettingsEx( HINTERNET hresolver, WINHTTP_PROXY_SETTINGS_TYPE type,
                                        WINHTTP_PROXY_SETTINGS_PARAM *param, DWORD_PTR ctx )
{
    struct resolver *resolver;
    DWORD ret;

    TRACE( "%p, %d, %p, %Ix\n", hresolver, type, param, ctx );

    if ((ret = grab_typed( hresolver, WINHTTP_HANDLE_TYPE_PROXY_RESOLVER, &resolver ))) return ret;
    if (!is_settings_type( type )) ret = ERROR_INVALID_PARAMETER;
    else ret = start_task( resolver, task_get_settings, API_GET_PROXY_SETTINGS, param ? param->pcwszConnectionName : NULL,
                           NULL, ctx );
    release_object( &resolver->hdr );
    return ret;
}

static DWORD first_proxy_url( const WCHAR *list, BOOL secure, const WCHAR **url )
{
    WINHTTP_PROXY_RESULT_ENTRY *entries = NULL;
    DWORD ret, count = 0;
    WCHAR *text;
    size_t len;

    if (!(ret = parse_proxy_list( list, secure, &entries, &count )) && count)
    {
        len = wcslen( entries->pwszProxy ) + ARRAY_SIZE(L"https://:65535");
        if ((text = malloc( len * sizeof(WCHAR) )))
        {
            swprintf( text, len, L"%s://%s:%u", entries->ProxyScheme == INTERNET_SCHEME_HTTPS ? L"https" : L"http",
                      entries->pwszProxy, entries->ProxyPort );
            *url = text;
        }
        else ret = ERROR_NOT_ENOUGH_MEMORY;
    }
    free_proxy_entries( entries, count );
    return ret;
}

/* The array and its strings are one block */
static DWORD split_bypass_list( const WCHAR *list, const WCHAR ***array, DWORD *count )
{
    static const WCHAR separators[] = L"; \t\r\n";
    const WCHAR *ptr;
    DWORD num = 0;
    WCHAR *text;

    for (ptr = list; *(ptr += wcsspn( ptr, separators )); ptr += wcscspn( ptr, separators )) num++;
    if (!num) return ERROR_SUCCESS;
    if (!(*array = malloc( num * sizeof(**array) + (wcslen( list ) + 1) * sizeof(WCHAR) ))) return ERROR_NOT_ENOUGH_MEMORY;
    text = wcscpy( (WCHAR *)(*array + num), list );
    while (*(text += wcsspn( text, separators )))
    {
        (*array)[(*count)++] = text;
        text += wcscspn( text, separators );
        if (*text) *text++ = 0;
    }
    return ERROR_SUCCESS;
}

/***********************************************************************
 *          WinHttpFreeProxySettingsEx (winhttp.@)
 */
DWORD WINAPI WinHttpFreeProxySettingsEx( WINHTTP_PROXY_SETTINGS_TYPE type, void *result )
{
    WINHTTP_PROXY_SETTINGS_EX *settings = result;

    TRACE( "%d, %p\n", type, result );

    if (!is_settings_type( type ) || !settings) return ERROR_INVALID_PARAMETER;
    free( (void *)settings->pcwszAutoconfigUrl );
    free( (void *)settings->pcwszProxy );
    free( (void *)settings->pcwszSecureProxy );
    free( settings->rgpcwszProxyBypasses );
    free( (void *)settings->pcwszConnectionName );
    memset( settings, 0, sizeof(*settings) );
    return ERROR_SUCCESS;
}

/***********************************************************************
 *          WinHttpGetProxySettingsResultEx (winhttp.@)
 */
DWORD WINAPI WinHttpGetProxySettingsResultEx( HINTERNET hresolver, void *result )
{
    WINHTTP_PROXY_SETTINGS_EX *settings = result;
    struct resolver *resolver;
    WCHAR *text;
    DWORD ret;

    TRACE( "%p, %p\n", hresolver, result );

    if (!settings) return ERROR_INVALID_PARAMETER;
    if ((ret = grab_typed( hresolver, WINHTTP_HANDLE_TYPE_PROXY_RESOLVER, &resolver ))) return ret;
    memset( settings, 0, sizeof(*settings) );
    AcquireSRWLockShared( &resolver->lock );
    if (resolver->have_settings)
    {
        const struct stored_settings *stored = &resolver->settings;

        settings->ullGenerationId = stored->version;
        settings->ullFlags = stored->flags;
        if (!duplicate( stored->autoconfig_url, &text )) ret = ERROR_NOT_ENOUGH_MEMORY;
        settings->pcwszAutoconfigUrl = text;
        if (!duplicate( stored->connection, &text )) ret = ERROR_NOT_ENOUGH_MEMORY;
        settings->pcwszConnectionName = text;
        if (!ret && stored->proxy) ret = first_proxy_url( stored->proxy, FALSE, &settings->pcwszProxy );
        if (!ret && stored->proxy) ret = first_proxy_url( stored->proxy, TRUE, &settings->pcwszSecureProxy );
        if (!ret && stored->bypass)
            ret = split_bypass_list( stored->bypass, &settings->rgpcwszProxyBypasses, &settings->cProxyBypasses );
    }
    else ret = ERROR_WINHTTP_INCORRECT_HANDLE_STATE;
    ReleaseSRWLockShared( &resolver->lock );
    release_object( &resolver->hdr );
    if (ret) WinHttpFreeProxySettingsEx( WinHttpProxySettingsTypeWsl, settings );
    return ret;
}

struct watched_value
{
    HKEY root;
    const WCHAR *name;
    BYTE *data;
    DWORD size;
};

struct watch
{
    HKEY user;
    HKEY machine;
    HANDLE event;
};

struct registration
{
    ULONGLONG flags;
    WINHTTP_PROXY_CHANGE_CALLBACK callback;
    void *context;
    struct watch watch;
    TP_WAIT *wait;
    DWORD callback_thread;
    LONG closed;
    BOOL free_after_callback;
    struct watched_value values[3];
};

static void stop_watch( struct watch *watch )
{
    if (watch->user) RegCloseKey( watch->user );
    if (watch->machine) RegCloseKey( watch->machine );
    if (watch->event) CloseHandle( watch->event );
    memset( watch, 0, sizeof(*watch) );
}

static DWORD watch_key( HKEY key, HANDLE event )
{
    return RegNotifyChangeKeyValue( key, FALSE, REG_NOTIFY_CHANGE_NAME | REG_NOTIFY_CHANGE_LAST_SET |
                                    REG_NOTIFY_THREAD_AGNOSTIC, event, TRUE );
}

static DWORD start_watch( struct watch *watch )
{
    DWORD ret;

    memset( watch, 0, sizeof(*watch) );
    if (!(watch->event = CreateEventW( NULL, FALSE, FALSE, NULL ))) return GetLastError();
    ret = RegCreateKeyExW( HKEY_CURRENT_USER, connections_path, 0, NULL, 0, KEY_NOTIFY, NULL, &watch->user, NULL );
    if (ret) watch->user = NULL;
    else ret = watch_key( watch->user, watch->event );
    if (RegOpenKeyExW( HKEY_LOCAL_MACHINE, connections_path, 0, KEY_NOTIFY, &watch->machine )) watch->machine = NULL;
    else if (!ret) ret = watch_key( watch->machine, watch->event );
    if (ret) stop_watch( watch );
    return ret;
}

static void free_registration( struct registration *reg )
{
    DWORD i;

    if (reg->wait) CloseThreadpoolWait( reg->wait );
    for (i = 0; i < ARRAY_SIZE(reg->values); i++) free( reg->values[i].data );
    stop_watch( &reg->watch );
    free( reg );
}

static BOOL update_values( struct registration *reg )
{
    BOOL changed = FALSE;
    BYTE *data;
    DWORD i, size;

    for (i = 0; i < ARRAY_SIZE(reg->values); i++)
    {
        struct watched_value *value = &reg->values[i];

        if (read_value( value->root, value->name, &data, &size )) size = 0;
        if (size != value->size || (size && memcmp( data, value->data, size ))) changed = TRUE;
        free( value->data );
        value->data = data;
        value->size = size;
    }
    return changed;
}

static void CALLBACK settings_changed( TP_CALLBACK_INSTANCE *instance, void *ctx, TP_WAIT *wait, TP_WAIT_RESULT result )
{
    struct registration *reg = ctx;
    struct watch next;
    DWORD ret;

    if (reg->closed) return;
    /* A new key handle for each round: a second request on the old one would stay queued beside the first */
    if ((ret = start_watch( &next ))) WARN( "cannot watch the proxy settings, error %lu\n", ret );
    stop_watch( &reg->watch );
    reg->watch = next;
    if (update_values( reg ))
    {
        reg->callback_thread = GetCurrentThreadId();
        reg->callback( reg->flags, reg->context );
        reg->callback_thread = 0;
        if (reg->free_after_callback)
        {
            free_registration( reg );
            return;
        }
    }
    if (!reg->closed && reg->watch.event) SetThreadpoolWait( wait, reg->watch.event, NULL );
}

/***********************************************************************
 *          WinHttpRegisterProxyChangeNotification (winhttp.@)
 */
DWORD WINAPI WinHttpRegisterProxyChangeNotification( ULONGLONG flags, WINHTTP_PROXY_CHANGE_CALLBACK callback, void *context,
                                                     WINHTTP_PROXY_CHANGE_REGISTRATION_HANDLE *handle )
{
    static const struct watched_value watched[] =
    {
        { HKEY_CURRENT_USER,  default_connection },
        { HKEY_LOCAL_MACHINE, default_connection },
        { HKEY_LOCAL_MACHINE, L"WinHttpSettings" },
    };
    struct registration *reg;
    DWORD ret;

    TRACE( "%s, %p, %p, %p\n", wine_dbgstr_longlong(flags), callback, context, handle );

    if (!callback || !handle) return ERROR_INVALID_PARAMETER;
    *handle = NULL;
    if (!(reg = calloc( 1, sizeof(*reg) ))) return ERROR_NOT_ENOUGH_MEMORY;
    reg->flags = flags;
    reg->callback = callback;
    reg->context = context;
    memcpy( reg->values, watched, sizeof(watched) );
    if (!(reg->wait = CreateThreadpoolWait( settings_changed, reg, NULL ))) ret = GetLastError();
    else ret = start_watch( &reg->watch );
    if (ret)
    {
        free_registration( reg );
        return ret;
    }
    update_values( reg );
    *handle = reg;
    SetThreadpoolWait( reg->wait, reg->watch.event, NULL );
    return ERROR_SUCCESS;
}

/***********************************************************************
 *          WinHttpUnregisterProxyChangeNotification (winhttp.@)
 */
DWORD WINAPI WinHttpUnregisterProxyChangeNotification( WINHTTP_PROXY_CHANGE_REGISTRATION_HANDLE handle )
{
    struct registration *reg = handle;
    int i;

    TRACE( "%p\n", handle );

    if (!reg) return ERROR_INVALID_PARAMETER;
    InterlockedExchange( &reg->closed, TRUE );
    if (reg->callback_thread == GetCurrentThreadId())
    {
        reg->free_after_callback = TRUE;
        return ERROR_SUCCESS;
    }
    /* A callback that was already running can set the wait once more */
    for (i = 0; i < 2; i++)
    {
        SetThreadpoolWait( reg->wait, NULL, NULL );
        WaitForThreadpoolWaitCallbacks( reg->wait, TRUE );
    }
    free_registration( reg );
    return ERROR_SUCCESS;
}
