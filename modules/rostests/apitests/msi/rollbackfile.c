/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     A failed installation does not lose the contents of a file that was there before
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "package.h"

#include <aclapi.h>
#include <sddl.h>
#include <winternl.h>

/* The names of the NDK collide with those of this file */
NTSYSAPI PVOID NTAPI RtlImageDirectoryEntryToData(PVOID Base, BOOLEAN MappedAsImage, USHORT Directory, PULONG Size);
#include <apitest_iathook.h>

#define FAILING_PRODUCT L"{5B9D2F60-41C7-4E8A-B6A3-17D0C95E3A10}"
#define REPAIR_PRODUCT L"{5B9D2F60-41C7-4E8A-B6A3-17D0C95E3A30}"
#define CABINET_PRODUCT L"{5B9D2F60-41C7-4E8A-B6A3-17D0C95E3A40}"
#define PATCH_PRODUCT L"{5B9D2F60-41C7-4E8A-B6A3-17D0C95E3A50}"
#define COMPLETE_PRODUCT L"{5B9D2F60-41C7-4E8A-B6A3-17D0C95E3A20}"

#define FILE_TABLES(Product) \
    PACKAGE_BASE_TABLES(L"msi_apitest rollbackfile", Product), \
    PACKAGE_COMPONENT(L"old", L"{5B9D2F60-41C7-4E8A-B6A3-17D0C95E3A01}", L"old.txt"), \
    PACKAGE_COMPONENT(L"new", L"{5B9D2F60-41C7-4E8A-B6A3-17D0C95E3A02}", L"new.txt"), \
    PACKAGE_FILE(L"old.txt", L"old", L"1"), \
    PACKAGE_FILE(L"new.txt", L"new", L"2"), \
    PACKAGE_ACTION(L"RemoveFiles", L"540"), \
    PACKAGE_ACTION(L"InstallFiles", L"570")

/* The source of the last file does not exist, so the installation fails after old.txt was replaced */
static const PCWSTR FailingQueries[] =
{
    FILE_TABLES(FAILING_PRODUCT),
    PACKAGE_COMPONENT(L"absent", L"{5B9D2F60-41C7-4E8A-B6A3-17D0C95E3A03}", L"absent.txt"),
    PACKAGE_FILE(L"absent.txt", L"absent", L"3"),
};

static const PCWSTR CompleteQueries[] =
{
    FILE_TABLES(COMPLETE_PRODUCT),
};

/* The files are replaced without an error before the installation or repair fails */
#define LATE_FAILURE \
    PACKAGE_ACTION(L"InstallExecute", L"650"), \
    L"CREATE TABLE `CustomAction` (`Action` CHAR(72) NOT NULL, `Type` SHORT NOT NULL, `Source` CHAR(72), `Target` CHAR(255) PRIMARY KEY `Action`)", \
    L"INSERT INTO `CustomAction` (`Action`, `Type`, `Source`, `Target`) VALUES ('Fail', 19, '', 'expected failure')", \
    L"INSERT INTO `InstallExecuteSequence` (`Action`, `Condition`, `Sequence`) VALUES ('Fail', 'FAILLATE', 660)"

static const PCWSTR RepairQueries[] =
{
    FILE_TABLES(REPAIR_PRODUCT),
    LATE_FAILURE,
};

static const PCWSTR CabinetQueries[] =
{
    PACKAGE_BASE_TABLES(L"msi_apitest rollbackfile", CABINET_PRODUCT),
    PACKAGE_COMPONENT(L"old", L"{5B9D2F60-41C7-4E8A-B6A3-17D0C95E3A04}", L"old.txt"),
    L"INSERT INTO `File` (`File`, `Component_`, `FileName`, `FileSize`, `Version`, `Language`, `Attributes`, `Sequence`) VALUES ('old.txt', 'old', 'old.txt', 4, '', '', 16384, 10)",
    L"INSERT INTO `Media` (`DiskId`, `LastSequence`, `DiskPrompt`, `Cabinet`, `VolumeLabel`, `Source`) VALUES (2, 19, '', 'old.cab', 'DISK2', '')",
    PACKAGE_ACTION(L"RemoveFiles", L"540"),
    PACKAGE_ACTION(L"InstallFiles", L"570"),
    LATE_FAILURE,
};

/* No InstallFiles: the files are there already and are only patched, with the files of the same names in the cabinet */
#define PATCH_TABLES(CabinetName) \
    PACKAGE_BASE_TABLES(L"msi_apitest rollbackfile", PATCH_PRODUCT), \
    PACKAGE_COMPONENT(L"old", L"{5B9D2F60-41C7-4E8A-B6A3-17D0C95E3A05}", L"old.txt"), \
    PACKAGE_COMPONENT(L"new", L"{5B9D2F60-41C7-4E8A-B6A3-17D0C95E3A06}", L"new.txt"), \
    PACKAGE_FILE(L"old.txt", L"old", L"1"), \
    PACKAGE_FILE(L"new.txt", L"new", L"2"), \
    L"INSERT INTO `Media` (`DiskId`, `LastSequence`, `DiskPrompt`, `Cabinet`, `VolumeLabel`, `Source`) VALUES (2, 19, '', '" CabinetName L"', 'DISK2', '')", \
    L"CREATE TABLE `Patch` (`File_` CHAR(72) NOT NULL, `Sequence` LONG NOT NULL, `PatchSize` LONG NOT NULL, `Attributes` SHORT NOT NULL, `Header` OBJECT, `StreamRef_` CHAR(72) PRIMARY KEY `File_`, `Sequence`)", \
    PACKAGE_ACTION(L"PatchFiles", L"580"), \
    LATE_FAILURE

#define PATCH_ROW(File, Sequence, Attributes) \
    L"INSERT INTO `Patch` (`File_`, `Sequence`, `PatchSize`, `Attributes`) VALUES ('" File L"', " Sequence L", 4, " Attributes L")"

