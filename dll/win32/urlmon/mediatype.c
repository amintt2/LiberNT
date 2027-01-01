/*
 * PROJECT:     LiberNT urlmon
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Media type registration, class lookup and multibyte URIs
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "urlmon_main.h"
#include "winreg.h"
#include "shlwapi.h"
#include "wine/debug.h"

WINE_DEFAULT_DEBUG_CHANNEL(urlmon);

static const GUID IID_MediaTypeMap =
    {0x5b1f0c5e, 0x3a92, 0x4d0b, {0x9c, 0x41, 0x7e, 0x60, 0x2f, 0x1d, 0x88, 0x3a}};

static WCHAR media_type_mapW[] = L"_LiberNT_MediaTypeMap_";

typedef struct
{
    WCHAR *type;
    CLSID clsid;
} MediaTypeEntry;

typedef struct
{
    IUnknown IUnknown_iface;
    LONG ref;
    SRWLOCK lock;
    MediaTypeEntry *entries;
    UINT count;
} MediaTypeMap;

static inline MediaTypeMap *map_from_IUnknown(IUnknown *iface)
{
    return CONTAINING_RECORD(iface, MediaTypeMap, IUnknown_iface);
}

static HRESULT WINAPI MediaTypeMap_QueryInterface(IUnknown *iface, REFIID riid, void **ppv)
{
    if(IsEqualGUID(&IID_IUnknown, riid) || IsEqualGUID(&IID_MediaTypeMap, riid)) {
        IUnknown_AddRef(iface);
        *ppv = iface;
        return S_OK;
    }

    *ppv = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI MediaTypeMap_AddRef(IUnknown *iface)
{
    return InterlockedIncrement(&map_from_IUnknown(iface)->ref);
}

static ULONG WINAPI MediaTypeMap_Release(IUnknown *iface)
{
    MediaTypeMap *This = map_from_IUnknown(iface);
    LONG ref = InterlockedDecrement(&This->ref);
    UINT i;

    if(!ref) {
        for(i = 0; i < This->count; i++)
            free(This->entries[i].type);
        free(This->entries);
        free(This);
        URLMON_UnlockModule();
    }

    return ref;
}

static const IUnknownVtbl MediaTypeMapVtbl = {
    MediaTypeMap_QueryInterface,
    MediaTypeMap_AddRef,
    MediaTypeMap_Release
};

static MediaTypeMap *get_media_type_map(IBindCtx *bctx)
{
    IUnknown *unk, *map;
    HRESULT hres;

    if(!bctx || FAILED(IBindCtx_GetObjectParam(bctx, media_type_mapW, &unk)))
        return NULL;

    hres = IUnknown_QueryInterface(unk, &IID_MediaTypeMap, (void**)&map);
    IUnknown_Release(unk);
    return SUCCEEDED(hres) ? map_from_IUnknown(map) : NULL;
}

static HRESULT create_media_type_map(IBindCtx *bctx, MediaTypeMap **ret)
{
    MediaTypeMap *map;
    HRESULT hres;

    map = calloc(1, sizeof(*map));
    if(!map)
        return E_OUTOFMEMORY;

    map->IUnknown_iface.lpVtbl = &MediaTypeMapVtbl;
    map->ref = 1;
    InitializeSRWLock(&map->lock);
    URLMON_LockModule();

    hres = IBindCtx_RegisterObjectParam(bctx, media_type_mapW, &map->IUnknown_iface);
    if(FAILED(hres)) {
        IUnknown_Release(&map->IUnknown_iface);
        return hres;
    }

    *ret = map;
    return S_OK;
}

static MediaTypeEntry *find_media_type_entry(MediaTypeMap *map, const WCHAR *type)
{
    UINT i;

    for(i = 0; i < map->count; i++) {
        if(CompareStringOrdinal(map->entries[i].type, -1, type, -1, TRUE) == CSTR_EQUAL)
            return map->entries + i;
    }

    return NULL;
}

HRESULT find_bctx_media_class(IBindCtx *bctx, const WCHAR *type, CLSID *clsid)
{
    MediaTypeEntry *entry;
    MediaTypeMap *map;

    map = get_media_type_map(bctx);
    if(!map)
        return E_FAIL;

    AcquireSRWLockShared(&map->lock);
    entry = find_media_type_entry(map, type);
    if(entry)
        *clsid = entry->clsid;
    ReleaseSRWLockShared(&map->lock);

    IUnknown_Release(&map->IUnknown_iface);
    return entry ? S_OK : E_FAIL;
}

/***********************************************************************
 *           RegisterMediaTypes (URLMON.@)
 */
