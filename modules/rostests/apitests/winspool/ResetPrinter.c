/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for ResetPrinter, FlushPrinter, WaitForPrinterChange and small winspool helpers
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>

#define WIN32_NO_STATUS
#include <windef.h>
#include <winbase.h>
#include <wingdi.h>
#include <winspool.h>
#include <stdio.h>

#include "../../../../subsystems/win/win32k/printing/base/winspool/waitchange.h"

static BOOL GetDefaults(HANDLE Printer, DEVMODEW *Mode, SIZE_T Size)
{
    PRINTER_INFO_2W *Info;
    DWORD Needed = 0;
    BOOL Result = FALSE;

    GetPrinterW(Printer, 2, NULL, 0, &Needed);
    Info = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, Needed + sizeof(*Info));
    if (Info && GetPrinterW(Printer, 2, (BYTE *)Info, Needed, &Needed) && Info->pDevMode)
    {
        memcpy(Mode, Info->pDevMode, min(Size, Info->pDevMode->dmSize));
        Mode->dmDriverExtra = 0;
        Result = TRUE;
    }
    HeapFree(GetProcessHeap(), 0, Info);
    return Result;
}

static short JobCopies(HANDLE Printer, DWORD *JobId)
{
    WCHAR Name[] = L"LiberNT ResetPrinter test", Datatype[] = L"RAW";
    DOC_INFO_1W Doc = { Name, NULL, Datatype };
    JOB_INFO_2W *Info;
    DWORD Job, Needed = 0;
    short Copies = -1;

    Job = StartDocPrinterW(Printer, 1, (BYTE *)&Doc);
    ok(Job != 0, "StartDocPrinterW failed with error %lu\n", GetLastError());
    if (JobId)
        *JobId = Job;
    if (!Job)
        return Copies;

    GetJobW(Printer, Job, 2, NULL, 0, &Needed);
    Info = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, Needed + sizeof(*Info));
    ok(Info && GetJobW(Printer, Job, 2, (BYTE *)Info, Needed, &Needed), "GetJobW failed with error %lu\n", GetLastError());
    if (Info && Info->pDevMode)
        Copies = Info->pDevMode->dmCopies;
    HeapFree(GetProcessHeap(), 0, Info);

    ok(AbortPrinter(Printer), "AbortPrinter failed with error %lu\n", GetLastError());
    return Copies;
}

static void Test_Reset(HANDLE Printer)
{
    WCHAR Bad[] = L"NoSuchDatatype", Raw[] = L"RAW";
    CHAR RawA[] = "RAW";
    PRINTER_DEFAULTSW Defaults = { NULL, NULL, 0 };
    PRINTER_DEFAULTSA DefaultsA = { NULL, NULL, 0 };
    DEVMODEW Mode = { 0 };
    short Original;

    ok(ResetPrinterW(Printer, &Defaults), "Error %lu\n", GetLastError());

    SetLastError(0xdeadbeef);
    ok(!ResetPrinterW(NULL, &Defaults), "Succeeded without a handle\n");
    ok(GetLastError() == ERROR_INVALID_HANDLE, "Error %lu\n", GetLastError());

    Defaults.pDatatype = Bad;
    SetLastError(0xdeadbeef);
    ok(!ResetPrinterW(Printer, &Defaults), "Accepted an unknown datatype\n");
    ok(GetLastError() == ERROR_INVALID_DATATYPE, "Error %lu\n", GetLastError());

    Defaults.pDatatype = Raw;
    ok(ResetPrinterW(Printer, &Defaults), "Error %lu\n", GetLastError());
    Defaults.pDatatype = (WCHAR *)-1;
    ok(ResetPrinterW(Printer, &Defaults), "Error %lu\n", GetLastError());

    DefaultsA.pDatatype = RawA;
    ok(ResetPrinterA(Printer, &DefaultsA), "Error %lu\n", GetLastError());
    ok(DefaultsA.pDatatype == RawA, "The structure of the caller was changed\n");

    if (!GetDefaults(Printer, &Mode, sizeof(Mode)))
    {
        skip("The printer has no device mode\n");
        return;
    }

    Original = JobCopies(Printer, NULL);
    Mode.dmCopies = Original + 6;
    Mode.dmFields |= DM_COPIES;
    Defaults.pDatatype = NULL;
    Defaults.pDevMode = &Mode;
    ok(ResetPrinterW(Printer, &Defaults), "Error %lu\n", GetLastError());
    ok(JobCopies(Printer, NULL) == Original + 6, "New jobs do not use the new device mode\n");

    Defaults.pDevMode = (DEVMODEW *)-1;
    ok(ResetPrinterW(Printer, &Defaults), "Error %lu\n", GetLastError());
    ok(JobCopies(Printer, NULL) == Original, "New jobs do not use the default device mode again\n");
}

