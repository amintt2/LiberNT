/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     Tests for stepping through, enumerating and deleting symbols by address
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <windows.h>
#include <dbghelp.h>

#define BASE 0x10000000ull

typedef BOOL (WINAPI *STEP)(HANDLE, PSYMBOL_INFO);
typedef BOOL (WINAPI *STEPW)(HANDLE, PSYMBOL_INFOW);
typedef BOOL (WINAPI *ENUM_FOR_ADDR)(HANDLE, DWORD64, PSYM_ENUMERATESYMBOLS_CALLBACK, PVOID);
typedef BOOL (WINAPI *ENUM_FOR_ADDRW)(HANDLE, DWORD64, PSYM_ENUMERATESYMBOLS_CALLBACKW, PVOID);
typedef BOOL (WINAPI *ENUM_EX)(HANDLE, ULONG64, PCSTR, PSYM_ENUMERATESYMBOLS_CALLBACK, PVOID, DWORD);
typedef BOOL (WINAPI *ENUM_EXW)(HANDLE, ULONG64, PCWSTR, PSYM_ENUMERATESYMBOLS_CALLBACKW, PVOID, DWORD);
typedef BOOL (WINAPI *DELETE_SYMBOL)(HANDLE, ULONG64, PCSTR, DWORD64, DWORD);
typedef BOOL (WINAPI *DELETE_SYMBOLW)(HANDLE, ULONG64, PCWSTR, DWORD64, DWORD);
typedef BOOL (WINAPI *ENUM_PROCESSES)(PSYM_ENUMPROCESSES_CALLBACK, PVOID);
typedef BOOL (WINAPI *GET_PARENT)(HWND *);

static STEP Next, Prev;
static STEPW NextW, PrevW;
static HANDLE Process;

struct names
{
    ULONG Count;
    ULONG StopAt;
    CHAR Names[8][16];
};

static BOOL CALLBACK CollectNames(PSYMBOL_INFO Info, ULONG Size, PVOID Context)
{
    struct names *Names = Context;

    if (Names->Count < ARRAYSIZE(Names->Names))
        lstrcpynA(Names->Names[Names->Count], Info->Name, ARRAYSIZE(Names->Names[0]));
    Names->Count++;
    ok(Size == Info->Size, "%s: size %lu, expected %lu\n", Info->Name, Size, Info->Size);
    return Names->Count != Names->StopAt;
}

static BOOL CALLBACK CollectNamesW(PSYMBOL_INFOW Info, ULONG Size, PVOID Context)
{
    struct names *Names = Context;

    if (Names->Count < ARRAYSIZE(Names->Names))
        WideCharToMultiByte(CP_ACP, 0, Info->Name, -1, Names->Names[Names->Count], ARRAYSIZE(Names->Names[0]), NULL, NULL);
    Names->Count++;
    return Names->Count != Names->StopAt;
}

static BOOL CALLBACK CountProcesses(HANDLE Handle, PVOID Context)
{
    PULONG Counts = Context;

    Counts[0]++;
    if (Handle == Process)
        Counts[1]++;
    return Counts[0] != Counts[2];
}

