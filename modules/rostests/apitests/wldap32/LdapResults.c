/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test for LDAP searches, their results, controls, names and BER data
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "ldapserver.h"

#define BASE "dc=test"

static BOOL Wide;
static const char *const *Names;

/* One row for the names without a suffix, one for A and one for W */
enum
{
    SEARCH, SEARCH_S, SEARCH_ST, SEARCH_EXT, SEARCH_EXT_S, GET_DN, FIRST_ATTRIBUTE, NEXT_ATTRIBUTE, GET_VALUES, GET_VALUES_LEN,
    COUNT_VALUES, VALUE_FREE, MEMFREE, PARSE_REFERENCE, PARSE_RESULT, CONTROLS_FREE, CREATE_PAGE, PARSE_PAGE, CREATE_SORT, PARSE_SORT,
    CONTROL_FREE, EXPLODE_DN, DN2UFN, SEARCH_INIT_PAGE, FREE_CONTROLS, CREATE_VLV, PARSE_VLV, ENCODE_SORT, NAME_COUNT
};

static const char *const AllNames[3][NAME_COUNT] =
{
    { "ldap_search", "ldap_search_s", "ldap_search_st", "ldap_search_ext", "ldap_search_ext_s", "ldap_get_dn", "ldap_first_attribute",
      "ldap_next_attribute", "ldap_get_values", "ldap_get_values_len", "ldap_count_values", "ldap_value_free", "ldap_memfree",
      "ldap_parse_reference", "ldap_parse_result", "ldap_controls_free", "ldap_create_page_control", "ldap_parse_page_control",
      "ldap_create_sort_control", "ldap_parse_sort_control", "ldap_control_free", "ldap_explode_dn", "ldap_dn2ufn",
      "ldap_search_init_page", "ldap_free_controls", "ldap_create_vlv_controlA", "ldap_parse_vlv_controlA", "ldap_encode_sort_controlA" },
    { "ldap_searchA", "ldap_search_sA", "ldap_search_stA", "ldap_search_extA", "ldap_search_ext_sA", "ldap_get_dnA", "ldap_first_attributeA",
      "ldap_next_attributeA", "ldap_get_valuesA", "ldap_get_values_lenA", "ldap_count_valuesA", "ldap_value_freeA", "ldap_memfreeA",
      "ldap_parse_referenceA", "ldap_parse_resultA", "ldap_controls_freeA", "ldap_create_page_controlA", "ldap_parse_page_controlA",
      "ldap_create_sort_controlA", "ldap_parse_sort_controlA", "ldap_control_freeA", "ldap_explode_dnA", "ldap_dn2ufnA",
      "ldap_search_init_pageA", "ldap_free_controlsA", "ldap_create_vlv_controlA", "ldap_parse_vlv_controlA", "ldap_encode_sort_controlA" },
    { "ldap_searchW", "ldap_search_sW", "ldap_search_stW", "ldap_search_extW", "ldap_search_ext_sW", "ldap_get_dnW", "ldap_first_attributeW",
      "ldap_next_attributeW", "ldap_get_valuesW", "ldap_get_values_lenW", "ldap_count_valuesW", "ldap_value_freeW", "ldap_memfreeW",
      "ldap_parse_referenceW", "ldap_parse_resultW", "ldap_controls_freeW", "ldap_create_page_controlW", "ldap_parse_page_controlW",
      "ldap_create_sort_controlW", "ldap_parse_sort_controlW", "ldap_control_freeW", "ldap_explode_dnW", "ldap_dn2ufnW",
      "ldap_search_init_pageW", "ldap_free_controlsW", "ldap_create_vlv_controlW", "ldap_parse_vlv_controlW", "ldap_encode_sort_controlW" },
};

typedef ULONG (CDECL *SEARCH_FN)(LDAP *, void *, ULONG, void *, void **, ULONG);
typedef ULONG (CDECL *SEARCH_S_FN)(LDAP *, void *, ULONG, void *, void **, ULONG, LDAPMessage **);
typedef ULONG (CDECL *SEARCH_ST_FN)(LDAP *, void *, ULONG, void *, void **, ULONG, LDAP_TIMEVAL *, LDAPMessage **);
typedef ULONG (CDECL *SEARCH_EXT_FN)(LDAP *, void *, ULONG, void *, void **, ULONG, void *, void *, ULONG, ULONG, ULONG *);
typedef ULONG (CDECL *SEARCH_EXT_S_FN)(LDAP *, void *, ULONG, void *, void **, ULONG, void *, void *, LDAP_TIMEVAL *, ULONG, LDAPMessage **);
typedef LDAPSearch *(CDECL *INIT_PAGE_FN)(LDAP *, void *, ULONG, void *, void **, ULONG, void *, void *, ULONG, ULONG, void *);
typedef void *(CDECL *GET_FN)(LDAP *, LDAPMessage *, void *);
typedef ULONG (CDECL *FREE_FN)(void *);
typedef ULONG (CDECL *PARSE_RESULT_FN)(LDAP *, LDAPMessage *, ULONG *, void **, void **, void ***, LDAPControlW ***, BOOLEAN);

static void Free(ULONG Index, void *Data)
{
    ((FREE_FN)GetLdap(Names[Index]))(Data);
}

