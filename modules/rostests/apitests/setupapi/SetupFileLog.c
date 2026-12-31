/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the entries of a setup file log
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <windows.h>
#include <setupapi.h>

static VOID
CheckInfo(HSPFILELOG Log, const WCHAR *Target, SetupFileLogInfo Info, const WCHAR *Expected)
{
    WCHAR Buffer[128] = L"unset";
    DWORD Size = 0;
    BOOL Ret;

    SetLastError(0xdeadbeef);
    Ret = SetupQueryFileLogW(Log, L"Section", Target, Info, NULL, 0, &Size);
    ok(Ret, "%ls, info %d: error %lu\n", Target, Info, GetLastError());
    ok(Size == wcslen(Expected) + 1, "%ls, info %d: size %lu\n", Target, Info, Size);
    Ret = SetupQueryFileLogW(Log, L"Section", Target, Info, Buffer, ARRAYSIZE(Buffer), NULL);
    ok(Ret, "%ls, info %d: error %lu\n", Target, Info, GetLastError());
    ok(!wcscmp(Buffer, Expected), "%ls, info %d: got '%ls'\n", Target, Info, Buffer);
}

START_TEST(SetupFileLog)
{
    WCHAR Temp[MAX_PATH], Path[MAX_PATH], Small[4];
    CHAR Text[64];
    HSPFILELOG Log;
    DWORD Size;
    BOOL Ret;

    ok(GetTempPathW(ARRAYSIZE(Temp), Temp) && GetTempFileNameW(Temp, L"lnt", 0, Path), "Error %lu\n", GetLastError());
    Log = SetupInitializeFileLogW(Path, SPFILELOG_FORCENEW);
    ok(Log != INVALID_HANDLE_VALUE, "Error %lu\n", GetLastError());
    if (Log == INVALID_HANDLE_VALUE)
        return;

    SetLastError(0xdeadbeef);
    ok(SetupLogFileW(Log, L"Section", L"source.dl_", L"target.dll", 0x12AB, L"disk1.tag", L"My disk, one", L"other", 0),
       "Error %lu\n", GetLastError());
    ok(SetupLogFileA(Log, "Section", "second.src", "second.dll", 0, NULL, NULL, NULL, 0), "Error %lu\n", GetLastError());

    CheckInfo(Log, L"target.dll", SetupFileLogSourceFilename, L"source.dl_");
    CheckInfo(Log, L"target.dll", SetupFileLogDiskTagfile, L"disk1.tag");
    CheckInfo(Log, L"target.dll", SetupFileLogDiskDescription, L"My disk, one");
    CheckInfo(Log, L"target.dll", SetupFileLogOtherInfo, L"other");
    CheckInfo(Log, L"second.dll", SetupFileLogSourceFilename, L"second.src");
    CheckInfo(Log, L"second.dll", SetupFileLogOtherInfo, L"");

    Text[0] = 0;
    ok(SetupQueryFileLogA(Log, "Section", "target.dll", SetupFileLogOtherInfo, Text, sizeof(Text), &Size), "Error %lu\n", GetLastError());
    ok(!strcmp(Text, "other") && Size == 6, "Got '%s', size %lu\n", Text, Size);

    SetLastError(0xdeadbeef);
    ok(!SetupQueryFileLogW(Log, L"Section", L"target.dll", SetupFileLogOtherInfo, Small, ARRAYSIZE(Small), NULL), "Small buffer accepted\n");
    ok(GetLastError() == ERROR_INSUFFICIENT_BUFFER, "Error %lu\n", GetLastError());
    SetLastError(0xdeadbeef);
    ok(!SetupQueryFileLogW(Log, L"Section", L"target.dll", SetupFileLogMax, NULL, 0, &Size), "Information class accepted\n");
    ok(GetLastError() == ERROR_INVALID_PARAMETER, "Error %lu\n", GetLastError());
    ok(!SetupLogFileW(Log, NULL, L"source", L"target", 0, NULL, NULL, NULL, 0), "Missing section accepted\n");
    SetupTerminateFileLog(Log);

    Log = SetupInitializeFileLogW(Path, SPFILELOG_QUERYONLY);
    ok(Log != INVALID_HANDLE_VALUE, "Error %lu\n", GetLastError());
    if (Log != INVALID_HANDLE_VALUE)
    {
        CheckInfo(Log, L"target.dll", SetupFileLogSourceFilename, L"source.dl_");
        ok(!SetupLogFileW(Log, L"Section", L"source", L"third.dll", 0, NULL, NULL, NULL, 0), "Read-only log written\n");
        ok(!SetupRemoveFileLogEntryW(Log, L"Section", L"target.dll"), "Read-only log changed\n");
        SetupTerminateFileLog(Log);
    }

    Log = SetupInitializeFileLogW(Path, 0);
    ok(Log != INVALID_HANDLE_VALUE, "Error %lu\n", GetLastError());
    if (Log != INVALID_HANDLE_VALUE)
    {
        ok(SetupRemoveFileLogEntryW(Log, L"Section", L"target.dll"), "Error %lu\n", GetLastError());
        ok(!SetupQueryFileLogW(Log, L"Section", L"target.dll", SetupFileLogSourceFilename, NULL, 0, &Size), "Entry not removed\n");
        CheckInfo(Log, L"second.dll", SetupFileLogSourceFilename, L"second.src");
        Ret = SetupRemoveFileLogEntryA(Log, "Section", NULL);
        ok(Ret, "Error %lu\n", GetLastError());
        ok(!SetupQueryFileLogW(Log, L"Section", L"second.dll", SetupFileLogSourceFilename, NULL, 0, &Size), "Section not removed\n");
        SetupTerminateFileLog(Log);
    }
    DeleteFileW(Path);
}
