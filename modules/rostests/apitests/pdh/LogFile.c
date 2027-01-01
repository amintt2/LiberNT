/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     Tests for writing and reading comma and tab separated counter logs
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <stdio.h>
#include <string.h>
#include <pdh.h>
#include <pdhmsg.h>

static const char Csv[] =
    "\"(PDH-CSV 4.0) (Test Time)(-60)\",\"\\\\BOX\\Memory\\Available Bytes\",\"\\\\BOX\\Disk(0, C:)\\Rate\",\"\\\\BOX\\Disk(1)\\Rate\"\r\n"
    "\"01/02/2026 10:00:00.000\",\"100\",\" \",\"7\"\r\n"
    "\"01/02/2026 10:00:01.500\",\"250\",\"1.75\",\"8\"\r\n"
    "\"01/02/2026 10:00:03.000\",\"400\",\"2.5\",\"9\"\r\n";
static const char Tsv[] =
    "\"(PDH-TSV 4.0) (Test Time)(0)\"\t\"\\\\BOX\\Memory\\Available Bytes\"\n"
    "\"01/02/2026 10:00:00.000\"\t\"5\"";

PDH_STATUS WINAPI PdhGetLogFileTypeW(LPCWSTR, LPDWORD);

static WCHAR Folder[MAX_PATH - 20];

static VOID MakePath(PWSTR Path, PCWSTR Name)
{
    swprintf(Path, MAX_PATH, L"%s\\%s", Folder, Name);
}