static void CheckEntries(LDAP *Ldap, LDAPMessage *Result, const char *Name)
{
    LDAPMessage *Entry, *Reference;
    BerElement *Position = NULL;
    BERVAL **Data;
    void *Text, **List;

    ok(ldap_count_entries(Ldap, Result) == 2, "%s: %lu entries\n", Name, ldap_count_entries(Ldap, Result));
    ok(ldap_count_references(Ldap, Result) == 1, "%s: %lu references\n", Name, ldap_count_references(Ldap, Result));
    Entry = ldap_first_entry(Ldap, Result);
    ok(Entry != NULL, "%s: no first entry\n", Name);
    if (!Entry)
        return;

    Text = ((GET_FN)GetLdap(Names[GET_DN]))(Ldap, Entry, NULL);
    ok(SameStr(Wide, Text, "cn=one,dc=test"), "%s: wrong name\n", Names[GET_DN]);
    Free(MEMFREE, Text);

    Text = ((GET_FN)GetLdap(Names[FIRST_ATTRIBUTE]))(Ldap, Entry, &Position);
    ok(SameStr(Wide, Text, "cn"), "%s: wrong name\n", Names[FIRST_ATTRIBUTE]);
    Free(MEMFREE, Text);
    Text = ((GET_FN)GetLdap(Names[NEXT_ATTRIBUTE]))(Ldap, Entry, Position);
    ok(SameStr(Wide, Text, "sn"), "%s: wrong name\n", Names[NEXT_ATTRIBUTE]);
    Free(MEMFREE, Text);
    Text = ((GET_FN)GetLdap(Names[NEXT_ATTRIBUTE]))(Ldap, Entry, Position);
    ok(Text == NULL, "%s: there is a third attribute\n", Names[NEXT_ATTRIBUTE]);
    ber_free(Position, 0);

    List = ((GET_FN)GetLdap(Names[GET_VALUES]))(Ldap, Entry, Str(Wide, "sn"));
    ok(List != NULL, "%s failed\n", Names[GET_VALUES]);
    if (List)
    {
        ok(((FREE_FN)GetLdap(Names[COUNT_VALUES]))(List) == 2, "%s: wrong count\n", Names[COUNT_VALUES]);
        ok(SameStr(Wide, List[0], "A") && SameStr(Wide, List[1], "Beta") && !List[2], "%s: wrong values\n", Names[GET_VALUES]);
        ok(((FREE_FN)GetLdap(Names[VALUE_FREE]))(List) == LDAP_SUCCESS, "%s failed\n", Names[VALUE_FREE]);
    }
    ok(((GET_FN)GetLdap(Names[GET_VALUES]))(Ldap, Entry, Str(Wide, "mail")) == NULL, "%s: a missing attribute has values\n", Names[GET_VALUES]);

    Data = ((GET_FN)GetLdap(Names[GET_VALUES_LEN]))(Ldap, Entry, Str(Wide, "sn"));
    ok(Data != NULL, "%s failed\n", Names[GET_VALUES_LEN]);
    if (Data)
    {
        ok(ldap_count_values_len(Data) == 2, "%lu values\n", ldap_count_values_len(Data));
        ok(Data[0]->bv_len == 1 && Data[0]->bv_val[0] == 'A', "%s: wrong first value\n", Names[GET_VALUES_LEN]);
        ok(Data[1]->bv_len == 4 && !memcmp(Data[1]->bv_val, "Beta", 4), "%s: wrong second value\n", Names[GET_VALUES_LEN]);
        ok(ldap_value_free_len(Data) == LDAP_SUCCESS, "ldap_value_free_len failed\n");
    }

    Entry = ldap_next_entry(Ldap, Entry);
    ok(Entry != NULL, "%s: no second entry\n", Name);
    if (Entry)
    {
        WCHAR Expected[] = L"cn=\x00e4,dc=test";
        char Ansi[32];

        WideCharToMultiByte(CP_ACP, 0, Expected, -1, Ansi, sizeof(Ansi), NULL, NULL);
        Text = ((GET_FN)GetLdap(Names[GET_DN]))(Ldap, Entry, NULL);
        ok(Text && (Wide ? !lstrcmpW(Text, Expected) : !strcmp(Text, Ansi)), "%s: wrong second name\n", Names[GET_DN]);
        Free(MEMFREE, Text);
        ok(ldap_next_entry(Ldap, Entry) == NULL, "%s: there is a third entry\n", Name);
    }

    Reference = ldap_first_reference(Ldap, Result);
    ok(Reference != NULL, "%s: no reference\n", Name);
    if (Reference)
    {
        List = NULL;
        ok(((ULONG (CDECL *)(LDAP *, LDAPMessage *, void ***))GetLdap(Names[PARSE_REFERENCE]))(Ldap, Reference, &List) == LDAP_SUCCESS, "%s failed\n", Names[PARSE_REFERENCE]);
        ok(List && SameStr(Wide, List[0], "ldap://other/dc=x") && !List[1], "%s: wrong address\n", Names[PARSE_REFERENCE]);
        Free(VALUE_FREE, List);
        ok(ldap_next_reference(Ldap, Reference) == NULL, "%s: there is a second reference\n", Name);
    }
}

