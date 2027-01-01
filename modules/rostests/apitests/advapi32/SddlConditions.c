/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test conditions and object types in the text of security descriptors
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include <sddl.h>

#define GUID_ONE L"23456789-2345-6789-0203-040506070809"
#define GUID_TWO L"12345678-1234-5678-0102-030405060708"

static const BYTE TitleCondition[] =
{
    'a', 'r', 't', 'x', 0xf8, 10, 0, 0, 0, 'T', 0, 'i', 0, 't', 0, 'l', 0, 'e', 0,
    0x10, 4, 0, 0, 0, 'V', 0, 'P', 0, 0x80, 0, 0, 0
};

static PSECURITY_DESCRIPTOR Convert(PCWSTR Text)
{
    PSECURITY_DESCRIPTOR Descriptor = NULL;

    SetLastError(0xdeadbeef);
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(Text, SDDL_REVISION_1, &Descriptor, NULL))
        return NULL;
    ok(IsValidSecurityDescriptor(Descriptor), "%ls: invalid descriptor\n", Text);
    return Descriptor;
}

static PACL GetDacl(PSECURITY_DESCRIPTOR Descriptor)
{
    BOOL Present, Defaulted;
    PACL Dacl = NULL;

    ok(GetSecurityDescriptorDacl(Descriptor, &Present, &Dacl, &Defaulted) && Present && Dacl, "No DACL\n");
    return Dacl;
}

static PVOID GetOnlyAce(PACL Acl)
{
    PVOID Ace = NULL;

    ok(Acl->AceCount == 1, "%u entries\n", Acl->AceCount);
    ok(GetAce(Acl, 0, &Ace) && Ace != NULL, "GetAce: %lu\n", GetLastError());
    return Ace;
}

static void TestRoundTrip(void)
{
    static const PCWSTR Texts[] =
    {
        L"D:(XA;;GA;;;WD;(@User.Title==\"PM\"))",
        L"D:(XD;OICI;FX;;;BA;(Member_of {SID(BA), SID(WD)}))",
        L"D:(OA;;CC;" GUID_ONE L";;WD)",
        L"D:(OD;;CC;;" GUID_TWO L";WD)",
        L"D:(XA;;GA;;;WD;(@User.Title==\"A:B\"))",
        L"D:(OA;;CC;" GUID_ONE L";" GUID_TWO L";WD)(A;;GR;;;BA)",
    };
    PSECURITY_DESCRIPTOR Descriptor;
    PWSTR Text;
    ULONG i;

    for (i = 0; i < ARRAYSIZE(Texts); i++)
    {
        Descriptor = Convert(Texts[i]);
        ok(Descriptor != NULL, "%ls: error %lu\n", Texts[i], GetLastError());
        if (Descriptor == NULL)
            continue;
        Text = NULL;
        ok(ConvertSecurityDescriptorToStringSecurityDescriptorW(Descriptor, SDDL_REVISION_1, DACL_SECURITY_INFORMATION,
                                                                &Text, NULL), "%ls: error %lu\n", Texts[i],
           GetLastError());
        ok(Text != NULL && _wcsicmp(Text, Texts[i]) == 0, "%ls became %ls\n", Texts[i], Text);
        LocalFree(Text);
        LocalFree(Descriptor);
    }
}

static void TestLayout(void)
{
    PSECURITY_DESCRIPTOR Descriptor;
    PACCESS_ALLOWED_CALLBACK_ACE Ace;
    PACCESS_ALLOWED_OBJECT_ACE ObjectAce;
    ULONG SidLength;
    PACL Dacl;

    Descriptor = Convert(L"D:(XA;;0x1;;;WD;(Title==\"VP\"))");
    ok(Descriptor != NULL, "Error %lu\n", GetLastError());
    if (Descriptor != NULL && (Dacl = GetDacl(Descriptor)) != NULL && (Ace = GetOnlyAce(Dacl)) != NULL)
    {
        SidLength = GetLengthSid(&Ace->SidStart);
        ok(Dacl->AclRevision == ACL_REVISION, "Revision %u\n", Dacl->AclRevision);
        ok(Ace->Header.AceType == ACCESS_ALLOWED_CALLBACK_ACE_TYPE, "Type %u\n", Ace->Header.AceType);
        ok(Ace->Header.AceSize == FIELD_OFFSET(ACCESS_ALLOWED_CALLBACK_ACE, SidStart) + SidLength +
           sizeof(TitleCondition), "Size %u\n", Ace->Header.AceSize);
        ok(memcmp((PBYTE)&Ace->SidStart + SidLength, TitleCondition, sizeof(TitleCondition)) == 0, "Wrong bytes\n");
    }
    LocalFree(Descriptor);

    Descriptor = Convert(L"D:(OA;;0x1;" GUID_ONE L";;WD)");
    ok(Descriptor != NULL, "Error %lu\n", GetLastError());
    if (Descriptor != NULL && (Dacl = GetDacl(Descriptor)) != NULL && (ObjectAce = GetOnlyAce(Dacl)) != NULL)
    {
        ok(Dacl->AclRevision == ACL_REVISION_DS, "Revision %u\n", Dacl->AclRevision);
        ok(ObjectAce->Header.AceType == ACCESS_ALLOWED_OBJECT_ACE_TYPE, "Type %u\n", ObjectAce->Header.AceType);
        ok(ObjectAce->Flags == ACE_OBJECT_TYPE_PRESENT, "Flags %#lx\n", ObjectAce->Flags);
        ok(ObjectAce->ObjectType.Data1 == 0x23456789, "Object type %#lx\n", ObjectAce->ObjectType.Data1);
    }
    LocalFree(Descriptor);
}

