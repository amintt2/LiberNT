/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Driver install parameters set by an installer
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <windows.h>
#include <initguid.h>
#include <devguid.h>
#include <setupapi.h>

static const CHAR TestInf[] =
    "[Version]\r\n"
    "Signature=\"$Windows NT$\"\r\n"
    "Class=Mouse\r\n"
    "ClassGuid={4d36e96f-e325-11ce-bfc1-08002be10318}\r\n"
    "Provider=LiberNT\r\n"
    "DriverVer=01/01/2026,1.0.0.0\r\n"
    "[Manufacturer]\r\n"
    "LiberNT=Models\r\n"
    "[Models]\r\n"
    "\"Best driver\"=Inst,ROOT\\LNTDRVPARAMS\r\n"
    "\"Other driver\"=Inst,ROOT\\LNTDRVOTHER,ROOT\\LNTDRVPARAMS\r\n"
    "[Inst]\r\n";

/* A directory that did not exist before, so nothing in it belongs to anyone else */
static BOOL
CreateTestDirectory(PWSTR Directory, PWSTR InfPath)
{
    WCHAR Temp[MAX_PATH - 64];
    LARGE_INTEGER Counter;
    DWORD Length = GetTempPathW(ARRAYSIZE(Temp), Temp);

    if (!Length || Length >= ARRAYSIZE(Temp))
        return FALSE;
    QueryPerformanceCounter(&Counter);
    wsprintfW(Directory, L"%slnt%08lx%08lx", Temp, GetCurrentProcessId(), Counter.LowPart);
    wsprintfW(InfPath, L"%s\\test.inf", Directory);
    return CreateDirectoryW(Directory, NULL);
}

static BOOL
SelectedIs(HDEVINFO Set, PSP_DEVINFO_DATA Device, PCWSTR Description)
{
    SP_DRVINFO_DATA_W Driver = { sizeof(Driver) };

    return SetupDiSelectBestCompatDrv(Set, Device) && SetupDiGetSelectedDriverW(Set, Device, &Driver) &&
           !lstrcmpW(Driver.Description, Description);
}

static VOID
TestParams(HDEVINFO Set, PSP_DEVINFO_DATA Device)
{
    SP_DRVINFO_DATA_W Driver = { sizeof(Driver) }, Best = { 0 };
    SP_DRVINFO_DATA_A DriverA;
    SP_DRVINSTALL_PARAMS Params = { sizeof(Params) }, Read = { sizeof(Read) };
    DWORD Index, Flags;
    BOOL Ret;

    for (Index = 0; SetupDiEnumDriverInfoW(Set, Device, SPDIT_COMPATDRIVER, Index, &Driver); Index++)
    {
        if (!lstrcmpW(Driver.Description, L"Best driver"))
            Best = Driver;
    }
    ok(Index == 2 && Best.cbSize, "%lu drivers, best %s\n", Index, wine_dbgstr_w(Best.Description));
    if (!Best.cbSize)
        return;
    ok(SelectedIs(Set, Device, L"Best driver"), "Before the change another driver is selected\n");

    Ret = SetupDiGetDriverInstallParamsW(Set, Device, &Best, &Params);
    ok(Ret, "SetupDiGetDriverInstallParamsW: 0x%lx\n", GetLastError());
    Flags = Params.Flags;
    Params.Flags = Flags | DNF_BAD_DRIVER | DNF_INET_DRIVER;
    Params.PrivateData = 0x1234;
    Ret = SetupDiSetDriverInstallParamsW(Set, Device, &Best, &Params);
    ok(Ret, "SetupDiSetDriverInstallParamsW: 0x%lx\n", GetLastError());
    Ret = SetupDiGetDriverInstallParamsW(Set, Device, &Best, &Read);
    ok(Ret && Read.PrivateData == 0x1234, "Private data 0x%lx\n", (ULONG)Read.PrivateData);
    ok(Read.Flags == (Flags | DNF_BAD_DRIVER), "Flags 0x%lx, expected 0x%lx\n", Read.Flags, Flags | DNF_BAD_DRIVER);
    ok(SelectedIs(Set, Device, L"Other driver"), "The bad driver is still selected\n");

    memset(&DriverA, 0, sizeof(DriverA));
    DriverA.cbSize = sizeof(DriverA);
    DriverA.DriverType = SPDIT_COMPATDRIVER;
    DriverA.Reserved = Best.Reserved;
    Params.Flags = Flags;
    Ret = SetupDiSetDriverInstallParamsA(Set, Device, &DriverA, &Params);
    ok(Ret, "SetupDiSetDriverInstallParamsA: 0x%lx\n", GetLastError());
    ok(SelectedIs(Set, Device, L"Best driver"), "The cleared flag has no effect\n");

    Params.cbSize--;
    SetLastError(0xdeadbeef);
    Ret = SetupDiSetDriverInstallParamsW(Set, Device, &Best, &Params);
    ok(!Ret && GetLastError() == ERROR_INVALID_USER_BUFFER, "Bad size: ret %d error 0x%lx\n", Ret, GetLastError());
    Params.cbSize++;
    Best.Reserved = (ULONG_PTR)&Best;
    ok(!SetupDiSetDriverInstallParamsW(Set, Device, &Best, &Params), "A driver outside the list was accepted\n");
}