/* A clock of its own, and a handle that wakes the waiter up without telling a change */
static struct
{
    DWORD Now;
    DWORD Start;
    DWORD Step; /* how long each wait takes */
    DWORD ChangeAfter; /* the wake-up that tells a change, 0 = none */
    DWORD WaitResult;
    BOOL GetFails;
    DWORD Waits;
    DWORD Late; /* waits that began after the deadline or could end after it */
} Simulated;

static DWORD WINAPI SimulatedTickCount(void)
{
    return Simulated.Now;
}

static DWORD WINAPI SimulatedWait(HANDLE Change, DWORD Timeout)
{
    DWORD Elapsed = Simulated.Now - Simulated.Start;

    if (Elapsed >= WAIT_FOR_CHANGE_TIMEOUT || Timeout != WAIT_FOR_CHANGE_TIMEOUT - Elapsed)
        Simulated.Late++;
    /* Ends a loop that would not end by itself */
    if (++Simulated.Waits > 10000)
    {
        SetLastError(ERROR_TOO_MANY_SEMAPHORES);
        return WAIT_FAILED;
    }
    if (Simulated.WaitResult == WAIT_FAILED)
        SetLastError(ERROR_INVALID_HANDLE);
    if (Simulated.WaitResult == WAIT_TIMEOUT)
        Simulated.Now += Timeout;
    else
        Simulated.Now += Simulated.Step;
    return Simulated.WaitResult;
}

static BOOL WINAPI SimulatedGetChange(HANDLE Change, DWORD *Flags, void *Options, void **Info)
{
    *Flags = Simulated.Waits == Simulated.ChangeAfter ? PRINTER_CHANGE_ADD_JOB : 0;
    SetLastError(ERROR_ACCESS_DENIED);
    return !Simulated.GetFails;
}

static void Test_Deadline(void)
{
    static const CHANGE_WAIT_ROUTINES Routines = { SimulatedTickCount, SimulatedWait, SimulatedGetChange };
    static const struct
    {
        DWORD Step, ChangeAfter, WaitResult;
        BOOL GetFails;
        DWORD Error, Change, Waits;
    } Tests[] =
    {
        /* Empty wake-ups end at the deadline, also when they step over it */
        { 1000, 0, WAIT_OBJECT_0, FALSE, ERROR_SUCCESS, PRINTER_CHANGE_TIMEOUT, 600 },
        { 7000, 0, WAIT_OBJECT_0, FALSE, ERROR_SUCCESS, PRINTER_CHANGE_TIMEOUT, 86 },
        { WAIT_FOR_CHANGE_TIMEOUT, 0, WAIT_OBJECT_0, FALSE, ERROR_SUCCESS, PRINTER_CHANGE_TIMEOUT, 1 },
        { 1000, 0, WAIT_TIMEOUT, FALSE, ERROR_SUCCESS, PRINTER_CHANGE_TIMEOUT, 1 },
        { 1000, 1, WAIT_OBJECT_0, FALSE, ERROR_SUCCESS, PRINTER_CHANGE_ADD_JOB, 1 },
        { 1000, 600, WAIT_OBJECT_0, FALSE, ERROR_SUCCESS, PRINTER_CHANGE_ADD_JOB, 600 },
        { 1000, 601, WAIT_OBJECT_0, FALSE, ERROR_SUCCESS, PRINTER_CHANGE_TIMEOUT, 600 },
        { 1000, 0, WAIT_FAILED, FALSE, ERROR_INVALID_HANDLE, 0, 1 },
        { 1000, 1, WAIT_OBJECT_0, TRUE, ERROR_ACCESS_DENIED, 0, 1 },
    };
    DWORD Start, Error, Change, i;

    for (i = 0; i < 2 * _countof(Tests); i++)
    {
        /* The tick count starts again at zero after 49.7 days */
        Start = i < _countof(Tests) ? 5000 : 0 - 2500;
        ZeroMemory(&Simulated, sizeof(Simulated));
        Simulated.Now = Simulated.Start = Start;
        Simulated.Step = Tests[i % _countof(Tests)].Step;
        Simulated.ChangeAfter = Tests[i % _countof(Tests)].ChangeAfter;
        Simulated.WaitResult = Tests[i % _countof(Tests)].WaitResult;
        Simulated.GetFails = Tests[i % _countof(Tests)].GetFails;

        Change = 0xdeadbeef;
        Error = WaitForChangeOrTimeout(&Routines, NULL, &Change);
        ok(Error == Tests[i % _countof(Tests)].Error, "%lu: error %lu\n", i, Error);
        ok(Change == Tests[i % _countof(Tests)].Change, "%lu: change %lx\n", i, Change);
        ok(Simulated.Waits == Tests[i % _countof(Tests)].Waits, "%lu: %lu waits\n", i, Simulated.Waits);
        ok(!Simulated.Late, "%lu: %lu waits went over the deadline\n", i, Simulated.Late);
    }
}

