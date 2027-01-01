/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test for the bytes that the LDAP client sends for each request, and for its result codes
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "ldapserver.h"

typedef ULONG (CDECL *FN2)(LDAP *, void *);
typedef ULONG (CDECL *FN3)(LDAP *, void *, void *);
typedef ULONG (CDECL *FN4)(LDAP *, void *, void *, void *);
typedef ULONG (CDECL *FN4I)(LDAP *, void *, void *, ULONG);
typedef ULONG (CDECL *FN5)(LDAP *, void *, void *, void *, void *);
typedef ULONG (CDECL *FN6)(LDAP *, void *, void *, void *, void *, void *);
typedef ULONG (CDECL *FN7)(LDAP *, void *, void *, void *, void *, void *, void *);
typedef ULONG (CDECL *FN8)(LDAP *, void *, void *, void *, void *, void *, void *, void *);
typedef ULONG (CDECL *RENAME)(LDAP *, void *, void *, void *, INT, void *, void *, ULONG *);
typedef ULONG (CDECL *RENAME_S)(LDAP *, void *, void *, void *, INT, void *, void *);
typedef ULONG (CDECL *OPTION)(LDAP *, int, void *);

static BOOL Wide;
static const char *Name;

static void CheckRequest(const char *Expected)
{
    ok(!strcmp(LastRequest, Expected), "%s sent %s, expected %s\n", Name, LastRequest, Expected);
}

static void CheckSync(ULONG Result, ULONG Code, const char *Expected)
{
    ok(Result == Code, "%s returned 0x%lx, expected 0x%lx\n", Name, Result, Code);
    CheckRequest(Expected);
}

static void CheckAsync(LDAP *Ldap, ULONG Id, ULONG Type, ULONG Code, const char *Expected)
{
    LDAP_TIMEVAL Timeout = { 20 };
    LDAPMessage *Message = NULL;
    ULONG Result;

    ok(Id != ~0u && Id != 0, "%s has the message %lu\n", Name, Id);
    Result = ldap_result(Ldap, Id, LDAP_MSG_ALL, &Timeout, &Message);
    ok(Result == Type, "%s: the message has the type 0x%lx, expected 0x%lx\n", Name, Result, Type);
    if (Message)
    {
        ok(ldap_result2error(Ldap, Message, FALSE) == Code, "%s: result 0x%lx, expected 0x%lx\n", Name, ldap_result2error(Ldap, Message, FALSE), Code);
        ok(ldap_conn_from_msg(Ldap, Message) == Ldap, "%s: another connection\n", Name);
        ldap_msgfree(Message);
    }
    CheckRequest(Expected);
}

static void *MakeControl(void **List)
{
    static LDAPControlW Control;

    Control.ldctl_oid = Str(Wide, "1.2.3");
    Control.ldctl_value.bv_len = 3;
    Control.ldctl_value.bv_val = (char *)"val";
    Control.ldctl_iscritical = TRUE;
    List[0] = &Control;
    List[1] = NULL;
    return List;
}

#define CONTROL "a0(30(04'1.2.3'01=ff04'val'))"

static void TestBind(LDAP *Ldap, const char *const *Names)
{
    static const char Expected[] = "60(02=0304'cn=user'80'secret')";
    void *User = Str(Wide, "cn=user"), *Secret = Str(Wide, "secret");

    Name = Names[0];
    CheckAsync(Ldap, ((FN3)GetLdap(Name))(Ldap, User, Secret), LDAP_RES_BIND, LDAP_SUCCESS, Expected);
    Name = Names[1];
    CheckSync(((FN3)GetLdap(Name))(Ldap, User, Secret), LDAP_SUCCESS, Expected);
    CheckSync(((FN3)GetLdap(Name))(Ldap, Str(Wide, "cn=wrong"), Secret), LDAP_INVALID_CREDENTIALS, "60(02=0304'cn=wrong'80'secret')");
    Name = Names[2];
    CheckAsync(Ldap, ((FN4I)GetLdap(Name))(Ldap, User, Secret, LDAP_AUTH_SIMPLE), LDAP_RES_BIND, LDAP_SUCCESS, Expected);
    Name = Names[3];
    CheckSync(((FN4I)GetLdap(Name))(Ldap, User, Secret, LDAP_AUTH_SIMPLE), LDAP_SUCCESS, Expected);
}

