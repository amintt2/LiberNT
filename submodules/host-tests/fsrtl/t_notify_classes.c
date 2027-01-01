/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The layouts of the three directory notification classes
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "ntos/fsrtl/dirnotify.c"
#include <hostrt.h>
#include <hostcheck.h>

#define CONTEXT ((PVOID)0x2000)
#define OLD_REQUEST 0

static DEVICE_OBJECT Device;
static FILE_OBJECT File;
static PNOTIFY_SYNC Sync;
static LIST_ENTRY List;
/* Keeps the requests reachable for the leak check */
static PIRP Requests[64];
static ULONG RequestCount;

typedef struct _REQUEST
{
    IO_STATUS_BLOCK Iosb;
    DECLSPEC_ALIGN(8) UCHAR Buffer[512];
} REQUEST, *PREQUEST;

static
VOID
Watch(PREQUEST Request, ULONG Class, ULONG Length)
{
    static WCHAR Root[] = L"\\";
    PIO_STACK_LOCATION Stack;
    STRING Name;
    PIRP Irp;

    RtlZeroMemory(Request, sizeof(*Request));
    RtlFillMemory(Request->Buffer, sizeof(Request->Buffer), 0xcc);
    Request->Iosb.Status = STATUS_PENDING;
    Name.Buffer = (PCHAR)Root;
    Name.Length = Name.MaximumLength = sizeof(WCHAR);
    Irp = HostAllocateIrp(1);
    Requests[RequestCount++] = Irp;
    Irp->AssociatedIrp.SystemBuffer = Request->Buffer;
    Irp->UserIosb = &Request->Iosb;
    Stack = IoGetCurrentIrpStackLocation(Irp);
    Stack->DeviceObject = &Device;
    Stack->FileObject = &File;
    Stack->MajorFunction = IRP_MJ_DIRECTORY_CONTROL;
    Stack->MinorFunction = IRP_MN_NOTIFY_CHANGE_DIRECTORY;
    Stack->Parameters.NotifyDirectory.Length = Length;
    if (Class != OLD_REQUEST)
    {
        Stack->MinorFunction = IRP_MN_NOTIFY_CHANGE_DIRECTORY_EX;
        Stack->Parameters.NotifyDirectoryEx.DirectoryNotifyInformationClass = (DIRECTORY_NOTIFY_INFORMATION_CLASS)Class;
    }
    FsRtlNotifyFullChangeDirectory(Sync, &List, CONTEXT, &Name, FALSE, FALSE, FILE_NOTIFY_CHANGE_FILE_NAME, Irp, NULL,
                                   NULL);
}

static
VOID
Report(PWSTR Target, ULONG Action, BOOLEAN Detailed)
{
    FILE_NOTIFY_EXTENDED_INFORMATION Details;
    STRING Name;

    RtlZeroMemory(&Details, sizeof(Details));
    Details.CreationTime.QuadPart = 1;
    Details.LastModificationTime.QuadPart = 2;
    Details.LastChangeTime.QuadPart = 3;
    Details.LastAccessTime.QuadPart = 4;
    Details.AllocatedLength.QuadPart = 4096;
    Details.FileSize.QuadPart = 5;
    Details.FileAttributes = FILE_ATTRIBUTE_ARCHIVE;
    Details.EaSize = 6;
    Details.FileId.QuadPart = 7;
    Details.ParentFileId.QuadPart = 8;
    Name.Buffer = (PCHAR)Target;
    for (Name.Length = 0; Target[Name.Length / sizeof(WCHAR)]; Name.Length += sizeof(WCHAR))
        NOTHING;
    Name.MaximumLength = Name.Length;
    if (Detailed)
    {
        LntNotifyReportDetailedChange(Sync, &List, &Name, sizeof(WCHAR), FILE_NOTIFY_CHANGE_FILE_NAME, Action,
                                      &Details);
    }
    else
    {
        FsRtlNotifyFullReportChange(Sync, &List, &Name, sizeof(WCHAR), NULL, NULL, FILE_NOTIFY_CHANGE_FILE_NAME,
                                    Action, NULL);
    }
}

static
VOID
CheckDetails(PFILE_NOTIFY_EXTENDED_INFORMATION Entry, ULONG Class, ULONG Action, WCHAR Letter)
{
    PFILE_NOTIFY_FULL_INFORMATION Full = (PFILE_NOTIFY_FULL_INFORMATION)Entry;

    HOST_CHECK(((ULONG_PTR)Entry & 7) == 0);
    HOST_CHECK(Entry->Action == Action);
    HOST_CHECK(Entry->CreationTime.QuadPart == 1 && Entry->LastModificationTime.QuadPart == 2);
    HOST_CHECK(Entry->LastChangeTime.QuadPart == 3 && Entry->LastAccessTime.QuadPart == 4);
    HOST_CHECK(Entry->AllocatedLength.QuadPart == 4096 && Entry->FileSize.QuadPart == 5);
    HOST_CHECK(Entry->FileAttributes == FILE_ATTRIBUTE_ARCHIVE && Entry->EaSize == 6);
    HOST_CHECK(Entry->FileId.QuadPart == 7 && Entry->ParentFileId.QuadPart == 8);
    HOST_CHECK(Entry->FileName[0] == Letter);
    if (Class == DirectoryNotifyExtendedInformation)
        HOST_CHECK(Entry->FileNameLength == sizeof(WCHAR));
    else
        HOST_CHECK(Full->FileNameLength == sizeof(WCHAR) && Full->FileNameFlags == FILE_NAME_FLAGS_UNSPECIFIED &&
                   Full->Reserved == 0);
}

