/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test for LDAP functions that run out of memory, and for the functions that release their results
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "ldapserver.h"
#include "allocations.h"

/* No LDAP result: the function returned success with a wrong result */
#define INCOMPLETE 0xbad

typedef ULONG (CDECL *RELEASE_FN)(void *);

static BOOL Wide;
static LDAP *Ldap;
static LDAPMessage *PageMessage, *ReferenceMessage, *ExtendedMessage;
static LDAPControlW SortAnswer, ViewAnswer, PageAnswer;

static void *Find(const char *Name)
{
    char Full[64];

    sprintf(Full, "%s%c", Name, Wide ? 'W' : 'A');
    return GetProcAddress(GetModuleHandleW(L"wldap32.dll"), Full);
}

static ULONG Release(const char *Name, void *Result)
{
    return ((RELEASE_FN)Find(Name))(Result);
}

static BOOL IsText(const void *Actual, const char *Expected)
{
    ULONG Index;

    if (!Actual)
        return FALSE;
    for (Index = 0; Expected[Index]; Index++)
        if ((Wide ? ((const WCHAR *)Actual)[Index] : ((const char *)Actual)[Index]) != Expected[Index])
            return FALSE;
    return !(Wide ? ((const WCHAR *)Actual)[Index] : ((const char *)Actual)[Index]);
}

static ULONG InitPage(void)
{
    LDAPControlW First = { Str(Wide, "1.2.3"), { 3, (char *)"one" }, TRUE }, Second = { Str(Wide, "1.2.4"), { 3, (char *)"two" }, FALSE };
    LDAPControlW *Controls[] = { &First, &Second, NULL };
    LDAPSortKeyW Key = { Str(Wide, "cn"), NULL, TRUE }, Other = { Str(Wide, "sn"), Str(Wide, "2.5.13.3"), FALSE }, *Keys[] = { &Key, &Other, NULL };
    void *Attributes[] = { Str(Wide, "cn"), Str(Wide, "sn"), NULL };
    LDAPSearch *Search;

    SetLastError(0xdead);
    Search = ((LDAPSearch *(CDECL *)(LDAP *, void *, ULONG, void *, void **, ULONG, LDAPControlW **, LDAPControlW **, ULONG, ULONG, LDAPSortKeyW **))
        Find("ldap_search_init_page"))(Ldap, Str(Wide, "dc=test"), LDAP_SCOPE_SUBTREE, Str(Wide, "(objectClass=*)"), Attributes, FALSE, Controls, Controls, 0, 0, Keys);
    if (!Search)
        return LdapGetLastError() == Ldap->ld_errno ? LdapGetLastError() : INCOMPLETE;
    return ldap_search_abandon_page(Ldap, Search);
}

static ULONG CheckControl(ULONG Result, LDAPControlW *Control, const char *Oid)
{
    if (Result != LDAP_SUCCESS)
        return Result;
    if (!Control || !Control->ldctl_value.bv_val || !IsText(Control->ldctl_oid, Oid))
        Result = INCOMPLETE;
    Release("ldap_control_free", Control);
    return Result;
}

static ULONG CreatePage(void)
{
    BERVAL Cookie = { 3, (char *)"abc" };
    LDAPControlW *Control = NULL;
    ULONG Result = ((ULONG (CDECL *)(LDAP *, ULONG, BERVAL *, UCHAR, LDAPControlW **))Find("ldap_create_page_control"))(Ldap, 5, &Cookie, TRUE, &Control);

    return CheckControl(Result, Control, PAGE_OID);
}

static ULONG CreateSort(void)
{
    LDAPSortKeyW Key = { Str(Wide, "cn"), NULL, TRUE }, Other = { Str(Wide, "sn"), Str(Wide, "2.5.13.3"), FALSE }, *Keys[] = { &Key, &Other, NULL };
    LDAPControlW *Control = NULL;
    ULONG Result = ((ULONG (CDECL *)(LDAP *, LDAPSortKeyW **, UCHAR, LDAPControlW **))Find("ldap_create_sort_control"))(Ldap, Keys, TRUE, &Control);

    if (Result == LDAP_SUCCESS && Control && Control->ldctl_value.bv_len != 27)
        Result = INCOMPLETE;
    return Result == INCOMPLETE ? Result : CheckControl(Result, Control, "1.2.840.113556.1.4.473");
}

