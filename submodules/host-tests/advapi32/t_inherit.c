/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Source of inherited access control entries
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdlib.h>
#include <string.h>
#include "dll/win32/ntmarta/inherit.c"
#include <hostcheck.h>

#define OI OBJECT_INHERIT_ACE
#define CI CONTAINER_INHERIT_ACE
#define NP NO_PROPAGATE_INHERIT_ACE
#define IO INHERIT_ONLY_ACE
#define ID INHERITED_ACE

typedef struct _TEST_ACE
{
    ACE_HEADER Header;
    ACCESS_MASK Mask;
    BYTE Data[64];
} TEST_ACE;

static SID World = {1, 1, {SECURITY_WORLD_SID_AUTHORITY}, {0}}, User = {1, 1, {SECURITY_NT_AUTHORITY}, {500}};
static SID Creator = {1, 1, {SECURITY_CREATOR_SID_AUTHORITY}, {0}};
static SID CreatorTeam = {1, 1, {SECURITY_CREATOR_SID_AUTHORITY}, {1}};
static GENERIC_MAPPING Mapping = {0x120089, 0x120116, 0x1200a0, 0x1f01ff};

UINT AccpGetAceStructureSize(PACE_HEADER Ace)
{
    return Ace->AceType == ACCESS_ALLOWED_OBJECT_ACE_TYPE ? 28 : Ace->AceType < 4 || Ace->AceType == 9 ? 8 : 0;
}

DWORD WINAPI GetSidLengthRequired(UCHAR Count) { return 8 + 4 * Count; }
BOOL WINAPI IsValidSid(PSID Sid) { return ((SID *)Sid)->Revision == 1 && ((SID *)Sid)->SubAuthorityCount <= 15; }
BOOL WINAPI EqualSid(PSID First, PSID Second)
{
    return ((SID *)First)->SubAuthorityCount == ((SID *)Second)->SubAuthorityCount &&
           memcmp(First, Second, 8 + 4 * ((SID *)First)->SubAuthorityCount) == 0;
}
VOID NTAPI RtlMapGenericMask(PACCESS_MASK Mask, PGENERIC_MAPPING Map)
{
    if (*Mask & GENERIC_READ) *Mask |= Map->GenericRead;
    if (*Mask & GENERIC_ALL) *Mask |= Map->GenericAll;
    *Mask &= 0x0fffffff;
}

DWORD WINAPI GetLastError(VOID) { return 0; }
HLOCAL WINAPI LocalAlloc(UINT Flags, SIZE_T Size) { return malloc(Size); }
HLOCAL WINAPI LocalFree(HLOCAL Memory) { free(Memory); return NULL; }
BOOL WINAPI IsValidAcl(PACL Acl) { return TRUE; }
BOOL WINAPI GetAce(PACL Acl, DWORD Index, LPVOID *Ace) { return FALSE; }
DWORD WINAPI GetFullPathNameW(LPCWSTR Name, DWORD Length, LPWSTR Buffer, LPWSTR *Part) { return 0; }
BOOL WINAPI GetSecurityDescriptorControl(PSECURITY_DESCRIPTOR Sd, PSECURITY_DESCRIPTOR_CONTROL Control,
                                         LPDWORD Revision)
{
    return FALSE;
}
DWORD WINAPI AccFreeIndexArray(PINHERITED_FROMW Array, USHORT Count, PFN_OBJECT_MGR_FUNCTS Functions) { return 0; }
DWORD WINAPI AccRewriteGetNamedRights(LPWSTR Name, SE_OBJECT_TYPE Type, SECURITY_INFORMATION Info, PSID *Owner,
                                      PSID *Group, PACL *Dacl, PACL *Sacl, PSECURITY_DESCRIPTOR *Sd)
{
    return ERROR_ACCESS_DENIED;
}

