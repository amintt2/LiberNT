/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     COM calls go only to the process of the object, whoever else owns a pipe of the same name
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#define COBJMACROS
#include <apitest.h>
#include <stdio.h>
#include <objbase.h>

#define GUARD_MS 15000

/* Exit codes of the foreign pipe owner */
#define OWNER_UNUSED    0
#define OWNER_GOT_DATA  1
#define OWNER_CONNECTED 2
#define OWNER_FAILED    3

typedef struct _CLIENT
{
    IStream *Stream;
    HANDLE Thread;
    HANDLE Ready;
    HANDLE Go[2];
    HANDLE Done[2];
    HRESULT Unmarshal;
    HRESULT Call[2];
} CLIENT;

static const CLSID TestClass = { 0x3e0c94a7, 0x52d1, 0x4b86, { 0x8f, 0x27, 0x19, 0xd4, 0x6a, 0xb0, 0xe3, 0x5c } };
static HANDLE Entered, Leave;
static LONG Block;

static HRESULT STDMETHODCALLTYPE Object_QueryInterface(IPersist *This, REFIID Iid, void **Object)
{
    if (IsEqualIID(Iid, &IID_IUnknown) || IsEqualIID(Iid, &IID_IPersist))
    {
        *Object = This;
        return S_OK;
    }
    *Object = NULL;
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE Object_AddRef(IPersist *This)
{
    return 2;
}

static ULONG STDMETHODCALLTYPE Object_Release(IPersist *This)
{
    return 1;
}

static HRESULT STDMETHODCALLTYPE Object_GetClassID(IPersist *This, CLSID *Class)
{
    *Class = TestClass;
    if (InterlockedExchange(&Block, FALSE))
    {
        SetEvent(Entered);
        WaitForSingleObject(Leave, GUARD_MS);
    }
    return S_OK;
}

static IPersistVtbl ObjectVtbl = { Object_QueryInterface, Object_AddRef, Object_Release, Object_GetClassID };
static IPersist Object = { &ObjectVtbl };

static VOID
GetPipeName(PSTR Name, DWORD ProcessId)
{
    sprintf(Name, "\\\\.\\pipe\\lrpc\\OLE%08lX", ProcessId);
}

static BOOL
IsSignaled(HANDLE Event)
{
    return WaitForSingleObject(Event, GUARD_MS) == WAIT_OBJECT_0;
}

/* The other process: serves the name of its parent and looks whether anything is sent */
static INT
RunOwner(DWORD ProcessId, HANDLE Ready, HANDLE Stop)
{
    OVERLAPPED Overlapped = { 0 };
    HANDLE Pipe, Waits[2];
    CHAR Name[64], Byte[16];
    DWORD Error, Read;
    INT Result = OWNER_UNUSED;

    GetPipeName(Name, ProcessId);
    Waits[0] = Overlapped.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    Waits[1] = Stop;
    Pipe = CreateNamedPipeA(Name, PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED, PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE,
                            PIPE_UNLIMITED_INSTANCES, 4096, 4096, 5000, NULL);
    if (Pipe == INVALID_HANDLE_VALUE)
        return OWNER_FAILED;

    Error = ConnectNamedPipe(Pipe, &Overlapped) ? ERROR_PIPE_CONNECTED : GetLastError();
    SetEvent(Ready);
    if (Error == ERROR_IO_PENDING)
    {
        if (WaitForMultipleObjects(2, Waits, FALSE, 4 * GUARD_MS) != WAIT_OBJECT_0)
            return OWNER_UNUSED;
    }
    else if (Error != ERROR_PIPE_CONNECTED)
        return OWNER_FAILED;

    Result = OWNER_CONNECTED;
    ResetEvent(Overlapped.hEvent);
    if (ReadFile(Pipe, Byte, sizeof(Byte), NULL, &Overlapped))
        return OWNER_GOT_DATA;
    Error = GetLastError();
    if (Error == ERROR_IO_PENDING)
    {
        if (WaitForMultipleObjects(2, Waits, FALSE, 4 * GUARD_MS) != WAIT_OBJECT_0)
            return Result;
        Error = GetOverlappedResult(Pipe, &Overlapped, &Read, FALSE) ? ERROR_SUCCESS : GetLastError();
    }
    return Error == ERROR_SUCCESS || Error == ERROR_MORE_DATA ? OWNER_GOT_DATA : Result;
}

static HANDLE
StartOwner(HANDLE *Stop)
{
    SECURITY_ATTRIBUTES Inherit = { sizeof(Inherit), NULL, TRUE };
    STARTUPINFOA Startup = { sizeof(Startup) };
    PROCESS_INFORMATION Process;
    CHAR CommandLine[MAX_PATH + 128];
    HANDLE Waits[2];
    DWORD Result;
    PSTR *Arguments;

    *Stop = CreateEventW(&Inherit, TRUE, FALSE, NULL);
    Waits[0] = CreateEventW(&Inherit, TRUE, FALSE, NULL);
    winetest_get_mainargs(&Arguments);
    sprintf(CommandLine, "\"%s\" PipeOwner owner %lu %Iu %Iu", Arguments[0], GetCurrentProcessId(),
            (ULONG_PTR)Waits[0], (ULONG_PTR)*Stop);
    if (!CreateProcessA(NULL, CommandLine, NULL, NULL, TRUE, 0, NULL, NULL, &Startup, &Process))
    {
        ok(0, "CreateProcess failed: %lu\n", GetLastError());
        CloseHandle(Waits[0]);
        return NULL;
    }
    CloseHandle(Process.hThread);
    Waits[1] = Process.hProcess;
    Result = WaitForMultipleObjects(2, Waits, FALSE, GUARD_MS);
    ok(Result == WAIT_OBJECT_0, "the other process does not own the pipe: %lu\n", Result);
    CloseHandle(Waits[0]);
    if (Result == WAIT_OBJECT_0)
        return Process.hProcess;
    SetEvent(*Stop);
    CloseHandle(Process.hProcess);
    return NULL;
}

static VOID
CheckOwner(HANDLE Owner, DWORD Expected)
{
    DWORD Code = ~0UL;

    ok(IsSignaled(Owner), "the other process still runs\n");
    GetExitCodeProcess(Owner, &Code);
    ok(Code == Expected, "the other process ended with %lu, expected %lu\n", Code, Expected);
    CloseHandle(Owner);
}

static DWORD WINAPI
ClientThread(PVOID Parameter)
{
    CLIENT *Client = Parameter;
    IPersist *Proxy = NULL;
    CLSID Class;
    ULONG Index;

    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    Client->Unmarshal = CoGetInterfaceAndReleaseStream(Client->Stream, &IID_IPersist, (void **)&Proxy);
    SetEvent(Client->Ready);
    for (Index = 0; Index < ARRAYSIZE(Client->Call); Index++)
    {
        WaitForSingleObject(Client->Go[Index], 2 * GUARD_MS);
        memset(&Class, 0, sizeof(Class));
        Client->Call[Index] = Proxy ? IPersist_GetClassID(Proxy, &Class) : E_POINTER;
        if (Client->Call[Index] == S_OK && !IsEqualCLSID(&Class, &TestClass))
            Client->Call[Index] = E_UNEXPECTED;
        SetEvent(Client->Done[Index]);
    }
    if (Proxy)
        IPersist_Release(Proxy);
    CoUninitialize();
    return 0;
}

static BOOL
StartClient(CLIENT *Client)
{
    HRESULT Result;
    ULONG Index;

    memset(Client, 0, sizeof(*Client));
    Result = CoMarshalInterThreadInterfaceInStream(&IID_IPersist, (IUnknown *)&Object, &Client->Stream);
    ok(Result == S_OK, "marshalling: 0x%lx\n", Result);
    if (Result != S_OK)
        return FALSE;
    Client->Ready = CreateEventW(NULL, TRUE, FALSE, NULL);
    for (Index = 0; Index < ARRAYSIZE(Client->Go); Index++)
    {
        Client->Go[Index] = CreateEventW(NULL, TRUE, FALSE, NULL);
        Client->Done[Index] = CreateEventW(NULL, TRUE, FALSE, NULL);
    }
    Client->Thread = CreateThread(NULL, 0, ClientThread, Client, 0, NULL);
    ok(IsSignaled(Client->Ready), "the client does not start\n");
    ok(Client->Unmarshal == S_OK, "unmarshalling: 0x%lx\n", Client->Unmarshal);
    return TRUE;
}

static VOID
StopClient(CLIENT *Client)
{
    ULONG Index;

    for (Index = 0; Index < ARRAYSIZE(Client->Go); Index++)
        SetEvent(Client->Go[Index]);
    ok(IsSignaled(Client->Thread), "the client does not end\n");
    CloseHandle(Client->Thread);
    CloseHandle(Client->Ready);
    for (Index = 0; Index < ARRAYSIZE(Client->Go); Index++)
    {
        CloseHandle(Client->Go[Index]);
        CloseHandle(Client->Done[Index]);
    }
}

/* An object of this apartment works from another one */
static VOID
TestCall(PCSTR What)
{
    CLIENT Client;

    if (!StartClient(&Client))
        return;
    StopClient(&Client);
    ok(Client.Call[0] == S_OK && Client.Call[1] == S_OK, "%s: 0x%lx, 0x%lx\n", What, Client.Call[0], Client.Call[1]);
}

static HRESULT
Marshal(VOID)
{
    LARGE_INTEGER Zero = { { 0 } };
    IStream *Stream;
    HRESULT Result;

    Result = CreateStreamOnHGlobal(NULL, TRUE, &Stream);
    if (FAILED(Result))
        return Result;
    Result = CoMarshalInterface(Stream, &IID_IPersist, (IUnknown *)&Object, MSHCTX_INPROC, NULL, MSHLFLAGS_NORMAL);
    if (SUCCEEDED(Result))
    {
        IStream_Seek(Stream, Zero, STREAM_SEEK_SET, NULL);
        CoReleaseMarshalData(Stream);
    }
    IStream_Release(Stream);
    return Result;
}

/* The other process was first: nothing can be marshalled until it is gone */
static VOID
TestSquatted(VOID)
{
    HANDLE Owner, Stop;
    HRESULT Result;
    ULONG Index;

    Owner = StartOwner(&Stop);
    if (!Owner)
        return;
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    for (Index = 0; Index < 2; Index++)
    {
        Result = Marshal();
        ok(Result == HRESULT_FROM_WIN32(RPC_S_DUPLICATE_ENDPOINT), "attempt %lu: 0x%lx\n", Index, Result);
    }
    SetEvent(Stop);
    CheckOwner(Owner, OWNER_UNUSED);
    TestCall("after the other process");
    CoUninitialize();
    CloseHandle(Stop);
}

/* The other process adds an instance to the pipe of this one: a call that gets it fails before anything is sent */
static VOID
TestAdded(VOID)
{
    CLIENT First, Second;
    HANDLE Owner, Stop;

    Entered = CreateEventW(NULL, TRUE, FALSE, NULL);
    Leave = CreateEventW(NULL, TRUE, FALSE, NULL);
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    if (!StartClient(&First))
        return;
    if (StartClient(&Second))
    {
        Owner = StartOwner(&Stop);
        if (Owner)
        {
            /* This call takes the listening instance of this process, the next one is behind the foreign one */
            InterlockedExchange(&Block, TRUE);
            SetEvent(First.Go[0]);
            ok(IsSignaled(Entered), "the first call does not arrive\n");
            SetEvent(Second.Go[0]);
            ok(IsSignaled(Second.Done[0]), "the second call does not end\n");
            ok(Second.Call[0] == E_ACCESSDENIED, "the second call: 0x%lx\n", Second.Call[0]);
            CheckOwner(Owner, OWNER_CONNECTED);
            SetEvent(Second.Go[1]);
            ok(IsSignaled(Second.Done[1]), "the third call does not end\n");
            ok(Second.Call[1] == S_OK, "the third call: 0x%lx\n", Second.Call[1]);
            SetEvent(Leave);
            ok(IsSignaled(First.Done[0]), "the first call does not end\n");
            ok(First.Call[0] == S_OK, "the first call: 0x%lx\n", First.Call[0]);
            SetEvent(Stop);
            CloseHandle(Stop);
        }
        StopClient(&Second);
    }
    StopClient(&First);
    CoUninitialize();
}

/* Exit codes of a calling process, a failed call ends with its HRESULT */
#define CALLER_FAILED 1

/* Another process: calls the object whose marshalled form is on the command line */
static INT
RunCaller(PCSTR Text)
{
    LARGE_INTEGER Zero = { { 0 } };
    IPersist *Proxy = NULL;
    IStream *Stream;
    HRESULT Result;
    CLSID Class;
    UINT Byte;

    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    if (FAILED(CreateStreamOnHGlobal(NULL, TRUE, &Stream)))
        return CALLER_FAILED;
    for (; sscanf(Text, "%2x", &Byte) == 1; Text += 2)
        IStream_Write(Stream, &Byte, 1, NULL);
    IStream_Seek(Stream, Zero, STREAM_SEEK_SET, NULL);
    if (FAILED(CoUnmarshalInterface(Stream, &IID_IPersist, (void **)&Proxy)))
        return CALLER_FAILED;
    Result = IPersist_GetClassID(Proxy, &Class);
    if (Result == S_OK && !IsEqualCLSID(&Class, &TestClass))
        Result = E_UNEXPECTED;
    IPersist_Release(Proxy);
    IStream_Release(Stream);
    CoUninitialize();
    return Result;
}

static HRESULT
CallFromProcess(VOID)
{
    STARTUPINFOA Startup = { sizeof(Startup) };
    PROCESS_INFORMATION Process;
    CHAR CommandLine[MAX_PATH + 1100];
    HGLOBAL Memory;
    IStream *Stream;
    HRESULT Result;
    STATSTG Stat;
    PSTR *Arguments;
    PBYTE Data;
    DWORD Code = CALLER_FAILED;
    ULONG Index, Used;

    Result = CreateStreamOnHGlobal(NULL, TRUE, &Stream);
    if (FAILED(Result))
        return Result;
    Result = CoMarshalInterface(Stream, &IID_IPersist, (IUnknown *)&Object, MSHCTX_LOCAL, NULL, MSHLFLAGS_NORMAL);
    ok(Result == S_OK, "marshalling: 0x%lx\n", Result);
    IStream_Stat(Stream, &Stat, STATFLAG_NONAME);
    if (FAILED(Result) || Stat.cbSize.LowPart > 512)
    {
        IStream_Release(Stream);
        return E_FAIL;
    }
    winetest_get_mainargs(&Arguments);
    Used = sprintf(CommandLine, "\"%s\" PipeOwner caller ", Arguments[0]);
    GetHGlobalFromStream(Stream, &Memory);
    Data = GlobalLock(Memory);
    for (Index = 0; Index < Stat.cbSize.LowPart; Index++)
        Used += sprintf(CommandLine + Used, "%02x", Data[Index]);
    GlobalUnlock(Memory);
    IStream_Release(Stream);

    if (!CreateProcessA(NULL, CommandLine, NULL, NULL, FALSE, 0, NULL, NULL, &Startup, &Process))
    {
        ok(0, "CreateProcess failed: %lu\n", GetLastError());
        return E_FAIL;
    }
    ok(WaitForSingleObject(Process.hProcess, 2 * GUARD_MS) == WAIT_OBJECT_0, "the calling process does not end\n");
    GetExitCodeProcess(Process.hProcess, &Code);
    CloseHandle(Process.hThread);
    CloseHandle(Process.hProcess);
    return Code;
}

/* As above, but the calls come from other processes */
static VOID
TestRemote(VOID)
{
    HANDLE Owner, Stop;
    HRESULT Result;

    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    Result = CallFromProcess();
    ok(Result == S_OK, "before the other process: 0x%lx\n", Result);
    Owner = StartOwner(&Stop);
    if (Owner)
    {
        /* This one takes the instance that already listens, the next one gets the foreign one */
        Result = CallFromProcess();
        ok(Result == S_OK, "first call: 0x%lx\n", Result);
        Result = CallFromProcess();
        /* The release of the first proxy can have met the foreign instance already */
        ok(Result == E_ACCESSDENIED || Result == S_OK, "second call: 0x%lx\n", Result);
        Result = CallFromProcess();
        ok(Result == E_ACCESSDENIED || Result == S_OK, "third call: 0x%lx\n", Result);
        CheckOwner(Owner, OWNER_CONNECTED);
        Result = CallFromProcess();
        ok(Result == S_OK, "after the other process: 0x%lx\n", Result);
        SetEvent(Stop);
        CloseHandle(Stop);
    }
    CoUninitialize();
}

/* A client of a dead process with the same ID still holds its end of the pipe */
static VOID
TestLeftover(VOID)
{
    HANDLE Owner, Stop, Client;
    CHAR Name[64];

    Owner = StartOwner(&Stop);
    if (!Owner)
        return;
    GetPipeName(Name, GetCurrentProcessId());
    Client = CreateFileA(Name, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    ok(Client != INVALID_HANDLE_VALUE, "CreateFile: %lu\n", GetLastError());
    SetEvent(Stop);
    ok(IsSignaled(Owner), "the other process still runs\n");
    CloseHandle(Owner);
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    TestCall("with a leftover client");
    CoUninitialize();
    CloseHandle(Client);
    CloseHandle(Stop);
}

static DWORD WINAPI
ApartmentThread(PVOID Parameter)
{
    HRESULT Result;

    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    WaitForSingleObject(Parameter, GUARD_MS);
    Result = Marshal();
    CoUninitialize();
    return Result;
}

/* All apartments of a process share the pipe, whenever they come */
static VOID
TestApartments(VOID)
{
    HANDLE Threads[6], Start = CreateEventW(NULL, TRUE, FALSE, NULL);
    ULONG Round, Index;
    DWORD Result;

    for (Round = 0; Round < 3; Round++)
    {
        ResetEvent(Start);
        for (Index = 0; Index < ARRAYSIZE(Threads); Index++)
            Threads[Index] = CreateThread(NULL, 0, ApartmentThread, Start, 0, NULL);
        SetEvent(Start);
        for (Index = 0; Index < ARRAYSIZE(Threads); Index++)
        {
            Result = E_PENDING;
            ok(IsSignaled(Threads[Index]), "round %lu: apartment %lu does not end\n", Round, Index);
            GetExitCodeThread(Threads[Index], &Result);
            ok(Result == S_OK, "round %lu: apartment %lu: 0x%lx\n", Round, Index, Result);
            CloseHandle(Threads[Index]);
        }
        CoInitializeEx(NULL, COINIT_MULTITHREADED);
        TestCall("multithreaded apartment");
        CoUninitialize();
    }
    CloseHandle(Start);
}

START_TEST(PipeOwner)
{
    static const PCSTR Roles[] = { "squatted", "added", "leftover", "remote" };
    STARTUPINFOA Startup = { sizeof(Startup) };
    PROCESS_INFORMATION Process;
    CHAR Name[MAX_PATH + 64];
    PSTR *Arguments;
    INT Count;
    ULONG Index;

    Count = winetest_get_mainargs(&Arguments);
    if (Count >= 6 && !strcmp(Arguments[2], "owner"))
        ExitProcess(RunOwner(strtoul(Arguments[3], NULL, 10), (HANDLE)(ULONG_PTR)strtoul(Arguments[4], NULL, 10),
                             (HANDLE)(ULONG_PTR)strtoul(Arguments[5], NULL, 10)));
    if (Count >= 4 && !strcmp(Arguments[2], "caller"))
        ExitProcess(RunCaller(Arguments[3]));
    if (Count >= 3)
    {
        if (!strcmp(Arguments[2], Roles[0]))
            TestSquatted();
        else if (!strcmp(Arguments[2], Roles[1]))
            TestAdded();
        else if (!strcmp(Arguments[2], Roles[2]))
            TestLeftover();
        else if (!strcmp(Arguments[2], Roles[3]))
            TestRemote();
        return;
    }

    TestApartments();
    GetPipeName(Name, GetCurrentProcessId());
    if (!WaitNamedPipeA(Name, NMPWAIT_NOWAIT) && GetLastError() == ERROR_FILE_NOT_FOUND)
    {
        skip("COM endpoints are not pipes here\n");
        return;
    }
    for (Index = 0; Index < ARRAYSIZE(Roles); Index++)
    {
        sprintf(Name, "\"%s\" PipeOwner %s", Arguments[0], Roles[Index]);
        if (!CreateProcessA(NULL, Name, NULL, NULL, FALSE, 0, NULL, NULL, &Startup, &Process))
        {
            ok(0, "%s: CreateProcess failed: %lu\n", Roles[Index], GetLastError());
            continue;
        }
        winetest_wait_child_process(Process.hProcess);
        CloseHandle(Process.hThread);
        CloseHandle(Process.hProcess);
    }
}
