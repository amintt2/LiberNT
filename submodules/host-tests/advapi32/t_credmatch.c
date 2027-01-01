/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Choice and copy of domain credentials
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdlib.h>
#include <string.h>
#include "dll/win32/advapi32/sec/credmatch.c"
#include <hostcheck.h>

static WCHAR Server[] = L"host.corp.example", NetbiosServer[] = L"HOST", Domain[] = L"corp.example";
static WCHAR NetbiosDomain[] = L"CORP", Target[] = L"files", Share[] = L"root\\share";

static void TestOrder(void)
{
    static PCWSTR const Order[] =
    {
        L"*", L"*Session", L"corp\\*", L"Corp.Example\\*", L"*.example", L"*.corp.example",
        L"FILES", L"host", L"HOST.corp.example"
    };
    static PCWSTR const Others[] =
    {
        L"", L"*.", L"*.host.corp.example", L"*.ample", L"*corp.example", L"corp", L"corp\\", L"corp\\**", L"xcorp\\*",
        L"corp.example", L"host.corp", L"host.corp.example.", L"*Sessions", L"**", L"*.other.example", L"file"
    };
    CREDENTIAL_TARGET_INFORMATIONW Info = {Target, NetbiosServer, Server, NetbiosDomain, Domain};
    CREDENTIALW Credentials[_countof(Order) + 1] = {{0}};
    PCREDENTIALW List[_countof(Order) + 1];
    ULONG Index, Count;

    for (Index = 0; Index < _countof(Order); Index++)
    {
        Credentials[Index].Type = CRED_TYPE_DOMAIN_PASSWORD;
        Credentials[Index].TargetName = (PWSTR)Order[Index];
    }
    for (Count = 1; Count <= _countof(Order); Count++)
    {
        for (Index = 0; Index < Count; Index++)
            List[Index] = &Credentials[Index];
        HOST_CHECK(FindDomainCredential(&Info, CRED_TYPE_DOMAIN_PASSWORD, List, Count) == &Credentials[Count - 1]);
        for (Index = 0; Index < Count; Index++)
            List[Index] = &Credentials[Count - 1 - Index];
        HOST_CHECK(FindDomainCredential(&Info, CRED_TYPE_DOMAIN_PASSWORD, List, Count) == &Credentials[Count - 1]);
    }
    HOST_CHECK(FindDomainCredential(&Info, CRED_TYPE_DOMAIN_CERTIFICATE, List, _countof(Order)) == NULL);

    for (Index = 0; Index < _countof(Order); Index++)
        Credentials[Index].Flags = CRED_FLAGS_USERNAME_TARGET;
    HOST_CHECK(FindDomainCredential(&Info, CRED_TYPE_DOMAIN_PASSWORD, List, _countof(Order)) == NULL);

    Credentials[0].Flags = 0;
    List[0] = &Credentials[0];
    for (Index = 0; Index < _countof(Others); Index++)
    {
        Credentials[0].TargetName = (PWSTR)Others[Index];
        HOST_CHECK(FindDomainCredential(&Info, CRED_TYPE_DOMAIN_PASSWORD, List, 1) == NULL);
    }
    Credentials[0].TargetName = NULL;
    HOST_CHECK(FindDomainCredential(&Info, CRED_TYPE_DOMAIN_PASSWORD, List, 1) == NULL);

    Info.TargetName = Share;
    Credentials[0].TargetName = Share;
    Credentials[1].TargetName = Server;
    Credentials[1].Flags = 0;
    List[1] = &Credentials[1];
    HOST_CHECK(FindDomainCredential(&Info, CRED_TYPE_DOMAIN_PASSWORD, List, 2) == &Credentials[0]);

    memset(&Info, 0, sizeof(Info));
    HOST_CHECK(FindDomainCredential(&Info, CRED_TYPE_DOMAIN_PASSWORD, List, 2) == NULL);

    /* A block of its own lets the sanitizer see a read before the name */
    Info.DnsServerName = calloc(2, sizeof(WCHAR));
    Info.DnsServerName[0] = L'x';
    Credentials[0].TargetName = (PWSTR)L"*.example";
    HOST_CHECK(FindDomainCredential(&Info, CRED_TYPE_DOMAIN_PASSWORD, List, 1) == NULL);
    free(Info.DnsServerName);
}

static void TestCopy(void)
{
    static BYTE Blob[] = {1, 2, 3}, Value[] = {9, 8, 7, 6, 5};
    static WCHAR Keyword[] = L"key", User[] = L"corp\\user";
    CREDENTIAL_ATTRIBUTEW Attributes[] = {{Keyword, 0, sizeof(Value), Value}, {NULL, 0, 0, NULL}};
    CREDENTIALW First = {0}, Second = {0};
    const CREDENTIALW *Sources[] = {&First, &Second};
    PCREDENTIALW *Copies;
    SIZE_T Size, Short;

    First.TargetName = Server;
    First.UserName = User;
    First.CredentialBlob = Blob;
    First.CredentialBlobSize = sizeof(Blob);
    First.AttributeCount = 2;
    First.Attributes = Attributes;
    Second.TargetName = Target;
    Second.Comment = Domain;

    Size = PackCredentials(Sources, 2, NULL, 0);
    HOST_CHECK(Size > 2 * (sizeof(PVOID) + sizeof(CREDENTIALW)));
    Copies = malloc(Size);
    HOST_CHECK(PackCredentials(Sources, 2, Copies, Size) == Size);
    HOST_CHECK(Copies[0] != &First && wcscmp(Copies[0]->TargetName, Server) == 0 && Copies[0]->TargetName != Server);
    HOST_CHECK(wcscmp(Copies[0]->UserName, User) == 0 && Copies[0]->Comment == NULL && Copies[0]->TargetAlias == NULL);
    HOST_CHECK(Copies[0]->CredentialBlob != Blob && memcmp(Copies[0]->CredentialBlob, Blob, sizeof(Blob)) == 0);
    HOST_CHECK(Copies[0]->AttributeCount == 2 && Copies[0]->Attributes != Attributes);
    HOST_CHECK(Copies[0]->Attributes[0].Keyword != Keyword && wcscmp(Copies[0]->Attributes[0].Keyword, Keyword) == 0);
    HOST_CHECK(Copies[0]->Attributes[0].Value != Value &&
               memcmp(Copies[0]->Attributes[0].Value, Value, sizeof(Value)) == 0);
    HOST_CHECK(Copies[0]->Attributes[1].Keyword == NULL && Copies[0]->Attributes[1].Value == NULL);
    HOST_CHECK(wcscmp(Copies[1]->Comment, Domain) == 0 && Copies[1]->Attributes == NULL);
    HOST_CHECK((PBYTE)Copies[1]->Comment < (PBYTE)Copies + Size);
    free(Copies);

    for (Short = 2 * sizeof(PVOID); Short < Size; Short += sizeof(PVOID))
    {
        Copies = malloc(Short);
        HOST_CHECK(PackCredentials(Sources, 2, Copies, Short) == Size);
        free(Copies);
    }
}

int main(void)
{
    TestOrder();
    TestCopy();
    return HOST_CHECK_DONE();
}
