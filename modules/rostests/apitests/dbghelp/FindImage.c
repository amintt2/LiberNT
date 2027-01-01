/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     Tests for the home directory and the search for image and .dbg files
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <windows.h>
#include <dbghelp.h>
#include <stdio.h>
#include <stdarg.h>

typedef PCHAR (WINAPI *GET_HOME)(DWORD, PSTR, size_t);
typedef PWSTR (WINAPI *GET_HOMEW)(DWORD, PWSTR, size_t);
typedef HANDLE (WINAPI *SYM_FIND)(HANDLE, PCSTR, PSTR, PFIND_DEBUG_FILE_CALLBACK, PVOID);
typedef HANDLE (WINAPI *SYM_FINDW)(HANDLE, PCWSTR, PWSTR, PFIND_DEBUG_FILE_CALLBACKW, PVOID);

/* CreateDirectory takes 12 characters less than MAX_PATH, so that a file with a short name still fits */
#define MAX_DIRECTORY (MAX_PATH - 12)
#define LONGEST_DIRECTORY "\\one\\Symbols\\dll"
#define LONGEST_FILE "\\one\\Symbols\\dll\\first.dbg"
/* The longest root, without its terminator, below which every name of this test fits */
#define MAX_ROOT min(MAX_DIRECTORY - sizeof(LONGEST_DIRECTORY), MAX_PATH - sizeof(LONGEST_FILE))
#define ROOT_NAME "dbghelp_find_%08lx_%08lx"
#define ROOT_NAME_LENGTH (sizeof("dbghelp_find_") - 1 + 8 + 1 + 8)

static CHAR Root[MAX_PATH];

/* Never leaves a cut off name behind: that could be the name of something else */
static BOOL Format(PSTR Buffer, SIZE_T Size, PCSTR Text, ...)
{
    va_list Arguments;
    INT Length;

    va_start(Arguments, Text);
    Length = _vsnprintf(Buffer, Size, Text, Arguments);
    va_end(Arguments);
    if (Length >= 0 && (SIZE_T)Length < Size)
        return TRUE;
    Buffer[0] = ANSI_NULL;
    return FALSE;
}

struct filter
{
    ULONG Calls;
    PCSTR Reject;
};

static BOOL CALLBACK Filter(HANDLE File, PCSTR Path, PVOID Context)
{
    struct filter *Search = Context;

    Search->Calls++;
    ok(GetFileType(File) == FILE_TYPE_DISK, "%s: bad handle\n", Path);
    return !Search->Reject || !strstr(Path, Search->Reject);
}

