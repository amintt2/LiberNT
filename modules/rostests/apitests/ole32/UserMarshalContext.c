/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     A handle from a packet is taken only when the call comes from this process
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#define WIN32_NO_STATUS
#define COBJMACROS
#include <apitest.h>
#include <objbase.h>
#include <pseh/pseh2.h>
#include <ntstatus.h>
#include <strsafe.h>

typedef unsigned char *(__RPC_USER *UNMARSHAL_ROUTINE)(ULONG *, unsigned char *, void *);

unsigned char * __RPC_USER HMETAFILE_UserUnmarshal(ULONG *, unsigned char *, HMETAFILE *);
unsigned char * __RPC_USER HENHMETAFILE_UserUnmarshal(ULONG *, unsigned char *, HENHMETAFILE *);
unsigned char * __RPC_USER HMETAFILEPICT_UserUnmarshal(ULONG *, unsigned char *, HMETAFILEPICT *);

#define CHILD_GOOD 77
#define OBJREF_LIMIT 512
#define ANSWER '!'

static const CHAR Text[] = "the data of the object";

static VOID
TestReaders(VOID)
{
    static const struct { const char *Name; UNMARSHAL_ROUTINE Routine; BOOL Narrow; } Readers[] =
    {
        { "HGLOBAL", (UNMARSHAL_ROUTINE)HGLOBAL_UserUnmarshal, FALSE },
        { "HBITMAP", (UNMARSHAL_ROUTINE)HBITMAP_UserUnmarshal, TRUE },
        { "HMETAFILE", (UNMARSHAL_ROUTINE)HMETAFILE_UserUnmarshal, FALSE },
        { "HENHMETAFILE", (UNMARSHAL_ROUTINE)HENHMETAFILE_UserUnmarshal, FALSE },
        { "HMETAFILEPICT", (UNMARSHAL_ROUTINE)HMETAFILEPICT_UserUnmarshal, FALSE },
    };
    static const struct { ULONG Context; BOOL Inside; } Contexts[] =
    {
        { MSHCTX_INPROC, TRUE }, { MSHCTX_CROSSCTX, TRUE },
        { MSHCTX_LOCAL, FALSE }, { MSHCTX_NOSHAREDMEM, FALSE }, { MSHCTX_DIFFERENTMACHINE, FALSE },
    };
    DECLSPEC_ALIGN(8) ULONG Buffer[4];
    RPC_MESSAGE Message;
    MIDL_STUB_MESSAGE Stub;
    USER_MARSHAL_CB Callback;
    HANDLE Value;
    ULONG r, c;
    DWORD Code;

    for (r = 0; r < ARRAYSIZE(Readers); r++)
    {
        for (c = 0; c < ARRAYSIZE(Contexts); c++)
        {
            RtlZeroMemory(Buffer, sizeof(Buffer));
            Buffer[0] = Readers[r].Narrow || sizeof(HANDLE) == 4 ? WDT_INPROC_CALL : WDT_INPROC64_CALL;
            Buffer[1] = 0x1230;
            RtlZeroMemory(&Message, sizeof(Message));
            RtlZeroMemory(&Stub, sizeof(Stub));
            RtlZeroMemory(&Callback, sizeof(Callback));
            Message.Buffer = Buffer;
            Message.BufferLength = sizeof(Buffer);
            Stub.RpcMsg = &Message;
            Stub.Buffer = Stub.BufferStart = (PBYTE)Buffer;
            Stub.BufferEnd = (PBYTE)Buffer + sizeof(Buffer);
            Stub.BufferLength = sizeof(Buffer);
            Callback.Flags = MAKELONG(Contexts[c].Context, NDR_LOCAL_DATA_REPRESENTATION);
            Callback.pStubMsg = &Stub;
            Callback.Signature = USER_MARSHAL_CB_SIGNATURE;
            Callback.CBType = USER_MARSHAL_CB_UNMARSHALL;
            Value = NULL;
            Code = 0;
            _SEH2_TRY
            {
                Readers[r].Routine(&Callback.Flags, (PBYTE)Buffer, &Value);
            }
            _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
            {
                Code = _SEH2_GetExceptionCode();
            }
            _SEH2_END;

            if (Contexts[c].Inside)
                ok(!Code && Value == UlongToHandle(0x1230), "%s, context %lu: code 0x%lx, %p\n",
                   Readers[r].Name, Contexts[c].Context, Code, Value);
            else
                ok(Code && Code != EXCEPTION_ACCESS_VIOLATION && !Value, "%s, context %lu: code 0x%lx, %p\n",
                   Readers[r].Name, Contexts[c].Context, Code, Value);
        }
    }
}