static TEST_ACE *Make(TEST_ACE *Ace, BYTE Type, BYTE Flags, ACCESS_MASK Mask, SID *Sid, PCSTR Tail)
{
    ULONG Offset = Type == ACCESS_ALLOWED_OBJECT_ACE_TYPE ? 20 : 0;

    memset(Ace, 0, sizeof(*Ace));
    Ace->Header.AceType = Type;
    Ace->Header.AceFlags = Flags;
    Ace->Mask = Mask;
    memcpy(Ace->Data + Offset, Sid, 12);
    memcpy(Ace->Data + Offset + 12, Tail, strlen(Tail));
    Ace->Header.AceSize = 8 + Offset + 12 + strlen(Tail);
    return Ace;
}

static BOOL From(BYTE ChildFlags, SID *ChildSid, BYTE ParentFlags, SID *ParentSid, BOOL Container, LONG Generation)
{
    TEST_ACE Child, Parent;

    Make(&Child, 0, ChildFlags | ID, 0x120089, ChildSid, "");
    Make(&Parent, 0, ParentFlags, 0x120089, ParentSid, "");
    return AccpIsAceInheritedFrom(&Child.Header, &Parent.Header, Container, Generation, &User, &World, &Mapping);
}

static void TestFlags(void)
{
    HOST_CHECK(From(0, &World, OI, &World, FALSE, 1) && From(0, &World, OI | CI | IO, &World, FALSE, 7));
    HOST_CHECK(!From(0, &World, CI, &World, FALSE, 1) && !From(0, &World, 0, &World, FALSE, 1));
    HOST_CHECK(!From(OI, &World, OI, &World, FALSE, 1) && !From(IO, &World, OI, &World, FALSE, 1));
    HOST_CHECK(From(0, &World, OI | NP, &World, FALSE, 1) && !From(0, &World, OI | NP, &World, FALSE, 2));
    HOST_CHECK(!From(0, &World, OI | ID, &World, FALSE, 1));

    HOST_CHECK(From(CI, &World, CI, &World, TRUE, 3) && From(OI | CI, &World, OI | CI, &World, TRUE, 1));
    HOST_CHECK(!From(CI, &World, OI | CI, &World, TRUE, 1) && !From(OI | CI, &World, CI, &World, TRUE, 1));
    HOST_CHECK(From(OI | IO, &World, OI, &World, TRUE, 1) && !From(OI, &World, OI, &World, TRUE, 1));
    HOST_CHECK(From(0, &World, CI, &World, TRUE, 1) && !From(0, &World, OI, &World, TRUE, 1));
    HOST_CHECK(From(0, &World, CI | NP, &World, TRUE, 1) && !From(0, &World, CI | NP, &World, TRUE, 2));
    HOST_CHECK(!From(CI, &World, CI | NP, &World, TRUE, 1) && !From(IO, &World, CI, &World, TRUE, 1));
}

static void TestSids(void)
{
    HOST_CHECK(!From(0, &User, OI, &World, FALSE, 1));
    HOST_CHECK(From(0, &User, OI, &Creator, FALSE, 1) && !From(0, &World, OI, &Creator, FALSE, 1));
    HOST_CHECK(From(0, &World, OI, &CreatorTeam, FALSE, 1) && !From(0, &User, OI, &CreatorTeam, FALSE, 1));
    HOST_CHECK(From(0, &User, CI, &Creator, TRUE, 1) && From(CI | IO, &Creator, CI, &Creator, TRUE, 1));
    HOST_CHECK(!From(CI | IO, &User, CI, &Creator, TRUE, 1));
}

static BOOL Same(BYTE Type, ACCESS_MASK Mask, PCSTR Tail, BYTE ParentType, ACCESS_MASK ParentMask, PCSTR ParentTail)
{
    TEST_ACE Child, Parent;

    return AccpIsAceInheritedFrom(&Make(&Child, Type, ID, Mask, &World, Tail)->Header,
                                  &Make(&Parent, ParentType, OI, ParentMask, &World, ParentTail)->Header,
                                  FALSE, 1, NULL, NULL, &Mapping);
}

