/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The file name index gives every user only the names that they can see and the files that they can read
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <windows.h>
#include <winioctl.h>
#include <lm.h>
#include <sddl.h>
#include <strsafe.h>
#include <libernt/searchfiles.h>

#define PASSWORD L"Index-Rights!2026"
/* A letter and a colon. This volume loses its change journal, so it must hold nothing that matters */
#define VOLUME_VARIABLE L"LIBERNT_TEST_INDEX_VOLUME"
#define SERVICE_TIMEOUT_MS 60000
/* The first reading of a volume can take long in a debug build */
#define READ_TIMEOUT_MS 300000
/* More than fit in one page of the service or two */
#define CROWD 2100
#define USER_LIMIT 2
#define IDLE_TIMEOUT_MS 10000

#define FULL_SYSTEM L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)"
#define FULL_EVERYONE FULL_SYSTEM L"(A;OICI;FA;;;WD)"

static WCHAR Users[2][UNLEN + 1];
static BOOL UserMade[2];
static HANDLE Tokens[2];
static PWSTR Sids[2];
static WCHAR Root[MAX_PATH];
static DECLSPEC_ALIGN(8) BYTE Buffer[SEARCH_FILES_REPLY_BYTES];
static SEARCH_FILES_REPLY *Reply = (SEARCH_FILES_REPLY *)Buffer;

static PCWSTR
Full(PCWSTR Name)
{
    static WCHAR Paths[4][MAX_PATH];
    static UINT Next;
    PWSTR Path = Paths[Next++ % ARRAYSIZE(Paths)];

    StringCchPrintfW(Path, MAX_PATH, L"%s\\%s", Root, Name);
    return Path;
}

static void
SetRights(PCWSTR Name, PCWSTR Rights)
{
    PSECURITY_DESCRIPTOR Descriptor;
    BOOL Set;

    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(Rights, SDDL_REVISION_1, &Descriptor, NULL))
    {
        ok(FALSE, "%ls is no descriptor, error %lu\n", Rights, GetLastError());
        return;
    }
    Set = SetFileSecurityW(Full(Name), DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION, Descriptor);
    ok(Set, "The rights of %ls were not set, error %lu\n", Name, GetLastError());
    LocalFree(Descriptor);
}

static void
MakeFolder(PCWSTR Name, PCWSTR Rights)
{
    ok(CreateDirectoryW(Full(Name), NULL), "%ls was not made, error %lu\n", Name, GetLastError());
    SetRights(Name, Rights);
}

static void
MakeFile(PCWSTR Name)
{
    HANDLE File = CreateFileW(Full(Name), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);

    ok(File != INVALID_HANDLE_VALUE, "%ls was not made, error %lu\n", Name, GetLastError());
    if (File != INVALID_HANDLE_VALUE)
        CloseHandle(File);
}

