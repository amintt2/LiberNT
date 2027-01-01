/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test feature control, class objects, security ids and medium copies
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define COBJMACROS
#include <apitest.h>
#include <winreg.h>
#include <winuser.h>
#include <wingdi.h>
#include <aclapi.h>
#include <sddl.h>
#include <urlmon.h>
#include "override.h"

static HRESULT (WINAPI *pCoInternetIsFeatureEnabledForIUri)(INTERNETFEATURELIST, DWORD, IUri *, IInternetSecurityManagerEx2 *);
static HRESULT (WINAPI *pCompatFlagsFromClsid)(CLSID *, LPDWORD, LPDWORD);
static HRESULT (WINAPI *pGetComponentIDFromCLSSPEC)(uCLSSPEC *, LPSTR *);
static HRESULT (WINAPI *pIEInstallScope)(LPDWORD);
static HRESULT (WINAPI *pSetAccessForIEAppContainer)(HANDLE, IEObjectType, DWORD);
static BOOL (WINAPI *pWriteHitLogging)(LPHIT_LOGGING_INFO);

static const CLSID TestClass = {0x1c0d5a20, 0x5f2e, 0x4b7a, {0x91, 0x01, 0x22, 0x33, 0x44, 0x55, 0x66, 0x81}};
static const CLSID MonikerClass = {0x79eac9e0, 0xbaf9, 0x11ce, {0x8c, 0x82, 0x00, 0xaa, 0x00, 0x4b, 0xa9, 0x0b}};
static const CLSID NoClass = {0x1c0d5a21, 0x5f2e, 0x4b7a, {0x91, 0x01, 0x22, 0x33, 0x44, 0x55, 0x66, 0x82}};

#define TEST_CLASS L"{1C0D5A20-5F2E-4B7A-9101-223344556681}"
#define TEST_FEATURE L"{1C0D5A22-5F2E-4B7A-9101-223344556683}"
#define COMPAT_KEY L"Software\\Microsoft\\Internet Explorer\\ActiveX Compatibility\\" TEST_CLASS
#define SETUP_KEY L"Software\\Microsoft\\Active Setup\\"
#define IE_CONTAINER L"S-1-15-2-1430448594-2639229838-973813799-439329657-1197984847-4069167804-1277922394"

static DWORD Policy, LastAction;
static HRESULT PolicyResult;

static HRESULT STDMETHODCALLTYPE ProcessAction(IInternetSecurityManagerEx2 *This, IUri *Uri, DWORD Action, BYTE *Out,
                                               DWORD OutSize, BYTE *Context, DWORD ContextSize, DWORD Flags,
                                               DWORD_PTR Reserved, DWORD *OutFlags)
{
    LastAction = Action;
    ok(OutSize == sizeof(DWORD), "size %lu\n", OutSize);
    *(DWORD *)Out = Policy;
    return PolicyResult;
}

static void TestFeatureForUri(void)
{
    IInternetSecurityManagerEx2Vtbl Vtbl = { 0 };
    IInternetSecurityManagerEx2 Manager = { &Vtbl };
    IUri *Uri;
    HRESULT hr, Saved;

    Vtbl.ProcessUrlActionEx2 = ProcessAction;

    hr = CreateUri(L"http://www.example.com/", 0, 0, &Uri);
    ok(hr == S_OK, "hr %08lx\n", hr);

    Saved = CoInternetIsFeatureEnabled(FEATURE_MIME_SNIFFING, GET_FEATURE_FROM_PROCESS);
    CoInternetSetFeatureEnabled(FEATURE_MIME_SNIFFING, SET_FEATURE_ON_PROCESS, TRUE);

    Policy = URLPOLICY_ALLOW;
    PolicyResult = S_OK;
    hr = pCoInternetIsFeatureEnabledForIUri(FEATURE_MIME_SNIFFING, GET_FEATURE_FROM_PROCESS, Uri, &Manager);
    ok(hr == S_FALSE, "allowed: hr %08lx\n", hr);
    ok(LastAction == URLACTION_FEATURE_MIME_SNIFFING, "action %lx\n", LastAction);

    Policy = URLPOLICY_DISALLOW;
    PolicyResult = S_FALSE;
    hr = pCoInternetIsFeatureEnabledForIUri(FEATURE_MIME_SNIFFING, GET_FEATURE_FROM_PROCESS, Uri, &Manager);
    ok(hr == S_OK, "disallowed: hr %08lx\n", hr);

    CoInternetSetFeatureEnabled(FEATURE_MIME_SNIFFING, SET_FEATURE_ON_PROCESS, FALSE);
    LastAction = 0;
    hr = pCoInternetIsFeatureEnabledForIUri(FEATURE_MIME_SNIFFING, GET_FEATURE_FROM_PROCESS, Uri, &Manager);
    ok(hr == S_FALSE && !LastAction, "off: hr %08lx, action %lx\n", hr, LastAction);

    CoInternetSetFeatureEnabled(FEATURE_MIME_SNIFFING, SET_FEATURE_ON_PROCESS, Saved == S_OK);
    IUri_Release(Uri);
}