static ULONG CreateView(void)
{
    BERVAL Context = { 3, (char *)"ctx" }, Value = { 2, (char *)"cn" };
    LDAPVLVInfo Info = { LDAP_VLVINFO_VERSION, 2, 3, 4, 5, &Value, &Context };
    LDAPControlW *Control = NULL;
    ULONG Result = ((INT (CDECL *)(LDAP *, LDAPVLVInfo *, UCHAR, LDAPControlW **))Find("ldap_create_vlv_control"))(Ldap, &Info, TRUE, &Control);

    return CheckControl(Result, Control, "2.16.840.1.113730.3.4.9");
}

static ULONG ParsePage(void)
{
    LDAPControlW *List[] = { &PageAnswer, NULL };
    BERVAL *Cookie = NULL;
    ULONG Count = 0, Result;

    Result = ((ULONG (CDECL *)(LDAP *, LDAPControlW **, ULONG *, BERVAL **))Find("ldap_parse_page_control"))(Ldap, List, &Count, &Cookie);
    if (Result == LDAP_SUCCESS && (Count != 7 || !Cookie || Cookie->bv_len != 3))
        Result = INCOMPLETE;
    ber_bvfree(Cookie);
    return Result;
}

static ULONG ParseSort(void)
{
    LDAPControlW *List[] = { &SortAnswer, NULL };
    void *Attribute = NULL;
    ULONG Code = 0, Result;

    Result = ((ULONG (CDECL *)(LDAP *, LDAPControlW **, ULONG *, void **))Find("ldap_parse_sort_control"))(Ldap, List, &Code, &Attribute);
    if (Result == LDAP_SUCCESS && (Code != LDAP_NO_SUCH_ATTRIBUTE || !IsText(Attribute, "cn")))
        Result = INCOMPLETE;
    Release("ldap_memfree", Attribute);
    return Result;
}

static ULONG ParseView(void)
{
    LDAPControlW *List[] = { &ViewAnswer, NULL };
    BERVAL *Context = NULL;
    ULONG Position = 0, Count = 0, Result;
    INT Error = 9;

    Result = ((INT (CDECL *)(LDAP *, LDAPControlW **, ULONG *, ULONG *, BERVAL **, INT *))Find("ldap_parse_vlv_control"))(Ldap, List, &Position, &Count, &Context, &Error);
    if (Result == LDAP_SUCCESS && (Position != 4 || Count != 100 || Error || !Context || Context->bv_len != 3))
        Result = INCOMPLETE;
    ber_bvfree(Context);
    return Result;
}

static ULONG ParseReference(void)
{
    void **Addresses = NULL;
    ULONG Result = ((ULONG (CDECL *)(LDAP *, LDAPMessage *, void ***))Find("ldap_parse_reference"))(Ldap, ReferenceMessage, &Addresses);

    if (Result == LDAP_SUCCESS && (!Addresses || !IsText(Addresses[0], "ldap://other/dc=x") || Addresses[1]))
        Result = INCOMPLETE;
    Release("ldap_value_free", Addresses);
    return Result;
}

static ULONG ParseExtended(void)
{
    void *Oid = NULL;
    BERVAL *Data = NULL;
    ULONG Result = ((ULONG (CDECL *)(LDAP *, LDAPMessage *, void **, BERVAL **, BOOLEAN))Find("ldap_parse_extended_result"))(Ldap, ExtendedMessage, &Oid, &Data, FALSE);

    if (Result == LDAP_SUCCESS && (!IsText(Oid, "1.2.3.4") || !Data || Data->bv_len != 4))
        Result = INCOMPLETE;
    Release("ldap_memfree", Oid);
    ber_bvfree(Data);
    return Result;
}

/* Each allocation fails once: the function must say so and leave nothing behind */
static void TestCase(const char *Name, ULONG (*Function)(void))
{
    ULONG Failing, Result, Left;
    BOOL Failed;

    Result = Function();
    ok(Result == LDAP_SUCCESS, "%s%c returned 0x%lx\n", Name, Wide ? 'W' : 'A', Result);
    if (Result != LDAP_SUCCESS)
        return;
    for (Failing = 1; Failing < 1000; Failing++)
    {
        StartCounting(Failing);
        Result = Function();
        StopCounting();
        Failed = HasFailed;
        Left = LiveCount;
        ok(Left == 0, "%s%c left %lu blocks when allocation %lu failed\n", Name, Wide ? 'W' : 'A', Left, Failing);
        if (!Failed)
            break;
        ok(Result != LDAP_SUCCESS && Result != INCOMPLETE, "%s%c returned 0x%lx when allocation %lu failed\n", Name, Wide ? 'W' : 'A', Result, Failing);
    }
    ok(Failing > 1 && Failing < 1000, "%s%c: %lu allocations\n", Name, Wide ? 'W' : 'A', Failing - 1);
    ok(Result == LDAP_SUCCESS, "%s%c returned 0x%lx in the end\n", Name, Wide ? 'W' : 'A', Result);
}