static void TestSaslBind(LDAP *Ldap, const char *const *Names)
{
    BERVAL Token = { 3, (char *)"tok" }, *Answer = (BERVAL *)1;
    int Id = -1;

    Name = Names[0];
    ok(((FN7)GetLdap(Name))(Ldap, Str(Wide, "cn=user"), Str(Wide, "TEST"), &Token, NULL, NULL, &Id) == LDAP_SUCCESS, "%s failed\n", Name);
    CheckAsync(Ldap, Id, LDAP_RES_BIND, LDAP_SUCCESS, "60(02=0304'cn=user'a3(04'TEST'04'tok'))");
    Name = Names[1];
    CheckSync(((FN7)GetLdap(Name))(Ldap, Str(Wide, "cn=user"), Str(Wide, "TEST"), &Token, NULL, NULL, &Answer), LDAP_SUCCESS,
              "60(02=0304'cn=user'a3(04'TEST'04'tok'))");
    ok(Answer == NULL, "%s: the server sent no data, but there is %p\n", Name, Answer);

    /* RFC 4513, 5.2.1: a bind in two steps; the first answer has the challenge */
    Token.bv_len = 5;
    Token.bv_val = (char *)"first";
    Answer = NULL;
    CheckSync(((FN7)GetLdap(Name))(Ldap, Str(Wide, "cn=user"), Str(Wide, "STEPS"), &Token, NULL, NULL, &Answer), LDAP_SASL_BIND_IN_PROGRESS,
              "60(02=0304'cn=user'a3(04'STEPS'04'first'))");
    ok(Answer && Answer->bv_len == 9 && !memcmp(Answer->bv_val, "challenge", 9), "%s: no challenge\n", Name);
    ber_bvfree(Answer);
    Token.bv_len = 6;
    Token.bv_val = (char *)"second";
    CheckSync(((FN7)GetLdap(Name))(Ldap, Str(Wide, "cn=user"), Str(Wide, "STEPS"), &Token, NULL, NULL, &Answer), LDAP_SUCCESS,
              "60(02=0304'cn=user'a3(04'STEPS'04'second'))");
}

/* Add and modify take the same arguments */
static void TestChange(LDAP *Ldap, const char *const *Names, BOOL Modify)
{
    const char *Plain = Modify ? "66(04'cn=new'30(30(0a=0230(04'sn'31(04'X'04'Yz')))30(0a=0130(04'l'31()))))"
                               : "68(04'cn=new'30(30(04'sn'31(04'X'04'Yz'))))";
    const char *Missing = Modify ? "66(04'cn=missing'30(30(0a=0230(04'sn'31(04'X'04'Yz')))30(0a=0130(04'l'31()))))"
                                 : "68(04'cn=missing'30(30(04'sn'31(04'X'04'Yz'))))";
    void *Values[] = { Str(Wide, "X"), Str(Wide, "Yz"), NULL }, *Controls[2], *Changes[3];
    char Expected[256];
    LDAPModW First, Second;
    ULONG Id = ~0u, Type = Modify ? LDAP_RES_MODIFY : LDAP_RES_ADD;
    void *Dn = Str(Wide, "cn=new");

    First.mod_op = Modify ? LDAP_MOD_REPLACE : LDAP_MOD_ADD;
    First.mod_type = Str(Wide, "sn");
    First.mod_vals.modv_strvals = (PWCHAR *)Values;
    Second.mod_op = LDAP_MOD_DELETE;
    Second.mod_type = Str(Wide, "l");
    Second.mod_vals.modv_strvals = NULL;
    Changes[0] = &First;
    Changes[1] = Modify ? &Second : NULL;
    Changes[2] = NULL;
    sprintf(Expected, "%s" CONTROL, Plain);
    MakeControl(Controls);

    Name = Names[0];
    CheckAsync(Ldap, ((FN3)GetLdap(Name))(Ldap, Dn, Changes), Type, LDAP_SUCCESS, Plain);
    Name = Names[1];
    CheckSync(((FN3)GetLdap(Name))(Ldap, Dn, Changes), LDAP_SUCCESS, Plain);
    CheckSync(((FN3)GetLdap(Name))(Ldap, Str(Wide, "cn=missing"), Changes), LDAP_NO_SUCH_OBJECT, Missing);
    Name = Names[2];
    ok(((FN6)GetLdap(Name))(Ldap, Dn, Changes, Controls, NULL, &Id) == LDAP_SUCCESS, "%s failed\n", Name);
    CheckAsync(Ldap, Id, Type, LDAP_SUCCESS, Expected);
    Name = Names[3];
    CheckSync(((FN5)GetLdap(Name))(Ldap, Dn, Changes, Controls, NULL), LDAP_SUCCESS, Expected);

    if (Modify)
    {
        /* A deletion with binary values and no value deletes the whole attribute */
        Second.mod_op = LDAP_MOD_DELETE | LDAP_MOD_BVALUES;
        Second.mod_vals.modv_bvals = NULL;
        Name = Names[1];
        CheckSync(((FN3)GetLdap(Name))(Ldap, Dn, &Changes[1]), LDAP_SUCCESS, "66(04'cn=new'30(30(0a=0130(04'l'31()))))");
    }
}