static const PCWSTR PatchQueries[] = { PATCH_TABLES(L"old.cab"), PATCH_ROW(L"old.txt", L"10", L"0") };
static const PCWSTR OptionalQueries[] = { PATCH_TABLES(L"old.cab"), PATCH_ROW(L"old.txt", L"10", L"1") };
static const PCWSTR TwoFilesQueries[] =
{
    PATCH_TABLES(L"two.cab"), PATCH_ROW(L"old.txt", L"10", L"0"), PATCH_ROW(L"new.txt", L"11", L"0")
};
static const PCWSTR MixedQueries[] =
{
    PATCH_TABLES(L"two.cab"), PATCH_ROW(L"old.txt", L"10", L"0"), PATCH_ROW(L"new.txt", L"11", L"1")
};
static const PCWSTR TwiceQueries[] =
{
    PATCH_TABLES(L"twice.cab"), PATCH_ROW(L"old.txt", L"10", L"0"), PATCH_ROW(L"old.txt", L"11", L"0")
};

/* A cabinet without compression that holds old.txt with the text "pack" */
static const BYTE Cabinet[] =
{
    'M', 'S', 'C', 'F', 0, 0, 0, 0, 80, 0, 0, 0, 0, 0, 0, 0, 44, 0, 0, 0, 0, 0, 0, 0,
    3, 1, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0,             /* version 1.3, one folder, one file */
    68, 0, 0, 0, 1, 0, 0, 0,                        /* the folder has one data block */
    4, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x21, 0x5c, 0, 0, 0x20, 0,
    'o', 'l', 'd', '.', 't', 'x', 't', 0,
    0, 0, 0, 0, 4, 0, 4, 0, 'p', 'a', 'c', 'k',     /* no checksum */
};
C_ASSERT(sizeof(Cabinet) == 80);

/* The same with two files. The name of the second one starts at byte 84. */
static const BYTE TwoFilesCabinet[] =
{
    'M', 'S', 'C', 'F', 0, 0, 0, 0, 108, 0, 0, 0, 0, 0, 0, 0, 44, 0, 0, 0, 0, 0, 0, 0,
    3, 1, 1, 0, 2, 0, 0, 0, 0, 0, 0, 0,
    92, 0, 0, 0, 1, 0, 0, 0,
    4, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x21, 0x5c, 0, 0, 0x20, 0,
    'o', 'l', 'd', '.', 't', 'x', 't', 0,
    4, 0, 0, 0, 4, 0, 0, 0, 0, 0, 0x21, 0x5c, 0, 0, 0x20, 0,
    'n', 'e', 'w', '.', 't', 'x', 't', 0,
    0, 0, 0, 0, 8, 0, 8, 0, 'p', 'a', 'c', 'k', 'p', 'a', 'c', 'k',
};
C_ASSERT(sizeof(TwoFilesCabinet) == 108);

static WCHAR Root[MAX_PATH], App[MAX_PATH], OldFile[MAX_PATH], NewFile[MAX_PATH];
static BOOL Replaced, LockWhenReplaced, CheckRights;

/* Takes the place of the operations for the next start, so that nothing is left for the real one */
static BOOL (WINAPI *RealMoveFileEx)(LPCWSTR From, LPCWSTR To, DWORD Flags);
static struct
{
    WCHAR From[MAX_PATH], To[MAX_PATH];
    DWORD Flags;
} Queue[8];
static UINT QueueLength, DelayedCalls, FailedCall, Patched;
static BOOL FailReplace, HoldStaged;
static HANDLE Held[_countof(Queue)];

static BOOL WINAPI
QueueMoveFileEx(LPCWSTR From, LPCWSTR To, DWORD Flags)
{
    if (!(Flags & MOVEFILE_DELAY_UNTIL_REBOOT))
    {
        if (FailReplace && To && !_wcsicmp(To, OldFile))
        {
            SetLastError(ERROR_DISK_FULL);
            return FALSE;
        }
        return RealMoveFileEx(From, To, Flags);
    }
    if (DelayedCalls++ == FailedCall || QueueLength == _countof(Queue))
    {
        SetLastError(ERROR_NO_SYSTEM_RESOURCES);
        return FALSE;
    }
    StringCchCopyW(Queue[QueueLength].From, MAX_PATH, From);
    StringCchCopyW(Queue[QueueLength].To, MAX_PATH, To ? To : L"");
    Queue[QueueLength++].Flags = Flags & ~MOVEFILE_DELAY_UNTIL_REBOOT;
    return TRUE;
}

/* Does what the next start would do */
static void
RunQueue(void)
{
    UINT i;

    for (i = 0; i < QueueLength; i++)
    {
        if (Queue[i].To[0])
            ok(RealMoveFileEx(Queue[i].From, Queue[i].To, Queue[i].Flags), "%u: error %lu\n", i, GetLastError());
        else
            ok(DeleteFileW(Queue[i].From), "%u: error %lu\n", i, GetLastError());
    }
    QueueLength = 0;
}

/* The folder gives a file other rights than these */
#define FILE_RIGHTS L"D:P(A;;FA;;;SY)(A;;FA;;;BA)(A;;FR;;;AU)"
#define OTHER_RIGHTS L"D:P(A;;FA;;;SY)(A;;FA;;;BA)(A;;FA;;;WD)"

static BOOL
HasText(PCWSTR Path, PCSTR Text)
{
    CHAR Data[16] = "";
    DWORD Read = 0;
    HANDLE File = CreateFileW(Path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                              OPEN_EXISTING, 0, NULL);

    if (File == INVALID_HANDLE_VALUE)
        return FALSE;
    ReadFile(File, Data, sizeof(Data) - 1, &Read, NULL);
    CloseHandle(File);
    return !strcmp(Data, Text);
}

/* Denies everyone the given access. RestoreAccess takes the rule back. */
static PSECURITY_DESCRIPTOR SavedDescriptor;
static PACL SavedAcl;

