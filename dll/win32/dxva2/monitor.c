/*
 * PROJECT:     LiberNT DirectX Video Acceleration
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Physical monitors, monitor configuration and output protection
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define COBJMACROS

#include <stdarg.h>
#include "windef.h"
#include "winbase.h"
#include "wingdi.h"
#include "winuser.h"
#include "d3d9.h"
#include "physicalmonitorenumerationapi.h"
#include "lowlevelmonitorconfigurationapi.h"
#include "highlevelmonitorconfigurationapi.h"

#include "wine/debug.h"

WINE_DEFAULT_DEBUG_CHANNEL(dxva2);

static SRWLOCK monitor_lock = SRWLOCK_INIT;
static BOOL *monitors;
static DWORD monitor_capacity;

static HANDLE open_physical_monitor(void)
{
    BOOL *grown;
    HANDLE handle = NULL;
    DWORD i, capacity;

    AcquireSRWLockExclusive(&monitor_lock);
    for (i = 0; i < monitor_capacity && monitors[i]; ++i)
        ;
    if (i == monitor_capacity)
    {
        capacity = max(8, monitor_capacity * 2);
        if (monitors)
            grown = HeapReAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, monitors, capacity * sizeof(*monitors));
        else
            grown = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, capacity * sizeof(*monitors));
        if (grown)
        {
            monitors = grown;
            monitor_capacity = capacity;
        }
    }
    if (i < monitor_capacity)
    {
        monitors[i] = TRUE;
        handle = ULongToHandle(i + 1);
    }
    ReleaseSRWLockExclusive(&monitor_lock);

    if (!handle)
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    return handle;
}

static BOOL is_physical_monitor(HANDLE handle)
{
    ULONG_PTR index = (ULONG_PTR)handle - 1;

    return index < monitor_capacity && monitors[index];
}

/* TODO: DDC/CI needs an I2C path through win32k and dxgkrnl to the DxgkDdiI2CXxx functions of the display driver. */
static BOOL send_monitor_command(HANDLE handle)
{
    BOOL valid;

    AcquireSRWLockShared(&monitor_lock);
    valid = is_physical_monitor(handle);
    ReleaseSRWLockShared(&monitor_lock);

    SetLastError(valid ? ERROR_GRAPHICS_I2C_NOT_SUPPORTED : ERROR_GRAPHICS_INVALID_PHYSICAL_MONITOR_HANDLE);
    return FALSE;
}

static BOOL get_active_monitor(const WCHAR *device, DWORD *index, DISPLAY_DEVICEW *info)
{
    info->cb = sizeof(*info);
    while (EnumDisplayDevicesW(device, (*index)++, info, 0))
    {
        if (info->StateFlags & DISPLAY_DEVICE_ACTIVE)
            return TRUE;
        info->cb = sizeof(*info);
    }
    return FALSE;
}

static BOOL get_monitor_device(HMONITOR monitor, MONITORINFOEXW *info)
{
    info->cbSize = sizeof(*info);
    if (GetMonitorInfoW(monitor, (MONITORINFO *)info))
        return TRUE;
    SetLastError(ERROR_INVALID_MONITOR_HANDLE);
    return FALSE;
}

BOOL WINAPI GetNumberOfPhysicalMonitorsFromHMONITOR(HMONITOR monitor, DWORD *number)
{
    DWORD index = 0, count = 0;
    DISPLAY_DEVICEW device;
    MONITORINFOEXW info;

    TRACE("%p, %p.\n", monitor, number);

    if (!number)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!get_monitor_device(monitor, &info))
        return FALSE;

    while (get_active_monitor(info.szDevice, &index, &device))
        ++count;
    *number = count;
    return TRUE;
}

BOOL WINAPI DestroyPhysicalMonitor(HANDLE handle)
{
    BOOL valid;

    TRACE("%p.\n", handle);

    AcquireSRWLockExclusive(&monitor_lock);
    if ((valid = is_physical_monitor(handle)))
        monitors[(ULONG_PTR)handle - 1] = FALSE;
    ReleaseSRWLockExclusive(&monitor_lock);

    if (!valid)
        SetLastError(ERROR_GRAPHICS_INVALID_PHYSICAL_MONITOR_HANDLE);
    return valid;
}

BOOL WINAPI DestroyPhysicalMonitors(DWORD size, PHYSICAL_MONITOR *array)
{
    BOOL ret = TRUE;
    DWORD i;

    TRACE("%lu, %p.\n", size, array);

    if (size && !array)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    for (i = 0; i < size; ++i)
    {
        if (!DestroyPhysicalMonitor(array[i].hPhysicalMonitor))
            ret = FALSE;
    }
    return ret;
}