#define WAITER_ARGUMENT "wait"
#define WAITER_PRINTER L"LIBERNT_WAIT_PRINTER"
#define WAITER_NO_PRINTER 1
#define WAITER_NO_EVENT 2
#define WAITER_KILLED 3

/* The child process. The event tells that the wait is about to begin. */
static void RunWaiter(HANDLE Ready)
{
    WCHAR Name[256];
    HANDLE Printer;
    DWORD Length;

    Length = GetEnvironmentVariableW(WAITER_PRINTER, Name, _countof(Name));
    if (!Length || Length >= _countof(Name) || !OpenPrinterW(Name, &Printer, NULL))
        ExitProcess(WAITER_NO_PRINTER);
    if (!SetEvent(Ready))
        ExitProcess(WAITER_NO_EVENT);
    Length = WaitForPrinterChange(Printer, PRINTER_CHANGE_ADD_JOB);
    ClosePrinter(Printer);
    ExitProcess(Length);
}

static BOOL StartWaiter(WCHAR *Name, HANDLE *Ready, HANDLE *Process)
{
    SECURITY_ATTRIBUTES Inherit = { sizeof(Inherit), NULL, TRUE };
    PROCESS_INFORMATION Information;
    STARTUPINFOA Startup = { sizeof(Startup) };
    CHAR Path[MAX_PATH], Command[MAX_PATH + 64];
    DWORD Length;
    BOOL Ret;

    Length = GetModuleFileNameA(NULL, Path, _countof(Path));
    ok(Length && Length < _countof(Path), "GetModuleFileNameA returned %lu\n", Length);
    if (!Length || Length >= _countof(Path))
        return FALSE;
    *Ready = CreateEventW(&Inherit, TRUE, FALSE, NULL);
    ok(*Ready != NULL, "CreateEventW failed with error %lu\n", GetLastError());
    if (!*Ready)
        return FALSE;

    sprintf(Command, "\"%s\" ResetPrinter " WAITER_ARGUMENT " %Iu", Path, (ULONG_PTR)*Ready);
    Ret = SetEnvironmentVariableW(WAITER_PRINTER, Name) &&
          CreateProcessA(NULL, Command, NULL, NULL, TRUE, 0, NULL, NULL, &Startup, &Information);
    ok(Ret, "The waiting process was not started, error %lu\n", GetLastError());
    SetEnvironmentVariableW(WAITER_PRINTER, NULL);
    if (!Ret)
    {
        CloseHandle(*Ready);
        return FALSE;
    }
    CloseHandle(Information.hThread);
    *Process = Information.hProcess;
    return TRUE;
}

/* What the notifications since the start of the watcher say about who printed */
typedef enum _JOB_EVIDENCE
{
    WatcherFailed,
    NoJobSeen,
    OwnJobSeen,
    OtherJobSeen
} JOB_EVIDENCE;

