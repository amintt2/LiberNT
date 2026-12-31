/*
 * PROJECT:     LiberNT urlmon
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     ActiveX compatibility, installed features and container access
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "urlmon_main.h"
#include "winreg.h"
#include "aclapi.h"
#include "docobj.h"
#include "wine/debug.h"

WINE_DEFAULT_DEBUG_CHANNEL(urlmon);

#define COMPAT_FLAG_KILLBIT 0x00000400

#define ACTIVE_SETUP_KEY L"Software\\Microsoft\\Active Setup\\"

static DWORD get_dword_value(HKEY key, const WCHAR *name)
{
    DWORD value, size = sizeof(value);

    if(RegGetValueW(key, NULL, name, RRF_RT_REG_DWORD, NULL, &value, &size) != ERROR_SUCCESS)
        return 0;
    return value;
}

/***********************************************************************
 *           CompatFlagsFromClsid (URLMON.@)
 */
HRESULT WINAPI CompatFlagsFromClsid(CLSID *clsid, DWORD *compat_flags, DWORD *misc_flags)
{
    static const WCHAR prefix[] = L"Software\\Microsoft\\Internet Explorer\\ActiveX Compatibility\\";
    WCHAR path[ARRAY_SIZE(prefix) + 39];
    HKEY key;

    TRACE("(%s %p %p)\n", debugstr_guid(clsid), compat_flags, misc_flags);

    if(!clsid || !compat_flags || !misc_flags)
        return E_INVALIDARG;

    *compat_flags = *misc_flags = 0;

    lstrcpyW(path, prefix);
    StringFromGUID2(clsid, path + ARRAY_SIZE(prefix) - 1, 39);
    if(RegOpenKeyExW(HKEY_LOCAL_MACHINE, path, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS)
        return S_FALSE;

    *compat_flags = get_dword_value(key, L"Compatibility Flags");
    *misc_flags = get_dword_value(key, L"MiscStatus Flags");
    RegCloseKey(key);
    return S_OK;
}

static HRESULT find_feature(const uCLSSPEC *spec, WCHAR feature[39])
{
    const WCHAR *key = ACTIVE_SETUP_KEY L"ClsidFeature", *name;
    WCHAR guid[39], value[128], *end;
    CLSID clsid;
    DWORD size = sizeof(value);

    switch(spec->tyspec) {
    case TYSPEC_CLSID:
        StringFromGUID2(&spec->tagged_union.clsid, guid, ARRAY_SIZE(guid));
        name = guid;
        break;
    case TYSPEC_PROGID:
        if(!spec->tagged_union.pProgId)
            return E_INVALIDARG;
        if(FAILED(CLSIDFromProgID(spec->tagged_union.pProgId, &clsid)))
            return S_FALSE;
        StringFromGUID2(&clsid, guid, ARRAY_SIZE(guid));
        name = guid;
        break;
    case TYSPEC_MIMETYPE:
        if(!spec->tagged_union.pMimeType)
            return E_INVALIDARG;
        key = ACTIVE_SETUP_KEY L"MimeFeature";
        name = spec->tagged_union.pMimeType;
        break;
    case TYSPEC_FILEEXT:
    case TYSPEC_FILENAME:
    case TYSPEC_PACKAGENAME:
    case TYSPEC_OBJECTID:
        return S_FALSE;
    default:
        return E_INVALIDARG;
    }

    if(!*name || RegGetValueW(HKEY_LOCAL_MACHINE, key, name, RRF_RT_REG_SZ, NULL, value, &size) != ERROR_SUCCESS)
        return S_FALSE;

    end = wcschr(value, '!');
    if(end)
        *end = 0;
    if(lstrlenW(value) != 38)
        return S_FALSE;

    lstrcpyW(feature, value);
    return S_OK;
}

/***********************************************************************
 *           GetComponentIDFromCLSSPEC (URLMON.@)
 */
HRESULT WINAPI GetComponentIDFromCLSSPEC(uCLSSPEC *spec, LPSTR *component)
{
    WCHAR feature[39], value[128];
    DWORD size = sizeof(value);
    HRESULT hres;
    int len;

    TRACE("(%p %p)\n", spec, component);

    if(!spec || !component)
        return E_INVALIDARG;
    *component = NULL;

    hres = find_feature(spec, feature);
    if(hres != S_OK)
        return hres;

    if(RegGetValueW(HKEY_LOCAL_MACHINE, ACTIVE_SETUP_KEY L"FeatureComponentID", feature,
                    RRF_RT_REG_SZ, NULL, value, &size) != ERROR_SUCCESS)
        return S_FALSE;

    len = WideCharToMultiByte(CP_ACP, 0, value, -1, NULL, 0, NULL, NULL);
    *component = CoTaskMemAlloc(len);
    if(!*component)
        return E_OUTOFMEMORY;
    WideCharToMultiByte(CP_ACP, 0, value, -1, *component, len, NULL, NULL);
    return S_OK;
}

/***********************************************************************
 *           FaultInIEFeature (URLMON.@)
 */
HRESULT WINAPI FaultInIEFeature(HWND hwnd, uCLSSPEC *spec, QUERYCONTEXT *query, DWORD flags)
{
    static const WCHAR prefix[] = ACTIVE_SETUP_KEY L"Installed Components\\";
    WCHAR feature[39], path[ARRAY_SIZE(prefix) + 39], version[64], *p;
    DWORD size = sizeof(version), parts[4] = {0}, installed, i;
    HRESULT hres;
    HKEY key;

    TRACE("(%p %p %p %lx)\n", hwnd, spec, query, flags);

    if(!spec)
        return E_INVALIDARG;

    hres = find_feature(spec, feature);
    if(hres != S_OK)
        return hres;

    lstrcpyW(path, prefix);
    lstrcatW(path, feature);
    if(RegOpenKeyExW(HKEY_LOCAL_MACHINE, path, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS)
        return S_FALSE;

    installed = get_dword_value(key, L"IsInstalled");
    if(RegGetValueW(key, NULL, L"Version", RRF_RT_REG_SZ, NULL, version, &size) != ERROR_SUCCESS)
        *version = 0;
    RegCloseKey(key);

    if(!installed)
        return E_ACCESSDENIED;

    if(query) {
        for(p = version, i = 0; *p && i < ARRAY_SIZE(parts); i++) {
            parts[i] = wcstoul(p, &p, 10);
            if(*p != ',')
                break;
            p++;
        }
        query->dwVersionHi = MAKELONG(parts[1], parts[0]);
        query->dwVersionLo = MAKELONG(parts[3], parts[2]);
    }

    return S_OK;
}

/***********************************************************************
 *           CoGetClassObjectFromURL (URLMON.@)
 */
HRESULT WINAPI CoGetClassObjectFromURL(REFCLSID rclsid, LPCWSTR code_url, DWORD version_ms,
        DWORD version_ls, LPCWSTR content_type, LPBINDCTX bctx, DWORD context, LPVOID reserved,
        REFIID riid, LPVOID *ppv)
{
    DWORD compat_flags, misc_flags;
    HRESULT hres;
    CLSID clsid;

    TRACE("(%s %s %ld %ld %s %p %ld %p %s %p)\n", debugstr_guid(rclsid), debugstr_w(code_url),
            version_ms, version_ls, debugstr_w(content_type), bctx, context, reserved,
            debugstr_guid(riid), ppv);

    if(!rclsid || !riid || !ppv || reserved)
        return E_INVALIDARG;
    *ppv = NULL;

    clsid = *rclsid;
    if(IsEqualCLSID(&clsid, &CLSID_NULL)) {
        if(!content_type)
            return E_INVALIDARG;
        hres = GetClassFileOrMime(bctx, NULL, NULL, 0, content_type, 0, &clsid);
        if(FAILED(hres))
            return hres;
    }

    if(CompatFlagsFromClsid(&clsid, &compat_flags, &misc_flags) == S_OK && (compat_flags & COMPAT_FLAG_KILLBIT))
        return INET_E_CANNOT_INSTANTIATE_OBJECT;

    hres = CoGetClassObject(&clsid, context, NULL, riid, ppv);
    if(hres == REGDB_E_CLASSNOTREG && code_url)
        FIXME("Download of %s is not supported\n", debugstr_w(code_url));
    return hres;
}

/***********************************************************************
 *           IEInstallScope (URLMON.@)
 */
HRESULT WINAPI IEInstallScope(DWORD *scope)
{
    TRACE("(%p)\n", scope);

    if(!scope)
        return E_FAIL;

    *scope = INSTALL_SCOPE_MACHINE;
    return S_OK;
}

/***********************************************************************
 *           WriteHitLogging (URLMON.@)
 */
BOOL WINAPI WriteHitLogging(HIT_LOGGING_INFO *info)
{
    TRACE("(%p)\n", info);

    if(!info || info->dwStructSize != sizeof(*info) || !info->lpszLoggedUrlName) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    /* IsLoggingEnabled is FALSE for every URL, so no URL is in the log index */
    SetLastError(ERROR_FILE_NOT_FOUND);
    return FALSE;
}

/***********************************************************************
 *           SetAccessForIEAppContainer (URLMON.@)
 */
HRESULT WINAPI SetAccessForIEAppContainer(HANDLE object, IEObjectType type, DWORD access)
{
    static const DWORD container_rids[] = {
        SECURITY_APP_PACKAGE_BASE_RID, 1430448594, 2639229838, 973813799, 439329657,
        1197984847, 4069167804, 1277922394
    };
    static const SID_IDENTIFIER_AUTHORITY authority = {SECURITY_APP_PACKAGE_AUTHORITY};
    BYTE sid_buffer[SECURITY_MAX_SID_SIZE];
    PSID sid = sid_buffer;
    PSECURITY_DESCRIPTOR sd;
    EXPLICIT_ACCESSW entry;
    ACL *dacl, *new_dacl;
    SE_OBJECT_TYPE se_type;
    DWORD res, i;

    TRACE("(%p %d %lx)\n", object, type, access);

    switch(type) {
    case IE_EPM_OBJECT_EVENT:
    case IE_EPM_OBJECT_MUTEX:
    case IE_EPM_OBJECT_SEMAPHORE:
    case IE_EPM_OBJECT_SHARED_MEMORY:
    case IE_EPM_OBJECT_WAITABLE_TIMER:
    case IE_EPM_OBJECT_NAMED_PIPE:
        se_type = SE_KERNEL_OBJECT;
        break;
    case IE_EPM_OBJECT_FILE:
        se_type = SE_FILE_OBJECT;
        break;
    case IE_EPM_OBJECT_REGISTRY:
        se_type = SE_REGISTRY_KEY;
        break;
    default:
        return E_INVALIDARG;
    }

    res = GetSecurityInfo(object, se_type, DACL_SECURITY_INFORMATION, NULL, NULL, &dacl, NULL, &sd);
    if(res != ERROR_SUCCESS)
        return HRESULT_FROM_WIN32(res);

    /* Without a DACL everybody has access; a new one would lock the others out */
    if(!dacl) {
        LocalFree(sd);
        return S_OK;
    }

    InitializeSid(sid, (SID_IDENTIFIER_AUTHORITY *)&authority, ARRAY_SIZE(container_rids));
    for(i = 0; i < ARRAY_SIZE(container_rids); i++)
        *GetSidSubAuthority(sid, i) = container_rids[i];

    memset(&entry, 0, sizeof(entry));
    entry.grfAccessPermissions = access;
    entry.grfAccessMode = GRANT_ACCESS;
    entry.grfInheritance = NO_INHERITANCE;
    entry.Trustee.TrusteeForm = TRUSTEE_IS_SID;
    entry.Trustee.TrusteeType = TRUSTEE_IS_UNKNOWN;
    entry.Trustee.ptstrName = (WCHAR *)sid;

    res = SetEntriesInAclW(1, &entry, dacl, &new_dacl);
    if(res == ERROR_SUCCESS) {
        res = SetSecurityInfo(object, se_type, DACL_SECURITY_INFORMATION, NULL, NULL, new_dacl, NULL);
        LocalFree(new_dacl);
    }

    LocalFree(sd);
    return HRESULT_FROM_WIN32(res);
}
