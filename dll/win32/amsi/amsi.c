/*
 * PROJECT:     LiberNT Antimalware Scan Interface
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Passes content to the registered antimalware providers
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define CONST_VTABLE
#define COBJMACROS
#include <windef.h>
#include <winbase.h>
#include <winreg.h>
#include <winerror.h>
#include <objbase.h>
#include <amsi.h>
#include <wchar.h>

#define CONTEXT_SIGNATURE 0x43534d41
#define PROVIDERS_KEY L"SOFTWARE\\Microsoft\\AMSI\\Providers"
#define CLASS_KEY L"SOFTWARE\\Classes\\CLSID\\{fdb00e52-a214-4aa1-8fba-4357bb0072ec}"
#define GUID_LENGTH 38

typedef struct _PROVIDER
{
    IAntimalwareProvider *Object;
    HMODULE Module;
} PROVIDER;

typedef struct _ANTIMALWARE
{
    IAntimalware2 Interface;
    LONG References;
    DWORD ProviderCount;
    PROVIDER *Providers;
} ANTIMALWARE;

typedef struct _CONTEXT_DATA
{
    DWORD Signature;
    LONG LastSession;
    IAntimalware2 *Antimalware;
    WCHAR AppName[ANYSIZE_ARRAY];
} CONTEXT_DATA;

typedef struct _BUFFER_STREAM
{
    IAmsiStream Interface;
    LONG References;
    const BYTE *Buffer;
    ULONG Length;
    LPCWSTR ContentName;
    LPCWSTR AppName;
    HAMSISESSION Session;
} BUFFER_STREAM;

typedef HRESULT (WINAPI *PFN_GET_CLASS_OBJECT)(REFCLSID, REFIID, LPVOID *);

static LONG ModuleReferences;
static HMODULE ThisModule;

BOOL WINAPI DllMain(HINSTANCE Instance, DWORD Reason, LPVOID Reserved)
{
    if (Reason == DLL_PROCESS_ATTACH)
    {
        ThisModule = Instance;
        DisableThreadLibraryCalls(Instance);
    }
    return TRUE;
}

/* In-memory content */

static BUFFER_STREAM *StreamFromInterface(IAmsiStream *Interface)
{
    return CONTAINING_RECORD(Interface, BUFFER_STREAM, Interface);
}

