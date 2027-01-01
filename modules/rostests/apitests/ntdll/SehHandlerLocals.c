/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Test that exception handlers see the locals of their function
 * COPYRIGHT:   Copyright 2026 Ahmed ARIF <arif.ing@outlook.com>
 */

#include "precomp.h"

#include <pseh/pseh2.h>

typedef struct _SEH_LOCALS
{
    ULONG_PTR First;
    ULONG_PTR Second;
    ULONG_PTR Third;
    ULONG HandlerRuns;
    ULONG Cleanups;
} SEH_LOCALS, *PSEH_LOCALS;

static
DECLSPEC_NOINLINE
VOID
FaultAt(
    _In_ volatile ULONG *Address)
{
    *Address = 0;
}

static
DECLSPEC_NOINLINE
NTSTATUS
ReturnFromHandler(
    _Inout_ PSEH_LOCALS Locals,
    _In_ volatile ULONG *Address)
{
    Locals->First = 1;
    Locals->Second = Locals->First + 1;
    Locals->Third = Locals->Second + 1;

    _SEH2_TRY
    {
        FaultAt(Address);
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        Locals->HandlerRuns++;
        _SEH2_YIELD(return _SEH2_GetExceptionCode());
    }
    _SEH2_END;

    Locals->Third = 0;
    return STATUS_SUCCESS;
}

static
DECLSPEC_NOINLINE
NTSTATUS
LeaveHandlerThroughGoto(
    _Inout_ PSEH_LOCALS Locals,
    _In_ volatile ULONG *Address)
{
    PSEH_LOCALS Current = Locals;
    PULONG Cleanups = &Locals->Cleanups;
    NTSTATUS Status = STATUS_SUCCESS;

    Current->First = 4;
    Current->Second = Current->First + 1;

    _SEH2_TRY
    {
        FaultAt(Address);
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        Status = _SEH2_GetExceptionCode();
        goto Exit;
    }
    _SEH2_END;

    Current->Third = 0;

Exit:
    Current->Third = Current->Second + 1;
    Current->HandlerRuns++;
    (*Cleanups)++;
    return Status;
}

static
DECLSPEC_NOINLINE
NTSTATUS
CallAddress(
    _In_ VOID (* volatile *Function)(VOID),
    _Inout_ volatile ULONG *Returned)
{
    volatile NTSTATUS Status = STATUS_SUCCESS;

    _SEH2_TRY
    {
        (*Function)();
        (*Returned)++;
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        Status = _SEH2_GetExceptionCode();
    }
    _SEH2_END;

    return Status;
}

static
LONG
CallNullInFilter(
    _In_ VOID (* volatile *Function)(VOID),
    _Inout_ volatile ULONG *Returned,
    _Out_ NTSTATUS *InnerStatus)
{
    *InnerStatus = CallAddress(Function, Returned);
    return EXCEPTION_EXECUTE_HANDLER;
}

/* A called null pointer has no code and no unwind data, its caller is found through the return address */
static
VOID
TestNullCall(VOID)
{
    VOID (* volatile Function)(VOID) = NULL;
    volatile ULONG Returned = 0, Finally = 0;
    volatile NTSTATUS Status = STATUS_SUCCESS;
    NTSTATUS InnerStatus = STATUS_SUCCESS;

    ok_hex(CallAddress(&Function, &Returned), STATUS_ACCESS_VIOLATION);

    _SEH2_TRY
    {
        _SEH2_TRY
        {
            Function();
            Returned++;
        }
        _SEH2_FINALLY
        {
            Finally++;
        }
        _SEH2_END;
    }
    _SEH2_EXCEPT(CallNullInFilter(&Function, &Returned, &InnerStatus))
    {
        Status = _SEH2_GetExceptionCode();
    }
    _SEH2_END;

    ok_hex(Status, STATUS_ACCESS_VIOLATION);
    ok_hex(InnerStatus, STATUS_ACCESS_VIOLATION);
    ok_int(Finally, 1);
    ok_int(Returned, 0);
}

