/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Tests which files "lntget add" accepts, what it writes and what the removal keeps
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <windows.h>
#include <stdio.h>
#include "../include/shellfixture.h"
#include "../../../../base/applications/cmdutils/lntget/addcodes.h"

#define UNINSTALL_KEY L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\LntGetAdd_"
#define PROGRAM_SIZE 512
#define NSIS_SIZE (PROGRAM_SIZE + 512)
#define ZIP_SIZE (16 * 1024)
#define ZIP64_SIZE MAXDWORD
#define UNIX_LINK (0120777u << 16)

typedef struct _ZIP
{
    BYTE Data[ZIP_SIZE];
    BYTE Directory[ZIP_SIZE / 4];
    DWORD Size, DirectorySize;
    WORD Count;
} ZIP;

/* A program is added under the name of its file, so the random name keeps the programs of the user out of the test */
typedef struct _APP
{
    WCHAR Name[32], File[40], Link[40], Folder[MAX_PATH];
    char Entry[40];
} APP;

static WCHAR g_Source[MAX_PATH], g_Programs[MAX_PATH], g_Menu[MAX_PATH];
static char g_Output[8192];
static ZIP g_Zip;

static PCWSTR
Join(PWSTR Path, PCWSTR Folder, PCWSTR Name)
{
    StringCchPrintfW(Path, MAX_PATH, L"%s\\%s", Folder, Name);
    return Path;
}

static BOOL
Exists(PCWSTR Folder, PCWSTR Name)
{
    WCHAR Path[MAX_PATH];

    return GetFileAttributesW(Join(Path, Folder, Name)) != INVALID_FILE_ATTRIBUTES;
}

static BOOL
Save(PCWSTR Path, const void *Data, DWORD Size)
{
    return FixtureFile(Path, Data, Size, 0);
}

static BOOL
Replace(PCWSTR Path, const void *Data, DWORD Size)
{
    return DeleteFileW(Path) && Save(Path, Data, Size);
}

static BOOL
MakeApp(APP *App)
{
    WCHAR Token[FIXTURE_TOKEN];

    if (!FixtureToken(&Token))
        return FALSE;
    StringCchPrintfW(App->Name, _countof(App->Name), L"LNT Add %s", Token);
    StringCchPrintfW(App->File, _countof(App->File), L"%s.exe", App->Name);
    StringCchPrintfW(App->Link, _countof(App->Link), L"%s.lnk", App->Name);
    StringCchPrintfA(App->Entry, _countof(App->Entry), "%ls", App->File);
    Join(App->Folder, g_Programs, App->Name);
    return !Exists(g_Programs, App->Name) && !Exists(g_Menu, App->Link);
}

