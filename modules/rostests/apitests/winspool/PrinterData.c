/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for enumerating and deleting printer configuration data
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>

#define WIN32_NO_STATUS
#include <windef.h>
#include <winbase.h>
#include <winnls.h>
#include <wingdi.h>
#include <winreg.h>
#include <winspool.h>

/* Names of this run only, made by MakeNames */
static WCHAR TestKey[64], TestSubKey[80], MissingKey[80], TestValue[64];
static CHAR TestKeyA[64];
static const DWORD Number = 0x12345678;

/* The printer belongs to the machine, so the test only touches names that nobody has used on it */
static BOOL MakeNames(HANDLE Printer)
{
    LARGE_INTEGER Counter;
    DWORD Size = 0, Type, Error;

    QueryPerformanceCounter(&Counter);
    _snwprintf(TestKey, _countof(TestKey) - 1, L"LiberNTTest-%08lx-%08lx%08lx",
               GetCurrentProcessId(), (DWORD)Counter.HighPart, Counter.LowPart);
    _snwprintf(TestSubKey, _countof(TestSubKey) - 1, L"%ls\\Inner", TestKey);
    _snwprintf(MissingKey, _countof(MissingKey) - 1, L"%lsMissing", TestKey);
    _snwprintf(TestValue, _countof(TestValue) - 1, L"%lsValue", TestKey);
    WideCharToMultiByte(CP_ACP, 0, TestKey, -1, TestKeyA, sizeof(TestKeyA), NULL, NULL);

    Error = EnumPrinterKeyW(Printer, TestKey, NULL, 0, &Size);
    ok(Error == ERROR_FILE_NOT_FOUND, "The key %S is not free, error %lu\n", TestKey, Error);
    if (Error != ERROR_FILE_NOT_FOUND)
        return FALSE;
    Error = GetPrinterDataW(Printer, TestValue, &Type, NULL, 0, &Size);
    ok(Error == ERROR_FILE_NOT_FOUND, "The value %S is not free, error %lu\n", TestValue, Error);
    return Error == ERROR_FILE_NOT_FOUND;
}

static void Test_Parameters(HANDLE Printer)
{
    DWORD Size, Count, Error;

    Error = EnumPrinterDataExW(NULL, TestKey, NULL, 0, &Size, &Count);
    ok(Error == ERROR_INVALID_HANDLE, "Error %lu\n", Error);
    Error = EnumPrinterDataExW(Printer, NULL, NULL, 0, &Size, &Count);
    ok(Error == ERROR_INVALID_PARAMETER, "Error %lu\n", Error);
    Error = EnumPrinterDataExW(Printer, L"", NULL, 0, &Size, &Count);
    ok(Error == ERROR_INVALID_PARAMETER, "Error %lu\n", Error);
    Error = EnumPrinterKeyW(Printer, NULL, NULL, 0, &Size);
    ok(Error == ERROR_INVALID_PARAMETER, "Error %lu\n", Error);
    Error = EnumPrinterKeyW(Printer, MissingKey, NULL, 0, &Size);
    ok(Error == ERROR_FILE_NOT_FOUND, "Error %lu\n", Error);
    Error = DeletePrinterDataExW(Printer, NULL, TestValue);
    ok(Error == ERROR_INVALID_PARAMETER, "Error %lu\n", Error);
    Error = DeletePrinterDataExW(Printer, L"", TestValue);
    ok(Error == ERROR_INVALID_PARAMETER, "Error %lu\n", Error);
    Error = DeletePrinterKeyW(Printer, NULL);
    ok(Error == ERROR_INVALID_PARAMETER, "Error %lu\n", Error);
}

static void Test_ValuesW(HANDLE Printer)
{
    PRINTER_ENUM_VALUESW *Values;
    DWORD Size = 0, Count = 0, Error, i;
    BOOL Text = FALSE, Dword = FALSE;

    Error = EnumPrinterDataExW(Printer, TestKey, NULL, 0, &Size, &Count);
    ok(Error == ERROR_MORE_DATA, "Error %lu\n", Error);
    ok(Size > 2 * sizeof(*Values), "Size %lu\n", Size);

    Values = HeapAlloc(GetProcessHeap(), 0, Size);
    if (!Values)
        return;

    Error = EnumPrinterDataExW(Printer, TestKey, (BYTE *)Values, Size, &Size, &Count);
    ok(Error == ERROR_SUCCESS, "Error %lu\n", Error);
    ok(Count == 2, "Count %lu\n", Count);

    for (i = 0; Error == ERROR_SUCCESS && i < Count; i++)
    {
        ok(Values[i].cbValueName == (wcslen(Values[i].pValueName) + 1) * sizeof(WCHAR), "Name size %lu\n", Values[i].cbValueName);
        if (!wcscmp(Values[i].pValueName, L"Text"))
        {
            Text = TRUE;
            ok(Values[i].dwType == REG_SZ, "Type %lu\n", Values[i].dwType);
            ok(Values[i].cbData == sizeof(L"Hello"), "Size %lu\n", Values[i].cbData);
            ok(!wcscmp((WCHAR *)Values[i].pData, L"Hello"), "Data %S\n", (WCHAR *)Values[i].pData);
        }
        else if (!wcscmp(Values[i].pValueName, L"Number"))
        {
            Dword = TRUE;
            ok(Values[i].dwType == REG_DWORD, "Type %lu\n", Values[i].dwType);
            ok(Values[i].cbData == sizeof(DWORD), "Size %lu\n", Values[i].cbData);
            ok(*(DWORD *)Values[i].pData == Number, "Data %lx\n", *(DWORD *)Values[i].pData);
        }
    }
    ok(Text && Dword, "Values missing: %d %d\n", Text, Dword);

    HeapFree(GetProcessHeap(), 0, Values);
}