static void TestDelete(LDAP *Ldap, const char *const *Names)
{
    void *Dn = Str(Wide, "cn=old"), *Controls[2];
    ULONG Id = ~0u;

    MakeControl(Controls);
    Name = Names[0];
    CheckAsync(Ldap, ((FN2)GetLdap(Name))(Ldap, Dn), LDAP_RES_DELETE, LDAP_SUCCESS, "4a'cn=old'");
    Name = Names[1];
    CheckSync(((FN2)GetLdap(Name))(Ldap, Dn), LDAP_SUCCESS, "4a'cn=old'");
    CheckSync(((FN2)GetLdap(Name))(Ldap, Str(Wide, "cn=missing")), LDAP_NO_SUCH_OBJECT, "4a'cn=missing'");
    Name = Names[2];
    ok(((FN5)GetLdap(Name))(Ldap, Dn, Controls, NULL, &Id) == LDAP_SUCCESS, "%s failed\n", Name);
    CheckAsync(Ldap, Id, LDAP_RES_DELETE, LDAP_SUCCESS, "4a'cn=old'" CONTROL);
    Name = Names[3];
    CheckSync(((FN4)GetLdap(Name))(Ldap, Dn, Controls, NULL), LDAP_SUCCESS, "4a'cn=old'" CONTROL);
}

static void TestCompare(LDAP *Ldap, const char *const *Names)
{
    static const char Yes[] = "6e(04'cn=a'30(04'sn'04'yes'))", No[] = "6e(04'cn=a'30(04'sn'04'no'))";
    void *Dn = Str(Wide, "cn=a"), *Type = Str(Wide, "sn"), *Controls[2];
    BERVAL Data = { 3, (char *)"yes" };
    ULONG Id = ~0u;

    MakeControl(Controls);
    Name = Names[0];
    CheckAsync(Ldap, ((FN4)GetLdap(Name))(Ldap, Dn, Type, Str(Wide, "yes")), LDAP_RES_COMPARE, LDAP_COMPARE_TRUE, Yes);
    Name = Names[1];
    CheckSync(((FN4)GetLdap(Name))(Ldap, Dn, Type, Str(Wide, "yes")), LDAP_COMPARE_TRUE, Yes);
    CheckSync(((FN4)GetLdap(Name))(Ldap, Dn, Type, Str(Wide, "no")), LDAP_COMPARE_FALSE, No);
    Name = Names[2];
    ok(((FN8)GetLdap(Name))(Ldap, Dn, Type, Str(Wide, "no"), NULL, NULL, NULL, &Id) == LDAP_SUCCESS, "%s failed\n", Name);
    CheckAsync(Ldap, Id, LDAP_RES_COMPARE, LDAP_COMPARE_FALSE, No);
    Name = Names[3];
    CheckSync(((FN7)GetLdap(Name))(Ldap, Dn, Type, NULL, &Data, Controls, NULL), LDAP_COMPARE_TRUE, "6e(04'cn=a'30(04'sn'04'yes'))" CONTROL);
}

