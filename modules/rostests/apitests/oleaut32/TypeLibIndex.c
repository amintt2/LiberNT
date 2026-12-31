/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     A 32-bit type library that refers to one stored under a resource index
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define COBJMACROS
#include <apitest.h>
#include <ole2.h>

#define FUNCTIONS 2
#define POINTER_SIZE 4

static const GUID LibraryId = { 0x5a1f0c31, 0x7d0e, 0x4b52, { 0x9c, 0x11, 0x3e, 0x6b, 0x0d, 0x52, 0x7a, 0x01 } };
static const GUID InterfaceId = { 0x5a1f0c31, 0x7d0e, 0x4b52, { 0x9c, 0x11, 0x3e, 0x6b, 0x0d, 0x52, 0x7a, 0x02 } };

static BOOL
CreateBase(PWSTR File)
{
    static WCHAR InterfaceName[] = L"IIndexed", FunctionNames[FUNCTIONS][8] = { L"First", L"Second" };
    ICreateTypeLib2 *Library = NULL;
    ICreateTypeInfo *Info = NULL;
    LPOLESTR Name;
    FUNCDESC Function;
    HRESULT hr;
    UINT Index;

    hr = CreateTypeLib2(SYS_WIN32, File, &Library);
    if (SUCCEEDED(hr))
        hr = ICreateTypeLib2_SetGuid(Library, &LibraryId);
    if (SUCCEEDED(hr))
        hr = ICreateTypeLib2_SetVersion(Library, 1, 0);
    if (SUCCEEDED(hr))
        hr = ICreateTypeLib2_CreateTypeInfo(Library, InterfaceName, TKIND_INTERFACE, &Info);
    if (SUCCEEDED(hr))
        hr = ICreateTypeInfo_SetGuid(Info, &InterfaceId);
    for (Index = 0; SUCCEEDED(hr) && Index < FUNCTIONS; ++Index)
    {
        ZeroMemory(&Function, sizeof(Function));
        Function.memid = Index + 1;
        Function.funckind = FUNC_PUREVIRTUAL;
        Function.invkind = INVOKE_FUNC;
        Function.callconv = CC_STDCALL;
        Function.elemdescFunc.tdesc.vt = VT_HRESULT;
        hr = ICreateTypeInfo_AddFuncDesc(Info, Index, &Function);
        Name = FunctionNames[Index];
        if (SUCCEEDED(hr))
            hr = ICreateTypeInfo_SetFuncAndParamNames(Info, Index, &Name, 1);
    }
    if (SUCCEEDED(hr))
        hr = ICreateTypeInfo_LayOut(Info);
    if (SUCCEEDED(hr))
        hr = ICreateTypeLib2_SaveAllChanges(Library);
    ok(hr == S_OK, "The library was not made: %#lx\n", hr);
    if (Info)
        ICreateTypeInfo_Release(Info);
    if (Library)
        ICreateTypeLib2_Release(Library);
    return hr == S_OK;
}