static HRESULT STDMETHODCALLTYPE Stream_QueryInterface(IAmsiStream *Interface, REFIID Iid, void **Object)
{
    if (!Object)
        return E_POINTER;

    if (IsEqualIID(Iid, &IID_IUnknown) || IsEqualIID(Iid, &IID_IAmsiStream))
    {
        *Object = Interface;
        IAmsiStream_AddRef(Interface);
        return S_OK;
    }

    *Object = NULL;
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE Stream_AddRef(IAmsiStream *Interface)
{
    return InterlockedIncrement(&StreamFromInterface(Interface)->References);
}

/* The stream lives on the stack of the scan call */
static ULONG STDMETHODCALLTYPE Stream_Release(IAmsiStream *Interface)
{
    return InterlockedDecrement(&StreamFromInterface(Interface)->References);
}

static HRESULT STDMETHODCALLTYPE Stream_GetAttribute(IAmsiStream *Interface, AMSI_ATTRIBUTE Attribute, ULONG DataSize,
                                                     unsigned char *Data, ULONG *ReturnedSize)
{
    BUFFER_STREAM *Stream = StreamFromInterface(Interface);
    ULONGLONG ContentSize = Stream->Length;
    const void *Source;
    ULONG Size;

    if (!ReturnedSize)
        return E_INVALIDARG;
    *ReturnedSize = 0;

    switch (Attribute)
    {
        case AMSI_ATTRIBUTE_APP_NAME:
            Source = Stream->AppName;
            Size = (ULONG)(wcslen(Stream->AppName) + 1) * sizeof(WCHAR);
            break;
        case AMSI_ATTRIBUTE_CONTENT_NAME:
            Source = Stream->ContentName ? Stream->ContentName : L"";
            Size = (ULONG)(wcslen(Source) + 1) * sizeof(WCHAR);
            break;
        case AMSI_ATTRIBUTE_CONTENT_SIZE:
            Source = &ContentSize;
            Size = sizeof(ContentSize);
            break;
        case AMSI_ATTRIBUTE_CONTENT_ADDRESS:
            Source = &Stream->Buffer;
            Size = sizeof(Stream->Buffer);
            break;
        case AMSI_ATTRIBUTE_SESSION:
            Source = &Stream->Session;
            Size = sizeof(Stream->Session);
            break;
        default:
            return E_NOTIMPL;
    }

    *ReturnedSize = Size;
    if (DataSize < Size)
        return E_NOT_SUFFICIENT_BUFFER;
    if (!Data)
        return E_INVALIDARG;

    CopyMemory(Data, Source, Size);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE Stream_Read(IAmsiStream *Interface, ULONGLONG Position, ULONG Size,
                                             unsigned char *Buffer, ULONG *ReadSize)
{
    BUFFER_STREAM *Stream = StreamFromInterface(Interface);

    if (!ReadSize)
        return E_INVALIDARG;
    *ReadSize = 0;
    if (!Buffer || Position >= Stream->Length)
        return E_INVALIDARG;

    Size = min(Size, Stream->Length - (ULONG)Position);
    CopyMemory(Buffer, Stream->Buffer + Position, Size);
    *ReadSize = Size;
    return S_OK;
}

static const IAmsiStreamVtbl StreamVtbl =
{
    Stream_QueryInterface,
    Stream_AddRef,
    Stream_Release,
    Stream_GetAttribute,
    Stream_Read
};

/* Providers */

static HRESULT LoadProvider(LPCWSTR ClassName, PROVIDER *Provider)
{
    WCHAR KeyName[RTL_NUMBER_OF(L"SOFTWARE\\Classes\\CLSID\\\\InprocServer32") + GUID_LENGTH];
    WCHAR Path[MAX_PATH];
    PFN_GET_CLASS_OBJECT GetClassObject;
    IClassFactory *Factory;
    DWORD Size = sizeof(Path);
    CLSID ClassId;
    HRESULT hr;
    LONG Error;

    if (wcslen(ClassName) != GUID_LENGTH)
        return CO_E_CLASSSTRING;
    hr = CLSIDFromString(ClassName, &ClassId);
    if (FAILED(hr))
        return hr;

    wcscpy(KeyName, L"SOFTWARE\\Classes\\CLSID\\");
    wcscat(KeyName, ClassName);
    wcscat(KeyName, L"\\InprocServer32");
    Error = RegGetValueW(HKEY_LOCAL_MACHINE, KeyName, NULL, RRF_RT_REG_SZ, NULL, Path, &Size);
    if (Error != ERROR_SUCCESS)
        return HRESULT_FROM_WIN32(Error);

    /* TODO: check the signature of the provider when SOFTWARE\Microsoft\AMSI\FeatureBits asks for it */
    Provider->Module = LoadLibraryExW(Path, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!Provider->Module)
        return HRESULT_FROM_WIN32(GetLastError());

    GetClassObject = (PFN_GET_CLASS_OBJECT)GetProcAddress(Provider->Module, "DllGetClassObject");
    hr = GetClassObject ? GetClassObject(&ClassId, &IID_IClassFactory, (void **)&Factory) : CO_E_ERRORINDLL;
    if (SUCCEEDED(hr))
    {
        hr = IClassFactory_CreateInstance(Factory, NULL, &IID_IAntimalwareProvider, (void **)&Provider->Object);
        IClassFactory_Release(Factory);
    }

    if (FAILED(hr))
        FreeLibrary(Provider->Module);
    return hr;
}

static HRESULT LoadProviders(ANTIMALWARE *Antimalware)
{
    WCHAR Name[GUID_LENGTH + 1];
    DWORD Count, Index, Length;
    HKEY Key;
    LONG Error;

    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, PROVIDERS_KEY, 0, KEY_READ, &Key) != ERROR_SUCCESS)
        return S_OK;

    Error = RegQueryInfoKeyW(Key, NULL, NULL, NULL, &Count, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
    if (Error != ERROR_SUCCESS || !Count)
    {
        RegCloseKey(Key);
        return S_OK;
    }

    Antimalware->Providers = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, Count * sizeof(PROVIDER));
    if (!Antimalware->Providers)
    {
        RegCloseKey(Key);
        return E_OUTOFMEMORY;
    }

    for (Index = 0; Index < Count; Index++)
    {
        Length = RTL_NUMBER_OF(Name);
        Error = RegEnumKeyExW(Key, Index, Name, &Length, NULL, NULL, NULL, NULL);
        if (Error == ERROR_NO_MORE_ITEMS)
            break;
        if (Error == ERROR_SUCCESS &&
            SUCCEEDED(LoadProvider(Name, &Antimalware->Providers[Antimalware->ProviderCount])))
        {
            Antimalware->ProviderCount++;
        }
    }

    RegCloseKey(Key);
    return S_OK;
}