static DWORD
Load(PCWSTR Path, void *Data, DWORD Size)
{
    HANDLE File = CreateFileW(Path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    DWORD Read = 0;

    if (File == INVALID_HANDLE_VALUE)
        return 0;
    if (!ReadFile(File, Data, Size, &Read, NULL))
        Read = 0;
    CloseHandle(File);
    return Read;
}

static void
MakeProgram(BYTE *Data, DWORD Size)
{
    IMAGE_DOS_HEADER *Dos = (IMAGE_DOS_HEADER *)Data;
    IMAGE_NT_HEADERS64 *Image = (IMAGE_NT_HEADERS64 *)(Data + sizeof(*Dos));

    ZeroMemory(Data, Size);
    Dos->e_magic = IMAGE_DOS_SIGNATURE;
    Dos->e_lfanew = sizeof(*Dos);
    Image->Signature = IMAGE_NT_SIGNATURE;
    Image->FileHeader.Machine = IMAGE_FILE_MACHINE_AMD64;
    Image->FileHeader.SizeOfOptionalHeader = sizeof(Image->OptionalHeader);
    Image->FileHeader.Characteristics = IMAGE_FILE_EXECUTABLE_IMAGE;
    Image->OptionalHeader.Magic = IMAGE_NT_OPTIONAL_HDR64_MAGIC;
    Image->OptionalHeader.Subsystem = IMAGE_SUBSYSTEM_WINDOWS_GUI;
}

static void
Put(BYTE *Data, DWORD *Size, DWORD Value, DWORD Bytes)
{
    while (Bytes--)
    {
        Data[(*Size)++] = (BYTE)Value;
        Value >>= 8;
    }
}

static DWORD
Checksum(const BYTE *Data, DWORD Size)
{
    DWORD Value = 0xFFFFFFFF, Bit;

    while (Size--)
    {
        Value ^= *Data++;
        for (Bit = 0; Bit < 8; Bit++)
            Value = (Value >> 1) ^ ((Value & 1) ? 0xEDB88320 : 0);
    }
    return ~Value;
}

static void
AddEntry(PCSTR Name, const void *Data, DWORD Size, DWORD ClaimedSize, DWORD Attributes)
{
    DWORD Offset = g_Zip.Size, Length = (DWORD)strlen(Name), Sum = Checksum(Data, Size);
    DWORD Extra = ClaimedSize == ZIP64_SIZE ? 12 : 0;

    Put(g_Zip.Data, &g_Zip.Size, 0x04034B50, 4);
    Put(g_Zip.Data, &g_Zip.Size, 20, 2);
    Put(g_Zip.Data, &g_Zip.Size, 0, 4);
    Put(g_Zip.Data, &g_Zip.Size, 0x5A210000, 4);
    Put(g_Zip.Data, &g_Zip.Size, Sum, 4);
    Put(g_Zip.Data, &g_Zip.Size, Size, 4);
    Put(g_Zip.Data, &g_Zip.Size, ClaimedSize, 4);
    Put(g_Zip.Data, &g_Zip.Size, Length, 2);
    Put(g_Zip.Data, &g_Zip.Size, 0, 2);
    CopyMemory(g_Zip.Data + g_Zip.Size, Name, Length);
    g_Zip.Size += Length;
    CopyMemory(g_Zip.Data + g_Zip.Size, Data, Size);
    g_Zip.Size += Size;

    Put(g_Zip.Directory, &g_Zip.DirectorySize, 0x02014B50, 4);
    Put(g_Zip.Directory, &g_Zip.DirectorySize, (3 << 8) | 20, 2);
    Put(g_Zip.Directory, &g_Zip.DirectorySize, 20, 2);
    Put(g_Zip.Directory, &g_Zip.DirectorySize, 0, 4);
    Put(g_Zip.Directory, &g_Zip.DirectorySize, 0x5A210000, 4);
    Put(g_Zip.Directory, &g_Zip.DirectorySize, Sum, 4);
    Put(g_Zip.Directory, &g_Zip.DirectorySize, Size, 4);
    Put(g_Zip.Directory, &g_Zip.DirectorySize, ClaimedSize, 4);
    Put(g_Zip.Directory, &g_Zip.DirectorySize, Length, 2);
    Put(g_Zip.Directory, &g_Zip.DirectorySize, Extra, 2);
    Put(g_Zip.Directory, &g_Zip.DirectorySize, 0, 2);
    Put(g_Zip.Directory, &g_Zip.DirectorySize, 0, 4);
    Put(g_Zip.Directory, &g_Zip.DirectorySize, Attributes, 4);
    Put(g_Zip.Directory, &g_Zip.DirectorySize, Offset, 4);
    CopyMemory(g_Zip.Directory + g_Zip.DirectorySize, Name, Length);
    g_Zip.DirectorySize += Length;
    if (Extra)
    {
        /* The size is 2^64 - 1 */
        Put(g_Zip.Directory, &g_Zip.DirectorySize, 1, 2);
        Put(g_Zip.Directory, &g_Zip.DirectorySize, 8, 2);
        Put(g_Zip.Directory, &g_Zip.DirectorySize, MAXDWORD, 4);
        Put(g_Zip.Directory, &g_Zip.DirectorySize, MAXDWORD, 4);
    }
    g_Zip.Count++;
}

static BOOL
SaveZip(PCWSTR Path)
{
    DWORD Offset = g_Zip.Size;

    CopyMemory(g_Zip.Data + g_Zip.Size, g_Zip.Directory, g_Zip.DirectorySize);
    g_Zip.Size += g_Zip.DirectorySize;
    Put(g_Zip.Data, &g_Zip.Size, 0x06054B50, 4);
    Put(g_Zip.Data, &g_Zip.Size, 0, 4);
    Put(g_Zip.Data, &g_Zip.Size, g_Zip.Count, 2);
    Put(g_Zip.Data, &g_Zip.Size, g_Zip.Count, 2);
    Put(g_Zip.Data, &g_Zip.Size, g_Zip.DirectorySize, 4);
    Put(g_Zip.Data, &g_Zip.Size, Offset, 4);
    Put(g_Zip.Data, &g_Zip.Size, 0, 2);
    return Save(Path, g_Zip.Data, g_Zip.Size);
}

static DWORD
Run(PWSTR CommandLine)
{
    SECURITY_ATTRIBUTES Inherit = { sizeof(Inherit), NULL, TRUE };
    STARTUPINFOW Startup = { sizeof(Startup) };
    PROCESS_INFORMATION Process;
    WCHAR Path[MAX_PATH];
    DWORD ExitCode = MAXDWORD, Read = 0;

    Startup.dwFlags = STARTF_USESTDHANDLES;
    Startup.hStdOutput = CreateFileW(Join(Path, g_Source, L"output.txt"), GENERIC_READ | GENERIC_WRITE,
                                     FILE_SHARE_READ | FILE_SHARE_WRITE, &Inherit, CREATE_ALWAYS, 0, NULL);
    Startup.hStdError = Startup.hStdOutput;
    if (CreateProcessW(NULL, CommandLine, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &Startup, &Process))
    {
        if (WaitForSingleObject(Process.hProcess, FIXTURE_DEADLINE_MS) != WAIT_OBJECT_0)
        {
            ok(FALSE, "%ls does not end\n", CommandLine);
            TerminateProcess(Process.hProcess, MAXDWORD);
            WaitForSingleObject(Process.hProcess, INFINITE);
        }
        GetExitCodeProcess(Process.hProcess, &ExitCode);
        CloseHandle(Process.hThread);
        CloseHandle(Process.hProcess);
    }
    else
        ok(FALSE, "%ls did not start: %lu\n", CommandLine, GetLastError());
    SetFilePointer(Startup.hStdOutput, 0, NULL, FILE_BEGIN);
    ReadFile(Startup.hStdOutput, g_Output, sizeof(g_Output) - 1, &Read, NULL);
    g_Output[Read] = ANSI_NULL;
    CloseHandle(Startup.hStdOutput);
    DeleteFileW(Path);
    return ExitCode;
}

static DWORD
Add(PCWSTR File, PCWSTR Program)
{
    WCHAR CommandLine[1024];

    StringCchPrintfW(CommandLine, _countof(CommandLine), L"lntget.exe add \"%s\\%s\"", g_Source, File);
    if (Program)
    {
        StringCchCatW(CommandLine, _countof(CommandLine), L" --program ");
        StringCchCatW(CommandLine, _countof(CommandLine), Program);
    }
    return Run(CommandLine);
}

static HKEY
OpenEntry(PCWSTR Name, REGSAM Access)
{
    WCHAR Path[MAX_PATH];
    HKEY Key;

    StringCchPrintfW(Path, _countof(Path), L"%s%s", UNINSTALL_KEY, Name);
    return RegOpenKeyExW(HKEY_CURRENT_USER, Path, 0, Access, &Key) == ERROR_SUCCESS ? Key : NULL;
}

static BOOL
IsRegistered(PCWSTR Name)
{
    HKEY Key = OpenEntry(Name, KEY_READ);

    if (Key)
        RegCloseKey(Key);
    return Key != NULL;
}

static DWORD
RunRemoval(PCWSTR Name)
{
    WCHAR Command[1024] = L"";
    DWORD Size = sizeof(Command);
    HKEY Key = OpenEntry(Name, KEY_READ);
    LONG Error;

    ok(Key != NULL, "%ls is not registered\n", Name);
    if (!Key)
        return MAXDWORD;
    Error = RegGetValueW(Key, NULL, L"UninstallString", RRF_RT_REG_SZ, NULL, Command, &Size);
    RegCloseKey(Key);
    ok(Error == ERROR_SUCCESS, "%ls has no uninstall command: %ld\n", Name, Error);
    return Error == ERROR_SUCCESS ? Run(Command) : MAXDWORD;
}

static void
Remove(PCWSTR Name)
{
    DWORD ExitCode = RunRemoval(Name);

    ok(ExitCode == 0, "The removal of %ls returned 0x%lx: %s\n", Name, ExitCode, g_Output);
    ok(!IsRegistered(Name), "%ls is still registered\n", Name);
}

/* Only after "lntget add" made the folder under the random name */
static void
CleanApp(const APP *App)
{
    WCHAR Path[MAX_PATH];

    DeleteFileW(Join(Path, g_Menu, App->Link));
    FixtureRemoveFolder(App->Folder);
    StringCchPrintfW(Path, _countof(Path), L"%s%s", UNINSTALL_KEY, App->Name);
    RegDeleteKeyW(HKEY_CURRENT_USER, Path);
}

static UINT
CountStaging(void)
{
    WIN32_FIND_DATAW Data;
    WCHAR Path[MAX_PATH];
    HANDLE Find = FindFirstFileW(Join(Path, g_Programs, L".lntget-add-*"), &Data);
    UINT Count = 0;

    if (Find == INVALID_HANDLE_VALUE)
        return 0;
    do
        Count++;
    while (FindNextFileW(Find, &Data));
    FindClose(Find);
    return Count;
}

static void
CheckRefused(PCWSTR File, PCWSTR Name, DWORD Expected)
{
    UINT Staging = CountStaging();
    DWORD ExitCode = Add(File, NULL);

    if (Expected)
        ok(ExitCode == Expected, "%ls returned 0x%lx, expected 0x%lx\n", File, ExitCode, Expected);
    else
        ok(ExitCode != 0, "%ls was added\n", File);
    ok(!Exists(g_Programs, Name), "%ls left a folder\n", File);
    ok(!IsRegistered(Name), "%ls left a registration\n", File);
    ok(CountStaging() == Staging, "%ls left a temporary folder\n", File);
}

static BOOL
HasText(PCWSTR Folder, PCWSTR Name, PCSTR Text)
{
    char Data[32];
    WCHAR Path[MAX_PATH];
    DWORD Size = Load(Join(Path, Folder, Name), Data, sizeof(Data));

    return Size == strlen(Text) && !memcmp(Data, Text, Size);
}

static void
Test_Program(void)
{
    static const char Mark[] = "[ZoneTransfer]\r\nZoneId=3\r\n";
    BYTE Program[PROGRAM_SIZE], Copy[PROGRAM_SIZE + 1];
    char Text[sizeof(Mark) + 1];
    WCHAR Path[MAX_PATH], Stream[MAX_PATH];
    BOOL Marked;
    DWORD ExitCode, Size;
    APP App;

    MakeProgram(Program, sizeof(Program));
    if (!MakeApp(&App) || !Save(Join(Path, g_Source, App.File), Program, sizeof(Program)))
    {
        ok(FALSE, "No source: %lu\n", GetLastError());
        return;
    }
    StringCchPrintfW(Stream, _countof(Stream), L"%s:Zone.Identifier", Path);
    Marked = Save(Stream, Mark, sizeof(Mark) - 1);

    ExitCode = Add(App.File, NULL);
    ok(ExitCode == 0, "The program returned 0x%lx: %s\n", ExitCode, g_Output);
    if (ExitCode)
        return;
    Size = Load(Join(Path, App.Folder, App.File), Copy, sizeof(Copy));
    ok(Size == sizeof(Program) && !memcmp(Copy, Program, sizeof(Program)), "The copy differs, %lu bytes\n", Size);
    ok(Exists(g_Source, App.File), "The original is gone\n");
    ok(Exists(g_Menu, App.Link), "There is no Start menu link\n");
    if (Marked)
    {
        StringCchPrintfW(Stream, _countof(Stream), L"%s:Zone.Identifier", Path);
        Size = Load(Stream, Text, sizeof(Text));
        ok(Size == sizeof(Mark) - 1 && !memcmp(Text, Mark, Size), "The Internet mark is lost, %lu bytes\n", Size);
    }
    else
        skip("The file system has no streams\n");

    ok(Save(Join(Path, App.Folder, L"letter.txt"), "mine", 4), "No document: %lu\n", GetLastError());
    ExitCode = Add(App.File, NULL);
    ok(ExitCode == LNTGET_ADD_PRESENT, "The second add returned 0x%lx\n", ExitCode);
    ok(HasText(App.Folder, L"letter.txt", "mine"), "The second add replaced the folder\n");

    Remove(App.Name);
    ok(!Exists(App.Folder, App.File), "The program is still there\n");
    ok(!Exists(g_Menu, App.Link), "The Start menu link is still there\n");
    ok(HasText(App.Folder, L"letter.txt", "mine"), "The removal deleted a document of the user\n");
    ok(strstr(g_Output, "Kept the folder ") != NULL, "Nobody is told about the kept folder: %s\n", g_Output);
    CleanApp(&App);

    ExitCode = Add(App.File, NULL);
    ok(ExitCode == 0, "The program returned 0x%lx: %s\n", ExitCode, g_Output);
    if (!ExitCode)
    {
        Remove(App.Name);
        ok(!Exists(g_Programs, App.Name), "The empty folder is still there\n");
        ok(strstr(g_Output, "Kept the folder ") == NULL, "A folder that is gone is called kept: %s\n", g_Output);
        CleanApp(&App);
    }
}

/* Adds a program with the files that the other tests change: changed.txt, folder.txt, same.txt, data\inner.txt */
static BOOL
AddArchive(APP *App)
{
    BYTE Program[PROGRAM_SIZE];
    WCHAR Path[MAX_PATH];
    DWORD ExitCode;

    MakeProgram(Program, sizeof(Program));
    ZeroMemory(&g_Zip, sizeof(g_Zip));
    if (!MakeApp(App))
        return FALSE;
    AddEntry(App->Entry, Program, sizeof(Program), sizeof(Program), 0);
    AddEntry("changed.txt", "text", 4, 4, 0);
    AddEntry("folder.txt", "text", 4, 4, 0);
    AddEntry("same.txt", "text", 4, 4, 0);
    AddEntry("data/inner.txt", "text", 4, 4, 0);
    ok(SaveZip(Join(Path, g_Source, L"app.zip")), "No archive: %lu\n", GetLastError());
    ExitCode = Add(L"app.zip", NULL);
    ok(ExitCode == 0, "The archive returned 0x%lx: %s\n", ExitCode, g_Output);
    DeleteFileW(Path);
    return ExitCode == 0;
}

static BOOL
Retarget(PCWSTR Link, PCWSTR Target, PCWSTR Arguments)
{
    IShellLinkW *Shell = NULL;
    IPersistFile *File = NULL;
    HRESULT hr = CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **)&Shell);

    if (SUCCEEDED(hr))
        hr = Shell->lpVtbl->QueryInterface(Shell, &IID_IPersistFile, (void **)&File);
    if (SUCCEEDED(hr))
        hr = Shell->lpVtbl->SetPath(Shell, Target);
    if (SUCCEEDED(hr) && Arguments)
        hr = Shell->lpVtbl->SetArguments(Shell, Arguments);
    if (SUCCEEDED(hr))
        hr = File->lpVtbl->Save(File, Link, TRUE);
    if (File)
        File->lpVtbl->Release(File);
    if (Shell)
        Shell->lpVtbl->Release(Shell);
    return SUCCEEDED(hr);
}