BOOL WINAPI GetPhysicalMonitorsFromHMONITOR(HMONITOR monitor, DWORD size, PHYSICAL_MONITOR *array)
{
    DWORD index = 0, count, i;
    PHYSICAL_MONITOR physical;
    DISPLAY_DEVICEW device;
    MONITORINFOEXW info;

    TRACE("%p, %lu, %p.\n", monitor, size, array);

    if (!size || !array)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!GetNumberOfPhysicalMonitorsFromHMONITOR(monitor, &count) || !get_monitor_device(monitor, &info))
        return FALSE;
    if (size < count)
    {
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return FALSE;
    }

    memset(array, 0, size * sizeof(*array));
    for (i = 0; i < size && get_active_monitor(info.szDevice, &index, &device); ++i)
    {
        memset(&physical, 0, sizeof(physical));
        if (!(physical.hPhysicalMonitor = open_physical_monitor()))
        {
            DestroyPhysicalMonitors(i, array);
            SetLastError(ERROR_NOT_ENOUGH_MEMORY);
            return FALSE;
        }
        memcpy(physical.szPhysicalMonitorDescription, device.DeviceString, sizeof(device.DeviceString));
        memcpy(&array[i], &physical, sizeof(physical));
    }
    return TRUE;
}

static HRESULT get_device_monitor(IDirect3DDevice9 *device, HMONITOR *monitor)
{
    D3DDEVICE_CREATION_PARAMETERS parameters;
    IDirect3D9 *d3d;
    HRESULT hr;

    if (!device)
        return E_INVALIDARG;
    if (FAILED(hr = IDirect3DDevice9_GetCreationParameters(device, &parameters)))
        return hr;
    if (FAILED(hr = IDirect3DDevice9_GetDirect3D(device, &d3d)))
        return hr;
    *monitor = IDirect3D9_GetAdapterMonitor(d3d, parameters.AdapterOrdinal);
    IDirect3D9_Release(d3d);
    return *monitor ? S_OK : HRESULT_FROM_WIN32(ERROR_INVALID_MONITOR_HANDLE);
}

HRESULT WINAPI GetNumberOfPhysicalMonitorsFromIDirect3DDevice9(IDirect3DDevice9 *device, DWORD *number)
{
    HMONITOR monitor;
    HRESULT hr;

    TRACE("%p, %p.\n", device, number);

    if (FAILED(hr = get_device_monitor(device, &monitor)))
        return hr;
    return GetNumberOfPhysicalMonitorsFromHMONITOR(monitor, number) ? S_OK : HRESULT_FROM_WIN32(GetLastError());
}

HRESULT WINAPI GetPhysicalMonitorsFromIDirect3DDevice9(IDirect3DDevice9 *device, DWORD size, PHYSICAL_MONITOR *array)
{
    HMONITOR monitor;
    HRESULT hr;

    TRACE("%p, %lu, %p.\n", device, size, array);

    if (FAILED(hr = get_device_monitor(device, &monitor)))
        return hr;
    return GetPhysicalMonitorsFromHMONITOR(monitor, size, array) ? S_OK : HRESULT_FROM_WIN32(GetLastError());
}

BOOL WINAPI CapabilitiesRequestAndCapabilitiesReply(HANDLE monitor, char *buffer, DWORD length)
{
    return send_monitor_command(monitor);
}

BOOL WINAPI GetCapabilitiesStringLength(HANDLE monitor, DWORD *length)
{
    return send_monitor_command(monitor);
}

BOOL WINAPI GetTimingReport(HANDLE monitor, MC_TIMING_REPORT *report)
{
    return send_monitor_command(monitor);
}

BOOL WINAPI GetVCPFeatureAndVCPFeatureReply(HANDLE monitor, BYTE code, MC_VCP_CODE_TYPE *type, DWORD *current,
        DWORD *maximum)
{
    return send_monitor_command(monitor);
}

BOOL WINAPI SetVCPFeature(HANDLE monitor, BYTE code, DWORD value)
{
    return send_monitor_command(monitor);
}

BOOL WINAPI SaveCurrentSettings(HANDLE monitor)
{
    return send_monitor_command(monitor);
}

BOOL WINAPI SaveCurrentMonitorSettings(HANDLE monitor)
{
    return send_monitor_command(monitor);
}

BOOL WINAPI DegaussMonitor(HANDLE monitor)
{
    return send_monitor_command(monitor);
}

BOOL WINAPI RestoreMonitorFactoryColorDefaults(HANDLE monitor)
{
    return send_monitor_command(monitor);
}

BOOL WINAPI RestoreMonitorFactoryDefaults(HANDLE monitor)
{
    return send_monitor_command(monitor);
}

BOOL WINAPI GetMonitorCapabilities(HANDLE monitor, DWORD *capabilities, DWORD *temperatures)
{
    return send_monitor_command(monitor);
}