/* A change that is sent must be the whole change */
static void TestModify(void)
{
    static const char Expected[] = "66(04'cn=new'30(30(0a=0230(04'sn'31(04'X'04'Yz')))30(0a=0130(04'l'31()))))a0(30(04'1.2.3'01=ff04'val'))";
    ULONG Version = LDAP_VERSION3, Failing, Result, Id, Sent = 0;
    void *Values[] = { Str(Wide, "X"), Str(Wide, "Yz"), NULL };
    LDAPModW First = { LDAP_MOD_REPLACE, Str(Wide, "sn") }, Second = { LDAP_MOD_DELETE, Str(Wide, "l") }, *Changes[] = { &First, &Second, NULL };
    LDAPControlW Control = { Str(Wide, "1.2.3"), { 3, (char *)"val" }, TRUE }, *Controls[] = { &Control, NULL };
    ULONG (CDECL *Function)(LDAP *, void *, LDAPModW **, LDAPControlW **, LDAPControlW **, ULONG *) = Find("ldap_modify_ext");
    void *Name = Str(Wide, "cn=new");
    LDAP *Other;

    First.mod_vals.modv_strvals = (PWCHAR *)Values;
    Second.mod_vals.modv_strvals = NULL;
    for (Failing = 1; Failing < 1000; Failing++)
    {
        Other = ldap_initA((char *)"127.0.0.1", ServerPort);
        ldap_set_optionA(Other, LDAP_OPT_PROTOCOL_VERSION, &Version);
        ok(ldap_connect(Other, NULL) == LDAP_SUCCESS, "No connection\n");
        ok(ldap_simple_bind_sA(Other, (char *)"cn=user", (char *)"secret") == LDAP_SUCCESS, "The bind failed\n");
        ResetEvent(RequestEvent);
        LastRequest[0] = 0;
        StartCounting(Failing);
        Result = Function(Other, Name, Changes, Controls, NULL, &Id);
        StopCounting();
        if (Result == LDAP_SUCCESS)
        {
            ok(WaitForSingleObject(RequestEvent, 10000) == WAIT_OBJECT_0, "The server got nothing\n");
            ok(!strcmp(LastRequest, Expected), "Allocation %lu failed: sent %s\n", Failing, LastRequest);
            Sent++;
        }
        ldap_unbind(Other);
        if (!HasFailed)
            break;
    }
    ok(Failing > 1 && Sent, "%lu allocations, %lu requests\n", Failing - 1, Sent);
}

/* The number of blocks that belong to a result must be 0 after its release */
#define CHECK_RELEASE(Name, Create, Free) \
    do \
    { \
        ULONG Before_, After_; \
        void *Result_; \
        StartCounting(0); \
        Result_ = (void *)(Create); \
        Before_ = LiveCount; \
        if (Result_) \
        { \
            Free; \
        } \
        After_ = LiveCount; \
        StopCounting(); \
        ok(Result_ && Before_ && !After_, "%s: %lu blocks, %lu after the release\n", Name, Before_, After_); \
    } while (0)

static void *MakeControls(void)
{
    LDAPControlW **Controls = NULL;

    ldap_parse_resultW(Ldap, PageMessage, NULL, NULL, NULL, NULL, &Controls, FALSE);
    return Controls;
}

static void *MakeControlsA(void)
{
    LDAPControlA **Controls = NULL;

    ldap_parse_resultA(Ldap, PageMessage, NULL, NULL, NULL, NULL, &Controls, FALSE);
    return Controls;
}

static void *MakeControl(BOOL Ansi)
{
    void *Control = NULL;

    if (Ansi)
        ldap_create_page_controlA(Ldap, 5, NULL, TRUE, (LDAPControlA **)&Control);
    else
        ldap_create_page_controlW(Ldap, 5, NULL, TRUE, (LDAPControlW **)&Control);
    return Control;
}

