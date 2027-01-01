/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Check that a thread and a fiber release their activation context stack
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include <leakcheck.h>

static DWORD WINAPI ThreadProc(PVOID Parameter)
{
    return 0;
}

static DWORD WINAPI FiberThreadProc(PVOID Parameter)
{
    return ConvertThreadToFiber(NULL) ? 0 : GetLastError();
}

/* The threads report through their exit code, because ok() keeps a block for each thread that calls it */
static void RunThread(void *Context)
{
    HANDLE Thread = CreateThread(NULL, 0, Context, NULL, 0, NULL);
    DWORD ExitCode;

    ok(Thread != NULL, "error %lu\n", GetLastError());
    if (Thread)
    {
        WaitForSingleObject(Thread, INFINITE);
        ok(GetExitCodeThread(Thread, &ExitCode) && ExitCode == 0, "exit code %lu\n", ExitCode);
        CloseHandle(Thread);
    }
}

static VOID WINAPI FiberProc(PVOID Parameter)
{
}

static void MakeFiber(void *Context)
{
    PVOID Fiber = CreateFiber(0, FiberProc, NULL);

    ok(Fiber != NULL, "error %lu\n", GetLastError());
    if (Fiber)
        DeleteFiber(Fiber);
}

static DWORD WINAPI FreeStackProc(PVOID Parameter)
{
    HANDLE Context = INVALID_HANDLE_VALUE;
    ULONG_PTR Cookie = 0;

    RtlFreeThreadActivationContextStack();
    if (!GetCurrentActCtx(&Context) || Context)
        return 1;
    if (!ActivateActCtx(NULL, &Cookie))
        return 2;
    if (!DeactivateActCtx(0, Cookie))
        return 3;
    RtlFreeThreadActivationContextStack();
    RtlFreeThreadActivationContextStack();
    return 0;
}

static BOOL FillHeap(HANDLE Heap)
{
    SIZE_T Size;

    for (Size = 0x1000; Size; Size /= 2)
    {
        while (HeapAlloc(Heap, 0, Size));
    }
    return HeapAlloc(Heap, 0, 1) == NULL;
}

/* The process heap is full while the thread needs a new stack. No ok() here, because it would need the heap. */
static DWORD WINAPI NoMemoryProc(PVOID Parameter)
{
    RTL_CALLER_ALLOCATED_ACTIVATION_CONTEXT_STACK_FRAME_EXTENDED Outer = { sizeof(Outer), 1 }, Inner = { sizeof(Inner), 1 };
    PPEB Peb = NtCurrentPeb();
    HANDLE Heap = Peb->ProcessHeap, Context = INVALID_HANDLE_VALUE;
    PVOID OuterStack, InnerStack;

    RtlFreeThreadActivationContextStack();
    Peb->ProcessHeap = Parameter;
    RtlActivateActivationContextUnsafeFast(&Outer, NULL);
    OuterStack = NtCurrentTeb()->ActivationContextStackPointer;
    Peb->ProcessHeap = Heap;
    if (OuterStack)
        return 1;

    /* The inner activation has memory again, and the outer deactivation must leave it alone */
    RtlActivateActivationContextUnsafeFast(&Inner, NULL);
    InnerStack = NtCurrentTeb()->ActivationContextStackPointer;
    if (!InnerStack || NtCurrentTeb()->ActivationContextStackPointer->ActiveFrame != &Inner.Frame)
        return 2;
    RtlDeactivateActivationContextUnsafeFast(&Outer);
    if (NtCurrentTeb()->ActivationContextStackPointer->ActiveFrame != &Inner.Frame)
        return 3;
    RtlDeactivateActivationContextUnsafeFast(&Inner);
    if (NtCurrentTeb()->ActivationContextStackPointer->ActiveFrame)
        return 4;

    /* The stack is freed between an activation and its end */
    RtlActivateActivationContextUnsafeFast(&Outer, NULL);
    RtlFreeThreadActivationContextStack();
    RtlDeactivateActivationContextUnsafeFast(&Outer);
    if (!GetCurrentActCtx(&Context) || Context)
        return 5;
    return 0;
}

static void TestNoMemory(void)
{
    HANDLE Heap = HeapCreate(0, 0, 0x10000);
    HANDLE Thread;
    DWORD ExitCode = ~0u;

    ok(Heap != NULL, "error %lu\n", GetLastError());
    if (!Heap)
        return;
    ok(FillHeap(Heap), "the heap still has memory\n");
    Thread = CreateThread(NULL, 0, NoMemoryProc, Heap, 0, NULL);
    ok(Thread != NULL, "error %lu\n", GetLastError());
    if (Thread)
    {
        WaitForSingleObject(Thread, INFINITE);
        ok(GetExitCodeThread(Thread, &ExitCode) && ExitCode == 0, "exit code 0x%lx\n", ExitCode);
        CloseHandle(Thread);
    }
    HeapDestroy(Heap);
}

START_TEST(ThreadExitLeak)
{
    TestNoMemory();
    ok_no_leak(RunThread, ThreadProc);
    ok_no_leak(RunThread, FiberThreadProc);
    ok_no_leak(RunThread, FreeStackProc);
    ok_no_leak(MakeFiber, NULL);
}
