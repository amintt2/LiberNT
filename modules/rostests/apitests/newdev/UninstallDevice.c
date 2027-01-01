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
#include <swdevice.h>
#include <stdio.h>
#include <libernt/devlastparent.h>

static const GUID SystemClass = { 0x4d36e97d, 0xe325, 0x11ce, { 0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18 } };

/* A name of this run only. Creating a device whose name is taken fails, so nobody else's device is touched. */
static WCHAR UniqueName[40];
static WCHAR InstanceId[MAX_DEVICE_ID_LEN];

static BOOL
IsKnown(PCWSTR Id, ULONG Flags)
{
    DEVINST Node;

    return CM_Locate_DevNodeW(&Node, (DEVINSTID_W)Id, Flags) == CR_SUCCESS;
}

static CONFIGRET
GetLastParent(PCWSTR Id, PWSTR Parent, ULONG Size)
{
    DEVPROPTYPE Type;
    DEVINST Node;
    CONFIGRET cr;

    Parent[0] = UNICODE_NULL;
    cr = CM_Locate_DevNodeW(&Node, (DEVINSTID_W)Id, CM_LOCATE_DEVNODE_PHANTOM);
    if (cr == CR_SUCCESS)
        cr = CM_Get_DevNode_PropertyW(Node, &LiberntDeviceLastParentKey, &Type, (PBYTE)Parent, &Size, 0);
    return cr;
}

/* A device that is not registered is not present */
static BOOL
CreateAbsentDevice(HDEVINFO Set, PWSTR Id, PCWSTR Suffix, PCWSTR LastParent)
{
    SP_DEVINFO_DATA Device = { sizeof(Device) };
    CONFIGRET cr;
    BOOL Ret;

    swprintf(Id, MAX_DEVICE_ID_LEN, L"ROOT\\%ls%ls\\0000", UniqueName, Suffix);
    Ret = SetupDiCreateDeviceInfoW(Set, Id, &SystemClass, L"LiberNT absent device", NULL, 0, &Device);
    ok(Ret, "SetupDiCreateDeviceInfoW(%ls) failed with 0x%lx\n", Id, GetLastError());
    if (!Ret)
        return FALSE;
    ok(!IsKnown(Id, CM_LOCATE_DEVNODE_NORMAL), "%ls is present\n", Id);
    cr = CM_Set_DevNode_PropertyW(Device.DevInst, &LiberntDeviceLastParentKey, DEVPROP_TYPE_STRING,
                                  (const BYTE *)LastParent, (wcslen(LastParent) + 1) * sizeof(WCHAR), 0);
    ok(cr == CR_SUCCESS, "The last parent of %ls was not set, 0x%lx\n", Id, cr);
    return cr == CR_SUCCESS;
}

static VOID
TestAbsentChildren(HDEVINFO Set)
{
    WCHAR Parent[MAX_DEVICE_ID_LEN], Child[MAX_DEVICE_ID_LEN], Grandchild[MAX_DEVICE_ID_LEN], Other[MAX_DEVICE_ID_LEN];
    SP_DEVINFO_DATA Device = { sizeof(Device) };
    BOOL Reboot = 7, Ret;

    swprintf(Parent, ARRAYSIZE(Parent), L"ROOT\\%lsP\\0000", UniqueName);
    Ret = SetupDiCreateDeviceInfoW(Set, Parent, &SystemClass, L"LiberNT parent", NULL, 0, &Device) &&
          SetupDiCallClassInstaller(DIF_REGISTERDEVICE, Set, &Device);
    ok(Ret, "The parent was not registered, error 0x%lx\n", GetLastError());
    if (!Ret)
        return;

    if (CreateAbsentDevice(Set, Child, L"C", Parent) &&
        CreateAbsentDevice(Set, Grandchild, L"G", Child) &&
        CreateAbsentDevice(Set, Other, L"O", L"HTREE\\ROOT\\0"))
    {
        Ret = DiUninstallDevice(NULL, Set, &Device, 0, &Reboot);
        ok(Ret, "DiUninstallDevice failed with 0x%lx\n", GetLastError());
        ok(!IsKnown(Parent, CM_LOCATE_DEVNODE_PHANTOM), "The parent is still there\n");
        ok(!IsKnown(Child, CM_LOCATE_DEVNODE_PHANTOM), "The absent child is still there\n");
        ok(!IsKnown(Grandchild, CM_LOCATE_DEVNODE_PHANTOM), "The child of the absent child is still there\n");
        ok(IsKnown(Other, CM_LOCATE_DEVNODE_PHANTOM), "A device below another parent was uninstalled\n");
    }
    else
    {
        SetupDiCallClassInstaller(DIF_REMOVE, Set, &Device);
    }
}