typedef struct
{
    IDataObject IDataObject_iface;
    HGLOBAL Given;
    HGLOBAL Taken;
    BOOL GoodData;
} TEST_OBJECT;

static BOOL
HasText(HGLOBAL Global)
{
    const CHAR *Data;
    BOOL Same;

    if (!Global || GlobalSize(Global) < sizeof(Text))
        return FALSE;
    Data = GlobalLock(Global);
    Same = Data && !memcmp(Data, Text, sizeof(Text));
    GlobalUnlock(Global);
    return Same;
}

static HGLOBAL
MakeText(VOID)
{
    HGLOBAL Global = GlobalAlloc(GMEM_MOVEABLE, sizeof(Text));
    PVOID Data = Global ? GlobalLock(Global) : NULL;

    if (Data)
    {
        memcpy(Data, Text, sizeof(Text));
        GlobalUnlock(Global);
    }
    return Global;
}

static HRESULT STDMETHODCALLTYPE Data_QueryInterface(IDataObject *This, REFIID Iid, void **Object)
{
    *Object = IsEqualIID(Iid, &IID_IUnknown) || IsEqualIID(Iid, &IID_IDataObject) ? This : NULL;
    return *Object ? S_OK : E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE Data_AddRef(IDataObject *This) { return 2; }
static ULONG STDMETHODCALLTYPE Data_Release(IDataObject *This) { return 1; }

static HRESULT STDMETHODCALLTYPE Data_GetData(IDataObject *This, FORMATETC *Format, STGMEDIUM *Medium)
{
    TEST_OBJECT *Object = CONTAINING_RECORD(This, TEST_OBJECT, IDataObject_iface);

    Medium->tymed = TYMED_HGLOBAL;
    Medium->pUnkForRelease = NULL;
    Medium->hGlobal = Object->Given = MakeText();
    return Medium->hGlobal ? S_OK : E_OUTOFMEMORY;
}

/* The medium comes from the client and goes back to it */
static HRESULT STDMETHODCALLTYPE Data_GetDataHere(IDataObject *This, FORMATETC *Format, STGMEDIUM *Medium)
{
    TEST_OBJECT *Object = CONTAINING_RECORD(This, TEST_OBJECT, IDataObject_iface);
    PCHAR Data;

    Object->Taken = Medium->hGlobal;
    Object->GoodData = Medium->tymed == TYMED_HGLOBAL && HasText(Medium->hGlobal);
    if (!Object->GoodData)
        return DV_E_TYMED;
    Data = GlobalLock(Medium->hGlobal);
    Data[0] = ANSWER;
    GlobalUnlock(Medium->hGlobal);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE Data_QueryGetData(IDataObject *This, FORMATETC *Format) { return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE Data_GetCanonicalFormatEtc(IDataObject *This, FORMATETC *In, FORMATETC *Out) { return E_NOTIMPL; }

static HRESULT STDMETHODCALLTYPE Data_SetData(IDataObject *This, FORMATETC *Format, STGMEDIUM *Medium, BOOL Release) { return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE Data_EnumFormatEtc(IDataObject *This, DWORD Direction, IEnumFORMATETC **Enum) { return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE Data_DAdvise(IDataObject *This, FORMATETC *Format, DWORD Flags, IAdviseSink *Sink, DWORD *Connection) { return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE Data_DUnadvise(IDataObject *This, DWORD Connection) { return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE Data_EnumDAdvise(IDataObject *This, IEnumSTATDATA **Enum) { return E_NOTIMPL; }

static IDataObjectVtbl DataVtbl =
{
    Data_QueryInterface, Data_AddRef, Data_Release, Data_GetData, Data_GetDataHere, Data_QueryGetData,
    Data_GetCanonicalFormatEtc, Data_SetData, Data_EnumFormatEtc, Data_DAdvise, Data_DUnadvise, Data_EnumDAdvise
};

/* Returns 0 when both calls work; the handles are for the caller in the process of the object */
static DWORD
UseObject(
    _In_ IStream *Stream,
    _Out_ HGLOBAL *Got,
    _Out_ HGLOBAL *Sent)
{
    FORMATETC Format = { CF_TEXT, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    STGMEDIUM Medium = { 0 };
    IDataObject *Proxy = NULL;
    DWORD Error = 0;
    PCHAR Data;

    *Got = *Sent = NULL;
    if (FAILED(CoUnmarshalInterface(Stream, &IID_IDataObject, (void **)&Proxy)))
        return 1;
    if (FAILED(IDataObject_GetData(Proxy, &Format, &Medium)))
        Error = 2;
    else if (Medium.tymed != TYMED_HGLOBAL || !HasText(Medium.hGlobal))
        Error = 3;
    *Got = Medium.hGlobal;
    if (Error != 3)
        ReleaseStgMedium(&Medium);

    if (!Error)
    {
        Medium.tymed = TYMED_HGLOBAL;
        Medium.pUnkForRelease = NULL;
        Medium.hGlobal = *Sent = MakeText();
        if (FAILED(IDataObject_GetDataHere(Proxy, &Format, &Medium)))
        {
            Error = 4;
        }
        else
        {
            Data = Medium.hGlobal ? GlobalLock(Medium.hGlobal) : NULL;
            if (!Data || Data[0] != ANSWER || memcmp(Data + 1, Text + 1, sizeof(Text) - 1))
                Error = 5;
            if (Data)
                GlobalUnlock(Medium.hGlobal);
            /* From another process the answer is a copy */
            if (Medium.hGlobal && Medium.hGlobal != *Sent)
                GlobalFree(Medium.hGlobal);
        }
        GlobalFree(*Sent);
    }
    IDataObject_Release(Proxy);
    return Error;
}

typedef struct
{
    IStream *Stream;
    DWORD Model;
    DWORD Error;
    HGLOBAL Got, Sent;
} THREAD_CALL;

static DWORD WINAPI
ClientThread(PVOID Parameter)
{
    THREAD_CALL *Call = Parameter;

    CoInitializeEx(NULL, Call->Model);
    Call->Error = UseObject(Call->Stream, &Call->Got, &Call->Sent);
    CoUninitialize();
    return 0;
}

/* An apartment with a window has to handle its messages while it waits */
static BOOL
WaitInApartment(HANDLE Handle)
{
    DWORD Index;

    return CoWaitForMultipleHandles(0, 20000, 1, &Handle, &Index) == S_OK;
}

static IStream *
Marshal(TEST_OBJECT *Object, DWORD Context, DWORD Flags)
{
    LARGE_INTEGER Zero = { { 0 } };
    IStream *Stream = NULL;
    HRESULT Result;

    Result = CreateStreamOnHGlobal(NULL, TRUE, &Stream);
    ok(Result == S_OK, "CreateStreamOnHGlobal: 0x%lx\n", Result);
    if (FAILED(Result))
        return NULL;
    Result = CoMarshalInterface(Stream, &IID_IDataObject, (IUnknown *)&Object->IDataObject_iface, Context, NULL, Flags);
    ok(Result == S_OK, "CoMarshalInterface: 0x%lx\n", Result);
    if (FAILED(Result))
    {
        IStream_Release(Stream);
        return NULL;
    }
    IStream_Seek(Stream, Zero, STREAM_SEEK_SET, NULL);
    return Stream;
}

static VOID
Rewind(IStream *Stream)
{
    LARGE_INTEGER Zero = { { 0 } };

    IStream_Seek(Stream, Zero, STREAM_SEEK_SET, NULL);
}

/* Which interface of which object: behind the signature, the flags, the IID and the first fields of a standard reference */
static BOOL
GetIpid(IStream *Stream, GUID *Ipid)
{
    BYTE Data[64];
    ULONG Size = 0;
    HRESULT Result = IStream_Read(Stream, Data, sizeof(Data), &Size);

    Rewind(Stream);
    if (FAILED(Result) || Size != sizeof(Data) || *(DWORD *)Data != 0x574f454d || *(DWORD *)&Data[4] != 1)
        return FALSE;
    memcpy(Ipid, &Data[48], sizeof(*Ipid));
    return TRUE;
}

static VOID
CallFromThread(TEST_OBJECT *Object, IStream *Stream, DWORD Model, const char *What)
{
    THREAD_CALL *Call;
    HANDLE Thread;
    BOOL Ended;

    Call = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*Call));
    ok(Call != NULL, "No memory\n");
    if (!Call)
        return;
    Call->Model = Model;
    Call->Error = 99;
    Call->Stream = Stream;
    IStream_AddRef(Stream);
    Rewind(Stream);
    Object->Given = Object->Taken = NULL;
    Object->GoodData = FALSE;
    Thread = CreateThread(NULL, 0, ClientThread, Call, 0, NULL);
    ok(Thread != NULL, "CreateThread: %lu\n", GetLastError());
    if (Thread)
    {
        Ended = WaitInApartment(Thread);
        ok(Ended, "%s: the thread hangs\n", What);
        CloseHandle(Thread);
        /* The thread still uses the memory */
        if (!Ended)
            return;
        ok(Call->Error == 0, "%s: step %lu failed in the thread\n", What, Call->Error);
        ok(Object->GoodData, "%s: the object got other data from the thread\n", What);
        ok(Call->Got && Call->Got == Object->Given, "%s: got %p, given %p\n", What, Call->Got, Object->Given);
        ok(Call->Sent && Call->Sent == Object->Taken, "%s: sent %p, taken %p\n", What, Call->Sent, Object->Taken);
    }
    IStream_Release(Call->Stream);
    HeapFree(GetProcessHeap(), 0, Call);
}

static VOID
CallFromProcess(TEST_OBJECT *Object, IStream *Stream, const char *What)
{
    CHAR CommandLine[MAX_PATH + 64 + 2 * OBJREF_LIMIT], Program[MAX_PATH];
    STARTUPINFOA Startup = { sizeof(Startup) };
    PROCESS_INFORMATION Process;
    BYTE Data[OBJREF_LIMIT];
    ULONG Size = 0, Used, Index;
    DWORD Code = 0;
    HRESULT Result;
    BOOL Created;

    Rewind(Stream);
    Object->Taken = NULL;
    Object->GoodData = FALSE;

    Index = GetModuleFileNameA(NULL, Program, ARRAYSIZE(Program));
    Result = IStream_Read(Stream, Data, sizeof(Data), &Size);
    ok(SUCCEEDED(Result) && Size && Size < sizeof(Data) && Index && Index < ARRAYSIZE(Program), "no reference to give to a process\n");
    if (SUCCEEDED(Result) && Size && Size < sizeof(Data) && Index && Index < ARRAYSIZE(Program) &&
        SUCCEEDED(StringCchPrintfA(CommandLine, ARRAYSIZE(CommandLine), "\"%s\" UserMarshalContext ", Program)))
    {
        Used = lstrlenA(CommandLine);
        for (Index = 0; Index < Size; Index++, Used += 2)
            StringCchPrintfA(&CommandLine[Used], ARRAYSIZE(CommandLine) - Used, "%02x", Data[Index]);
        Created = CreateProcessA(NULL, CommandLine, NULL, NULL, FALSE, 0, NULL, NULL, &Startup, &Process);
        ok(Created, "CreateProcessA: %lu\n", GetLastError());
        if (Created)
        {
            if (!WaitInApartment(Process.hProcess))
            {
                ok(FALSE, "%s: the process hangs\n", What);
                TerminateProcess(Process.hProcess, 1);
                WaitForSingleObject(Process.hProcess, 5000);
            }
            GetExitCodeProcess(Process.hProcess, &Code);
            ok(Code == CHILD_GOOD, "%s: the process ended with 0x%lx\n", What, Code);
            ok(Object->GoodData, "%s: the object got other data from the process\n", What);
            CloseHandle(Process.hThread);
            CloseHandle(Process.hProcess);
        }
    }
}

static DWORD
Child(const CHAR *Hex)
{
    LARGE_INTEGER Zero = { { 0 } };
    HGLOBAL Got, Sent;
    IStream *Stream;
    DWORD Error;
    BYTE Value;
    ULONG Index;

    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    if (FAILED(CreateStreamOnHGlobal(NULL, TRUE, &Stream)))
        return 98;
    for (Index = 0; Hex[Index] && Hex[Index + 1]; Index += 2)
    {
        Value = (BYTE)((Hex[Index] <= '9' ? Hex[Index] - '0' : Hex[Index] - 'a' + 10) << 4 |
                       (Hex[Index + 1] <= '9' ? Hex[Index + 1] - '0' : Hex[Index + 1] - 'a' + 10));
        IStream_Write(Stream, &Value, 1, NULL);
    }
    IStream_Seek(Stream, Zero, STREAM_SEEK_SET, NULL);
    Error = UseObject(Stream, &Got, &Sent);
    IStream_Release(Stream);
    CoUninitialize();
    return Error ? Error : CHILD_GOOD;
}

static VOID
Forget(IStream *Stream)
{
    HRESULT Result;

    Rewind(Stream);
    Result = CoReleaseMarshalData(Stream);
    ok(Result == S_OK, "CoReleaseMarshalData: 0x%lx\n", Result);
    IStream_Release(Stream);
}

/* Both references are for the same interface, which keeps the context of the first one. Each call has its own. */
static VOID
TestOrder(BOOL ProcessFirst, DWORD OtherModel, const char *What)
{
    TEST_OBJECT Object = { { &DataVtbl } };
    IStream *First, *Second, *Inside, *Outside;
    GUID FirstIpid, SecondIpid;

    First = Marshal(&Object, ProcessFirst ? MSHCTX_LOCAL : MSHCTX_INPROC, MSHLFLAGS_TABLESTRONG);
    if (!First)
        return;
    Second = Marshal(&Object, ProcessFirst ? MSHCTX_INPROC : MSHCTX_LOCAL, MSHLFLAGS_TABLESTRONG);
    if (Second)
    {
        ok(GetIpid(First, &FirstIpid) && GetIpid(Second, &SecondIpid) && IsEqualGUID(&FirstIpid, &SecondIpid),
           "%s: the references are not for the same interface\n", What);
        Inside = ProcessFirst ? Second : First;
        Outside = ProcessFirst ? First : Second;
        if (ProcessFirst)
            CallFromProcess(&Object, Outside, What);
        CallFromThread(&Object, Inside, OtherModel, What);
        CallFromProcess(&Object, Outside, What);
        CallFromThread(&Object, Inside, OtherModel, What);
        Forget(Second);
    }
    Forget(First);
    CoDisconnectObject((IUnknown *)&Object.IDataObject_iface, 0);
}

static VOID
TestCalls(DWORD Model, DWORD OtherModel, const char *What)
{
    HRESULT Result;

    Result = CoInitializeEx(NULL, Model);
    ok(Result == S_OK, "CoInitializeEx: 0x%lx\n", Result);
    if (FAILED(Result))
        return;
    TestOrder(FALSE, OtherModel, What);
    TestOrder(TRUE, OtherModel, What);
    CoUninitialize();
}

START_TEST(UserMarshalContext)
{
    char **Arguments;

    if (winetest_get_mainargs(&Arguments) > 2)
        ExitProcess(Child(Arguments[2]));

    TestReaders();
    TestCalls(COINIT_MULTITHREADED, COINIT_APARTMENTTHREADED, "object in the MTA");
    TestCalls(COINIT_APARTMENTTHREADED, COINIT_MULTITHREADED, "object in an STA");
}
