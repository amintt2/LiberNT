/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests that deleting a folder for good leaves alone what is behind its junctions
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define WIN32_NO_STATUS
#include <apitest.h>
#include <windows.h>
#include <winioctl.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <strsafe.h>
#include <ndk/umtypes.h>
#include <ndk/iotypes.h>

static WCHAR Root[MAX_PATH], Kept[MAX_PATH], Sentinel[MAX_PATH];

static BOOL
MakeJunction(PCWSTR Link, PCWSTR Target)
{
    union
    {
        REPARSE_DATA_BUFFER Data;
        UCHAR Bytes[FIELD_OFFSET(REPARSE_DATA_BUFFER, MountPointReparseBuffer.PathBuffer) + (MAX_PATH + 8) * sizeof(WCHAR)];
    } Reparse = {};
    const DWORD Header = FIELD_OFFSET(REPARSE_DATA_BUFFER, GenericReparseBuffer);
    WCHAR Name[MAX_PATH + 4];
    DWORD Returned;
    USHORT Length;
    HANDLE Handle;
    BOOL Set;

    if (FAILED(StringCchPrintfW(Name, _countof(Name), L"\\??\\%s", Target)) || !CreateDirectoryW(Link, NULL))
        return FALSE;
    Handle = CreateFileW(Link, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
                         FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (Handle == INVALID_HANDLE_VALUE)
        return FALSE;
    Length = (USHORT)(lstrlenW(Name) * sizeof(WCHAR));
    Reparse.Data.ReparseTag = IO_REPARSE_TAG_MOUNT_POINT;
    Reparse.Data.MountPointReparseBuffer.SubstituteNameLength = Length;
    Reparse.Data.MountPointReparseBuffer.PrintNameOffset = Length + sizeof(WCHAR);
    CopyMemory(Reparse.Data.MountPointReparseBuffer.PathBuffer, Name, Length);
    Reparse.Data.ReparseDataLength = (USHORT)(FIELD_OFFSET(REPARSE_DATA_BUFFER, MountPointReparseBuffer.PathBuffer) - Header +
                                              Length + 2 * sizeof(WCHAR));
    Set = DeviceIoControl(Handle, FSCTL_SET_REPARSE_POINT, &Reparse, Header + Reparse.Data.ReparseDataLength, NULL, 0,
                          &Returned, NULL);
    CloseHandle(Handle);
    return Set;
}

static BOOL
MakeFile(PCWSTR Path)
{
    HANDLE File = CreateFileW(Path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);

    if (File == INVALID_HANDLE_VALUE)
        return FALSE;
    CloseHandle(File);
    return TRUE;
}

static BOOL
IsThere(PCWSTR Path)
{
    return GetFileAttributesW(Path) != INVALID_FILE_ATTRIBUTES;
}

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

static BOOL
OpenVolumeKey(HKEY *Key)
{
    WCHAR Drive[MAX_PATH], Path[128];
    DWORD Serial;

    StringCchCopyW(Drive, _countof(Drive), Root);
    if (!PathStripToRootW(Drive) || !GetVolumeInformationW(Drive, NULL, 0, &Serial, NULL, NULL, NULL, 0))
        return FALSE;
    StringCchPrintfW(Path, _countof(Path), L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\BitBucket\\Volume\\%04X-%04X",
                     LOWORD(Serial), HIWORD(Serial));
    return RegCreateKeyExW(HKEY_CURRENT_USER, Path, 0, NULL, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, NULL, Key, NULL) == ERROR_SUCCESS;
}

START_TEST(DeleteJunction)
{
    static const WCHAR Value[] = L"NukeOnDelete";
    WCHAR Temp[MAX_PATH], Link[MAX_PATH], File[MAX_PATH];
    DWORD Off = 1, Saved = 0, Size = sizeof(Saved);
    LONG Had;
    HKEY Key;

    if (!GetTempPathW(_countof(Temp), Temp) || !GetLongPathNameW(Temp, Root, _countof(Root)) ||
        FAILED(StringCchPrintfW(Temp, _countof(Temp), L"DeleteJunction%lx%lx", GetCurrentProcessId(), GetTickCount())) ||
        !PathAppendW(Root, Temp) || !CreateDirectoryW(Root, NULL))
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
        if (IsThere(Sentinel) && OpenVolumeKey(&Key))
        {
            Had = RegQueryValueExW(Key, Value, NULL, NULL, (BYTE *)&Saved, &Size);
            ok(RegSetValueExW(Key, Value, 0, REG_DWORD, (const BYTE *)&Off, sizeof(Off)) == ERROR_SUCCESS,
               "The recycle bin could not be turned off\n");
            TestDelete(FOF_ALLOWUNDO);
            if (Had == ERROR_SUCCESS)
                RegSetValueExW(Key, Value, 0, REG_DWORD, (const BYTE *)&Saved, sizeof(Saved));
            else
                RegDeleteValueW(Key, Value);
            RegCloseKey(Key);
        }
        else
            ok(FALSE, "The recycle bin of the volume was not tested\n");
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
