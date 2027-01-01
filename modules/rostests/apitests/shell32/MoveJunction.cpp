/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests that moving a folder leaves alone what is behind its junctions and links
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#define WIN32_NO_STATUS
#include <apitest.h>
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <strsafe.h>
#include "junction.h"

#ifndef SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE
#define SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE 2
#endif

static WCHAR Root[MAX_PATH], Kept[MAX_PATH], Sentinel[MAX_PATH], Name[64];

static BOOL
MakeLink(PCWSTR Link, BOOL Symbolic)
{
    if (!Symbolic)
        return MakeJunction(Link, Kept);
    return CreateSymbolicLinkW(Link, Kept, SYMBOLIC_LINK_FLAG_DIRECTORY | SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE);
}

static BOOL
IsLink(PCWSTR Path)
{
    DWORD Attributes = GetFileAttributesW(Path);

    return Attributes != INVALID_FILE_ATTRIBUTES && (Attributes & FILE_ATTRIBUTE_REPARSE_POINT);
}

static int
Operate(UINT Function, PCWSTR Source, PCWSTR Target)
{
    WCHAR From[MAX_PATH + 1] = L"", To[MAX_PATH + 1] = L"";
    SHFILEOPSTRUCTW Operation = { NULL, Function, From, To, FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI };

    if (FAILED(StringCchCopyW(From, MAX_PATH, Source)) || FAILED(StringCchCopyW(To, MAX_PATH, Target)))
        return ERROR_FILENAME_EXCED_RANGE;
    return SHFileOperationW(&Operation);
}

static HRESULT
MoveItem(PCWSTR Source, PCWSTR Folder)
{
    IFileOperation *Operation;
    IShellItem *Item = NULL, *Target = NULL;
    HRESULT Result = CoCreateInstance(CLSID_FileOperation, NULL, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&Operation));

    if (FAILED(Result))
        return Result;
    Result = SHCreateItemFromParsingName(Source, NULL, IID_PPV_ARGS(&Item));
    if (SUCCEEDED(Result))
        Result = SHCreateItemFromParsingName(Folder, NULL, IID_PPV_ARGS(&Target));
    if (SUCCEEDED(Result))
        Result = Operation->SetOperationFlags(FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI);
    if (SUCCEEDED(Result))
        Result = Operation->MoveItem(Item, Target, NULL, NULL);
    if (SUCCEEDED(Result))
        Result = Operation->PerformOperations();
    if (Target)
        Target->Release();
    if (Item)
        Item->Release();
    Operation->Release();
    return Result;
}

/* Every name that a test can leave in a folder; a link goes alone */
static void
Clean(PCWSTR Folder)
{
    static const PCWSTR Names[] =
    {
        L"to\\folder\\link\\sentinel.txt", L"to\\folder\\link", L"to\\folder\\own.txt", L"to\\folder", L"to\\link\\sentinel.txt",
        L"to\\link", L"to\\own.txt", L"to", L"folder\\link", L"folder\\own.txt", L"folder", L"link",
    };
    WCHAR Path[MAX_PATH], Parent[MAX_PATH];
    DWORD Attributes;

    for (UINT Index = 0; Index < _countof(Names); ++Index)
    {
        PathCombineW(Path, Folder, Names[Index]);
        StringCchCopyW(Parent, _countof(Parent), Path);
        PathRemoveFileSpecW(Parent);
        Attributes = GetFileAttributesW(Path);
        if (Attributes == INVALID_FILE_ATTRIBUTES || IsLink(Parent))
            continue;
        if (Attributes & FILE_ATTRIBUTE_DIRECTORY)
            RemoveDirectoryW(Path);
        else
            DeleteFileW(Path);
    }
}

static BOOL
MakeFolder(PCWSTR Base, BOOL Symbolic)
{
    WCHAR Folder[MAX_PATH], Path[MAX_PATH];

    return CreateDirectoryW(PathCombineW(Folder, Root, L"folder"), NULL) &&
           MakeFile(PathCombineW(Path, Folder, L"own.txt")) &&
           MakeLink(PathCombineW(Path, Folder, L"link"), Symbolic) &&
           CreateDirectoryW(PathCombineW(Path, Base, L"to"), NULL);
}

