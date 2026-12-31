/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Tests which files "lntget add" accepts, what it writes and what the removal keeps
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <windows.h>
#include <shlobj.h>
#include <strsafe.h>
#include "../../../../base/applications/cmdutils/lntget/addcodes.h"

#define UNINSTALL_KEY L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\LntGetAdd_"
#define PROGRAM_SIZE 512
#define NSIS_SIZE (PROGRAM_SIZE + 512)
#define ZIP_SIZE (16 * 1024)
#define UNIX_LINK (0120777u << 16)

typedef struct _ZIP
{
    BYTE Data[ZIP_SIZE];
    BYTE Directory[ZIP_SIZE / 4];
    DWORD Size, DirectorySize;
    WORD Count;
} ZIP;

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
    HANDLE File = CreateFileW(Path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    DWORD Written = 0;
    BOOL Good;

    if (File == INVALID_HANDLE_VALUE)
        return FALSE;
    Good = WriteFile(File, Data, Size, &Written, NULL) && Written == Size;
    CloseHandle(File);
    return Good;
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
    Put(g_Zip.Directory, &g_Zip.DirectorySize, 0, 4);
    Put(g_Zip.Directory, &g_Zip.DirectorySize, 0, 4);
    Put(g_Zip.Directory, &g_Zip.DirectorySize, Attributes, 4);
    Put(g_Zip.Directory, &g_Zip.DirectorySize, Offset, 4);
    CopyMemory(g_Zip.Directory + g_Zip.DirectorySize, Name, Length);
    g_Zip.DirectorySize += Length;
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
    if (CreateProcessW(NULL, CommandLine, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &Startup, &Process))
    {
        WaitForSingleObject(Process.hProcess, INFINITE);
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

static void
Remove(PCWSTR Name)
{
    WCHAR Command[1024] = L"";
    DWORD Size = sizeof(Command), ExitCode;
    HKEY Key = OpenEntry(Name, KEY_READ);
    LONG Error;

    ok(Key != NULL, "%ls is not registered\n", Name);
    if (!Key)
        return;
    Error = RegGetValueW(Key, NULL, L"UninstallString", RRF_RT_REG_SZ, NULL, Command, &Size);
    RegCloseKey(Key);
    ok(Error == ERROR_SUCCESS, "%ls has no uninstall command: %ld\n", Name, Error);
    if (Error != ERROR_SUCCESS)
        return;
    ExitCode = Run(Command);
    ok(ExitCode == 0, "The removal of %ls returned 0x%lx: %s\n", Name, ExitCode, g_Output);
    ok(!IsRegistered(Name), "%ls is still registered\n", Name);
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

static void
Test_Program(void)
{
    static const char Mark[] = "[ZoneTransfer]\r\nZoneId=3\r\n";
    BYTE Program[PROGRAM_SIZE], Copy[PROGRAM_SIZE + 1];
    char Text[sizeof(Mark) + 1];
    WCHAR Path[MAX_PATH], Folder[MAX_PATH];
    BOOL Marked;
    DWORD ExitCode, Size;

    MakeProgram(Program, sizeof(Program));
    ok(Save(Join(Path, g_Source, L"LNT Add One.exe"), Program, sizeof(Program)), "No source: %lu\n", GetLastError());
    Marked = Save(Join(Path, g_Source, L"LNT Add One.exe:Zone.Identifier"), Mark, sizeof(Mark) - 1);

    ExitCode = Add(L"LNT Add One.exe", NULL);
    ok(ExitCode == 0, "The program returned 0x%lx: %s\n", ExitCode, g_Output);
    if (ExitCode)
        return;
    Join(Folder, g_Programs, L"LNT Add One");
    Size = Load(Join(Path, Folder, L"LNT Add One.exe"), Copy, sizeof(Copy));
    ok(Size == sizeof(Program) && !memcmp(Copy, Program, sizeof(Program)), "The copy differs, %lu bytes\n", Size);
    ok(Exists(g_Source, L"LNT Add One.exe"), "The original is gone\n");
    ok(Exists(g_Menu, L"LNT Add One.lnk"), "There is no Start menu link\n");
    if (Marked)
    {
        Size = Load(Join(Path, Folder, L"LNT Add One.exe:Zone.Identifier"), Text, sizeof(Text));
        ok(Size == sizeof(Mark) - 1 && !memcmp(Text, Mark, Size), "The Internet mark is lost, %lu bytes\n", Size);
    }
    else
        skip("The file system has no streams\n");

    ok(Save(Join(Path, Folder, L"settings.ini"), Mark, sizeof(Mark) - 1), "No settings: %lu\n", GetLastError());
    ExitCode = Add(L"LNT Add One.exe", NULL);
    ok(ExitCode == LNTGET_ADD_PRESENT, "The second add returned 0x%lx\n", ExitCode);
    ok(Exists(Folder, L"settings.ini"), "The second add replaced the folder\n");

    Remove(L"LNT Add One");
    ok(!Exists(Folder, L"LNT Add One.exe"), "The program is still there\n");
    ok(!Exists(g_Menu, L"LNT Add One.lnk"), "The Start menu link is still there\n");
    ok(Exists(Folder, L"settings.ini"), "The removal deleted a file that it did not write\n");
    DeleteFileW(Join(Path, Folder, L"settings.ini"));
    RemoveDirectoryW(Folder);
    DeleteFileW(Join(Path, g_Source, L"LNT Add One.exe"));
}

static void
Test_Archive(void)
{
    static const char Text[] = "text";
    BYTE Program[PROGRAM_SIZE];
    WCHAR Path[MAX_PATH], Folder[MAX_PATH], Outside[MAX_PATH];
    WCHAR Files[2048];
    DWORD ExitCode, Size = sizeof(Files) - MAX_PATH * sizeof(WCHAR), Length;
    BOOL Linked;
    HKEY Key;

    MakeProgram(Program, sizeof(Program));
    ZeroMemory(&g_Zip, sizeof(g_Zip));
    AddEntry("tool/LNT Add Two.exe", Program, sizeof(Program), sizeof(Program), 0);
    AddEntry("tool/other.exe", Program, sizeof(Program), sizeof(Program), 0);
    AddEntry("tool/data/kept.txt", Text, sizeof(Text), sizeof(Text), 0);
    AddEntry("tool/help/help.txt", Text, sizeof(Text), sizeof(Text), 0);
    ok(SaveZip(Join(Path, g_Source, L"two.zip")), "No archive: %lu\n", GetLastError());

    CheckRefused(L"two.zip", L"LNT Add Two", LNTGET_ADD_CHOOSE);
    ok(strstr(g_Output, LNTGET_ADD_PROGRAM_LINE "tool\\LNT Add Two.exe") != NULL, "The first program is not listed: %s\n", g_Output);
    ok(strstr(g_Output, LNTGET_ADD_PROGRAM_LINE "tool\\other.exe") != NULL, "The second program is not listed: %s\n", g_Output);
    ExitCode = Add(L"two.zip", L"missing.exe");
    ok(ExitCode == ERROR_FILE_NOT_FOUND, "A program that is not in the archive returned 0x%lx\n", ExitCode);
    ExitCode = Add(L"two.zip", L"\"tool\\LNT Add Two.exe\"");
    ok(ExitCode == 0, "The archive returned 0x%lx: %s\n", ExitCode, g_Output);
    if (ExitCode)
        return;
    Join(Folder, g_Programs, L"LNT Add Two");
    ok(Exists(Folder, L"tool\\LNT Add Two.exe") && Exists(Folder, L"tool\\data\\kept.txt"), "A file of the archive is missing\n");

    /* A folder of the program that became a link, and a recorded file outside it, belong to the user */
    CreateDirectoryW(Join(Outside, g_Source, L"outside"), NULL);
    Save(Join(Path, Outside, L"kept.txt"), Text, sizeof(Text));
    Save(Join(Path, Outside, L"listed.txt"), Text, sizeof(Text));
    DeleteFileW(Join(Path, Folder, L"tool\\data\\kept.txt"));
    RemoveDirectoryW(Join(Path, Folder, L"tool\\data"));
    Linked = CreateSymbolicLinkW(Path, Outside, SYMBOLIC_LINK_FLAG_DIRECTORY | SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE);
    if (!Linked)
        skip("No link to a folder: %lu\n", GetLastError());
    Key = OpenEntry(L"LNT Add Two", KEY_READ | KEY_WRITE);
    if (Key && RegQueryValueExW(Key, L"LntGetFiles", NULL, NULL, (BYTE *)Files, &Size) == ERROR_SUCCESS)
    {
        Length = Size / sizeof(WCHAR) - 1;
        StringCchPrintfW(Files + Length, MAX_PATH, L"%s\\listed.txt", Outside);
        Length += lstrlenW(Files + Length) + 1;
        Files[Length++] = UNICODE_NULL;
        RegSetValueExW(Key, L"LntGetFiles", 0, REG_MULTI_SZ, (const BYTE *)Files, Length * sizeof(WCHAR));
    }
    else
        ok(FALSE, "The files are not recorded\n");
    if (Key)
        RegCloseKey(Key);

    Remove(L"LNT Add Two");
    ok(Exists(Outside, L"kept.txt"), "The removal followed a link\n");
    ok(Exists(Outside, L"listed.txt"), "The removal deleted a file outside the program\n");
    ok(!Exists(Folder, L"tool\\LNT Add Two.exe"), "The program is still there\n");
    ok(!Exists(Folder, L"tool\\help"), "An empty folder of the program is still there\n");
    if (Linked)
        RemoveDirectoryW(Join(Path, Folder, L"tool\\data"));
    RemoveDirectoryW(Join(Path, Folder, L"tool"));
    RemoveDirectoryW(Folder);
    DeleteFileW(Join(Path, Outside, L"kept.txt"));
    DeleteFileW(Join(Path, Outside, L"listed.txt"));
    RemoveDirectoryW(Outside);
    DeleteFileW(Join(Path, g_Source, L"two.zip"));
}

static void
Test_Refused(void)
{
    static const BYTE Nsis[] = { 0xEF, 0xBE, 0xAD, 0xDE, 'N', 'u', 'l', 'l', 's', 'o', 'f', 't', 'I', 'n', 's', 't' };
    BYTE Program[NSIS_SIZE];
    WCHAR Path[MAX_PATH];

    MakeProgram(Program, sizeof(Program));
    CopyMemory(Program + PROGRAM_SIZE + sizeof(DWORD), Nsis, sizeof(Nsis));
    Save(Join(Path, g_Source, L"LNT Add Bad.exe"), Program, sizeof(Program));
    CheckRefused(L"LNT Add Bad.exe", L"LNT Add Bad", LNTGET_ADD_INSTALLER);
    Save(Path, "text", 4);
    CheckRefused(L"LNT Add Bad.exe", L"LNT Add Bad", ERROR_BAD_EXE_FORMAT);
    DeleteFileW(Path);

    MakeProgram(Program, sizeof(Program));
    Join(Path, g_Source, L"bad.zip");
    ZeroMemory(&g_Zip, sizeof(g_Zip));
    AddEntry("LNT Add Bad.exe", Program, PROGRAM_SIZE, PROGRAM_SIZE, 0);
    AddEntry("../LNT Add Escape.txt", "text", 4, 4, 0);
    SaveZip(Path);
    CheckRefused(L"bad.zip", L"LNT Add Bad", ERROR_BAD_FORMAT);
    ok(!Exists(g_Programs, L"LNT Add Escape.txt"), "A file left the folder of the archive\n");

    ZeroMemory(&g_Zip, sizeof(g_Zip));
    AddEntry("LNT Add Bad.exe", Program, PROGRAM_SIZE, PROGRAM_SIZE, 0);
    AddEntry("link", "C:\\", 3, 3, UNIX_LINK);
    SaveZip(Path);
    CheckRefused(L"bad.zip", L"LNT Add Bad", ERROR_BAD_FORMAT);

    ZeroMemory(&g_Zip, sizeof(g_Zip));
    AddEntry("LNT Add Bad.exe", Program, PROGRAM_SIZE, PROGRAM_SIZE, 0);
    AddEntry("lie.txt", "0123456789", 10, 4, 0);
    SaveZip(Path);
    CheckRefused(L"bad.zip", L"LNT Add Bad", 0);

    ZeroMemory(&g_Zip, sizeof(g_Zip));
    AddEntry("readme.txt", "text", 4, 4, 0);
    SaveZip(Path);
    CheckRefused(L"bad.zip", L"LNT Add Bad", ERROR_BAD_EXE_FORMAT);
    DeleteFileW(Path);
}

START_TEST(add)
{
    WCHAR Temp[MAX_PATH];

    GetTempPathW(_countof(Temp), Temp);
    StringCchPrintfW(g_Source, _countof(g_Source), L"%slntget_add_%lu", Temp, GetCurrentProcessId());
    ok(CreateDirectoryW(g_Source, NULL), "No folder for the test: %lu\n", GetLastError());
    SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, SHGFP_TYPE_CURRENT, g_Programs);
    StringCchCatW(g_Programs, _countof(g_Programs), L"\\Programs");
    SHGetFolderPathW(NULL, CSIDL_PROGRAMS, NULL, SHGFP_TYPE_CURRENT, g_Menu);
    if (Exists(g_Programs, L"LNT Add One") || Exists(g_Programs, L"LNT Add Two") || Exists(g_Programs, L"LNT Add Bad"))
        skip("A program of the test is already there\n");
    else
    {
        Test_Program();
        Test_Archive();
        Test_Refused();
    }
    RemoveDirectoryW(g_Source);
}
