/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     INF version information, signature checks and WMI security
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <windows.h>
#include <sddl.h>
#include <setupapi.h>

#define SECURITY_KEY L"SYSTEM\\CurrentControlSet\\Control\\WMI\\Security"
#define FIRST_CLASS L"6c1ab7f0-5f0e-4b57-9d0c-3f0a5b0c7e01"
#define SECOND_CLASS L"6c1ab7f0-5f0e-4b57-9d0c-3f0a5b0c7e02"

static const CHAR TestInf[] =
    "[Version]\r\n"
    "Signature=\"$Windows NT$\"\r\n"
    "Class=System\r\n"
    "Provider=%Lnt%\r\n"
    "DriverVer=01/02/2026,1.2.3.4\r\n"
    "[Test.WMI]\r\n"
    "WMIInterface={6c1ab7f0-5f0e-4b57-9d0c-3f0a5b0c7e01},,First\r\n"
    "WMIInterface={6c1ab7f0-5f0e-4b57-9d0c-3f0a5b0c7e02},Twice\r\n"
    "[Clobber.WMI]\r\n"
    "WMIInterface={6c1ab7f0-5f0e-4b57-9d0c-3f0a5b0c7e01},1,Second\r\n"
    "[Bad.WMI]\r\n"
    "WMIInterface={not-a-guid},,First\r\n"
    "[First]\r\n"
    "Security=\"O:BAG:BAD:(A;;0x120fff;;;BA)\"\r\n"
    "[Second]\r\n"
    "Security=\"O:BAG:BAD:(A;;0x120fff;;;SY)\"\r\n"
    "[Twice]\r\n"
    "Security=\"O:BAG:BAD:(A;;0x120fff;;;BA)\"\r\n"
    "Security=\"O:BAG:BAD:(A;;0x120fff;;;SY)\"\r\n"
    "[Strings]\r\n"
    "Lnt=\"LiberNT tests\"\r\n";

static const CHAR CatalogInf[] =
    "[Version]\r\n"
    "Signature=\"$Windows NT$\"\r\n"
    "CatalogFile=lntmissing.cat\r\n";

static BOOL
WriteInf(PCWSTR Path, PCSTR Text)
{
    DWORD Written = 0, Length = lstrlenA(Text);
    HANDLE File = CreateFileW(Path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);

    if (File == INVALID_HANDLE_VALUE)
        return FALSE;
    WriteFile(File, Text, Length, &Written, NULL);
    CloseHandle(File);
    return Written == Length;
}

static VOID
TestVersion(PCWSTR Path)
{
    static const WCHAR Keys[] = L"Signature\0Class\0Provider\0DriverVer\0";
    BYTE Buffer[FIELD_OFFSET(SP_INF_INFORMATION, VersionData) + 2 * MAX_PATH * sizeof(WCHAR)];
    PSP_INF_INFORMATION Info = (PSP_INF_INFORMATION)Buffer;
    WCHAR Value[128];
    CHAR ValueA[128];
    DWORD Size = 0;
    BOOL Ret;

    Ret = SetupGetInfInformationW(Path, INFINFO_INF_NAME_IS_ABSOLUTE, Info, sizeof(Buffer), NULL);
    ok(Ret, "SetupGetInfInformationW: 0x%lx\n", GetLastError());
    if (!Ret)
        return;

    Ret = SetupQueryInfVersionInformationW(Info, 0, L"Provider", NULL, 0, &Size);
    ok(Ret && Size == sizeof("LiberNT tests"), "Size only: ret %d size %lu error 0x%lx\n", Ret, Size, GetLastError());
    SetLastError(0xdeadbeef);
    Ret = SetupQueryInfVersionInformationW(Info, 0, L"Provider", Value, Size - 1, NULL);
    ok(!Ret && GetLastError() == ERROR_INSUFFICIENT_BUFFER, "Short buffer: ret %d error 0x%lx\n", Ret, GetLastError());
    Ret = SetupQueryInfVersionInformationW(Info, 0, L"Provider", Value, Size, NULL);
    ok(Ret && !lstrcmpW(Value, L"LiberNT tests"), "Provider %s\n", wine_dbgstr_w(Value));
    Ret = SetupQueryInfVersionInformationA(Info, 0, "DriverVer", ValueA, sizeof(ValueA), &Size);
    ok(Ret && !strcmp(ValueA, "01/02/2026,1.2.3.4") && Size == strlen(ValueA) + 1, "DriverVer %s, size %lu\n", ValueA, Size);
    Ret = SetupQueryInfVersionInformationW(Info, 0, NULL, Value, ARRAYSIZE(Value), &Size);
    ok(Ret && Size == ARRAYSIZE(Keys) && !memcmp(Value, Keys, sizeof(Keys)), "Keys: ret %d size %lu first %s\n", Ret, Size,
       wine_dbgstr_w(Value));
    ok(!SetupQueryInfVersionInformationW(Info, 0, L"NoSuchKey", Value, ARRAYSIZE(Value), NULL), "Missing key found\n");
    SetLastError(0xdeadbeef);
    Ret = SetupQueryInfVersionInformationW(Info, Info->InfCount, L"Provider", Value, ARRAYSIZE(Value), NULL);
    ok(!Ret && GetLastError() == ERROR_INVALID_PARAMETER, "Index out of range: ret %d error 0x%lx\n", Ret, GetLastError());
}