static void TestQuotedColon(void)
{
    static const PCWSTR Texts[] =
    {
        L"D:(XA;;0x1;;;WD;(Title=={\"A:B\"}))S:(AU;SAFA;0x1;;;WD)",
        L"D:(XA;;0x1;;;WD;(Title==\"):S:(\"))S:(AU;SAFA;0x1;;;WD)",
    };
    PSECURITY_DESCRIPTOR Descriptor;
    PACL Dacl, Sacl;
    PACE_HEADER Ace;
    BOOL Present, Defaulted;
    ULONG i;

    for (i = 0; i < ARRAYSIZE(Texts); i++)
    {
        Descriptor = Convert(Texts[i]);
        ok(Descriptor != NULL, "%ls: error %lu\n", Texts[i], GetLastError());
        if (Descriptor == NULL)
            continue;
        if ((Dacl = GetDacl(Descriptor)) != NULL && (Ace = GetOnlyAce(Dacl)) != NULL)
            ok(Ace->AceType == ACCESS_ALLOWED_CALLBACK_ACE_TYPE, "Type %u\n", Ace->AceType);
        Sacl = NULL;
        ok(GetSecurityDescriptorSacl(Descriptor, &Present, &Sacl, &Defaulted) && Present && Sacl != NULL,
           "%ls: no SACL\n", Texts[i]);
        if (Sacl != NULL && (Ace = GetOnlyAce(Sacl)) != NULL)
            ok(Ace->AceType == SYSTEM_AUDIT_ACE_TYPE, "Type %u\n", Ace->AceType);
        LocalFree(Descriptor);
    }
}

static void TestInvalid(void)
{
    static const PCWSTR Texts[] =
    {
        L"D:(XA;;GA;;;WD;(@User.Title==))", L"D:(XA;;GA;;;WD;(a==1)", L"D:(XA;;GA;;;WD;a==1)", L"D:(A;;GA;;;WD;(a==1))",
        L"D:(OA;;CC;23456789;;WD)", L"D:(OA;;CC;" GUID_ONE L"0;;WD)", L"D::", L"O::",
    };
    PSECURITY_DESCRIPTOR Descriptor;
    ULONG i;

    for (i = 0; i < ARRAYSIZE(Texts); i++)
    {
        Descriptor = Convert(Texts[i]);
        ok(Descriptor == NULL, "%ls was accepted\n", Texts[i]);
        ok(GetLastError() != 0xdeadbeef, "%ls: no error\n", Texts[i]);
        LocalFree(Descriptor);
    }
}

static void TestAddConditionalAce(void)
{
    ULONG SidBuffer[SECURITY_MAX_SID_SIZE / sizeof(ULONG)], AclBuffer[128];
    WCHAR Good[] = L"(Title==\"VP\")", Colon[] = L"(Title=={\"A:B\"})", Bad[] = L"a==";
    WCHAR Injected[][32] = { L"a) )(A;;GA;;;WD", L"a))S:(XA;;GA;;;WD;(b", L"a))D:(XA;;GA;;;WD;(b" };
    ULONG i;
    DWORD Size = sizeof(SidBuffer), Length = 0;
    PACCESS_ALLOWED_CALLBACK_ACE Ace;
    PACL Acl = (PACL)AclBuffer;

    ok(CreateWellKnownSid(WinWorldSid, NULL, SidBuffer, &Size), "Error %lu\n", GetLastError());
    ok(InitializeAcl(Acl, sizeof(AclBuffer), ACL_REVISION), "Error %lu\n", GetLastError());
    ok(!AddConditionalAce(Acl, ACL_REVISION, 0, ACCESS_ALLOWED_CALLBACK_ACE_TYPE, 1, SidBuffer, Bad, &Length),
       "A bad condition was accepted\n");
    for (i = 0; i < ARRAYSIZE(Injected); i++)
        ok(!AddConditionalAce(Acl, ACL_REVISION, 0, ACCESS_ALLOWED_CALLBACK_ACE_TYPE, 1, SidBuffer, Injected[i],
                              &Length), "%ls was accepted\n", Injected[i]);
    ok(Acl->AceCount == 0, "%u entries\n", Acl->AceCount);
    ok(AddConditionalAce(Acl, ACL_REVISION, 0, ACCESS_ALLOWED_CALLBACK_ACE_TYPE, 1, SidBuffer, Good, &Length),
       "Error %lu\n", GetLastError());
    Ace = GetOnlyAce(Acl);
    if (Ace != NULL)
        ok(memcmp((PBYTE)&Ace->SidStart + GetLengthSid(SidBuffer), TitleCondition, sizeof(TitleCondition)) == 0,
           "Wrong bytes\n");
    ok(AddConditionalAce(Acl, ACL_REVISION, 0, ACCESS_ALLOWED_CALLBACK_ACE_TYPE, 1, SidBuffer, Colon, &Length),
       "A quoted colon: error %lu\n", GetLastError());
    ok(Acl->AceCount == 2, "%u entries\n", Acl->AceCount);
}

START_TEST(SddlConditions)
{
    TestRoundTrip();
    TestLayout();
    TestQuotedColon();
    TestInvalid();
    TestAddConditionalAce();
}