typedef struct _CREATE_RESULT
{
    HANDLE Event;
    HRESULT Result;
    WCHAR Id[MAX_DEVICE_ID_LEN];
} CREATE_RESULT;

static VOID WINAPI
CreateCallback(HSWDEVICE Device, HRESULT Result, PVOID Context, PCWSTR Id)
{
    CREATE_RESULT *Create = Context;

    Create->Result = Result;
    if (Id)
        lstrcpynW(Create->Id, Id, ARRAYSIZE(Create->Id));
    SetEvent(Create->Event);
}

/* The PnP manager tells the parent of a device that left and forgets it when the device is back */
static VOID
TestLastParent(VOID)
{
    static const WCHAR HardwareIds[] = L"LiberNTUninstallTest\0";
    SW_DEVICE_CREATE_INFO Info = { sizeof(Info) };
    static CREATE_RESULT Create; /* A late callback still finds it */
    WCHAR Parent[MAX_DEVICE_ID_LEN];
    HSWDEVICE Device;
    DEVINST Node;
    CONFIGRET cr;
    HRESULT hr;
    ULONG Round, Tries;

    Create.Event = CreateEventW(NULL, FALSE, FALSE, NULL);
    ok(Create.Event != NULL, "CreateEventW failed with %lu\n", GetLastError());
    if (!Create.Event)
        return;
    Info.pszInstanceId = L"0001";
    Info.pszzHardwareIds = HardwareIds;
    Info.pszDeviceDescription = L"LiberNT uninstall test";
    Info.CapabilityFlags = SWDeviceCapabilitiesSilentInstall | SWDeviceCapabilitiesNoDisplayInUI;

    for (Round = 0; Round < 2; Round++)
    {
        hr = SwDeviceCreate(UniqueName, L"HTREE\\ROOT\\0", &Info, 0, NULL, CreateCallback, &Create, &Device);
        ok(hr == S_OK, "SwDeviceCreate: 0x%08lx\n", hr);
        if (hr != S_OK)
            break;
        ok(WaitForSingleObject(Create.Event, 30000) == WAIT_OBJECT_0 && Create.Result == S_OK,
           "The device was not created: 0x%08lx\n", Create.Result);
        cr = GetLastParent(Create.Id, Parent, sizeof(Parent));
        ok(cr != CR_SUCCESS, "Round %lu: the present device %ls has the last parent %ls\n", Round, Create.Id, Parent);

        SwDeviceClose(Device);
        for (Tries = 0; Tries < 100 && IsKnown(Create.Id, CM_LOCATE_DEVNODE_NORMAL); Tries++)
            Sleep(100);
        ok(Tries < 100, "The device is still present\n");
        do
        {
            cr = GetLastParent(Create.Id, Parent, sizeof(Parent));
        } while (cr != CR_SUCCESS && Tries++ < 100 && (Sleep(100), TRUE));
        ok(cr == CR_SUCCESS && !_wcsicmp(Parent, L"HTREE\\ROOT\\0"), "Round %lu: last parent %ls, 0x%lx\n", Round, Parent, cr);
    }

    if (Create.Id[0] && CM_Locate_DevNodeW(&Node, Create.Id, CM_LOCATE_DEVNODE_PHANTOM) == CR_SUCCESS)
    {
        cr = CM_Uninstall_DevNode(Node, 0);
        ok(cr == CR_SUCCESS, "CM_Uninstall_DevNode: 0x%lx\n", cr);
    }
}

START_TEST(UninstallDevice)
{
    SP_DEVINFO_DATA Device = { sizeof(Device) };
    BOOL Reboot = 7, Wow64 = FALSE, Ret;
    DEVINST Node;
    HDEVINFO Set;
    CONFIGRET cr;
    LARGE_INTEGER Counter;

    QueryPerformanceCounter(&Counter);
    swprintf(UniqueName, ARRAYSIZE(UniqueName), L"LNTUNINST%08lX%08lX", GetCurrentProcessId(), Counter.LowPart);
    swprintf(InstanceId, ARRAYSIZE(InstanceId), L"ROOT\\%ls\\0000", UniqueName);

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

    TestAbsentChildren(Set);
    TestLastParent();

Cleanup:
    SetupDiDestroyDeviceInfoList(Set);
}