typedef struct _NESTED_FAULT
{
    VOID (* volatile First)(VOID);
    VOID (* volatile Second)(VOID);
    volatile ULONG FilterRuns;
    volatile ULONG InnerRuns;
    volatile ULONG OuterRuns;
    volatile ULONG FilterFinally;
    volatile ULONG Finally;
    volatile ULONG Returned;
    NTSTATUS OuterStatus;
} NESTED_FAULT, *PNESTED_FAULT;

static
DECLSPEC_NOINLINE
VOID
WriteToNull(VOID)
{
    FaultAt(NULL);
}

/* Faults in its first run without a handler of its own, and declines the exception of that fault */
static
DECLSPEC_NOINLINE
LONG
FaultInFilter(
    _Inout_ PNESTED_FAULT Test)
{
    if (Test->FilterRuns++ != 0)
        return EXCEPTION_CONTINUE_SEARCH;

    _SEH2_TRY
    {
        Test->Second();
        Test->Returned++;
    }
    _SEH2_FINALLY
    {
        Test->FilterFinally++;
    }
    _SEH2_END;

    return EXCEPTION_EXECUTE_HANDLER;
}

static
DECLSPEC_NOINLINE
VOID
RunFaultingFilter(
    _Inout_ PNESTED_FAULT Test)
{
    _SEH2_TRY
    {
        _SEH2_TRY
        {
            Test->First();
            Test->Returned++;
        }
        _SEH2_FINALLY
        {
            Test->Finally++;
        }
        _SEH2_END;
    }
    _SEH2_EXCEPT(FaultInFilter(Test))
    {
        Test->InnerRuns++;
    }
    _SEH2_END;

    Test->Returned++;
}

/*
 * The only handler that takes the second exception is below the dispatcher of
 * the first one, so both the search and the unwind have to cross that dispatcher.
 */
static
VOID
TestFaultInFilter(
    _In_opt_ VOID (*First)(VOID),
    _In_opt_ VOID (*Second)(VOID))
{
    NESTED_FAULT Test;

    RtlZeroMemory(&Test, sizeof(Test));
    Test.First = First;
    Test.Second = Second;

    _SEH2_TRY
    {
        RunFaultingFilter(&Test);
        Test.Returned++;
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        Test.OuterRuns++;
        Test.OuterStatus = _SEH2_GetExceptionCode();
    }
    _SEH2_END;

    ok_hex(Test.OuterStatus, STATUS_ACCESS_VIOLATION);
    ok_int(Test.OuterRuns, 1);
    ok_int(Test.InnerRuns, 0);
    ok_int(Test.FilterRuns, 2);
    ok_int(Test.FilterFinally, 1);
    ok_int(Test.Finally, 1);
    ok_int(Test.Returned, 0);
}

START_TEST(SehHandlerLocals)
{
    SEH_LOCALS Locals;
    NTSTATUS Status;

    RtlZeroMemory(&Locals, sizeof(Locals));
    Status = ReturnFromHandler(&Locals, NULL);
    ok_hex(Status, STATUS_ACCESS_VIOLATION);
    ok_size_t(Locals.First, 1);
    ok_size_t(Locals.Second, 2);
    ok_size_t(Locals.Third, 3);
    ok_int(Locals.HandlerRuns, 1);

    RtlZeroMemory(&Locals, sizeof(Locals));
    Status = LeaveHandlerThroughGoto(&Locals, NULL);
    ok_hex(Status, STATUS_ACCESS_VIOLATION);
    ok_size_t(Locals.First, 4);
    ok_size_t(Locals.Second, 5);
    ok_size_t(Locals.Third, 6);
    ok_int(Locals.HandlerRuns, 1);
    ok_int(Locals.Cleanups, 1);

    TestNullCall();
    TestFaultInFilter(WriteToNull, WriteToNull);
    TestFaultInFilter(WriteToNull, NULL);
    TestFaultInFilter(NULL, WriteToNull);
    TestFaultInFilter(NULL, NULL);
}