static ANTIMALWARE *AntimalwareFromInterface(IAntimalware2 *Interface)
{
    return CONTAINING_RECORD(Interface, ANTIMALWARE, Interface);
}

static HRESULT STDMETHODCALLTYPE Antimalware_QueryInterface(IAntimalware2 *Interface, REFIID Iid, void **Object)
{
    if (!Object)
        return E_POINTER;

    if (IsEqualIID(Iid, &IID_IUnknown) || IsEqualIID(Iid, &IID_IAntimalware) || IsEqualIID(Iid, &IID_IAntimalware2))
    {
        *Object = Interface;
        IAntimalware2_AddRef(Interface);
        return S_OK;
    }

    *Object = NULL;
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE Antimalware_AddRef(IAntimalware2 *Interface)
{
    return InterlockedIncrement(&AntimalwareFromInterface(Interface)->References);
}

static ULONG STDMETHODCALLTYPE Antimalware_Release(IAntimalware2 *Interface)
{
    ANTIMALWARE *Antimalware = AntimalwareFromInterface(Interface);
    ULONG References = InterlockedDecrement(&Antimalware->References);
    DWORD Index;

    if (!References)
    {
        for (Index = 0; Index < Antimalware->ProviderCount; Index++)
        {
            IAntimalwareProvider_Release(Antimalware->Providers[Index].Object);
            FreeLibrary(Antimalware->Providers[Index].Module);
        }
        HeapFree(GetProcessHeap(), 0, Antimalware->Providers);
        HeapFree(GetProcessHeap(), 0, Antimalware);
        InterlockedDecrement(&ModuleReferences);
    }
    return References;
}

static HRESULT STDMETHODCALLTYPE Antimalware_Scan(IAntimalware2 *Interface, IAmsiStream *Stream, AMSI_RESULT *Result,
                                                  IAntimalwareProvider **Provider)
{
    ANTIMALWARE *Antimalware = AntimalwareFromInterface(Interface);
    HRESULT hr = HRESULT_FROM_WIN32(ERROR_NOT_READY), ProviderStatus;
    AMSI_RESULT ProviderResult, Highest = AMSI_RESULT_CLEAN;
    IAntimalwareProvider *Decider = NULL;
    DWORD Index;

    if (Provider)
        *Provider = NULL;
    if (!Stream || !Result)
        return E_INVALIDARG;
    *Result = AMSI_RESULT_CLEAN;

    for (Index = 0; Index < Antimalware->ProviderCount && !AmsiResultIsMalware(Highest); Index++)
    {
        ProviderResult = AMSI_RESULT_NOT_DETECTED;
        ProviderStatus = IAntimalwareProvider_Scan(Antimalware->Providers[Index].Object, Stream, &ProviderResult);
        if (FAILED(ProviderStatus))
        {
            if (!Decider)
                hr = ProviderStatus;
            continue;
        }

        hr = S_OK;
        if (!Decider || ProviderResult > Highest)
        {
            Highest = ProviderResult;
            Decider = Antimalware->Providers[Index].Object;
        }
    }

    if (!Decider)
        return hr;

    *Result = Highest;
    if (Provider)
    {
        IAntimalwareProvider_AddRef(Decider);
        *Provider = Decider;
    }
    return S_OK;
}

static void STDMETHODCALLTYPE Antimalware_CloseSession(IAntimalware2 *Interface, ULONGLONG Session)
{
    ANTIMALWARE *Antimalware = AntimalwareFromInterface(Interface);
    DWORD Index;

    for (Index = 0; Index < Antimalware->ProviderCount; Index++)
        IAntimalwareProvider_CloseSession(Antimalware->Providers[Index].Object, Session);
}

static HRESULT STDMETHODCALLTYPE Antimalware_Notify(IAntimalware2 *Interface, PVOID Buffer, ULONG Length,
                                                    LPCWSTR ContentName, LPCWSTR AppName, AMSI_RESULT *Result)
{
    ANTIMALWARE *Antimalware = AntimalwareFromInterface(Interface);
    HRESULT hr = HRESULT_FROM_WIN32(ERROR_NOT_READY), ProviderStatus;
    AMSI_RESULT ProviderResult;
    IAntimalwareProvider2 *Provider;
    BOOL Notified = FALSE;
    DWORD Index;

    if (!Buffer || !Length || !Result)
        return E_INVALIDARG;
    *Result = AMSI_RESULT_CLEAN;

    for (Index = 0; Index < Antimalware->ProviderCount; Index++)
    {
        if (FAILED(IAntimalwareProvider_QueryInterface(Antimalware->Providers[Index].Object, &IID_IAntimalwareProvider2,
                                                       (void **)&Provider)))
        {
            continue;
        }

        ProviderResult = AMSI_RESULT_NOT_DETECTED;
        ProviderStatus = IAntimalwareProvider2_Notify(Provider, Buffer, Length, ContentName, AppName, &ProviderResult);
        IAntimalwareProvider2_Release(Provider);
        if (SUCCEEDED(ProviderStatus))
        {
            *Result = max(*Result, ProviderResult);
            Notified = TRUE;
        }
        else
        {
            hr = ProviderStatus;
        }
    }

    return Notified ? S_OK : hr;
}

static const IAntimalware2Vtbl AntimalwareVtbl =
{
    Antimalware_QueryInterface,
    Antimalware_AddRef,
    Antimalware_Release,
    Antimalware_Scan,
    Antimalware_CloseSession,
    Antimalware_Notify
};

static HRESULT CreateAntimalware(IAntimalware2 **Object)
{
    ANTIMALWARE *Antimalware;
    HRESULT hr;

    Antimalware = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*Antimalware));
    if (!Antimalware)
        return E_OUTOFMEMORY;

    InterlockedIncrement(&ModuleReferences);
    Antimalware->Interface.lpVtbl = &AntimalwareVtbl;
    Antimalware->References = 1;

    hr = LoadProviders(Antimalware);
    if (FAILED(hr))
    {
        IAntimalware2_Release(&Antimalware->Interface);
        return hr;
    }

    *Object = &Antimalware->Interface;
    return S_OK;
}