static void
DeleteTree(PCWSTR Folder)
{
    WCHAR Path[MAX_PATH];
    WIN32_FIND_DATAW Data;
    HANDLE Find;

    StringCchPrintfW(Path, ARRAYSIZE(Path), L"%s\\*", Folder);
    Find = FindFirstFileW(Path, &Data);
    if (Find != INVALID_HANDLE_VALUE)
    {
        do
        {
            if (!lstrcmpW(Data.cFileName, L".") || !lstrcmpW(Data.cFileName, L".."))
                continue;
            StringCchPrintfW(Path, ARRAYSIZE(Path), L"%s\\%s", Folder, Data.cFileName);
            if (Data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                DeleteTree(Path);
            else
                DeleteFileW(Path);
        } while (FindNextFileW(Find, &Data));
        FindClose(Find);
    }
    RemoveDirectoryW(Folder);
}

/* No token stands for the user of the test */
static HANDLE
ConnectAs(HANDLE Token)
{
    HANDLE Pipe = INVALID_HANDLE_VALUE;
    DWORD Error;

    if (Token && !ImpersonateLoggedOnUser(Token))
    {
        ok(FALSE, "The user was not impersonated, error %lu\n", GetLastError());
        return INVALID_HANDLE_VALUE;
    }
    Error = SearchFilesConnect(&Pipe);
    if (Token)
        RevertToSelf();
    ok(Error == ERROR_SUCCESS, "The service was not reached, error %lu\n", Error);
    return Pipe;
}

/* Without a pipe the question has a connection of its own */
static BOOL
AskPipe(HANDLE Pipe, PCWSTR Text)
{
    static ULONG Id;
    SEARCH_FILES_REQUEST Request = { SEARCH_FILES_VERSION, ++Id, SEARCH_FILES_MAX };
    ULONGLONG End = GetTickCount64() + READ_TIMEOUT_MS;
    DWORD Error;

    StringCchCopyW(Request.Text, ARRAYSIZE(Request.Text), Text);
    ZeroMemory(Reply, sizeof(*Reply));
    do
    {
        Error = Pipe ? SearchFilesAsk(Pipe, &Request, Reply, sizeof(Buffer), NULL, READ_TIMEOUT_MS)
                     : SearchFilesQuery(&Request, Reply, sizeof(Buffer), NULL, READ_TIMEOUT_MS);
        if (Error != ERROR_SUCCESS || !(Reply->State & SEARCH_FILES_INCOMPLETE))
            break;
        Sleep(200);
    } while (GetTickCount64() < End);
    ok(Error == ERROR_SUCCESS, "\"%ls\" had no answer, error %lu\n", Text, Error);
    ok(!(Reply->State & SEARCH_FILES_INCOMPLETE), "The volumes were not read in time\n");
    if (Error != ERROR_SUCCESS)
        ZeroMemory(Reply, sizeof(*Reply));
    return Error == ERROR_SUCCESS;
}

static BOOL
Ask(HANDLE Token, PCWSTR Text)
{
    BOOL Answered;

    if (Token && !ImpersonateLoggedOnUser(Token))
    {
        ok(FALSE, "The user was not impersonated, error %lu\n", GetLastError());
        return FALSE;
    }
    Answered = AskPipe(NULL, Text);
    if (Token)
        RevertToSelf();
    return Answered;
}

/* The answers of this run. An earlier run can have left files behind */
static ULONG
Own(void)
{
    const SEARCH_FILES_ENTRY *Entry = NULL;
    SIZE_T Length = lstrlenW(Root);
    ULONG Count = 0, i;

    for (i = 0; i < Reply->Count; i++)
    {
        Entry = SearchFilesEntry(Reply, Entry);
        if (!_wcsnicmp(Entry->Path, Root, Length) && Entry->Path[Length] == L'\\')
            Count++;
    }
    return Count;
}

static BOOL
Has(PCWSTR Name)
{
    const SEARCH_FILES_ENTRY *Entry = NULL;
    PCWSTR Path = Full(Name);
    ULONG i;

    for (i = 0; i < Reply->Count; i++)
    {
        Entry = SearchFilesEntry(Reply, Entry);
        if (!lstrcmpiW(Entry->Path, Path))
            return TRUE;
    }
    return FALSE;
}

/* Every request is a fresh one of its own connection, unless the test is about an open one */
#define EXPECT(Token, Text, Name, Expected) \
    do { if (Ask(Token, Text)) ok(Has(Name) == (Expected), "%ls: %ls is %s\n", Text, Name, (Expected) ? "missing" : "given away"); } while (0)

static void
TestTwoUsers(void)
{
    WCHAR Rights[256];

    StringCchPrintfW(Rights, ARRAYSIZE(Rights), FULL_SYSTEM L"(A;OICI;FA;;;%s)", Sids[0]);
    MakeFolder(L"Open", FULL_EVERYONE);
    MakeFolder(L"Private", Rights);
    MakeFolder(L"Private\\zqinner", FULL_EVERYONE);
    MakeFile(L"Open\\zqshared.txt");
    MakeFile(L"Private\\zqlast.txt");
    MakeFile(L"Private\\zqinner\\zqdeep.txt");

    EXPECT(Tokens[0], L"zqshared", L"Open\\zqshared.txt", TRUE);
    EXPECT(Tokens[1], L"zqshared", L"Open\\zqshared.txt", TRUE);
    EXPECT(Tokens[0], L"zqlast", L"Private\\zqlast.txt", TRUE);
    EXPECT(Tokens[1], L"zqlast", L"Private\\zqlast.txt", FALSE);
    ok(!Own() && !Reply->State, "The answer says that something was left out: %lu names, state %lu\n", Own(), Reply->State);

    /* The folder of the file is open to everybody, and only the one above it is not */
    EXPECT(Tokens[0], L"zqdeep", L"Private\\zqinner\\zqdeep.txt", TRUE);
    EXPECT(Tokens[1], L"zqdeep", L"Private\\zqinner\\zqdeep.txt", FALSE);
    EXPECT(Tokens[0], L"zqinner", L"Private\\zqinner", TRUE);
    EXPECT(Tokens[1], L"zqinner", L"Private\\zqinner", FALSE);
    /* The name of the closed folder is in an open one, but the user cannot read the folder */
    EXPECT(Tokens[0], L"private", L"Private", TRUE);
    EXPECT(Tokens[1], L"private", L"Private", FALSE);
}

static void
TestListRight(void)
{
    WCHAR Rights[256];
    HANDLE File;

    /* Reading a known file and passing through are not listing: 0x1200A9 without FILE_LIST_DIRECTORY */
    StringCchPrintfW(Rights, ARRAYSIZE(Rights), FULL_SYSTEM L"(A;;0x001200A8;;;WD)(A;OIIO;FR;;;WD)");
    MakeFolder(L"Passage", Rights);
    MakeFile(L"Passage\\zqpassage.txt");
    EXPECT(Tokens[1], L"zqpassage", L"Passage\\zqpassage.txt", FALSE);

    /* A file that the user cannot read stays hidden, although the folder shows its name */
    MakeFile(L"Open\\zqclosed.txt");
    SetRights(L"Open\\zqclosed.txt", FULL_SYSTEM);
    EXPECT(NULL, L"zqclosed", L"Open\\zqclosed.txt", TRUE);
    EXPECT(Tokens[1], L"zqclosed", L"Open\\zqclosed.txt", FALSE);
    /* FILE_READ_ATTRIBUTES and SYNCHRONIZE are not reading */
    SetRights(L"Open\\zqclosed.txt", FULL_SYSTEM L"(A;;0x00100080;;;WD)");
    EXPECT(Tokens[1], L"zqclosed", L"Open\\zqclosed.txt", FALSE);
    SetRights(L"Open\\zqclosed.txt", FULL_SYSTEM L"(A;;FR;;;WD)");
    EXPECT(Tokens[1], L"zqclosed", L"Open\\zqclosed.txt", TRUE);

    /* A program that keeps the file for itself does not hide it, and does not open it to others */
    File = CreateFileW(Full(L"Open\\zqclosed.txt"), GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
    ok(File != INVALID_HANDLE_VALUE, "The file was not opened, error %lu\n", GetLastError());
    if (File != INVALID_HANDLE_VALUE)
    {
        EXPECT(Tokens[1], L"zqclosed", L"Open\\zqclosed.txt", TRUE);
        SetRights(L"Open\\zqclosed.txt", FULL_SYSTEM);
        EXPECT(Tokens[1], L"zqclosed", L"Open\\zqclosed.txt", FALSE);
        CloseHandle(File);
    }
}

static void
TestChanges(void)
{
    HANDLE Pipe = ConnectAs(Tokens[1]);
    WCHAR Rights[256];

    if (Pipe == INVALID_HANDLE_VALUE)
        return;
    MakeFolder(L"Changing", FULL_EVERYONE);
    MakeFile(L"Changing\\zqchange.txt");
    AskPipe(Pipe, L"zqchange");
    ok(Has(L"Changing\\zqchange.txt"), "A new file is missing\n");

    StringCchPrintfW(Rights, ARRAYSIZE(Rights), L"D:P(D;OICI;FA;;;%s)(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;FA;;;WD)", Sids[1]);
    SetRights(L"Changing", Rights);
    AskPipe(Pipe, L"zqchange");
    ok(!Own(), "A right that was taken away still counts on an open connection\n");
    MakeFile(L"Changing\\zqlater.txt");
    AskPipe(Pipe, L"zqlater");
    ok(!Own(), "A new file in a closed folder is given away\n");

    ok(MoveFileW(Full(L"Changing\\zqlater.txt"), Full(L"Open\\zqmoved.txt")), "The file was not moved, error %lu\n", GetLastError());
    AskPipe(Pipe, L"zqmoved");
    ok(!Own(), "A moved file that kept its closed rights is given away\n");
    SetRights(L"Open\\zqmoved.txt", FULL_EVERYONE);
    AskPipe(Pipe, L"zqmoved");
    ok(Has(L"Open\\zqmoved.txt"), "A file that was moved to an open folder is missing\n");
    AskPipe(Pipe, L"zqlater");
    ok(!Own(), "The old name of a moved file is given away\n");

    /* A folder that moves takes its files along */
    MakeFolder(L"Open\\Walker", FULL_EVERYONE);
    MakeFile(L"Open\\Walker\\zqwalker.txt");
    AskPipe(Pipe, L"zqwalker");
    ok(Has(L"Open\\Walker\\zqwalker.txt"), "A file in a new folder is missing\n");
    ok(MoveFileW(Full(L"Open\\Walker"), Full(L"Private\\Walker")), "The folder was not moved, error %lu\n", GetLastError());
    AskPipe(Pipe, L"zqwalker");
    ok(!Own(), "A file is given away after its folder went into a closed one\n");

    ok(DeleteFileW(Full(L"Open\\zqmoved.txt")), "The file was not deleted, error %lu\n", GetLastError());
    AskPipe(Pipe, L"zqmoved");
    ok(!Own(), "A deleted file is still there\n");
    CloseHandle(Pipe);
}

static void
TestHardLinks(void)
{
    MakeFile(L"Private\\zqlinked.txt");
    ok(CreateHardLinkW(Full(L"Open\\zqlinkopen.txt"), Full(L"Private\\zqlinked.txt"), NULL), "The link was not made, error %lu\n", GetLastError());
    EXPECT(Tokens[1], L"zqlinked", L"Private\\zqlinked.txt", FALSE);
    ok(DeleteFileW(Full(L"Private\\zqlinked.txt")), "The first name was not deleted, error %lu\n", GetLastError());
    EXPECT(Tokens[0], L"zqlinked", L"Private\\zqlinked.txt", FALSE);
    /* All names of a file share its rights, and these are still those of the closed folder */
    EXPECT(Tokens[0], L"zqlinkopen", L"Open\\zqlinkopen.txt", TRUE);
    EXPECT(Tokens[1], L"zqlinkopen", L"Open\\zqlinkopen.txt", FALSE);
    SetRights(L"Open\\zqlinkopen.txt", FULL_EVERYONE);
    EXPECT(Tokens[1], L"zqlinkopen", L"Open\\zqlinkopen.txt", TRUE);
}

/* Names that are refused must not take the place of the allowed ones */
static void
TestCrowd(void)
{
    WCHAR Name[64];
    ULONG i;

    for (i = 0; i < CROWD; i++)
    {
        StringCchPrintfW(Name, ARRAYSIZE(Name), L"Private\\zqcrowd%04lu", i);
        MakeFile(Name);
    }
    MakeFile(L"Open\\zqcrowd with a much longer name.txt");
    EXPECT(Tokens[1], L"zqcrowd", L"Open\\zqcrowd with a much longer name.txt", TRUE);
    ok(Own() == 1 && !Reply->State, "%lu names instead of 1, state %lu\n", Own(), Reply->State);
    if (Ask(Tokens[0], L"zqcrowd"))
        ok(Reply->Count == SEARCH_FILES_MAX && Reply->State == SEARCH_FILES_MORE, "%lu names instead of the most, state %lu\n", Reply->Count, Reply->State);
}

/* A program that is not elevated has the name of an administrator, and not the rights */
static void
TestRestrictedToken(void)
{
    SID_IDENTIFIER_AUTHORITY Authority = { SECURITY_NT_AUTHORITY };
    SID_AND_ATTRIBUTES Disabled = { NULL };
    HANDLE Token, Restricted;
    BOOL Created;

    MakeFolder(L"Administrators", FULL_SYSTEM);
    MakeFile(L"Administrators\\zqadministrator.txt");
    EXPECT(NULL, L"zqadministrator", L"Administrators\\zqadministrator.txt", TRUE);
    if (!AllocateAndInitializeSid(&Authority, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0, 0, 0, 0, &Disabled.Sid))
        return;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_DUPLICATE | TOKEN_QUERY | TOKEN_ASSIGN_PRIMARY | TOKEN_IMPERSONATE, &Token))
    {
        Created = CreateRestrictedToken(Token, DISABLE_MAX_PRIVILEGE, 1, &Disabled, 0, NULL, 0, NULL, &Restricted);
        ok(Created, "The token was not restricted, error %lu\n", GetLastError());
        if (Created)
        {
            EXPECT(Restricted, L"zqadministrator", L"Administrators\\zqadministrator.txt", FALSE);
            EXPECT(Restricted, L"zqshared", L"Open\\zqshared.txt", TRUE);
            CloseHandle(Restricted);
        }
        CloseHandle(Token);
    }
    FreeSid(Disabled.Sid);
}