static VOID CheckStep(ULONG Line, BOOL Forward, DWORD64 From, PCSTR Name, DWORD64 Address)
{
    BYTE Buffer[sizeof(SYMBOL_INFO) + 64], WideBuffer[sizeof(SYMBOL_INFOW) + 128], OldBuffer[sizeof(IMAGEHLP_SYMBOL64) + 64];
    PSYMBOL_INFO Info = (PSYMBOL_INFO)Buffer;
    PSYMBOL_INFOW Wide = (PSYMBOL_INFOW)WideBuffer;
    PIMAGEHLP_SYMBOL64 Old = (PIMAGEHLP_SYMBOL64)OldBuffer;
    CHAR Converted[64];
    BOOL Ret, RetW, RetOld;

    memset(Buffer, 0, sizeof(Buffer));
    Info->SizeOfStruct = sizeof(*Info);
    Info->MaxNameLen = 64;
    Info->Address = From;
    memset(WideBuffer, 0, sizeof(WideBuffer));
    Wide->SizeOfStruct = sizeof(*Wide);
    Wide->MaxNameLen = 64;
    Wide->Address = From;
    memset(OldBuffer, 0, sizeof(OldBuffer));
    Old->SizeOfStruct = sizeof(*Old);
    Old->MaxNameLength = 64;
    Old->Address = From;

    Ret = Forward ? Next(Process, Info) : Prev(Process, Info);
    RetW = Forward ? NextW(Process, Wide) : PrevW(Process, Wide);
    RetOld = Forward ? SymGetSymNext64(Process, Old) : SymGetSymPrev64(Process, Old);
    if (!Name)
    {
        ok_(__FILE__, Line)(!Ret && !RetW && !RetOld, "Expected no symbol: %d %d %d, %s\n", Ret, RetW, RetOld, Info->Name);
        return;
    }
    ok_(__FILE__, Line)(Ret && RetW && RetOld, "Step failed: %d %d %d, error %lu\n", Ret, RetW, RetOld, GetLastError());
    if (!Ret || !RetW || !RetOld)
        return;
    ok_(__FILE__, Line)(!strcmp(Info->Name, Name) && Info->Address == Address && Info->ModBase == BASE,
                        "Got %s at %I64x in %I64x, expected %s\n", Info->Name, Info->Address, Info->ModBase, Name);
    WideCharToMultiByte(CP_ACP, 0, Wide->Name, -1, Converted, ARRAYSIZE(Converted), NULL, NULL);
    ok_(__FILE__, Line)(!strcmp(Converted, Name) && Wide->Address == Address, "W: got %s at %I64x\n", Converted, Wide->Address);
    ok_(__FILE__, Line)(!strcmp(Old->Name, Name) && Old->Address == Address && Old->Size == Info->Size,
                        "64: got %s at %I64x size %lx\n", Old->Name, Old->Address, Old->Size);
}

#define CHECK_NEXT(From, Name, Address) CheckStep(__LINE__, TRUE, BASE + (From), Name, BASE + (Address))
#define CHECK_PREV(From, Name, Address) CheckStep(__LINE__, FALSE, BASE + (From), Name, BASE + (Address))

static BOOL FindAt(DWORD64 Address)
{
    BYTE Buffer[sizeof(SYMBOL_INFO) + 64];
    PSYMBOL_INFO Info = (PSYMBOL_INFO)Buffer;

    memset(Buffer, 0, sizeof(Buffer));
    Info->SizeOfStruct = sizeof(*Info);
    Info->MaxNameLen = 64;
    return SymFromAddr(Process, Address, NULL, Info);
}

static VOID TestForAddress(HMODULE Module)
{
    ENUM_FOR_ADDR EnumForAddr = (ENUM_FOR_ADDR)GetProcAddress(Module, "SymEnumSymbolsForAddr");
    ENUM_FOR_ADDRW EnumForAddrW = (ENUM_FOR_ADDRW)GetProcAddress(Module, "SymEnumSymbolsForAddrW");
    struct names Names;

    ok(EnumForAddr && EnumForAddrW, "SymEnumSymbolsForAddr missing\n");
    if (!EnumForAddr || !EnumForAddrW)
        return;

    memset(&Names, 0, sizeof(Names));
    ok(EnumForAddr(Process, BASE + 0x1084, CollectNames, &Names), "Failed: %lu\n", GetLastError());
    ok(Names.Count == 2 && !strcmp(Names.Names[0], "alpha") && !strcmp(Names.Names[1], "gamma"),
       "Got %lu: %s %s\n", Names.Count, Names.Names[0], Names.Names[1]);
    memset(&Names, 0, sizeof(Names));
    ok(EnumForAddrW(Process, BASE + 0x1084, CollectNamesW, &Names), "Failed: %lu\n", GetLastError());
    ok(Names.Count == 2 && !strcmp(Names.Names[0], "alpha") && !strcmp(Names.Names[1], "gamma"),
       "Got %lu: %s %s\n", Names.Count, Names.Names[0], Names.Names[1]);
    memset(&Names, 0, sizeof(Names));
    Names.StopAt = 1;
    ok(EnumForAddr(Process, BASE + 0x1084, CollectNames, &Names) && Names.Count == 1, "Got %lu\n", Names.Count);
    memset(&Names, 0, sizeof(Names));
    ok(EnumForAddr(Process, BASE + 0x10ff, CollectNames, &Names) && Names.Count == 1, "Last byte: %lu\n", Names.Count);
    memset(&Names, 0, sizeof(Names));
    ok(!EnumForAddr(Process, BASE + 0x1100, CollectNames, &Names) && !Names.Count, "Past the end: %lu\n", Names.Count);
    ok(!EnumForAddr(Process, BASE - 1, CollectNames, &Names) && !Names.Count, "Outside: %lu\n", Names.Count);
}