HRESULT WINAPI RegisterMediaTypes(UINT types, const LPCSTR *type_names, CLIPFORMAT *formats)
{
    UINT i, format;

    TRACE("(%u %p %p)\n", types, type_names, formats);

    if(!types || !type_names || !formats)
        return E_INVALIDARG;

    for(i = 0; i < types; i++) {
        if(!type_names[i])
            return E_INVALIDARG;
    }

    for(i = 0; i < types; i++) {
        format = RegisterClipboardFormatA(type_names[i]);
        if(!format)
            return HRESULT_FROM_WIN32(GetLastError());
        formats[i] = format;
    }

    return S_OK;
}

/***********************************************************************
 *           FindMediaType (URLMON.@)
 */
HRESULT WINAPI FindMediaType(LPCSTR type, CLIPFORMAT *format)
{
    TRACE("(%s %p)\n", debugstr_a(type), format);

    return RegisterMediaTypes(1, &type, format);
}

/***********************************************************************
 *           RegisterMediaTypeClass (URLMON.@)
 */
HRESULT WINAPI RegisterMediaTypeClass(LPBC bctx, UINT types, const LPCSTR *type_names,
        CLSID *clsids, DWORD reserved)
{
    MediaTypeEntry *entries, *entry;
    MediaTypeMap *map;
    HRESULT hres = S_OK;
    WCHAR *type;
    UINT i;

    TRACE("(%p %u %p %p %lx)\n", bctx, types, type_names, clsids, reserved);

    if(!bctx || !types || !type_names || !clsids || reserved)
        return E_INVALIDARG;

    for(i = 0; i < types; i++) {
        if(!type_names[i])
            return E_INVALIDARG;
    }

    map = get_media_type_map(bctx);
    if(!map) {
        hres = create_media_type_map(bctx, &map);
        if(FAILED(hres))
            return hres;
    }

    AcquireSRWLockExclusive(&map->lock);

    for(i = 0; i < types; i++) {
        type = strdupAtoW(type_names[i]);
        if(!type) {
            hres = E_OUTOFMEMORY;
            break;
        }

        entry = find_media_type_entry(map, type);
        if(entry) {
            free(type);
            entry->clsid = clsids[i];
            continue;
        }

        entries = realloc(map->entries, (map->count + 1) * sizeof(*entries));
        if(!entries) {
            free(type);
            hres = E_OUTOFMEMORY;
            break;
        }

        map->entries = entries;
        entries[map->count].type = type;
        entries[map->count].clsid = clsids[i];
        map->count++;
    }

    ReleaseSRWLockExclusive(&map->lock);
    IUnknown_Release(&map->IUnknown_iface);
    return hres;
}

/***********************************************************************
 *           FindMediaTypeClass (URLMON.@)
 */
HRESULT WINAPI FindMediaTypeClass(LPBC bctx, LPCSTR type, CLSID *clsid, DWORD reserved)
{
    WCHAR *typeW;
    HRESULT hres;

    TRACE("(%p %s %p %lx)\n", bctx, debugstr_a(type), clsid, reserved);

    if(!bctx || !type || !clsid || reserved)
        return E_INVALIDARG;

    *clsid = CLSID_NULL;

    typeW = strdupAtoW(type);
    if(!typeW)
        return E_OUTOFMEMORY;

    hres = find_bctx_media_class(bctx, typeW, clsid);
    free(typeW);
    return hres;
}

static HRESULT get_media_class(IBindCtx *bctx, const WCHAR *type, CLSID *clsid)
{
    static const WCHAR prefix[] = L"MIME\\Database\\Content Type\\";
    WCHAR value[40], *key;
    DWORD size = sizeof(value);
    LSTATUS res;

    if(SUCCEEDED(find_bctx_media_class(bctx, type, clsid)))
        return S_OK;

    key = malloc(sizeof(prefix) + lstrlenW(type) * sizeof(WCHAR));
    if(!key)
        return E_OUTOFMEMORY;

    lstrcpyW(key, prefix);
    lstrcatW(key, type);
    res = RegGetValueW(HKEY_CLASSES_ROOT, key, L"CLSID", RRF_RT_REG_SZ, NULL, value, &size);
    free(key);

    return res == ERROR_SUCCESS ? CLSIDFromString(value, clsid) : REGDB_E_CLASSNOTREG;
}

