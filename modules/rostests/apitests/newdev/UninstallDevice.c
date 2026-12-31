/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test DiUninstallDevice
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>

#include <winreg.h>
#include <winuser.h>
#include <setupapi.h>
#include <cfgmgr32.h>
#include <newdev.h>

static const GUID SystemClass = { 0x4d36e97d, 0xe325, 0x11ce, { 0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18 } };
static WCHAR InstanceId[] = L"ROOT\\LNTUNINSTALLDEV\\0000";

START_TEST(UninstallDevice)
{
    SP_DEVINFO_DATA Device = { sizeof(Device) };
    BOOL Reboot = 7, Wow64 = FALSE, Ret;
    DEVINST Node;
    HDEVINFO Set;
    CONFIGRET cr;

    Set = SetupDiCreateDeviceInfoList(&SystemClass, NULL);
    ok(Set != INVALID_HANDLE_VALUE, "SetupDiCreateDeviceInfoList failed with %lu\n", GetLastError());
    if (Set == INVALID_HANDLE_VALUE)
        return;
    Ret = SetupDiCreateDeviceInfoW(Set, InstanceId, &SystemClass, L"LiberNT uninstall test", NULL, 0, &Device);
    ok(Ret, "SetupDiCreateDeviceInfoW failed with 0x%lx\n", GetLastError());
    if (!Ret)
        goto Cleanup;

    SetLastError(0xdeadbeef);
    Ret = DiUninstallDevice(NULL, Set, NULL, 0, &Reboot);
    ok(!Ret && GetLastError() == ERROR_INVALID_PARAMETER, "No device: ret %d error 0x%lx\n", Ret, GetLastError());
    SetLastError(0xdeadbeef);
    Ret = DiUninstallDevice(NULL, Set, &Device, 1, &Reboot);
    ok(!Ret && GetLastError() == ERROR_INVALID_FLAGS, "Flags 1: ret %d error 0x%lx\n", Ret, GetLastError());

    IsWow64Process(GetCurrentProcess(), &Wow64);
    if (Wow64)
    {
        SetLastError(0xdeadbeef);
        Ret = DiUninstallDevice(NULL, Set, &Device, 0, &Reboot);
        ok(!Ret && GetLastError() == ERROR_IN_WOW64, "WOW64: ret %d error 0x%lx\n", Ret, GetLastError());
        goto Cleanup;
    }

    Ret = SetupDiCallClassInstaller(DIF_REGISTERDEVICE, Set, &Device);
    ok(Ret, "The device was not registered, error 0x%lx\n", GetLastError());
    cr = CM_Locate_DevNodeW(&Node, InstanceId, CM_LOCATE_DEVNODE_PHANTOM);
    ok(cr == CR_SUCCESS, "The registered device is missing, 0x%lx\n", cr);

    Reboot = 7;
    Ret = DiUninstallDevice(NULL, Set, &Device, 0, &Reboot);
    ok(Ret, "DiUninstallDevice failed with 0x%lx\n", GetLastError());
    ok(Reboot == FALSE, "Reboot %d\n", Reboot);
    cr = CM_Locate_DevNodeW(&Node, InstanceId, CM_LOCATE_DEVNODE_PHANTOM);
    ok(cr == CR_NO_SUCH_DEVNODE, "The device is still there, 0x%lx\n", cr);
    ok(!DiUninstallDevice(NULL, Set, &Device, 0, &Reboot), "The device was uninstalled twice\n");

Cleanup:
    SetupDiDestroyDeviceInfoList(Set);
}
