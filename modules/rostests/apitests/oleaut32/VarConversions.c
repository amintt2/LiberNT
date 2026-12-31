/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test Automation conversions and helpers that have no other test
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define COBJMACROS
#include <apitest.h>
#include <math.h>
#include <objbase.h>
#include <oleauto.h>
#include <olectl.h>

#define LCID_US MAKELCID(MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US), SORT_DEFAULT)

#define ok_result(Call, Expected) \
    do \
    { \
        HRESULT Result_ = (Call); \
        ok(Result_ == (Expected), "%s: %#lx, expected %#lx\n", #Call, Result_, (HRESULT)(Expected)); \
    } while (0)

/* An object whose default property has the value Property */
static VARIANT Property;

static HRESULT STDMETHODCALLTYPE QueryInterface(IDispatch *This, REFIID Iid, void **Object)
{
    *Object = NULL;
    if (!IsEqualIID(Iid, &IID_IUnknown) && !IsEqualIID(Iid, &IID_IDispatch))
        return E_NOINTERFACE;
    *Object = This;
    return S_OK;
}

static ULONG STDMETHODCALLTYPE AddRef(IDispatch *This)
{
    return 2;
}

static ULONG STDMETHODCALLTYPE Release(IDispatch *This)
{
    return 1;
}

static HRESULT STDMETHODCALLTYPE GetTypeInfoCount(IDispatch *This, UINT *Count)
{
    *Count = 0;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE GetTypeInfo(IDispatch *This, UINT Index, LCID Lcid, ITypeInfo **Info)
{
    return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE GetIDsOfNames(IDispatch *This, REFIID Iid, LPOLESTR *Names, UINT Count, LCID Lcid, DISPID *Ids)
{
    return DISP_E_UNKNOWNNAME;
}

static HRESULT STDMETHODCALLTYPE Invoke(IDispatch *This, DISPID Id, REFIID Iid, LCID Lcid, WORD Flags, DISPPARAMS *Parameters,
                                        VARIANT *Result, EXCEPINFO *Exception, UINT *Argument)
{
    if (Id != DISPID_VALUE || !(Flags & DISPATCH_PROPERTYGET))
        return DISP_E_MEMBERNOTFOUND;
    VariantInit(Result);
    return VariantCopy(Result, &Property);
}

static IDispatchVtbl Methods = { QueryInterface, AddRef, Release, GetTypeInfoCount, GetTypeInfo, GetIDsOfNames, Invoke };
static IDispatch Object = { &Methods };

#define CHECK_DISP(Function, Type, Condition) \
    do \
    { \
        Type Value; \
        memset(&Value, 0, sizeof(Value)); \
        V_VT(&Property) = VT_I4; \
        V_I4(&Property) = 42; \
        ok_result(Function(&Object, LCID_US, &Value), S_OK); \
        ok(Condition, #Function ": wrong value\n"); \
        V_VT(&Property) = VT_BSTR; \
        V_BSTR(&Property) = Word; \
        ok_result(Function(&Object, LCID_US, &Value), DISP_E_TYPEMISMATCH); \
    } while (0)

static void TestFromDispatch(void)
{
    BSTR Word = SysAllocString(L"word"), Text = NULL;

    CHECK_DISP(VarI1FromDisp, signed char, Value == 42);
    CHECK_DISP(VarI2FromDisp, SHORT, Value == 42);
    CHECK_DISP(VarI4FromDisp, LONG, Value == 42);
    CHECK_DISP(VarI8FromDisp, LONG64, Value == 42);
    CHECK_DISP(VarUI2FromDisp, USHORT, Value == 42);
    CHECK_DISP(VarUI4FromDisp, ULONG, Value == 42);
    CHECK_DISP(VarUI8FromDisp, ULONG64, Value == 42);
    CHECK_DISP(VarR4FromDisp, FLOAT, Value == 42);
    CHECK_DISP(VarR8FromDisp, DOUBLE, Value == 42);
    CHECK_DISP(VarDateFromDisp, DATE, Value == 42);
    CHECK_DISP(VarCyFromDisp, CY, Value.int64 == 420000);
    CHECK_DISP(VarDecFromDisp, DECIMAL, Value.Lo64 == 42 && !Value.Hi32 && !Value.scale && !Value.sign);
    CHECK_DISP(VarBoolFromDisp, VARIANT_BOOL, Value == VARIANT_TRUE);

    ok_result(VarBstrFromDisp(&Object, LCID_US, 0, &Text), S_OK);
    ok_wstr(Text, L"word");
    SysFreeString(Text);
    V_VT(&Property) = VT_I4;
    V_I4(&Property) = 42;
    ok_result(VarBstrFromDisp(&Object, LCID_US, 0, &Text), S_OK);
    ok_wstr(Text, L"42");
    SysFreeString(Text);
    SysFreeString(Word);
}

#define CHECK_BSTR(Call, Expected) \
    do \
    { \
        BSTR Text = NULL; \
        ok_result(Call, S_OK); \
        ok(Text && !wcscmp(Text, Expected), "%s: \"%ls\", expected \"%ls\"\n", #Call, Text, Expected); \
        SysFreeString(Text); \
    } while (0)

static void TestText(void)
{
    VARIANT Value;
    BSTR Null = NULL;
    WCHAR Name[80];

    CHECK_BSTR(VarBstrFromI1(-128, LCID_US, 0, &Text), L"-128");
    CHECK_BSTR(VarBstrFromI1(127, LCID_US, 0, &Text), L"127");
    CHECK_BSTR(VarBstrFromI2(-32768, LCID_US, 0, &Text), L"-32768");
    CHECK_BSTR(VarBstrFromI8(-9223372036854775807LL - 1, LCID_US, 0, &Text), L"-9223372036854775808");
    CHECK_BSTR(VarBstrFromUI1(255, LCID_US, 0, &Text), L"255");
    CHECK_BSTR(VarBstrFromUI2(65535, LCID_US, 0, &Text), L"65535");
    CHECK_BSTR(VarBstrFromUI4(4294967295u, LCID_US, 0, &Text), L"4294967295");
    CHECK_BSTR(VarBstrFromUI8(18446744073709551615ull, LCID_US, 0, &Text), L"18446744073709551615");
    CHECK_BSTR(VarBstrFromUI8(0, LCID_US, 0, &Text), L"0");
    ok_result(VarBstrFromI1(1, LCID_US, 0, NULL), E_INVALIDARG);
    ok_result(VarBstrFromI2(1, LCID_US, 0, NULL), E_INVALIDARG);
    ok_result(VarBstrFromI8(1, LCID_US, 0, NULL), E_INVALIDARG);
    ok_result(VarBstrFromUI1(1, LCID_US, 0, NULL), E_INVALIDARG);
    ok_result(VarBstrFromUI2(1, LCID_US, 0, NULL), E_INVALIDARG);
    ok_result(VarBstrFromUI4(1, LCID_US, 0, NULL), E_INVALIDARG);
    ok_result(VarBstrFromUI8(1, LCID_US, 0, NULL), E_INVALIDARG);

    V_VT(&Value) = VT_R8;
    V_R8(&Value) = 0.1234;
    CHECK_BSTR(VarFormatPercent(&Value, 2, 0, 0, 0, 0, &Text), L"12.34%");
    CHECK_BSTR(VarFormatPercent(&Value, 0, 0, 0, 0, 0, &Text), L"12%");
    ok_result(VarFormatPercent(NULL, 2, 0, 0, 0, 0, &Null), E_INVALIDARG);

    GetLocaleInfoW(LOCALE_USER_DEFAULT, LOCALE_SMONTHNAME1, Name, 80);
    CHECK_BSTR(VarMonthName(1, 0, 0, &Text), Name);
    GetLocaleInfoW(LOCALE_USER_DEFAULT, LOCALE_SABBREVMONTHNAME12, Name, 80);
    CHECK_BSTR(VarMonthName(12, 1, 0, &Text), Name);
    ok_result(VarMonthName(13, 0, 0, &Null), E_INVALIDARG);
    ok_result(VarMonthName(0, 0, 0, &Null), E_INVALIDARG);
}

static void TestNumbers(void)
{
    CY Money = { { 0 } };
    DECIMAL Number, Result;
    UDATE Broken = { { 2000, 1, 6, 1, 12, 0, 0, 0 }, 1 };
    DATE Date = 0;
    double Power = 0;
    VARIANT_BOOL Truth;

    ok_result(VarCyFromStr(L"12.3456", LCID_US, 0, &Money), S_OK);
    ok(Money.int64 == 123456, "%I64d\n", Money.int64);
    ok_result(VarCyFromStr(L"-1", LCID_US, 0, &Money), S_OK);
    ok(Money.int64 == -10000, "%I64d\n", Money.int64);
    ok_result(VarCyFromStr(L"word", LCID_US, 0, &Money), DISP_E_TYPEMISMATCH);
    /* The largest currency value is 922337203685477.5807 */
    ok_result(VarCyFromStr(L"922337203685478", LCID_US, 0, &Money), DISP_E_OVERFLOW);

    ok_result(VarBoolFromUI4(0, &Truth), S_OK);
    ok_int(Truth, VARIANT_FALSE);
    ok_result(VarBoolFromUI4(0x80000000, &Truth), S_OK);
    ok_int(Truth, VARIANT_TRUE);

    /* 1 January 2000 is day 36526 */
    ok_result(VarDateFromUdateEx(&Broken, LCID_US, 0, &Date), S_OK);
    ok(Date == 36526.5, "%f\n", Date);
    Broken.st.wYear = 10000;
    ok_result(VarDateFromUdateEx(&Broken, LCID_US, 0, &Date), E_INVALIDARG);

    /* Fix cuts, Int goes down */
    VarDecFromR8(-1.5, &Number);
    ok_result(VarDecFix(&Number, &Result), S_OK);
    ok(VarDecCmpR8(&Result, -1) == VARCMP_EQ, "wrong value\n");
    ok_result(VarDecInt(&Number, &Result), S_OK);
    ok(VarDecCmpR8(&Result, -2) == VARCMP_EQ, "wrong value\n");
    VarDecFromR8(1.5, &Number);
    VarDecInt(&Number, &Result);
    ok(VarDecCmpR8(&Result, 1) == VARCMP_EQ, "wrong value\n");
    Number.scale = 29;
    ok_result(VarDecFix(&Number, &Result), E_INVALIDARG);
    ok_result(VarDecInt(&Number, &Result), E_INVALIDARG);

    ok_result(VarR4CmpR8(1.5f, 1.5), VARCMP_EQ);
    ok_result(VarR4CmpR8(1.0f, 1.5), VARCMP_LT);
    ok_result(VarR4CmpR8(2.0f, 1.5), VARCMP_GT);
    ok_result(VarR8Pow(2, 10, &Power), S_OK);
    ok(Power == 1024, "%f\n", Power);
    ok_result(VarR8Pow(4, -0.5, &Power), S_OK);
    ok(Power == 0.5, "%f\n", Power);
}

static void TestArrays(void)
{
    BSTR Text = SysAllocString(L"ab"), Copy = NULL;
    SAFEARRAY *Array = NULL;
    VARTYPE Type = 0;
    LONG Low = -1, High = -1;
    BYTE *Data;
    IID Iid;

    ok_result(VectorFromBstr(Text, &Array), S_OK);
    SafeArrayGetVartype(Array, &Type);
    ok_int(Type, VT_UI1);
    SafeArrayGetLBound(Array, 1, &Low);
    SafeArrayGetUBound(Array, 1, &High);
    ok_int(Low, 0);
    ok_int(High, 3);
    SafeArrayAccessData(Array, (void **)&Data);
    ok(!memcmp(Data, L"ab", 4), "wrong bytes\n");
    SafeArrayUnaccessData(Array);
    ok_result(BstrFromVector(Array, &Copy), S_OK);
    ok_wstr(Copy, L"ab");
    SysFreeString(Copy);
    SafeArrayDestroy(Array);
    ok_result(VectorFromBstr(Text, NULL), E_INVALIDARG);
    ok_result(BstrFromVector(NULL, &Copy), E_INVALIDARG);
    SysFreeString(Text);

    Array = SafeArrayCreateVectorEx(VT_I4, 2, 5, NULL);
    SafeArrayGetLBound(Array, 1, &Low);
    SafeArrayGetUBound(Array, 1, &High);
    ok_int(Low, 2);
    ok_int(High, 6);
    ok_int(SafeArrayGetElemsize(Array), 4);
    SafeArrayDestroy(Array);
    Array = SafeArrayCreateVectorEx(VT_DISPATCH, 0, 1, (void *)&IID_IPicture);
    ok_result(SafeArrayGetIID(Array, &Iid), S_OK);
    ok(IsEqualIID(&Iid, &IID_IPicture), "wrong interface\n");
    SafeArrayDestroy(Array);
    ok(SafeArrayCreateVectorEx(VT_RECORD, 0, 1, NULL) == NULL, "records without a description\n");
}

static void TestHelpers(void)
{
    static const CLSID Class = { 0x6d1c8a55, 0x3b0e, 0x4f3c, { 0x91, 0x20, 0x5a, 0x7e, 0x10, 0x2b, 0x44, 0x8d } };
    COLORREF Color = 0;
    IUnknown *Active = NULL;
    DWORD Cookie = 0;
    ULONG Hash;

    ok_result(OleTranslateColor(0x00112233, NULL, &Color), S_OK);
    ok_hex(Color, 0x00112233);
    ok_result(OleTranslateColor(0x80000000 | COLOR_WINDOW, NULL, &Color), S_OK);
    ok_hex(Color, GetSysColor(COLOR_WINDOW));
    ok_result(OleTranslateColor(0x800000ff, NULL, &Color), E_INVALIDARG);

    Hash = LHashValOfNameSysA(SYS_WIN32, LCID_US, "Member");
    ok(Hash != 0, "no hash\n");
    ok_hex(Hash, LHashValOfNameSys(SYS_WIN32, LCID_US, L"Member"));
    ok_hex(LHashValOfNameSysA(SYS_WIN32, LCID_US, "mEMBER"), Hash);
    ok_hex(LHashValOfNameSysA(SYS_WIN32, LCID_US, NULL), 0);

    CoInitialize(NULL);
    ok_result(GetActiveObject(&Class, NULL, &Active), MK_E_UNAVAILABLE);
    ok_result(RegisterActiveObject((IUnknown *)&Object, &Class, ACTIVEOBJECT_STRONG, &Cookie), S_OK);
    ok(Cookie != 0, "no cookie\n");
    ok_result(GetActiveObject(&Class, NULL, &Active), S_OK);
    ok(Active == (IUnknown *)&Object, "another object\n");
    ok_result(RevokeActiveObject(Cookie, NULL), S_OK);
    Active = NULL;
    ok_result(GetActiveObject(&Class, NULL, &Active), MK_E_UNAVAILABLE);
    ok_result(RegisterActiveObject((IUnknown *)&Object, &Class, ACTIVEOBJECT_STRONG, NULL), E_INVALIDARG);
    CoUninitialize();
}

struct calculator
{
    const void *const *Methods;
    LONG Base;
};

static LONG STDMETHODCALLTYPE Add(struct calculator *This, LONG a, LONG b)
{
    return This->Base + 10 * a + b;
}

static void TestInvoke(void)
{
    static const void *const Table[] = { Add };
    static PARAMDATA Names[] = { { (OLECHAR *)L"First", VT_I4 }, { (OLECHAR *)L"Second", VT_I4 } };
    static METHODDATA Method[] = { { (OLECHAR *)L"Add", Names, 7, 0, CC_STDCALL, 2, DISPATCH_METHOD, VT_I4 } };
    static INTERFACEDATA Interface = { Method, 1 };
    struct calculator Calculator = { Table, 1000 };
    OLECHAR *Wanted[] = { (OLECHAR *)L"add", (OLECHAR *)L"Second" }, *Unknown[] = { (OLECHAR *)L"Remove" };
    DISPID Ids[2] = { 0 };
    VARIANT Arguments[2], Result;
    DISPPARAMS Parameters = { Arguments, NULL, 2, 0 };
    ITypeInfo *Info = NULL;

    ok_result(CreateDispTypeInfo(&Interface, LCID_US, &Info), S_OK);
    if (!Info)
        return;
    ok_result(DispGetIDsOfNames(Info, Wanted, 2, Ids), S_OK);
    ok_int(Ids[0], 7);
    ok_int(Ids[1], 1);
    ok_result(DispGetIDsOfNames(Info, Unknown, 1, Ids), DISP_E_UNKNOWNNAME);
    ok_int(Ids[0], DISPID_UNKNOWN);

    /* The arguments are in reverse order */
    V_VT(&Arguments[0]) = VT_I4;
    V_I4(&Arguments[0]) = 2;
    V_VT(&Arguments[1]) = VT_I4;
    V_I4(&Arguments[1]) = 3;
    VariantInit(&Result);
    ok_result(DispInvoke(&Calculator, Info, 7, DISPATCH_METHOD, &Parameters, &Result, NULL, NULL), S_OK);
    ok_int(V_VT(&Result), VT_I4);
    ok_int(V_I4(&Result), 1032);
    ok_result(DispInvoke(&Calculator, Info, 8, DISPATCH_METHOD, &Parameters, &Result, NULL, NULL), DISP_E_MEMBERNOTFOUND);
    Parameters.cArgs = 1;
    ok_result(DispInvoke(&Calculator, Info, 7, DISPATCH_METHOD, &Parameters, &Result, NULL, NULL), DISP_E_BADPARAMCOUNT);
    ITypeInfo_Release(Info);
}

START_TEST(VarConversions)
{
    TestFromDispatch();
    TestText();
    TestNumbers();
    TestArrays();
    TestHelpers();
    TestInvoke();
}
