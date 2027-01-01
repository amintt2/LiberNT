/*
 * PROJECT:     LiberNT color management
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Settings of color management in the registry
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include "windef.h"
#include "winbase.h"
#include "winnls.h"
#include "wingdi.h"
#include "winuser.h"
#include "winreg.h"
#include "icm.h"

#include "mscms_priv.h"

#define ICM_KEY L"Software\\Microsoft\\Windows NT\\CurrentVersion\\ICM"
#define MATCHERS_KEY ICM_KEY L"\\ICMatchers"
#define CALIBRATION_KEY ICM_KEY L"\\Calibration"

static const WCHAR intent_value[] = L"DefaultRenderingIntent";
static const WCHAR per_user_value[] = L"UsePerUserProfiles";
static const WCHAR calibration_value[] = L"CalibrationManagementEnabled";

static BOOL set_result( DWORD error )
{
    if (error) SetLastError( error );
    return !error;
}

static DWORD read_dword( HKEY root, const WCHAR *path, const WCHAR *name, DWORD *value )
{
    DWORD size = sizeof(*value);

    return RegGetValueW( root, path, name, RRF_RT_REG_DWORD, NULL, value, &size );
}

static BOOL is_scope( WCS_PROFILE_MANAGEMENT_SCOPE scope )
{
    if (scope == WCS_PROFILE_MANAGEMENT_SCOPE_SYSTEM_WIDE || scope == WCS_PROFILE_MANAGEMENT_SCOPE_CURRENT_USER)
        return TRUE;
    SetLastError( ERROR_INVALID_PARAMETER );
    return FALSE;
}

/******************************************************************************
 * WcsGetDefaultRenderingIntent     [MSCMS.@]
 */
BOOL WINAPI WcsGetDefaultRenderingIntent( WCS_PROFILE_MANAGEMENT_SCOPE scope, PDWORD intent )
{
    BOOL user = scope == WCS_PROFILE_MANAGEMENT_SCOPE_CURRENT_USER;
    DWORD error;

    if (!is_scope( scope )) return FALSE;
    if (!intent) return set_result( ERROR_INVALID_PARAMETER );
    error = read_dword( user ? HKEY_CURRENT_USER : HKEY_LOCAL_MACHINE, ICM_KEY, intent_value, intent );
    if (error == ERROR_FILE_NOT_FOUND && !user)
    {
        *intent = INTENT_PERCEPTUAL;
        return TRUE;
    }
    return set_result( error );
}

/******************************************************************************
 * WcsSetDefaultRenderingIntent     [MSCMS.@]
 */
BOOL WINAPI WcsSetDefaultRenderingIntent( WCS_PROFILE_MANAGEMENT_SCOPE scope, DWORD intent )
{
    BOOL user = scope == WCS_PROFILE_MANAGEMENT_SCOPE_CURRENT_USER;
    DWORD error;

    if (!is_scope( scope )) return FALSE;
    if (intent == ~0u && user)
    {
        error = RegDeleteKeyValueW( HKEY_CURRENT_USER, ICM_KEY, intent_value );
        return set_result( error == ERROR_FILE_NOT_FOUND ? ERROR_SUCCESS : error );
    }
    if (intent > INTENT_ABSOLUTE_COLORIMETRIC) return set_result( ERROR_INVALID_PARAMETER );
    return set_result( RegSetKeyValueW( user ? HKEY_CURRENT_USER : HKEY_LOCAL_MACHINE, ICM_KEY, intent_value, REG_DWORD,
                                        &intent, sizeof(intent) ) );
}

static BOOL is_device_class( DWORD class )
{
    return class == CLASS_MONITOR || class == CLASS_PRINTER || class == CLASS_SCANNER;
}

/******************************************************************************
 * WcsGetUsePerUserProfiles         [MSCMS.@]
 */
BOOL WINAPI WcsGetUsePerUserProfiles( LPCWSTR device, DWORD class, PBOOL per_user )
{
    DWORD value = 0, error;
    HKEY key;

    if (!device || !per_user || !is_device_class( class )) return set_result( ERROR_INVALID_PARAMETER );
    if ((key = wcs_open_default_key( WCS_PROFILE_MANAGEMENT_SCOPE_CURRENT_USER, device, FALSE )))
    {
        error = read_dword( key, NULL, per_user_value, &value );
        RegCloseKey( key );
    }
    else
        error = GetLastError();
    if (error && error != ERROR_FILE_NOT_FOUND) return set_result( error );
    *per_user = !!value;
    return TRUE;
}

/* The list of the user starts as a copy of the one of the system. */
static void copy_default_profiles( HKEY user, const WCHAR *device )
{
    WCHAR name[32], data[MAX_PATH];
    HKEY system = wcs_open_default_key( WCS_PROFILE_MANAGEMENT_SCOPE_SYSTEM_WIDE, device, FALSE );
    DWORD i, name_size, size, type;

    for (i = 0; system; i++)
    {
        DWORD error;

        name_size = ARRAY_SIZE(name);
        size = sizeof(data);
        error = RegEnumValueW( system, i, name, &name_size, NULL, &type, (BYTE *)data, &size );
        if (error == ERROR_MORE_DATA) continue;
        if (error) break;
        if (type == REG_SZ) RegSetValueExW( user, name, 0, type, (const BYTE *)data, size );
    }
    if (system) RegCloseKey( system );
}

