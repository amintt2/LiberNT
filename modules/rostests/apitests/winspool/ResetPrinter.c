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

static DWORD CALLBACK WaitThread(void *Printer)
{
    return WaitForPrinterChange(Printer, PRINTER_CHANGE_ADD_JOB);
}

#define MAX_TRIES 10

/* Whether the notification contains a job that this test did not add. Without the list of jobs nobody knows. */
static BOOL SawOtherJob(HANDLE Change, const DWORD *Own, DWORD Count)
{
    PRINTER_NOTIFY_INFO *Info = NULL;
    BOOL Other = FALSE;
    DWORD Flags, i, j;

    if (WaitForSingleObject(Change, 5000) != WAIT_OBJECT_0)
        return FALSE;
    if (!FindNextPrinterChangeNotification(Change, &Flags, NULL, (void **)&Info) || !Info)
        return TRUE;

    if (Info->Flags & PRINTER_NOTIFY_INFO_DISCARDED)
        Other = TRUE;
    for (i = 0; i < Info->Count; i++)
    {
        for (j = 0; j < Count && Own[j] != Info->aData[i].Id; j++)
            ;
        if (Info->aData[i].Type == JOB_NOTIFY_TYPE && j == Count)
            Other = TRUE;
    }
    FreePrinterNotifyInfo(Info);
    return Other;
}

/* Returns FALSE if a thread still uses the handle */
static BOOL Test_Wait(HANDLE Printer, WCHAR *Name)
{
    WORD Fields[] = { JOB_NOTIFY_FIELD_DOCUMENT };
    PRINTER_NOTIFY_OPTIONS_TYPE Type = { JOB_NOTIFY_TYPE, 0, 0, 0, _countof(Fields), Fields };
    PRINTER_NOTIFY_OPTIONS Options = { 2, 0, 1, &Type };
    HANDLE Thread, Watcher, Change;
    DWORD Jobs[MAX_TRIES] = { 0 }, Result = 0, Tries = 0;
    BOOL Early, Done;

    SetLastError(0xdeadbeef);
    ok(WaitForPrinterChange(NULL, PRINTER_CHANGE_ADD_JOB) == 0, "Succeeded without a handle\n");
    ok(GetLastError() == ERROR_INVALID_HANDLE, "Error %lu\n", GetLastError());

    /* Other programs can print too. This handle tells whose jobs were added since before the wait. */
    if (!OpenPrinterW(Name, &Watcher, NULL))
    {
        ok(FALSE, "OpenPrinterW failed with error %lu\n", GetLastError());
        return TRUE;
    }
    Change = FindFirstPrinterChangeNotification(Watcher, PRINTER_CHANGE_ADD_JOB, 0, &Options);
    ok(Change != INVALID_HANDLE_VALUE, "FindFirstPrinterChangeNotification failed with error %lu\n", GetLastError());
    if (Change == INVALID_HANDLE_VALUE)
    {
        ClosePrinter(Watcher);
        return TRUE;
    }

    Thread = CreateThread(NULL, 0, WaitThread, Printer, 0, NULL);
    ok(Thread != NULL, "CreateThread failed with error %lu\n", GetLastError());
    if (!Thread)
    {
        FindClosePrinterChangeNotification(Change);
        ClosePrinter(Watcher);
        return TRUE;
    }

    Early = Done = WaitForSingleObject(Thread, 300) == WAIT_OBJECT_0;
    while (!Done && Tries < MAX_TRIES)
    {
        JobCopies(Printer, &Jobs[Tries++]);
        Done = WaitForSingleObject(Thread, 500) == WAIT_OBJECT_0;
    }

    if (Done && SawOtherJob(Change, Jobs, Tries))
    {
        skip("Another program printed during the test\n");
    }
    else
    {
        ok(!Early, "Returned without a change\n");
        ok(Done, "The new job was not reported\n");
        if (Done)
        {
            GetExitCodeThread(Thread, &Result);
            ok(Result == PRINTER_CHANGE_ADD_JOB, "Change %lx\n", Result);
        }
    }

    /* The function gives up after ten minutes */
    if (!Done)
    {
        Done = WaitForSingleObject(Thread, 11 * 60 * 1000) == WAIT_OBJECT_0;
        ok(Done, "The wait has no end\n");
    }

    CloseHandle(Thread);
    FindClosePrinterChangeNotification(Change);
    ClosePrinter(Watcher);
    return Done;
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

    SetLastError(0xdeadbeef);
    ok(!FlushPrinter(NULL, NULL, 0, &Written, 0), "Succeeded without a handle\n");
    ok(GetLastError() == ERROR_INVALID_HANDLE, "Error %lu\n", GetLastError());

    if (!GetDefaultPrinterW(Name, &Size) || !OpenPrinterW(Name, &Printer, NULL))
    {
        skip("No printer, error %lu\n", GetLastError());
        return;
    }

    Test_Reset(Printer);
    if (Test_Wait(Printer, Name))
        ClosePrinter(Printer);
}