static void
TestConnections(void)
{
    SEARCH_FILES_REQUEST Request = { SEARCH_FILES_VERSION, 77, SEARCH_FILES_MAX, L"zqshared" };
    DWORD Mode = PIPE_READMODE_MESSAGE, Size;
    HANDLE Pipe;
    BOOL Done;

    /* The service may know who asks, but must not act as this user: it cannot check, so it gives nothing */
    Pipe = CreateFileW(SEARCH_FILES_PIPE, SEARCH_FILES_ACCESS, 0, NULL, OPEN_EXISTING, SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, NULL);
    ok(Pipe != INVALID_HANDLE_VALUE, "The pipe was not opened, error %lu\n", GetLastError());
    if (Pipe != INVALID_HANDLE_VALUE)
    {
        SetNamedPipeHandleState(Pipe, &Mode, NULL, NULL);
        ZeroMemory(Reply, sizeof(*Reply));
        Done = TransactNamedPipe(Pipe, &Request, sizeof(Request), Buffer, sizeof(Buffer), &Size, NULL);
        ok(Done && Size == sizeof(*Reply) && Reply->Id == 77 && !Reply->Count, "Identification alone gave %lu names, error %lu\n", Reply->Count, GetLastError());

        Request.Version = SEARCH_FILES_VERSION + 1;
        Done = TransactNamedPipe(Pipe, &Request, sizeof(Request), Buffer, sizeof(Buffer), &Size, NULL);
        ok(!Done, "A request of another version was answered\n");
        CloseHandle(Pipe);
    }
    /* Opening the pipe as a client does not ask for the right to serve it, so try to serve it. Everything but the rights is as
       in the service, because other parameters are refused with the same error */
    Done = ImpersonateLoggedOnUser(Tokens[1]);
    ok(Done, "The second user was not impersonated, error %lu\n", GetLastError());
    if (Done)
    {
        Pipe = CreateNamedPipeW(SEARCH_FILES_PIPE, PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED,
                                PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, SEARCH_FILES_INSTANCES,
                                SEARCH_FILES_REPLY_BYTES, sizeof(SEARCH_FILES_REQUEST), 0, NULL);
        Size = GetLastError();
        ok(RevertToSelf(), "The test still runs as the second user, error %lu\n", GetLastError());
        ok(Pipe == INVALID_HANDLE_VALUE && Size == ERROR_ACCESS_DENIED, "A user may serve the pipe, error %lu\n", Size);
        if (Pipe != INVALID_HANDLE_VALUE)
            CloseHandle(Pipe);
    }
    EXPECT(Tokens[1], L"zqshared", L"Open\\zqshared.txt", TRUE);
}