static void
TestMove(PCWSTR Base, BOOL Symbolic, BOOL CanLink)
{
    WCHAR Folder[MAX_PATH], Link[MAX_PATH], To[MAX_PATH], Path[MAX_PATH];
    PCSTR Kind = Symbolic ? "symbolic link" : "junction";
    int Result;

    PathCombineW(Folder, Root, L"folder");
    PathCombineW(To, Base, L"to");
    if (!MakeFolder(Base, Symbolic))
    {
        skip("%S, %s: the folder could not be made: %lu\n", Base, Kind, GetLastError());
        Clean(Base);
        Clean(Root);
        return;
    }
    Result = Operate(FO_MOVE, Folder, To);
    ok(IsThere(Sentinel), "%S, %s: moving the folder took the file behind it\n", Base, Kind);
    PathCombineW(Path, To, L"folder\\link");
    PathCombineW(Link, Folder, L"link");
    if (CanLink)
    {
        ok(Result == 0, "%S, %s: moving the folder returned %d\n", Base, Kind, Result);
        ok(IsLink(Path), "%S, %s: it is no link any more\n", Base, Kind);
        ok(!IsThere(Folder), "%S, %s: the folder is still there\n", Base, Kind);
    }
    else
    {
        ok(Result != 0, "%S, %s: moving the folder returned no error\n", Base, Kind);
        ok(IsLink(Link), "%S, %s: the link was not copied and is gone\n", Base, Kind);
        ok(!IsThere(Path), "%S, %s: half a copy is left\n", Base, Kind);
    }
    Clean(Base);
    Clean(Root);

    PathCombineW(Link, Root, L"link");
    ok(CreateDirectoryW(To, NULL) && MakeLink(Link, Symbolic), "%S, %s: not made: %lu\n", Base, Kind, GetLastError());
    Result = Operate(FO_MOVE, Link, To);
    ok(IsThere(Sentinel), "%S, %s: moving it took the file behind it\n", Base, Kind);
    ok((Result == 0) == CanLink, "%S, %s: moving it returned %d\n", Base, Kind, Result);
    ok(IsLink(CanLink ? PathCombineW(Path, To, L"link") : Link), "%S, %s: the link is gone\n", Base, Kind);
    ok(IsThere(Link) == !CanLink, "%S, %s: the source is wrong\n", Base, Kind);
    Clean(Base);
    Clean(Root);
}

/* The target has a real folder with the name of the link */
static void
TestMerge(BOOL Symbolic, BOOL Interface)
{
    WCHAR Folder[MAX_PATH], To[MAX_PATH], Path[MAX_PATH], Link[MAX_PATH];
    PCSTR Kind = Symbolic ? "symbolic link" : "junction";
    HRESULT Result;

    PathCombineW(Folder, Root, L"folder");
    PathCombineW(To, Root, L"to");
    PathCombineW(Link, Folder, L"link");
    if (!MakeFolder(Root, Symbolic) || !CreateDirectoryW(PathCombineW(Path, To, L"folder"), NULL) ||
        !CreateDirectoryW(PathCombineW(Path, To, L"folder\\link"), NULL))
    {
        skip("Merge, %s: the folders could not be made: %lu\n", Kind, GetLastError());
        Clean(Root);
        return;
    }
    Result = Interface ? MoveItem(Folder, To) : Operate(FO_MOVE, Folder, To);
    trace("Merge, %s, interface %d: %#lx\n", Kind, Interface, Result);
    ok(IsThere(Sentinel), "Merge, %s, interface %d: the file behind it was taken\n", Kind, Interface);
    ok(IsLink(Link) || IsLink(Path), "Merge, %s, interface %d: the link is gone\n", Kind, Interface);
    Clean(Root);
}