static VOID TestEnumOptions(HMODULE Module)
{
    ENUM_EX EnumEx = (ENUM_EX)GetProcAddress(Module, "SymEnumSymbolsEx");
    ENUM_EXW EnumExW = (ENUM_EXW)GetProcAddress(Module, "SymEnumSymbolsExW");
    struct names Names;

    ok(EnumEx && EnumExW, "SymEnumSymbolsEx missing\n");
    if (!EnumEx || !EnumExW)
        return;

    memset(&Names, 0, sizeof(Names));
    ok(EnumEx(Process, BASE, "*", CollectNames, &Names, SYMENUM_OPTIONS_DEFAULT) && Names.Count == 3, "Got %lu\n", Names.Count);
    memset(&Names, 0, sizeof(Names));
    ok(EnumExW(Process, BASE, L"*", CollectNamesW, &Names, SYMENUM_OPTIONS_DEFAULT) && Names.Count == 3, "Got %lu\n", Names.Count);

    /* LiberNT cannot enumerate inline symbols yet. It has to say so and not pass off the other symbols as all there are.
       Windows 11 supports the option, so this part is for LiberNT only: change it when LiberNT supports it too. */
    if (!is_reactos())
    {
        skip("Inline symbols are supported\n");
        return;
    }
    memset(&Names, 0, sizeof(Names));
    SetLastError(0xdeadbeef);
    ok(!EnumEx(Process, BASE, "*", CollectNames, &Names, SYMENUM_OPTIONS_DEFAULT | SYMENUM_OPTIONS_INLINE),
       "Inline symbols are left out without an error\n");
    ok(GetLastError() == ERROR_NOT_SUPPORTED && !Names.Count, "Error %lu, %lu symbols\n", GetLastError(), Names.Count);
    SetLastError(0xdeadbeef);
    ok(!EnumExW(Process, BASE, L"*", CollectNamesW, &Names, SYMENUM_OPTIONS_INLINE), "Inline symbols are left out without an error\n");
    ok(GetLastError() == ERROR_NOT_SUPPORTED && !Names.Count, "Error %lu, %lu symbols\n", GetLastError(), Names.Count);
}

static VOID TestProcesses(HMODULE Module)
{
    ENUM_PROCESSES EnumProcesses = (ENUM_PROCESSES)GetProcAddress(Module, "SymEnumProcesses");
    GET_PARENT GetParentWindow = (GET_PARENT)GetProcAddress(Module, "SymGetParentWindow");
    HANDLE Second = OpenProcess(PROCESS_ALL_ACCESS, FALSE, GetCurrentProcessId());
    ULONG Counts[3] = { 0 };
    HWND Window = NULL;

    ok(EnumProcesses != NULL, "SymEnumProcesses missing\n");
    if (EnumProcesses)
    {
        ok(EnumProcesses(CountProcesses, Counts) && Counts[0] == 1 && Counts[1] == 1, "Got %lu %lu\n", Counts[0], Counts[1]);
        ok(SymInitialize(Second, NULL, FALSE), "SymInitialize failed: %lu\n", GetLastError());
        memset(Counts, 0, sizeof(Counts));
        ok(EnumProcesses(CountProcesses, Counts) && Counts[0] == 2 && Counts[1] == 1, "Got %lu %lu\n", Counts[0], Counts[1]);
        memset(Counts, 0, sizeof(Counts));
        Counts[2] = 1;
        ok(EnumProcesses(CountProcesses, Counts) && Counts[0] == 1, "Got %lu after a stop\n", Counts[0]);
        SymCleanup(Second);
    }
    CloseHandle(Second);

    ok(GetParentWindow != NULL, "SymGetParentWindow missing\n");
    if (GetParentWindow)
    {
        ok(SymSetParentWindow(GetDesktopWindow()), "SymSetParentWindow failed\n");
        ok(GetParentWindow(&Window) && Window == GetDesktopWindow(), "Got window %p\n", Window);
        ok(SymSetParentWindow(NULL) && GetParentWindow(&Window) && !Window, "Got window %p\n", Window);
    }
}

