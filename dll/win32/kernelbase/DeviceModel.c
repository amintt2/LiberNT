/*
 * PROJECT:     LiberNT KernelBase
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Game console model and presence of delay-loaded functions
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <windows.h>

typedef struct _DEVICE_MODEL
{
    LONG Vendor;
    LONG Device;
} DEVICE_MODEL, *PDEVICE_MODEL;

/* Documented to give no vendor and no device on anything but an Xbox */
HRESULT
WINAPI
GetGamingDeviceModelInformation(
    _Out_ PDEVICE_MODEL Information)
{
    if (Information == NULL)
        return E_POINTER;
    Information->Vendor = 0;
    Information->Device = 0;
    return S_OK;
}

BOOL
WINAPI
QueryOptionalDelayLoadedAPI(
    _In_ HMODULE hParentModule,
    _In_ LPCSTR lpDllName,
    _In_ LPCSTR lpProcName,
    _Reserved_ DWORD Reserved)
{
    HMODULE Module;
    FARPROC Function;
    DWORD Error;

    if (hParentModule == NULL || lpDllName == NULL || lpProcName == NULL || Reserved != 0)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    Module = LoadLibraryExA(lpDllName, NULL, 0);
    if (Module == NULL)
        return FALSE;
    Function = GetProcAddress(Module, lpProcName);
    Error = GetLastError();
    FreeLibrary(Module);
    if (Function == NULL)
        SetLastError(Error);
    return Function != NULL;
}