static void TestRename(LDAP *Ldap, const char *const *Names)
{
    void *Dn = Str(Wide, "cn=a,dc=x"), *New = Str(Wide, "cn=b"), *Parent = Str(Wide, "dc=y");
    ULONG Id = ~0u;

    /* The documentation does not say whether the calls without a flag keep the old name */
    Name = Names[0];
    Id = ((FN3)GetLdap(Name))(Ldap, Dn, New);
    CheckAsync(Ldap, Id, LDAP_RES_MODRDN, LDAP_SUCCESS, strstr(LastRequest, "01=00") ? "6c(04'cn=a,dc=x'04'cn=b'01=00)" : "6c(04'cn=a,dc=x'04'cn=b'01=ff)");
    Name = Names[1];
    ok(((FN3)GetLdap(Name))(Ldap, Dn, New) == LDAP_SUCCESS, "%s failed\n", Name);
    ok(!strncmp(LastRequest, "6c(04'cn=a,dc=x'04'cn=b'01=", 27), "%s sent %s\n", Name, LastRequest);
    ok(((FN3)GetLdap(Name))(Ldap, Str(Wide, "cn=missing"), New) == LDAP_NO_SUCH_OBJECT, "%s found the name\n", Name);
    Name = Names[2];
    CheckAsync(Ldap, ((FN4I)GetLdap(Name))(Ldap, Dn, New, TRUE), LDAP_RES_MODRDN, LDAP_SUCCESS, "6c(04'cn=a,dc=x'04'cn=b'01=ff)");
    Name = Names[3];
    CheckSync(((FN4I)GetLdap(Name))(Ldap, Dn, New, FALSE), LDAP_SUCCESS, "6c(04'cn=a,dc=x'04'cn=b'01=00)");
    Name = Names[4];
    ok(((RENAME)GetLdap(Name))(Ldap, Dn, New, Parent, TRUE, NULL, NULL, &Id) == LDAP_SUCCESS, "%s failed\n", Name);
    CheckAsync(Ldap, Id, LDAP_RES_MODRDN, LDAP_SUCCESS, "6c(04'cn=a,dc=x'04'cn=b'01=ff80'dc=y')");
    Name = Names[5];
    CheckSync(((RENAME_S)GetLdap(Name))(Ldap, Dn, New, Parent, FALSE, NULL, NULL), LDAP_SUCCESS, "6c(04'cn=a,dc=x'04'cn=b'01=0080'dc=y')");
}

static void FreeText(void *Text)
{
    if (Wide)
        ldap_memfreeW(Text);
    else
        ldap_memfreeA(Text);
}

static void CheckMissing(LDAP *Ldap, const char *const *Names, const char *Request)
{
    BERVAL Data = { 7, (char *)Request }, *RetData = (BERVAL *)1;
    void *RetOid = (void *)1;
    LDAP_TIMEVAL Timeout = { 20 };
    LDAPMessage *Message = NULL;
    ULONG Id = ~0u, Result;

    ((FN6)GetLdap(Names[0]))(Ldap, Str(Wide, "1.2.3.4"), &Data, NULL, NULL, &Id);
    ldap_result(Ldap, Id, LDAP_MSG_ALL, &Timeout, &Message);
    Name = Names[2];
    Result = ((ULONG (CDECL *)(LDAP *, LDAPMessage *, void **, BERVAL **, BOOLEAN))GetLdap(Name))(Ldap, Message, &RetOid, &RetData, TRUE);
    ok(Result == LDAP_SUCCESS, "%s: 0x%lx\n", Name, Result);
    if (!strcmp(Request, "no name"))
    {
        ok(RetOid == NULL, "%s: the name %p was not sent\n", Name, RetOid);
        ok(RetData && RetData != (BERVAL *)1 && RetData->bv_len == 4, "%s: no data\n", Name);
        if (RetData != (BERVAL *)1)
            ber_bvfree(RetData);
    }
    else
    {
        ok(RetData == NULL, "%s: the data %p was not sent\n", Name, RetData);
        ok(RetOid != (void *)1 && SameStr(Wide, RetOid, "1.2.3.4"), "%s: wrong identifier\n", Name);
        if (RetOid != (void *)1)
            FreeText(RetOid);
    }
}

