/*
 * PROJECT:     LiberNT API Tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for StgMakeUniqueName
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "shelltest.h"

typedef HRESULT (WINAPI *FN_StgMakeUniqueName)(IStorage *, PCWSTR, DWORD, REFIID, void **);

static FN_StgMakeUniqueName pStgMakeUniqueName;

static void
CheckName(IStorage *Storage, LPCWSTR Name, REFIID Interface, DWORD Type, LPCWSTR Expected)
{
    CComPtr<IUnknown> Element;
    STATSTG Stat = {};
    HRESULT hr;

    hr = pStgMakeUniqueName(Storage, Name, STGM_READWRITE | STGM_SHARE_EXCLUSIVE, Interface, (void **)&Element);
    ok_hex(hr, S_OK);
    if (FAILED(hr))
        return;
    if (Type == STGTY_STORAGE)
        hr = static_cast<IStorage *>(Element.p)->Stat(&Stat, STATFLAG_DEFAULT);
    else
        hr = static_cast<IStream *>(Element.p)->Stat(&Stat, STATFLAG_DEFAULT);
    ok_hex(hr, S_OK);
    if (FAILED(hr))
        return;
    ok_int(Stat.type, Type);
    ok_wstr(Stat.pwcsName, Expected);
    CoTaskMemFree(Stat.pwcsName);
}

START_TEST(StgMakeUniqueName)
{
    CComPtr<ILockBytes> Bytes;
    CComPtr<IStorage> Storage;
    HRESULT hr;

    pStgMakeUniqueName = (FN_StgMakeUniqueName)GetProcAddress(GetModuleHandleW(L"shell32.dll"), "StgMakeUniqueName");
    if (!pStgMakeUniqueName)
    {
        skip("StgMakeUniqueName is missing\n");
        return;
    }
    hr = CreateILockBytesOnHGlobal(NULL, TRUE, &Bytes);
    ok_hex(hr, S_OK);
    if (FAILED(hr))
        return;
    hr = StgCreateDocfileOnILockBytes(Bytes, STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, &Storage);
    ok_hex(hr, S_OK);
    if (FAILED(hr))
        return;

    CheckName(Storage, L"note.txt", IID_IStream, STGTY_STREAM, L"note.txt");
    CheckName(Storage, L"note.txt", IID_IStream, STGTY_STREAM, L"note (2).txt");
    CheckName(Storage, L"note.txt", IID_IStream, STGTY_STREAM, L"note (3).txt");
    CheckName(Storage, L"folder", IID_IStorage, STGTY_STORAGE, L"folder");
    CheckName(Storage, L"folder", IID_IStorage, STGTY_STORAGE, L"folder (2)");
}