static void TestSearch(LDAP *Ldap)
{
    static const char Request[] = "63(04'dc=test'0a=020a=0002=0002=0001=0087'objectClass'30(04'cn'04'sn'))";
    void *Attributes[] = { Str(Wide, "cn"), Str(Wide, "sn"), NULL }, *Matched = NULL, *Text = NULL;
    void *Base = Str(Wide, BASE), *Filter = Str(Wide, "(objectClass=*)");
    PARSE_RESULT_FN ParseResult = (PARSE_RESULT_FN)GetLdap(Names[PARSE_RESULT]);
    LDAP_TIMEVAL Timeout = { 20 };
    LDAPMessage *Result = NULL;
    LDAPControlW **Controls = NULL;
    ULONG Id, Code;

    Id = ((SEARCH_FN)GetLdap(Names[SEARCH]))(Ldap, Base, LDAP_SCOPE_SUBTREE, Filter, Attributes, FALSE);
    ok(ldap_result(Ldap, Id, LDAP_MSG_ALL, &Timeout, &Result) == LDAP_RES_SEARCH_RESULT, "%s: wrong type\n", Names[SEARCH]);
    ok(!strcmp(LastRequest, Request), "%s sent %s\n", Names[SEARCH], LastRequest);
    if (Result)
        CheckEntries(Ldap, Result, Names[SEARCH]);
    Code = 0xcccccccc;
    ok(ParseResult(Ldap, Result, &Code, &Matched, &Text, NULL, &Controls, FALSE) == LDAP_SUCCESS, "%s failed\n", Names[PARSE_RESULT]);
    ok(Code == LDAP_SUCCESS && !Controls, "%s: code 0x%lx, controls %p\n", Names[PARSE_RESULT], Code, Controls);
    Free(MEMFREE, Matched);
    Free(MEMFREE, Text);
    ldap_msgfree(Result);

    /* One message at a time: two entries, then the reference, then the end */
    Id = ((SEARCH_FN)GetLdap(Names[SEARCH]))(Ldap, Base, LDAP_SCOPE_SUBTREE, Filter, NULL, FALSE);
    Code = ldap_result(Ldap, Id, LDAP_MSG_ONE, &Timeout, &Result);
    ok(Code == LDAP_RES_SEARCH_ENTRY && ldap_count_entries(Ldap, Result) == 1, "The first message has the type 0x%lx\n", Code);
    ldap_msgfree(Result);
    Code = ldap_result(Ldap, Id, LDAP_MSG_ONE, &Timeout, &Result);
    ok(Code == LDAP_RES_SEARCH_ENTRY, "The second message has the type 0x%lx\n", Code);
    ldap_msgfree(Result);
    Code = ldap_result(Ldap, Id, LDAP_MSG_ONE, &Timeout, &Result);
    ok(Code == LDAP_RES_REFERRAL, "The third message has the type 0x%lx\n", Code);
    ldap_msgfree(Result);
    Code = ldap_result(Ldap, Id, LDAP_MSG_ONE, &Timeout, &Result);
    ok(Code == LDAP_RES_SEARCH_RESULT, "The last message has the type 0x%lx\n", Code);
    ldap_msgfree(Result);

    /* Filters: RFC 4511, 4.5.1 */
    Result = NULL;
    ok(((SEARCH_S_FN)GetLdap(Names[SEARCH_S]))(Ldap, Base, LDAP_SCOPE_BASE, Str(Wide, "(&(cn=a*z)(!(sn>=5)))"), NULL, TRUE, &Result) == LDAP_SUCCESS, "%s failed\n", Names[SEARCH_S]);
    ok(!strcmp(LastRequest, "63(04'dc=test'0a=000a=0002=0002=0001=ffa0(a4(04'cn'30(80'a'82'z'))a2(a5(04'sn'04'5')))30())"), "%s sent %s\n", Names[SEARCH_S], LastRequest);
    CheckEntries(Ldap, Result, Names[SEARCH_S]);
    ldap_msgfree(Result);
    Result = NULL;
    ok(((SEARCH_ST_FN)GetLdap(Names[SEARCH_ST]))(Ldap, Base, LDAP_SCOPE_ONELEVEL, Filter, NULL, FALSE, &Timeout, &Result) == LDAP_SUCCESS, "%s failed\n", Names[SEARCH_ST]);
    ok(!strncmp(LastRequest, "63(04'dc=test'0a=010a=00", 24), "%s sent %s\n", Names[SEARCH_ST], LastRequest);
    CheckEntries(Ldap, Result, Names[SEARCH_ST]);
    ldap_msgfree(Result);

    /* The time limit is 9 s and the size limit 5 entries; the protocol has the size first */
    ok(((SEARCH_EXT_FN)GetLdap(Names[SEARCH_EXT]))(Ldap, Base, LDAP_SCOPE_SUBTREE, Filter, NULL, FALSE, NULL, NULL, 9, 5, &Id) == LDAP_SUCCESS, "%s failed\n", Names[SEARCH_EXT]);
    ok(ldap_result(Ldap, Id, LDAP_MSG_ALL, &Timeout, &Result) == LDAP_RES_SEARCH_RESULT, "%s: wrong type\n", Names[SEARCH_EXT]);
    ok(!strcmp(LastRequest, "63(04'dc=test'0a=020a=0002=0502=0901=0087'objectClass'30())"), "%s sent %s\n", Names[SEARCH_EXT], LastRequest);
    ldap_msgfree(Result);

    /* A name that does not exist */
    Result = NULL;
    Code = ((SEARCH_EXT_S_FN)GetLdap(Names[SEARCH_EXT_S]))(Ldap, Str(Wide, "cn=missing"), LDAP_SCOPE_BASE, Filter, NULL, FALSE, NULL, NULL, &Timeout, 0, &Result);
    ok(Code == LDAP_NO_SUCH_OBJECT, "%s: 0x%lx\n", Names[SEARCH_EXT_S], Code);
    Matched = Text = NULL;
    if (Result)
    {
        ok(ldap_count_entries(Ldap, Result) == 0, "%s: there are entries\n", Names[SEARCH_EXT_S]);
        ok(ParseResult(Ldap, Result, &Code, &Matched, &Text, NULL, NULL, TRUE) == LDAP_SUCCESS, "%s failed\n", Names[PARSE_RESULT]);
        ok(Code == LDAP_NO_SUCH_OBJECT, "%s: code 0x%lx\n", Names[PARSE_RESULT], Code);
        ok(SameStr(Wide, Matched, BASE), "%s: wrong known part\n", Names[PARSE_RESULT]);
        ok(SameStr(Wide, Text, "not there"), "%s: wrong text\n", Names[PARSE_RESULT]);
        Free(MEMFREE, Matched);
        Free(MEMFREE, Text);
    }
}