START_TEST(SymbolSequence)
{
    HMODULE Module = LoadLibraryW(L"dbghelp.dll");
    DELETE_SYMBOL Delete = (DELETE_SYMBOL)GetProcAddress(Module, "SymDeleteSymbol");
    DELETE_SYMBOLW DeleteW = (DELETE_SYMBOLW)GetProcAddress(Module, "SymDeleteSymbolW");
    struct names Names;
    DWORD64 Base;

    Process = GetCurrentProcess();
    Next = (STEP)GetProcAddress(Module, "SymNext");
    Prev = (STEP)GetProcAddress(Module, "SymPrev");
    NextW = (STEPW)GetProcAddress(Module, "SymNextW");
    PrevW = (STEPW)GetProcAddress(Module, "SymPrevW");
    ok(Next && Prev && NextW && PrevW && Delete && DeleteW, "Exports missing\n");
    if (!Next || !Prev || !NextW || !PrevW || !Delete || !DeleteW)
        return;

    ok(SymInitialize(Process, NULL, FALSE), "SymInitialize failed: %lu\n", GetLastError());
    Base = SymLoadModuleEx(Process, NULL, "virtual", "virtual", BASE, 0x10000, NULL, SLMFLAG_VIRTUAL);
    ok(Base == BASE, "SymLoadModuleEx: %I64x, error %lu\n", Base, GetLastError());
    ok(SymAddSymbol(Process, BASE, "beta", BASE + 0x2000, 0x10, 0), "beta: %lu\n", GetLastError());
    ok(SymAddSymbol(Process, BASE, "alpha", BASE + 0x1000, 0x100, 0), "alpha: %lu\n", GetLastError());
    ok(SymAddSymbol(Process, BASE, "gamma", BASE + 0x1080, 0x10, 0), "gamma: %lu\n", GetLastError());

    CHECK_NEXT(0, "alpha", 0x1000);
    CHECK_NEXT(0x1000, "gamma", 0x1080);
    CHECK_NEXT(0x1080, "beta", 0x2000);
    CHECK_NEXT(0x2000, NULL, 0);
    CHECK_PREV(0xffff, "beta", 0x2000);
    CHECK_PREV(0x2000, "gamma", 0x1080);
    CHECK_PREV(0x1080, "alpha", 0x1000);
    CHECK_PREV(0x1000, NULL, 0);
    CHECK_NEXT(0x10000, NULL, 0);
    TestForAddress(Module);
    TestEnumOptions(Module);

    /* symbols added or deleted later take part at once */
    ok(SymAddSymbol(Process, BASE, "delta", BASE + 0x1800, 4, 0), "delta: %lu\n", GetLastError());
    CHECK_NEXT(0x1080, "delta", 0x1800);
    ok(!Delete(Process, BASE, "delta", BASE + 0x1804, 0), "Deleted with a wrong address\n");
    ok(!Delete(Process, BASE, "alpha", BASE + 0x1800, 0), "Deleted with a wrong name\n");
    ok(FindAt(BASE + 0x1800), "delta is gone\n");
    ok(Delete(Process, BASE, "delta", BASE + 0x1800, 0), "Delete failed: %lu\n", GetLastError());
    ok(!FindAt(BASE + 0x1800), "delta is still there\n");
    ok(!Delete(Process, BASE, "delta", BASE + 0x1800, 0), "Deleted twice\n");
    CHECK_NEXT(0x1080, "beta", 0x2000);
    ok(DeleteW(Process, BASE, L"gamma", BASE + 0x1080, 0), "DeleteW failed: %lu\n", GetLastError());
    CHECK_NEXT(0x1000, "beta", 0x2000);
    memset(&Names, 0, sizeof(Names));
    ok(SymEnumSymbols(Process, BASE, "*", CollectNames, &Names) && Names.Count == 2, "%lu symbols left\n", Names.Count);

    ok(Delete(Process, BASE, NULL, BASE + 0x1000, 0), "Delete by address failed: %lu\n", GetLastError());
    ok(Delete(Process, BASE, NULL, BASE + 0x2000, 0), "Delete by address failed: %lu\n", GetLastError());
    ok(!FindAt(BASE + 0x1000) && !FindAt(BASE + 0x2000), "Symbols are still there\n");
    CHECK_NEXT(0, NULL, 0);
    ok(SymAddSymbol(Process, BASE, "last", BASE + 0x3000, 4, 0), "last: %lu\n", GetLastError());
    ok(FindAt(BASE + 0x3000), "last not found\n");
    CHECK_NEXT(0, "last", 0x3000);

    TestProcesses(Module);
    SymCleanup(Process);
}