static void *MakeVector(void)
{
    static BERVAL Source = { 6, (char *)"\x30\x04\x04\x02yz" };
    BerElement *Ber = ber_init(&Source);
    BERVAL **Vector = NULL;

    if (!Ber)
        return NULL;
    ber_scanf(Ber, (char *)"V", &Vector);
    ber_free(Ber, 1);
    return Vector;
}

static void TestRelease(void)
{
    static const struct { const char *Name; BOOL Ansi; } Memory[] = { { "ldap_memfree", TRUE }, { "ldap_memfreeA", TRUE }, { "ldap_memfreeW", FALSE } },
        Values[] = { { "ldap_value_free", TRUE }, { "ldap_value_freeA", TRUE }, { "ldap_value_freeW", FALSE } },
        One[] = { { "ldap_control_free", TRUE }, { "ldap_control_freeA", TRUE }, { "ldap_control_freeW", FALSE } },
        List[] = { { "ldap_controls_free", TRUE }, { "ldap_controls_freeA", TRUE }, { "ldap_controls_freeW", FALSE },
                   { "ldap_free_controls", TRUE }, { "ldap_free_controlsA", TRUE }, { "ldap_free_controlsW", FALSE } };
    static char Dn[] = "cn=a,dc=b";
    static WCHAR WideDn[] = L"cn=a,dc=b";
    LDAPMessage *Entry = ldap_first_entry(Ldap, ReferenceMessage), *Message = NULL;
    BERVAL Data = { 3, (char *)"abc" };
    RELEASE_FN Function;
    ULONG Index, Before, After;

    for (Index = 0; Index < RTL_NUMBER_OF(Memory); Index++)
    {
        Function = (RELEASE_FN)GetLdap(Memory[Index].Name);
        CHECK_RELEASE(Memory[Index].Name, Memory[Index].Ansi ? (void *)ldap_dn2ufnA(Dn) : (void *)ldap_dn2ufnW(WideDn), Function(Result_));
        Function = (RELEASE_FN)GetLdap(Values[Index].Name);
        CHECK_RELEASE(Values[Index].Name, Values[Index].Ansi ? (void *)ldap_explode_dnA(Dn, 0) : (void *)ldap_explode_dnW(WideDn, 0), Function(Result_));
        Function = (RELEASE_FN)GetLdap(One[Index].Name);
        CHECK_RELEASE(One[Index].Name, MakeControl(One[Index].Ansi), Function(Result_));
    }
    for (Index = 0; Index < RTL_NUMBER_OF(List); Index++)
    {
        Function = (RELEASE_FN)GetLdap(List[Index].Name);
        CHECK_RELEASE(List[Index].Name, List[Index].Ansi ? MakeControlsA() : MakeControls(), Function(Result_));
    }
    CHECK_RELEASE("ber_bvfree", ber_bvdup(&Data), ber_bvfree(Result_));
    CHECK_RELEASE("ber_bvecfree", MakeVector(), ber_bvecfree(Result_));
    CHECK_RELEASE("ber_free", ber_init(&Data), ber_free(Result_, 1));
    CHECK_RELEASE("ldap_value_free_len", ldap_get_values_lenA(Ldap, Entry, (char *)"cn"), ldap_value_free_len(Result_));

    /* The library keeps some blocks for the connection, so the message is compared with a search whose result stays */
    StartCounting(0);
    ldap_search_sA(Ldap, (char *)"dc=test", LDAP_SCOPE_SUBTREE, (char *)"(objectClass=*)", NULL, FALSE, &Message);
    Before = LiveCount;
    ldap_msgfree(Message);
    After = LiveCount;
    StopCounting();
    ok(Before >= After + 4, "ldap_msgfree: %lu blocks, %lu after the release of four messages\n", Before, After);
}

