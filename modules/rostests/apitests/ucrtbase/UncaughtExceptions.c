/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test for __uncaught_exceptions with hand-written tables for __CxxFrameHandler3
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <string.h>

#ifdef _M_AMD64

#define CXX_EXCEPTION 0xE06D7363
#define CXX_MAGIC 0x19930520
#define CXX_MAGIC_FLAGS 0x19930522
#define FRAME_SIZE 0x38
#define UNWIND_HELP 0x20
#define CATCH_OBJECT 0x28
#define CATCH_FRAME 0x38
#define TRY_START 0x0D
#define TRY_END 0x1A
#define CONTINUE_AT 0x24

/* int Function(void) { try { Object Local; Callee(); } catch (int Value) { Caught(); return Value; } return -1; } */
typedef struct _IMAGE
{
    BYTE Function[0x40], Catch[0x30], Destructor[0x10], Handler[0x10];
    RUNTIME_FUNCTION Table[2];
    struct { BYTE Header[8]; ULONG Handler, Data; } FunctionUnwind, CatchUnwind;
    struct { ULONG Magic, States, UnwindMap, TryCount, TryMap, IpCount, IpMap; LONG UnwindHelp; ULONG Expected, Flags; } Descriptor;
    struct { LONG Next; ULONG Action; } UnwindMap[3];
    struct { LONG Low, High, CatchHigh, Count; ULONG Catches; } TryMap;
    struct { ULONG Flags, Type; LONG Object; ULONG Handler; LONG Frame; } CatchMap;
    struct { ULONG Address; LONG State; } IpMap[4];
    struct { PVOID Table, Spare; CHAR Name[8]; } Type;
    struct { ULONG Attributes, Unwind, Compatible, Types; } Throw;
    struct { ULONG Count, Type; } Types;
    struct { ULONG Properties, Type; LONG Displacement[3]; ULONG Size, Copy; } Catchable;
} IMAGE, *PIMAGE;

#define RVA(Field) ((ULONG)FIELD_OFFSET(IMAGE, Field))

typedef int (WINAPI *FUNCTION)(VOID);
typedef enum _PLACE { InnerDestructor = 1, InnerCatch, OuterDestructor, OuterDestructorEnd, OuterCatch, End } PLACE;
typedef struct _STEP { PLACE Place; int Count; } STEP;

static int (__cdecl *UncaughtExceptions)(void);
static PVOID Handler;
static PIMAGE Outer, Inner;
static STEP Steps[16];
static ULONG StepCount;
static BOOL ThrowInDestructor, ThrowAgain;
static int Thrown;

static VOID
Record(PLACE Place)
{
    if (StepCount < ARRAYSIZE(Steps))
    {
        Steps[StepCount].Place = Place;
        Steps[StepCount++].Count = UncaughtExceptions();
    }
}

static VOID WINAPI
Throw(VOID)
{
    ULONG_PTR Parameters[4] = { CXX_MAGIC, (ULONG_PTR)&Thrown, (ULONG_PTR)&Outer->Throw, (ULONG_PTR)Outer };

    Thrown = 1;
    RaiseException(CXX_EXCEPTION, EXCEPTION_NONCONTINUABLE, 4, Parameters);
}

static VOID WINAPI
CallInner(VOID)
{
    ((FUNCTION)(PVOID)Inner->Function)();
}

static VOID WINAPI
DestroyInner(VOID)
{
    Record(InnerDestructor);
}

static VOID WINAPI
CatchInner(VOID)
{
    ULONG_PTR Parameters[4] = { CXX_MAGIC };

    Record(InnerCatch);
    if (ThrowAgain)
        RaiseException(CXX_EXCEPTION, EXCEPTION_NONCONTINUABLE, 4, Parameters);
}

static VOID WINAPI
DestroyOuter(VOID)
{
    Record(OuterDestructor);
    if (ThrowInDestructor)
    {
        CallInner();
        Record(OuterDestructorEnd);
    }
}

static VOID WINAPI
CatchOuter(VOID)
{
    Record(OuterCatch);
}

static VOID
Put(PBYTE Code, PVOID Target)
{
    memcpy(Code, &Target, sizeof(Target));
}