static DWORD
DenyAccess(PWSTR Path, DWORD Access)
{
    BYTE Sid[SECURITY_MAX_SID_SIZE];
    DWORD Size = sizeof(Sid), Error;
    EXPLICIT_ACCESSW Rule;
    PACL NewAcl;

    if (!CreateWellKnownSid(WinWorldSid, NULL, Sid, &Size))
        return GetLastError();
    Error = GetNamedSecurityInfoW(Path, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, NULL, NULL, &SavedAcl, NULL,
                                  &SavedDescriptor);
    if (Error)
        return Error;
    ZeroMemory(&Rule, sizeof(Rule));
    Rule.grfAccessPermissions = Access;
    Rule.grfAccessMode = DENY_ACCESS;
    Rule.grfInheritance = NO_INHERITANCE;
    Rule.Trustee.TrusteeForm = TRUSTEE_IS_SID;
    Rule.Trustee.TrusteeType = TRUSTEE_IS_WELL_KNOWN_GROUP;
    Rule.Trustee.ptstrName = (PWSTR)Sid;
    Error = SetEntriesInAclW(1, &Rule, SavedAcl, &NewAcl);
    if (!Error)
    {
        Error = SetNamedSecurityInfoW(Path, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, NULL, NULL, NewAcl, NULL);
        LocalFree(NewAcl);
    }
    return Error;
}

static void
RestoreAccess(PWSTR Path)
{
    if (!SavedDescriptor)
        return;
    ok_int(SetNamedSecurityInfoW(Path, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, NULL, NULL, SavedAcl, NULL), ERROR_SUCCESS);
    LocalFree(SavedDescriptor);
    SavedDescriptor = NULL;
}

static DWORD
SetRights(PWSTR Path, PCWSTR Rights)
{
    PSECURITY_DESCRIPTOR Descriptor;
    BOOL Present, Defaulted;
    DWORD Error;
    PACL Acl;

    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(Rights, SDDL_REVISION_1, &Descriptor, NULL))
        return GetLastError();
    if (GetSecurityDescriptorDacl(Descriptor, &Present, &Acl, &Defaulted))
        Error = SetNamedSecurityInfoW(Path, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION,
                                      NULL, NULL, Acl, NULL);
    else
        Error = GetLastError();
    LocalFree(Descriptor);
    return Error;
}

static BOOL
HasRights(PCWSTR Path, PCWSTR Rights)
{
    PSECURITY_DESCRIPTOR Descriptor;
    PWSTR Text = NULL;
    BOOL Result = FALSE;

    if (GetNamedSecurityInfoW((PWSTR)Path, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, NULL, NULL, NULL, NULL, &Descriptor))
        return FALSE;
    if (ConvertSecurityDescriptorToStringSecurityDescriptorW(Descriptor, SDDL_REVISION_1, DACL_SECURITY_INFORMATION, &Text, NULL))
    {
        /* SetNamedSecurityInfo also marks the list with SE_DACL_AUTO_INHERITED, which says nothing about the rights */
        if (!wcsncmp(Text, L"D:PAI(", 6))
            MoveMemory(Text + 3, Text + 5, (wcslen(Text + 5) + 1) * sizeof(WCHAR));
        Result = !wcscmp(Text, Rights);
        if (!Result)
            trace("%ls has the rights %ls\n", Path, Text);
        LocalFree(Text);
    }
    LocalFree(Descriptor);
    return Result;
}

static BOOL FindCopy(PWSTR Path, DWORD Size);

static INT CALLBACK
MessageHandler(PVOID Context, UINT Type, LPCWSTR Message)
{
    if (!Replaced && HasText(OldFile, "pack"))
    {
        Replaced = TRUE;
        if (CheckRights)
        {
            WCHAR Copy[MAX_PATH];

            /* Nobody else can read the old contents in the meantime */
            if (FindCopy(Copy, _countof(Copy)))
                ok(HasRights(Copy, FILE_RIGHTS), "The copy has other rights than the file\n");
            ok_int(SetRights(OldFile, OTHER_RIGHTS), ERROR_SUCCESS);
        }
        if (LockWhenReplaced)
            ok_int(DenyAccess(OldFile, FILE_WRITE_DATA | FILE_APPEND_DATA | FILE_WRITE_ATTRIBUTES | DELETE), ERROR_SUCCESS);
    }
    return 0;
}

