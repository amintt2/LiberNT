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
#include <initguid.h>
#include <devpkey.h>
#include <newdev.h>
#include <swdevice.h>
#include <stdio.h>
#include <libernt/devlastparent.h>

static const GUID SystemClass = { 0x4d36e97d, 0xe325, 0x11ce, { 0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18 } };

/* A name of this run only. Creating a device whose name is taken fails, so nobody else's device is touched. */
static WCHAR UniqueName[40];
static WCHAR InstanceId[MAX_DEVICE_ID_LEN];

static const WCHAR RootId[] = L"HTREE\\ROOT\\0";

static CONFIGRET
Locate(PCWSTR Id, ULONG Flags)
{
    DEVINST Node;

    return CM_Locate_DevNodeW(&Node, (DEVINSTID_W)Id, Flags);
}

static CONFIGRET
GetString(PCWSTR Id, const DEVPROPKEY *Key, PWSTR Buffer)
{
    ULONG Size = MAX_DEVICE_ID_LEN * sizeof(WCHAR);
    DEVPROPTYPE Type = DEVPROP_TYPE_EMPTY;
    DEVINST Node;
    CONFIGRET cr;

    Buffer[0] = UNICODE_NULL;
    cr = CM_Locate_DevNodeW(&Node, (DEVINSTID_W)Id, CM_LOCATE_DEVNODE_PHANTOM);
    if (cr == CR_SUCCESS)
        cr = CM_Get_DevNode_PropertyW(Node, Key, &Type, (PBYTE)Buffer, &Size, 0);
    if (cr == CR_SUCCESS && Type != DEVPROP_TYPE_STRING)
        cr = CR_INVALID_DATA;
    if (cr != CR_SUCCESS)
        Buffer[0] = UNICODE_NULL;
    return cr;
}

static VOID
CheckString(ULONG Line, PCWSTR Id, const DEVPROPKEY *Key, PCWSTR Expected)
{
    WCHAR Value[MAX_DEVICE_ID_LEN];
    CONFIGRET cr = GetString(Id, Key, Value);

    ok_(__FILE__, Line)(cr == CR_SUCCESS && !_wcsicmp(Value, Expected), "%ls: got %ls (0x%lx), expected %ls\n",
                        Id, Value, cr, Expected);
}
#define CheckParent(Id, Expected) CheckString(__LINE__, Id, &DEVPKEY_Device_Parent, Expected)
#define CheckSavedParent(Id, Expected) CheckString(__LINE__, Id, &LiberntDeviceLastParentKey, Expected)

static BOOL
SetSavedParent(PCWSTR Id, PCWSTR Parent)
{
    DEVINST Node;
    CONFIGRET cr;

    cr = CM_Locate_DevNodeW(&Node, (DEVINSTID_W)Id, CM_LOCATE_DEVNODE_PHANTOM);
    if (cr == CR_SUCCESS)
        cr = CM_Set_DevNode_PropertyW(Node, &LiberntDeviceLastParentKey, DEVPROP_TYPE_STRING,
                                      (const BYTE *)Parent, (wcslen(Parent) + 1) * sizeof(WCHAR), 0);
    ok(cr == CR_SUCCESS, "The parent of %ls was not saved, 0x%lx\n", Id, cr);
    return cr == CR_SUCCESS;
}

/* Only devices this test created come here */
static VOID
RemoveLeftover(PCWSTR Id)
{
    DEVINST Node;
    CONFIGRET cr;

    if (!Id[0])
        return;
    cr = CM_Locate_DevNodeW(&Node, (DEVINSTID_W)Id, CM_LOCATE_DEVNODE_PHANTOM);
    if (cr == CR_NO_SUCH_DEVNODE)
        return;
    if (cr == CR_SUCCESS)
        cr = CM_Uninstall_DevNode(Node, 0);
    ok(cr == CR_SUCCESS, "%ls was not cleaned up, 0x%lx\n", Id, cr);
}