BOOL WINAPI GetMonitorTechnologyType(HANDLE monitor, MC_DISPLAY_TECHNOLOGY_TYPE *type)
{
    return send_monitor_command(monitor);
}

BOOL WINAPI GetMonitorBrightness(HANDLE monitor, DWORD *minimum, DWORD *current, DWORD *maximum)
{
    return send_monitor_command(monitor);
}

BOOL WINAPI GetMonitorContrast(HANDLE monitor, DWORD *minimum, DWORD *current, DWORD *maximum)
{
    return send_monitor_command(monitor);
}

BOOL WINAPI GetMonitorColorTemperature(HANDLE monitor, MC_COLOR_TEMPERATURE *temperature)
{
    return send_monitor_command(monitor);
}

BOOL WINAPI GetMonitorDisplayAreaPosition(HANDLE monitor, MC_POSITION_TYPE type, DWORD *minimum, DWORD *current,
        DWORD *maximum)
{
    return send_monitor_command(monitor);
}

BOOL WINAPI GetMonitorDisplayAreaSize(HANDLE monitor, MC_SIZE_TYPE type, DWORD *minimum, DWORD *current, DWORD *maximum)
{
    return send_monitor_command(monitor);
}

BOOL WINAPI GetMonitorRedGreenOrBlueDrive(HANDLE monitor, MC_DRIVE_TYPE type, DWORD *minimum, DWORD *current,
        DWORD *maximum)
{
    return send_monitor_command(monitor);
}

BOOL WINAPI GetMonitorRedGreenOrBlueGain(HANDLE monitor, MC_GAIN_TYPE type, DWORD *minimum, DWORD *current,
        DWORD *maximum)
{
    return send_monitor_command(monitor);
}

BOOL WINAPI SetMonitorBrightness(HANDLE monitor, DWORD brightness)
{
    return send_monitor_command(monitor);
}

BOOL WINAPI SetMonitorContrast(HANDLE monitor, DWORD contrast)
{
    return send_monitor_command(monitor);
}

BOOL WINAPI SetMonitorColorTemperature(HANDLE monitor, MC_COLOR_TEMPERATURE temperature)
{
    return send_monitor_command(monitor);
}

BOOL WINAPI SetMonitorDisplayAreaPosition(HANDLE monitor, MC_POSITION_TYPE type, DWORD position)
{
    return send_monitor_command(monitor);
}

BOOL WINAPI SetMonitorDisplayAreaSize(HANDLE monitor, MC_SIZE_TYPE type, DWORD size)
{
    return send_monitor_command(monitor);
}

BOOL WINAPI SetMonitorRedGreenOrBlueDrive(HANDLE monitor, MC_DRIVE_TYPE type, DWORD drive)
{
    return send_monitor_command(monitor);
}

BOOL WINAPI SetMonitorRedGreenOrBlueGain(HANDLE monitor, MC_GAIN_TYPE type, DWORD gain)
{
    return send_monitor_command(monitor);
}

/* TODO: create IOPMVideoOutput objects when a display driver has the OPM interface */
HRESULT WINAPI OPMGetVideoOutputsFromHMONITOR(HMONITOR monitor, int semantics, ULONG *count, void ***outputs)
{
    MONITORINFOEXW info;

    TRACE("%p, %d, %p, %p.\n", monitor, semantics, count, outputs);

    if (!count || !outputs || semantics < 0 || semantics > 1)
        return E_INVALIDARG;
    *count = 0;
    *outputs = NULL;
    if (!get_monitor_device(monitor, &info))
        return HRESULT_FROM_WIN32(ERROR_INVALID_MONITOR_HANDLE);
    return ERROR_GRAPHICS_OPM_NOT_SUPPORTED;
}

HRESULT WINAPI OPMGetVideoOutputsFromIDirect3DDevice9Object(IDirect3DDevice9 *device, int semantics, ULONG *count,
        void ***outputs)
{
    HMONITOR monitor;
    HRESULT hr;

    TRACE("%p, %d, %p, %p.\n", device, semantics, count, outputs);

    if (FAILED(hr = get_device_monitor(device, &monitor)))
        return hr;
    return OPMGetVideoOutputsFromHMONITOR(monitor, semantics, count, outputs);
}

HRESULT WINAPI OPMGetVideoOutputForTarget(LUID *adapter, ULONG target, int semantics, void **output)
{
    TRACE("%p, %#lx, %d, %p.\n", adapter, target, semantics, output);

    if (!adapter || !output || semantics < 0 || semantics > 1)
        return E_INVALIDARG;
    *output = NULL;
    return ERROR_GRAPHICS_OPM_NOT_SUPPORTED;
}
