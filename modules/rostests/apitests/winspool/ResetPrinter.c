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

static short JobCopies(HANDLE Printer)
{
    WCHAR Name[] = L"LiberNT ResetPrinter test", Datatype[] = L"RAW";
    DOC_INFO_1W Doc = { Name, NULL, Datatype };
    JOB_INFO_2W *Info;
    DWORD Job, Needed = 0;
    short Copies = -1;

    Job = StartDocPrinterW(Printer, 1, (BYTE *)&Doc);
    ok(Job != 0, "StartDocPrinterW failed with error %lu\n", GetLastError());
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

    Original = JobCopies(Printer);
    Mode.dmCopies = Original + 6;
    Mode.dmFields |= DM_COPIES;
    Defaults.pDatatype = NULL;
    Defaults.pDevMode = &Mode;
    ok(ResetPrinterW(Printer, &Defaults), "Error %lu\n", GetLastError());
    ok(JobCopies(Printer) == Original + 6, "New jobs do not use the new device mode\n");

    Defaults.pDevMode = (DEVMODEW *)-1;
    ok(ResetPrinterW(Printer, &Defaults), "Error %lu\n", GetLastError());
    ok(JobCopies(Printer) == Original, "New jobs do not use the default device mode again\n");
}

static DWORD CALLBACK WaitThread(void *Printer)
{
    return WaitForPrinterChange(Printer, PRINTER_CHANGE_ADD_JOB);
}

static void Test_Wait(HANDLE Printer)
{
    HANDLE Thread;
    DWORD Change = 0, Tries;

    SetLastError(0xdeadbeef);
    ok(WaitForPrinterChange(NULL, PRINTER_CHANGE_ADD_JOB) == 0, "Succeeded without a handle\n");
    ok(GetLastError() == ERROR_INVALID_HANDLE, "Error %lu\n", GetLastError());

    Thread = CreateThread(NULL, 0, WaitThread, Printer, 0, NULL);
    if (!Thread)
        return;

    ok(WaitForSingleObject(Thread, 300) == WAIT_TIMEOUT, "Returned without a change\n");
    for (Tries = 0; Tries < 10; Tries++)
    {
        JobCopies(Printer);
        if (WaitForSingleObject(Thread, 500) == WAIT_OBJECT_0)
            break;
    }
    ok(Tries < 10, "The new job was not reported\n");
    if (Tries < 10)
    {
        GetExitCodeThread(Thread, &Change);
        ok(Change & PRINTER_CHANGE_ADD_JOB, "Change %lx\n", Change);
    }
    CloseHandle(Thread);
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
    Test_Wait(Printer);
    ClosePrinter(Printer);
}