static void TestExtended(LDAP *Ldap, const char *const *Names)
{
    void *Oid = Str(Wide, "1.2.3.4"), *RetOid = NULL, *Controls[2];
    BERVAL Data = { 4, (char *)"ping" }, *RetData = NULL;
    LDAP_TIMEVAL Timeout = { 20 };
    LDAPMessage *Message = NULL;
    ULONG Id = ~0u;

    MakeControl(Controls);
    Name = Names[0];
    ok(((FN6)GetLdap(Name))(Ldap, Oid, &Data, Controls, NULL, &Id) == LDAP_SUCCESS, "%s failed\n", Name);
    ok(ldap_result(Ldap, Id, LDAP_MSG_ALL, &Timeout, &Message) == LDAP_RES_EXTENDED, "%s: wrong type\n", Name);
    CheckRequest("77(80'1.2.3.4'81'ping')" CONTROL);
    Name = Names[2];
    ok(((ULONG (CDECL *)(LDAP *, LDAPMessage *, void **, BERVAL **, BOOLEAN))GetLdap(Name))(Ldap, Message, &RetOid, &RetData, TRUE) == LDAP_SUCCESS, "%s failed\n", Name);
    ok(SameStr(Wide, RetOid, "1.2.3.4"), "%s: wrong identifier\n", Name);
    ok(RetData && RetData->bv_len == 4 && !memcmp(RetData->bv_val, "pong", 4), "%s: wrong data\n", Name);
    FreeText(RetOid);
    ber_bvfree(RetData);

    /* RFC 4511, 4.12: the name and the data are optional */
    CheckMissing(Ldap, Names, "no name");
    CheckMissing(Ldap, Names, "no data");

    if (!Names[1])
        return;
    RetOid = NULL;
    RetData = NULL;
    Name = Names[1];
    CheckSync(((FN7)GetLdap(Name))(Ldap, Oid, &Data, NULL, NULL, &RetOid, &RetData), LDAP_SUCCESS, "77(80'1.2.3.4'81'ping')");
    ok(SameStr(Wide, RetOid, "1.2.3.4"), "%s: wrong identifier\n", Name);
    ok(RetData && RetData->bv_len == 4 && !memcmp(RetData->bv_val, "pong", 4), "%s: wrong data\n", Name);
    FreeText(RetOid);
    ber_bvfree(RetData);
}

static void TestOptions(LDAP *Ldap, const char *Get, const char *Set)
{
    static const int Options[] = { LDAP_OPT_SIZELIMIT, LDAP_OPT_TIMELIMIT };
    OPTION pGet = (OPTION)GetLdap(Get), pSet = (OPTION)GetLdap(Set);
    ULONG Index, Value, Error;

    for (Index = 0; Index < RTL_NUMBER_OF(Options); Index++)
    {
        Value = 7;
        ok(pSet(Ldap, Options[Index], &Value) == LDAP_SUCCESS, "%s failed\n", Set);
        Value = 0xcccccccc;
        ok(pGet(Ldap, Options[Index], &Value) == LDAP_SUCCESS, "%s failed\n", Get);
        ok(Value == 7, "%s: option %d is %lu\n", Get, Options[Index], Value);
        Value = 0;
        pSet(Ldap, Options[Index], &Value);
    }
    ok(ldap_delete_sA(Ldap, (char *)"cn=missing") == LDAP_NO_SUCH_OBJECT, "The name was found\n");
    ok(pGet(Ldap, LDAP_OPT_ERROR_NUMBER, &Error) == LDAP_SUCCESS && Error == LDAP_NO_SUCH_OBJECT, "%s: error 0x%lx\n", Get, Error);
}