static PIMAGE
CreateImage(PVOID Destroy, PVOID Caught)
{
    static const BYTE Function[] =
    {
        0x48, 0x83, 0xEC, FRAME_SIZE,                                   /* 00 sub rsp, FRAME_SIZE */
        0x48, 0xC7, 0x44, 0x24, UNWIND_HELP, 0xFE, 0xFF, 0xFF, 0xFF,    /* 04 mov qword ptr [rsp + UNWIND_HELP], -2 */
        0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0,                             /* 0d mov rax, Callee */
        0xFF, 0xD0, 0x90,                                               /* 17 call rax; nop */
        0xB8, 0xFF, 0xFF, 0xFF, 0xFF,                                   /* 1a mov eax, -1 */
        0x48, 0x83, 0xC4, FRAME_SIZE, 0xC3,                             /* 1f add rsp, FRAME_SIZE; ret */
        0x8B, 0x44, 0x24, CATCH_OBJECT,                                 /* 24 mov eax, [rsp + CATCH_OBJECT] */
        0x48, 0x83, 0xC4, FRAME_SIZE, 0xC3,                             /* 28 add rsp, FRAME_SIZE; ret */
    };
    static const BYTE Catch[] =
    {
        0x48, 0x89, 0x54, 0x24, 0x10,                                   /* 00 mov [rsp + 10h], rdx */
        0x48, 0x83, 0xEC, 0x28,                                         /* 05 sub rsp, 28h */
        0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0,                             /* 09 mov rax, Caught */
        0xFF, 0xD0,                                                     /* 13 call rax */
        0x48, 0x8D, 0x05, 0, 0, 0, 0,                                   /* 15 lea rax, [Function + CONTINUE_AT] */
        0x48, 0x83, 0xC4, 0x28, 0xC3,                                   /* 1c add rsp, 28h; ret */
    };
    static const BYTE Jump[] = { 0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xE0 };
    /* Version 1 with an exception and unwind handler and one stack allocation */
    static const BYTE FunctionUnwind[] = { 0x19, 4, 1, 0, 4, 0x02 | ((FRAME_SIZE - 8) / 8) << 4 };
    static const BYTE CatchUnwind[] = { 0x19, 9, 1, 0, 9, 0x42 };
    LONG Continue = (LONG)(RVA(Function) + CONTINUE_AT) - (LONG)(RVA(Catch) + 0x1C);
    PIMAGE Image = VirtualAlloc(NULL, sizeof(*Image), MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);

    if (!Image)
        return NULL;
    memcpy(Image->Function, Function, sizeof(Function));
    memcpy(Image->Catch, Catch, sizeof(Catch));
    Put(Image->Catch + 0x0B, Caught);
    memcpy(Image->Catch + 0x18, &Continue, sizeof(Continue));
    memcpy(Image->Destructor, Jump, sizeof(Jump));
    Put(Image->Destructor + 2, Destroy);
    memcpy(Image->Handler, Jump, sizeof(Jump));
    Put(Image->Handler + 2, Handler);

    Image->Table[0].BeginAddress = RVA(Function);
    Image->Table[0].EndAddress = RVA(Function) + sizeof(Function);
    Image->Table[0].UnwindData = RVA(FunctionUnwind);
    Image->Table[1].BeginAddress = RVA(Catch);
    Image->Table[1].EndAddress = RVA(Catch) + sizeof(Catch);
    Image->Table[1].UnwindData = RVA(CatchUnwind);
    memcpy(Image->FunctionUnwind.Header, FunctionUnwind, sizeof(FunctionUnwind));
    memcpy(Image->CatchUnwind.Header, CatchUnwind, sizeof(CatchUnwind));
    Image->FunctionUnwind.Handler = Image->CatchUnwind.Handler = RVA(Handler);
    Image->FunctionUnwind.Data = Image->CatchUnwind.Data = RVA(Descriptor);

    Image->Descriptor.Magic = CXX_MAGIC_FLAGS;
    Image->Descriptor.States = ARRAYSIZE(Image->UnwindMap);
    Image->Descriptor.UnwindMap = RVA(UnwindMap);
    Image->Descriptor.TryCount = 1;
    Image->Descriptor.TryMap = RVA(TryMap);
    Image->Descriptor.IpCount = ARRAYSIZE(Image->IpMap);
    Image->Descriptor.IpMap = RVA(IpMap);
    Image->Descriptor.UnwindHelp = UNWIND_HELP;
    Image->Descriptor.Flags = 1;
    /* Three states: 0 the try block, 1 the local object, 2 the catch block */
    Image->UnwindMap[0].Next = -1;
    Image->UnwindMap[1].Next = 0;
    Image->UnwindMap[1].Action = RVA(Destructor);
    Image->UnwindMap[2].Next = -1;
    Image->TryMap.High = 1;
    Image->TryMap.CatchHigh = 2;
    Image->TryMap.Count = 1;
    Image->TryMap.Catches = RVA(CatchMap);
    Image->CatchMap.Type = RVA(Type);
    Image->CatchMap.Object = CATCH_OBJECT;
    Image->CatchMap.Handler = RVA(Catch);
    Image->CatchMap.Frame = CATCH_FRAME;
    Image->IpMap[0].Address = RVA(Function);
    Image->IpMap[0].State = -1;
    Image->IpMap[1].Address = RVA(Function) + TRY_START;
    Image->IpMap[1].State = 1;
    Image->IpMap[2].Address = RVA(Function) + TRY_END;
    Image->IpMap[2].State = -1;
    Image->IpMap[3].Address = RVA(Catch);
    Image->IpMap[3].State = 2;

    strcpy(Image->Type.Name, ".H");
    Image->Throw.Types = RVA(Types);
    Image->Types.Count = 1;
    Image->Types.Type = RVA(Catchable);
    Image->Catchable.Properties = 1;
    Image->Catchable.Type = RVA(Type);
    Image->Catchable.Displacement[1] = -1;
    Image->Catchable.Size = sizeof(int);
    if (!RtlAddFunctionTable(Image->Table, ARRAYSIZE(Image->Table), (ULONG_PTR)Image))
    {
        VirtualFree(Image, 0, MEM_RELEASE);
        return NULL;
    }
    return Image;
}