static void TestContents(void)
{
    TEST_ACE Child, Parent;
    ULONG Size;

    HOST_CHECK(Same(0, 0x120089, "", 0, GENERIC_READ, "") && Same(0, GENERIC_ALL, "", 0, 0x1f01ff, ""));
    HOST_CHECK(!Same(0, 0x120089, "", 0, GENERIC_ALL, "") && !Same(0, 1, "", 1, 1, ""));
    HOST_CHECK(Same(9, 1, "artx", 9, 1, "artx") && !Same(9, 1, "artx", 9, 1, "arty") && !Same(9, 1, "", 9, 1, "artx"));
    HOST_CHECK(!Same(0x12, 1, "", 0x12, 1, ""));

    Make(&Child, ACCESS_ALLOWED_OBJECT_ACE_TYPE, ID, 1, &World, "");
    Make(&Parent, ACCESS_ALLOWED_OBJECT_ACE_TYPE, OI, 1, &World, "");
    HOST_CHECK(AccpIsAceInheritedFrom(&Child.Header, &Parent.Header, FALSE, 1, NULL, NULL, NULL));
    Child.Data[5] = 1;
    HOST_CHECK(!AccpIsAceInheritedFrom(&Child.Header, &Parent.Header, FALSE, 1, NULL, NULL, NULL));

    Make(&Child, 2, ID | SUCCESSFUL_ACCESS_ACE_FLAG, 1, &World, "");
    Make(&Parent, 2, OI | FAILED_ACCESS_ACE_FLAG, 1, &World, "");
    HOST_CHECK(!AccpIsAceInheritedFrom(&Child.Header, &Parent.Header, FALSE, 1, NULL, NULL, NULL));
    Parent.Header.AceFlags = OI | SUCCESSFUL_ACCESS_ACE_FLAG;
    HOST_CHECK(AccpIsAceInheritedFrom(&Child.Header, &Parent.Header, FALSE, 1, NULL, NULL, NULL));

    for (Size = 4; Size < 20; Size += 4)
    {
        PACE_HEADER Short = malloc(Size);

        Make(&Child, 0, ID, 1, &World, "");
        Make(&Parent, 0, OI, 1, &World, "");
        memcpy(Short, &Child, Size);
        Short->AceSize = Size;
        HOST_CHECK(!AccpIsAceInheritedFrom(Short, &Parent.Header, FALSE, 1, NULL, NULL, NULL));
        free(Short);
    }
}

static void TestParents(void)
{
    static const struct
    {
        PCWSTR Name;
        BOOL File;
        PCWSTR Parents[4];
    } Names[] =
    {
        {L"C:\\a\\b.txt", TRUE, {L"C:\\a", L"C:\\"}},
        {L"C:\\a\\b\\", TRUE, {L"C:\\a", L"C:\\"}},
        {L"C:\\", TRUE, {NULL}},
        {L"\\\\server\\share\\a\\b", TRUE, {L"\\\\server\\share\\a", L"\\\\server\\share"}},
        {L"\\\\server\\share", TRUE, {NULL}},
        {L"\\\\?\\C:\\a\\b", TRUE, {L"\\\\?\\C:\\a", L"\\\\?\\C:\\"}},
        {L"\\\\?\\UNC\\server\\share\\a", TRUE, {L"\\\\?\\UNC\\server\\share"}},
        {L"MACHINE\\Software\\x", FALSE, {L"MACHINE\\Software", L"MACHINE"}},
        {L"MACHINE\\a:\\b", FALSE, {L"MACHINE\\a:", L"MACHINE"}},
        {L"\\\\pc\\USERS\\a", FALSE, {L"\\\\pc\\USERS"}},
        {L"USERS", FALSE, {NULL}},
    };
    WCHAR Name[64];
    ULONG Index, Level;

    for (Index = 0; Index < _countof(Names); Index++)
    {
        wcscpy(Name, Names[Index].Name);
        for (Level = 0; Names[Index].Parents[Level] != NULL; Level++)
        {
            HOST_CHECK(AccpCutToParent(Name, Names[Index].File));
            HOST_CHECK(wcscmp(Name, Names[Index].Parents[Level]) == 0);
        }
        HOST_CHECK(!AccpCutToParent(Name, Names[Index].File));
    }
}

int main(void)
{
    TestFlags();
    TestSids();
    TestContents();
    TestParents();
    return HOST_CHECK_DONE();
}