static void CheckControl(const LDAPControlW *Control, const char *Name, const char *Oid, BOOLEAN Critical, const char *Expected)
{
    char Text[256];

    ok(Control != NULL, "%s: no control\n", Name);
    if (!Control)
        return;
    ok(SameStr(Wide, Control->ldctl_oid, Oid), "%s: wrong identifier\n", Name);
    ok(!Control->ldctl_iscritical == !Critical, "%s: critical is %u, expected %u\n", Name, Control->ldctl_iscritical, Critical);
    Describe(Text, Text + sizeof(Text), (const BYTE *)Control->ldctl_value.bv_val, Control->ldctl_value.bv_len);
    ok(!strcmp(Text, Expected), "%s: value %s, expected %s\n", Name, Text, Expected);
}

static void TestControls(LDAP *Ldap)
{
    typedef ULONG (CDECL *PAGE_FN)(LDAP *, ULONG, BERVAL *, UCHAR, LDAPControlW **);
    typedef ULONG (CDECL *SORT_FN)(LDAP *, LDAPSortKeyW **, UCHAR, LDAPControlW **);
    typedef ULONG (CDECL *ENCODE_FN)(LDAP *, LDAPSortKeyW **, LDAPControlW *, BOOLEAN);
    typedef INT (CDECL *VLV_FN)(LDAP *, LDAPVLVInfo *, UCHAR, LDAPControlW **);
    static BYTE SortAnswer[] = { 0x30, 7, 0x0a, 1, 0x10, 0x80, 2, 'c', 'n' };
    static BYTE VlvAnswer[] = { 0x30, 14, 0x02, 1, 4, 0x02, 1, 100, 0x0a, 1, 0, 0x04, 3, 'c', 't', 'x' };
    LDAPControlW *Control, *List[2] = { 0 }, Encoded = { 0 }, Answer = { 0 };
    LDAPSortKeyW Key = { Str(Wide, "cn"), NULL, TRUE }, Second = { Str(Wide, "sn"), Str(Wide, "2.5.13.3"), FALSE }, *Keys[] = { &Key, &Second, NULL };
    static const char SortValue[] = "30(30(04'cn'81=ff)30(04'sn'80'2.5.13.3'))";
    LDAPVLVInfo Info = { LDAP_VLVINFO_VERSION, 2, 3, 4, 5 };
    BERVAL Cookie = { 3, (char *)"abc" }, *Value = NULL;
    ULONG Critical, Count, Position, Code;
    void *Attribute;
    int Error;

    for (Critical = 0; Critical < 2; Critical++)
    {
        Control = NULL;
        ok(((PAGE_FN)GetLdap(Names[CREATE_PAGE]))(Ldap, 50, &Cookie, (UCHAR)Critical, &Control) == LDAP_SUCCESS, "%s failed\n", Names[CREATE_PAGE]);
        CheckControl(Control, Names[CREATE_PAGE], PAGE_OID, Critical, "30(02=3204'abc')");
        List[0] = Control;
        Count = 0;
        ok(((ULONG (CDECL *)(LDAP *, LDAPControlW **, ULONG *, BERVAL **))GetLdap(Names[PARSE_PAGE]))(Ldap, List, &Count, &Value) == LDAP_SUCCESS, "%s failed\n", Names[PARSE_PAGE]);
        ok(Count == 50 && Value && Value->bv_len == 3 && !memcmp(Value->bv_val, "abc", 3), "%s: wrong data, count %lu\n", Names[PARSE_PAGE], Count);
        ber_bvfree(Value);
        ok(((ULONG (CDECL *)(LDAP *, LDAPControlW **, ULONG *, void **))GetLdap(Names[PARSE_SORT]))(Ldap, List, &Code, &Attribute) == LDAP_CONTROL_NOT_FOUND, "%s found a control\n", Names[PARSE_SORT]);
        Free(CONTROL_FREE, Control);

        /* RFC 2891 */
        Control = NULL;
        ok(((SORT_FN)GetLdap(Names[CREATE_SORT]))(Ldap, Keys, (UCHAR)Critical, &Control) == LDAP_SUCCESS, "%s failed\n", Names[CREATE_SORT]);
        CheckControl(Control, Names[CREATE_SORT], "1.2.840.113556.1.4.473", Critical, SortValue);
        Free(CONTROL_FREE, Control);
        ok(((ENCODE_FN)GetLdap(Names[ENCODE_SORT]))(Ldap, Keys, &Encoded, (BOOLEAN)Critical) == LDAP_SUCCESS, "%s failed\n", Names[ENCODE_SORT]);
        CheckControl(&Encoded, Names[ENCODE_SORT], "1.2.840.113556.1.4.473", Critical, SortValue);

        /* draft-ietf-ldapext-ldapv3-vlv-09 */
        Control = NULL;
        ok(((VLV_FN)GetLdap(Names[CREATE_VLV]))(Ldap, &Info, (UCHAR)Critical, &Control) == LDAP_SUCCESS, "%s failed\n", Names[CREATE_VLV]);
        CheckControl(Control, Names[CREATE_VLV], "2.16.840.1.113730.3.4.9", Critical, "30(02=0202=03a0(02=0402=05))");
        Free(CONTROL_FREE, Control);
    }

    List[0] = &Answer;
    Answer.ldctl_oid = Str(Wide, "1.2.840.113556.1.4.474");
    Answer.ldctl_value.bv_len = sizeof(SortAnswer);
    Answer.ldctl_value.bv_val = (char *)SortAnswer;
    Attribute = NULL;
    ok(((ULONG (CDECL *)(LDAP *, LDAPControlW **, ULONG *, void **))GetLdap(Names[PARSE_SORT]))(Ldap, List, &Code, &Attribute) == LDAP_SUCCESS, "%s failed\n", Names[PARSE_SORT]);
    ok(Code == LDAP_NO_SUCH_ATTRIBUTE && SameStr(Wide, Attribute, "cn"), "%s: code 0x%lx\n", Names[PARSE_SORT], Code);
    Free(MEMFREE, Attribute);

    Answer.ldctl_oid = Str(Wide, "2.16.840.1.113730.3.4.10");
    Answer.ldctl_value.bv_len = sizeof(VlvAnswer);
    Answer.ldctl_value.bv_val = (char *)VlvAnswer;
    Value = NULL;
    ok(((INT (CDECL *)(LDAP *, LDAPControlW **, ULONG *, ULONG *, BERVAL **, INT *))GetLdap(Names[PARSE_VLV]))(Ldap, List, &Position, &Count, &Value, &Error) == LDAP_SUCCESS, "%s failed\n", Names[PARSE_VLV]);
    ok(Position == 4 && Count == 100 && Error == 0, "%s: position %lu, count %lu, error %d\n", Names[PARSE_VLV], Position, Count, Error);
    ok(Value && Value->bv_len == 3 && !memcmp(Value->bv_val, "ctx", 3), "%s: wrong context\n", Names[PARSE_VLV]);
    ber_bvfree(Value);

    /* The context is optional */
    VlvAnswer[1] = 9;
    Answer.ldctl_value.bv_len = 11;
    Value = (BERVAL *)1;
    ok(((INT (CDECL *)(LDAP *, LDAPControlW **, ULONG *, ULONG *, BERVAL **, INT *))GetLdap(Names[PARSE_VLV]))(Ldap, List, &Position, &Count, &Value, &Error) == LDAP_SUCCESS, "%s failed\n", Names[PARSE_VLV]);
    ok(Value == NULL, "%s: context %p\n", Names[PARSE_VLV], Value);
    VlvAnswer[1] = 14;

    /* So is each result */
    Answer.ldctl_value.bv_len = sizeof(VlvAnswer);
    ok(((INT (CDECL *)(LDAP *, LDAPControlW **, ULONG *, ULONG *, BERVAL **, INT *))GetLdap(Names[PARSE_VLV]))(Ldap, List, NULL, NULL, NULL, NULL) == LDAP_SUCCESS, "%s failed\n", Names[PARSE_VLV]);
    Position = Count = 0;
    ok(((INT (CDECL *)(LDAP *, LDAPControlW **, ULONG *, ULONG *, BERVAL **, INT *))GetLdap(Names[PARSE_VLV]))(Ldap, List, &Position, NULL, NULL, NULL) == LDAP_SUCCESS, "%s failed\n", Names[PARSE_VLV]);
    ok(Position == 4, "%s: position %lu\n", Names[PARSE_VLV], Position);
    ok(((INT (CDECL *)(LDAP *, LDAPControlW **, ULONG *, ULONG *, BERVAL **, INT *))GetLdap(Names[PARSE_VLV]))(Ldap, List, NULL, &Count, NULL, NULL) == LDAP_SUCCESS, "%s failed\n", Names[PARSE_VLV]);
    ok(Count == 100, "%s: count %lu\n", Names[PARSE_VLV], Count);
    Control = NULL;
    ok(((VLV_FN)GetLdap(Names[CREATE_VLV]))(Ldap, NULL, TRUE, &Control) != LDAP_SUCCESS && !Control, "%s made a control from nothing\n", Names[CREATE_VLV]);

    /* RFC 2891: the attribute of the answer is optional */
    SortAnswer[1] = 3;
    Answer.ldctl_oid = Str(Wide, "1.2.840.113556.1.4.474");
    Answer.ldctl_value.bv_len = 5;
    Answer.ldctl_value.bv_val = (char *)SortAnswer;
    Attribute = (void *)1;
    Code = 0;
    ok(((ULONG (CDECL *)(LDAP *, LDAPControlW **, ULONG *, void **))GetLdap(Names[PARSE_SORT]))(Ldap, List, &Code, &Attribute) == LDAP_SUCCESS, "%s failed\n", Names[PARSE_SORT]);
    ok(Code == LDAP_NO_SUCH_ATTRIBUTE && !Attribute, "%s: code 0x%lx, attribute %p\n", Names[PARSE_SORT], Code, Attribute);
    SortAnswer[1] = 7;
}