/* Reads the added jobs until one of the test itself, one of another program or the end of the time */
static JOB_EVIDENCE FindAddedJob(HANDLE Change, const DWORD *Own, DWORD Count, DWORD Timeout)
{
    PRINTER_NOTIFY_INFO *Info;
    DWORD Start = GetTickCount(), Elapsed, Wait, Flags, i, j;
    JOB_EVIDENCE Evidence = NoJobSeen;

    while (Evidence == NoJobSeen && (Elapsed = GetTickCount() - Start) < Timeout)
    {
        Wait = WaitForSingleObject(Change, Timeout - Elapsed);
        if (Wait == WAIT_TIMEOUT)
            break;
        ok(Wait == WAIT_OBJECT_0, "The watcher failed: wait %lu, error %lu\n", Wait, GetLastError());
        if (Wait != WAIT_OBJECT_0)
            return WatcherFailed;

        Info = NULL;
        if (!FindNextPrinterChangeNotification(Change, &Flags, NULL, (void **)&Info))
        {
            ok(FALSE, "The watcher failed: error %lu\n", GetLastError());
            return WatcherFailed;
        }
        if (!Info)
            continue;
        if (Info->Flags & PRINTER_NOTIFY_INFO_DISCARDED)
        {
            ok(FALSE, "The watcher lost notifications\n");
            FreePrinterNotifyInfo(Info);
            return WatcherFailed;
        }
        for (i = 0; i < Info->Count; i++)
        {
            if (Info->aData[i].Type != JOB_NOTIFY_TYPE)
                continue;
            for (j = 0; j < Count && Own[j] != Info->aData[i].Id; j++)
                ;
            if (j == Count)
                Evidence = OtherJobSeen;
            else if (Evidence == NoJobSeen)
                Evidence = OwnJobSeen;
        }
        FreePrinterNotifyInfo(Info);
    }
    return Evidence;
}

#define MAX_TRIES 10

static void Test_Wait(HANDLE Printer, WCHAR *Name)
{
    WORD Fields[] = { JOB_NOTIFY_FIELD_DOCUMENT };
    PRINTER_NOTIFY_OPTIONS_TYPE Type = { JOB_NOTIFY_TYPE, 0, 0, 0, _countof(Fields), Fields };
    PRINTER_NOTIFY_OPTIONS Options = { 2, 0, 1, &Type };
    HANDLE Watcher, Change, Handles[2];
    DWORD Jobs[MAX_TRIES] = { 0 }, Result, Tries = 0, Wait;
    JOB_EVIDENCE Evidence;
    BOOL Done;

    SetLastError(0xdeadbeef);
    ok(WaitForPrinterChange(NULL, PRINTER_CHANGE_ADD_JOB) == 0, "Succeeded without a handle\n");
    ok(GetLastError() == ERROR_INVALID_HANDLE, "Error %lu\n", GetLastError());

    /* Other programs can print too. This handle tells whose jobs were added since before the wait. */
    if (!OpenPrinterW(Name, &Watcher, NULL))
    {
        ok(FALSE, "OpenPrinterW failed with error %lu\n", GetLastError());
        return;
    }
    Change = FindFirstPrinterChangeNotification(Watcher, PRINTER_CHANGE_ADD_JOB, 0, &Options);
    ok(Change != INVALID_HANDLE_VALUE, "FindFirstPrinterChangeNotification failed with error %lu\n", GetLastError());
    if (Change == INVALID_HANDLE_VALUE)
    {
        ClosePrinter(Watcher);
        return;
    }

    /* The wait cannot be cancelled, a process can be ended */
    if (!StartWaiter(Name, &Handles[0], &Handles[1]))
        goto Cleanup;
    Wait = WaitForMultipleObjects(2, Handles, FALSE, 30000);
    ok(Wait == WAIT_OBJECT_0, "The waiting process is not ready: %lu\n", Wait);
    if (Wait != WAIT_OBJECT_0)
        goto EndWaiter;

    Done = WaitForSingleObject(Handles[1], 300) == WAIT_OBJECT_0;
    while (!Done && Tries < MAX_TRIES)
    {
        JobCopies(Printer, &Jobs[Tries]);
        if (!Jobs[Tries])
            goto EndWaiter;
        Tries++;
        Done = WaitForSingleObject(Handles[1], 500) == WAIT_OBJECT_0;
    }

    Evidence = FindAddedJob(Change, Jobs, Tries, 5000);
    if (Evidence == OtherJobSeen)
    {
        skip("Another program printed during the test\n");
    }
    else if (Evidence != WatcherFailed)
    {
        ok(Tries != 0, "Returned without a change\n");
        ok(Evidence == OwnJobSeen, "The watcher did not see the job of this test\n");
        ok(Done, "The new job was not reported\n");
        Result = 0;
        ok(!Done || (GetExitCodeProcess(Handles[1], &Result) && Result == PRINTER_CHANGE_ADD_JOB), "Change %lx\n", Result);
    }

EndWaiter:
    if (WaitForSingleObject(Handles[1], 0) != WAIT_OBJECT_0)
    {
        TerminateProcess(Handles[1], WAITER_KILLED);
        ok(WaitForSingleObject(Handles[1], 30000) == WAIT_OBJECT_0, "The waiting process did not end\n");
    }
    CloseHandle(Handles[1]);
    CloseHandle(Handles[0]);
Cleanup:
    FindClosePrinterChangeNotification(Change);
    ClosePrinter(Watcher);
}