/******************************************************************************
 * WcsSetUsePerUserProfiles         [MSCMS.@]
 */
BOOL WINAPI WcsSetUsePerUserProfiles( LPCWSTR device, DWORD class, BOOL per_user )
{
    DWORD value = !!per_user, error;
    BOOL before = FALSE;
    HKEY key;

    if (!WcsGetUsePerUserProfiles( device, class, &before )) return FALSE;
    if (!(key = wcs_open_default_key( WCS_PROFILE_MANAGEMENT_SCOPE_CURRENT_USER, device, TRUE ))) return FALSE;
    if (per_user && !before) copy_default_profiles( key, device );
    error = RegSetValueExW( key, per_user_value, 0, REG_DWORD, (const BYTE *)&value, sizeof(value) );
    RegCloseKey( key );
    return set_result( error );
}

/******************************************************************************
 * WcsGetCalibrationManagementState [MSCMS.@]
 */
BOOL WINAPI WcsGetCalibrationManagementState( BOOL *enabled )
{
    DWORD value = TRUE, error;

    if (!enabled) return set_result( ERROR_INVALID_PARAMETER );
    error = read_dword( HKEY_LOCAL_MACHINE, CALIBRATION_KEY, calibration_value, &value );
    if (error && error != ERROR_FILE_NOT_FOUND) return set_result( error );
    *enabled = !!value;
    return TRUE;
}

/******************************************************************************
 * WcsSetCalibrationManagementState [MSCMS.@]
 */
BOOL WINAPI WcsSetCalibrationManagementState( BOOL enabled )
{
    DWORD value = !!enabled;

    return set_result( RegSetKeyValueW( HKEY_LOCAL_MACHINE, CALIBRATION_KEY, calibration_value, REG_DWORD, &value,
                                        sizeof(value) ) );
}

static void get_matcher_name( DWORD id, WCHAR name[5] )
{
    unsigned int i;

    for (i = 0; i < 4; i++) name[i] = id >> (24 - 8 * i) & 0xff;
    name[4] = 0;
}

static BOOL is_matcher( const WCHAR *machine, DWORD id )
{
    if (machine) return set_result( ERROR_NOT_SUPPORTED );
    if (!(id >> 24) || !(id >> 16 & 0xff) || !(id >> 8 & 0xff) || !(id & 0xff))
        return set_result( ERROR_INVALID_PARAMETER );
    return TRUE;
}

/******************************************************************************
 * RegisterCMMW                     [MSCMS.@]
 */
BOOL WINAPI RegisterCMMW( PCWSTR machine, DWORD id, PCWSTR dll )
{
    WCHAR name[5];

    if (!is_matcher( machine, id )) return FALSE;
    if (!dll || !dll[0]) return set_result( ERROR_INVALID_PARAMETER );
    get_matcher_name( id, name );
    return set_result( RegSetKeyValueW( HKEY_LOCAL_MACHINE, MATCHERS_KEY, name, REG_SZ, dll,
                                        (lstrlenW( dll ) + 1) * sizeof(WCHAR) ) );
}

/******************************************************************************
 * UnregisterCMMW                   [MSCMS.@]
 */
BOOL WINAPI UnregisterCMMW( PCWSTR machine, DWORD id )
{
    WCHAR name[5];

    if (!is_matcher( machine, id )) return FALSE;
    get_matcher_name( id, name );
    return set_result( RegDeleteKeyValueW( HKEY_LOCAL_MACHINE, MATCHERS_KEY, name ) );
}

static WCHAR *copy_ansi( const char *text )
{
    int length = MultiByteToWideChar( CP_ACP, 0, text, -1, NULL, 0 );
    WCHAR *copy = malloc( length * sizeof(WCHAR) );

    if (copy) MultiByteToWideChar( CP_ACP, 0, text, -1, copy, length );
    else SetLastError( ERROR_NOT_ENOUGH_MEMORY );
    return copy;
}

/******************************************************************************
 * RegisterCMMA                     [MSCMS.@]
 */
BOOL WINAPI RegisterCMMA( PCSTR machine, DWORD id, PCSTR dll )
{
    WCHAR *path;
    BOOL ret;

    if (machine || !dll) return RegisterCMMW( machine ? L"" : NULL, id, NULL );
    if (!(path = copy_ansi( dll ))) return FALSE;
    ret = RegisterCMMW( NULL, id, path );
    free( path );
    return ret;
}

/******************************************************************************
 * UnregisterCMMA                   [MSCMS.@]
 */
BOOL WINAPI UnregisterCMMA( PCSTR machine, DWORD id )
{
    return UnregisterCMMW( machine ? L"" : NULL, id );
}

/******************************************************************************
 * SelectCMM                        [MSCMS.@]
 */
