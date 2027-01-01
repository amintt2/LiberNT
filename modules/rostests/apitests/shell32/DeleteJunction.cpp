/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests that deleting a folder for good leaves alone what is behind its junctions
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define WIN32_NO_STATUS
#include <apitest.h>
#include <windows.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <strsafe.h>
#include <ndk/umtypes.h>
#include <ndk/iotypes.h>
#include "../include/shellfixture.h"
#include "junction.h"

static WCHAR Root[MAX_PATH], Kept[MAX_PATH], Sentinel[MAX_PATH];

static int
Delete(PCWSTR Path, FILEOP_FLAGS Flags)
{
    WCHAR From[MAX_PATH + 1] = L"";
    SHFILEOPSTRUCTW Operation = { NULL, FO_DELETE, From, NULL, (FILEOP_FLAGS)(Flags | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI) };

    if (FAILED(StringCchCopyW(From, MAX_PATH, Path)))
        return ERROR_FILENAME_EXCED_RANGE;
    return SHFileOperationW(&Operation);
}

static void
TestDelete(FILEOP_FLAGS Flags)
{
    WCHAR Folder[MAX_PATH], Inner[MAX_PATH], Link[MAX_PATH], File[MAX_PATH], Gone[MAX_PATH];
    int Result;

    PathCombineW(Folder, Root, L"folder");
    PathCombineW(Inner, Folder, L"inner");
    PathCombineW(File, Inner, L"own.txt");
    PathCombineW(Link, Inner, L"link");
    if (!CreateDirectoryW(Folder, NULL) || !CreateDirectoryW(Inner, NULL) || !MakeFile(File) || !MakeJunction(Link, Kept))
    {
        ok(FALSE, "Flags 0x%x: the folder could not be made: %lu\n", Flags, GetLastError());
        return;
    }
    Result = Delete(Folder, Flags);
    ok(Result == 0, "Flags 0x%x: the folder returned %d\n", Flags, Result);
    ok(!IsThere(Folder), "Flags 0x%x: the folder is still there\n", Flags);
    ok(IsThere(Sentinel), "Flags 0x%x: the file behind the junction is gone\n", Flags);

    PathCombineW(Link, Root, L"link");
    ok(MakeJunction(Link, Kept), "Flags 0x%x: no junction: %lu\n", Flags, GetLastError());
    ok(SetFileAttributesW(Link, FILE_ATTRIBUTE_READONLY), "SetFileAttributes failed: %lu\n", GetLastError());
    Result = Delete(Link, Flags);
    ok(Result == 0, "Flags 0x%x: the junction returned %d\n", Flags, Result);
    ok(!IsThere(Link), "Flags 0x%x: the junction is still there\n", Flags);
    ok(IsThere(Sentinel), "Flags 0x%x: deleting the junction deleted the file behind it\n", Flags);

    PathCombineW(Gone, Root, L"gone");
    ok(CreateDirectoryW(Gone, NULL) && MakeJunction(Link, Gone) && RemoveDirectoryW(Gone), "No broken junction: %lu\n",
       GetLastError());
    Result = Delete(Link, Flags);
    ok(Result == 0, "Flags 0x%x: the broken junction returned %d\n", Flags, Result);
    ok(!IsThere(Link), "Flags 0x%x: the broken junction is still there\n", Flags);
}

START_TEST(DeleteJunction)
{
    WCHAR Link[MAX_PATH], File[MAX_PATH];
    FIXTURE_USER User = {};

    if (!FixtureFolder(NULL, L"DeleteJunction", &Root))
    {
        ok(FALSE, "No folder for the test: %lu\n", GetLastError());
        return;
    }
    PathCombineW(Kept, Root, L"kept");
    PathCombineW(Sentinel, Kept, L"sentinel.txt");
    if (!CreateDirectoryW(Kept, NULL) || !MakeFile(Sentinel))
        ok(FALSE, "The files of the test could not be made: %lu\n", GetLastError());
    else
    {
        TestDelete(0);
        if (!IsThere(Sentinel))
            ok(FALSE, "Without its file behind the junction, the other case says nothing\n");
        else if (FixtureUserBegin(&User, NULL) && FixtureNukeOnDelete(&User, Root, 1))
            TestDelete(FOF_ALLOWUNDO);
        else
            ok(FALSE, "The recycle bin could not be turned off for this process: %lu\n", GetLastError());
        ok(FixtureUserEnd(&User), "The settings of the test are left\n");
    }
    RemoveDirectoryW(PathCombineW(Link, Root, L"link"));
    RemoveDirectoryW(PathCombineW(Link, Root, L"folder\\inner\\link"));
    DeleteFileW(PathCombineW(File, Root, L"folder\\inner\\own.txt"));
    RemoveDirectoryW(PathCombineW(File, Root, L"folder\\inner"));
    RemoveDirectoryW(PathCombineW(File, Root, L"folder"));
    DeleteFileW(Sentinel);
    RemoveDirectoryW(Kept);
    ok(RemoveDirectoryW(Root), "The folder of the test is not empty: %lu\n", GetLastError());
}