static BOOL MakeFile(PCSTR Name)
{
    CHAR Path[MAX_PATH];
    HANDLE File;

    if (!Format(Path, ARRAYSIZE(Path), "%s\\%s", Root, Name))
    {
        ok(FALSE, "%s does not fit below %s\n", Name, Root);
        return FALSE;
    }
    File = CreateFileA(Path, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    ok(File != INVALID_HANDLE_VALUE, "%s: %lu\n", Path, GetLastError());
    if (File == INVALID_HANDLE_VALUE)
        return FALSE;
    CloseHandle(File);
    return TRUE;
}

static VOID CheckFound(ULONG Line, HANDLE Handle, PCSTR Path, PCSTR Name)
{
    CHAR Expected[MAX_PATH];

    if (!Name)
    {
        ok_(__FILE__, Line)(!Handle, "Found %s\n", Path);
        if (Handle)
            CloseHandle(Handle);
        return;
    }
    ok_(__FILE__, Line)(Format(Expected, ARRAYSIZE(Expected), "%s\\%s", Root, Name), "%s is too long\n", Name);
    ok_(__FILE__, Line)(Handle != NULL, "%s not found: %lu\n", Name, GetLastError());
    if (!Handle)
        return;
    ok_(__FILE__, Line)(!lstrcmpiA(Path, Expected), "Got %s, expected %s\n", Path, Expected);
    CloseHandle(Handle);
}

static VOID TestFind(HMODULE Module)
{
    static const PCSTR Dirs[] = { "\\one", "\\two", "\\one\\Symbols", "\\one\\Symbols\\dll", "\\one\\dll" };
    static const PCSTR Files[] = { "one\\first.dll", "two\\first.dll", "two\\second.dll", "one\\Symbols\\dll\\first.dbg",
                                   "one\\dll\\first.dbg", "one\\first.dbg", "two\\second.dbg" };
    SYM_FIND FindImage = (SYM_FIND)GetProcAddress(Module, "SymFindExecutableImage");
    SYM_FIND FindDebug = (SYM_FIND)GetProcAddress(Module, "SymFindDebugInfoFile");
    SYM_FINDW FindImageW = (SYM_FINDW)GetProcAddress(Module, "SymFindExecutableImageW");
    HANDLE Process = GetCurrentProcess(), Handle;
    CHAR Path[2 * MAX_PATH + 2], Found[MAX_PATH + 1];
    WCHAR FoundW[MAX_PATH + 1];
    struct filter Search;
    ULONG DirCount = 0, FileCount = 0;

    ok(FindImage && FindDebug && FindImageW, "Exports missing\n");
    if (!FindImage || !FindDebug || !FindImageW)
        return;
    for (; DirCount < ARRAYSIZE(Dirs); DirCount++)
    {
        BOOL Created = Format(Path, MAX_DIRECTORY, "%s%s", Root, Dirs[DirCount]) && CreateDirectoryA(Path, NULL);

        ok(Created, "%s below %s: %lu\n", Dirs[DirCount], Root, GetLastError());
        if (!Created)
            goto Done;
    }
    for (; FileCount < ARRAYSIZE(Files); FileCount++)
    {
        if (!MakeFile(Files[FileCount]))
            goto Done;
    }

    if (!Format(Path, ARRAYSIZE(Path), "%s\\one;%s\\two", Root, Root) || !SymInitialize(Process, Path, FALSE))
    {
        ok(FALSE, "SymInitialize failed: %lu\n", GetLastError());
        goto Done;
    }

    CheckFound(__LINE__, FindImage(Process, "first.dll", Found, NULL, NULL), Found, "one\\first.dll");
    CheckFound(__LINE__, FindImage(Process, "second.dll", Found, NULL, NULL), Found, "two\\second.dll");
    CheckFound(__LINE__, FindImage(Process, "third.dll", Found, NULL, NULL), Found, NULL);
    memset(&Search, 0, sizeof(Search));
    Search.Reject = "\\one\\";
    CheckFound(__LINE__, FindImage(Process, "first.dll", Found, Filter, &Search), Found, "two\\first.dll");
    ok(Search.Calls == 2, "%lu calls\n", Search.Calls);
    memset(&Search, 0, sizeof(Search));
    Search.Reject = "first";
    CheckFound(__LINE__, FindImage(Process, "first.dll", Found, Filter, &Search), Found, NULL);
    ok(Search.Calls == 2, "%lu calls\n", Search.Calls);
    Handle = FindImageW(Process, L"second.dll", FoundW, NULL, NULL);
    WideCharToMultiByte(CP_ACP, 0, FoundW, -1, Found, ARRAYSIZE(Found), NULL, NULL);
    CheckFound(__LINE__, Handle, Found, "two\\second.dll");
    CheckFound(__LINE__, FindExecutableImageEx("second.dll", Path, Found, NULL, NULL), Found, "two\\second.dll");

    /* a name with another extension is looked up below that extension first */
    CheckFound(__LINE__, FindDebug(Process, "first.dll", Found, NULL, NULL), Found, "one\\Symbols\\dll\\first.dbg");
    memset(&Search, 0, sizeof(Search));
    Search.Reject = "\\Symbols\\";
    CheckFound(__LINE__, FindDebug(Process, "first.dll", Found, Filter, &Search), Found, "one\\dll\\first.dbg");
    Search.Reject = "\\dll\\";
    CheckFound(__LINE__, FindDebug(Process, "first.dll", Found, Filter, &Search), Found, "one\\first.dbg");
    CheckFound(__LINE__, FindDebug(Process, "first.dbg", Found, NULL, NULL), Found, "one\\first.dbg");
    CheckFound(__LINE__, FindDebug(Process, "second.dll", Found, NULL, NULL), Found, "two\\second.dbg");
    CheckFound(__LINE__, FindDebug(Process, "third.dbg", Found, NULL, NULL), Found, NULL);
    CheckFound(__LINE__, FindDebugInfoFileEx("second.dbg", Path, Found, NULL, NULL), Found, "two\\second.dbg");
    ok(Format(Path, ARRAYSIZE(Path), "%s\\one\\first.dbg", Root), "The path is too long\n");
    Found[0] = 0;
    CheckFound(__LINE__, FindDebugInfoFile(Path, NULL, Found), Found, "one\\first.dbg");
    SetLastError(0xdeadbeef);
    ok(!FindImage((HANDLE)(ULONG_PTR)0x1234, "first.dll", Found, NULL, NULL) && GetLastError() == ERROR_INVALID_HANDLE,
       "Unknown process: %lu\n", GetLastError());
    SymCleanup(Process);

Done:
    /* Only what was created above */
    while (FileCount-- > 0)
    {
        ok(Format(Path, MAX_PATH, "%s\\%s", Root, Files[FileCount]) && DeleteFileA(Path),
           "%s was not deleted: %lu\n", Files[FileCount], GetLastError());
    }
    while (DirCount-- > 0)
    {
        ok(Format(Path, MAX_PATH, "%s%s", Root, Dirs[DirCount]) && RemoveDirectoryA(Path),
           "%s was not removed: %lu\n", Dirs[DirCount], GetLastError());
    }
}

static VOID TestHome(HMODULE Module)
{
    GET_HOME GetHome = (GET_HOME)GetProcAddress(Module, "SymGetHomeDirectory");
    GET_HOMEW GetHomeW = (GET_HOMEW)GetProcAddress(Module, "SymGetHomeDirectoryW");
    CHAR Dir[MAX_PATH], Expected[MAX_PATH];
    WCHAR DirW[MAX_PATH];
    HANDLE Process = GetCurrentProcess();

    ok(GetHome && GetHomeW, "Exports missing\n");
    if (!GetHome || !GetHomeW)
        return;
    ok(GetHome(hdBase, Dir, ARRAYSIZE(Dir)) == Dir && Dir[0], "No default directory: %lu\n", GetLastError());

    ok(SymSetHomeDirectory(Process, Root) == Root, "SymSetHomeDirectory failed: %lu\n", GetLastError());
    ok(GetHome(hdBase, Dir, ARRAYSIZE(Dir)) == Dir && !lstrcmpiA(Dir, Root), "Home %s\n", Dir);
    ok(Format(Expected, ARRAYSIZE(Expected), "%s\\sym", Root), "The path is too long\n");
    ok(GetHome(hdSym, Dir, ARRAYSIZE(Dir)) == Dir && !lstrcmpiA(Dir, Expected), "Symbols %s\n", Dir);
    ok(Format(Expected, ARRAYSIZE(Expected), "%s\\src", Root), "The path is too long\n");
    ok(GetHomeW(hdSrc, DirW, ARRAYSIZE(DirW)) == DirW, "W failed: %lu\n", GetLastError());
    WideCharToMultiByte(CP_ACP, 0, DirW, -1, Dir, ARRAYSIZE(Dir), NULL, NULL);
    ok(!lstrcmpiA(Dir, Expected), "Sources %s\n", Dir);
    ok(!GetHome(hdBase, Dir, strlen(Root)), "Fits without a terminator\n");
    ok(GetHome(hdBase, Dir, strlen(Root) + 1) == Dir, "Exact size failed: %lu\n", GetLastError());
    ok(!GetHome(17, Dir, ARRAYSIZE(Dir)), "Unknown type accepted\n");
    ok(SymSetHomeDirectory(Process, NULL) != NULL, "Reset failed: %lu\n", GetLastError());
    ok(GetHome(hdBase, Dir, ARRAYSIZE(Dir)) == Dir && lstrcmpiA(Dir, Root), "Still %s\n", Dir);
}

/* The temporary directory with its backslash. Fails when it cannot be read or does not fit. */
static BOOL GetTemp(PSTR Temp, DWORD Size)
{
    DWORD Length;

    Length = GetTempPathA(Size, Temp);
    if (Length == 0 || Length >= Size)
        return FALSE;
    Length = GetLongPathNameA(Temp, Temp, Size);
    return Length != 0 && Length < Size;
}

/* Names a new directory. Nothing is created unless all names of the test fit below it. */
static BOOL GetRoot(VOID)
{
    CHAR Temp[MAX_PATH];

    return GetTemp(Temp, ARRAYSIZE(Temp)) &&
           Format(Root, MAX_ROOT + 1, "%s" ROOT_NAME, Temp, GetCurrentProcessId(), GetTickCount());
}

static VOID TestInRoot(HMODULE Module)
{
    BOOL Ret;

    /* The directory is new, so all that is in it belongs to this run */
    Ret = CreateDirectoryA(Root, NULL);
    ok(Ret, "%s: %lu\n", Root, GetLastError());
    if (!Ret)
        return;
    TestFind(Module);
    TestHome(Module);
    ok(RemoveDirectoryA(Root), "%s: %lu\n", Root, GetLastError());
}

/* The longest temporary directory that leaves room for the test, and one that is a character longer */
static VOID TestLongTemp(HMODULE Module)
{
    CHAR Temp[MAX_PATH], Long[MAX_PATH], Saved[MAX_PATH];
    SIZE_T Used, Length;
    DWORD SavedLength;
    ULONG Extra;
    BOOL Ret;

    SetLastError(ERROR_SUCCESS);
    SavedLength = GetEnvironmentVariableA("TMP", Saved, ARRAYSIZE(Saved));
    if (SavedLength >= ARRAYSIZE(Saved) || (SavedLength == 0 && GetLastError() != ERROR_ENVVAR_NOT_FOUND))
    {
        skip("TMP could not be restored\n");
        return;
    }

    for (Extra = 0; Extra < 2; Extra++)
    {
        /* Without its backslash, which GetTempPath adds */
        Length = MAX_ROOT - ROOT_NAME_LENGTH - 1 + Extra;
        if (!GetTemp(Temp, ARRAYSIZE(Temp)) ||
            !Format(Long, ARRAYSIZE(Long), "%sdbghelp_temp_%08lx_%08lx_", Temp, GetCurrentProcessId(), GetTickCount()) ||
            (Used = strlen(Long)) > Length)
        {
            skip("The temporary directory is too long already\n");
            return;
        }
        memset(Long + Used, 'x', Length - Used);
        Long[Length] = ANSI_NULL;

        Ret = CreateDirectoryA(Long, NULL);
        ok(Ret, "%s: %lu\n", Long, GetLastError());
        if (!Ret)
            return;
        Ret = SetEnvironmentVariableA("TMP", Long);
        ok(Ret, "TMP was not set: %lu\n", GetLastError());
        if (Ret)
        {
            Ret = GetRoot();
            ok(Ret == !Extra, "Directory with %lu characters: %d, %s\n", (ULONG)Length, Ret, Root);
            if (Ret && !Extra)
            {
                ok(strlen(Root) == MAX_ROOT, "%s has %lu characters\n", Root, (ULONG)strlen(Root));
                TestInRoot(Module);
            }
            ok(SetEnvironmentVariableA("TMP", SavedLength ? Saved : NULL), "TMP was not restored: %lu\n", GetLastError());
        }
        ok(RemoveDirectoryA(Long), "%s: %lu\n", Long, GetLastError());
    }
}

START_TEST(FindImage)
{
    HMODULE Module = LoadLibraryW(L"dbghelp.dll");

    ok(Module != NULL, "dbghelp.dll was not loaded: %lu\n", GetLastError());
    if (!Module)
        return;
    if (GetRoot())
    {
        TestInRoot(Module);
        TestLongTemp(Module);
    }
    else
    {
        skip("The temporary directory is missing or too long\n");
    }
    FreeLibrary(Module);
}
