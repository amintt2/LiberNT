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

typedef PCHAR (WINAPI *GET_HOME)(DWORD, PSTR, size_t);
typedef PWSTR (WINAPI *GET_HOMEW)(DWORD, PWSTR, size_t);
typedef HANDLE (WINAPI *SYM_FIND)(HANDLE, PCSTR, PSTR, PFIND_DEBUG_FILE_CALLBACK, PVOID);
typedef HANDLE (WINAPI *SYM_FINDW)(HANDLE, PCWSTR, PWSTR, PFIND_DEBUG_FILE_CALLBACKW, PVOID);

static CHAR Root[MAX_PATH];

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

    sprintf(Path, "%s\\%s", Root, Name);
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
    sprintf(Expected, "%s\\%s", Root, Name);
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
    LONG i;

    ok(FindImage && FindDebug && FindImageW, "Exports missing\n");
    if (!FindImage || !FindDebug || !FindImageW)
        return;
    for (i = 0; i < ARRAYSIZE(Dirs); i++)
    {
        sprintf(Path, "%s%s", Root, Dirs[i]);
        ok(CreateDirectoryA(Path, NULL), "%s: %lu\n", Path, GetLastError());
    }
    for (i = 0; i < ARRAYSIZE(Files); i++)
    {
        if (!MakeFile(Files[i]))
            goto Done;
    }

    sprintf(Path, "%s\\one;%s\\two", Root, Root);
    ok(SymInitialize(Process, Path, FALSE), "SymInitialize failed: %lu\n", GetLastError());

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
    sprintf(Path, "%s\\one\\first.dbg", Root);
    Found[0] = 0;
    CheckFound(__LINE__, FindDebugInfoFile(Path, NULL, Found), Found, "one\\first.dbg");
    SetLastError(0xdeadbeef);
    ok(!FindImage((HANDLE)(ULONG_PTR)0x1234, "first.dll", Found, NULL, NULL) && GetLastError() == ERROR_INVALID_HANDLE,
       "Unknown process: %lu\n", GetLastError());
    SymCleanup(Process);

Done:
    for (i = 0; i < ARRAYSIZE(Files); i++)
    {
        sprintf(Path, "%s\\%s", Root, Files[i]);
        DeleteFileA(Path);
    }
    for (i = ARRAYSIZE(Dirs) - 1; i >= 0; i--)
    {
        sprintf(Path, "%s%s", Root, Dirs[i]);
        RemoveDirectoryA(Path);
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
    sprintf(Expected, "%s\\sym", Root);
    ok(GetHome(hdSym, Dir, ARRAYSIZE(Dir)) == Dir && !lstrcmpiA(Dir, Expected), "Symbols %s\n", Dir);
    sprintf(Expected, "%s\\src", Root);
    ok(GetHomeW(hdSrc, DirW, ARRAYSIZE(DirW)) == DirW, "W failed: %lu\n", GetLastError());
    WideCharToMultiByte(CP_ACP, 0, DirW, -1, Dir, ARRAYSIZE(Dir), NULL, NULL);
    ok(!lstrcmpiA(Dir, Expected), "Sources %s\n", Dir);
    ok(!GetHome(hdBase, Dir, strlen(Root)), "Fits without a terminator\n");
    ok(GetHome(hdBase, Dir, strlen(Root) + 1) == Dir, "Exact size failed: %lu\n", GetLastError());
    ok(!GetHome(17, Dir, ARRAYSIZE(Dir)), "Unknown type accepted\n");
    ok(SymSetHomeDirectory(Process, NULL) != NULL, "Reset failed: %lu\n", GetLastError());
    ok(GetHome(hdBase, Dir, ARRAYSIZE(Dir)) == Dir && lstrcmpiA(Dir, Root), "Still %s\n", Dir);
}

START_TEST(FindImage)
{
    HMODULE Module = LoadLibraryW(L"dbghelp.dll");
    CHAR Temp[MAX_PATH];

    GetTempPathA(ARRAYSIZE(Temp), Temp);
    GetLongPathNameA(Temp, Temp, ARRAYSIZE(Temp));
    /* The directory is new, so all that is in it belongs to this run */
    sprintf(Root, "%sdbghelp_find_%lx_%lx", Temp, GetCurrentProcessId(), GetTickCount());
    if (!CreateDirectoryA(Root, NULL))
    {
        ok(FALSE, "%s: %lu\n", Root, GetLastError());
        return;
    }
    TestFind(Module);
    TestHome(Module);
    ok(RemoveDirectoryA(Root), "%s: %lu\n", Root, GetLastError());
}