static void TestPages(LDAP *Ldap)
{
    LDAP_TIMEVAL Timeout = { 20 };
    LDAPMessage *Result = NULL;
    LDAPControlW **Controls = NULL;
    LDAPSearch *Search;
    ULONG Total = 0, Result2, Page, Code, Pass;
    void *Text, *Matched;

    Search = ((INIT_PAGE_FN)GetLdap(Names[SEARCH_INIT_PAGE]))(Ldap, Str(Wide, BASE), LDAP_SCOPE_SUBTREE, Str(Wide, "(objectClass=*)"), NULL, FALSE, NULL, NULL, 0, 0, NULL);
    ok(Search != NULL, "%s failed\n", Names[SEARCH_INIT_PAGE]);
    if (!Search)
        return;
    for (Page = 0; Page < 2; Page++)
    {
        Result = NULL;
        Result2 = ldap_get_next_page_s(Ldap, Search, &Timeout, 1, &Total, &Result);
        ok(Result2 == LDAP_SUCCESS, "Page %lu has the result 0x%lx\n", Page, Result2);
        if (!Result)
            break;
        ok(ldap_count_entries(Ldap, Result) == 1, "Page %lu has %lu entries\n", Page, ldap_count_entries(Ldap, Result));
        Text = ((GET_FN)GetLdap(Names[GET_VALUES]))(Ldap, ldap_first_entry(Ldap, Result), Str(Wide, "cn"));
        ok(Text && SameStr(Wide, *(void **)Text, Page ? "two" : "one"), "Page %lu has another entry\n", Page);
        Free(VALUE_FREE, Text);
        for (Pass = 0; Pass < 2; Pass++)
        {
            Controls = NULL;
            Matched = Text = NULL;
            ok(((PARSE_RESULT_FN)GetLdap(Names[PARSE_RESULT]))(Ldap, Result, &Code, &Matched, &Text, NULL, &Controls, FALSE) == LDAP_SUCCESS, "%s failed\n", Names[PARSE_RESULT]);
            ok(Controls && SameStr(Wide, Controls[0]->ldctl_oid, PAGE_OID) && !Controls[1], "%s: wrong controls\n", Names[PARSE_RESULT]);
            ok(((FREE_FN)GetLdap(Names[Pass ? FREE_CONTROLS : CONTROLS_FREE]))(Controls) == LDAP_SUCCESS, "The controls were not freed\n");
            Free(MEMFREE, Matched);
            Free(MEMFREE, Text);
        }
        ldap_msgfree(Result);
    }
    Result = NULL;
    Result2 = ldap_get_next_page_s(Ldap, Search, &Timeout, 1, &Total, &Result);
    ok(Result2 == LDAP_NO_RESULTS_RETURNED, "After the last page: 0x%lx\n", Result2);
    ok(ldap_search_abandon_page(Ldap, Search) == LDAP_SUCCESS, "ldap_search_abandon_page failed\n");

    /* RFC 2891: the sort control goes with each page */
    {
        LDAPSortKeyW Key = { Str(Wide, "cn"), NULL, TRUE }, *Keys[] = { &Key, NULL };

        Search = ((INIT_PAGE_FN)GetLdap(Names[SEARCH_INIT_PAGE]))(Ldap, Str(Wide, BASE), LDAP_SCOPE_SUBTREE, Str(Wide, "(objectClass=*)"), NULL, FALSE, NULL, NULL, 0, 0, (void *)Keys);
        ok(Search != NULL, "%s failed\n", Names[SEARCH_INIT_PAGE]);
        for (Page = 0; Search && Page < 2; Page++)
        {
            Result = NULL;
            ok(ldap_get_next_page_s(Ldap, Search, &Timeout, 1, &Total, &Result) == LDAP_SUCCESS, "Sorted page %lu failed\n", Page);
            ok(strstr(LastRequest, PAGE_OID) && strstr(LastRequest, "'1.2.840.113556.1.4.473'"), "Sorted page %lu: %s\n", Page, LastRequest);
            ldap_msgfree(Result);
        }
        if (Search)
            ldap_search_abandon_page(Ldap, Search);
    }

    /* Two references */
    Result = NULL;
    ldap_search_sA(Ldap, (char *)BASE, LDAP_SCOPE_SUBTREE, (char *)"(cn=references)", NULL, FALSE, &Result);
    ok(ldap_count_references(Ldap, Result) == 2, "%lu references\n", ldap_count_references(Ldap, Result));
    if (Result)
    {
        LDAPMessage *Second = ldap_next_reference(Ldap, ldap_first_reference(Ldap, Result));
        void **Addresses = NULL;

        ok(Second != NULL && Second != ldap_first_reference(Ldap, Result), "No second reference\n");
        if (Second)
        {
            ((ULONG (CDECL *)(LDAP *, LDAPMessage *, void ***))GetLdap(Names[PARSE_REFERENCE]))(Ldap, Second, &Addresses);
            ok(Addresses && SameStr(Wide, Addresses[0], "ldap://second/dc=y"), "Another reference\n");
            Free(VALUE_FREE, Addresses);
            ok(ldap_next_reference(Ldap, Second) == NULL, "There is a third reference\n");
        }
        ldap_msgfree(Result);
    }
}