static void
TestRename(BOOL Symbolic)
{
    WCHAR Link[MAX_PATH], To[MAX_PATH];
    PCSTR Kind = Symbolic ? "symbolic link" : "junction";
    int Result;

    PathCombineW(Link, Root, L"link");
    PathCombineW(To, Root, L"to");
    if (!MakeLink(Link, Symbolic) || !CreateDirectoryW(To, NULL))
    {
        skip("Rename, %s: not made: %lu\n", Kind, GetLastError());
        Clean(Root);
        return;
    }
    Result = Operate(FO_RENAME, Link, To);
    trace("Rename, %s: %d\n", Kind, Result);
    ok(IsThere(Sentinel), "Rename, %s: the file behind it was taken\n", Kind);
    ok(IsLink(Link) || IsLink(To), "Rename, %s: the link is gone\n", Kind);
    Clean(Root);
}

static void
TestVolumes(void)
{
    WCHAR Drive[] = L"A:\\", Base[MAX_PATH], Link[MAX_PATH];
    DWORD Drives = GetLogicalDrives(), Flags, Tested = 0;

    for (; Drives; Drives >>= 1, ++Drive[0])
    {
        if (!(Drives & 1) || PathIsSameRootW(Drive, Root) || GetDriveTypeW(Drive) != DRIVE_FIXED ||
            !GetVolumeInformationW(Drive, NULL, 0, NULL, NULL, &Flags, NULL, 0) ||
            !CreateDirectoryW(PathCombineW(Base, Drive, Name), NULL))
        {
            continue;
        }
        ++Tested;
        trace("The other volume is %S, flags %#lx\n", Drive, Flags);
        TestMove(Base, FALSE, (Flags & FILE_SUPPORTS_REPARSE_POINTS) != 0);
        if (MakeLink(PathCombineW(Link, Root, L"link"), TRUE))
        {
            Clean(Root);
            TestMove(Base, TRUE, (Flags & FILE_SUPPORTS_REPARSE_POINTS) != 0);
        }
        ok(RemoveDirectoryW(Base), "%S is not empty: %lu\n", Base, GetLastError());
    }
    if (!Tested)
        skip("There is no second volume\n");
}

START_TEST(MoveJunction)
{
    WCHAR Temp[MAX_PATH], Link[MAX_PATH];
    BOOL Symbolic;

    if (!GetTempPathW(_countof(Temp), Temp) || !GetLongPathNameW(Temp, Root, _countof(Root)) ||
        FAILED(StringCchPrintfW(Name, _countof(Name), L"MoveJunction%lx%lx", GetCurrentProcessId(), GetTickCount())) ||
        !PathAppendW(Root, Name) || lstrlenW(Root) > MAX_PATH - 40 || !CreateDirectoryW(Root, NULL))
    {
        ok(FALSE, "No folder for the test: %lu\n", GetLastError());
        return;
    }
    CoInitialize(NULL);
    PathCombineW(Kept, Root, L"kept");
    PathCombineW(Sentinel, Kept, L"sentinel.txt");
    if (!CreateDirectoryW(Kept, NULL) || !MakeFile(Sentinel))
        ok(FALSE, "The files of the test could not be made: %lu\n", GetLastError());
    else
    {
        for (Symbolic = FALSE; Symbolic <= TRUE; ++Symbolic)
        {
            if (Symbolic && !MakeLink(PathCombineW(Link, Root, L"link"), TRUE))
            {
                skip("No symbolic links: %lu\n", GetLastError());
                break;
            }
            Clean(Root);
            TestMove(Root, Symbolic, TRUE);
            TestMerge(Symbolic, FALSE);
            TestMerge(Symbolic, TRUE);
            TestRename(Symbolic);
        }
        TestVolumes();
    }
    DeleteFileW(Sentinel);
    RemoveDirectoryW(Kept);
    ok(RemoveDirectoryW(Root), "The folder of the test is not empty: %lu\n", GetLastError());
    CoUninitialize();
}