static HRESULT get_extension_class(const WCHAR *filename, CLSID *clsid)
{
    const WCHAR *ext = PathFindExtensionW(filename);
    WCHAR progid[256];
    DWORD size = sizeof(progid);

    if(!*ext || RegGetValueW(HKEY_CLASSES_ROOT, ext, NULL, RRF_RT_REG_SZ, NULL, progid, &size) != ERROR_SUCCESS)
        return REGDB_E_CLASSNOTREG;

    return CLSIDFromProgID(progid, clsid);
}

/***********************************************************************
 *           GetClassFileOrMime (URLMON.@)
 */
HRESULT WINAPI GetClassFileOrMime(LPBC bctx, LPCWSTR filename, LPVOID buffer, DWORD size,
        LPCWSTR mime, DWORD reserved, CLSID *clsid)
{
    WCHAR *found_mime;
    HRESULT hres;

    TRACE("(%p, %s, %p, %ld, %s, 0x%08lx, %p)\n", bctx, debugstr_w(filename), buffer, size,
            debugstr_w(mime), reserved, clsid);

    if(!clsid || reserved || (!filename && !buffer && !mime))
        return E_INVALIDARG;

    *clsid = CLSID_NULL;

    if(mime) {
        hres = get_media_class(bctx, mime, clsid);
        if(SUCCEEDED(hres) || hres == E_OUTOFMEMORY)
            return hres;
    }

    if((filename || (buffer && size)) &&
       SUCCEEDED(FindMimeFromData(bctx, filename, size ? buffer : NULL, size, mime, 0, &found_mime, 0))) {
        hres = get_media_class(bctx, found_mime, clsid);
        CoTaskMemFree(found_mime);
        if(SUCCEEDED(hres) || hres == E_OUTOFMEMORY)
            return hres;
    }

    hres = filename ? get_extension_class(filename, clsid) : REGDB_E_CLASSNOTREG;
    if(FAILED(hres)) {
        *clsid = CLSID_NULL;
        hres = REGDB_E_CLASSNOTREG;
    }
    return hres;
}

/***********************************************************************
 *           GetClassURL (URLMON.@)
 */
HRESULT WINAPI GetClassURL(LPCWSTR url, CLSID *clsid)
{
    TRACE("(%s %p)\n", debugstr_w(url), clsid);

    return E_NOTIMPL;
}

/***********************************************************************
 *           CoInternetGetProtocolFlags (URLMON.@)
 */
HRESULT WINAPI CoInternetGetProtocolFlags(LPCWSTR url, DWORD *flags, DWORD reserved)
{
    TRACE("(%s %p %lx)\n", debugstr_w(url), flags, reserved);

    return E_NOTIMPL;
}

/***********************************************************************
 *           IsValidURL (URLMON.@)
 */
HRESULT WINAPI IsValidURL(LPBC bctx, LPCWSTR url, DWORD reserved)
{
    HRESULT hres;
    IUri *uri;

    TRACE("(%p, %s, %ld)\n", bctx, debugstr_w(url), reserved);

    if(reserved || !url)
        return E_INVALIDARG;

    hres = CreateUri(url, 0, 0, &uri);
    if(FAILED(hres))
        return hres == E_OUTOFMEMORY ? hres : S_FALSE;

    IUri_Release(uri);
    return S_OK;
}

static HRESULT append_component(WCHAR *dst, int dst_size, int *dst_len, const char *src, int len, UINT cp)
{
    int ret;

    if(!len)
        return S_OK;
    /* With no room left MultiByteToWideChar would only return the length */
    if(*dst_len >= dst_size)
        return E_INVALIDARG;

    ret = MultiByteToWideChar(cp, 0, src, len, dst + *dst_len, dst_size - *dst_len);
    if(!ret)
        return E_INVALIDARG;

    *dst_len += ret;
    return S_OK;
}