static void TestNames(void)
{
    typedef void **(CDECL *EXPLODE_FN)(void *, ULONG);
    static const char *const Parts[] = { "cn=Ann Lee", "ou=b", "o=c", "c=de" };
    void *Dn = Str(Wide, "cn=Ann Lee,ou=b,o=c,c=de"), **List, *Text;
    ULONG Index, NoTypes;

    for (NoTypes = 0; NoTypes < 2; NoTypes++)
    {
        List = ((EXPLODE_FN)GetLdap(Names[EXPLODE_DN]))(Dn, NoTypes);
        ok(List != NULL, "%s failed\n", Names[EXPLODE_DN]);
        for (Index = 0; List && Index < RTL_NUMBER_OF(Parts) && List[Index]; Index++)
            ok(SameStr(Wide, List[Index], NoTypes ? strchr(Parts[Index], '=') + 1 : Parts[Index]), "%s: wrong part %lu\n", Names[EXPLODE_DN], Index);
        ok(Index == RTL_NUMBER_OF(Parts) && !List[Index], "%s: %lu parts\n", Names[EXPLODE_DN], Index);
        Free(VALUE_FREE, List);
    }
    ok(((EXPLODE_FN)GetLdap(Names[EXPLODE_DN]))(Str(Wide, "no name"), 0) == NULL, "%s accepted a wrong name\n", Names[EXPLODE_DN]);

    /* RFC 1781 */
    Text = ((void *(CDECL *)(void *))GetLdap(Names[DN2UFN]))(Dn);
    ok(SameStr(Wide, Text, "Ann Lee, b, c, de"), "%s: wrong text\n", Names[DN2UFN]);
    Free(MEMFREE, Text);
}