static void Test_ValuesA(HANDLE Printer)
{
    PRINTER_ENUM_VALUESA *Values;
    DWORD Size = 0, Count = 0, Error, i;
    BOOL Text = FALSE;

    Error = EnumPrinterDataExA(Printer, TestKeyA, NULL, 0, &Size, &Count);
    ok(Error == ERROR_MORE_DATA, "Error %lu\n", Error);

    Values = HeapAlloc(GetProcessHeap(), 0, Size);
    if (!Values)
        return;

    Error = EnumPrinterDataExA(Printer, TestKeyA, (BYTE *)Values, Size, &Size, &Count);
    ok(Error == ERROR_SUCCESS, "Error %lu\n", Error);
    ok(Count == 2, "Count %lu\n", Count);
    for (i = 0; Error == ERROR_SUCCESS && i < Count; i++)
    {
        if (strcmp(Values[i].pValueName, "Text"))
            continue;
        Text = TRUE;
        ok(!strcmp((char *)Values[i].pData, "Hello"), "Data %s\n", (char *)Values[i].pData);
    }
    ok(Text, "Text not found\n");

    HeapFree(GetProcessHeap(), 0, Values);
}

static void Test_Keys(HANDLE Printer)
{
    WCHAR Buffer[64];
    CHAR BufferA[64];
    DWORD Size = 0, Error;

    Error = EnumPrinterKeyW(Printer, TestKey, NULL, 0, &Size);
    ok(Error == ERROR_MORE_DATA, "Error %lu\n", Error);
    ok(Size == sizeof(L"Inner\0"), "Size %lu\n", Size);

    memset(Buffer, 0xcc, sizeof(Buffer));
    Error = EnumPrinterKeyW(Printer, TestKey, Buffer, sizeof(Buffer), &Size);
    ok(Error == ERROR_SUCCESS, "Error %lu\n", Error);
    ok(!memcmp(Buffer, L"Inner\0", sizeof(L"Inner\0")), "Wrong list\n");

    memset(BufferA, 0xcc, sizeof(BufferA));
    Error = EnumPrinterKeyA(Printer, TestKeyA, BufferA, sizeof(BufferA), &Size);
    ok(Error == ERROR_SUCCESS, "Error %lu\n", Error);
    ok(Size == sizeof("Inner\0"), "Size %lu\n", Size);
    ok(!memcmp(BufferA, "Inner\0", sizeof("Inner\0")), "Wrong list\n");
}

static void Test_MultiString(HANDLE Printer)
{
    static const CHAR ListA[] = "one\0three\0";
    static const WCHAR ListW[] = L"one\0three\0";
    BYTE Buffer[64];
    DWORD Type, Size, Error;

    Error = SetPrinterDataExA(Printer, TestKeyA, "List", REG_MULTI_SZ, (BYTE *)ListA, sizeof(ListA));
    ok(Error == ERROR_SUCCESS, "Error %lu\n", Error);

    memset(Buffer, 0xcc, sizeof(Buffer));
    Error = GetPrinterDataExW(Printer, TestKey, L"List", &Type, Buffer, sizeof(Buffer), &Size);
    ok(Error == ERROR_SUCCESS, "Error %lu\n", Error);
    ok(Type == REG_MULTI_SZ, "Type %lu\n", Type);
    ok(Size == sizeof(ListW) && !memcmp(Buffer, ListW, sizeof(ListW)), "Wrong list, size %lu\n", Size);

    memset(Buffer, 0xcc, sizeof(Buffer));
    Error = GetPrinterDataExA(Printer, TestKeyA, "List", &Type, Buffer, sizeof(Buffer), &Size);
    ok(Error == ERROR_SUCCESS, "Error %lu\n", Error);
    ok(Size == sizeof(ListA) && !memcmp(Buffer, ListA, sizeof(ListA)), "Wrong list, size %lu\n", Size);

    Error = DeletePrinterDataExA(Printer, TestKeyA, "List");
    ok(Error == ERROR_SUCCESS, "Error %lu\n", Error);
}

