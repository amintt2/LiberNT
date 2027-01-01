/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Antimalware provider that records what it is asked
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "provider.h"

static PROVIDER_LOG Log;

PROVIDER_LOG * WINAPI GetProviderLog(void)
{
    return &Log;
}

static HRESULT STDMETHODCALLTYPE Provider_QueryInterface(IAntimalwareProvider2 *This, REFIID Iid, void **Object)
{
    if (IsEqualIID(Iid, &IID_IUnknown) || IsEqualIID(Iid, &IID_IAntimalwareProvider) ||
        IsEqualIID(Iid, &IID_IAntimalwareProvider2))
    {
        *Object = This;
        Log.References++;
        return S_OK;
    }
    *Object = NULL;
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE Provider_AddRef(IAntimalwareProvider2 *This)
{
    return ++Log.References;
}

static ULONG STDMETHODCALLTYPE Provider_Release(IAntimalwareProvider2 *This)
{
    return --Log.References;
}

static HRESULT STDMETHODCALLTYPE Provider_Scan(IAntimalwareProvider2 *This, IAmsiStream *Stream, AMSI_RESULT *Result)
{
    ULONG Size;

    Log.Scans++;
    Log.AppNameStatus = IAmsiStream_GetAttribute(Stream, AMSI_ATTRIBUTE_APP_NAME, sizeof(Log.AppName),
                                                 (unsigned char *)Log.AppName, &Log.AppNameSize);
    Log.ContentNameStatus = IAmsiStream_GetAttribute(Stream, AMSI_ATTRIBUTE_CONTENT_NAME, sizeof(Log.ContentName),
                                                     (unsigned char *)Log.ContentName, &Log.ContentNameSize);
    Log.ContentSizeStatus = IAmsiStream_GetAttribute(Stream, AMSI_ATTRIBUTE_CONTENT_SIZE, sizeof(Log.ContentSize),
                                                     (unsigned char *)&Log.ContentSize, &Size);
    Log.AddressStatus = IAmsiStream_GetAttribute(Stream, AMSI_ATTRIBUTE_CONTENT_ADDRESS, sizeof(Log.Address),
                                                 (unsigned char *)&Log.Address, &Size);
    Log.SessionStatus = IAmsiStream_GetAttribute(Stream, AMSI_ATTRIBUTE_SESSION, sizeof(Log.Session),
                                                 (unsigned char *)&Log.Session, &Size);
    Log.ShortStatus = IAmsiStream_GetAttribute(Stream, AMSI_ATTRIBUTE_CONTENT_SIZE, 1, (unsigned char *)&Size, &Log.ShortSize);
    Log.ReadStatus = IAmsiStream_Read(Stream, 2, sizeof(Log.Data), Log.Data, &Log.ReadSize);

    *Result = Log.NextResult;
    return Log.NextStatus;
}

static void STDMETHODCALLTYPE Provider_CloseSession(IAntimalwareProvider2 *This, ULONGLONG Session)
{
    Log.ClosedSession = Session;
}

static HRESULT STDMETHODCALLTYPE Provider_DisplayName(IAntimalwareProvider2 *This, LPWSTR *Name)
{
    return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE Provider_Notify(IAntimalwareProvider2 *This, PVOID Buffer, ULONG Length,
                                                 LPCWSTR ContentName, LPCWSTR AppName, AMSI_RESULT *Result)
{
    Log.Notifications++;
    Log.NotifyLength = Length;
    *Result = Log.NextResult;
    return Log.NextStatus;
}

static const IAntimalwareProvider2Vtbl ProviderVtbl =
{
    Provider_QueryInterface,
    Provider_AddRef,
    Provider_Release,
    Provider_Scan,
    Provider_CloseSession,
    Provider_DisplayName,
    Provider_Notify
};

static IAntimalwareProvider2 Provider = { &ProviderVtbl };

static HRESULT STDMETHODCALLTYPE Factory_QueryInterface(IClassFactory *This, REFIID Iid, void **Object)
{
    if (IsEqualIID(Iid, &IID_IUnknown) || IsEqualIID(Iid, &IID_IClassFactory))
    {
        *Object = This;
        return S_OK;
    }
    *Object = NULL;
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE Factory_AddRef(IClassFactory *This)
{
    return 2;
}

static ULONG STDMETHODCALLTYPE Factory_Release(IClassFactory *This)
{
    return 1;
}

static HRESULT STDMETHODCALLTYPE Factory_CreateInstance(IClassFactory *This, IUnknown *Outer, REFIID Iid, void **Object)
{
    return IAntimalwareProvider2_QueryInterface(&Provider, Iid, Object);
}

static HRESULT STDMETHODCALLTYPE Factory_LockServer(IClassFactory *This, BOOL Lock)
{
    return S_OK;
}

static const IClassFactoryVtbl FactoryVtbl =
{
    Factory_QueryInterface,
    Factory_AddRef,
    Factory_Release,
    Factory_CreateInstance,
    Factory_LockServer
};

static IClassFactory Factory = { &FactoryVtbl };

HRESULT WINAPI DllGetClassObject(REFCLSID ClassId, REFIID Iid, LPVOID *Object)
{
    return IClassFactory_QueryInterface(&Factory, Iid, Object);
}

HRESULT WINAPI DllCanUnloadNow(void)
{
    return S_FALSE;
}