static void
Test_Changed(void)
{
    WCHAR Path[MAX_PATH], Folder[MAX_PATH], Target[MAX_PATH];
    APP App;

    if (!AddArchive(&App))
        return;
    /* As long as before, so only the contents tell */
    ok(Replace(Join(Path, App.Folder, L"changed.txt"), "mine", 4), "No change: %lu\n", GetLastError());
    ok(DeleteFileW(Join(Folder, App.Folder, L"folder.txt")) && CreateDirectoryW(Folder, NULL) &&
       Save(Join(Path, Folder, L"letter.txt"), "mine", 4), "No folder in place of the file: %lu\n", GetLastError());
    SetFileAttributesW(Join(Path, App.Folder, L"same.txt"), FILE_ATTRIBUTE_READONLY);
    Join(Target, App.Folder, L"changed.txt");
    ok(Retarget(Join(Path, g_Menu, App.Link), Target, NULL), "No change of the link\n");

    Remove(App.Name);
    ok(HasText(App.Folder, L"changed.txt", "mine"), "A file that the user changed is gone\n");
    ok(HasText(Folder, L"letter.txt", "mine"), "A folder of the user in place of a file is gone\n");
    ok(Exists(g_Menu, App.Link), "A link that the user changed is gone\n");
    ok(!Exists(App.Folder, App.File) && !Exists(App.Folder, L"same.txt"), "An unchanged file is still there\n");
    ok(!Exists(App.Folder, L"data"), "An empty folder of the program is still there\n");
    CleanApp(&App);
}

