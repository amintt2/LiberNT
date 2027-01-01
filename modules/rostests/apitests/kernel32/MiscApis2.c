/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for CPU set masks, console options, remote pointers, OOBE state and other newer functions
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

/* The expected values come from the public documentation of each function */

#include "precomp.h"

#define CONSOLE_DEFAULT 0
#define CONSOLE_NO_WINDOW 2
#define RESULT_NO_CONSOLE 0
#define RESULT_NEW_CONSOLE 1
#define RESULT_EXISTING_CONSOLE 2

#define CHILD_FAILED 0x80
#define CHILD_ATTACHED_BEFORE 0x40

typedef struct _CONSOLE_OPTIONS
{
    LONG Mode;
    BOOL UseShowWindow;
    WORD ShowWindow;
} CONSOLE_OPTIONS;

typedef BOOL (WINAPI *GET_MASKS)(HANDLE, PGROUP_AFFINITY, USHORT, PUSHORT);
typedef BOOL (WINAPI *SET_MASKS)(HANDLE, PGROUP_AFFINITY, USHORT);
typedef BOOL (WINAPI *GET_SETS)(HANDLE, PULONG, ULONG, PULONG);

static HRESULT (WINAPI *pAllocConsoleWithOptions)(CONSOLE_OPTIONS *, LONG *);
static BOOL (WINAPI *pCeipIsOptedIn)(VOID);
static HRESULT (WINAPI *pConvertAuxiliaryCounterToPerformanceCounter)(ULONGLONG, PULONGLONG, PULONGLONG);
static HRESULT (WINAPI *pConvertPerformanceCounterToAuxiliaryCounter)(ULONGLONG, PULONGLONG, PULONGLONG);
static HANDLE (WINAPI *pCreateFileMapping2)(HANDLE, SECURITY_ATTRIBUTES *, ULONG, ULONG, ULONG, ULONG64, PCWSTR,
                                            PVOID, ULONG);
static HRESULT (WINAPI *pDecodeRemotePointer)(HANDLE, PVOID, PVOID *);
static HRESULT (WINAPI *pEncodeRemotePointer)(HANDLE, PVOID, PVOID *);
static BOOL (WINAPI *pEnumSystemGeoNames)(GEOCLASS, BOOL (WINAPI *)(PWSTR, LPARAM), LPARAM);
static HRESULT (WINAPI *pGetGamingDeviceModelInformation)(LONG *);
static GET_MASKS pGetProcessDefaultCpuSetMasks, pGetThreadSelectedCpuSetMasks;
static SET_MASKS pSetProcessDefaultCpuSetMasks, pSetThreadSelectedCpuSetMasks;
static GET_SETS pGetProcessDefaultCpuSets, pGetThreadSelectedCpuSets;
static BOOL (WINAPI *pOOBEComplete)(PBOOL);
static BOOL (WINAPI *pRegisterWaitUntilOOBECompleted)(VOID (CALLBACK *)(PVOID), PVOID, PVOID *);
static HRESULT (WINAPI *pQueryAuxiliaryCounterFrequency)(PULONGLONG);
static BOOL (WINAPI *pQueryOptionalDelayLoadedAPI)(HMODULE, LPCSTR, LPCSTR, DWORD);
static BOOL (WINAPI *pVirtualProtectFromApp)(PVOID, SIZE_T, ULONG, PULONG);
static BOOL (WINAPI *pVirtualUnlockEx)(HANDLE, PVOID, SIZE_T);
static HRESULT (WINAPI *pCreatePseudoConsole)(COORD, HANDLE, HANDLE, DWORD, PVOID *);
static HRESULT (WINAPI *pReleasePseudoConsole)(PVOID);
static VOID (WINAPI *pClosePseudoConsole)(PVOID);