static void SetMachineValue(PCWSTR Key, PCWSTR Name, DWORD Type, const void *Value, DWORD Size)
{
    LSTATUS Status = RegSetKeyValueW(HKEY_LOCAL_MACHINE, Key, Name, Type, Value, Size);
    ok(Status == ERROR_SUCCESS, "%ls: %ld\n", Key, Status);
}

static void CheckVersion(DWORD High, DWORD Low, PCWSTR Url, BOOL Installed)
{
    IClassFactory *Factory = (void *)1;
    HRESULT hr;

    hr = CoGetClassObjectFromURL(&MonikerClass, Url, High, Low, NULL, NULL, CLSCTX_INPROC_SERVER, NULL,
                                 &IID_IClassFactory, (void **)&Factory);
    if (Installed)
        ok(hr == S_OK && Factory, "%lx.%lx: hr %08lx\n", High, Low, hr);
    else
        ok(hr != S_OK && !Factory, "%lx.%lx: hr %08lx, object %p\n", High, Low, hr, Factory);
    if (hr == S_OK && Factory)
        IClassFactory_Release(Factory);
}

static void TestCompatFlags(void)
{
    DWORD Compat = 1, Misc = 1, Value;
    IClassFactory *Factory;
    WCHAR KeyName[64];
    HRESULT hr;

    hr = pCompatFlagsFromClsid(NULL, &Compat, &Misc);
    ok(hr == E_INVALIDARG, "hr %08lx\n", hr);
    hr = pCompatFlagsFromClsid((CLSID *)&NoClass, &Compat, &Misc);
    ok(hr == S_FALSE && !Compat && !Misc, "hr %08lx, %lx %lx\n", hr, Compat, Misc);

    if (!ReplaceRoot(HKEY_LOCAL_MACHINE, KeyName))
        return;
    Value = 0x420;
    SetMachineValue(COMPAT_KEY, L"Compatibility Flags", REG_DWORD, &Value, sizeof(Value));
    hr = pCompatFlagsFromClsid((CLSID *)&TestClass, &Compat, &Misc);
    ok(hr == S_OK && Compat == 0x420 && !Misc, "hr %08lx, %lx %lx\n", hr, Compat, Misc);

    Value = 0x180;
    SetMachineValue(COMPAT_KEY, L"MiscStatus Flags", REG_DWORD, &Value, sizeof(Value));
    hr = pCompatFlagsFromClsid((CLSID *)&TestClass, &Compat, &Misc);
    ok(hr == S_OK && Compat == 0x420 && Misc == 0x180, "hr %08lx, %lx %lx\n", hr, Compat, Misc);
    RestoreRoot(HKEY_LOCAL_MACHINE, KeyName);

    hr = CoGetClassObjectFromURL(&MonikerClass, NULL, 0, 0, NULL, NULL, CLSCTX_INPROC_SERVER, NULL,
                                 &IID_IClassFactory, (void **)&Factory);
    ok(hr == S_OK, "hr %08lx\n", hr);
    if (hr == S_OK)
        IClassFactory_Release(Factory);

    /* The class of the http protocol is in urlmon.dll. Nothing answers at the URL. */
    CheckVersion(0, 1, NULL, TRUE);
    CheckVersion(0, 1, L"http://127.0.0.1:1/none.cab", TRUE);
    CheckVersion(0x7fffffff, 0, L"http://127.0.0.1:1/none.cab", FALSE);
    CheckVersion(0xffffffff, 0xffffffff, L"http://127.0.0.1:1/none.cab", FALSE);

    Factory = (void *)1;
    hr = CoGetClassObjectFromURL(&NoClass, NULL, 0, 0, NULL, NULL, CLSCTX_INPROC_SERVER, NULL,
                                 &IID_IClassFactory, (void **)&Factory);
    ok(FAILED(hr) && !Factory, "hr %08lx\n", hr);
}