static void
TestUserLimit(void)
{
    SEARCH_FILES_REQUEST Request = { SEARCH_FILES_VERSION, 78, SEARCH_FILES_MAX, L"zqshared" };
    HANDLE Pipes[USER_LIMIT], Extra = INVALID_HANDLE_VALUE;
    DWORD Error;
    UINT i;

    /* Connections of the tests before this one may still be ending */
    Sleep(500);
    /* The first ones never ask anything and count all the same */
    for (i = 0; i < USER_LIMIT; i++)
        Pipes[i] = ConnectAs(Tokens[1]);
    if (ImpersonateLoggedOnUser(Tokens[1]))
    {
        Error = SearchFilesConnect(&Extra);
        RevertToSelf();
        if (Error == ERROR_SUCCESS)
        {
            Error = SearchFilesAsk(Extra, &Request, Reply, sizeof(Buffer), NULL, READ_TIMEOUT_MS);
            CloseHandle(Extra);
        }
        ok(Error != ERROR_SUCCESS && Error != ERROR_TIMEOUT, "One connection more than allowed was not refused, error %lu\n", Error);
    }
    EXPECT(Tokens[0], L"zqshared", L"Open\\zqshared.txt", TRUE);

    Sleep(IDLE_TIMEOUT_MS + 2000);
    for (i = 0; i < USER_LIMIT; i++)
    {
        if (Pipes[i] == INVALID_HANDLE_VALUE)
            continue;
        Error = SearchFilesAsk(Pipes[i], &Request, Reply, sizeof(Buffer), NULL, READ_TIMEOUT_MS);
        ok(Error != ERROR_SUCCESS && Error != ERROR_TIMEOUT, "An idle connection was kept, error %lu\n", Error);
    }
    EXPECT(Tokens[1], L"zqshared", L"Open\\zqshared.txt", TRUE);
    for (i = 0; i < USER_LIMIT; i++)
    {
        if (Pipes[i] != INVALID_HANDLE_VALUE)
            CloseHandle(Pipes[i]);
    }
}