static
VOID
Load(VOID)
{
    HMODULE Kernel32 = GetModuleHandleW(L"kernel32.dll");
    HMODULE KernelBase = GetModuleHandleW(L"kernelbase.dll");

#define LOAD(Name) \
    do { \
        p##Name = (PVOID)GetProcAddress(Kernel32, #Name); \
        if (!p##Name && KernelBase) \
            p##Name = (PVOID)GetProcAddress(KernelBase, #Name); \
    } while (0)
    LOAD(AllocConsoleWithOptions);
    LOAD(CeipIsOptedIn);
    LOAD(ConvertAuxiliaryCounterToPerformanceCounter);
    LOAD(ConvertPerformanceCounterToAuxiliaryCounter);
    LOAD(CreateFileMapping2);
    LOAD(DecodeRemotePointer);
    LOAD(EncodeRemotePointer);
    LOAD(EnumSystemGeoNames);
    LOAD(GetGamingDeviceModelInformation);
    LOAD(GetProcessDefaultCpuSetMasks);
    LOAD(GetThreadSelectedCpuSetMasks);
    LOAD(SetProcessDefaultCpuSetMasks);
    LOAD(SetThreadSelectedCpuSetMasks);
    LOAD(GetProcessDefaultCpuSets);
    LOAD(GetThreadSelectedCpuSets);
    LOAD(OOBEComplete);
    LOAD(RegisterWaitUntilOOBECompleted);
    LOAD(QueryAuxiliaryCounterFrequency);
    LOAD(QueryOptionalDelayLoadedAPI);
    LOAD(VirtualProtectFromApp);
    LOAD(VirtualUnlockEx);
    LOAD(CreatePseudoConsole);
    LOAD(ReleasePseudoConsole);
    LOAD(ClosePseudoConsole);
#undef LOAD
}

static
VOID
TestRemotePointer(VOID)
{
    PVOID Pointer = &Pointer, Encoded, Decoded;
    HANDLE Process;
    HRESULT Result;

    if (!pEncodeRemotePointer || !pDecodeRemotePointer)
    {
        skip("EncodeRemotePointer is missing\n");
        return;
    }

    Process = OpenProcess(PROCESS_ALL_ACCESS, FALSE, GetCurrentProcessId());
    ok(Process != NULL, "OpenProcess failed: %lu\n", GetLastError());
    Encoded = NULL;
    Result = pEncodeRemotePointer(Process, Pointer, &Encoded);
    ok_hex(Result, S_OK);
    ok_ptr(Encoded, EncodePointer(Pointer));
    Decoded = NULL;
    Result = pDecodeRemotePointer(Process, Encoded, &Decoded);
    ok_hex(Result, S_OK);
    ok_ptr(Decoded, Pointer);
    Result = pEncodeRemotePointer(GetCurrentProcess(), NULL, &Encoded);
    ok_hex(Result, S_OK);
    ok_ptr(Encoded, EncodePointer(NULL));
    CloseHandle(Process);

    Process = OpenProcess(SYNCHRONIZE, FALSE, GetCurrentProcessId());
    Result = pEncodeRemotePointer(Process, Pointer, &Encoded);
    ok_hex(Result, HRESULT_FROM_WIN32(ERROR_ACCESS_DENIED));
    CloseHandle(Process);
}

static
VOID
TestAuxiliaryCounter(VOID)
{
    ULONGLONG Frequency, Auxiliary, Performance, Error;
    LARGE_INTEGER Now, Second;
    HRESULT Result;

    if (!pQueryAuxiliaryCounterFrequency || !pConvertAuxiliaryCounterToPerformanceCounter ||
        !pConvertPerformanceCounterToAuxiliaryCounter)
    {
        skip("QueryAuxiliaryCounterFrequency is missing\n");
        return;
    }

    QueryPerformanceCounter(&Now);
    QueryPerformanceFrequency(&Second);
    Result = pQueryAuxiliaryCounterFrequency(&Frequency);
    if (Result == E_NOTIMPL)
    {
        ok_hex(pConvertPerformanceCounterToAuxiliaryCounter(Now.QuadPart, &Auxiliary, &Error), E_NOTIMPL);
        ok_hex(pConvertAuxiliaryCounterToPerformanceCounter(Now.QuadPart, &Performance, NULL), E_NOTIMPL);
        return;
    }
    ok_hex(Result, S_OK);
    ok(Frequency != 0, "The frequency is zero\n");
    Result = pConvertPerformanceCounterToAuxiliaryCounter(Now.QuadPart, &Auxiliary, &Error);
    ok_hex(Result, S_OK);
    Result = pConvertAuxiliaryCounterToPerformanceCounter(Auxiliary, &Performance, NULL);
    ok_hex(Result, S_OK);
    ok(llabs((LONGLONG)(Performance - Now.QuadPart)) <= Second.QuadPart / 1000, "Got %I64u for %I64d\n",
       Performance, Now.QuadPart);
}

static
VOID
TestCreateFileMapping2(VOID)
{
    static const WCHAR Name[] = L"Local\\LiberNT_CreateFileMapping2";
    HANDLE Mapping, Second;
    PVOID View;

    if (!pCreateFileMapping2)
    {
        skip("CreateFileMapping2 is missing\n");
        return;
    }

    Mapping = pCreateFileMapping2(INVALID_HANDLE_VALUE, NULL, FILE_MAP_READ, PAGE_READWRITE, SEC_COMMIT, 0x10000,
                                  Name, NULL, 0);
    ok(Mapping != NULL, "CreateFileMapping2 failed: %lu\n", GetLastError());
    View = MapViewOfFile(Mapping, FILE_MAP_READ, 0, 0, 0x10000);
    ok(View != NULL, "MapViewOfFile failed: %lu\n", GetLastError());
    if (View)
    {
        ok_int(*(PUCHAR)View, 0);
        UnmapViewOfFile(View);
    }
    SetLastError(0xdeadbeef);
    View = MapViewOfFile(Mapping, FILE_MAP_WRITE, 0, 0, 0x10000);
    ok(View == NULL, "The handle was not asked to write\n");
    ok_err(ERROR_ACCESS_DENIED);

    Second = pCreateFileMapping2(INVALID_HANDLE_VALUE, NULL, FILE_MAP_READ, PAGE_READWRITE, SEC_COMMIT, 0x10000,
                                 Name, NULL, 0);
    ok_err(ERROR_ALREADY_EXISTS);
    ok(Second != NULL, "No handle to the existing mapping\n");
    CloseHandle(Second);
    CloseHandle(Mapping);

    Mapping = pCreateFileMapping2(INVALID_HANDLE_VALUE, NULL, FILE_MAP_READ, PAGE_READWRITE, SEC_COMMIT, 0, NULL,
                                  NULL, 0);
    ok(Mapping == NULL, "A mapping of the paging file needs a size\n");
}

static
VOID
TestVirtualMemory(VOID)
{
    PUCHAR Memory = VirtualAlloc(NULL, 0x1000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    ULONG Old;

    ok(Memory != NULL, "VirtualAlloc failed: %lu\n", GetLastError());
    if (pVirtualProtectFromApp)
    {
        Old = 0;
        ok_int(pVirtualProtectFromApp(Memory, 0x1000, PAGE_READONLY, &Old), TRUE);
        ok_hex(Old, PAGE_READWRITE);
        ok_int(pVirtualProtectFromApp(Memory, 0x1000, PAGE_EXECUTE_READWRITE, &Old), FALSE);
        ok_int(pVirtualProtectFromApp(Memory, 0x1000, PAGE_EXECUTE_WRITECOPY, &Old), FALSE);
        ok_int(pVirtualProtectFromApp(Memory, 0x1000, PAGE_READWRITE, &Old), TRUE);
        ok_hex(Old, PAGE_READONLY);
    }
    else
    {
        skip("VirtualProtectFromApp is missing\n");
    }

    if (pVirtualUnlockEx)
    {
        ok_int(VirtualLock(Memory, 0x1000), TRUE);
        ok_int(pVirtualUnlockEx(GetCurrentProcess(), Memory, 0x1000), TRUE);
        SetLastError(0xdeadbeef);
        ok_int(pVirtualUnlockEx(GetCurrentProcess(), Memory, 0x1000), FALSE);
        ok_err(ERROR_NOT_LOCKED);
    }
    else
    {
        skip("VirtualUnlockEx is missing\n");
    }
    VirtualFree(Memory, 0, MEM_RELEASE);
}

typedef struct _GEO_SEARCH
{
    PCWSTR Wanted;
    ULONG Count;
    ULONG Limit;
    ULONG Digits;
    ULONG Letters;
    BOOL Found;
} GEO_SEARCH;

static
BOOL
WINAPI
GeoName(
    _In_ PWSTR Name,
    _In_ LPARAM Parameter)
{
    GEO_SEARCH *Search = (GEO_SEARCH *)Parameter;
    SIZE_T Length = wcslen(Name);

    Search->Count++;
    if (Length == 2 && iswupper(Name[0]) && iswupper(Name[1]))
        Search->Letters++;
    if (Length == 3 && iswdigit(Name[0]) && iswdigit(Name[1]) && iswdigit(Name[2]))
        Search->Digits++;
    if (Search->Wanted && !wcscmp(Name, Search->Wanted))
        Search->Found = TRUE;
    return Search->Count != Search->Limit;
}

static
VOID
TestGeoNames(VOID)
{
    GEO_SEARCH Nations = { L"FR" }, Regions = { L"150" }, All = { L"FR" }, Stopped = { NULL, 0, 3 };

    if (!pEnumSystemGeoNames)
    {
        skip("EnumSystemGeoNames is missing\n");
        return;
    }

    ok_int(pEnumSystemGeoNames(GEOCLASS_NATION, GeoName, (LPARAM)&Nations), TRUE);
    ok(Nations.Found, "France is missing\n");
    ok(Nations.Count > 200, "Only %lu nations\n", Nations.Count);
    ok_int(Nations.Letters + Nations.Digits, Nations.Count);
    ok_int(pEnumSystemGeoNames(GEOCLASS_REGION, GeoName, (LPARAM)&Regions), TRUE);
    ok(Regions.Found, "Europe, 150 in UN M.49, is missing\n");
    ok_int(Regions.Digits, Regions.Count);
    ok_int(pEnumSystemGeoNames(GEOCLASS_ALL, GeoName, (LPARAM)&All), TRUE);
    ok(All.Found, "France is missing\n");
    ok(All.Count >= Nations.Count + Regions.Count, "%lu names in all\n", All.Count);
    ok_int(pEnumSystemGeoNames(GEOCLASS_NATION, GeoName, (LPARAM)&Stopped), TRUE);
    ok_int(Stopped.Count, 3);

    SetLastError(0xdeadbeef);
    ok_int(pEnumSystemGeoNames(GEOCLASS_NATION, NULL, 0), FALSE);
    ok_err(ERROR_INVALID_PARAMETER);
    SetLastError(0xdeadbeef);
    ok_int(pEnumSystemGeoNames(5, GeoName, (LPARAM)&Stopped), FALSE);
    ok_err(ERROR_INVALID_FLAGS);
}

static
VOID
TestCpuSetMasks(
    _In_ HANDLE Object,
    _In_ GET_MASKS Get,
    _In_ SET_MASKS Set,
    _In_ GET_SETS GetSets)
{
    PROCESSOR_NUMBER Processor;
    GROUP_AFFINITY Affinity = { 0 }, Read[2];
    ULONG Ids[2], IdCount;
    USHORT Count;

    if (!Get || !Set || !GetSets)
    {
        skip("The CPU set mask functions are missing\n");
        return;
    }

    Count = 0x5555;
    ok_int(Get(Object, NULL, 0, &Count), TRUE);
    ok_int(Count, 0);

    GetCurrentProcessorNumberEx(&Processor);
    Affinity.Group = Processor.Group;
    Affinity.Mask = (KAFFINITY)1 << Processor.Number;
    ok_int(Set(Object, &Affinity, 1), TRUE);

    Count = 0x5555;
    SetLastError(0xdeadbeef);
    ok_int(Get(Object, NULL, 0, &Count), FALSE);
    ok_err(ERROR_INSUFFICIENT_BUFFER);
    ok_int(Count, 1);

    memset(Read, 0x55, sizeof(Read));
    ok_int(Get(Object, Read, RTL_NUMBER_OF(Read), &Count), TRUE);
    ok_int(Count, 1);
    ok_int(Read[0].Group, Affinity.Group);
    ok(Read[0].Mask == Affinity.Mask, "Got mask %Ix, expected %Ix\n", (UINT_PTR)Read[0].Mask, (UINT_PTR)Affinity.Mask);

    ok_int(GetSets(Object, Ids, RTL_NUMBER_OF(Ids), &IdCount), TRUE);
    ok_int(IdCount, 1);

    ok_int(Set(Object, NULL, 0), TRUE);
    Count = 0x5555;
    ok_int(Get(Object, Read, RTL_NUMBER_OF(Read), &Count), TRUE);
    ok_int(Count, 0);
}

static
DWORD
PolicyValue(VOID)
{
    static const PCWSTR Keys[] =
    {
        L"Software\\Policies\\Microsoft\\SQMClient\\Windows",
        L"Software\\Microsoft\\SQMClient\\Windows"
    };
    DWORD Value, Size;
    ULONG Index;

    for (Index = 0; Index < RTL_NUMBER_OF(Keys); Index++)
    {
        Size = sizeof(Value);
        if (!RegGetValueW(HKEY_LOCAL_MACHINE, Keys[Index], L"CEIPEnable", RRF_RT_REG_DWORD, NULL, &Value, &Size))
            return Value;
    }
    return 0;
}

static
VOID
CALLBACK
SetupCompleted(
    _In_ PVOID Context)
{
    SetEvent(Context);
}

static
VOID
TestSystemState(VOID)
{
    LONG Model[2] = { 0x5555, 0x5555 };
    PVOID Wait = NULL;
    BOOL Complete = 0x5555;

    if (pCeipIsOptedIn)
        ok_int(!!pCeipIsOptedIn(), PolicyValue() == 1);
    else
        skip("CeipIsOptedIn is missing\n");

    if (pGetGamingDeviceModelInformation)
    {
        ok_hex(pGetGamingDeviceModelInformation(Model), S_OK);
        ok_int(Model[0], 0);
        ok_int(Model[1], 0);
    }
    else
    {
        skip("GetGamingDeviceModelInformation is missing\n");
    }

    if (!pOOBEComplete || !pRegisterWaitUntilOOBECompleted)
    {
        skip("OOBEComplete is missing\n");
        return;
    }
    ok_int(pOOBEComplete(&Complete), TRUE);
    ok(Complete == TRUE || Complete == FALSE, "Got %d\n", Complete);
    if (Complete)
    {
        SetLastError(0xdeadbeef);
        ok_int(pRegisterWaitUntilOOBECompleted(SetupCompleted, NULL, &Wait), FALSE);
        ok_err(ERROR_INVALID_STATE);
    }
}

static
VOID
TestDelayLoad(VOID)
{
    HMODULE Self = GetModuleHandleW(NULL);

    if (!pQueryOptionalDelayLoadedAPI)
    {
        skip("QueryOptionalDelayLoadedAPI is missing\n");
        return;
    }
    ok_int(pQueryOptionalDelayLoadedAPI(Self, "KERNEL32.dll", "GetTickCount", 0), TRUE);
    ok_int(pQueryOptionalDelayLoadedAPI(Self, "kernel32.dll", "gettickcount", 0), FALSE);
    ok_int(pQueryOptionalDelayLoadedAPI(Self, "kernel32.dll", "LiberNTNoSuchFunction", 0), FALSE);
    ok_int(pQueryOptionalDelayLoadedAPI(Self, "libernt_no_such.dll", "GetTickCount", 0), FALSE);
    ok_int(pQueryOptionalDelayLoadedAPI(Self, "kernel32.dll", "GetTickCount", 1), FALSE);
}

static
DWORD
ConsoleChild(VOID)
{
    CONSOLE_OPTIONS Options = { CONSOLE_NO_WINDOW };
    LONG First = 3, Second = 3, Third = 3;
    DWORD Code = 0;

    if (!pAllocConsoleWithOptions)
        return CHILD_FAILED;
    if (GetConsoleCP())
        Code |= CHILD_ATTACHED_BEFORE;
    if (pAllocConsoleWithOptions(NULL, &First) != S_OK)
        return CHILD_FAILED | 1;
    if ((First != RESULT_NO_CONSOLE) != (GetConsoleCP() != 0))
        return CHILD_FAILED | 2;
    if (pAllocConsoleWithOptions(&Options, &Second) != S_OK)
        return CHILD_FAILED | 3;
    if (!GetConsoleCP())
        return CHILD_FAILED | 4;
    if (pAllocConsoleWithOptions(&Options, &Third) != S_OK)
        return CHILD_FAILED | 5;
    return Code | First | (Second << 2) | (Third << 4);
}

static
DWORD
RunConsoleChild(
    _In_ DWORD Flags)
{
    STARTUPINFOW Startup = { sizeof(Startup) };
    PROCESS_INFORMATION Process;
    WCHAR Path[MAX_PATH], Command[MAX_PATH + 32];
    DWORD Code = ~0u;

    GetModuleFileNameW(NULL, Path, RTL_NUMBER_OF(Path));
    StringCbPrintfW(Command, sizeof(Command), L"\"%s\" MiscApis2 console", Path);
    if (!CreateProcessW(Path, Command, NULL, NULL, FALSE, Flags, NULL, NULL, &Startup, &Process))
    {
        ok(FALSE, "CreateProcess failed: %lu\n", GetLastError());
        return Code;
    }
    if (WaitForSingleObject(Process.hProcess, 30000) != WAIT_OBJECT_0)
        TerminateProcess(Process.hProcess, ~0u);
    WaitForSingleObject(Process.hProcess, 5000);
    GetExitCodeProcess(Process.hProcess, &Code);
    CloseHandle(Process.hThread);
    CloseHandle(Process.hProcess);
    return Code;
}

static
VOID
TestConsoleOptions(VOID)
{
    if (!pAllocConsoleWithOptions)
    {
        skip("AllocConsoleWithOptions is missing\n");
        return;
    }
    ok_hex(RunConsoleChild(DETACHED_PROCESS),
           RESULT_NO_CONSOLE | (RESULT_NEW_CONSOLE << 2) | (RESULT_EXISTING_CONSOLE << 4));
    ok_hex(RunConsoleChild(CREATE_NO_WINDOW),
           CHILD_ATTACHED_BEFORE | RESULT_EXISTING_CONSOLE | (RESULT_EXISTING_CONSOLE << 2) |
           (RESULT_EXISTING_CONSOLE << 4));
}

static
DWORD
WINAPI
DrainPipe(
    _In_ PVOID Parameter)
{
    CHAR Buffer[256];
    DWORD Read;

    while (ReadFile(Parameter, Buffer, sizeof(Buffer), &Read, NULL))
        ;
    return GetLastError();
}

static
VOID
TestReleasePseudoConsole(VOID)
{
    HANDLE InputRead, InputWrite, OutputRead, OutputWrite, Thread;
    STARTUPINFOEXW Startup = { { sizeof(Startup) } };
    WCHAR Command[] = L"cmd.exe /c exit 7";
    PROCESS_INFORMATION Process;
    COORD Size = { 80, 25 };
    PVOID Console = NULL;
    SIZE_T Length = 0;
    DWORD Code;
    HRESULT Result;

    if (!pReleasePseudoConsole || !pCreatePseudoConsole || !pClosePseudoConsole)
    {
        skip("ReleasePseudoConsole is missing\n");
        return;
    }
    ok_hex(pReleasePseudoConsole(NULL), E_INVALIDARG);

    ok(CreatePipe(&InputRead, &InputWrite, NULL, 0), "CreatePipe failed: %lu\n", GetLastError());
    ok(CreatePipe(&OutputRead, &OutputWrite, NULL, 0), "CreatePipe failed: %lu\n", GetLastError());
    Result = pCreatePseudoConsole(Size, InputRead, OutputWrite, 0, &Console);
    ok_hex(Result, S_OK);
    CloseHandle(InputRead);
    CloseHandle(OutputWrite);
    if (FAILED(Result))
    {
        CloseHandle(InputWrite);
        CloseHandle(OutputRead);
        return;
    }
    Thread = CreateThread(NULL, 0, DrainPipe, OutputRead, 0, NULL);

    InitializeProcThreadAttributeList(NULL, 1, 0, &Length);
    Startup.lpAttributeList = HeapAlloc(GetProcessHeap(), 0, Length);
    InitializeProcThreadAttributeList(Startup.lpAttributeList, 1, 0, &Length);
    UpdateProcThreadAttribute(Startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE, Console,
                              sizeof(Console), NULL, NULL);
    if (CreateProcessW(NULL, Command, NULL, NULL, FALSE, EXTENDED_STARTUPINFO_PRESENT, NULL, NULL,
                       &Startup.StartupInfo, &Process))
    {
        ok_hex(pReleasePseudoConsole(Console), S_OK);
        ok_int(WaitForSingleObject(Process.hProcess, 30000), WAIT_OBJECT_0);
        GetExitCodeProcess(Process.hProcess, &Code);
        ok_int(Code, 7);
        CloseHandle(Process.hThread);
        CloseHandle(Process.hProcess);

        /* The output pipe breaks once the last client is gone, before the console is closed */
        ok_int(WaitForSingleObject(Thread, 30000), WAIT_OBJECT_0);
        GetExitCodeThread(Thread, &Code);
        ok_int(Code, ERROR_BROKEN_PIPE);
    }
    else
    {
        ok(FALSE, "CreateProcess failed: %lu\n", GetLastError());
    }

    pClosePseudoConsole(Console);
    ok_int(WaitForSingleObject(Thread, 30000), WAIT_OBJECT_0);
    CloseHandle(Thread);
    CloseHandle(InputWrite);
    CloseHandle(OutputRead);
    DeleteProcThreadAttributeList(Startup.lpAttributeList);
    HeapFree(GetProcessHeap(), 0, Startup.lpAttributeList);
}

START_TEST(MiscApis2)
{
    char **Arguments;
    int Count = winetest_get_mainargs(&Arguments);

    Load();
    if (Count >= 3 && !strcmp(Arguments[2], "console"))
        ExitProcess(ConsoleChild());

    TestRemotePointer();
    TestAuxiliaryCounter();
    TestCreateFileMapping2();
    TestVirtualMemory();
    TestGeoNames();
    TestCpuSetMasks(GetCurrentProcess(), pGetProcessDefaultCpuSetMasks, pSetProcessDefaultCpuSetMasks,
                    pGetProcessDefaultCpuSets);
    TestCpuSetMasks(GetCurrentThread(), pGetThreadSelectedCpuSetMasks, pSetThreadSelectedCpuSetMasks,
                    pGetThreadSelectedCpuSets);
    TestSystemState();
    TestDelayLoad();
    TestConsoleOptions();
    TestReleasePseudoConsole();
}