static BOOL
StoreAsResource(PCWSTR Library, PCWSTR Module, WORD Index)
{
    WCHAR Source[MAX_PATH];
    HANDLE File, Update = NULL;
    PVOID Data = NULL;
    DWORD Size = 0, Read = 0;
    BOOL Stored = FALSE;

    File = CreateFileW(Library, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (File != INVALID_HANDLE_VALUE)
    {
        Size = GetFileSize(File, NULL);
        Data = HeapAlloc(GetProcessHeap(), 0, Size);
        Stored = Data && ReadFile(File, Data, Size, &Read, NULL) && Read == Size;
        CloseHandle(File);
    }
    if (Stored)
    {
        Stored = GetSystemDirectoryW(Source, _countof(Source) - 12) != 0;
        wcscat(Source, L"\\version.dll");
        Stored = Stored && CopyFileW(Source, Module, FALSE) && SetFileAttributesW(Module, FILE_ATTRIBUTE_NORMAL);
    }
    if (Stored)
        Update = BeginUpdateResourceW(Module, FALSE);
    Stored = Update && UpdateResourceW(Update, L"TYPELIB", MAKEINTRESOURCEW(Index), 0, Data, Size);
    if (Update)
        Stored = EndUpdateResourceW(Update, !Stored) && Stored;
    ok(Stored, "The library was not stored in %ls: %lu\n", Module, GetLastError());
    if (Data)
        HeapFree(GetProcessHeap(), 0, Data);
    return Stored;
}

static VOID
CheckReference(PCWSTR Path, PWSTR File)
{
    static WCHAR ReferrerName[] = L"IReferrer";
    ITypeLib *Base = NULL;
    ITypeInfo *BaseInfo = NULL, *Info = NULL, *Referred = NULL;
    ICreateTypeLib2 *Library = NULL;
    ICreateTypeInfo *Referrer = NULL;
    FUNCDESC *Function = NULL;
    TYPEATTR *Attributes = NULL;
    HREFTYPE Reference;
    HRESULT hr;

    hr = LoadTypeLibEx(Path, REGKIND_NONE, &Base);
    ok(hr == S_OK, "%ls was not loaded: %#lx\n", Path, hr);
    if (SUCCEEDED(hr))
        hr = ITypeLib_GetTypeInfoOfGuid(Base, &InterfaceId, &BaseInfo);
    if (SUCCEEDED(hr))
        hr = CreateTypeLib2(SYS_WIN32, File, &Library);
    if (SUCCEEDED(hr))
        hr = ICreateTypeLib2_CreateTypeInfo(Library, ReferrerName, TKIND_INTERFACE, &Referrer);
    if (SUCCEEDED(hr))
        hr = ICreateTypeInfo_AddRefTypeInfo(Referrer, BaseInfo, &Reference);
    if (SUCCEEDED(hr))
        hr = ICreateTypeInfo_QueryInterface(Referrer, &IID_ITypeInfo, (PVOID *)&Info);
    if (SUCCEEDED(hr))
        hr = ITypeInfo_GetRefTypeInfo(Info, Reference, &Referred);
    ok(hr == S_OK, "%ls: the reference was not followed: %#lx\n", Path, hr);
    if (SUCCEEDED(hr))
    {
        hr = ITypeInfo_GetTypeAttr(Referred, &Attributes);
        ok(hr == S_OK, "%ls: GetTypeAttr returned %#lx\n", Path, hr);
        if (SUCCEEDED(hr))
        {
            ok(IsEqualGUID(&Attributes->guid, &InterfaceId), "%ls: another interface was found\n", Path);
            ok(Attributes->cbSizeVft == FUNCTIONS * POINTER_SIZE, "%ls: cbSizeVft is %u\n", Path, Attributes->cbSizeVft);
            ITypeInfo_ReleaseTypeAttr(Referred, Attributes);
        }
        hr = ITypeInfo_GetFuncDesc(Referred, 1, &Function);
        ok(hr == S_OK, "%ls: GetFuncDesc returned %#lx\n", Path, hr);
        if (SUCCEEDED(hr))
        {
            ok(Function->oVft == POINTER_SIZE, "%ls: oVft is %d\n", Path, Function->oVft);
            ITypeInfo_ReleaseFuncDesc(Referred, Function);
        }
        ITypeInfo_Release(Referred);
    }
    if (Info)
        ITypeInfo_Release(Info);
    if (Referrer)
        ICreateTypeInfo_Release(Referrer);
    if (Library)
        ICreateTypeLib2_Release(Library);
    if (BaseInfo)
        ITypeInfo_Release(BaseInfo);
    if (Base)
        ITypeLib_Release(Base);
}

START_TEST(TypeLibIndex)
{
    WCHAR Temp[MAX_PATH - 16], Folder[MAX_PATH], Library[MAX_PATH + 16], Module[MAX_PATH + 16];
    WCHAR Referrer[MAX_PATH + 16], Path[MAX_PATH + 32];
    DWORD Length;

    Length = GetTempPathW(_countof(Temp), Temp);
    if (!Length || Length >= _countof(Temp) || !GetTempFileNameW(Temp, L"tli", 0, Folder) ||
        !DeleteFileW(Folder) || !CreateDirectoryW(Folder, NULL))
    {
        ok(0, "The test folder was not made: %lu\n", GetLastError());
        return;
    }
    wsprintfW(Library, L"%s\\base.tlb", Folder);
    wsprintfW(Module, L"%s\\base.dll", Folder);
    wsprintfW(Referrer, L"%s\\ref.tlb", Folder);

    if (CreateBase(Library))
    {
        CheckReference(Library, Referrer);
        if (StoreAsResource(Library, Module, 2))
        {
            wsprintfW(Path, L"%s\\2", Module);
            CheckReference(Path, Referrer);
        }
    }

    DeleteFileW(Referrer);
    DeleteFileW(Module);
    DeleteFileW(Library);
    ok(RemoveDirectoryW(Folder), "%ls was not removed: %lu\n", Folder, GetLastError());
}
