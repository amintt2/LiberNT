/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test which interface of a class ITypeInfo::Invoke calls
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define COBJMACROS
#include <apitest.h>
#include <ole2.h>

static const GUID EventId = {0x5b0d2e10,0x7d5a,0x4c3f,{0x8a,0x21,0x3c,0x55,0x10,0x7e,0x4b,0x01}};
static const GUID OtherId = {0x5b0d2e10,0x7d5a,0x4c3f,{0x8a,0x21,0x3c,0x55,0x10,0x7e,0x4b,0x02}};
static const GUID MainId = {0x5b0d2e10,0x7d5a,0x4c3f,{0x8a,0x21,0x3c,0x55,0x10,0x7e,0x4b,0x03}};

#ifdef _WIN64
#define TEST_SYSKIND SYS_WIN64
#else
#define TEST_SYSKIND SYS_WIN32
#endif

/* Each interface has one method with the member id 1, in another place of the table */
static ULONG Called;

static HRESULT STDMETHODCALLTYPE QueryInterface(void *This, REFIID Id, void **Object) { *Object = NULL; return E_NOINTERFACE; }
static ULONG STDMETHODCALLTYPE AddRef(void *This) { return 2; }
static ULONG STDMETHODCALLTYPE Release(void *This) { return 1; }
static HRESULT STDMETHODCALLTYPE Slot3(void *This) { Called |= 1; return S_OK; }
static HRESULT STDMETHODCALLTYPE Slot4(void *This) { Called |= 2; return S_OK; }
static HRESULT STDMETHODCALLTYPE Slot5(void *This) { Called |= 4; return S_OK; }

static void *Table[] = { QueryInterface, AddRef, Release, Slot3, Slot4, Slot5 };
static void *Object = Table;

static ITypeInfo *CreateInterface(ICreateTypeLib2 *Library, PCWSTR Name, const GUID *Id, UINT Place)
{
    ICreateTypeInfo *Create = NULL;
    ITypeInfo *Info = NULL;
    HRESULT hr;
    UINT Index;

    hr = ICreateTypeLib2_CreateTypeInfo(Library, (LPOLESTR)Name, TKIND_INTERFACE, &Create);
    ok(hr == S_OK, "CreateTypeInfo returned 0x%lx\n", hr);
    if (hr != S_OK)
        return NULL;
    ICreateTypeInfo_SetGuid(Create, Id);
    for (Index = 0; Index <= Place; Index++)
    {
        FUNCDESC Function = { 0 };

        Function.memid = Index == Place ? 1 : 100 + Index;
        Function.funckind = FUNC_PUREVIRTUAL;
        Function.invkind = INVOKE_FUNC;
        Function.callconv = CC_STDCALL;
        Function.oVft = (SHORT)((3 + Index) * sizeof(void *));
        Function.elemdescFunc.tdesc.vt = VT_HRESULT;
        hr = ICreateTypeInfo_AddFuncDesc(Create, Index, &Function);
        ok(hr == S_OK, "AddFuncDesc returned 0x%lx\n", hr);
    }
    hr = ICreateTypeInfo_LayOut(Create);
    ok(hr == S_OK, "LayOut returned 0x%lx\n", hr);
    ICreateTypeInfo_QueryInterface(Create, &IID_ITypeInfo, (void **)&Info);
    ICreateTypeInfo_Release(Create);
    return Info;
}

static void CheckClass(ICreateTypeLib2 *Library, PCWSTR Name, ITypeInfo **Interfaces, const INT *Flags, UINT Count, HRESULT Expected, ULONG Method)
{
    ICreateTypeInfo *Create = NULL;
    ITypeInfo *Class = NULL;
    DISPPARAMS Parameters = { 0 };
    VARIANT Result;
    HREFTYPE Reference;
    HRESULT hr;
    UINT Index;

    hr = ICreateTypeLib2_CreateTypeInfo(Library, (LPOLESTR)Name, TKIND_COCLASS, &Create);
    ok(hr == S_OK, "%S: CreateTypeInfo returned 0x%lx\n", Name, hr);
    if (hr != S_OK)
        return;
    for (Index = 0; Index < Count; Index++)
    {
        hr = ICreateTypeInfo_AddRefTypeInfo(Create, Interfaces[Index], &Reference);
        ok(hr == S_OK, "%S: AddRefTypeInfo returned 0x%lx\n", Name, hr);
        hr = ICreateTypeInfo_AddImplType(Create, Index, Reference);
        ok(hr == S_OK, "%S: AddImplType returned 0x%lx\n", Name, hr);
        hr = ICreateTypeInfo_SetImplTypeFlags(Create, Index, Flags[Index]);
        ok(hr == S_OK, "%S: SetImplTypeFlags returned 0x%lx\n", Name, hr);
    }
    ICreateTypeInfo_QueryInterface(Create, &IID_ITypeInfo, (void **)&Class);
    Called = 0;
    VariantInit(&Result);
    hr = ITypeInfo_Invoke(Class, &Object, 1, DISPATCH_METHOD, &Parameters, &Result, NULL, NULL);
    ok(hr == Expected, "%S: Invoke returned 0x%lx, expected 0x%lx\n", Name, hr, Expected);
    ok(Called == Method, "%S: called the methods 0x%lx, expected 0x%lx\n", Name, Called, Method);
    ITypeInfo_Release(Class);
    ICreateTypeInfo_Release(Create);
}

START_TEST(ClassInvoke)
{
    static const INT Default[] = { IMPLTYPEFLAG_FDEFAULT | IMPLTYPEFLAG_FSOURCE, 0, IMPLTYPEFLAG_FDEFAULT };
    static const INT None[] = { IMPLTYPEFLAG_FSOURCE, 0, 0 };
    static const INT Events[] = { IMPLTYPEFLAG_FDEFAULT | IMPLTYPEFLAG_FSOURCE };
    ICreateTypeLib2 *Library = NULL;
    ITypeInfo *Interfaces[3];
    WCHAR Path[MAX_PATH];
    HRESULT hr;
    UINT Index;

    /* The library is never saved */
    GetTempPathW(MAX_PATH, Path);
    lstrcatW(Path, L"ClassInvoke.tlb");
    hr = CreateTypeLib2(TEST_SYSKIND, Path, &Library);
    ok(hr == S_OK, "CreateTypeLib2 returned 0x%lx\n", hr);
    if (hr != S_OK)
        return;
    Interfaces[0] = CreateInterface(Library, L"Events", &EventId, 0);
    Interfaces[1] = CreateInterface(Library, L"Other", &OtherId, 1);
    Interfaces[2] = CreateInterface(Library, L"Main", &MainId, 2);
    if (Interfaces[0] && Interfaces[1] && Interfaces[2])
    {
        /* A source interface is one that the object calls, not one that it implements. Without a mark the first of
           the others is the default one. */
        CheckClass(Library, L"MarkedClass", Interfaces, Default, 3, S_OK, 4);
        CheckClass(Library, L"PlainClass", Interfaces, None, 3, S_OK, 2);
        CheckClass(Library, L"SourceClass", Interfaces, Events, 1, DISP_E_MEMBERNOTFOUND, 0);
    }
    for (Index = 0; Index < 3; Index++)
        if (Interfaces[Index])
            ITypeInfo_Release(Interfaces[Index]);
    ICreateTypeLib2_Release(Library);
}