/* A new name, and never a folder that was there before */
static BOOL
MakeRoot(WCHAR Letter)
{
    static ULONG Runs;

    StringCchPrintfW(Root, ARRAYSIZE(Root), L"%c:\\LntIndexTest-%08lx-%lu", Letter, GetCurrentProcessId() ^ (ULONG)GetTickCount64(), ++Runs);
    if (!CreateDirectoryW(Root, NULL))
    {
        ok(FALSE, "%ls was not made, error %lu\n", Root, GetLastError());
        return FALSE;
    }
    SetRights(L"", FULL_EVERYONE);
    return TRUE;
}

static BOOL
IsIndexed(PCWSTR Drive)
{
    WCHAR FileSystem[16];

    return GetDriveTypeW(Drive) == DRIVE_FIXED && GetVolumeInformationW(Drive, NULL, 0, NULL, NULL, NULL, FileSystem, ARRAYSIZE(FileSystem)) &&
           !lstrcmpiW(FileSystem, L"NTFS");
}

static void
TestLostJournal(void)
{
    WCHAR Volume[] = L"\\\\.\\C:", Letter[4], Windows[MAX_PATH], SystemName[64], Name[64], Rights[256], Drive[] = L"C:\\";
    USN_JOURNAL_DATA_V0 Journal;
    DELETE_USN_JOURNAL_DATA Delete;
    HANDLE Handle;
    DWORD Size;
    BOOL Done;

    if (GetEnvironmentVariableW(VOLUME_VARIABLE, Letter, ARRAYSIZE(Letter)) != 2 || Letter[1] != L':')
    {
        skip("Set LIBERNT_TEST_INDEX_VOLUME to the letter of a disposable NTFS volume, such as E:\n");
        return;
    }
    Drive[0] = Volume[4] = Letter[0];
    /* The names of the volumes are compared, for two letters can lead to the same one */
    GetWindowsDirectoryW(Windows, ARRAYSIZE(Windows));
    Windows[3] = UNICODE_NULL;
    if (!GetVolumeNameForVolumeMountPointW(Windows, SystemName, ARRAYSIZE(SystemName)) ||
        !GetVolumeNameForVolumeMountPointW(Drive, Name, ARRAYSIZE(Name)) || !lstrcmpiW(SystemName, Name) || !IsIndexed(Drive))
    {
        ok(FALSE, "%ls is the volume of the system or no fixed NTFS volume\n", Letter);
        return;
    }
    if (!MakeRoot(Letter[0]))
        return;
    StringCchPrintfW(Rights, ARRAYSIZE(Rights), FULL_SYSTEM L"(A;OICI;FA;;;%s)", Sids[0]);
    MakeFolder(L"Open", FULL_EVERYONE);
    MakeFolder(L"Private", Rights);
    MakeFile(L"Open\\zqbefore.txt");
    EXPECT(Tokens[1], L"zqbefore", L"Open\\zqbefore.txt", TRUE);

    Handle = CreateFileW(Volume, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    ok(Handle != INVALID_HANDLE_VALUE, "The volume was not opened, error %lu\n", GetLastError());
    if (Handle == INVALID_HANDLE_VALUE)
    {
        DeleteTree(Root);
        return;
    }
    Done = DeviceIoControl(Handle, FSCTL_QUERY_USN_JOURNAL, NULL, 0, &Journal, sizeof(Journal), &Size, NULL);
    ok(Done, "The service left no journal, error %lu\n", GetLastError());
    Delete.UsnJournalID = Journal.UsnJournalID;
    Delete.DeleteFlags = USN_DELETE_FLAG_DELETE | USN_DELETE_FLAG_NOTIFY;
    if (Done)
    {
        Done = DeviceIoControl(Handle, FSCTL_DELETE_USN_JOURNAL, &Delete, sizeof(Delete), NULL, 0, &Size, NULL);
        ok(Done, "The journal was not deleted, error %lu\n", GetLastError());
    }
    CloseHandle(Handle);
    MakeFile(L"Open\\zqunseen.txt");
    MakeFile(L"Private\\zqunseen.txt");
    EXPECT(Tokens[1], L"zqunseen", L"Open\\zqunseen.txt", TRUE);
    ok(Own() == 1, "%lu names instead of 1\n", Own());
    DeleteTree(Root);
}

static BOOL
MakeUser(UINT Index)
{
    USER_INFO_1 User = { NULL, PASSWORD, 0, USER_PRIV_USER, NULL, NULL, UF_SCRIPT | UF_DONT_EXPIRE_PASSWD };
    BYTE Owner[256];
    DWORD Size;
    NET_API_STATUS Error;
    BOOL Done;

    StringCchPrintfW(Users[Index], ARRAYSIZE(Users[Index]), L"LntIx%08lx%u", GetCurrentProcessId() ^ (ULONG)GetTickCount64(), Index);
    User.usri1_name = Users[Index];
    Error = NetUserAdd(NULL, 1, (PBYTE)&User, NULL);
    ok(Error == NERR_Success, "%ls was not added, error %lu\n", Users[Index], Error);
    UserMade[Index] = Error == NERR_Success;
    if (!UserMade[Index])
        return FALSE;
    Done = LogonUserW(Users[Index], L".", PASSWORD, LOGON32_LOGON_INTERACTIVE, LOGON32_PROVIDER_DEFAULT, &Tokens[Index]);
    ok(Done, "%ls was not logged on, error %lu\n", Users[Index], GetLastError());
    return Done && GetTokenInformation(Tokens[Index], TokenUser, Owner, sizeof(Owner), &Size) &&
           ConvertSidToStringSidW(((TOKEN_USER *)Owner)->User.Sid, &Sids[Index]);
}

static BOOL
WaitForState(SC_HANDLE Service, DWORD State)
{
    ULONGLONG End = GetTickCount64() + SERVICE_TIMEOUT_MS;
    SERVICE_STATUS Status = { 0 };

    while (QueryServiceStatus(Service, &Status) && Status.dwCurrentState != State && GetTickCount64() < End)
        Sleep(50);
    return Status.dwCurrentState == State;
}

START_TEST(Rights)
{
    static DECLSPEC_ALIGN(8) BYTE ConfigBuffer[8192];
    QUERY_SERVICE_CONFIGW *Config = (QUERY_SERVICE_CONFIGW *)ConfigBuffer;
    SC_HANDLE Manager = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT), Service;
    WCHAR Windows[MAX_PATH], Drive[] = L"C:\\";
    SERVICE_STATUS Status;
    BOOL Running, Ready;
    DWORD Size;
    UINT i;

    Service = Manager ? OpenServiceW(Manager, SEARCH_FILES_SERVICE, SERVICE_START | SERVICE_STOP | SERVICE_QUERY_STATUS | SERVICE_QUERY_CONFIG | SERVICE_CHANGE_CONFIG) : NULL;
    ok(Service != NULL, "The service was not opened, error %lu\n", GetLastError());
    if (!Service)
        return;
    GetWindowsDirectoryW(Windows, ARRAYSIZE(Windows));
    Drive[0] = Windows[0];
    if (!IsIndexed(Drive))
    {
        skip("The index only reads NTFS volumes\n");
        return;
    }

    ok(QueryServiceConfigW(Service, Config, sizeof(ConfigBuffer), &Size), "The settings were not read, error %lu\n", GetLastError());
    Running = QueryServiceStatus(Service, &Status) && Status.dwCurrentState == SERVICE_RUNNING;
    if (!Running)
    {
        ok(ChangeServiceConfigW(Service, SERVICE_NO_CHANGE, SERVICE_DEMAND_START, SERVICE_NO_CHANGE, NULL, NULL, NULL, NULL, NULL, NULL, NULL),
           "The service was not allowed to start, error %lu\n", GetLastError());
        ok(StartServiceW(Service, 0, NULL), "The service did not start, error %lu\n", GetLastError());
    }
    Ready = WaitForState(Service, SERVICE_RUNNING);
    ok(Ready, "The service does not run\n");
    for (i = 0; i < ARRAYSIZE(Users); i++)
        Ready = MakeUser(i) && Ready;
    if (Ready && MakeRoot(Drive[0]))
    {
        TestTwoUsers();
        TestListRight();
        TestChanges();
        TestHardLinks();
        TestCrowd();
        TestRestrictedToken();
        TestConnections();
        TestUserLimit();
        DeleteTree(Root);
        TestLostJournal();
    }
    for (i = 0; i < ARRAYSIZE(Users); i++)
    {
        if (Tokens[i])
            CloseHandle(Tokens[i]);
        LocalFree(Sids[i]);
        if (UserMade[i])
            NetUserDel(NULL, Users[i]);
    }
    if (!Running)
    {
        ok(ControlService(Service, SERVICE_CONTROL_STOP, &Status) && WaitForState(Service, SERVICE_STOPPED), "The service did not stop, error %lu\n", GetLastError());
        ChangeServiceConfigW(Service, SERVICE_NO_CHANGE, Config->dwStartType, SERVICE_NO_CHANGE, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
    }
    CloseServiceHandle(Service);
    CloseServiceHandle(Manager);
}