static void
Test_Interrupted(void)
{
    WCHAR Path[MAX_PATH];
    DWORD ExitCode;
    HANDLE File;
    APP App;

    if (!AddArchive(&App))
        return;
    File = CreateFileW(Join(Path, App.Folder, L"same.txt"), GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
    ok(File != INVALID_HANDLE_VALUE, "No lock: %lu\n", GetLastError());
    ExitCode = RunRemoval(App.Name);
    ok(ExitCode == ERROR_SHARING_VIOLATION, "The removal of a file in use returned 0x%lx\n", ExitCode);
    ok(IsRegistered(App.Name), "The program can no longer be removed\n");
    ok(Exists(App.Folder, L"same.txt"), "The file in use is gone\n");
    if (File != INVALID_HANDLE_VALUE)
        CloseHandle(File);
    Remove(App.Name);
    ok(!Exists(g_Programs, App.Name) && !Exists(g_Menu, App.Link), "The second removal left something\n");
    CleanApp(&App);
}

/* Something of the same name is never replaced, and nothing else stays behind */
static void
Test_Collision(void)
{
    BYTE Program[PROGRAM_SIZE];
    WCHAR Path[MAX_PATH], KeyPath[MAX_PATH], Source[MAX_PATH];
    UINT Staging = CountStaging();
    DWORD ExitCode, Value = 7, Size = sizeof(Value);
    HKEY Key;
    APP App;

    MakeProgram(Program, sizeof(Program));
    if (!MakeApp(&App) || !Save(Join(Source, g_Source, App.File), Program, sizeof(Program)))
    {
        ok(FALSE, "No source: %lu\n", GetLastError());
        return;
    }
    if (Save(Join(Path, g_Menu, App.Link), "mine", 4))
    {
        ExitCode = Add(App.File, NULL);
        ok(ExitCode == LNTGET_ADD_PRESENT, "With a link there, the program returned 0x%lx\n", ExitCode);
        ok(HasText(g_Menu, App.Link, "mine"), "The link of the user is replaced\n");
        ok(!Exists(g_Programs, App.Name) && !IsRegistered(App.Name), "The refused program left something\n");
        DeleteFileW(Path);
    }
    else
        ok(FALSE, "No link: %lu\n", GetLastError());

    if (CreateDirectoryW(App.Folder, NULL))
    {
        Save(Join(Path, App.Folder, L"letter.txt"), "mine", 4);
        ExitCode = Add(App.File, NULL);
        ok(ExitCode == LNTGET_ADD_PRESENT, "With a folder there, the program returned 0x%lx\n", ExitCode);
        ok(HasText(App.Folder, L"letter.txt", "mine") && !Exists(App.Folder, App.File), "The folder of the user is changed\n");
        ok(!Exists(g_Menu, App.Link) && !IsRegistered(App.Name), "The refused program left something\n");
        FixtureRemoveFolder(App.Folder);
    }
    else
        ok(FALSE, "No folder: %lu\n", GetLastError());

    StringCchPrintfW(KeyPath, _countof(KeyPath), L"%s%s", UNINSTALL_KEY, App.Name);
    if (FixtureKey(HKEY_CURRENT_USER, 0, KeyPath, &Key))
    {
        RegSetValueExW(Key, L"Mine", 0, REG_DWORD, (const BYTE *)&Value, sizeof(Value));
        ExitCode = Add(App.File, NULL);
        ok(ExitCode == LNTGET_ADD_PRESENT, "With a registration there, the program returned 0x%lx\n", ExitCode);
        Value = 0;
        ok(RegQueryValueExW(Key, L"Mine", NULL, NULL, (BYTE *)&Value, &Size) == ERROR_SUCCESS && Value == 7 &&
           RegQueryValueExW(Key, L"DisplayName", NULL, NULL, NULL, NULL) == ERROR_FILE_NOT_FOUND,
           "The registration of the user is changed\n");
        ok(!Exists(g_Programs, App.Name) && !Exists(g_Menu, App.Link), "The refused program left something\n");
        RegCloseKey(Key);
        RegDeleteKeyW(HKEY_CURRENT_USER, KeyPath);
    }
    else
        ok(FALSE, "No registration\n");
    ok(CountStaging() == Staging, "A temporary folder is left\n");
    DeleteFileW(Source);
}

static BOOL
AppendText(HKEY Key, PCWSTR Name, PCWSTR Text)
{
    WCHAR Data[8192];
    DWORD Size = sizeof(Data) - (lstrlenW(Text) + 2) * sizeof(WCHAR), Length;

    if (RegQueryValueExW(Key, Name, NULL, NULL, (BYTE *)Data, &Size) != ERROR_SUCCESS)
        return FALSE;
    Length = Size / sizeof(WCHAR) - 1;
    StringCchCopyW(Data + Length, _countof(Data) - Length, Text);
    Length += lstrlenW(Data + Length) + 1;
    Data[Length++] = UNICODE_NULL;
    return RegSetValueExW(Key, Name, 0, REG_MULTI_SZ, (const BYTE *)Data, Length * sizeof(WCHAR)) == ERROR_SUCCESS;
}

/* The new file exists before the old one goes, so the file system cannot give it the same number */
static BOOL
Swap(PCWSTR Path)
{
    BYTE Data[4096];
    WCHAR New[MAX_PATH];
    DWORD Size = Load(Path, Data, sizeof(Data));

    return Size && SUCCEEDED(StringCchPrintfW(New, _countof(New), L"%s.new", Path)) && Save(New, Data, Size) && DeleteFileW(Path) &&
           MoveFileW(New, Path);
}

/* Neither the same contents nor the same target make a file or a link the program's */
static void
Test_Replaced(void)
{
    WCHAR Path[MAX_PATH], Link[MAX_PATH], Target[MAX_PATH];
    UINT i;
    APP App;

    for (i = 0; i < 2; i++)
    {
        if (!AddArchive(&App))
            return;
        Join(Link, g_Menu, App.Link);
        Join(Target, App.Folder, App.File);
        ok(Swap(Join(Path, App.Folder, L"same.txt")), "No other file: %lu\n", GetLastError());
        if (i)
            ok(Swap(Link), "No other link: %lu\n", GetLastError());
        else
            ok(Retarget(Link, Target, L"/mine"), "No arguments in the link\n");

        Remove(App.Name);
        ok(HasText(App.Folder, L"same.txt", "text"), "Another file with the same contents is gone\n");
        ok(Exists(g_Menu, App.Link), i ? "Another link with the same contents is gone\n" : "A link with arguments of the user is gone\n");
        ok(strstr(g_Output, "Kept the link ") != NULL, "Nobody is told about the kept link: %s\n", g_Output);
        ok(!Exists(App.Folder, App.File) && !Exists(App.Folder, L"changed.txt"), "An unchanged file is still there\n");
        CleanApp(&App);
    }
}

/* The line that "lntget add" would write for a file with the contents "text" */
static BOOL
RecordOf(PCWSTR Path, PWSTR Record, DWORD Length)
{
    BY_HANDLE_FILE_INFORMATION Data = { 0 };
    HANDLE File = CreateFileW(Path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    ULARGE_INTEGER Number, Created;
    BOOL Good = File != INVALID_HANDLE_VALUE && GetFileInformationByHandle(File, &Data);

    if (File != INVALID_HANDLE_VALUE)
        CloseHandle(File);
    Number.LowPart = Data.nFileIndexLow;
    Number.HighPart = Data.nFileIndexHigh;
    Created.LowPart = Data.ftCreationTime.dwLowDateTime;
    Created.HighPart = Data.ftCreationTime.dwHighDateTime;
    return Good && SUCCEEDED(StringCchPrintfW(Record, Length,
                                              L"F|4:982d9e3eb996f559e633f4d194def3761d909f5a3b647d1a851fead67c32c9d1:%lu:%I64u:%I64u|%s",
                                              Data.dwVolumeSerialNumber, Number.QuadPart, Created.QuadPart, Path));
}

/* A folder of the program that became a link, and a recorded file outside it, belong to the user */
static void
Test_Outside(void)
{
    WCHAR Path[MAX_PATH], Outside[MAX_PATH], Listed[MAX_PATH], Record[MAX_PATH + 128];
    BOOL Linked;
    HKEY Key;
    APP App;

    if (!AddArchive(&App))
        return;
    if (!CreateDirectoryW(Join(Outside, g_Source, L"outside"), NULL))
    {
        ok(FALSE, "No folder outside: %lu\n", GetLastError());
        CleanApp(&App);
        return;
    }
    Save(Join(Path, Outside, L"inner.txt"), "text", 4);
    Save(Join(Listed, Outside, L"listed.txt"), "text", 4);
    DeleteFileW(Join(Path, App.Folder, L"data\\inner.txt"));
    RemoveDirectoryW(Join(Path, App.Folder, L"data"));
    Linked = CreateSymbolicLinkW(Path, Outside, SYMBOLIC_LINK_FLAG_DIRECTORY | SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE);
    if (!Linked)
        skip("No link to a folder: %lu\n", GetLastError());
    Key = OpenEntry(App.Name, KEY_READ | KEY_WRITE);
    ok(Key && RecordOf(Listed, Record, _countof(Record)) && AppendText(Key, L"LntGetObjects", Record),
       "The file is not recorded\n");
    if (Key)
        RegCloseKey(Key);

    Remove(App.Name);
    ok(HasText(Outside, L"inner.txt", "text"), "The removal followed a link\n");
    ok(HasText(Outside, L"listed.txt", "text"), "The removal deleted a file outside the program\n");
    ok(!Exists(App.Folder, App.File), "The program is still there\n");
    CleanApp(&App);
    FixtureRemoveFolder(Outside);
}

/* A folder that the user made in place of one of the program is empty and has its name, but it is not the program's */
static void
Test_Folders(void)
{
    WCHAR Path[MAX_PATH], Moved[MAX_PATH];
    UINT i;
    APP App;

    for (i = 0; i < 2; i++)
    {
        if (!AddArchive(&App))
            return;
        StringCchPrintfW(Moved, _countof(Moved), L"%s\\moved", g_Source);
        StringCchCopyW(Path, _countof(Path), App.Folder);
        if (!i)
            StringCchCatW(Path, _countof(Path), L"\\data");
        if (!MoveFileW(Path, Moved) || !CreateDirectoryW(Path, NULL))
        {
            ok(FALSE, "No other folder: %lu\n", GetLastError());
            return;
        }
        Remove(App.Name);
        ok(GetFileAttributesW(Path) != INVALID_FILE_ATTRIBUTES, i ? "The program folder of the user is gone\n" : "The folder of the user is gone\n");
        ok(strstr(g_Output, "Kept the folder ") != NULL, "Nobody is told about the kept folder: %s\n", g_Output);
        ok(HasText(Moved, i ? L"data\\inner.txt" : L"inner.txt", "text"), "The removal followed the moved folder\n");
        ok(!Exists(App.Folder, App.File) && !Exists(g_Menu, App.Link), "An unchanged file is still there\n");
        CleanApp(&App);
        FixtureRemoveFolder(Moved);
    }
}

/* The registration names what was made, and a line that nobody understands removes nothing */
static void
Test_Unproven(void)
{
    WCHAR Path[MAX_PATH], Record[MAX_PATH + 128];
    HKEY Key;
    APP App;

    if (!AddArchive(&App))
        return;
    Save(Join(Path, App.Folder, L"mine.txt"), "text", 4);
    StringCchPrintfW(Record, _countof(Record), L"F|-|%s", Path);
    Key = OpenEntry(App.Name, KEY_READ | KEY_WRITE);
    ok(Key && AppendText(Key, L"LntGetObjects", Record) && AppendText(Key, L"LntGetObjects", Path), "No record: %lu\n", GetLastError());
    if (Key)
        RegCloseKey(Key);
    Remove(App.Name);
    ok(HasText(App.Folder, L"mine.txt", "text"), "A file without a proof is gone\n");
    ok(!Exists(App.Folder, App.File) && !Exists(App.Folder, L"data"), "An unchanged file is still there\n");
    CleanApp(&App);
}

static void
Test_Choice(void)
{
    BYTE Program[PROGRAM_SIZE];
    WCHAR Path[MAX_PATH], Wanted[64];
    char Entry[64], Line[96];
    DWORD ExitCode;
    APP App;

    MakeProgram(Program, sizeof(Program));
    ZeroMemory(&g_Zip, sizeof(g_Zip));
    if (!MakeApp(&App))
        return;
    StringCchPrintfA(Entry, _countof(Entry), "tool/%s", App.Entry);
    AddEntry(Entry, Program, sizeof(Program), sizeof(Program), 0);
    AddEntry("tool/other.exe", Program, sizeof(Program), sizeof(Program), 0);
    ok(SaveZip(Join(Path, g_Source, L"two.zip")), "No archive: %lu\n", GetLastError());

    CheckRefused(L"two.zip", App.Name, LNTGET_ADD_CHOOSE);
    StringCchPrintfA(Line, _countof(Line), LNTGET_ADD_PROGRAM_LINE "tool\\%s", App.Entry);
    ok(strstr(g_Output, Line) != NULL, "The first program is not listed: %s\n", g_Output);
    ok(strstr(g_Output, LNTGET_ADD_PROGRAM_LINE "tool\\other.exe") != NULL, "The second program is not listed: %s\n", g_Output);
    ExitCode = Add(L"two.zip", L"missing.exe");
    ok(ExitCode == ERROR_FILE_NOT_FOUND, "A program that is not in the archive returned 0x%lx\n", ExitCode);
    StringCchPrintfW(Wanted, _countof(Wanted), L"\"tool\\%s\"", App.File);
    ExitCode = Add(L"two.zip", Wanted);
    ok(ExitCode == 0, "The archive returned 0x%lx: %s\n", ExitCode, g_Output);
    if (!ExitCode)
    {
        ok(Exists(App.Folder, L"tool\\other.exe"), "A file of the archive is missing\n");
        Remove(App.Name);
        ok(!Exists(g_Programs, App.Name), "The folder of the program is still there\n");
        CleanApp(&App);
    }
    DeleteFileW(Path);
}

static void
CheckArchive(PCSTR Entry, const void *Data, DWORD Size, DWORD ClaimedSize, DWORD Attributes, DWORD Expected)
{
    BYTE Program[PROGRAM_SIZE];
    WCHAR Path[MAX_PATH];
    APP App;

    MakeProgram(Program, sizeof(Program));
    ZeroMemory(&g_Zip, sizeof(g_Zip));
    if (!MakeApp(&App))
        return;
    AddEntry(App.Entry, Program, sizeof(Program), sizeof(Program), 0);
    AddEntry("first.txt", "text", 4, 4, 0);
    AddEntry(Entry, Data, Size, ClaimedSize, Attributes);
    ok(SaveZip(Join(Path, g_Source, L"bad.zip")), "No archive: %lu\n", GetLastError());
    winetest_push_context("%s", Entry);
    CheckRefused(L"bad.zip", App.Name, Expected);
    winetest_pop_context();
    DeleteFileW(Path);
}

static void
Test_Refused(void)
{
    static const BYTE Nsis[] = { 0xEF, 0xBE, 0xAD, 0xDE, 'N', 'u', 'l', 'l', 's', 'o', 'f', 't', 'I', 'n', 's', 't' };
    static const PCSTR Devices[] = { "CON", "prn.txt", "bin/aux.dll", "nul/inner.txt", "COM1", "bin/LPT9 .log", "CONIN$", "conout$.txt",
                                     "com\xC2\xB9.txt" };
    BYTE Program[NSIS_SIZE];
    WCHAR Path[MAX_PATH];
    UINT i;
    APP App;

    if (!MakeApp(&App))
        return;
    MakeProgram(Program, sizeof(Program));
    CopyMemory(Program + PROGRAM_SIZE + sizeof(DWORD), Nsis, sizeof(Nsis));
    Save(Join(Path, g_Source, App.File), Program, sizeof(Program));
    CheckRefused(App.File, App.Name, LNTGET_ADD_INSTALLER);
    Replace(Path, "text", 4);
    CheckRefused(App.File, App.Name, ERROR_BAD_EXE_FORMAT);
    DeleteFileW(Path);

    CheckArchive("../lntescape.txt", "text", 4, 4, 0, ERROR_BAD_FORMAT);
    ok(!Exists(g_Programs, L"lntescape.txt"), "A file left the folder of the archive\n");
    CheckArchive("link", "C:\\", 3, 3, UNIX_LINK, ERROR_BAD_FORMAT);
    CheckArchive("lie.txt", "0123456789", 10, 4, 0, 0);
    CheckArchive("first.txt", "more", 4, 4, 0, ERROR_FILE_EXISTS);
    CheckArchive("FIRST.TXT", "more", 4, 4, 0, ERROR_FILE_EXISTS);
    CheckArchive("huge.txt", "text", 4, ZIP64_SIZE, 0, ERROR_FILE_TOO_LARGE);
    for (i = 0; i < _countof(Devices); i++)
        CheckArchive(Devices[i], "text", 4, 4, 0, ERROR_BAD_FORMAT);

    ZeroMemory(&g_Zip, sizeof(g_Zip));
    AddEntry("readme.txt", "text", 4, 4, 0);
    SaveZip(Join(Path, g_Source, L"bad.zip"));
    CheckRefused(L"bad.zip", App.Name, ERROR_BAD_EXE_FORMAT);
    DeleteFileW(Path);
}

/* The rules for the files of the user in an upgrade of a package, without the network */
static void
Test_SelfTest(void)
{
    WCHAR CommandLine[] = L"lntget.exe selftest";
    DWORD ExitCode = Run(CommandLine);

    ok(ExitCode == 0, "The self-test returned 0x%lx: %s\n", ExitCode, g_Output);
}

START_TEST(add)
{
    HRESULT hr = CoInitialize(NULL);

    if (FAILED(hr) || !FixtureFolder(NULL, L"lntget_add_", &g_Source))
    {
        ok(FALSE, "No folder for the test: 0x%lx, %lu\n", hr, GetLastError());
        if (SUCCEEDED(hr))
            CoUninitialize();
        return;
    }
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, SHGFP_TYPE_CURRENT, g_Programs)) &&
        SUCCEEDED(StringCchCatW(g_Programs, _countof(g_Programs), L"\\Programs")) &&
        SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_PROGRAMS, NULL, SHGFP_TYPE_CURRENT, g_Menu)))
    {
        /* Test_Collision puts a folder there before lntget makes the parent */
        CreateDirectoryW(g_Programs, NULL);
        Test_Program();
        Test_Changed();
        Test_Replaced();
        Test_Interrupted();
        Test_Collision();
        Test_Outside();
        Test_Folders();
        Test_Unproven();
        Test_Choice();
        Test_Refused();
        Test_SelfTest();
    }
    else
        ok(FALSE, "No folder for programs\n");
    FixtureRemoveFolder(g_Source);
    CoUninitialize();
}
