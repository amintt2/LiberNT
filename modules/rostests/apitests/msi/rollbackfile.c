/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     A failed installation does not lose the contents of a file that was there before
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "package.h"

#include <aclapi.h>
#include <sddl.h>

#define FAILING_PRODUCT L"{5B9D2F60-41C7-4E8A-B6A3-17D0C95E3A10}"
#define REPAIR_PRODUCT L"{5B9D2F60-41C7-4E8A-B6A3-17D0C95E3A30}"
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

/* The files are replaced without an error before the repair fails */
static const PCWSTR RepairQueries[] =
{
    FILE_TABLES(REPAIR_PRODUCT),
    PACKAGE_ACTION(L"InstallExecute", L"650"),
    L"CREATE TABLE `CustomAction` (`Action` CHAR(72) NOT NULL, `Type` SHORT NOT NULL, `Source` CHAR(72), `Target` CHAR(255) PRIMARY KEY `Action`)",
    L"INSERT INTO `CustomAction` (`Action`, `Type`, `Source`, `Target`) VALUES ('Fail', 19, '', 'expected failure')",
    L"INSERT INTO `InstallExecuteSequence` (`Action`, `Condition`, `Sequence`) VALUES ('Fail', 'FAILLATE', 660)",
};

static WCHAR Root[MAX_PATH], App[MAX_PATH], OldFile[MAX_PATH], NewFile[MAX_PATH];
static BOOL Replaced, LockWhenReplaced, CheckRights;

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