static int hex_value(char c)
{
    if(c >= '0' && c <= '9')
        return c - '0';
    if(c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if(c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

static HRESULT decode_host(const char *src, int len, char *dst, int *dst_len)
{
    int i, high, low;
    char c;

    *dst_len = 0;
    for(i = 0; i < len; i++) {
        c = src[i];
        if(c == '%') {
            if(i + 2 >= len || (high = hex_value(src[i + 1])) < 0 || (low = hex_value(src[i + 2])) < 0)
                return INET_E_INVALID_URL;
            c = (char)(high << 4 | low);
            if((unsigned char)c <= ' ' || strchr("/\\?#@:%[]", c))
                return INET_E_SECURITY_PROBLEM;
            i += 2;
        }
        dst[(*dst_len)++] = c;
    }

    return S_OK;
}

static BOOL has_one_flag(DWORD flags)
{
    return !(flags & (flags - 1));
}

/***********************************************************************
 *           CreateUriFromMultiByteString (URLMON.@)
 */
HRESULT WINAPI CreateUriFromMultiByteString(LPCSTR input, DWORD encoding, DWORD codepage,
        DWORD create_flags, DWORD_PTR reserved, IUri **ret)
{
    const DWORD path_mask = Uri_ENCODING_USER_INFO_AND_PATH_IS_PERCENT_ENCODED_UTF8 |
                            Uri_ENCODING_USER_INFO_AND_PATH_IS_CP;
    const DWORD host_mask = Uri_ENCODING_HOST_IS_IDN | Uri_ENCODING_HOST_IS_PERCENT_ENCODED_UTF8 |
                            Uri_ENCODING_HOST_IS_PERCENT_ENCODED_CP;
    const DWORD query_mask = Uri_ENCODING_QUERY_AND_FRAGMENT_IS_PERCENT_ENCODED_UTF8 |
                             Uri_ENCODING_QUERY_AND_FRAGMENT_IS_CP;
    const char *authority, *host, *host_end, *path, *query, *end, *p;
    UINT path_cp, host_cp, query_cp;
    int uri_len = 0, uri_size, decoded_len;
    char *decoded = NULL;
    WCHAR *uri = NULL;
    size_t input_len;
    HRESULT hres;

    TRACE("(%s %lx %lu %lx %Ix %p)\n", debugstr_a(input), encoding, codepage, create_flags, reserved, ret);

    if(!ret)
        return E_INVALIDARG;
    *ret = NULL;

    if(!input || reserved || (encoding & ~(path_mask | host_mask | query_mask)) ||
       !has_one_flag(encoding & path_mask) || !has_one_flag(encoding & host_mask) ||
       !has_one_flag(encoding & query_mask))
        return E_INVALIDARG;

    path_cp = encoding & Uri_ENCODING_USER_INFO_AND_PATH_IS_CP ? codepage : CP_UTF8;
    host_cp = encoding & Uri_ENCODING_HOST_IS_PERCENT_ENCODED_CP ? codepage : CP_UTF8;
    query_cp = encoding & Uri_ENCODING_QUERY_AND_FRAGMENT_IS_CP ? codepage : CP_UTF8;

    input_len = strlen(input);
    if(input_len > INTERNET_MAX_URL_LENGTH * 16)
        return E_INVALIDARG;

    end = input + input_len;
    query = input + strcspn(input, "?#");
    authority = memchr(input, ':', query - input);
    authority = authority && query - authority >= 3 && authority[1] == '/' && authority[2] == '/' ? authority + 3 : NULL;

    if(authority) {
        for(path = authority; path < query && *path != '/' && *path != '\\'; path++);
        for(host = path; host > authority && host[-1] != '@'; host--);
        for(host_end = path, p = host; p < path; p++) {
            if(*p == ']')
                host_end = path;
            else if(*p == ':')
                host_end = p;
        }
    }else {
        host = host_end = path = input;
    }

    uri_size = input_len + 1;
    uri = malloc(uri_size * sizeof(WCHAR));
    decoded = malloc(input_len + 1);
    if(!uri || !decoded) {
        hres = E_OUTOFMEMORY;
        goto done;
    }

    hres = append_component(uri, uri_size, &uri_len, input, host - input, path_cp);
    if(FAILED(hres))
        goto done;

    if(encoding & (Uri_ENCODING_HOST_IS_PERCENT_ENCODED_UTF8 | Uri_ENCODING_HOST_IS_PERCENT_ENCODED_CP)) {
        hres = decode_host(host, host_end - host, decoded, &decoded_len);
        if(SUCCEEDED(hres))
            hres = append_component(uri, uri_size, &uri_len, decoded, decoded_len, host_cp);
    }else {
        hres = append_component(uri, uri_size, &uri_len, host, host_end - host, host_cp);
    }

    if(SUCCEEDED(hres))
        hres = append_component(uri, uri_size, &uri_len, host_end, path - host_end, CP_UTF8);
    if(SUCCEEDED(hres))
        hres = append_component(uri, uri_size, &uri_len, path, query - path, path_cp);
    if(SUCCEEDED(hres))
        hres = append_component(uri, uri_size, &uri_len, query, end - query, query_cp);
    if(FAILED(hres))
        goto done;

    uri[uri_len] = 0;
    hres = CreateUri(uri, create_flags, 0, ret);

done:
    free(uri);
    free(decoded);
    return hres;
}
