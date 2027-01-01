/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     A damaged record of a log file is refused and never read or written past its buffers
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include "base/services/eventlog/file.c"
#include "sdk/lib/evtlib/evtlib.c"
#include <hostcheck.h>
#include <string.h>

#define FILE_HANDLE ((HANDLE)0x80)
#define FILE_SIZE 0x10000
#define RING (FILE_SIZE - sizeof(EVENTLOGHEADER))
#define PAGE 4096
#define GUARD 0xA5

/* The host's own, without its headers, which do not go together with the Windows ones */
extern void *mmap(void *Address, unsigned long long Length, int Protection, int Flags, int File, long long Offset);
extern int munmap(void *Address, unsigned long long Length);
extern int mprotect(void *Address, unsigned long long Length, int Protection);

static UCHAR File[FILE_SIZE], Record[0x1000];
static SIZE_T Largest;
static LONG Blocks;
static ULONG AnsiFactor = 1;

HANDLE WINAPI GetProcessHeap(VOID) { return (HANDLE)1; }

/* Each block ends at a page that cannot be touched; its size stands in the page before the block */
PVOID NTAPI RtlAllocateHeap(PVOID Heap, ULONG Flags, SIZE_T Size)
{
    SIZE_T Pages = (Size + PAGE - 1) / PAGE * PAGE;
    PUCHAR Base;

    Largest = max(Largest, Size);
    if (Size > 0x100000)
        return NULL;
    Base = mmap(NULL, Pages + 2 * PAGE, 3, 0x22, -1, 0);
    *(PSIZE_T)Base = Pages + 2 * PAGE;
    mprotect(Base + PAGE + Pages, PAGE, 0);
    Blocks++;
    return Base + PAGE + Pages - Size;
}

LOGICAL NTAPI RtlFreeHeap(PVOID Heap, ULONG Flags, PVOID Block)
{
    PUCHAR Base = (PUCHAR)((ULONG_PTR)Block & ~(ULONG_PTR)(PAGE - 1));

    /* An empty block starts at the closed page itself; any other one starts within the first page */
    Base -= PAGE;
    while (*(PSIZE_T)Base < 2 * PAGE || *(PSIZE_T)Base > 0x200000 || *(PSIZE_T)Base % PAGE != 0)
        Base -= PAGE;
    Blocks--;
    munmap(Base, *(PSIZE_T)Base);
    return TRUE;
}

VOID NTAPI RtlInitializeResource(PRTL_RESOURCE Lock) { }
VOID NTAPI RtlDeleteResource(PRTL_RESOURCE Lock) { }
BOOLEAN NTAPI RtlAcquireResourceShared(PRTL_RESOURCE Lock, BOOLEAN Wait) { Lock->NumberActive++; return TRUE; }
BOOLEAN NTAPI RtlAcquireResourceExclusive(PRTL_RESOURCE Lock, BOOLEAN Wait) { Lock->NumberActive++; return TRUE; }
VOID NTAPI RtlReleaseResource(PRTL_RESOURCE Lock) { Lock->NumberActive--; }
BOOL WINAPI InitializeCriticalSectionAndSpinCount(PCRITICAL_SECTION Section, DWORD Count) { return TRUE; }
VOID WINAPI InitializeCriticalSection(PCRITICAL_SECTION Section) { }
VOID WINAPI EnterCriticalSection(PCRITICAL_SECTION Section) { }
VOID WINAPI LeaveCriticalSection(PCRITICAL_SECTION Section) { }
NTSTATUS NTAPI NtClose(HANDLE Handle) { return STATUS_SUCCESS; }