static void TestAbandon(LDAP *Ldap)
{
    LDAP_TIMEVAL Timeout = { 0, 200000 };
    LDAPMessage *Message = NULL;
    ULONG Id, Result;

    Id = ldap_searchA(Ldap, (char *)"cn=silent", LDAP_SCOPE_BASE, (char *)"(objectClass=*)", NULL, FALSE);
    Result = ldap_result(Ldap, Id, LDAP_MSG_ALL, &Timeout, &Message);
    ok(Result == 0, "A request without an answer has the result 0x%lx\n", Result);
    ResetEvent(RequestEvent);
    ok(ldap_abandon(Ldap, Id) == LDAP_SUCCESS, "ldap_abandon failed\n");
    ok(WaitForSingleObject(RequestEvent, 10000) == WAIT_OBJECT_0, "The server got nothing\n");
    ok(!strncmp(LastRequest, "50", 2), "ldap_abandon sent %s\n", LastRequest);
}

static const char *const Bind[][4] = {
    { "ldap_simple_bind", "ldap_simple_bind_s", "ldap_bind", "ldap_bind_s" },
    { "ldap_simple_bindA", "ldap_simple_bind_sA", "ldap_bindA", "ldap_bind_sA" },
    { "ldap_simple_bindW", "ldap_simple_bind_sW", "ldap_bindW", "ldap_bind_sW" } };
static const char *const Sasl[][2] = {
    { "ldap_sasl_bindA", "ldap_sasl_bind_sA" }, { "ldap_sasl_bindA", "ldap_sasl_bind_sA" }, { "ldap_sasl_bindW", "ldap_sasl_bind_sW" } };
static const char *const Add[][4] = {
    { "ldap_add", "ldap_add_s", "ldap_add_ext", "ldap_add_ext_s" },
    { "ldap_addA", "ldap_add_sA", "ldap_add_extA", "ldap_add_ext_sA" },
    { "ldap_addW", "ldap_add_sW", "ldap_add_extW", "ldap_add_ext_sW" } };
static const char *const Modify[][4] = {
    { "ldap_modify", "ldap_modify_s", "ldap_modify_ext", "ldap_modify_ext_s" },
    { "ldap_modifyA", "ldap_modify_sA", "ldap_modify_extA", "ldap_modify_ext_sA" },
    { "ldap_modifyW", "ldap_modify_sW", "ldap_modify_extW", "ldap_modify_ext_sW" } };
static const char *const Delete[][4] = {
    { "ldap_delete", "ldap_delete_s", "ldap_delete_ext", "ldap_delete_ext_s" },
    { "ldap_deleteA", "ldap_delete_sA", "ldap_delete_extA", "ldap_delete_ext_sA" },
    { "ldap_deleteW", "ldap_delete_sW", "ldap_delete_extW", "ldap_delete_ext_sW" } };
static const char *const Compare[][4] = {
    { "ldap_compare", "ldap_compare_s", "ldap_compare_ext", "ldap_compare_ext_s" },
    { "ldap_compareA", "ldap_compare_sA", "ldap_compare_extA", "ldap_compare_ext_sA" },
    { "ldap_compareW", "ldap_compare_sW", "ldap_compare_extW", "ldap_compare_ext_sW" } };
static const char *const Rename[][6] = {
    { "ldap_modrdn", "ldap_modrdn_s", "ldap_modrdn2", "ldap_modrdn2_s", "ldap_rename_ext", "ldap_rename_ext_s" },
    { "ldap_modrdnA", "ldap_modrdn_sA", "ldap_modrdn2A", "ldap_modrdn2_sA", "ldap_rename_extA", "ldap_rename_ext_sA" },
    { "ldap_modrdnW", "ldap_modrdn_sW", "ldap_modrdn2W", "ldap_modrdn2_sW", "ldap_rename_extW", "ldap_rename_ext_sW" } };
static const char *const Extended[][3] = {
    { "ldap_extended_operation", NULL, "ldap_parse_extended_resultA" },
    { "ldap_extended_operationA", "ldap_extended_operation_sA", "ldap_parse_extended_resultA" },
    { "ldap_extended_operationW", "ldap_extended_operation_sW", "ldap_parse_extended_resultW" } };
static const char *const Options[][2] = {
    { "ldap_get_option", "ldap_set_option" }, { "ldap_get_optionA", "ldap_set_optionA" }, { "ldap_get_optionW", "ldap_set_optionW" } };