START_TEST(DriverInstallParams)
{
    static const WCHAR HardwareId[] = L"ROOT\\LNTDRVPARAMS\0";
    SP_DEVINSTALL_PARAMS_W InstallParams = { sizeof(InstallParams) };
    SP_DEVINFO_DATA Device = { sizeof(Device) };
    WCHAR Directory[MAX_PATH], Path[MAX_PATH];
    DWORD Written = 0;
    HANDLE File;
    HDEVINFO Set;
    BOOL Ret;

    Ret = CreateTestDirectory(Directory, Path);
    ok(Ret, "The directory was not created, error %lu\n", GetLastError());
    if (!Ret)
        return;
    File = CreateFileW(Path, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    ok(File != INVALID_HANDLE_VALUE, "The INF was not created, error %lu\n", GetLastError());
    if (File == INVALID_HANDLE_VALUE)
        goto Cleanup;
    Ret = WriteFile(File, TestInf, sizeof(TestInf) - 1, &Written, NULL) && Written == sizeof(TestInf) - 1;
    ok(Ret, "The INF was not written, error %lu\n", GetLastError());
    CloseHandle(File);
    if (!Ret)
        goto Cleanup;

    Set = SetupDiCreateDeviceInfoList(&GUID_DEVCLASS_MOUSE, NULL);
    ok(Set != INVALID_HANDLE_VALUE, "SetupDiCreateDeviceInfoList: 0x%lx\n", GetLastError());
    if (Set == INVALID_HANDLE_VALUE)
        goto Cleanup;
    Ret = SetupDiCreateDeviceInfoW(Set, L"ROOT\\LNTDRVPARAMS\\0000", &GUID_DEVCLASS_MOUSE, NULL, NULL, 0, &Device) &&
          SetupDiSetDeviceRegistryPropertyW(Set, &Device, SPDRP_HARDWAREID, (const BYTE *)HardwareId, sizeof(HardwareId)) &&
          SetupDiGetDeviceInstallParamsW(Set, &Device, &InstallParams);
    ok(Ret, "The device was not prepared, error 0x%lx\n", GetLastError());
    if (Ret)
    {
        InstallParams.Flags |= DI_ENUMSINGLEINF;
        lstrcpyW(InstallParams.DriverPath, Path);
        Ret = SetupDiSetDeviceInstallParamsW(Set, &Device, &InstallParams) &&
              SetupDiBuildDriverInfoList(Set, &Device, SPDIT_COMPATDRIVER);
        ok(Ret, "The driver list was not built, error 0x%lx\n", GetLastError());
        if (Ret)
            TestParams(Set, &Device);
    }
    SetupDiDestroyDeviceInfoList(Set);

Cleanup:
    DeleteFileW(Path);
    ok(RemoveDirectoryW(Directory), "The directory was not removed, error %lu\n", GetLastError());
}