static BOOL FindDriverValue(HANDLE Printer)
{
    DWORD MaxName = 0, MaxData = 0, NameSize, DataSize, Type, Error, i;
    WCHAR *Name;
    BYTE *Data;
    BOOL Found = FALSE;

    Error = EnumPrinterDataW(Printer, 0, NULL, 0, &MaxName, NULL, NULL, 0, &MaxData);
    ok(Error == ERROR_SUCCESS, "Error %lu\n", Error);

    Name = HeapAlloc(GetProcessHeap(), 0, MaxName + sizeof(WCHAR));
    Data = HeapAlloc(GetProcessHeap(), 0, MaxData + sizeof(DWORD));
    for (i = 0; Name && Data; i++)
    {
        Error = EnumPrinterDataW(Printer, i, Name, MaxName + sizeof(WCHAR), &NameSize, &Type, Data, MaxData + sizeof(DWORD), &DataSize);
        if (Error != ERROR_SUCCESS)
        {
            ok(Error == ERROR_NO_MORE_ITEMS, "Error %lu\n", Error);
            break;
        }
        if (wcscmp(Name, TestValue))
            continue;
        Found = TRUE;
        ok(NameSize == (wcslen(TestValue) + 1) * sizeof(WCHAR), "Size %lu\n", NameSize);
        ok(Type == REG_DWORD, "Type %lu\n", Type);
        ok(DataSize == sizeof(DWORD) && *(DWORD *)Data == Number, "Data %lx, size %lu\n", *(DWORD *)Data, DataSize);

        Error = EnumPrinterDataW(Printer, i, Name, sizeof(WCHAR), &NameSize, &Type, Data, MaxData + sizeof(DWORD), &DataSize);
        ok(Error == ERROR_MORE_DATA, "Error %lu\n", Error);
    }

    HeapFree(GetProcessHeap(), 0, Name);
    HeapFree(GetProcessHeap(), 0, Data);
    return Found;
}

START_TEST(PrinterData)
{
    PRINTER_DEFAULTSW Defaults = { NULL, NULL, PRINTER_ALL_ACCESS };
    WCHAR Name[256];
    DWORD Size = _countof(Name), Count, Error;
    HANDLE Printer;

    if (!GetDefaultPrinterW(Name, &Size) || !OpenPrinterW(Name, &Printer, &Defaults))
    {
        skip("No printer to change, error %lu\n", GetLastError());
        return;
    }

    if (!MakeNames(Printer))
    {
        skip("No free names on the printer\n");
        ClosePrinter(Printer);
        return;
    }

    Test_Parameters(Printer);

    Error = SetPrinterDataExW(Printer, TestKey, L"Text", REG_SZ, (BYTE *)L"Hello", sizeof(L"Hello"));
    ok(Error == ERROR_SUCCESS, "Error %lu\n", Error);
    Error = SetPrinterDataExW(Printer, TestKey, L"Number", REG_DWORD, (BYTE *)&Number, sizeof(Number));
    ok(Error == ERROR_SUCCESS, "Error %lu\n", Error);
    Error = SetPrinterDataExW(Printer, TestSubKey, L"Number", REG_DWORD, (BYTE *)&Number, sizeof(Number));
    ok(Error == ERROR_SUCCESS, "Error %lu\n", Error);

    Test_ValuesW(Printer);
    Test_ValuesA(Printer);
    Test_Keys(Printer);
    Test_MultiString(Printer);

    Error = DeletePrinterDataExW(Printer, TestKey, L"Text");
    ok(Error == ERROR_SUCCESS, "Error %lu\n", Error);
    Error = DeletePrinterDataExW(Printer, TestKey, L"Text");
    ok(Error == ERROR_FILE_NOT_FOUND, "Error %lu\n", Error);

    Error = DeletePrinterKeyW(Printer, TestKey);
    ok(Error == ERROR_SUCCESS, "Error %lu\n", Error);
    Error = EnumPrinterDataExW(Printer, TestSubKey, NULL, 0, &Size, &Count);
    ok(Error == ERROR_FILE_NOT_FOUND, "Error %lu\n", Error);

    Error = SetPrinterDataW(Printer, TestValue, REG_DWORD, (BYTE *)&Number, sizeof(Number));
    ok(Error == ERROR_SUCCESS, "Error %lu\n", Error);
    ok(FindDriverValue(Printer), "Value not enumerated\n");
    Error = DeletePrinterDataW(Printer, TestValue);
    ok(Error == ERROR_SUCCESS, "Error %lu\n", Error);
    ok(!FindDriverValue(Printer), "Value still enumerated\n");

    ClosePrinter(Printer);
}