static void TestFeatures(void)
{
    static const WCHAR Feature[] = TEST_FEATURE L"!7,01,20,0300", Id[] = L"LNTTEST", Version[] = L"7,01,20,0300";
    QUERYCONTEXT Query = { 0 };
    uCLSSPEC Spec;
    LPSTR Name = (LPSTR)1;
    WCHAR KeyName[64];
    DWORD Value = 1;
    HRESULT hr;

    Spec.tyspec = TYSPEC_CLSID;
    Spec.tagged_union.clsid = NoClass;
    hr = pGetComponentIDFromCLSSPEC(&Spec, &Name);
    ok(hr == S_FALSE, "hr %08lx\n", hr);
    hr = FaultInIEFeature(NULL, &Spec, NULL, FIEF_FLAG_PEEK);
    ok(hr == S_FALSE, "hr %08lx\n", hr);
    hr = pGetComponentIDFromCLSSPEC(NULL, &Name);
    ok(hr == E_INVALIDARG, "hr %08lx\n", hr);

    if (!ReplaceRoot(HKEY_LOCAL_MACHINE, KeyName))
        return;
    SetMachineValue(SETUP_KEY L"ClsidFeature", TEST_CLASS, REG_SZ, Feature, sizeof(Feature));
    SetMachineValue(SETUP_KEY L"FeatureComponentID", TEST_FEATURE, REG_SZ, Id, sizeof(Id));
    SetMachineValue(SETUP_KEY L"Installed Components\\" TEST_FEATURE, L"IsInstalled", REG_DWORD, &Value, sizeof(Value));
    SetMachineValue(SETUP_KEY L"Installed Components\\" TEST_FEATURE, L"Version", REG_SZ, Version, sizeof(Version));

    Spec.tagged_union.clsid = TestClass;
    Name = NULL;
    hr = pGetComponentIDFromCLSSPEC(&Spec, &Name);
    ok(hr == S_OK && Name && !strcmp(Name, "LNTTEST"), "hr %08lx, name %s\n", hr, Name);
    CoTaskMemFree(Name);

    hr = FaultInIEFeature(NULL, &Spec, &Query, FIEF_FLAG_PEEK);
    ok(hr == S_OK, "hr %08lx\n", hr);
    ok(Query.dwVersionHi == 0x00070001 && Query.dwVersionLo == 0x0014012c, "version %lx %lx\n",
       Query.dwVersionHi, Query.dwVersionLo);

    RestoreRoot(HKEY_LOCAL_MACHINE, KeyName);

    hr = pIEInstallScope(&Value);
    ok(hr == S_OK && (Value == 1 || Value == 2), "hr %08lx, scope %lu\n", hr, Value);
}

static void CheckIds(PCWSTR First, PCWSTR Second, HRESULT Expected)
{
    IInternetSecurityManager *Manager;
    BYTE Id1[256], Id2[256];
    DWORD Size1 = sizeof(Id1), Size2 = sizeof(Id2);
    HRESULT hr;

    hr = CoInternetCreateSecurityManager(NULL, &Manager, 0);
    ok(hr == S_OK, "hr %08lx\n", hr);
    hr = IInternetSecurityManager_GetSecurityId(Manager, First, Id1, &Size1, 0);
    ok(hr == S_OK, "%ls: hr %08lx\n", First, hr);
    hr = IInternetSecurityManager_GetSecurityId(Manager, Second, Id2, &Size2, 0);
    ok(hr == S_OK, "%ls: hr %08lx\n", Second, hr);
    hr = CompareSecurityIds(Id1, Size1, Id2, Size2, 0);
    ok(hr == Expected, "%ls and %ls: hr %08lx\n", First, Second, hr);
    IInternetSecurityManager_Release(Manager);
}

static void TestSecurityIds(void)
{
    BYTE Bad[] = { 1, 2 };

    CheckIds(L"http://www.example.com/a", L"http://www.example.com/b", S_OK);
    CheckIds(L"http://www.example.com/a", L"http://www.example.org/a", S_FALSE);
    CheckIds(L"http://192.168.1.10/a", L"http://192.168.1.11/a", S_FALSE);
    ok(CompareSecurityIds(NULL, 0, Bad, sizeof(Bad), 0) == E_INVALIDARG, "NULL accepted\n");
    ok(CompareSecurityIds(Bad, sizeof(Bad), Bad, sizeof(Bad), 0) == E_INVALIDARG, "bad id accepted\n");
}

