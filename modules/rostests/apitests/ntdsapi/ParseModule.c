/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for the name functions of dsparse.dll
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <rpc.h>
#include <ntdsapi.h>
#include <dsparse.h>

static const PCSTR Names[] =
{
    "DsCrackSpn2A", "DsCrackSpn2W", "DsCrackSpnA", "DsCrackSpnW", "DsCrackUnquotedMangledRdnA",
    "DsCrackUnquotedMangledRdnW", "DsGetRdnW", "DsIsMangledDnA", "DsIsMangledDnW", "DsIsMangledRdnValueA",
    "DsIsMangledRdnValueW", "DsMakeSpnA", "DsMakeSpnW", "DsQuoteRdnValueA", "DsQuoteRdnValueW",
    "DsUnquoteRdnValueA", "DsUnquoteRdnValueW"
};

static void TestSpn(HMODULE Module)
{
    typeof(DsMakeSpnW) *MakeSpn = (void *)GetProcAddress(Module, "DsMakeSpnW");
    typeof(DsCrackSpnW) *CrackSpn = (void *)GetProcAddress(Module, "DsCrackSpnW");
    WCHAR Spn[64], Class[16], Service[32], Instance[32];
    DWORD Length = ARRAYSIZE(Spn), ClassLength = ARRAYSIZE(Class), ServiceLength = ARRAYSIZE(Service);
    DWORD InstanceLength = ARRAYSIZE(Instance), Error;
    USHORT Port = 0;

    if (MakeSpn == NULL || CrackSpn == NULL)
        return;
    Error = MakeSpn(L"http", L"example.org", L"host.example.org", 8080, NULL, &Length, Spn);
    ok(Error == ERROR_SUCCESS, "DsMakeSpnW returned %lu\n", Error);
    ok(wcscmp(Spn, L"http/host.example.org:8080/example.org") == 0, "SPN %ls\n", Spn);
    Error = CrackSpn(Spn, &ClassLength, Class, &ServiceLength, Service, &InstanceLength, Instance, &Port);
    ok(Error == ERROR_SUCCESS, "DsCrackSpnW returned %lu\n", Error);
    ok(wcscmp(Class, L"http") == 0, "Class %ls\n", Class);
    ok(wcscmp(Service, L"example.org") == 0, "Service %ls\n", Service);
    ok(wcscmp(Instance, L"host.example.org") == 0, "Instance %ls\n", Instance);
    ok(Port == 8080, "Port %u\n", Port);
}

static void TestRdn(HMODULE Module)
{
    typeof(DsGetRdnW) *GetRdn = (void *)GetProcAddress(Module, "DsGetRdnW");
    typeof(DsQuoteRdnValueA) *Quote = (void *)GetProcAddress(Module, "DsQuoteRdnValueA");
    static const WCHAR Dn[] = L"dc=corp,dc=fabrikam,dc=com";
    LPCWCH Rest = Dn, Key = NULL, Value = NULL;
    DWORD RestLength = ARRAYSIZE(Dn) - 1, KeyLength = 0, ValueLength = 0, Error, Length;
    CHAR Quoted[16];

    if (GetRdn == NULL || Quote == NULL)
        return;
    Error = GetRdn(&Rest, &RestLength, &Key, &KeyLength, &Value, &ValueLength);
    ok(Error == ERROR_SUCCESS, "DsGetRdnW returned %lu\n", Error);
    ok(Rest == Dn + 7 && RestLength == ARRAYSIZE(Dn) - 8, "Rest at %Id with %lu\n", Rest - Dn, RestLength);
    ok(Key == Dn && KeyLength == 2, "Key at %Id with %lu\n", Key - Dn, KeyLength);
    ok(Value == Dn + 3 && ValueLength == 4, "Value at %Id with %lu\n", Value - Dn, ValueLength);

    Length = ARRAYSIZE(Quoted);
    Error = Quote(3, "a,b", &Length, Quoted);
    ok(Error == ERROR_SUCCESS, "DsQuoteRdnValueA returned %lu\n", Error);
    ok(Length == 4 && memcmp(Quoted, "a\\,b", 4) == 0, "Quoted %.*s\n", (int)Length, Quoted);
}

START_TEST(ParseModule)
{
    HMODULE Module = LoadLibraryW(L"dsparse.dll");
    ULONG i;

    ok(Module != NULL, "dsparse.dll was not loaded: %lu\n", GetLastError());
    if (Module == NULL)
        return;
    for (i = 0; i < ARRAYSIZE(Names); i++)
        ok(GetProcAddress(Module, Names[i]) != NULL, "%s is missing\n", Names[i]);
    TestSpn(Module);
    TestRdn(Module);
    FreeLibrary(Module);
}