static VOID
TestUnsigned(PCWSTR Path)
{
    SP_INF_SIGNER_INFO_W Signer;
    BOOL Ret;

    memset(&Signer, 0, sizeof(Signer));
    Signer.cbSize = sizeof(Signer);
    SetLastError(0xdeadbeef);
    Ret = SetupVerifyInfFileW(Path, NULL, &Signer);
    ok(!Ret && GetLastError() == ERROR_NO_CATALOG_FOR_OEM_INF, "No catalog named: ret %d error 0x%lx\n", Ret,
       GetLastError());

    Signer.cbSize = 4;
    SetLastError(0xdeadbeef);
    Ret = SetupVerifyInfFileW(Path, NULL, &Signer);
    ok(!Ret && GetLastError() == ERROR_INVALID_USER_BUFFER, "Bad size: ret %d error 0x%lx\n", Ret, GetLastError());

    Signer.cbSize = sizeof(Signer);
    ok(WriteInf(Path, CatalogInf), "The INF was not written\n");
    ok(!SetupVerifyInfFileW(Path, NULL, &Signer), "Verified without its catalog\n");
    ok(!Signer.DigitalSigner[0], "Signer %s\n", wine_dbgstr_w(Signer.DigitalSigner));
}

static BOOL
HasSecurity(PCWSTR Class, PCWSTR Trustee)
{
    BYTE Descriptor[512];
    DWORD Size = sizeof(Descriptor);
    PWSTR Text = NULL;
    BOOL Found;

    if (RegGetValueW(HKEY_LOCAL_MACHINE, SECURITY_KEY, Class, RRF_RT_REG_BINARY, NULL, Descriptor, &Size) != ERROR_SUCCESS)
        return FALSE;
    if (!ConvertSecurityDescriptorToStringSecurityDescriptorW(Descriptor, SDDL_REVISION_1, DACL_SECURITY_INFORMATION, &Text, NULL))
        return FALSE;
    Found = wcsstr(Text, Trustee) != NULL;
    LocalFree(Text);
    return Found;
}

static VOID
DeleteSecurity(VOID)
{
    HKEY Key;

    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, SECURITY_KEY, 0, KEY_SET_VALUE, &Key) != ERROR_SUCCESS)
        return;
    RegDeleteValueW(Key, FIRST_CLASS);
    RegDeleteValueW(Key, SECOND_CLASS);
    RegCloseKey(Key);
}

static VOID
TestWmi(PCWSTR Path)
{
    HINF Inf = SetupOpenInfFileW(Path, NULL, INF_STYLE_WIN4, NULL);
    BOOL Ret;

    ok(Inf != INVALID_HANDLE_VALUE, "SetupOpenInfFileW: 0x%lx\n", GetLastError());
    if (Inf == INVALID_HANDLE_VALUE)
        return;
    DeleteSecurity();

    Ret = SetupConfigureWmiFromInfSectionW(Inf, L"Test.WMI", 0);
    ok(Ret, "SetupConfigureWmiFromInfSectionW: 0x%lx\n", GetLastError());
    ok(HasSecurity(FIRST_CLASS, L";;;BA)"), "The security of the first class is missing\n");
    ok(!HasSecurity(SECOND_CLASS, L";;;"), "A class with two Security entries got one\n");

    Ret = SetupConfigureWmiFromInfSectionA(Inf, "Clobber.WMI", 0);
    ok(Ret && HasSecurity(FIRST_CLASS, L";;;SY)"), "The clobber flag of the line: ret %d error 0x%lx\n", Ret, GetLastError());
    Ret = SetupConfigureWmiFromInfSectionW(Inf, L"Test.WMI", 0);
    ok(Ret && HasSecurity(FIRST_CLASS, L";;;SY)"), "Existing security was replaced, ret %d\n", Ret);
    Ret = SetupConfigureWmiFromInfSectionW(Inf, L"Test.WMI", SCWMI_CLOBBER_SECURITY);
    ok(Ret && HasSecurity(FIRST_CLASS, L";;;BA)"), "Existing security was kept, ret %d\n", Ret);

    ok(!SetupConfigureWmiFromInfSectionW(Inf, L"Bad.WMI", 0), "Invalid GUID accepted\n");
    SetLastError(0xdeadbeef);
    Ret = SetupConfigureWmiFromInfSectionW(Inf, L"Missing.WMI", 0);
    ok(!Ret && GetLastError() == ERROR_SECTION_NOT_FOUND, "Missing section: ret %d error 0x%lx\n", Ret, GetLastError());

    DeleteSecurity();
    SetupCloseInfFile(Inf);
}

START_TEST(InfVersionSecurity)
{
    WCHAR Path[MAX_PATH];

    GetTempPathW(ARRAYSIZE(Path), Path);
    lstrcatW(Path, L"lntversion.inf");
    ok(WriteInf(Path, TestInf), "The INF was not written, error %lu\n", GetLastError());
    TestVersion(Path);
    TestWmi(Path);
    TestUnsigned(Path);
    DeleteFileW(Path);
}