static void TestBer(void)
{
    BERVAL *Flat = NULL, *Copy, **Vector = NULL, First = { 1, (char *)"x" }, Second = { 2, (char *)"yz" }, *Array[] = { &First, &Second, NULL };
    BerElement *Ber = ber_alloc_t(LBER_USE_DER);
    char Text[128], *Opaque = NULL, *String = NULL;
    ULONG Length = 0, Tag;
    int Number = 0, Flag = 0;

    /* X.690: tag, length, value */
    ok(Ber != NULL, "ber_alloc_t failed\n");
    ok(ber_printf(Ber, (char *)"{isb{V}}", 300, "ab", TRUE, Array) != -1, "ber_printf failed\n");
    ok(ber_flatten(Ber, &Flat) == 0, "ber_flatten failed\n");
    ber_free(Ber, 1);
    if (!Flat)
        return;
    Describe(Text, Text + sizeof(Text), (const BYTE *)Flat->bv_val, Flat->bv_len);
    ok(!strcmp(Text, "30(02=012c04'ab'01=ff30(04'x'04'yz'))"), "Data %s\n", Text);

    Copy = ber_bvdup(Flat);
    ok(Copy && Copy != Flat && Copy->bv_val != Flat->bv_val && Copy->bv_len == Flat->bv_len && !memcmp(Copy->bv_val, Flat->bv_val, Flat->bv_len), "ber_bvdup made no copy\n");

    Ber = Copy ? ber_init(Flat) : NULL;
    ok(Ber != NULL, "ber_init failed\n");
    if (!Ber)
        goto Cleanup;
    ok(ber_peek_tag(Ber, &Length) == 0x30, "Wrong tag\n");
    ok(ber_scanf(Ber, (char *)"{iabV}", &Number, &String, &Flag, &Vector) != LBER_ERROR, "ber_scanf failed\n");
    ok(Number == 300 && String && !strcmp(String, "ab") && Flag, "Values %d '%s' %d\n", Number, String, Flag);
    ok(Vector && Vector[0]->bv_len == 1 && Vector[1]->bv_len == 2 && !memcmp(Vector[1]->bv_val, "yz", 2) && !Vector[2], "Wrong vector\n");
    ldap_memfreeA(String);
    if (Vector)
        ber_bvecfree(Vector);
    ber_free(Ber, 1);

    Ber = ber_init(Copy);
    ok(Ber != NULL, "ber_init failed\n");
    if (!Ber)
        goto Cleanup;
    Tag = ber_first_element(Ber, &Length, &Opaque);
    ok(Tag == 0x02 && Length == 2, "First element 0x%lx, %lu bytes\n", Tag, Length);
    ok(ber_scanf(Ber, (char *)"i", &Number) != LBER_ERROR && Number == 300, "Number %d\n", Number);
    Tag = ber_next_element(Ber, &Length, Opaque);
    ok(Tag == 0x04 && Length == 2, "Second element 0x%lx, %lu bytes\n", Tag, Length);
    ber_free(Ber, 1);

    Ber = ber_init(Copy);
    ok(Ber != NULL, "ber_init failed\n");
    if (!Ber)
        goto Cleanup;
    ok(ber_skip_tag(Ber, &Length) == 0x30, "Wrong tag\n");
    ok(ber_peek_tag(Ber, &Length) == 0x02 && Length == 2, "ber_skip_tag did not move\n");
    ber_free(Ber, 1);

Cleanup:
    if (Copy)
        ber_bvfree(Copy);
    ber_bvfree(Flat);
}