static void Test_Datatypes(void)
{
    CHAR Processor[] = "winprint";
    DATATYPES_INFO_1A *Info;
    DWORD Needed = 0, Count = 0, i;
    BOOL Raw = FALSE;

    SetLastError(0xdeadbeef);
    ok(!EnumPrintProcessorDatatypesA(NULL, Processor, 1, NULL, 0, &Needed, &Count), "Succeeded without a buffer\n");
    ok(GetLastError() == ERROR_INSUFFICIENT_BUFFER, "Error %lu\n", GetLastError());

    Info = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, Needed + 1);
    if (!Info)
        return;
    ok(EnumPrintProcessorDatatypesA(NULL, Processor, 1, (BYTE *)Info, Needed, &Needed, &Count), "Error %lu\n", GetLastError());
    for (i = 0; i < Count; i++)
        Raw |= !strcmp(Info[i].pName, "RAW");
    ok(Raw, "RAW is missing in %lu datatypes\n", Count);
    HeapFree(GetProcessHeap(), 0, Info);
}

START_TEST(ResetPrinter)
{
    BOOL (WINAPI *pGetPrintExecutionData)(PRINT_EXECUTION_DATA *);
    PRINT_EXECUTION_DATA Data = { PRINT_EXECUTION_CONTEXT_WOW64, 1234 };
    WCHAR Name[256];
    DWORD Size = _countof(Name), Written = 0;
    HANDLE Printer;
    char **Arguments;
    int Count;

    Count = winetest_get_mainargs(&Arguments);
    if (Count >= 4 && !strcmp(Arguments[2], WAITER_ARGUMENT))
        RunWaiter((HANDLE)(ULONG_PTR)_strtoui64(Arguments[3], NULL, 10));

    pGetPrintExecutionData = (void *)GetProcAddress(GetModuleHandleW(L"winspool.drv"), "GetPrintExecutionData");
    ok(pGetPrintExecutionData != NULL, "GetPrintExecutionData is missing\n");
    if (pGetPrintExecutionData)
    {
        ok(pGetPrintExecutionData(&Data), "Error %lu\n", GetLastError());
        ok(Data.context == PRINT_EXECUTION_CONTEXT_APPLICATION, "Context %d\n", Data.context);
        ok(Data.clientAppPID == 0, "Process %lu\n", Data.clientAppPID);
        ok(!pGetPrintExecutionData(NULL), "Accepted a NULL pointer\n");
    }

    Test_Datatypes();
    Test_Deadline();

    SetLastError(0xdeadbeef);
    ok(!FlushPrinter(NULL, NULL, 0, &Written, 0), "Succeeded without a handle\n");
    ok(GetLastError() == ERROR_INVALID_HANDLE, "Error %lu\n", GetLastError());

    if (!GetDefaultPrinterW(Name, &Size) || !OpenPrinterW(Name, &Printer, NULL))
    {
        skip("No printer, error %lu\n", GetLastError());
        return;
    }

    Test_Reset(Printer);
    Test_Wait(Printer, Name);
    ClosePrinter(Printer);
}