/* Counts the other files of the folder that hold the text, and deletes them if asked */
static UINT
CountCopies(PCSTR Text, BOOL Delete)
{
    WCHAR Path[MAX_PATH];
    WIN32_FIND_DATAW Data;
    UINT Count = 0;
    HANDLE Find;

    StringCchPrintfW(Path, _countof(Path), L"%ls\\*", App);
    Find = FindFirstFileW(Path, &Data);
    if (Find == INVALID_HANDLE_VALUE)
        return 0;
    do
    {
        if ((Data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || !_wcsicmp(Data.cFileName, L"old.txt") ||
            !_wcsicmp(Data.cFileName, L"new.txt"))
        {
            continue;
        }
        StringCchPrintfW(Path, _countof(Path), L"%ls\\%ls", App, Data.cFileName);
        if (!Text || HasText(Path, Text))
            Count++;
        if (Delete)
            DeleteFileW(Path);
    } while (FindNextFileW(Find, &Data));
    FindClose(Find);
    return Count;
}

static BOOL
FindCopy(PWSTR Path, DWORD Size)
{
    WIN32_FIND_DATAW Data;
    HANDLE Find;

    StringCchPrintfW(Path, Size, L"%ls\\msi*.tmp", App);
    Find = FindFirstFileW(Path, &Data);
    if (Find == INVALID_HANDLE_VALUE)
        return FALSE;
    FindClose(Find);
    StringCchPrintfW(Path, Size, L"%ls\\%ls", App, Data.cFileName);
    return TRUE;
}

static UINT
Install(PCWSTR Package, BOOL Lock)
{
    WCHAR Path[MAX_PATH], Command[MAX_PATH + 64];
    UINT Result;

    /* Removing a product also removes its folder once that is empty */
    CreateDirectoryW(App, NULL);
    DeleteFileW(NewFile);
    ok(WriteTestFile(OldFile, "user"), "Cannot write old.txt, error %lu\n", GetLastError());
    Replaced = FALSE;
    LockWhenReplaced = Lock;
    StringCchPrintfW(Path, _countof(Path), L"%ls%ls", Root, Package);
    StringCchPrintfW(Command, _countof(Command), L"TARGETDIR=\"%ls\" REINSTALLMODE=amus", Root);
    MsiSetExternalUIW(MessageHandler, INSTALLLOGMODE_ACTIONDATA | INSTALLLOGMODE_ACTIONSTART | INSTALLLOGMODE_INFO, NULL);
    Result = MsiInstallProductW(Path, Command);
    MsiSetExternalUIW(NULL, 0, NULL);
    return Result;
}

static void
TestRepair(PCWSTR Package)
{
    WCHAR Command[MAX_PATH + 64];
    UINT Result;

    Result = Install(Package, FALSE);
    ok_int(Result, ERROR_SUCCESS);
    if (Result != ERROR_SUCCESS)
        return;
    ok(HasText(OldFile, "pack"), "The file was not installed\n");

    ok(WriteTestFile(OldFile, "user"), "Cannot write old.txt, error %lu\n", GetLastError());
    Replaced = LockWhenReplaced = FALSE;
    MsiSetExternalUIW(MessageHandler, INSTALLLOGMODE_ACTIONDATA | INSTALLLOGMODE_ACTIONSTART | INSTALLLOGMODE_INFO, NULL);
    StringCchPrintfW(Command, _countof(Command), L"TARGETDIR=\"%ls\" REINSTALL=ALL REINSTALLMODE=amus FAILLATE=1", Root);
    Result = MsiConfigureProductExW(REPAIR_PRODUCT, 0, INSTALLSTATE_DEFAULT, Command);
    MsiSetExternalUIW(NULL, 0, NULL);
    ok_int(Result, ERROR_INSTALL_FAILURE);
    ok(Replaced, "The repair did not replace the file before it failed\n");
    ok(HasText(OldFile, "user"), "The old file was not given back\n");
    ok_int(CountCopies(NULL, TRUE), 0);

    /* A repair that is complete keeps the new contents */
    StringCchPrintfW(Command, _countof(Command), L"TARGETDIR=\"%ls\" REINSTALL=ALL REINSTALLMODE=amus", Root);
    Result = MsiConfigureProductExW(REPAIR_PRODUCT, 0, INSTALLSTATE_DEFAULT, Command);
    ok_int(Result, ERROR_SUCCESS);
    ok(HasText(OldFile, "pack"), "The repaired file is not there\n");
    ok_int(CountCopies(NULL, TRUE), 0);
    ok_int(MsiConfigureProductW(REPAIR_PRODUCT, 0, INSTALLSTATE_ABSENT), ERROR_SUCCESS);
}

/* old.txt is open, so its replacement waits for the next start */
static void
TestInUse(PCWSTR Package, PCWSTR Product)
{
    static const struct
    {
        BOOL FailLate;
        UINT FailedCall, Queued;
        PCSTR Text;
        UINT Copies;
    } Tests[] =
    {
        /* The new file waits, a later failure queues the old contents behind it */
        { FALSE, ~0u, 1, "pack", 0 },
        { TRUE,  ~0u, 2, "user", 0 },
        /* The new file cannot be queued, so only the rollback queues something */
        { FALSE, 0, 1, "user", 0 },
        { TRUE,  0, 1, "user", 0 },
        /* Nothing can be queued for the rollback, so the copy has to stay */
        { TRUE,  1, 1, "pack", 1 },
    };
    WCHAR Path[MAX_PATH], Command[MAX_PATH + 128];
    HANDLE File;
    UINT Result, i;

    StringCchPrintfW(Path, _countof(Path), L"%ls%ls", Root, Package);
    for (i = 0; i < _countof(Tests); i++)
    {
        BOOL Success = !Tests[i].FailLate && Tests[i].FailedCall;

        winetest_push_context("%ls %u", Package, i);
        CreateDirectoryW(App, NULL);
        DeleteFileW(NewFile);
        ok(WriteTestFile(OldFile, "user"), "Cannot write old.txt, error %lu\n", GetLastError());
        File = CreateFileW(OldFile, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
        ok(File != INVALID_HANDLE_VALUE, "Cannot open old.txt, error %lu\n", GetLastError());
        QueueLength = DelayedCalls = 0;
        FailedCall = Tests[i].FailedCall;
        StringCchPrintfW(Command, _countof(Command), L"TARGETDIR=\"%ls\" REINSTALLMODE=amus REBOOT=ReallySuppress%ls",
                         Root, Tests[i].FailLate ? L" FAILLATE=1" : L"");
        Result = MsiInstallProductW(Path, Command);
        ok_int(Result, Success ? ERROR_SUCCESS_REBOOT_REQUIRED : ERROR_INSTALL_FAILURE);
        ok(HasText(OldFile, "user"), "The open file has changed\n");
        CloseHandle(File);

        ok_int(QueueLength, Tests[i].Queued);
        RunQueue();
        ok(HasText(OldFile, Tests[i].Text), "The file does not have the contents \"%s\"\n", Tests[i].Text);
        ok_int(CountCopies("user", FALSE), Tests[i].Copies);
        ok_int(CountCopies(NULL, TRUE), Tests[i].Copies);

        FailedCall = ~0u;
        if (Result == ERROR_SUCCESS || Result == ERROR_SUCCESS_REBOOT_REQUIRED)
            ok_int(MsiConfigureProductW(Product, 0, INSTALLSTATE_ABSENT), ERROR_SUCCESS);
        winetest_pop_context();
    }
}

static BOOL
WriteCabinet(PCWSTR Path, const BYTE *Data, DWORD Size)
{
    HANDLE File = CreateFileW(Path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    DWORD Written = 0;
    BOOL Result;

    if (File == INVALID_HANDLE_VALUE)
        return FALSE;
    Result = WriteFile(File, Data, Size, &Written, NULL) && Written == Size;
    CloseHandle(File);
    return Result;
}

/*
 * msi.dll adds the patched files itself, all in one write. It sees this list, and nothing reaches the real one. The list
 * has a rename, a deletion and a replacement of somebody else.
 */
#define OTHER_OPERATIONS \
    L"\\??\\C:\\libernt-a\0\\??\\C:\\libernt-b\0" L"\\??\\C:\\libernt-c\0\0" L"\\??\\C:\\libernt-d\0!\\??\\C:\\libernt-e\0"
static const WCHAR OtherOperations[] = OTHER_OPERATIONS;    /* the compiler adds the end of the list */
static const WCHAR PendingName[] = L"PendingFileRenameOperations";
static BYTE Pending[0x4000];
static ULONG PendingSize;

typedef struct
{
    ULONG TitleIndex, Type, DataLength;
    UCHAR Data[1];
} PARTIAL_VALUE;

static LONG (NTAPI *RealQueryValueKey)(HANDLE Key, PUNICODE_STRING Name, ULONG Class, PVOID Data, ULONG Size, PULONG Needed);
static LONG (NTAPI *RealSetValueKey)(HANDLE Key, PUNICODE_STRING Name, ULONG Index, ULONG Type, PVOID Data, ULONG Size);

static BOOL
IsPendingName(PUNICODE_STRING Name)
{
    return Name->Length == sizeof(PendingName) - sizeof(WCHAR) && !memcmp(Name->Buffer, PendingName, Name->Length);
}

static LONG NTAPI
QueryPending(HANDLE Key, PUNICODE_STRING Name, ULONG Class, PVOID Data, ULONG Size, PULONG Needed)
{
    PARTIAL_VALUE *Value = Data;

    if (!IsPendingName(Name))
        return RealQueryValueKey(Key, Name, Class, Data, Size, Needed);
    *Needed = FIELD_OFFSET(PARTIAL_VALUE, Data) + PendingSize;
    if (Size < *Needed)
        return 0x80000005; /* STATUS_BUFFER_OVERFLOW */
    Value->TitleIndex = 0;
    Value->Type = REG_MULTI_SZ;
    Value->DataLength = PendingSize;
    CopyMemory(Value->Data, Pending, PendingSize);
    return 0;
}

static LONG NTAPI
SetPending(HANDLE Key, PUNICODE_STRING Name, ULONG Index, ULONG Type, PVOID Data, ULONG Size)
{
    PWSTR Next, End = (PWSTR)((PBYTE)Data + Size);
    UINT Added = 0, i;
    BOOL Fail;

    if (!IsPendingName(Name))
        return RealSetValueKey(Key, Name, Index, Type, Data, Size);
    Fail = DelayedCalls++ == FailedCall;
    ok_int(Type, REG_MULTI_SZ);
    ok(Size > PendingSize && Size <= sizeof(Pending) && !memcmp(Data, Pending, PendingSize - sizeof(WCHAR)),
       "The operations of others have changed\n");
    ok(!End[-1] && !End[-2], "The list has no end\n");
    if (Size <= PendingSize || Size > sizeof(Pending))
        return 0xC000000D; /* STATUS_INVALID_PARAMETER */

    for (Next = (PWSTR)((PBYTE)Data + PendingSize - sizeof(WCHAR)); Next < End - 1 && *Next;)
    {
        PCWSTR From = Next, To = From + wcslen(From) + 1;

        Next = (PWSTR)To + wcslen(To) + 1;
        ok(!wcsncmp(From, L"\\??\\", 4) && !wcsncmp(To, L"!\\??\\", 5), "Wrong operation %ls, %ls\n", From, To);
        if (QueueLength + Added == _countof(Queue))
            break;
        StringCchCopyW(Queue[QueueLength + Added].From, MAX_PATH, From + 4);
        StringCchCopyW(Queue[QueueLength + Added].To, MAX_PATH, To + 5);
        Queue[QueueLength + Added++].Flags = MOVEFILE_REPLACE_EXISTING;
    }
    ok(Next == End - 1, "The list goes on behind its end\n");
    if (HoldStaged)
    {
        /* Nobody can delete these until the test closes them */
        for (i = 0; i < Added; i++)
        {
            Held[i] = CreateFileW(Queue[QueueLength + i].From, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                                  OPEN_EXISTING, 0, NULL);
            ok(Held[i] != INVALID_HANDLE_VALUE, "Cannot open the new version %u, error %lu\n", i, GetLastError());
        }
    }
    if (Fail)
        return 0xC000009A; /* STATUS_INSUFFICIENT_RESOURCES */
    CopyMemory(Pending, Data, Size);
    PendingSize = Size;
    QueueLength += Added;
    return 0;
}

/* The format of a patch is not under test: this one turns "user" into "pack", and "pack" into "more" */
static BOOL (WINAPI *RealApplyPatch)(LPCWSTR Patch, LPCWSTR Old, LPCWSTR New, ULONG Flags);
static UINT FailedPatch;

static BOOL WINAPI
ApplyTestPatch(LPCWSTR Patch, LPCWSTR Old, LPCWSTR New, ULONG Flags)
{
    ok(HasText(Patch, "pack"), "The patch was not extracted\n");
    if (Patched++ == FailedPatch)
    {
        SetLastError(ERROR_INVALID_DATA);
        return FALSE;
    }
    if (HasText(Old, "pack"))
        return WriteTestFile(New, "more");
    ok(HasText(Old, "user"), "The patch is for other contents\n");
    return WriteTestFile(New, "pack");
}

/* Whatever happens, a file has its old or its new contents at every moment */
static void
TestPatch(void)
{
    enum { One, Optional, TwoFiles, Mixed, Twice };
    static const struct
    {
        PCWSTR Name, Code;
        const PCWSTR *Queries;
        UINT Count;
    } Packages[] =
    {
        { L"patch.msi", L"{5B9D2F60-41C7-4E8A-B6A3-17D0C95E3A51}", PatchQueries, _countof(PatchQueries) },
        { L"optional.msi", L"{5B9D2F60-41C7-4E8A-B6A3-17D0C95E3A52}", OptionalQueries, _countof(OptionalQueries) },
        { L"two.msi", L"{5B9D2F60-41C7-4E8A-B6A3-17D0C95E3A53}", TwoFilesQueries, _countof(TwoFilesQueries) },
        { L"mixed.msi", L"{5B9D2F60-41C7-4E8A-B6A3-17D0C95E3A55}", MixedQueries, _countof(MixedQueries) },
        { L"twice.msi", L"{5B9D2F60-41C7-4E8A-B6A3-17D0C95E3A54}", TwiceQueries, _countof(TwiceQueries) },
    };
    /* The contents are those after the installation and after the restart. Writes of the list are counted from 0. */
    static const struct
    {
        UINT Package;
        BOOL FailReplace, Open, FailLate;
        UINT FailedPatch, FailedCall, Result, Patched, Queued;
        PCSTR Now, Old, New;
        UINT Writes, Held;
    } Tests[] =
    {
        { One, FALSE, FALSE, FALSE, ~0u, ~0u, ERROR_SUCCESS, 1, 0, "pack", "pack", "user" },
        { One, TRUE,  FALSE, FALSE, ~0u, ~0u, ERROR_INSTALL_FAILURE, 1, 0, "user", "user", "user" },
        { One, FALSE, TRUE,  FALSE, ~0u, ~0u, ERROR_SUCCESS_REBOOT_REQUIRED, 1, 1, "user", "pack", "user", 1 },
        { One, FALSE, TRUE,  FALSE, ~0u, 0,   ERROR_INSTALL_FAILURE, 1, 0, "user", "user", "user", 1 },
        /* A later action fails: nothing was queued before the commit */
        { One, FALSE, TRUE,  TRUE,  ~0u, ~0u, ERROR_INSTALL_FAILURE, 1, 0, "user", "user", "user" },
        /* The only and last patch is not vital */
        { Optional, TRUE,  FALSE, FALSE, ~0u, ~0u, ERROR_SUCCESS, 1, 0, "user", "user", "user" },
        { Optional, FALSE, FALSE, FALSE, 0,   ~0u, ERROR_SUCCESS, 1, 0, "user", "user", "user" },
        { Optional, FALSE, TRUE,  FALSE, ~0u, 0,   ERROR_SUCCESS, 1, 0, "user", "user", "user", 1 },
        { Optional, FALSE, TRUE,  FALSE, ~0u, ~0u, ERROR_SUCCESS_REBOOT_REQUIRED, 1, 1, "user", "pack", "user", 1 },
        { Optional, FALSE, TRUE,  TRUE,  ~0u, ~0u, ERROR_INSTALL_FAILURE, 1, 0, "user", "user", "user" },
        /* Two files: the second patch fails; both are in one write, which fails or not */
        { TwoFiles, FALSE, TRUE, FALSE, 1,   ~0u, ERROR_INSTALL_FAILURE, 2, 0, "user", "user", "user" },
        { TwoFiles, FALSE, TRUE, FALSE, ~0u, 0,   ERROR_INSTALL_FAILURE, 2, 0, "user", "user", "user", 1 },
        { TwoFiles, FALSE, TRUE, FALSE, ~0u, ~0u, ERROR_SUCCESS_REBOOT_REQUIRED, 2, 2, "user", "pack", "pack", 1 },
        /* The new versions are open and cannot be deleted after the failure */
        { One,      FALSE, TRUE, FALSE, ~0u, 0,   ERROR_INSTALL_FAILURE, 1, 0, "user", "user", "user", 1, 1 },
        { TwoFiles, FALSE, TRUE, FALSE, ~0u, 0,   ERROR_INSTALL_FAILURE, 2, 0, "user", "user", "user", 1, 2 },
        { Optional, FALSE, TRUE, FALSE, ~0u, 0,   ERROR_SUCCESS, 1, 0, "user", "user", "user", 1, 1 },
        /* The vital file comes first, the other one cannot fail the installation */
        { Mixed, FALSE, TRUE, FALSE, ~0u, 0,   ERROR_INSTALL_FAILURE, 2, 0, "user", "user", "user", 1 },
        { Mixed, FALSE, TRUE, FALSE, ~0u, 1,   ERROR_SUCCESS_REBOOT_REQUIRED, 2, 1, "user", "pack", "user", 2 },
        { Mixed, FALSE, TRUE, FALSE, ~0u, ~0u, ERROR_SUCCESS_REBOOT_REQUIRED, 2, 2, "user", "pack", "pack", 2 },
        /* Two patches for one file in use */
        { Twice, FALSE, TRUE, FALSE, ~0u, ~0u, ERROR_SUCCESS_REBOOT_REQUIRED, 2, 1, "user", "more", "user", 1 },
        { Twice, FALSE, TRUE, FALSE, 1,   ~0u, ERROR_INSTALL_FAILURE, 2, 0, "user", "user", "user" },
    };
    WCHAR Path[MAX_PATH], Command[MAX_PATH + 64];
    HANDLE Files[2];
    UINT Result, i, j;

    for (i = 0; i < _countof(Packages); i++)
    {
        StringCchPrintfW(Path, _countof(Path), L"%ls%ls", Root, Packages[i].Name);
        ok(CreateTestPackage(Path, Packages[i].Queries, Packages[i].Count, Packages[i].Code), "Cannot create %ls\n", Path);
    }
    for (i = 0; i < _countof(Tests); i++)
    {
        winetest_push_context("patch %u", i);
        CreateDirectoryW(App, NULL);
        DeleteFileW(OldFile);
        DeleteFileW(NewFile);
        ok(WriteTestFile(OldFile, "user") && WriteTestFile(NewFile, "user"), "Cannot write the files, error %lu\n", GetLastError());
        ok_int(SetRights(OldFile, FILE_RIGHTS), ERROR_SUCCESS);
        if (Tests[i].Open)
        {
            Files[0] = CreateFileW(OldFile, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
            Files[1] = CreateFileW(NewFile, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
            ok(Files[0] != INVALID_HANDLE_VALUE && Files[1] != INVALID_HANDLE_VALUE, "Cannot open the files\n");
        }
        QueueLength = DelayedCalls = Patched = 0;
        FailedPatch = Tests[i].FailedPatch;
        FailedCall = Tests[i].FailedCall;
        FailReplace = Tests[i].FailReplace;
        HoldStaged = Tests[i].Held != 0;
        CopyMemory(Pending, OtherOperations, sizeof(OtherOperations));
        PendingSize = sizeof(OtherOperations);
        StringCchPrintfW(Path, _countof(Path), L"%ls%ls", Root, Packages[Tests[i].Package].Name);
        StringCchPrintfW(Command, _countof(Command), L"TARGETDIR=\"%ls\" REBOOT=ReallySuppress%ls", Root,
                         Tests[i].FailLate ? L" FAILLATE=1" : L"");
        Result = MsiInstallProductW(Path, Command);
        FailReplace = HoldStaged = FALSE;
        FailedCall = ~0u;
        ok_int(Result, Tests[i].Result);
        ok_int(DelayedCalls, Tests[i].Writes);
        ok(!memcmp(Pending, OtherOperations, sizeof(OtherOperations) - sizeof(WCHAR)), "The operations of others are lost\n");
        if (!Tests[i].Queued)
            ok_int(PendingSize, sizeof(OtherOperations));
        ok_int(CountCopies(NULL, FALSE), Tests[i].Queued + Tests[i].Held);
        for (j = 0; j < Tests[i].Held; j++)
            CloseHandle(Held[j]);
        ok_int(Patched, Tests[i].Patched);
        ok(HasText(OldFile, Tests[i].Now), "old.txt does not have the contents \"%s\"\n", Tests[i].Now);
        ok(HasText(NewFile, "user"), "new.txt has changed\n");
        ok(HasRights(OldFile, FILE_RIGHTS), "The file has other rights\n");
        if (Tests[i].Open)
        {
            CloseHandle(Files[0]);
            CloseHandle(Files[1]);
        }

        ok_int(QueueLength, Tests[i].Queued);
        RunQueue();
        ok(HasText(OldFile, Tests[i].Old), "After the restart old.txt does not have the contents \"%s\"\n", Tests[i].Old);
        ok(HasText(NewFile, Tests[i].New), "After the restart new.txt does not have the contents \"%s\"\n", Tests[i].New);
        ok(HasRights(OldFile, FILE_RIGHTS), "The file has other rights after the restart\n");
        ok_int(CountCopies(NULL, TRUE), Tests[i].Held);
        if (Result == ERROR_SUCCESS || Result == ERROR_SUCCESS_REBOOT_REQUIRED)
            ok_int(MsiConfigureProductW(PATCH_PRODUCT, 0, INSTALLSTATE_ABSENT), ERROR_SUCCESS);
        winetest_pop_context();
    }
    for (i = 0; i < _countof(Packages); i++)
    {
        StringCchPrintfW(Path, _countof(Path), L"%ls%ls", Root, Packages[i].Name);
        DeleteFileW(Path);
    }
    DeleteFileW(OldFile);
    DeleteFileW(NewFile);
}

static void
TestFilesInUse(void)
{
    WCHAR Package[MAX_PATH], CabinetFile[MAX_PATH], TwoFiles[MAX_PATH], Twice[MAX_PATH];
    BYTE TwiceCabinet[sizeof(TwoFilesCabinet)];
    HMODULE Msi = GetModuleHandleW(L"msi.dll");

    StringCchPrintfW(Package, _countof(Package), L"%lscabinet.msi", Root);
    StringCchPrintfW(CabinetFile, _countof(CabinetFile), L"%lsold.cab", Root);
    StringCchPrintfW(TwoFiles, _countof(TwoFiles), L"%lstwo.cab", Root);
    StringCchPrintfW(Twice, _countof(Twice), L"%lstwice.cab", Root);
    CopyMemory(TwiceCabinet, TwoFilesCabinet, sizeof(TwiceCabinet));
    CopyMemory(TwiceCabinet + 84, "old", 3);
    ok(WriteCabinet(CabinetFile, Cabinet, sizeof(Cabinet)) &&
       WriteCabinet(TwoFiles, TwoFilesCabinet, sizeof(TwoFilesCabinet)) &&
       WriteCabinet(Twice, TwiceCabinet, sizeof(TwiceCabinet)), "Cannot write the cabinets, error %lu\n", GetLastError());
    ok(CreateTestPackage(Package, CabinetQueries, _countof(CabinetQueries), L"{5B9D2F60-41C7-4E8A-B6A3-17D0C95E3A41}"),
       "Cannot create the package with the cabinet\n");

    /* Windows installs the files in its service, where the operations cannot be seen */
    if (!is_reactos())
        skip("The delayed operations of this system are not seen\n");
    else if (RedirectIat(Msi, "kernel32.dll", "MoveFileExW", (ULONG_PTR)QueueMoveFileEx, (ULONG_PTR *)&RealMoveFileEx))
    {
        TestInUse(L"repair.msi", REPAIR_PRODUCT);
        TestInUse(L"cabinet.msi", CABINET_PRODUCT);
        if (RedirectIat(Msi, "mspatcha.dll", "ApplyPatchToFileW", (ULONG_PTR)ApplyTestPatch, (ULONG_PTR *)&RealApplyPatch))
        {
            if (RedirectIat(Msi, "ntdll.dll", "NtQueryValueKey", (ULONG_PTR)QueryPending, (ULONG_PTR *)&RealQueryValueKey))
            {
                if (RedirectIat(Msi, "ntdll.dll", "NtSetValueKey", (ULONG_PTR)SetPending, (ULONG_PTR *)&RealSetValueKey))
                {
                    TestPatch();
                    RestoreIat(Msi, "ntdll.dll", "NtSetValueKey", (ULONG_PTR)RealSetValueKey);
                }
                else
                    ok(FALSE, "NtSetValueKey of msi.dll was not found\n");
                RestoreIat(Msi, "ntdll.dll", "NtQueryValueKey", (ULONG_PTR)RealQueryValueKey);
            }
            else
                ok(FALSE, "NtQueryValueKey of msi.dll was not found\n");
            RestoreIat(Msi, "mspatcha.dll", "ApplyPatchToFileW", (ULONG_PTR)RealApplyPatch);
        }
        else
            ok(FALSE, "The patch function of msi.dll was not found\n");
        RestoreIat(Msi, "kernel32.dll", "MoveFileExW", (ULONG_PTR)RealMoveFileEx);
    }
    DeleteFileW(CabinetFile);
    DeleteFileW(TwoFiles);
    DeleteFileW(Twice);
    DeleteFileW(Package);
}

START_TEST(rollbackfile)
{
    WCHAR Failing[MAX_PATH], Repair[MAX_PATH], Complete[MAX_PATH], OldSource[MAX_PATH], NewSource[MAX_PATH];
    INSTALLUILEVEL Level;
    UINT Result;

    if (!CreateTestRoot(Root, _countof(Root), L"msi_rollbackfile"))
    {
        skip("Cannot create the test folder, error %lu\n", GetLastError());
        return;
    }
    StringCchPrintfW(App, _countof(App), L"%lsapp", Root);
    StringCchPrintfW(OldFile, _countof(OldFile), L"%ls\\old.txt", App);
    StringCchPrintfW(NewFile, _countof(NewFile), L"%ls\\new.txt", App);
    StringCchPrintfW(OldSource, _countof(OldSource), L"%lsold.txt", Root);
    StringCchPrintfW(NewSource, _countof(NewSource), L"%lsnew.txt", Root);
    StringCchPrintfW(Failing, _countof(Failing), L"%lsfailing.msi", Root);
    StringCchPrintfW(Repair, _countof(Repair), L"%lsrepair.msi", Root);
    StringCchPrintfW(Complete, _countof(Complete), L"%lscomplete.msi", Root);
    CreateDirectoryW(App, NULL);
    ok(WriteTestFile(OldSource, "pack") && WriteTestFile(NewSource, "pack"), "Cannot write the source files\n");
    ok(CreateTestPackage(Failing, FailingQueries, _countof(FailingQueries), L"{5B9D2F60-41C7-4E8A-B6A3-17D0C95E3A11}"),
       "Cannot create the failing package\n");
    ok(CreateTestPackage(Complete, CompleteQueries, _countof(CompleteQueries), L"{5B9D2F60-41C7-4E8A-B6A3-17D0C95E3A21}"),
       "Cannot create the complete package\n");
    ok(CreateTestPackage(Repair, RepairQueries, _countof(RepairQueries), L"{5B9D2F60-41C7-4E8A-B6A3-17D0C95E3A31}"),
       "Cannot create the repair package\n");
    Level = MsiSetInternalUI(INSTALLUILEVEL_NONE, NULL);

    /* The rollback gives the old contents back and leaves nothing else */
    ok_int(Install(L"failing.msi", FALSE), ERROR_INSTALL_FAILURE);
    ok(HasText(OldFile, "user"), "The old file was not given back\n");
    ok(GetFileAttributesW(NewFile) == INVALID_FILE_ATTRIBUTES, "The new file is still there\n");
    ok_int(CountCopies(NULL, TRUE), 0);

    /* The old file gets its own rights back */
    DeleteFileW(OldFile);
    ok(WriteTestFile(OldFile, "user"), "Cannot write old.txt, error %lu\n", GetLastError());
    ok_int(SetRights(OldFile, FILE_RIGHTS), ERROR_SUCCESS);
    ok(HasRights(OldFile, FILE_RIGHTS), "The rights were not set\n");
    CheckRights = TRUE;
    ok_int(Install(L"failing.msi", FALSE), ERROR_INSTALL_FAILURE);
    CheckRights = FALSE;
    ok(Replaced, "The file was not replaced before the failure\n");
    ok(HasText(OldFile, "user"), "The old file was not given back\n");
    ok(HasRights(OldFile, FILE_RIGHTS), "The old file has other rights\n");
    ok_int(CountCopies(NULL, TRUE), 0);
    DeleteFileW(OldFile);

    /* When the rollback cannot write the file, its old contents stay available */
    ok_int(Install(L"failing.msi", TRUE), ERROR_INSTALL_FAILURE);
    ok(Replaced, "The file was not replaced before the failure\n");
    ok(HasText(OldFile, "user") || CountCopies("user", FALSE) == 1, "The old contents are lost\n");
    RestoreAccess(OldFile);
    CountCopies(NULL, TRUE);

    /* When no copy can be made, the file is not replaced */
    ok_int(DenyAccess(App, FILE_ADD_FILE), ERROR_SUCCESS);
    Result = Install(L"complete.msi", FALSE);
    ok(Result != ERROR_SUCCESS, "The installation did not fail\n");
    ok(HasText(OldFile, "user"), "The old file was replaced without a copy\n");
    RestoreAccess(App);
    if (Result == ERROR_SUCCESS)
        MsiConfigureProductW(COMPLETE_PRODUCT, 0, INSTALLSTATE_ABSENT);
    CountCopies(NULL, TRUE);

    /* A complete installation keeps no copy */
    ok_int(Install(L"complete.msi", FALSE), ERROR_SUCCESS);
    ok(HasText(OldFile, "pack") && HasText(NewFile, "pack"), "The files were not installed\n");
    ok_int(CountCopies(NULL, TRUE), 0);
    ok_int(MsiConfigureProductW(COMPLETE_PRODUCT, 0, INSTALLSTATE_ABSENT), ERROR_SUCCESS);

    TestRepair(L"repair.msi");
    TestFilesInUse();

    MsiSetInternalUI(Level, NULL);
    DeleteFileW(OldFile);
    DeleteFileW(NewFile);
    DeleteFileW(OldSource);
    DeleteFileW(NewSource);
    DeleteFileW(Failing);
    DeleteFileW(Repair);
    DeleteFileW(Complete);
    RemoveDirectoryW(App);
    RemoveDirectoryW(Root);
}