/* A device that is not registered is not present. The name is stored only once the device exists. */
static BOOL
CreateAbsentDevice(HDEVINFO Set, PWSTR Id, PCWSTR Suffix, PCWSTR SavedParent)
{
    SP_DEVINFO_DATA Device = { sizeof(Device) };
    WCHAR Name[MAX_DEVICE_ID_LEN];
    CONFIGRET cr;
    BOOL Ret;

    swprintf(Name, ARRAYSIZE(Name), L"ROOT\\%ls%ls\\0000", UniqueName, Suffix);
    Ret = SetupDiCreateDeviceInfoW(Set, Name, &SystemClass, L"LiberNT absent device", NULL, 0, &Device);
    ok(Ret, "SetupDiCreateDeviceInfoW(%ls) failed with 0x%lx\n", Name, GetLastError());
    if (!Ret)
        return FALSE;
    lstrcpynW(Id, Name, MAX_DEVICE_ID_LEN);
    cr = Locate(Id, CM_LOCATE_DEVNODE_NORMAL);
    ok(cr == CR_NO_SUCH_DEVNODE, "%ls: 0x%lx\n", Id, cr);
    return cr == CR_NO_SUCH_DEVNODE && SetSavedParent(Id, SavedParent);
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

/* A present device with the expected name, or NULL */
static HSWDEVICE
CreatePresentDevice(PCWSTR Suffix, PWSTR Id)
{
    static const WCHAR HardwareIds[] = L"LiberNTUninstallTest\0";
    static CREATE_RESULT Create; /* A late callback still finds it */
    static BOOL Late;
    SW_DEVICE_CREATE_INFO Info = { sizeof(Info) };
    WCHAR Expected[MAX_DEVICE_ID_LEN];
    HSWDEVICE Device = NULL;
    BOOL Called;
    HRESULT hr;
    CONFIGRET cr;

    if (Late)
        return NULL;
    ZeroMemory(&Create, sizeof(Create));
    Create.Result = E_PENDING;
    Create.Event = CreateEventW(NULL, FALSE, FALSE, NULL);
    ok(Create.Event != NULL, "CreateEventW failed with %lu\n", GetLastError());
    if (!Create.Event)
        return NULL;

    Info.pszInstanceId = Suffix;
    Info.pszzHardwareIds = HardwareIds;
    Info.pszDeviceDescription = L"LiberNT uninstall test";
    Info.CapabilityFlags = SWDeviceCapabilitiesSilentInstall | SWDeviceCapabilitiesNoDisplayInUI;
    swprintf(Expected, ARRAYSIZE(Expected), L"SWD\\%ls\\%ls", UniqueName, Suffix);

    hr = SwDeviceCreate(UniqueName, RootId, &Info, 0, NULL, CreateCallback, &Create, &Device);
    ok(hr == S_OK, "SwDeviceCreate: 0x%08lx\n", hr);
    if (hr != S_OK)
    {
        CloseHandle(Create.Event);
        return NULL;
    }
    /* From here on there can be something to clean up */
    lstrcpynW(Id, Expected, MAX_DEVICE_ID_LEN);

    Called = WaitForSingleObject(Create.Event, 30000) == WAIT_OBJECT_0;
    ok(Called, "SwDeviceCreate did not call back\n");
    if (Called)
    {
        ok(Create.Result == S_OK, "The device was not created: 0x%08lx\n", Create.Result);
        ok(!_wcsicmp(Create.Id, Expected), "Got the device %ls, expected %ls\n", Create.Id, Expected);
        cr = Locate(Expected, CM_LOCATE_DEVNODE_NORMAL);
        ok(cr == CR_SUCCESS, "%ls is not present, 0x%lx\n", Expected, cr);
        if (Create.Result == S_OK && !_wcsicmp(Create.Id, Expected) && cr == CR_SUCCESS)
        {
            CloseHandle(Create.Event);
            return Device;
        }
    }

    SwDeviceClose(Device);
    if (!Called)
        Called = WaitForSingleObject(Create.Event, 5000) == WAIT_OBJECT_0;
    /* The callback can still come: it keeps its event, and no other device uses the record */
    if (Called)
        CloseHandle(Create.Event);
    else
        Late = TRUE;
    return NULL;
}

static BOOL
ClosePresentDevice(HSWDEVICE Device, PCWSTR Id)
{
    CONFIGRET cr;
    ULONG Tries;

    SwDeviceClose(Device);
    for (Tries = 0; (cr = Locate(Id, CM_LOCATE_DEVNODE_NORMAL)) == CR_SUCCESS && Tries < 100; Tries++)
        Sleep(100);
    ok(cr == CR_NO_SUCH_DEVNODE, "%ls did not leave, 0x%lx\n", Id, cr);
    return cr == CR_NO_SUCH_DEVNODE;
}

/* The parent is saved while the device is present, so nothing is lost when the device leaves unnoticed, with the
 * computer off. Every arrival saves it again. */
static VOID
TestSavedParent(VOID)
{
    WCHAR Id[MAX_DEVICE_ID_LEN] = L"", Missing[MAX_DEVICE_ID_LEN];
    HSWDEVICE Device;

    swprintf(Missing, ARRAYSIZE(Missing), L"ROOT\\%lsMISSING\\0000", UniqueName);

    Device = CreatePresentDevice(L"0001", Id);
    if (!Device)
        goto Cleanup;
    CheckSavedParent(Id, RootId);
    CheckParent(Id, RootId);
    if (!ClosePresentDevice(Device, Id))
        goto Cleanup;
    CheckSavedParent(Id, RootId);
    CheckParent(Id, RootId);

    /* As if the device had been below another parent, which is gone */
    if (!SetSavedParent(Id, Missing))
        goto Cleanup;
    CheckParent(Id, RootId);

    /* As if it had been below another one that the system still knows, and is moved below the root now */
    if (!SetSavedParent(Id, InstanceId))
        goto Cleanup;
    CheckParent(Id, InstanceId);
    Device = CreatePresentDevice(L"0001", Id);
    if (!Device)
        goto Cleanup;
    CheckSavedParent(Id, RootId);
    CheckParent(Id, RootId);
    ClosePresentDevice(Device, Id);

Cleanup:
    RemoveLeftover(Id);
}

static VOID
TestAbsentChildren(HDEVINFO Set)
{
    WCHAR Parent[MAX_DEVICE_ID_LEN] = L"", Child[MAX_DEVICE_ID_LEN] = L"", Grandchild[MAX_DEVICE_ID_LEN] = L"";
    WCHAR Other[MAX_DEVICE_ID_LEN] = L"", Present[MAX_DEVICE_ID_LEN] = L"", Name[MAX_DEVICE_ID_LEN];
    SP_DEVINFO_DATA Device = { sizeof(Device) };
    HSWDEVICE PresentDevice = NULL;
    BOOL Reboot = 7, Ret;
    CONFIGRET cr;

    swprintf(Name, ARRAYSIZE(Name), L"ROOT\\%lsP\\0000", UniqueName);
    Ret = SetupDiCreateDeviceInfoW(Set, Name, &SystemClass, L"LiberNT parent", NULL, 0, &Device);
    ok(Ret, "SetupDiCreateDeviceInfoW(%ls) failed with 0x%lx\n", Name, GetLastError());
    if (!Ret)
        return;
    lstrcpynW(Parent, Name, ARRAYSIZE(Parent));
    Ret = SetupDiCallClassInstaller(DIF_REGISTERDEVICE, Set, &Device);
    ok(Ret, "The parent was not registered, error 0x%lx\n", GetLastError());
    if (!Ret)
        goto Cleanup;

    if (!CreateAbsentDevice(Set, Child, L"C", Parent) ||
        !CreateAbsentDevice(Set, Grandchild, L"G", Child) ||
        !CreateAbsentDevice(Set, Other, L"O", RootId))
    {
        goto Cleanup;
    }
    CheckParent(Child, Parent);
    CheckParent(Grandchild, Child);
    CheckParent(Other, RootId);

    /* A present device is where the device tree has it, whatever was saved */
    PresentDevice = CreatePresentDevice(L"0002", Present);
    if (!PresentDevice || !SetSavedParent(Present, Parent))
        goto Cleanup;
    CheckParent(Present, RootId);

    Ret = DiUninstallDevice(NULL, Set, &Device, 0, &Reboot);
    ok(Ret, "DiUninstallDevice failed with 0x%lx\n", GetLastError());
    cr = Locate(Parent, CM_LOCATE_DEVNODE_PHANTOM);
    ok(cr == CR_NO_SUCH_DEVNODE, "The parent: 0x%lx\n", cr);
    cr = Locate(Child, CM_LOCATE_DEVNODE_PHANTOM);
    ok(cr == CR_NO_SUCH_DEVNODE, "The absent child: 0x%lx\n", cr);
    cr = Locate(Grandchild, CM_LOCATE_DEVNODE_PHANTOM);
    ok(cr == CR_NO_SUCH_DEVNODE, "The child of the absent child: 0x%lx\n", cr);
    cr = Locate(Other, CM_LOCATE_DEVNODE_PHANTOM);
    ok(cr == CR_SUCCESS, "The absent device below another parent: 0x%lx\n", cr);
    cr = Locate(Present, CM_LOCATE_DEVNODE_NORMAL);
    ok(cr == CR_SUCCESS, "The present device below another parent: 0x%lx\n", cr);

Cleanup:
    if (PresentDevice)
        ClosePresentDevice(PresentDevice, Present);
    RemoveLeftover(Present);
    RemoveLeftover(Other);
    RemoveLeftover(Grandchild);
    RemoveLeftover(Child);
    RemoveLeftover(Parent);
}

START_TEST(UninstallDevice)
{
    SP_DEVINFO_DATA Device = { sizeof(Device) };
    BOOL Reboot = 7, Wow64 = FALSE, Ret;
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
    {
        SetupDiDestroyDeviceInfoList(Set);
        return;
    }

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
    if (!Ret)
        goto Cleanup;
    cr = Locate(InstanceId, CM_LOCATE_DEVNODE_PHANTOM);
    ok(cr == CR_SUCCESS, "The registered device is missing, 0x%lx\n", cr);

    TestSavedParent();

    Reboot = 7;
    Ret = DiUninstallDevice(NULL, Set, &Device, 0, &Reboot);
    ok(Ret, "DiUninstallDevice failed with 0x%lx\n", GetLastError());
    ok(Reboot == FALSE, "Reboot %d\n", Reboot);
    cr = Locate(InstanceId, CM_LOCATE_DEVNODE_PHANTOM);
    ok(cr == CR_NO_SUCH_DEVNODE, "The uninstalled device: 0x%lx\n", cr);
    ok(!DiUninstallDevice(NULL, Set, &Device, 0, &Reboot), "The device was uninstalled twice\n");

    TestAbsentChildren(Set);

Cleanup:
    RemoveLeftover(InstanceId);
    SetupDiDestroyDeviceInfoList(Set);
}
