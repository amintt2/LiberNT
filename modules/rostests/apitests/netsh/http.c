/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the IP listen list of the http context of netsh
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <stdio.h>
#include <string.h>
#include <winnls.h>
#include <disposable.h>

#define LIST_HEADER "\r\nIP addresses present in the IP listen list:\r\n" \
                    "-------------------------------------------\r\n\r\n"
#define ENTRY "    127.0.0.9\r\n"

DWORD RunNetsh(PCWSTR Arguments, PCSTR Input, PSTR Output, DWORD OutputSize);

static CHAR Output[16 * 1024];

static BOOL
IsListed(VOID)
{
    DWORD Result;

    Result = RunNetsh(L"http show iplisten", "", Output, sizeof(Output));
    ok(Result == 0, "netsh http show iplisten returned %lu\n", Result);
    ok(!strncmp(Output, LIST_HEADER, strlen(LIST_HEADER)), "netsh http show iplisten printed '%s'\n", Output);
    return strstr(Output, ENTRY) != NULL;
}

START_TEST(http)
{
    DWORD Result;
    BOOL Listed;

    if (PRIMARYLANGID(GetUserDefaultUILanguage()) != LANG_ENGLISH)
    {
        skip("The output check needs an English user interface\n");
        return;
    }
    Listed = IsListed();
    Result = RunNetsh(L"http add iplisten ipaddress=nowhere", "", Output, sizeof(Output));
    ok(Result == 1, "A wrong address returned %lu\n", Result);

    if (!IsDisposableMachine())
        return;
    if (Listed)
    {
        skip("The address is already listed\n");
        return;
    }
    Result = RunNetsh(L"http add iplisten ipaddress=127.0.0.9", "", Output, sizeof(Output));
    if (strstr(Output, "Error: 5\r\n"))
    {
        skip("No administrator rights\n");
        return;
    }
    ok(Result == 0, "add returned %lu\n", Result);
    ok(!strcmp(Output, "\r\nIP address successfully added\r\n\r\n"), "add printed '%s'\n", Output);
    if (Result)
        return;
    ok(IsListed(), "The address is not listed\n");
    Result = RunNetsh(L"http add iplisten 127.0.0.9", "", Output, sizeof(Output));
    ok(Result == 1, "The second add returned %lu\n", Result);
    ok(strstr(Output, "IP address add failed, Error: 183\r\n") != NULL, "The second add printed '%s'\n", Output);

    Result = RunNetsh(L"http delete iplisten ipaddress=127.0.0.9", "", Output, sizeof(Output));
    ok(Result == 0, "delete returned %lu\n", Result);
    ok(!strcmp(Output, "\r\nIP address successfully deleted\r\n\r\n"), "delete printed '%s'\n", Output);
    ok(!IsListed(), "The address is still listed\n");
}