static BOOL WriteTestFile(PCWSTR Path, const char *Text)
{
    DWORD Written;
    HANDLE File = CreateFileW(Path, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    BOOL Success;

    ok(File != INVALID_HANDLE_VALUE, "%ls: %lu\n", Path, GetLastError());
    if (File == INVALID_HANDLE_VALUE)
        return FALSE;
    Success = WriteFile(File, Text, strlen(Text), &Written, NULL);
    ok(Success, "%ls: %lu\n", Path, GetLastError());
    CloseHandle(File);
    return Success;
}

static LONGLONG LogTime(WORD Second, WORD Milliseconds)
{
    SYSTEMTIME System = { 2026, 1, 0, 2, 10, 0, Second, Milliseconds };
    ULARGE_INTEGER Large;
    FILETIME File;

    SystemTimeToFileTime(&System, &File);
    Large.u.LowPart = File.dwLowDateTime;
    Large.u.HighPart = File.dwHighDateTime;
    return Large.QuadPart;
}

static VOID CheckValue(ULONG Line, PDH_HCOUNTER Counter, double Expected)
{
    PDH_FMT_COUNTERVALUE Value;
    PDH_STATUS Status = PdhGetFormattedCounterValue(Counter, PDH_FMT_DOUBLE, NULL, &Value);

    ok_(__FILE__, Line)(Status == ERROR_SUCCESS && Value.CStatus == PDH_CSTATUS_VALID_DATA && Value.doubleValue == Expected,
                        "Status %lx %lx value %f, expected %f\n", Status, Value.CStatus, Value.doubleValue, Expected);
}

static VOID TestRead(PCWSTR Path)
{
    PDH_HQUERY Query;
    PDH_HCOUNTER Memory, Rate, Missing;
    PDH_FMT_COUNTERVALUE Value;
    PDH_RAW_COUNTER Raw;
    PDH_TIME_INFO Range;
    WCHAR List[512];
    LONGLONG Stamp;
    PDH_STATUS Status;
    DWORD Size;

    Status = PdhOpenQueryW(Path, 3, &Query);
    ok(Status == ERROR_SUCCESS, "PdhOpenQueryW: %lx\n", Status);
    if (Status)
        return;
    ok(!PdhIsRealTimeQuery(Query), "Log query is real-time\n");
    Status = PdhAddCounterW(Query, L"\\\\box\\memory\\available bytes", 0, &Memory);
    ok(Status == ERROR_SUCCESS, "Memory: %lx\n", Status);
    Status = PdhAddCounterW(Query, L"\\Disk(0, C:)\\Rate", 0, &Rate);
    ok(Status == ERROR_SUCCESS, "Rate: %lx\n", Status);
    Status = PdhAddCounterW(Query, L"\\Disk(2)\\Rate", 0, &Missing);
    ok(Status == PDH_CSTATUS_NO_COUNTER, "Missing: %lx\n", Status);
    ok(PdhGetFormattedCounterValue(Memory, PDH_FMT_DOUBLE, NULL, &Value) == PDH_INVALID_DATA, "Value before a sample\n");

    ok(PdhCollectQueryData(Query) == ERROR_SUCCESS, "First record failed\n");
    CheckValue(__LINE__, Memory, 100.0);
    ok(PdhGetFormattedCounterValue(Rate, PDH_FMT_DOUBLE, NULL, &Value) == PDH_INVALID_DATA, "Empty field has a value\n");
    ok(PdhCollectQueryDataWithTime(Query, &Stamp) == ERROR_SUCCESS && Stamp == LogTime(1, 500), "Time %I64x\n", Stamp);
    CheckValue(__LINE__, Memory, 250.0);
    CheckValue(__LINE__, Rate, 1.75);
    ok(PdhGetRawCounterValue(Memory, NULL, &Raw) == ERROR_SUCCESS && Raw.FirstValue == 250, "Raw %I64d\n", Raw.FirstValue);
    ok(PdhCollectQueryData(Query) == ERROR_SUCCESS, "Third record failed\n");
    CheckValue(__LINE__, Rate, 2.5);
    Status = PdhCollectQueryData(Query);
    ok(Status == PDH_NO_MORE_DATA, "After the end: %lx\n", Status);

    Range.StartTime = LogTime(1, 0);
    Range.EndTime = LogTime(2, 0);
    Range.SampleCount = 0;
    ok(PdhSetQueryTimeRange(Query, &Range) == ERROR_SUCCESS, "PdhSetQueryTimeRange failed\n");
    ok(PdhCollectQueryData(Query) == ERROR_SUCCESS, "Record in the range failed\n");
    CheckValue(__LINE__, Memory, 250.0);
    ok(PdhCollectQueryData(Query) == PDH_NO_MORE_DATA, "Record past the range\n");
    Range.EndTime = Range.StartTime;
    ok(PdhSetQueryTimeRange(Query, &Range) == PDH_INVALID_ARGUMENT, "Empty range accepted\n");
    ok(PdhCloseQuery(Query) == ERROR_SUCCESS, "PdhCloseQuery failed\n");
    ok(PdhSetQueryTimeRange(NULL, &Range) == PDH_INVALID_HANDLE, "No query accepted\n");

    Size = ARRAYSIZE(List);
    Status = PdhExpandWildCardPathW(Path, L"\\Disk(*)\\Rate", List, &Size, 0);
    ok(Status == ERROR_SUCCESS && !wcscmp(List, L"\\\\BOX\\Disk(0, C:)\\Rate") &&
       !wcscmp(List + wcslen(List) + 1, L"\\\\BOX\\Disk(1)\\Rate") && Size == 43, "Expansion %lx %ls size %lu\n", Status, List, Size);
}

static VOID TestHandle(PCWSTR Path, PCWSTR TsvPath)
{
    DWORD Type = PDH_LOG_TYPE_UNDEFINED, Entries = 7, Size = sizeof(PDH_TIME_INFO);
    PPDH_RAW_LOG_RECORD Record;
    PDH_HQUERY Query;
    PDH_HCOUNTER Counter;
    PDH_TIME_INFO Info;
    LONGLONG FileSize;
    BYTE Buffer[256];
    FILETIME Stamp;
    LONGLONG Time;
    PDH_STATUS Status;
    PDH_HLOG Log;

    ok(PdhOpenLogW(Path, PDH_LOG_READ_ACCESS, &Type, NULL, 0, NULL, &Log) == PDH_INVALID_ARGUMENT, "Read without a creation flag\n");
    ok(PdhOpenLogW(Path, PDH_LOG_UPDATE_ACCESS | PDH_LOG_OPEN_EXISTING, &Type, NULL, 0, NULL, &Log) == PDH_INVALID_ARGUMENT,
       "Update of a file\n");
    Status = PdhOpenLogW(Path, PDH_LOG_READ_ACCESS | PDH_LOG_OPEN_EXISTING, &Type, NULL, 0, NULL, &Log);
    ok(Status == ERROR_SUCCESS && Type == PDH_LOG_TYPE_CSV, "PdhOpenLogW: %lx type %lu\n", Status, Type);
    if (Status)
        return;

    ok(PdhGetLogFileSize(Log, &FileSize) == ERROR_SUCCESS && FileSize == sizeof(Csv) - 1, "Size %I64d\n", FileSize);
    Status = PdhGetDataSourceTimeRangeH(Log, &Entries, &Info, &Size);
    ok(Status == ERROR_SUCCESS && Entries == 1 && Info.StartTime == LogTime(0, 0) && Info.EndTime == LogTime(3, 0) &&
       Info.SampleCount == 3, "Range %lx: %lu entries, %lu samples\n", Status, Entries, Info.SampleCount);
    Size = sizeof(Info) - 1;
    ok(PdhGetDataSourceTimeRangeH(Log, &Entries, &Info, &Size) == PDH_INVALID_ARGUMENT, "Small structure accepted\n");
    Size = sizeof(Info);
    ok(PdhGetDataSourceTimeRangeW(NULL, &Entries, &Info, &Size) == PDH_DATA_SOURCE_IS_REAL_TIME, "Real-time range\n");
    ok(PdhUpdateLogW(Log, NULL) != ERROR_SUCCESS, "Wrote to a log opened for reading\n");
    ok(PdhUpdateLogFileCatalog(Log) == PDH_NOT_IMPLEMENTED, "Catalog of a text log\n");

    Time = LogTime(2, 0);
    Stamp.dwLowDateTime = (DWORD)Time;
    Stamp.dwHighDateTime = (DWORD)(Time >> 32);
    Size = 0;
    ok(PdhReadRawLogRecord(Log, Stamp, NULL, &Size) == PDH_MORE_DATA && Size > 12 && Size <= sizeof(Buffer), "Needs %lu\n", Size);
    Record = (PPDH_RAW_LOG_RECORD)Buffer;
    Status = PdhReadRawLogRecord(Log, Stamp, Record, &Size);
    ok(Status == ERROR_SUCCESS && Record->dwRecordType == PDH_LOG_TYPE_CSV && strstr((char *)Record->RawBytes, "10:00:01.500"),
       "Record %lx\n", Status);

    ok(PdhValidatePathExW(Log, L"\\Memory\\Available Bytes") == ERROR_SUCCESS, "Known path\n");
    ok(PdhValidatePathExA(Log, "\\Memory\\Other") != ERROR_SUCCESS, "Unknown path\n");

    /* a query keeps the log after its handle is closed */
    ok(PdhOpenQueryH(Log, 0, &Query) == ERROR_SUCCESS, "PdhOpenQueryH failed\n");
    ok(PdhCloseLog(Log, 0) == ERROR_SUCCESS, "PdhCloseLog failed\n");
    ok(PdhCloseLog(Log, 0) == PDH_INVALID_HANDLE, "Closed twice\n");
    ok(PdhGetLogFileSize(Log, &FileSize) == PDH_INVALID_HANDLE, "Size of a closed log\n");
    ok(PdhAddCounterW(Query, L"\\Disk(1)\\Rate", 0, &Counter) == ERROR_SUCCESS && PdhCollectQueryData(Query) == ERROR_SUCCESS,
       "Query without its handle failed\n");
    CheckValue(__LINE__, Counter, 7.0);
    PdhCloseQuery(Query);

    ok(PdhGetLogFileTypeW(TsvPath, &Type) == ERROR_SUCCESS && Type == PDH_LOG_TYPE_TSV, "Type %lu\n", Type);
    ok(PdhBindInputDataSourceW(&Log, TsvPath) == ERROR_SUCCESS && Log != H_REALTIME_DATASOURCE, "Bind failed\n");
    Size = sizeof(Info);
    ok(PdhGetDataSourceTimeRangeH(Log, &Entries, &Info, &Size) == ERROR_SUCCESS && Info.SampleCount == 1, "%lu samples\n", Info.SampleCount);
    PdhCloseLog(Log, 0);
}

static VOID TestWrite(PCWSTR Path)
{
    static const WCHAR Uptime[] = L"\\System\\System Up Time";
    DWORD Type = PDH_LOG_TYPE_CSV, Entries, Size, ReadType = 0;
    PDH_HQUERY Query, Reader;
    PDH_HCOUNTER Counter, Logged = NULL;
    PDH_FMT_COUNTERVALUE First, Value;
    PDH_TIME_INFO Info;
    PDH_STATUS Status;
    PDH_HLOG Log;

    DeleteFileW(Path);
    ok(PdhOpenQueryW(NULL, 0, &Query) == ERROR_SUCCESS && PdhAddEnglishCounterW(Query, Uptime, 0, &Counter) == ERROR_SUCCESS,
       "Query failed\n");
    ok(PdhOpenLogW(Path, PDH_LOG_WRITE_ACCESS, &Type, Query, 0, NULL, &Log) == PDH_INVALID_ARGUMENT, "Write without a creation flag\n");
    Status = PdhOpenLogW(Path, PDH_LOG_WRITE_ACCESS | PDH_LOG_CREATE_NEW, &Type, Query, 0, L"caption", &Log);
    ok(Status == ERROR_SUCCESS, "PdhOpenLogW: %lx\n", Status);
    if (Status)
    {
        PdhCloseQuery(Query);
        return;
    }
    ok(PdhUpdateLogW(Log, L"") == PDH_INVALID_ARGUMENT, "Empty comment accepted\n");
    ok(PdhUpdateLogW(Log, NULL) == ERROR_SUCCESS, "First record failed\n");
    ok(PdhGetFormattedCounterValue(Counter, PDH_FMT_DOUBLE, NULL, &First) == ERROR_SUCCESS, "No value\n");
    Sleep(20);
    ok(PdhUpdateLogA(Log, "comment") == ERROR_SUCCESS, "Second record failed\n");
    ok(PdhCloseLog(Log, 0) == ERROR_SUCCESS, "PdhCloseLog failed\n");

    Status = PdhOpenLogW(Path, PDH_LOG_WRITE_ACCESS | PDH_LOG_CREATE_NEW, &Type, Query, 0, NULL, &Log);
    ok(Status == PDH_FILE_ALREADY_EXISTS, "Created twice: %lx\n", Status);
    Status = PdhOpenLogW(Path, PDH_LOG_WRITE_ACCESS | PDH_LOG_OPEN_ALWAYS, &Type, Query, 0, NULL, &Log);
    ok(Status == ERROR_SUCCESS, "Continue: %lx\n", Status);
    ok(PdhUpdateLogW(Log, NULL) == ERROR_SUCCESS, "Third record failed\n");
    ok(PdhCloseLog(Log, PDH_FLAGS_CLOSE_QUERY) == ERROR_SUCCESS, "PdhCloseLog failed\n");
    ok(PdhCollectQueryData(NULL) == PDH_INVALID_HANDLE, "No query accepted\n");

    ok(PdhGetLogFileTypeW(Path, &ReadType) == ERROR_SUCCESS && ReadType == PDH_LOG_TYPE_CSV, "Type %lu\n", ReadType);
    Size = sizeof(Info);
    Status = PdhGetDataSourceTimeRangeW(Path, &Entries, &Info, &Size);
    ok(Status == ERROR_SUCCESS && Info.SampleCount == 3 && Info.EndTime > Info.StartTime, "Range %lx, %lu samples\n", Status,
       Info.SampleCount);
    ok(PdhOpenQueryW(Path, 0, &Reader) == ERROR_SUCCESS && PdhAddCounterW(Reader, Uptime, 0, &Logged) == ERROR_SUCCESS &&
       PdhCollectQueryData(Reader) == ERROR_SUCCESS, "Reading back failed\n");
    ok(PdhGetFormattedCounterValue(Logged, PDH_FMT_DOUBLE, NULL, &Value) == ERROR_SUCCESS && Value.doubleValue == First.doubleValue,
       "Read %f, wrote %f\n", Value.doubleValue, First.doubleValue);
    PdhCloseQuery(Reader);

    /* the size limit holds back whole records */
    ok(PdhOpenQueryW(NULL, 0, &Query) == ERROR_SUCCESS && PdhAddEnglishCounterW(Query, Uptime, 0, &Counter) == ERROR_SUCCESS,
       "Query failed\n");
    ok(PdhOpenLogW(Path, PDH_LOG_WRITE_ACCESS | PDH_LOG_CREATE_ALWAYS, &Type, Query, 40, NULL, &Log) == ERROR_SUCCESS, "Limited log\n");
    ok(PdhUpdateLogW(Log, NULL) != ERROR_SUCCESS, "Wrote past the limit\n");
    PdhCloseLog(Log, PDH_FLAGS_CLOSE_QUERY);
}

START_TEST(LogFile)
{
    WCHAR CsvPath[MAX_PATH], TsvPath[MAX_PATH], OtherPath[MAX_PATH], Temp[MAX_PATH];
    PDH_HQUERY Query;
    DWORD Type;

    /* The folder is new, so all that is in it belongs to this run */
    GetTempPathW(ARRAYSIZE(Temp), Temp);
    if (_snwprintf(Folder, ARRAYSIZE(Folder) - 1, L"%spdhtest_%lx_%lx", Temp, GetCurrentProcessId(), GetTickCount()) < 0 ||
        !CreateDirectoryW(Folder, NULL))
    {
        ok(FALSE, "%ls: %lu\n", Folder, GetLastError());
        return;
    }
    MakePath(CsvPath, L"pdhtest.csv");
    MakePath(TsvPath, L"pdhtest.tsv");
    MakePath(OtherPath, L"pdhtest.txt");
    if (!WriteTestFile(CsvPath, Csv) || !WriteTestFile(TsvPath, Tsv) || !WriteTestFile(OtherPath, "something else\r\n"))
        goto Done;

    TestRead(CsvPath);
    TestHandle(CsvPath, TsvPath);
    ok(PdhOpenQueryW(OtherPath, 0, &Query) == PDH_UNKNOWN_LOG_FORMAT, "Opened a text file as a log\n");
    ok(PdhGetLogFileTypeW(OtherPath, &Type) != ERROR_SUCCESS, "Text file has type %lu\n", Type);
    TestWrite(OtherPath);
    ok(PdhSetDefaultRealTimeDataSource(DATA_SOURCE_REGISTRY) == ERROR_SUCCESS, "Registry source refused\n");
    ok(PdhSetDefaultRealTimeDataSource(77) == PDH_INVALID_ARGUMENT, "Unknown source accepted\n");

    DeleteFileW(CsvPath);
    ok(PdhOpenQueryW(CsvPath, 0, &Query) == PDH_FILE_NOT_FOUND, "Opened a missing log\n");

Done:
    DeleteFileW(CsvPath);
    DeleteFileW(TsvPath);
    DeleteFileW(OtherPath);
    ok(RemoveDirectoryW(Folder), "%ls: %lu\n", Folder, GetLastError());
}