static const char *const Init[] = { "ldap_init", "ldap_initA", "ldap_initW" };
static const char *const Open[] = { "ldap_open", "ldap_openA", "ldap_openW" };
static const char *const SslInit[] = { "ldap_sslinit", "ldap_sslinitA", "ldap_sslinitW" };

static void TestForm(ULONG Form)
{
    ULONG Version = LDAP_VERSION3;
    LDAP *Ldap;

    Wide = Form == 2;
    trace("%s\n", Init[Form]);
    Ldap = ((LDAP *(CDECL *)(void *, ULONG))GetLdap(Init[Form]))(Str(Wide, "127.0.0.1"), ServerPort);
    ok(Ldap != NULL, "%s failed\n", Init[Form]);
    ok(ldap_set_optionW(Ldap, LDAP_OPT_PROTOCOL_VERSION, &Version) == LDAP_SUCCESS, "The version was refused\n");
    ok(ldap_connect(Ldap, NULL) == LDAP_SUCCESS, "ldap_connect failed\n");
    TestBind(Ldap, Bind[Form]);
    TestSaslBind(Ldap, Sasl[Form]);
    TestChange(Ldap, Add[Form], FALSE);
    TestChange(Ldap, Modify[Form], TRUE);
    TestDelete(Ldap, Delete[Form]);
    TestCompare(Ldap, Compare[Form]);
    TestRename(Ldap, Rename[Form]);
    TestExtended(Ldap, Extended[Form]);
    TestOptions(Ldap, Options[Form][0], Options[Form][1]);
    TestAbandon(Ldap);
    ResetEvent(RequestEvent);
    ok(ldap_unbind(Ldap) == LDAP_SUCCESS, "ldap_unbind failed\n");
    ok(WaitForSingleObject(RequestEvent, 10000) == WAIT_OBJECT_0, "The server got nothing\n");
    ok(!strcmp(LastRequest, "42''"), "ldap_unbind sent %s\n", LastRequest);

    /* ldap_open connects at once, ldap_sslinit without security is ldap_init */
    Connections = 0;
    Ldap = ((LDAP *(CDECL *)(void *, ULONG))GetLdap(Open[Form]))(Str(Wide, "127.0.0.1"), ServerPort);
    ok(Ldap != NULL, "%s failed\n", Open[Form]);
    for (Version = 0; Version < 100 && !Connections; Version++)
        Sleep(50);
    ok(Connections == 1, "%s made %ld connections\n", Open[Form], Connections);
    ok(ldap_unbind_s(Ldap) == LDAP_SUCCESS, "ldap_unbind_s failed\n");
    Ldap = ((LDAP *(CDECL *)(void *, ULONG, int))GetLdap(SslInit[Form]))(Str(Wide, "127.0.0.1"), ServerPort, 0);
    ok(Ldap != NULL, "%s failed\n", SslInit[Form]);
    ok(ldap_connect(Ldap, NULL) == LDAP_SUCCESS, "ldap_connect failed\n");
    ldap_unbind(Ldap);
}

START_TEST(LdapRequests)
{
    SOCKET Listener = StartServer();
    ULONG Form;
    LDAP *Ldap;

    ok(Listener != INVALID_SOCKET, "There is no server\n");
    if (Listener == INVALID_SOCKET)
        return;
    TestForm(0);
    TestForm(1);
    TestForm(2);
    closesocket(Listener);

    /* Nobody listens on the port any more */
    Ldap = ldap_initA((char *)"127.0.0.1", ServerPort);
    ok(ldap_connect(Ldap, NULL) == LDAP_SERVER_DOWN, "The connection has the wrong result\n");
    ldap_unbind(Ldap);
    for (Form = 0; Form < 3; Form++)
    {
        SetLastError(0xdead);
        Ldap = ((LDAP *(CDECL *)(void *, ULONG))GetLdap(Open[Form]))(Str(Form == 2, "127.0.0.1"), ServerPort);
        ok(!Ldap, "%s connected\n", Open[Form]);
        ok(LdapGetLastError() == LDAP_SERVER_DOWN, "%s: error 0x%lx\n", Open[Form], LdapGetLastError());
    }
}