/* Functions for applications */

static CONTEXT_DATA *GetContext(HAMSICONTEXT Handle)
{
    CONTEXT_DATA *Context = (CONTEXT_DATA *)Handle;

    return Context && Context->Signature == CONTEXT_SIGNATURE ? Context : NULL;
}

HRESULT WINAPI AmsiInitialize(LPCWSTR appName, HAMSICONTEXT *amsiContext)
{
    CONTEXT_DATA *Context;
    SIZE_T Size;
    HRESULT hr;

    if (!appName || !amsiContext)
        return E_INVALIDARG;
    *amsiContext = NULL;

    Size = (wcslen(appName) + 1) * sizeof(WCHAR);
    Context = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, FIELD_OFFSET(CONTEXT_DATA, AppName) + Size);
    if (!Context)
        return E_OUTOFMEMORY;

    hr = CreateAntimalware(&Context->Antimalware);
    if (FAILED(hr))
    {
        HeapFree(GetProcessHeap(), 0, Context);
        return hr;
    }

    CopyMemory(Context->AppName, appName, Size);
    Context->Signature = CONTEXT_SIGNATURE;
    *amsiContext = (HAMSICONTEXT)Context;
    return S_OK;
}

void WINAPI AmsiUninitialize(HAMSICONTEXT amsiContext)
{
    CONTEXT_DATA *Context = GetContext(amsiContext);

    if (!Context)
        return;

    Context->Signature = 0;
    IAntimalware2_Release(Context->Antimalware);
    HeapFree(GetProcessHeap(), 0, Context);
}

HRESULT WINAPI AmsiOpenSession(HAMSICONTEXT amsiContext, HAMSISESSION *amsiSession)
{
    CONTEXT_DATA *Context = GetContext(amsiContext);
    LONG Session;

    if (!Context || !amsiSession)
        return E_INVALIDARG;

    do
    {
        Session = InterlockedIncrement(&Context->LastSession);
    } while (!Session);

    *amsiSession = (HAMSISESSION)(ULONG_PTR)(ULONG)Session;
    return S_OK;
}

void WINAPI AmsiCloseSession(HAMSICONTEXT amsiContext, HAMSISESSION amsiSession)
{
    CONTEXT_DATA *Context = GetContext(amsiContext);

    if (Context && amsiSession)
        IAntimalware2_CloseSession(Context->Antimalware, (ULONG_PTR)amsiSession);
}

HRESULT WINAPI AmsiScanBuffer(HAMSICONTEXT amsiContext, PVOID buffer, ULONG length, LPCWSTR contentName,
                              HAMSISESSION amsiSession, AMSI_RESULT *result)
{
    CONTEXT_DATA *Context = GetContext(amsiContext);
    BUFFER_STREAM Stream;

    if (!Context || !buffer || !length || !result)
        return E_INVALIDARG;

    Stream.Interface.lpVtbl = &StreamVtbl;
    Stream.References = 1;
    Stream.Buffer = buffer;
    Stream.Length = length;
    Stream.ContentName = contentName;
    Stream.AppName = Context->AppName;
    Stream.Session = amsiSession;
    return IAntimalware2_Scan(Context->Antimalware, &Stream.Interface, result, NULL);
}

