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
#include <wingdi.h>
#include <winreg.h>
#include <winspool.h>

#define TEST_KEY    L"LiberNTPrinterData"
#define TEST_SUBKEY L"LiberNTPrinterData\\Inner"
#define TEST_VALUE  L"LiberNTPrinterDataValue"

static const DWORD Number = 0x12345678;

static void Test_Parameters(HANDLE Printer)
{
    DWORD Size, Count, Error;

    Error = EnumPrinterDataExW(NULL, TEST_KEY, NULL, 0, &Size, &Count);
    ok(Error == ERROR_INVALID_HANDLE, "Error %lu\n", Error);
    Error = EnumPrinterDataExW(Printer, NULL, NULL, 0, &Size, &Count);
    ok(Error == ERROR_INVALID_PARAMETER, "Error %lu\n", Error);
    Error = EnumPrinterDataExW(Printer, L"", NULL, 0, &Size, &Count);
    ok(Error == ERROR_INVALID_PARAMETER, "Error %lu\n", Error);
    Error = EnumPrinterKeyW(Printer, NULL, NULL, 0, &Size);
    ok(Error == ERROR_INVALID_PARAMETER, "Error %lu\n", Error);
    Error = EnumPrinterKeyW(Printer, TEST_KEY L"Missing", NULL, 0, &Size);
    ok(Error == ERROR_FILE_NOT_FOUND, "Error %lu\n", Error);
    Error = DeletePrinterDataExW(Printer, NULL, TEST_VALUE);
    ok(Error == ERROR_INVALID_PARAMETER, "Error %lu\n", Error);
    Error = DeletePrinterDataExW(Printer, L"", TEST_VALUE);
    ok(Error == ERROR_INVALID_PARAMETER, "Error %lu\n", Error);
    Error = DeletePrinterKeyW(Printer, NULL);
    ok(Error == ERROR_INVALID_PARAMETER, "Error %lu\n", Error);
}

static void Test_ValuesW(HANDLE Printer)
{
    PRINTER_ENUM_VALUESW *Values;
    DWORD Size = 0, Count = 0, Error, i;
    BOOL Text = FALSE, Dword = FALSE;

    Error = EnumPrinterDataExW(Printer, TEST_KEY, NULL, 0, &Size, &Count);
    ok(Error == ERROR_MORE_DATA, "Error %lu\n", Error);
    ok(Size > 2 * sizeof(*Values), "Size %lu\n", Size);

    Values = HeapAlloc(GetProcessHeap(), 0, Size);
    if (!Values)
        return;

    Error = EnumPrinterDataExW(Printer, TEST_KEY, (BYTE *)Values, Size, &Size, &Count);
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

    Error = EnumPrinterDataExA(Printer, "LiberNTPrinterData", NULL, 0, &Size, &Count);
    ok(Error == ERROR_MORE_DATA, "Error %lu\n", Error);

    Values = HeapAlloc(GetProcessHeap(), 0, Size);
    if (!Values)
        return;

    Error = EnumPrinterDataExA(Printer, "LiberNTPrinterData", (BYTE *)Values, Size, &Size, &Count);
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

    Error = EnumPrinterKeyW(Printer, TEST_KEY, NULL, 0, &Size);
    ok(Error == ERROR_MORE_DATA, "Error %lu\n", Error);
    ok(Size == sizeof(L"Inner\0"), "Size %lu\n", Size);

    memset(Buffer, 0xcc, sizeof(Buffer));
    Error = EnumPrinterKeyW(Printer, TEST_KEY, Buffer, sizeof(Buffer), &Size);
    ok(Error == ERROR_SUCCESS, "Error %lu\n", Error);
    ok(!memcmp(Buffer, L"Inner\0", sizeof(L"Inner\0")), "Wrong list\n");

    memset(BufferA, 0xcc, sizeof(BufferA));
    Error = EnumPrinterKeyA(Printer, "LiberNTPrinterData", BufferA, sizeof(BufferA), &Size);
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

    Error = SetPrinterDataExA(Printer, "LiberNTPrinterData", "List", REG_MULTI_SZ, (BYTE *)ListA, sizeof(ListA));
    ok(Error == ERROR_SUCCESS, "Error %lu\n", Error);

    memset(Buffer, 0xcc, sizeof(Buffer));
    Error = GetPrinterDataExW(Printer, TEST_KEY, L"List", &Type, Buffer, sizeof(Buffer), &Size);
    ok(Error == ERROR_SUCCESS, "Error %lu\n", Error);
    ok(Type == REG_MULTI_SZ, "Type %lu\n", Type);
    ok(Size == sizeof(ListW) && !memcmp(Buffer, ListW, sizeof(ListW)), "Wrong list, size %lu\n", Size);

    memset(Buffer, 0xcc, sizeof(Buffer));
    Error = GetPrinterDataExA(Printer, "LiberNTPrinterData", "List", &Type, Buffer, sizeof(Buffer), &Size);
    ok(Error == ERROR_SUCCESS, "Error %lu\n", Error);
    ok(Size == sizeof(ListA) && !memcmp(Buffer, ListA, sizeof(ListA)), "Wrong list, size %lu\n", Size);

    Error = DeletePrinterDataExA(Printer, "LiberNTPrinterData", "List");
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
        if (wcscmp(Name, TEST_VALUE))
            continue;
        Found = TRUE;
        ok(NameSize == sizeof(TEST_VALUE), "Size %lu\n", NameSize);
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

    Test_Parameters(Printer);

    Error = SetPrinterDataExW(Printer, TEST_KEY, L"Text", REG_SZ, (BYTE *)L"Hello", sizeof(L"Hello"));
    ok(Error == ERROR_SUCCESS, "Error %lu\n", Error);
    Error = SetPrinterDataExW(Printer, TEST_KEY, L"Number", REG_DWORD, (BYTE *)&Number, sizeof(Number));
    ok(Error == ERROR_SUCCESS, "Error %lu\n", Error);
    Error = SetPrinterDataExW(Printer, TEST_SUBKEY, L"Number", REG_DWORD, (BYTE *)&Number, sizeof(Number));
    ok(Error == ERROR_SUCCESS, "Error %lu\n", Error);

    Test_ValuesW(Printer);
    Test_ValuesA(Printer);
    Test_Keys(Printer);
    Test_MultiString(Printer);

    Error = DeletePrinterDataExW(Printer, TEST_KEY, L"Text");
    ok(Error == ERROR_SUCCESS, "Error %lu\n", Error);
    Error = DeletePrinterDataExW(Printer, TEST_KEY, L"Text");
    ok(Error == ERROR_FILE_NOT_FOUND, "Error %lu\n", Error);

    Error = DeletePrinterKeyW(Printer, TEST_KEY);
    ok(Error == ERROR_SUCCESS, "Error %lu\n", Error);
    Error = EnumPrinterDataExW(Printer, TEST_SUBKEY, NULL, 0, &Size, &Count);
    ok(Error == ERROR_FILE_NOT_FOUND, "Error %lu\n", Error);

    Error = SetPrinterDataW(Printer, TEST_VALUE, REG_DWORD, (BYTE *)&Number, sizeof(Number));
    ok(Error == ERROR_SUCCESS, "Error %lu\n", Error);
    ok(FindDriverValue(Printer), "Value not enumerated\n");
    Error = DeletePrinterDataW(Printer, TEST_VALUE);
    ok(Error == ERROR_SUCCESS, "Error %lu\n", Error);
    ok(!FindDriverValue(Printer), "Value still enumerated\n");

    ClosePrinter(Printer);
}