BOOL WINAPI SelectCMM( DWORD id )
{
    WCHAR name[5];
    DWORD error;

    if (!id || id == CMM_WINDOWS_DEFAULT) return TRUE;
    if (!is_matcher( NULL, id )) return FALSE;
    get_matcher_name( id, name );
    /* TODO: load the module; all transforms come from the default one */
    error = RegGetValueW( HKEY_LOCAL_MACHINE, MATCHERS_KEY, name, RRF_RT_REG_SZ, NULL, NULL, NULL );
    return set_result( error ? ERROR_INVALID_CMM : ERROR_NOT_SUPPORTED );
}

/* Gives the path of a profile that SetStandardColorSpaceProfile registered. */
BOOL get_standard_space( DWORD id, WCHAR path[MAX_PATH] )
{
    WCHAR name[MAX_PATH];
    DWORD size = MAX_PATH * sizeof(WCHAR);

    if (!WcsGetDefaultColorProfile( WCS_PROFILE_MANAGEMENT_SCOPE_CURRENT_USER, NULL, CPT_ICC, CPST_NONE, id,
                                    sizeof(name), name ) ||
        !GetColorDirectoryW( NULL, path, &size )) return FALSE;
    if (lstrlenW( path ) + lstrlenW( name ) + 2 > MAX_PATH) return FALSE;
    lstrcatW( path, L"\\" );
    lstrcatW( path, name );
    return TRUE;
}

/******************************************************************************
 * SetStandardColorSpaceProfileW    [MSCMS.@]
 */
BOOL WINAPI SetStandardColorSpaceProfileW( PCWSTR machine, DWORD id, PWSTR path )
{
    const WCHAR *name, *p;
    PROFILE file = { PROFILE_FILENAME, NULL, 0 };
    HPROFILE profile;

    if (machine) return set_result( ERROR_NOT_SUPPORTED );
    if (!path || !path[0]) return set_result( ERROR_INVALID_PARAMETER );

    for (name = p = path; *p; p++)
        if (*p == '\\' || *p == '/') name = p + 1;
    /* a name without a directory is looked for among the installed profiles */
    file.pProfileData = (void *)name;
    file.cbDataSize = (lstrlenW( name ) + 1) * sizeof(WCHAR);
    if (!name[0] || !(profile = OpenColorProfileW( &file, PROFILE_READ, FILE_SHARE_READ, OPEN_EXISTING )))
        return set_result( ERROR_PROFILE_NOT_FOUND );
    CloseColorProfile( profile );
    return WcsSetDefaultColorProfile( WCS_PROFILE_MANAGEMENT_SCOPE_CURRENT_USER, NULL, CPT_ICC, CPST_NONE, id, name );
}

/******************************************************************************
 * SetStandardColorSpaceProfileA    [MSCMS.@]
 */
BOOL WINAPI SetStandardColorSpaceProfileA( PCSTR machine, DWORD id, PSTR path )
{
    WCHAR *pathW;
    BOOL ret;

    if (machine) return set_result( ERROR_NOT_SUPPORTED );
    if (!path) return set_result( ERROR_INVALID_PARAMETER );
    if (!(pathW = copy_ansi( path ))) return FALSE;
    ret = SetStandardColorSpaceProfileW( NULL, id, pathW );
    free( pathW );
    return ret;
}

/******************************************************************************
 * ColorProfileGetDeviceCapabilities [MSCMS.@]
 */
HRESULT WINAPI ColorProfileGetDeviceCapabilities( WCS_PROFILE_MANAGEMENT_SCOPE scope, LUID adapter, UINT32 source,
                                                  WCS_DEVICE_CAPABILITIES_TYPE type, PVOID capabilities )
{
    DISPLAYCONFIG_SOURCE_DEVICE_NAME name = {{0}};
    struct WCS_DEVICE_VCGT_CAPABILITIES *ramp = capabilities;
    struct WCS_DEVICE_MHC2_CAPABILITIES *matrix = capabilities;
    HDC dc;

    if (!capabilities || !is_scope( scope )) return E_INVALIDARG;
    name.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
    name.header.size = sizeof(name);
    name.header.adapterId = adapter;
    name.header.id = source;
    if (DisplayConfigGetDeviceInfo( &name.header )) return E_INVALIDARG;

    switch (type)
    {
    case VideoCardGammaTable:
        if (ramp->Size != sizeof(*ramp)) return E_INVALIDARG;
        if (!(dc = CreateDCW( name.viewGdiDeviceName, NULL, NULL, NULL ))) return HRESULT_FROM_WIN32( ERROR_BAD_DRIVER );
        ramp->SupportsVcgt = !!(GetDeviceCaps( dc, COLORMGMTCAPS ) & CM_GAMMA_RAMP);
        DeleteDC( dc );
        return S_OK;
    case MicrosoftHardwareColorV2:
        if (matrix->Size != sizeof(*matrix)) return E_INVALIDARG;
        /* TODO: drivers have no way yet to offer a color matrix */
        matrix->SupportsMhc2 = FALSE;
        matrix->RegammaLutEntryCount = 0;
        matrix->CscXyzMatrixRows = 0;
        matrix->CscXyzMatrixColumns = 0;
        return S_OK;
    default:
        return E_INVALIDARG;
    }
}