static void TestContainerAccess(void)
{
    SECURITY_ATTRIBUTES Attributes = { sizeof(Attributes) };
    PSECURITY_DESCRIPTOR Descriptor;
    ACCESS_ALLOWED_ACE *Ace;
    BOOL Found = FALSE;
    HANDLE Event;
    PSID Sid;
    PACL Dacl;
    DWORD i, Error;
    HRESULT hr;

    ok(ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:(A;;GA;;;WD)", SDDL_REVISION_1,
                                                            &Attributes.lpSecurityDescriptor, NULL), "no descriptor\n");
    ok(ConvertStringSidToSidW(IE_CONTAINER, &Sid), "no sid\n");
    Event = CreateEventW(&Attributes, FALSE, FALSE, NULL);
    ok(Event != NULL, "no event\n");

    hr = pSetAccessForIEAppContainer(Event, IE_EPM_OBJECT_EVENT, EVENT_MODIFY_STATE);
    ok(hr == S_OK, "hr %08lx\n", hr);

    Error = GetSecurityInfo(Event, SE_KERNEL_OBJECT, DACL_SECURITY_INFORMATION, NULL, NULL, &Dacl, NULL, &Descriptor);
    ok(Error == ERROR_SUCCESS && Dacl, "error %lu\n", Error);
    if (Error == ERROR_SUCCESS && Dacl)
    {
        ok(Dacl->AceCount == 2, "%u entries\n", Dacl->AceCount);
        for (i = 0; i < Dacl->AceCount; i++)
        {
            if (GetAce(Dacl, i, (void **)&Ace) && EqualSid((PSID)&Ace->SidStart, Sid))
            {
                Found = TRUE;
                ok(Ace->Mask == EVENT_MODIFY_STATE, "mask %lx\n", Ace->Mask);
            }
        }
        LocalFree(Descriptor);
    }
    ok(Found, "container entry missing\n");

    CloseHandle(Event);
    LocalFree(Sid);
    LocalFree(Attributes.lpSecurityDescriptor);
}

static void TestMedium(void)
{
    STGMEDIUM Source = { TYMED_GDI }, Copy;
    METAFILEPICT *Picture;
    BITMAP Bitmap;
    HRESULT hr;

    Source.hBitmap = CreateBitmap(5, 7, 1, 1, NULL);
    hr = CopyStgMedium(&Source, &Copy);
    ok(hr == S_OK && Copy.hBitmap && Copy.hBitmap != Source.hBitmap, "hr %08lx\n", hr);
    ReleaseStgMedium(&Source);
    ok(GetObjectW(Copy.hBitmap, sizeof(Bitmap), &Bitmap) && Bitmap.bmWidth == 5 && Bitmap.bmHeight == 7, "wrong bitmap\n");
    ReleaseStgMedium(&Copy);

    Source.tymed = TYMED_MFPICT;
    Source.hMetaFilePict = GlobalAlloc(GMEM_MOVEABLE, sizeof(*Picture));
    Picture = GlobalLock(Source.hMetaFilePict);
    Picture->mm = MM_ANISOTROPIC;
    Picture->xExt = 11;
    Picture->yExt = 12;
    Picture->hMF = CloseMetaFile(CreateMetaFileW(NULL));
    GlobalUnlock(Source.hMetaFilePict);
    hr = CopyStgMedium(&Source, &Copy);
    ok(hr == S_OK && Copy.hMetaFilePict && Copy.hMetaFilePict != Source.hMetaFilePict, "hr %08lx\n", hr);
    ReleaseStgMedium(&Source);
    Picture = hr == S_OK ? GlobalLock(Copy.hMetaFilePict) : NULL;
    ok(Picture && Picture->xExt == 11 && Picture->yExt == 12, "wrong picture\n");
    ok(Picture && GetObjectType(Picture->hMF) == OBJ_METAFILE, "metafile not copied\n");
    if (Picture)
    {
        GlobalUnlock(Copy.hMetaFilePict);
        ReleaseStgMedium(&Copy);
    }
}

static void TestHitLogging(void)
{
    HIT_LOGGING_INFO Info = { sizeof(Info), (LPSTR)"http://www.example.com/lnt" };

    SetLastError(0xdeadbeef);
    ok(!pWriteHitLogging(&Info), "logged\n");
    ok(GetLastError() == ERROR_FILE_NOT_FOUND, "error %lu\n", GetLastError());
}

#define TEST_EXPORT(name, call) do { \
    p##name = (void *)GetProcAddress(Module, #name); \
    ok(p##name != NULL, #name " missing\n"); \
    if (p##name) call; \
} while (0)

START_TEST(FeatureControls)
{
    HMODULE Module = GetModuleHandleW(L"urlmon.dll");

    CoInitialize(NULL);
    pIEInstallScope = (void *)GetProcAddress(Module, "IEInstallScope");
    ok(pIEInstallScope != NULL, "IEInstallScope missing\n");

    TEST_EXPORT(CoInternetIsFeatureEnabledForIUri, TestFeatureForUri());
    TEST_EXPORT(CompatFlagsFromClsid, TestCompatFlags());
    if (pIEInstallScope)
        TEST_EXPORT(GetComponentIDFromCLSSPEC, TestFeatures());
    TEST_EXPORT(SetAccessForIEAppContainer, TestContainerAccess());
    TEST_EXPORT(WriteHitLogging, TestHitLogging());
    TestSecurityIds();
    TestMedium();
    CoUninitialize();
}
