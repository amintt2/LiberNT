/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Which paths Start leaves to a thread that may wait for a server
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <windows.h>
#include <shlwapi.h>
#include <strsafe.h>
#include <tempfile.h>

/* The source of Explorer below finds these instead of its header */
#define _EXPLORER_PRECOMP__H_
#include "../../../../base/shell/explorer/startpath.cpp"

static WCHAR Folder[MAX_PATH];

static PCWSTR
In(PCWSTR Name)
{
    static WCHAR Paths[4][MAX_PATH];
    static UINT Index;
    PWSTR Path = Paths[Index++ % _countof(Paths)];

    PathCombineW(Path, Folder, Name);
    return Path;
}

/* What leads to a folder without the privilege a symbolic link needs */
static BOOL
MakeJunction(PCWSTR Link, PCWSTR Target)
{
    struct
    {
        ULONG Tag;
        USHORT DataLength, Reserved, SubstituteOffset, SubstituteLength, PrintOffset, PrintLength;
        WCHAR Names[MAX_PATH + 1];
    } Data = { IO_REPARSE_TAG_MOUNT_POINT };
    DWORD Size;
    BOOL Made;
    HANDLE File;

    StringCchCopyW(Data.Names, _countof(Data.Names), Target);
    Data.SubstituteLength = (USHORT)(lstrlenW(Target) * sizeof(WCHAR));
    Data.PrintOffset = Data.SubstituteLength + sizeof(WCHAR);
    Data.DataLength = (USHORT)(FIELD_OFFSET(decltype(Data), Names) - 8 + Data.PrintOffset + sizeof(WCHAR));
    CreateDirectoryW(Link, NULL);
    File = CreateFileW(Link, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
                       FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (File == INVALID_HANDLE_VALUE)
        return FALSE;
    Made = DeviceIoControl(File, FSCTL_SET_REPARSE_POINT, &Data, Data.DataLength + 8, NULL, 0, &Size, NULL);
    CloseHandle(File);
    return Made;
}

static void
Check(PCWSTR Path, BOOL Network)
{
    BOOL Result = StartMenu2_IsNetworkPath(Path);

    ok(!Result == !Network, "%ls passes for a path %s\n", Path, Result ? "on the network" : "without a server");
}

static void
TestLinks(WCHAR Letter)
{
    static const struct { PCWSTR Link, Target; BOOL Folder, Network; } Links[] =
    {
        { L"local", L"real", TRUE, FALSE },
        { L"share", L"\\\\lnt-test.invalid\\share", TRUE, TRUE },
        { L"chain", L"real\\..\\share\\sub", TRUE, TRUE },
        { L"file.lnk", L"\\\\lnt-test.invalid\\share\\file.lnk", FALSE, TRUE },
        { L"real\\up", L"..\\share", TRUE, TRUE },
        { L"gone", L"nowhere\\at all", TRUE, FALSE },
        { L"loop", L"loop", TRUE, TRUE },
    };
    WCHAR Path[MAX_PATH], Drive[MAX_PATH];
    UINT Made, i;

    if (!CreateSymbolicLinkW(In(Links[0].Link), Links[0].Target, SYMBOLIC_LINK_FLAG_DIRECTORY))
    {
        skip("The file system makes no symbolic links, error %lu\n", GetLastError());
        return;
    }
    for (Made = 1; Made < _countof(Links); Made++)
    {
        if (!CreateSymbolicLinkW(In(Links[Made].Link), Links[Made].Target, Links[Made].Folder ? SYMBOLIC_LINK_FLAG_DIRECTORY : 0))
        {
            ok(FALSE, "%ls could not be made, error %lu\n", Links[Made].Link, GetLastError());
            goto Cleanup;
        }
    }
    for (i = 0; i < _countof(Links); i++)
    {
        Check(In(Links[i].Link), Links[i].Network);
        StringCchPrintfW(Path, _countof(Path), L"%s\\below\\app.lnk", In(Links[i].Link));
        Check(Path, Links[i].Network);
        StringCchPrintfW(Path, _countof(Path), L"\\\\?\\%s", In(Links[i].Link));
        Check(Path, Links[i].Network);
    }
    /* The dots go before anything is looked at */
    Check(In(L"share\\..\\real"), FALSE);
    StringCchPrintfW(Drive, _countof(Drive), L"%c:\\share\\app.lnk", Letter);
    Check(Drive, TRUE);

Cleanup:
    for (i = 0; i < Made; i++)
        ok(Links[i].Folder ? RemoveDirectoryW(In(Links[i].Link)) : DeleteFileW(In(Links[i].Link)), "%ls is left\n", Links[i].Link);
}

START_TEST(StartPath)
{
    WCHAR Target[MAX_PATH + 8], Redirector[MAX_PATH + 8], Drive[] = L"?:", Path[MAX_PATH], Volume[MAX_PATH];
    DWORD Drives = GetLogicalDrives(), Letter = 25, Length;

    while (Letter > 3 && (Drives & (1 << Letter)))
        Letter--;
    Drive[0] = (WCHAR)(L'A' + Letter);
    /* The names below the folder and the prefixes before it take less than 64 characters */
    if (!CreateTestFolder(L"LntStartPath", 64, Path))
        return;
    Length = GetLongPathNameW(Path, Folder, _countof(Folder));
    if (!Length || Length >= _countof(Folder) - 64)
    {
        ok(FALSE, "The long path has %lu characters, error %lu\n", Length, GetLastError());
        RemoveDirectoryW(Path);
        return;
    }
    if (!CreateDirectoryW(In(L"real"), NULL))
    {
        ok(FALSE, "The folder could not be made, error %lu\n", GetLastError());
        RemoveDirectoryW(Folder);
        return;
    }

    Check(L"", FALSE);
    Check(L"::{20D04FE0-3AEA-1069-A2D8-08002B30309D}", FALSE);
    Check(L"\\\\server\\share\\app.exe", TRUE);
    Check(L"//server/share/app.exe", TRUE);
    Check(L"\\\\?\\UNC\\server\\share\\app.exe", TRUE);
    Check(L"\\\\.\\UNC\\server\\share\\app.exe", TRUE);
    Check(L"\\\\?\\GLOBALROOT\\Device\\Mup\\server\\share", TRUE);
    Check(Folder, FALSE);
    Check(In(L"real"), FALSE);
    Check(In(L"missing\\app.exe"), FALSE);
    StringCchCopyNW(Path, _countof(Path), Folder, 3);
    if (GetVolumeNameForVolumeMountPointW(Path, Volume, _countof(Volume)))
    {
        StringCchCatW(Volume, _countof(Volume), Folder + 3);
        Check(Volume, FALSE);
    }

    Path[0] = Drive[0];
    Check(Path, FALSE);
    StringCchPrintfW(Target, _countof(Target), L"\\??\\%s", Folder);
    ok(DefineDosDeviceW(DDD_RAW_TARGET_PATH, Drive, Target), "The drive could not be made, error %lu\n", GetLastError());
    StringCchPrintfW(Path, _countof(Path), L"%s\\real\\app.exe", Drive);
    Check(Path, FALSE);
    TestLinks(Drive[0]);
    DefineDosDeviceW(DDD_REMOVE_DEFINITION | DDD_RAW_TARGET_PATH | DDD_EXACT_MATCH_ON_REMOVE, Drive, Target);

    /* A mapped drive as the redirectors name it, and a junction to it */
    StringCchPrintfW(Redirector, _countof(Redirector), L"\\Device\\LanmanRedirector\\;%s0\\server\\share", Drive);
    ok(DefineDosDeviceW(DDD_RAW_TARGET_PATH, Drive, Redirector), "The drive could not be made, error %lu\n", GetLastError());
    Check(Path, TRUE);
    StringCchPrintfW(Target, _countof(Target), L"\\??\\%s\\", Drive);
    if (MakeJunction(In(L"mapped"), Target))
    {
        Check(In(L"mapped"), TRUE);
        Check(In(L"mapped\\app.lnk"), TRUE);
    }
    else
    {
        skip("The file system makes no junctions, error %lu\n", GetLastError());
    }
    RemoveDirectoryW(In(L"mapped"));
    DefineDosDeviceW(DDD_REMOVE_DEFINITION | DDD_RAW_TARGET_PATH | DDD_EXACT_MATCH_ON_REMOVE, Drive, Redirector);

    RemoveDirectoryW(In(L"real"));
    ok(RemoveDirectoryW(Folder), "The folder could not be removed, error %lu\n", GetLastError());
}