/* The gap before the second gathered entry must be zero, whatever the pool held */
static
VOID
CheckGap(ULONG Class)
{
    const ULONG Head = (Class == DirectoryNotifyInformation) ?
        FIELD_OFFSET(FILE_NOTIFY_INFORMATION, FileName) : FIELD_OFFSET(FILE_NOTIFY_EXTENDED_INFORMATION, FileName);
    const ULONG End = Head + sizeof(WCHAR);
    PNOTIFY_CHANGE Notify;
    REQUEST Request;
    ULONG Next, i;

    Watch(&Request, Class, sizeof(Request.Buffer));
    Report(L"\\a", FILE_ACTION_ADDED, TRUE);
    Report(L"\\b", FILE_ACTION_ADDED, TRUE);
    Notify = CONTAINING_RECORD(List.Flink, NOTIFY_CHANGE, NotifyList);
    HOST_CHECK(Notify->DataLength == End);
    RtlFillMemory((PUCHAR)Notify->Buffer + End, Notify->ThisBufferLength - End, 0xaa);
    Report(L"\\c", FILE_ACTION_ADDED, TRUE);
    Watch(&Request, Class, sizeof(Request.Buffer));
    HOST_CHECK(Request.Iosb.Status == STATUS_SUCCESS);
    Next = ((PFILE_NOTIFY_INFORMATION)Request.Buffer)->NextEntryOffset;
    HOST_CHECK(Next > End && Request.Iosb.Information == Next + End);
    for (i = End; i < Next; i++)
        HOST_CHECK(Request.Buffer[i] == 0);
}

/* A rename is gathered in the layout of the request that waits first, whatever was queued after it */
static
VOID
CheckMixedRename(ULONG FirstClass, ULONG SecondClass, BOOLEAN Cancel)
{
    REQUEST First, Second;
    PFILE_NOTIFY_INFORMATION Entry;
    ULONG i;

    Watch(&First, FirstClass, sizeof(First.Buffer));
    Watch(&Second, SecondClass, sizeof(Second.Buffer));
    if (Cancel)
    {
        IoCancelIrp(Requests[RequestCount - 1]);
        HOST_CHECK(Second.Iosb.Status == STATUS_CANCELLED);
    }
    Report(L"\\a", FILE_ACTION_RENAMED_OLD_NAME, TRUE);
    Report(L"\\b", FILE_ACTION_RENAMED_NEW_NAME, TRUE);
    HOST_CHECK(First.Iosb.Status == STATUS_SUCCESS);
    Entry = (PFILE_NOTIFY_INFORMATION)First.Buffer;
    for (i = 0; i < 2; i++)
    {
        HOST_CHECK(Entry->Action == (i ? FILE_ACTION_RENAMED_NEW_NAME : FILE_ACTION_RENAMED_OLD_NAME));
        if (FirstClass == DirectoryNotifyInformation)
            HOST_CHECK(Entry->FileNameLength == sizeof(WCHAR) && Entry->FileName[0] == L'a' + i);
        else
            CheckDetails((PFILE_NOTIFY_EXTENDED_INFORMATION)Entry, FirstClass, Entry->Action, (WCHAR)(L'a' + i));
        HOST_CHECK(i ? Entry->NextEntryOffset == 0 : Entry->NextEntryOffset != 0);
        Entry = (PFILE_NOTIFY_INFORMATION)((PUCHAR)Entry + Entry->NextEntryOffset);
    }

    /* The second request still waits for the next change, unless it was cancelled */
    if (!Cancel)
    {
        HOST_CHECK(Second.Iosb.Status == STATUS_PENDING);
        Report(L"\\c", FILE_ACTION_ADDED, TRUE);
        HOST_CHECK(Second.Iosb.Status == STATUS_SUCCESS);
    }
}