START_TEST(AllocationFailures)
{
    static BYTE SortBytes[] = { 0x30, 7, 0x0a, 1, 0x10, 0x80, 2, 'c', 'n' };
    static BYTE ViewBytes[] = { 0x30, 14, 0x02, 1, 4, 0x02, 1, 100, 0x0a, 1, 0, 0x04, 3, 'c', 't', 'x' };
    static BYTE PageBytes[] = { 0x30, 8, 0x02, 1, 7, 0x04, 3, 'a', 'b', 'c' };
    SOCKET Listener = StartServer();
    LDAP_TIMEVAL Timeout = { 20 };
    ULONG Version = LDAP_VERSION3, Id = 0;
    BERVAL Data = { 4, (char *)"ping" };
    LDAPControlA *Page = NULL, *Controls[2] = { NULL };
    LDAPMessage *Search = NULL;

    ok(Listener != INVALID_SOCKET, "There is no server\n");
    if (Listener == INVALID_SOCKET)
        return;
    Ldap = ldap_initA((char *)"127.0.0.1", ServerPort);
    ldap_set_optionA(Ldap, LDAP_OPT_PROTOCOL_VERSION, &Version);
    ldap_set_optionA(Ldap, LDAP_OPT_REFERRALS, LDAP_OPT_OFF);
    ok(ldap_simple_bind_sA(Ldap, (char *)"cn=user", (char *)"secret") == LDAP_SUCCESS, "The bind failed\n");
    ldap_create_page_controlA(Ldap, 1, NULL, TRUE, &Page);
    Controls[0] = Page;
    ldap_search_ext_sA(Ldap, (char *)"dc=test", LDAP_SCOPE_SUBTREE, (char *)"(objectClass=*)", NULL, FALSE, Controls, NULL, &Timeout, 0, &PageMessage);
    ldap_search_sA(Ldap, (char *)"dc=test", LDAP_SCOPE_SUBTREE, (char *)"(objectClass=*)", NULL, FALSE, &Search);
    ldap_extended_operationA(Ldap, (char *)"1.2.3.4", &Data, NULL, NULL, &Id);
    ldap_result(Ldap, Id, LDAP_MSG_ALL, &Timeout, &ExtendedMessage);
    ok(PageMessage && Search && ExtendedMessage, "Messages %p, %p, %p\n", PageMessage, Search, ExtendedMessage);
    if (!PageMessage || !Search || !ExtendedMessage || !WatchAllocations())
    {
        skip("No messages or no heap calls to watch\n");
        return;
    }
    ReferenceMessage = Search;
    TestRelease();
    ReferenceMessage = ldap_first_reference(Ldap, Search);
    for (Wide = 0; Wide < 2; Wide++)
    {
        SortAnswer.ldctl_oid = Str(Wide, "1.2.840.113556.1.4.474");
        SortAnswer.ldctl_value.bv_len = sizeof(SortBytes);
        SortAnswer.ldctl_value.bv_val = (char *)SortBytes;
        ViewAnswer.ldctl_oid = Str(Wide, "2.16.840.1.113730.3.4.10");
        ViewAnswer.ldctl_value.bv_len = sizeof(ViewBytes);
        ViewAnswer.ldctl_value.bv_val = (char *)ViewBytes;
        PageAnswer.ldctl_oid = Str(Wide, PAGE_OID);
        PageAnswer.ldctl_value.bv_len = sizeof(PageBytes);
        PageAnswer.ldctl_value.bv_val = (char *)PageBytes;
        /* Str has 32 buffers, so the names of the answers are kept */
        SortAnswer.ldctl_oid = (PWCHAR)(Wide ? (void *)_wcsdup(SortAnswer.ldctl_oid) : (void *)_strdup((char *)SortAnswer.ldctl_oid));
        ViewAnswer.ldctl_oid = (PWCHAR)(Wide ? (void *)_wcsdup(ViewAnswer.ldctl_oid) : (void *)_strdup((char *)ViewAnswer.ldctl_oid));
        PageAnswer.ldctl_oid = (PWCHAR)(Wide ? (void *)_wcsdup(PageAnswer.ldctl_oid) : (void *)_strdup((char *)PageAnswer.ldctl_oid));
        TestCase("ldap_create_page_control", CreatePage);
        TestCase("ldap_create_sort_control", CreateSort);
        TestCase("ldap_create_vlv_control", CreateView);
        TestCase("ldap_parse_page_control", ParsePage);
        TestCase("ldap_parse_sort_control", ParseSort);
        TestCase("ldap_parse_vlv_control", ParseView);
        TestCase("ldap_parse_reference", ParseReference);
        TestCase("ldap_parse_extended_result", ParseExtended);
        TestCase("ldap_search_init_page", InitPage);
        TestModify();
        free(SortAnswer.ldctl_oid);
        free(ViewAnswer.ldctl_oid);
        free(PageAnswer.ldctl_oid);
    }
    ldap_msgfree(Search);
    ldap_msgfree(PageMessage);
    ldap_msgfree(ExtendedMessage);
    ldap_control_freeA(Page);
    ldap_unbind(Ldap);
    closesocket(Listener);
}
