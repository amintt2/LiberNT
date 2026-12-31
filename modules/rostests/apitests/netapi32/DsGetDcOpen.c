/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the list of domain controllers and the names of subnets
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <winsock2.h>
#include <lm.h>
#include <dsgetdc.h>

typedef DWORD (WINAPI *PFN_OPEN)(LPCWSTR, ULONG, LPCWSTR, GUID *, LPCWSTR, ULONG, PHANDLE);
typedef DWORD (WINAPI *PFN_NEXT)(HANDLE, PULONG, LPSOCKET_ADDRESS *, LPWSTR *);
typedef VOID (WINAPI *PFN_CLOSE)(HANDLE);

static void TestList(void)
{
    HMODULE Module = GetModuleHandleW(L"netapi32.dll");
    PFN_OPEN Open = (PFN_OPEN)GetProcAddress(Module, "DsGetDcOpenW");
    PFN_NEXT Next = (PFN_NEXT)GetProcAddress(Module, "DsGetDcNextW");
    PFN_CLOSE Close = (PFN_CLOSE)GetProcAddress(Module, "DsGetDcCloseW");
    LPSOCKET_ADDRESS Addresses;
    LPWSTR Host;
    HANDLE List;
    ULONG Count;
    DWORD Error;

    ok(Open != NULL && Next != NULL && Close != NULL, "A function is not exported\n");
    ok(GetProcAddress(Module, "DsGetDcNextA") != NULL, "DsGetDcNextA is not exported\n");
    if (Open == NULL || Next == NULL || Close == NULL)
        return;

    Error = Open(L"nosuchdomain.invalid", 0, NULL, NULL, NULL, DS_PDC_REQUIRED | DS_GC_SERVER_REQUIRED, &List);
    ok(Error != ERROR_SUCCESS, "Flags that exclude each other are accepted\n");
    if (is_reactos())
    {
        Error = Open(NULL, 0, NULL, NULL, NULL, 0, &List);
        ok(Error == ERROR_INVALID_PARAMETER, "No domain: %lu\n", Error);
    }

    Error = Open(L"nosuchdomain.invalid", 0, NULL, NULL, NULL, 0, &List);
    ok(Error == ERROR_SUCCESS || !is_reactos(), "DsGetDcOpenW: %lu\n", Error);
    if (Error != ERROR_SUCCESS)
        return;
    Host = (LPWSTR)(ULONG_PTR)0x5555;
    Error = Next(List, &Count, &Addresses, &Host);
    ok(Error != ERROR_SUCCESS, "A domain that does not exist has a domain controller\n");
    ok(Host == NULL || !is_reactos(), "Host: %p\n", Host);
    trace("DsGetDcNextW: %lu\n", Error);
    Close(List);
}

START_TEST(DsGetDcOpen)
{
    static const struct
    {
        PCWSTR Name;
        BOOL Valid;
    } Subnets[] =
    {
        {L"10.0.0.0/8", TRUE}, {L"192.168.1.128/25", TRUE}, {L"1.2.3.4/32", TRUE},
        {L"10.0.0.1/8", FALSE}, {L"10.0.0.0", FALSE}, {L"10.0.0.0/33", FALSE}, {L"256.0.0.0/8", FALSE}, {L"", FALSE}
    };
    ULONG Index;
    DWORD Error;

    for (Index = 0; Index < _countof(Subnets); Index++)
    {
        Error = DsValidateSubnetNameW(Subnets[Index].Name);
        ok((Error == NO_ERROR) == Subnets[Index].Valid, "%ls: %lu\n", Subnets[Index].Name, Error);
    }
    ok(DsValidateSubnetNameA("172.16.0.0/12") == NO_ERROR, "ANSI name refused\n");
    ok(DsValidateSubnetNameA("172.17.0.0/12") != NO_ERROR, "ANSI name with host bits accepted\n");
    TestList();
}