int
main(VOID)
{
    const ULONG Head = FIELD_OFFSET(FILE_NOTIFY_EXTENDED_INFORMATION, FileName);
    const ULONG Small = FIELD_OFFSET(FILE_NOTIFY_INFORMATION, FileName) + sizeof(WCHAR);
    PFILE_NOTIFY_EXTENDED_INFORMATION Entry;
    PFILE_NOTIFY_INFORMATION Plain;
    REQUEST First, Second;
    ULONG Class;

    InitializeListHead(&List);
    File.FsContext = (PVOID)0x1000;
    FsRtlNotifyInitializeSync(&Sync);

    /* The old request and the plain class of the new one give the same */
    for (Class = OLD_REQUEST; Class <= DirectoryNotifyInformation; Class++)
    {
        Watch(&First, Class, sizeof(First.Buffer));
        Report(L"\\a", FILE_ACTION_ADDED, (BOOLEAN)Class);
        Plain = (PFILE_NOTIFY_INFORMATION)First.Buffer;
        HOST_CHECK(First.Iosb.Status == STATUS_SUCCESS && First.Iosb.Information == Small);
        HOST_CHECK(Plain->Action == FILE_ACTION_ADDED && Plain->FileNameLength == sizeof(WCHAR));
        HOST_CHECK(Plain->NextEntryOffset == 0 && Plain->FileName[0] == L'a');
    }

    for (Class = DirectoryNotifyExtendedInformation; Class <= DirectoryNotifyFullInformation; Class++)
    {
        Entry = (PFILE_NOTIFY_EXTENDED_INFORMATION)First.Buffer;
        Watch(&First, Class, sizeof(First.Buffer));
        Report(L"\\a", FILE_ACTION_ADDED, TRUE);
        HOST_CHECK(First.Iosb.Status == STATUS_SUCCESS && First.Iosb.Information == Head + sizeof(WCHAR));
        HOST_CHECK(Entry->NextEntryOffset == 0);
        CheckDetails(Entry, Class, FILE_ACTION_ADDED, L'a');

        /* A rename comes as one pair, the second entry aligned for its 64-bit members */
        Watch(&First, Class, sizeof(First.Buffer));
        Report(L"\\b", FILE_ACTION_RENAMED_OLD_NAME, TRUE);
        HOST_CHECK(First.Iosb.Status == STATUS_PENDING);
        Report(L"\\c", FILE_ACTION_RENAMED_NEW_NAME, TRUE);
        HOST_CHECK(First.Iosb.Status == STATUS_SUCCESS);
        HOST_CHECK(Entry->NextEntryOffset == ALIGN_UP_BY(Head + sizeof(WCHAR), 8));
        HOST_CHECK(First.Iosb.Information == Entry->NextEntryOffset + Head + sizeof(WCHAR));
        CheckDetails(Entry, Class, FILE_ACTION_RENAMED_OLD_NAME, L'b');
        Entry = (PFILE_NOTIFY_EXTENDED_INFORMATION)(First.Buffer + Entry->NextEntryOffset);
        HOST_CHECK(Entry->NextEntryOffset == 0);
        CheckDetails(Entry, Class, FILE_ACTION_RENAMED_NEW_NAME, L'c');

        /* A change that cannot be described, or does not fit, sends the watcher to look for itself */
        Watch(&First, Class, sizeof(First.Buffer));
        Report(L"\\d", FILE_ACTION_ADDED, FALSE);
        HOST_CHECK(First.Iosb.Status == STATUS_NOTIFY_ENUM_DIR && First.Iosb.Information == 0);
        Watch(&First, Class, Head);
        Report(L"\\d", FILE_ACTION_ADDED, TRUE);
        HOST_CHECK(First.Iosb.Status == STATUS_NOTIFY_ENUM_DIR && First.Iosb.Information == 0);

        /* What was gathered for one class is not given to a request for another */
        Report(L"\\e", FILE_ACTION_ADDED, TRUE);
        Watch(&First, OLD_REQUEST, sizeof(First.Buffer));
        HOST_CHECK(First.Iosb.Status == STATUS_NOTIFY_ENUM_DIR && First.Iosb.Information == 0);
        Watch(&First, OLD_REQUEST, sizeof(First.Buffer));
        Watch(&Second, Class, sizeof(Second.Buffer));
        Report(L"\\f", FILE_ACTION_ADDED, TRUE);
        HOST_CHECK(First.Iosb.Status == STATUS_SUCCESS && First.Iosb.Information == Small);
        HOST_CHECK(Second.Iosb.Status == STATUS_PENDING);
        Report(L"\\g", FILE_ACTION_ADDED, TRUE);
        HOST_CHECK(Second.Iosb.Status == STATUS_SUCCESS);
        CheckDetails((PFILE_NOTIFY_EXTENDED_INFORMATION)Second.Buffer, Class, FILE_ACTION_ADDED, L'g');
    }

    for (Class = DirectoryNotifyInformation; Class <= DirectoryNotifyFullInformation; Class++)
    {
        FsRtlNotifyCleanup(Sync, &List, CONTEXT);
        CheckGap(Class);
    }

    for (Class = FALSE; Class <= TRUE; Class++)
    {
        FsRtlNotifyCleanup(Sync, &List, CONTEXT);
        CheckMixedRename(DirectoryNotifyInformation, DirectoryNotifyExtendedInformation, (BOOLEAN)Class);
        FsRtlNotifyCleanup(Sync, &List, CONTEXT);
        CheckMixedRename(DirectoryNotifyFullInformation, DirectoryNotifyInformation, (BOOLEAN)Class);
    }

    FsRtlNotifyCleanup(Sync, &List, CONTEXT);
    HOST_CHECK(IsListEmpty(&List));
    FsRtlNotifyUninitializeSync(&Sync);
    return HOST_CHECK_DONE();
}