/* X.690: a bit string starts with the number of unused bits in its last byte */
static void TestBitString(void)
{
    static BYTE Data[6 + 0x40000] = { 0x03, 0x83, 0x04, 0x00, 0x01, 0x04 };
    static BYTE Short[] = { 0x03, 0x02, 0x00, 0xa5 };
    BERVAL Large = { sizeof(Data), (char *)Data }, Small = { sizeof(Short), (char *)Short };
    BerElement *Ber;
    char *Bits = NULL;
    ULONG Count = 0;

    Ber = ber_init(&Small);
    ok(Ber != NULL, "ber_init failed\n");
    if (!Ber)
        return;
    ok(ber_scanf(Ber, (char *)"B", &Bits, &Count) != LBER_ERROR, "ber_scanf failed\n");
    ok(Count == 8 && Bits && (BYTE)Bits[0] == 0xa5, "%lu bits\n", Count);
    ldap_memfreeA(Bits);
    ber_free(Ber, 1);

    /* The count is in bits: as many bytes would be far behind the data */
    memset(Data + 6, 0xa5, sizeof(Data) - 6);
    Bits = NULL;
    Ber = ber_init(&Large);
    ok(Ber != NULL, "ber_init failed\n");
    if (!Ber)
        return;
    ok(ber_scanf(Ber, (char *)"B", &Bits, &Count) != LBER_ERROR, "ber_scanf failed\n");
    ok(Count == 0x40000 * 8 - 4, "%lu bits\n", Count);
    ok(Bits && !memcmp(Bits, Data + 6, 0x40000), "Wrong bits\n");
    ldap_memfreeA(Bits);
    ber_free(Ber, 1);
}

static void TestEmptySequence(void)
{
    static const char *const Formats[] = { "v", "V" };
    BERVAL Data = { 2, (char *)"\x30\x00" };
    BerElement *Ber;
    void *Result;
    ULONG Index;

    for (Index = 0; Index < RTL_NUMBER_OF(Formats); Index++)
    {
        Ber = ber_init(&Data);
        ok(Ber != NULL, "ber_init failed\n");
        if (!Ber)
            continue;
        Result = (void *)1;
        ok(ber_scanf(Ber, (char *)Formats[Index], &Result) != LBER_ERROR, "%s: ber_scanf failed\n", Formats[Index]);
        ok(Result == NULL, "%s: %p\n", Formats[Index], Result);
        ber_free(Ber, 1);
    }
}

static void TestUnicode(void)
{
    /* RFC 3629 */
    static const WCHAR Source[] = L"a\x00e4\x20ac";
    static const char Utf8[] = "a\xc3\xa4\xe2\x82\xac";
    char Bytes[16];
    WCHAR Wides[16];

    ok(LdapUnicodeToUTF8(Source, 3, NULL, 0) == 6, "Wrong size\n");
    ok(LdapUnicodeToUTF8(Source, 3, Bytes, sizeof(Bytes)) == 6 && !memcmp(Bytes, Utf8, 6), "Wrong bytes\n");
    ok(LdapUnicodeToUTF8(Source, 3, Bytes, 5) == 0, "A small buffer was enough\n");
    ok(LdapUTF8ToUnicode(Utf8, 6, NULL, 0) == 3, "Wrong size\n");
    ok(LdapUTF8ToUnicode(Utf8, 6, Wides, 16) == 3 && !memcmp(Wides, Source, 6), "Wrong characters\n");
    ok(LdapUTF8ToUnicode(Utf8, 6, Wides, 2) == 0, "A small buffer was enough\n");
}

START_TEST(LdapResults)
{
    SOCKET Listener = StartServer();
    ULONG Version = LDAP_VERSION3, Form;
    LDAP *Ldap;

    ok(Listener != INVALID_SOCKET, "There is no server\n");
    if (Listener == INVALID_SOCKET)
        return;
    TestBer();
    TestBitString();
    TestEmptySequence();
    TestUnicode();
    for (Form = 0; Form < 3; Form++)
    {
        Wide = Form == 2;
        Names = AllNames[Form];
        TestNames();
        Ldap = ldap_initA((char *)"127.0.0.1", ServerPort);
        ldap_set_optionA(Ldap, LDAP_OPT_PROTOCOL_VERSION, &Version);
        ldap_set_optionA(Ldap, LDAP_OPT_REFERRALS, LDAP_OPT_OFF);
        ok(ldap_simple_bind_sA(Ldap, (char *)"cn=user", (char *)"secret") == LDAP_SUCCESS, "The bind failed\n");
        TestSearch(Ldap);
        TestControls(Ldap);
        TestPages(Ldap);
        ldap_unbind(Ldap);
    }
    closesocket(Listener);
}