static VOID
DeleteImage(PIMAGE Image)
{
    if (!Image)
        return;
    RtlDeleteFunctionTable(Image->Table);
    VirtualFree(Image, 0, MEM_RELEASE);
}

static VOID
Run(PCSTR Name, PVOID Callee, BOOL InDestructor, BOOL Again, const STEP *Expected, ULONG Count)
{
    ULONG i;
    int Result;

    StepCount = 0;
    ThrowInDestructor = InDestructor;
    ThrowAgain = Again;
    Put(Outer->Function + 0x0F, Callee);
    FlushInstructionCache(GetCurrentProcess(), Outer, sizeof(*Outer));
    Result = ((FUNCTION)(PVOID)Outer->Function)();
    Record(End);

    ok(Result == 1, "%s: the function returned %d\n", Name, Result);
    ok(StepCount == Count, "%s: %lu steps, expected %lu\n", Name, StepCount, Count);
    for (i = 0; i < min(StepCount, Count); i++)
    {
        ok(Steps[i].Place == Expected[i].Place, "%s: step %lu is at %d, expected %d\n", Name, i, Steps[i].Place, Expected[i].Place);
        ok(Steps[i].Count == Expected[i].Count, "%s: %d exceptions in step %lu, expected %d\n", Name, Steps[i].Count, i, Expected[i].Count);
    }
}
#endif

/* C++17 [except.throw]: an exception is uncaught until its handler becomes active, and again after it is rethrown */
START_TEST(UncaughtExceptions)
{
#ifdef _M_AMD64
    static const STEP Single[] = { { OuterDestructor, 1 }, { OuterCatch, 0 }, { End, 0 } };
    static const STEP Nested[] = { { OuterDestructor, 1 }, { InnerDestructor, 2 }, { InnerCatch, 1 }, { OuterDestructorEnd, 1 }, { OuterCatch, 0 }, { End, 0 } };
    static const STEP Rethrown[] = { { InnerDestructor, 1 }, { InnerCatch, 0 }, { OuterDestructor, 1 }, { OuterCatch, 0 }, { End, 0 } };
    HMODULE Module = GetModuleHandleW(L"ucrtbase.dll");

    UncaughtExceptions = (PVOID)GetProcAddress(Module, "__uncaught_exceptions");
    Handler = GetProcAddress(Module, "__CxxFrameHandler3");
    ok(UncaughtExceptions && Handler, "ucrtbase does not export the functions\n");
    if (!UncaughtExceptions || !Handler)
        return;
    ok(UncaughtExceptions() == 0, "%d exceptions at the start\n", UncaughtExceptions());

    Outer = CreateImage(DestroyOuter, CatchOuter);
    Inner = CreateImage(DestroyInner, CatchInner);
    ok(Outer && Inner, "The functions could not be made\n");
    if (Outer && Inner)
    {
        Put(Inner->Function + 0x0F, Throw);
        FlushInstructionCache(GetCurrentProcess(), Inner, sizeof(*Inner));
        Run("single", Throw, FALSE, FALSE, Single, ARRAYSIZE(Single));
        Run("nested", Throw, TRUE, FALSE, Nested, ARRAYSIZE(Nested));
        Run("rethrown", CallInner, FALSE, TRUE, Rethrown, ARRAYSIZE(Rethrown));
    }
    DeleteImage(Inner);
    DeleteImage(Outer);
#else
    skip("The tables are written for x64\n");
#endif
}