HRESULT WINAPI AmsiScanString(HAMSICONTEXT amsiContext, LPCWSTR string, LPCWSTR contentName, HAMSISESSION amsiSession,
                              AMSI_RESULT *result)
{
    SIZE_T Length;

    if (!string || !result)
        return E_INVALIDARG;

    Length = wcslen(string);
    if (Length > MAXDWORD / sizeof(WCHAR))
        return E_INVALIDARG;
    return AmsiScanBuffer(amsiContext, (PVOID)string, (ULONG)(Length * sizeof(WCHAR)), contentName, amsiSession, result);
}

HRESULT WINAPI AmsiNotifyOperation(HAMSICONTEXT amsiContext, PVOID buffer, ULONG length, LPCWSTR contentName,
                                   AMSI_RESULT *result)
{
    CONTEXT_DATA *Context = GetContext(amsiContext);

    if (!Context || !buffer || !length || !result)
        return E_INVALIDARG;
    return IAntimalware2_Notify(Context->Antimalware, buffer, length, contentName, Context->AppName, result);
}

/* COM server */

static HRESULT STDMETHODCALLTYPE Factory_QueryInterface(IClassFactory *Interface, REFIID Iid, void **Object)
{
    if (!Object)
        return E_POINTER;

    if (IsEqualIID(Iid, &IID_IUnknown) || IsEqualIID(Iid, &IID_IClassFactory))
    {
        *Object = Interface;
        return S_OK;
    }

    *Object = NULL;
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE Factory_AddRef(IClassFactory *Interface)
{
    return 2;
}

static ULONG STDMETHODCALLTYPE Factory_Release(IClassFactory *Interface)
{
    return 1;
}

static HRESULT STDMETHODCALLTYPE Factory_CreateInstance(IClassFactory *Interface, IUnknown *Outer, REFIID Iid, void **Object)
{
    IAntimalware2 *Antimalware;
    HRESULT hr;

    if (!Object)
        return E_POINTER;
    *Object = NULL;
    if (Outer)
        return CLASS_E_NOAGGREGATION;

    hr = CreateAntimalware(&Antimalware);
    if (FAILED(hr))
        return hr;

    hr = IAntimalware2_QueryInterface(Antimalware, Iid, Object);
    IAntimalware2_Release(Antimalware);
    return hr;
}

static HRESULT STDMETHODCALLTYPE Factory_LockServer(IClassFactory *Interface, BOOL Lock)
{
    if (Lock)
        InterlockedIncrement(&ModuleReferences);
    else
        InterlockedDecrement(&ModuleReferences);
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
    if (!Object)
        return E_INVALIDARG;
    *Object = NULL;
    if (!IsEqualCLSID(ClassId, &CLSID_Antimalware))
        return CLASS_E_CLASSNOTAVAILABLE;
    return IClassFactory_QueryInterface(&Factory, Iid, Object);
}

HRESULT WINAPI DllCanUnloadNow(void)
{
    return ReadAcquire(&ModuleReferences) ? S_FALSE : S_OK;
}

HRESULT WINAPI DllRegisterServer(void)
{
    static const WCHAR ClassName[] = L"Antimalware Scan Interface", Model[] = L"Both";
    WCHAR Path[MAX_PATH];
    DWORD Length;
    LONG Error;

    Length = GetModuleFileNameW(ThisModule, Path, RTL_NUMBER_OF(Path));
    if (!Length || Length == RTL_NUMBER_OF(Path))
        return E_UNEXPECTED;

    Error = RegSetKeyValueW(HKEY_LOCAL_MACHINE, CLASS_KEY, NULL, REG_SZ, ClassName, sizeof(ClassName));
    if (Error == ERROR_SUCCESS)
        Error = RegSetKeyValueW(HKEY_LOCAL_MACHINE, CLASS_KEY L"\\InprocServer32", NULL, REG_SZ, Path,
                                (Length + 1) * sizeof(WCHAR));
    if (Error == ERROR_SUCCESS)
        Error = RegSetKeyValueW(HKEY_LOCAL_MACHINE, CLASS_KEY L"\\InprocServer32", L"ThreadingModel", REG_SZ, Model,
                                sizeof(Model));
    return HRESULT_FROM_WIN32(Error);
}

HRESULT WINAPI DllUnregisterServer(void)
{
    LONG Error = RegDeleteTreeW(HKEY_LOCAL_MACHINE, CLASS_KEY);

    return Error == ERROR_FILE_NOT_FOUND ? S_OK : HRESULT_FROM_WIN32(Error);
}