NTSTATUS NTAPI RtlUnicodeToMultiByteSize(PULONG Size, PCWCH Text, ULONG Length)
{
    ULONG i;

    for (*Size = 0, i = 0; i < Length / sizeof(WCHAR); i++)
        *Size += Text[i] < 0x80 ? 1 : AnsiFactor;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI RtlUnicodeToMultiByteN(PCHAR Ansi, ULONG Size, PULONG Used, PCWCH Text, ULONG Length)
{
    ULONG i, n, Position = 0;

    for (i = 0; i < Length / sizeof(WCHAR); i++)
    {
        for (n = 0; n < (Text[i] < 0x80 ? 1 : AnsiFactor) && Position < Size; n++)
            Ansi[Position++] = Text[i] < 0x80 ? (CHAR)Text[i] : '?';
    }
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI NtCreateFile(PHANDLE Handle, ACCESS_MASK Access, POBJECT_ATTRIBUTES Attributes, PIO_STATUS_BLOCK Block, PLARGE_INTEGER Size,
                            ULONG FileAttributes, ULONG Share, ULONG Disposition, ULONG Options, PVOID Ea, ULONG EaLength)
{
    *Handle = FILE_HANDLE;
    Block->Information = FILE_OPENED;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI NtQueryInformationFile(HANDLE Handle, PIO_STATUS_BLOCK Block, PVOID Data, ULONG Length, FILE_INFORMATION_CLASS Class)
{
    memset(Data, 0, Length);
    ((PFILE_STANDARD_INFORMATION)Data)->EndOfFile.QuadPart = FILE_SIZE;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI NtReadFile(HANDLE Handle, HANDLE Event, PIO_APC_ROUTINE Apc, PVOID Context, PIO_STATUS_BLOCK Block, PVOID Data,
                          ULONG Length, PLARGE_INTEGER Offset, PULONG Key)
{
    Block->Information = 0;
    if (Offset->QuadPart >= FILE_SIZE)
        return STATUS_END_OF_FILE;
    Length = min(Length, FILE_SIZE - Offset->LowPart);
    memcpy(Data, File + Offset->LowPart, Length);
    Block->Information = Length;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI NtWriteFile(HANDLE Handle, HANDLE Event, PIO_APC_ROUTINE Apc, PVOID Context, PIO_STATUS_BLOCK Block, PVOID Data,
                           ULONG Length, PLARGE_INTEGER Offset, PULONG Key)
{
    Block->Information = Length;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI NtSetInformationFile(HANDLE Handle, PIO_STATUS_BLOCK Block, PVOID Data, ULONG Length, FILE_INFORMATION_CLASS Class)
{
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI NtFlushBuffersFile(HANDLE Handle, PIO_STATUS_BLOCK Block) { return STATUS_SUCCESS; }

/* A record as the service builds it: two names, a SID, two strings and data */
static ULONG BuildRecord(PCWSTR First, ULONG DataLength)
{
    PEVENTLOGRECORD Rec = (PEVENTLOGRECORD)Record;
    ULONG Used = sizeof(*Rec);

    memset(Record, 0, sizeof(Record));
    Rec->Reserved = LOGFILE_SIGNATURE;
    Rec->RecordNumber = 1;
    Rec->EventID = 77;
    Rec->NumStrings = 2;
    memcpy(Record + Used, L"Source\0PC", 20);
    Used = ROUND_UP(Used + 20, 8);
    Rec->UserSidOffset = Used;
    Rec->UserSidLength = 12;
    memset(Record + Used, 0x51, 12);
    Used += 12;
    Rec->StringOffset = Used;
    memcpy(Record + Used, First, (wcslen(First) + 1) * sizeof(WCHAR));
    Used += (wcslen(First) + 1) * sizeof(WCHAR);
    memcpy(Record + Used, L"two", 8);
    Used += 8;
    Rec->DataOffset = Used;
    Rec->DataLength = DataLength;
    memset(Record + Used, 0xDA, DataLength);
    Used = ROUND_UP(Used + DataLength, 4) + sizeof(ULONG);
    Rec->Length = Used;
    *(PULONG)(Record + Used - sizeof(ULONG)) = Used;
    return Used;
}

/* Puts Length bytes of Record at Start of a clean log, going on behind the header at the file end */
static VOID BuildLog(ULONG Start, ULONG Length, ULONG EndOffset)
{
    PEVENTLOGHEADER Header = (PEVENTLOGHEADER)File;
    EVENTLOGEOF Eof = EOFRecord;
    ULONG i;

    memset(File, 0, sizeof(File));
    Header->HeaderSize = Header->EndHeaderSize = sizeof(*Header);
    Header->Signature = LOGFILE_SIGNATURE;
    Header->MajorVersion = MAJORVER;
    Header->MinorVersion = MINORVER;
    Header->StartOffset = Eof.BeginRecord = Start;
    Header->EndOffset = Eof.EndRecord = EndOffset;
    Header->CurrentRecordNumber = Eof.CurrentRecordNumber = 2;
    Header->OldestRecordNumber = Eof.OldestRecordNumber = 1;
    Header->MaxSize = FILE_SIZE;
    for (i = 0; i < Length; i++)
        File[sizeof(*Header) + (Start - sizeof(*Header) + i) % RING] = Record[i];
    for (i = 0; i < sizeof(Eof); i++)
        File[sizeof(*Header) + (EndOffset - sizeof(*Header) + i) % RING] = ((PUCHAR)&Eof)[i];
}

static PLOGFILE OpenLog(const char *Case)
{
    UNICODE_STRING Name = {0};
    PLOGFILE Log = NULL;
    NTSTATUS Status;

    Largest = 0;
    Status = LogfCreate(&Log, NULL, &Name, 0, 0, FALSE, TRUE);
    HOST_CHECK_MSG(Status == STATUS_SUCCESS, "%s: open %lx", Case, (unsigned long)Status);
    HOST_CHECK_MSG(Largest <= 0x1000, "%s: a request for %llu bytes", Case, (unsigned long long)Largest);
    return Log;
}

/* Reads from the one record into a buffer of Size bytes; the bytes behind it must stay */
static NTSTATUS Read(const char *Case, PLOGFILE Log, PUCHAR Buffer, ULONG Size, PULONG Used, PULONG Needed, BOOLEAN Ansi)
{
    NTSTATUS Status;
    ULONG Number = 1, i;
    LONG Before = Blocks;

    memset(Buffer, GUARD, 0x2000);
    Status = LogfReadEvents(Log, EVENTLOG_SEEK_READ | EVENTLOG_FORWARDS_READ, &Number, Size, Buffer, Used, Needed, Ansi);
    for (i = Size; i < 0x2000 && Buffer[i] == GUARD; i++)
        ;
    HOST_CHECK_MSG(i == 0x2000, "%s: byte %u behind a buffer of %u was written", Case, i, Size);
    HOST_CHECK_MSG(Blocks == Before && Log->Lock.NumberActive == 0, "%s: a block or the lock is left", Case);
    return Status;
}

static UCHAR Output[0x2000];

static VOID CheckGood(const char *Case, ULONG Start, PCWSTR First, ULONG DataLength)
{
    PEVENTLOGRECORD Rec = (PEVENTLOGRECORD)Output;
    ULONG Length = BuildRecord(First, DataLength), Used, Needed, Size, Full, i;
    ULONG End = sizeof(EVENTLOGHEADER) + (Start - sizeof(EVENTLOGHEADER) + Length) % RING;
    PLOGFILE Log;
    NTSTATUS Status;

    BuildLog(Start, Length, End);
    Log = OpenLog(Case);
    HOST_CHECK_MSG(Read(Case, Log, Output, 0x1000, &Used, &Needed, FALSE) == STATUS_SUCCESS && Used == Length &&
                   memcmp(Output, Record, Length) == 0, "%s: the Unicode record", Case);
    HOST_CHECK_MSG(Read(Case, Log, Output, 0x1000, &Full, &Needed, TRUE) == STATUS_SUCCESS, "%s: the ANSI record", Case);
    HOST_CHECK_MSG(Rec->Length == Full && *(PULONG)(Output + Full - sizeof(ULONG)) == Full && Full % 4 == 0,
                   "%s: length %u", Case, Rec->Length);
    HOST_CHECK_MSG(Rec->Reserved == LOGFILE_SIGNATURE && Rec->RecordNumber == 1 && Rec->EventID == 77 && Rec->NumStrings == 2,
                   "%s: fields", Case);
    HOST_CHECK_MSG(memcmp(Output + sizeof(*Rec), "Source\0PC", 10) == 0, "%s: names", Case);
    HOST_CHECK_MSG(Rec->UserSidOffset % 8 == 0 && Rec->UserSidLength == 12 && memcmp(Output + Rec->UserSidOffset, Record + 80, 12) == 0,
                   "%s: SID", Case);
    HOST_CHECK_MSG(memcmp(Output + Rec->DataOffset - 4, "two", 4) == 0, "%s: last string", Case);
    HOST_CHECK_MSG(Rec->DataLength == DataLength, "%s: data length", Case);
    for (i = 0; i < DataLength && Output[Rec->DataOffset + i] == 0xDA; i++)
        ;
    HOST_CHECK_MSG(i == DataLength, "%s: data", Case);

    HOST_CHECK_MSG(AnsiFactor == 1 || Full > Length, "%s: not longer than the Unicode record", Case);

    /* Every smaller buffer asks for more, until the size asked for is enough */
    for (Size = 0; Size < max(Full, Length); Size++)
    {
        Status = Read(Case, Log, Output, Size, &Used, &Needed, TRUE);
        HOST_CHECK_MSG(Status == STATUS_BUFFER_TOO_SMALL && Used == 0 && Needed == (Size < Length ? Length : Full),
                       "%s: %u bytes: status %lx, needs %u", Case, Size, (unsigned long)Status, Needed);
    }
    HOST_CHECK_MSG(Read(Case, Log, Output, Size, &Used, &Needed, TRUE) == STATUS_SUCCESS && Used == Full, "%s: the exact size", Case);
    LogfClose(Log, TRUE);
    HOST_CHECK_MSG(Blocks == 0, "%s: %d blocks left", Case, (int)Blocks);
}

/* One damaged field: the ANSI read fails, the log stays usable */
static VOID CheckDamaged(const char *Case, ULONG Field, ULONG Size, ULONG Value)
{
    ULONG Length = BuildRecord(L"one", 20), Used, Needed;
    PLOGFILE Log;
    NTSTATUS Status;

    memcpy(Record + Field, &Value, Size);
    BuildLog(sizeof(EVENTLOGHEADER), Length, sizeof(EVENTLOGHEADER) + Length);
    Log = OpenLog(Case);
    Status = Read(Case, Log, Output, 0x1000, &Used, &Needed, TRUE);
    HOST_CHECK_MSG(Status == STATUS_EVENTLOG_FILE_CORRUPT && Used == 0, "%s: status %lx", Case, (unsigned long)Status);
    Status = Read(Case, Log, Output, 0x1000, &Used, &Needed, FALSE);
    HOST_CHECK_MSG(Status == STATUS_SUCCESS && Used == Length, "%s: Unicode status %lx", Case, (unsigned long)Status);
    LogfClose(Log, TRUE);
    HOST_CHECK_MSG(Blocks == 0, "%s: %d blocks left", Case, (int)Blocks);
}

/* A record length that no file can hold: the log opens without the record, as for any other broken one */
static VOID CheckLength(const char *Case, ULONG Value)
{
    ULONG Length = BuildRecord(L"one", 20), Used, Needed;
    PLOGFILE Log;
    NTSTATUS Status;

    ((PEVENTLOGRECORD)Record)->Length = Value;
    BuildLog(sizeof(EVENTLOGHEADER), Length, sizeof(EVENTLOGHEADER) + Length);
    Log = OpenLog(Case);
    Status = Read(Case, Log, Output, 0x1000, &Used, &Needed, TRUE);
    HOST_CHECK_MSG(Status == STATUS_INVALID_PARAMETER, "%s: status %lx", Case, (unsigned long)Status);
    LogfClose(Log, TRUE);
    HOST_CHECK_MSG(Blocks == 0, "%s: %d blocks left", Case, (int)Blocks);
}

/* The length in the file changes after the log was opened */
static VOID CheckChanged(const char *Case, ULONG Value, NTSTATUS Expected)
{
    ULONG Length = BuildRecord(L"one", 20), Used, Needed, i;
    UNICODE_STRING Name = {0};
    PLOGFILE Log;
    NTSTATUS Status;

    BuildLog(sizeof(EVENTLOGHEADER), Length, sizeof(EVENTLOGHEADER) + Length);
    Log = OpenLog(Case);
    *(PULONG)(File + sizeof(EVENTLOGHEADER)) = Value;
    for (i = 0; i < 2; i++)
    {
        Status = Read(Case, Log, Output, 0x1000, &Used, &Needed, i != 0);
        HOST_CHECK_MSG(Status == Expected && Used == 0, "%s: status %lx", Case, (unsigned long)Status);
    }
    if (Expected == STATUS_EVENTLOG_FILE_CORRUPT)
    {
        Largest = 0;
        Status = LogfBackupFile(Log, &Name);
        HOST_CHECK_MSG(Status == Expected && Largest <= 0x1000, "%s: backup status %lx", Case, (unsigned long)Status);
    }
    LogfClose(Log, TRUE);
}

#define FIELD(f) FIELD_OFFSET(EVENTLOGRECORD, f), sizeof(((PEVENTLOGRECORD)0)->f)

int main(void)
{
    WCHAR Wide[51] = {0};
    ULONG Length, i, Used, Needed, DataOffset;
    PLOGFILE Log;

    LogfListInitialize();

    CheckGood("good", sizeof(EVENTLOGHEADER), L"one", 20);
    CheckGood("no data", sizeof(EVENTLOGHEADER), L"", 0);
    for (i = 1; i < 9; i++)
        CheckGood("any data length", sizeof(EVENTLOGHEADER), L"one", i);
    AnsiFactor = 3;
    for (i = 0; i < 50; i++)
        Wide[i] = 0x3042;
    CheckGood("longer in ANSI", sizeof(EVENTLOGHEADER), Wide, 20);
    AnsiFactor = 1;
    Length = BuildRecord(L"one", 20);
    for (i = sizeof(EVENTLOGRECORD); i <= Length + 8; i += 4)
        CheckGood("around the file end", FILE_SIZE - i, L"one", 20);

    Length = BuildRecord(L"one", 20);
    DataOffset = ((PEVENTLOGRECORD)Record)->DataOffset;
    CheckDamaged("data length past the record", FIELD(DataLength), Length - 4 - DataOffset + 1);
    CheckDamaged("huge data length", FIELD(DataLength), 0xFFFFFFFF);
    CheckDamaged("data offset past the record", FIELD(DataOffset), Length);
    CheckDamaged("huge data offset", FIELD(DataOffset), 0xFFFFFFF0);
    CheckDamaged("SID length past the record", FIELD(UserSidLength), Length);
    CheckDamaged("huge SID length", FIELD(UserSidLength), 0xFFFFFFF0);
    CheckDamaged("huge SID offset", FIELD(UserSidOffset), 0xFFFFFFF8);
    CheckDamaged("string offset past the record", FIELD(StringOffset), Length + 2);
    CheckDamaged("string offset at the last length", FIELD(StringOffset), Length - 4);
    CheckDamaged("huge string offset", FIELD(StringOffset), 0xFFFFFFFE);
    CheckDamaged("too many strings", FIELD(NumStrings), 0xFFFF);
    CheckDamaged("string without an end", FIELD(StringOffset), DataOffset);

    /* No null up to the end of the record: the first name, then the second one */
    for (i = 0; i < 2; i++)
    {
        Length = BuildRecord(L"one", 20);
        memset(Record + sizeof(EVENTLOGRECORD) + i * 14, 0x41, Length - 4 - sizeof(EVENTLOGRECORD) - i * 14);
        ((PEVENTLOGRECORD)Record)->NumStrings = 0;
        BuildLog(sizeof(EVENTLOGHEADER), Length, sizeof(EVENTLOGHEADER) + Length);
        Log = OpenLog("name without an end");
        HOST_CHECK(Read("name without an end", Log, Output, 0x1000, &Used, &Needed, TRUE) == STATUS_EVENTLOG_FILE_CORRUPT);
        LogfClose(Log, TRUE);
    }

    /* Nothing behind the fixed fields: the last one of them is the length at the end */
    memset(Record, 0, sizeof(Record));
    ((PEVENTLOGRECORD)Record)->Reserved = LOGFILE_SIGNATURE;
    ((PEVENTLOGRECORD)Record)->RecordNumber = 1;
    ((PEVENTLOGRECORD)Record)->Length = ((PEVENTLOGRECORD)Record)->DataOffset = sizeof(EVENTLOGRECORD);
    BuildLog(sizeof(EVENTLOGHEADER), sizeof(EVENTLOGRECORD), sizeof(EVENTLOGHEADER) + sizeof(EVENTLOGRECORD));
    Log = OpenLog("smallest record");
    HOST_CHECK(Read("smallest record", Log, Output, 0x1000, &Used, &Needed, TRUE) == STATUS_EVENTLOG_FILE_CORRUPT);
    LogfClose(Log, TRUE);

    CheckLength("huge length", 0xFFFFFFF0);
    CheckLength("largest length", 0xFFFFFFFF);
    CheckLength("one more than the file holds", RING + 1);
    CheckLength("shorter than its fields", sizeof(EVENTLOGRECORD) - 1);
    CheckLength("length not repeated", 0x8000);

    /* A record as long as the whole ring leads to itself again */
    Length = BuildRecord(L"one", 20);
    ((PEVENTLOGRECORD)Record)->Length = RING;
    BuildLog(0x1000, Length, 0x2000);
    *(PULONG)(File + 0x1000 - sizeof(ULONG)) = RING;
    Log = OpenLog("record around the whole file");
    HOST_CHECK(Log->LogFile.OffsetInfoNext == 1);
    LogfClose(Log, TRUE);

    CheckChanged("changed to a huge length", 0xFFFFFFF0, STATUS_EVENTLOG_FILE_CORRUPT);
    CheckChanged("changed to no length", 0, STATUS_EVENTLOG_FILE_CORRUPT);
    CheckChanged("changed to a longer length", 0x8000, STATUS_BUFFER_TOO_SMALL);
    HOST_CHECK(Blocks == 0);
    return HOST_CHECK_DONE();
}
