/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test importing and restoring power schemes, their icons and the configured power modes
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>

#define WIN32_NO_STATUS
#include <windows.h>
#include <powrprof.h>
#include <powersetting.h>
#include <ndk/rtlfuncs.h>
#include <apitest_iathook.h>
#include <disposable.h>

static const GUID Balanced = {0x381b4222, 0xf694, 0x41f0, {0x96, 0x85, 0xff, 0x5b, 0xb2, 0x60, 0xdf, 0x2e}};
static const GUID PowerSaver = {0xa1841308, 0x3541, 0x4fab, {0xbc, 0x81, 0xf7, 0x15, 0x56, 0xf2, 0x0b, 0x4a}};
static const GUID ProcessorSubgroup = {0x54533251, 0x82be, 0x4824, {0x96, 0xc1, 0x47, 0xb6, 0x0b, 0x74, 0x0d, 0x00}};
static const GUID ProcessorMinimum = {0x893dee8e, 0x2bef, 0x41e0, {0x89, 0xc6, 0xb5, 0x5d, 0x09, 0x29, 0x96, 0x4c}};
static const GUID CoolingPolicy = {0x94d3a615, 0xa899, 0x4ac5, {0xae, 0x2b, 0xe4, 0xd8, 0xf6, 0x34, 0x36, 0x7f}};
static const GUID BestEfficiency = {0x961cc777, 0x2547, 0x4f9d, {0x81, 0x74, 0x7d, 0x86, 0x18, 0x1b, 0x8a, 0x7a}};
static const GUID BestPerformance = {0xded574b5, 0x45a0, 0x4f42, {0x87, 0x37, 0x46, 0x34, 0x5c, 0x09, 0xc2, 0x38}};
static const GUID UnknownScheme = {0xdeadbeef, 0x1234, 0x5678, {0x9a, 0xbc, 0xde, 0xf0, 0x12, 0x34, 0x56, 0x78}};

static BOOL IsSchemeListed(const GUID *Scheme)
{
    GUID Guid;
    DWORD Size;
    ULONG Index;

    for (Index = 0; Index < 256; Index++)
    {
        Size = sizeof(Guid);
        if (PowerEnumerate(NULL, NULL, NULL, ACCESS_SCHEME, Index, (UCHAR *)&Guid, &Size) != ERROR_SUCCESS)
            break;
        if (IsEqualGUID(&Guid, Scheme))
            return TRUE;
    }
    return FALSE;
}

static void TestIcon(void)
{
    static const WCHAR Icon[] = L"%SystemRoot%\\system32\\powrprof.dll,-600";
    WCHAR Buffer[64];
    GUID *Scheme = NULL;
    DWORD Size;

    ok_long(PowerDuplicateScheme(NULL, &Balanced, &Scheme), ERROR_SUCCESS);
    if (Scheme == NULL)
        return;

    ok_long(PowerWriteIconResourceSpecifier(NULL, Scheme, NULL, NULL, (UCHAR *)Icon, sizeof(Icon)), ERROR_SUCCESS);
    Size = 0;
    ok_long(PowerReadIconResourceSpecifier(NULL, Scheme, NULL, NULL, NULL, &Size), ERROR_SUCCESS);
    ok_long(Size, sizeof(Icon));
    Size = 4;
    ok_long(PowerReadIconResourceSpecifier(NULL, Scheme, NULL, NULL, (UCHAR *)Buffer, &Size), ERROR_MORE_DATA);
    ok_long(Size, sizeof(Icon));
    Size = sizeof(Buffer);
    Buffer[0] = UNICODE_NULL;
    ok_long(PowerReadIconResourceSpecifier(NULL, Scheme, NULL, NULL, (UCHAR *)Buffer, &Size), ERROR_SUCCESS);
    ok_wstr(Buffer, Icon);

    ok_long(PowerDeleteScheme(NULL, Scheme), ERROR_SUCCESS);
    LocalFree(Scheme);
}

static void TestModes(void)
{
    GUID OldAc, OldDc, Mode;
    DWORD ret;

    ok_long(PowerGetUserConfiguredACPowerMode(&OldAc), ERROR_SUCCESS);
    ok_long(PowerGetUserConfiguredDCPowerMode(&OldDc), ERROR_SUCCESS);

    ok(PowerSetUserConfiguredACPowerMode(&UnknownScheme) != ERROR_SUCCESS, "An unknown power mode was accepted\n");
    ret = PowerSetUserConfiguredACPowerMode(&BestPerformance);
    if (ret == ERROR_ACCESS_DENIED)
    {
        skip("No right to change the power mode\n");
        return;
    }
    ok_long(ret, ERROR_SUCCESS);
    ok_long(PowerSetUserConfiguredDCPowerMode(&BestEfficiency), ERROR_SUCCESS);
    ok_long(PowerGetUserConfiguredACPowerMode(&Mode), ERROR_SUCCESS);
    ok(IsEqualGUID(&Mode, &BestPerformance), "The AC mode is %s\n", wine_dbgstr_guid(&Mode));
    ok_long(PowerGetUserConfiguredDCPowerMode(&Mode), ERROR_SUCCESS);
    ok(IsEqualGUID(&Mode, &BestEfficiency), "The DC mode is %s\n", wine_dbgstr_guid(&Mode));

    ok_long(PowerSetUserConfiguredACPowerMode(&OldAc), ERROR_SUCCESS);
    ok_long(PowerSetUserConfiguredDCPowerMode(&OldDc), ERROR_SUCCESS);
}

static BOOL WriteSchemeFile(PCWSTR Path)
{
    static const WCHAR Name[] = L"Imported scheme";
    HKEY Root, Key;
    DWORD Ac = 37, Dc = 12;
    LSTATUS Status;

    Status = RegLoadAppKeyW(Path, &Root, KEY_ALL_ACCESS, 0, 0);
    ok_long(Status, ERROR_SUCCESS);
    if (Status != ERROR_SUCCESS)
        return FALSE;
    ok_long(RegSetValueExW(Root, L"FriendlyName", 0, REG_SZ, (const BYTE *)Name, sizeof(Name)), ERROR_SUCCESS);
    Status = RegCreateKeyExW(Root, L"54533251-82be-4824-96c1-47b60b740d00\\893dee8e-2bef-41e0-89c6-b55d0929964c",
                             0, NULL, 0, KEY_ALL_ACCESS, NULL, &Key, NULL);
    ok_long(Status, ERROR_SUCCESS);
    if (Status == ERROR_SUCCESS)
    {
        RegSetValueExW(Key, L"ACSettingIndex", 0, REG_DWORD, (const BYTE *)&Ac, sizeof(Ac));
        RegSetValueExW(Key, L"DCSettingIndex", 0, REG_DWORD, (const BYTE *)&Dc, sizeof(Dc));
        RegCloseKey(Key);
    }
    RegFlushKey(Root);
    RegCloseKey(Root);
    return Status == ERROR_SUCCESS;
}

static void TestImport(void)
{
    WCHAR Directory[MAX_PATH], Path[MAX_PATH], Log[MAX_PATH + 8], Name[64];
    GUID *Scheme = NULL, Copy;
    DWORD Value, Size;
    HANDLE File;

    GetTempPathW(ARRAYSIZE(Directory), Directory);
    swprintf(Path, ARRAYSIZE(Path), L"%lsscheme%lu.pow", Directory, GetCurrentProcessId());

    DeleteFileW(Path);
    ok(PowerImportPowerScheme(NULL, Path, &Scheme) != ERROR_SUCCESS, "A missing file was imported\n");
    ok_ptr(Scheme, NULL);
    ok(GetFileAttributesW(Path) == INVALID_FILE_ATTRIBUTES, "The import created the file\n");

    File = CreateFileW(Path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    WriteFile(File, "not a scheme", 12, &Size, NULL);
    CloseHandle(File);
    ok(PowerImportPowerScheme(NULL, Path, &Scheme) != ERROR_SUCCESS, "A broken file was imported\n");
    ok_ptr(Scheme, NULL);
    DeleteFileW(Path);

    if (WriteSchemeFile(Path))
    {
        ok_long(PowerImportPowerScheme(NULL, Path, &Scheme), ERROR_SUCCESS);
        if (Scheme != NULL)
        {
            ok(IsSchemeListed(Scheme), "The imported scheme is not listed\n");
            Size = sizeof(Name);
            Name[0] = UNICODE_NULL;
            ok_long(PowerReadFriendlyName(NULL, Scheme, NULL, NULL, (UCHAR *)Name, &Size), ERROR_SUCCESS);
            ok_wstr(Name, L"Imported scheme");
            Value = 0;
            ok_long(PowerReadACValueIndex(NULL, Scheme, &ProcessorSubgroup, &ProcessorMinimum, &Value), ERROR_SUCCESS);
            ok_long(Value, 37);
            ok_long(PowerReadDCValueIndex(NULL, Scheme, &ProcessorSubgroup, &ProcessorMinimum, &Value), ERROR_SUCCESS);
            ok_long(Value, 12);

            Copy = *Scheme;
            ok_long(PowerDeleteScheme(NULL, Scheme), ERROR_SUCCESS);
            LocalFree(Scheme);

            Scheme = &Copy;
            ok_long(PowerImportPowerScheme(NULL, Path, &Scheme), ERROR_SUCCESS);
            ok_ptr(Scheme, &Copy);
            ok(IsSchemeListed(&Copy), "The scheme was not imported under the given name\n");
            ok_long(PowerDeleteScheme(NULL, &Copy), ERROR_SUCCESS);
        }
    }

    DeleteFileW(Path);
    swprintf(Log, ARRAYSIZE(Log), L"%ls.LOG1", Path);
    DeleteFileW(Log);
    swprintf(Log, ARRAYSIZE(Log), L"%ls.LOG2", Path);
    DeleteFileW(Log);
}

static const struct
{
    HKEY Root;
    PCWSTR Path;
    PCWSTR Copy;
} Stores[] =
{
    { HKEY_CURRENT_USER, L"Control Panel\\PowerCfg", L"User" },
    { HKEY_USERS, L".DEFAULT\\Control Panel\\PowerCfg", L"Default" },
};

static DWORD CopyStore(HKEY FromRoot, PCWSTR FromPath, HKEY ToRoot, PCWSTR ToPath)
{
    HKEY From, To;
    DWORD Error;

    Error = RegOpenKeyExW(FromRoot, FromPath, 0, KEY_READ, &From);
    if (Error != ERROR_SUCCESS)
        return Error;
    Error = RegCreateKeyExW(ToRoot, ToPath, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &To, NULL);
    if (Error == ERROR_SUCCESS)
    {
        Error = RegCopyTreeW(From, NULL, To);
        RegCloseKey(To);
    }
    RegCloseKey(From);
    return Error;
}

static BOOL SaveStores(HKEY Backup)
{
    DWORD Error;
    ULONG i;

    for (i = 0; i < ARRAYSIZE(Stores); i++)
    {
        Error = CopyStore(Stores[i].Root, Stores[i].Path, Backup, Stores[i].Copy);
        if (Error != ERROR_SUCCESS && Error != ERROR_FILE_NOT_FOUND)
        {
            skip("The schemes cannot be saved, error %lu\n", Error);
            return FALSE;
        }
    }
    return TRUE;
}

/* A store that did not exist has no copy and is gone afterwards */
static BOOL RestoreStores(HKEY Backup)
{
    BOOL Restored = TRUE;
    DWORD Error;
    ULONG i;

    for (i = 0; i < ARRAYSIZE(Stores); i++)
    {
        Error = RegDeleteTreeW(Stores[i].Root, Stores[i].Path);
        ok(Error == ERROR_SUCCESS || Error == ERROR_FILE_NOT_FOUND, "Error %lu\n", Error);
        Error = CopyStore(Backup, Stores[i].Copy, Stores[i].Root, Stores[i].Path);
        ok(Error == ERROR_SUCCESS || Error == ERROR_FILE_NOT_FOUND, "Error %lu\n", Error);
        Restored &= Error == ERROR_SUCCESS || Error == ERROR_FILE_NOT_FOUND;
    }
    return Restored;
}

static void TestRestoreOne(void)
{
    DWORD Default, Value;

    ok(PowerCanRestoreIndividualDefaultPowerScheme(&UnknownScheme) != ERROR_SUCCESS, "An unknown scheme can be restored\n");
    ok(PowerRestoreIndividualDefaultPowerScheme(&UnknownScheme) != ERROR_SUCCESS, "An unknown scheme was restored\n");
    ok_long(PowerCanRestoreIndividualDefaultPowerScheme(&PowerSaver), ERROR_SUCCESS);

    ok_long(PowerRestoreIndividualDefaultPowerScheme(&PowerSaver), ERROR_SUCCESS);
    ok_long(PowerReadACValueIndex(NULL, &PowerSaver, &ProcessorSubgroup, &ProcessorMinimum, &Default), ERROR_SUCCESS);
    ok_long(PowerWriteACValueIndex(NULL, &PowerSaver, &ProcessorSubgroup, &ProcessorMinimum, Default + 11), ERROR_SUCCESS);
    ok_long(PowerRestoreIndividualDefaultPowerScheme(&PowerSaver), ERROR_SUCCESS);
    ok_long(PowerReadACValueIndex(NULL, &PowerSaver, &ProcessorSubgroup, &ProcessorMinimum, &Value), ERROR_SUCCESS);
    ok_long(Value, Default);
}

static void TestRestoreAll(void)
{
    GUID *Kept = NULL, *Lost = NULL, *Active = NULL;
    DWORD ret;

    ok_long(PowerDuplicateScheme(NULL, &Balanced, &Kept), ERROR_SUCCESS);
    if (Kept == NULL)
        return;

    ret = PowerReplaceDefaultPowerSchemes();
    if (ret == ERROR_ACCESS_DENIED)
    {
        skip("Not an administrator\n");
        PowerDeleteScheme(NULL, Kept);
        LocalFree(Kept);
        return;
    }
    ok_long(ret, ERROR_SUCCESS);

    ok_long(PowerDeleteScheme(NULL, Kept), ERROR_SUCCESS);
    ok(!IsSchemeListed(Kept), "The deleted scheme is listed\n");
    ok_long(PowerCanRestoreIndividualDefaultPowerScheme(Kept), ERROR_SUCCESS);
    ok_long(PowerRestoreIndividualDefaultPowerScheme(Kept), ERROR_SUCCESS);
    ok(IsSchemeListed(Kept), "The scheme was not restored\n");

    ok_long(PowerDuplicateScheme(NULL, &Balanced, &Lost), ERROR_SUCCESS);
    if (Lost != NULL)
    {
        ok_long(PowerSetActiveScheme(NULL, Lost), ERROR_SUCCESS);
        ok_long(PowerRestoreDefaultPowerSchemes(), ERROR_SUCCESS);
        ok(!IsSchemeListed(Lost), "A scheme that is no default survived\n");
        ok(IsSchemeListed(Kept), "The default scheme is gone\n");
        ok_long(PowerGetActiveScheme(NULL, &Active), ERROR_SUCCESS);
        ok(Active != NULL && !IsEqualGUID(Active, Lost), "The active scheme does not exist\n");
        LocalFree(Active);
        LocalFree(Lost);
    }

    ok_long(PowerDeleteScheme(NULL, Kept), ERROR_SUCCESS);
    ok_long(PowerReplaceDefaultPowerSchemes(), ERROR_SUCCESS);
    ok(PowerCanRestoreIndividualDefaultPowerScheme(Kept) != ERROR_SUCCESS, "The default scheme was not replaced\n");
    LocalFree(Kept);
}

/* Fails the calls of RegRenameKey whose bits are set, counted from 0 */
static LSTATUS (WINAPI *RealRenameKey)(HKEY Key, LPCWSTR Name, LPCWSTR NewName);
static ULONG RenameCalls, FailedRenames, CollidingRename = ~0u;

static LSTATUS WINAPI FailingRenameKey(HKEY Key, LPCWSTR Name, LPCWSTR NewName)
{
    HKEY Other;

    /* Another writer creates the key just before the call */
    if (RenameCalls == CollidingRename)
    {
        ok_long(RegCreateKeyExW(Key, NewName, 0, NULL, 0, KEY_SET_VALUE, NULL, &Other, NULL), ERROR_SUCCESS);
        ok_long(RegSetValueExW(Other, L"Marker", 0, REG_SZ, (const BYTE *)L"x", 2 * sizeof(WCHAR)), ERROR_SUCCESS);
        RegCloseKey(Other);
    }
    if (FailedRenames & (1 << RenameCalls++))
        return ERROR_NO_SYSTEM_RESOURCES;
    return RealRenameKey(Key, Name, NewName);
}

/* Fails to store the active scheme, which comes after the replacement of the store */
static LSTATUS (WINAPI *RealSetValue)(HKEY Key, LPCWSTR Name, DWORD Reserved, DWORD Type, const BYTE *Data, DWORD Size);
static BOOL FailActive;
static enum { NoWriter, DeletesStore, MovesStore } OtherWriter;

static LSTATUS WINAPI FailingSetValue(HKEY Key, LPCWSTR Name, DWORD Reserved, DWORD Type, const BYTE *Data, DWORD Size)
{
    if (FailActive && Name && !_wcsicmp(Name, L"ActivePowerScheme"))
    {
        /* Another writer puts its own store in the place of the new one */
        if (OtherWriter != NoWriter)
        {
            HKEY Other;

            if (OtherWriter == DeletesStore)
                ok_long(RegDeleteTreeW(Key, L"PowerSchemes"), ERROR_SUCCESS);
            else
                ok_long(RealRenameKey(Key, L"PowerSchemes", L"PowerSchemes.other"), ERROR_SUCCESS);
            ok_long(RegCreateKeyExW(Key, L"PowerSchemes", 0, NULL, 0, KEY_SET_VALUE, NULL, &Other, NULL), ERROR_SUCCESS);
            ok_long(RealSetValue(Other, L"Marker", 0, REG_SZ, (const BYTE *)L"x", 2 * sizeof(WCHAR)), ERROR_SUCCESS);
            RegCloseKey(Other);
        }
        return ERROR_NO_SYSTEM_RESOURCES;
    }
    return RealSetValue(Key, Name, Reserved, Type, Data, Size);
}

/* The key of another writer keeps its name and contents. It is removed for the next case. */
static void TakeMarker(HKEY Root, PCWSTR Path, PCWSTR Name)
{
    WCHAR Text[4] = L"";
    DWORD Size = sizeof(Text);
    HKEY Key;

    if (RegOpenKeyExW(Root, Path, 0, KEY_ALL_ACCESS, &Key) != ERROR_SUCCESS)
    {
        ok(FALSE, "Cannot open %ls\n", Path);
        return;
    }
    ok_long(RegGetValueW(Key, Name, L"Marker", RRF_RT_REG_SZ, NULL, Text, &Size), ERROR_SUCCESS);
    ok(!wcscmp(Text, L"x"), "The marker is \"%ls\"\n", Text);
    ok_long(RegDeleteTreeW(Key, Name), ERROR_SUCCESS);
    RegCloseKey(Key);
}

/* Counts the stores under other names and looks for a scheme in the last one */
static ULONG CountOtherStores(HKEY Root, PCWSTR Path, const GUID *Scheme, BOOL *Found)
{
    WCHAR Name[256], Guid[40];
    DWORD Length, i;
    ULONG Count = 0;
    HKEY Key, Store;

    *Found = FALSE;
    if (RegOpenKeyExW(Root, Path, 0, KEY_READ, &Key) != ERROR_SUCCESS)
        return 0;
    swprintf(Guid, ARRAYSIZE(Guid), L"\\{%08lx-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x}", Scheme->Data1, Scheme->Data2,
             Scheme->Data3, Scheme->Data4[0], Scheme->Data4[1], Scheme->Data4[2], Scheme->Data4[3], Scheme->Data4[4],
             Scheme->Data4[5], Scheme->Data4[6], Scheme->Data4[7]);
    for (i = 0; Length = 128, RegEnumKeyExW(Key, i, Name, &Length, NULL, NULL, NULL, NULL) == ERROR_SUCCESS; i++)
    {
        if (_wcsnicmp(Name, L"PowerSchemes.", 13))
            continue;
        Count++;
        wcscat(Name, Guid);
        if (RegOpenKeyExW(Key, Name, 0, KEY_READ, &Store) == ERROR_SUCCESS)
        {
            *Found = TRUE;
            RegCloseKey(Store);
        }
    }
    RegCloseKey(Key);
    return Count;
}

/* A store that cannot be replaced keeps its schemes. This looks at how LiberNT replaces it. */
static void TestFailedReplace(void)
{
    GUID *Kept = NULL, *Added = NULL;
    DWORD ret;
    BOOL Found;
    ULONG i;

    if (!is_reactos())
    {
        skip("The replacement of this system is not known\n");
        return;
    }
    ok_long(PowerDuplicateScheme(NULL, &Balanced, &Kept), ERROR_SUCCESS);
    if (Kept == NULL)
        return;
    ret = PowerReplaceDefaultPowerSchemes();
    if (ret == ERROR_ACCESS_DENIED)
    {
        skip("Not an administrator\n");
        LocalFree(Kept);
        return;
    }
    ok_long(ret, ERROR_SUCCESS);
    ok_long(PowerDuplicateScheme(NULL, &Balanced, &Added), ERROR_SUCCESS);
    if (Added == NULL ||
        !RedirectIat(GetModuleHandleW(L"powrprof.dll"), "advapi32.dll", "RegRenameKey", (ULONG_PTR)FailingRenameKey,
                     (ULONG_PTR *)&RealRenameKey))
    {
        LocalFree(Added);
        LocalFree(Kept);
        return;
    }

    /* 0 moves the previous store away, 1 puts the new one in its place */
    for (i = 0; i < 2; i++)
    {
        RenameCalls = 0;
        FailedRenames = 1 << i;
        ok_long(PowerReplaceDefaultPowerSchemes(), ERROR_NO_SYSTEM_RESOURCES);
        ok(RenameCalls > i, "%lu: only %lu renames\n", i, RenameCalls);
        ok_long(PowerCanRestoreIndividualDefaultPowerScheme(Kept), ERROR_SUCCESS);
        ok(PowerCanRestoreIndividualDefaultPowerScheme(Added) != ERROR_SUCCESS, "%lu: the new store is in use\n", i);
        ok_long(CountOtherStores(Stores[1].Root, Stores[1].Path, Kept, &Found), 0);

        RenameCalls = 0;
        ok_long(PowerRestoreDefaultPowerSchemes(), ERROR_NO_SYSTEM_RESOURCES);
        ok(IsSchemeListed(Kept) && IsSchemeListed(Added), "%lu: the user lost a scheme\n", i);
        ok_long(CountOtherStores(Stores[0].Root, Stores[0].Path, Added, &Found), 0);

        RenameCalls = 0;
        ok_long(PowerRestoreIndividualDefaultPowerScheme(Kept), ERROR_NO_SYSTEM_RESOURCES);
        ok(IsSchemeListed(Kept), "%lu: the scheme is gone\n", i);
    }

    /* When the previous store cannot be put back either, it stays under its other name, also after the next attempt */
    RenameCalls = 0;
    FailedRenames = (1 << 1) | (1 << 2);
    ok_long(PowerReplaceDefaultPowerSchemes(), ERROR_NO_SYSTEM_RESOURCES);
    ok_long(RenameCalls, 3);
    ok_long(CountOtherStores(Stores[1].Root, Stores[1].Path, Kept, &Found), 1);
    ok(Found, "The previous schemes are lost\n");
    RenameCalls = FailedRenames = 0;
    ok_long(PowerReplaceDefaultPowerSchemes(), ERROR_SUCCESS);
    ok_long(CountOtherStores(Stores[1].Root, Stores[1].Path, Kept, &Found), 1);
    ok(Found, "The next attempt deleted the previous schemes\n");

    /* A later step fails: 2 moves the new store away, 3 puts the previous one back */
    if (RedirectIat(GetModuleHandleW(L"powrprof.dll"), "advapi32.dll", "RegSetValueExW", (ULONG_PTR)FailingSetValue,
                    (ULONG_PTR *)&RealSetValue))
    {
        GUID *Late = NULL;

        ok_long(PowerDuplicateScheme(NULL, &Balanced, &Late), ERROR_SUCCESS);
        if (Late != NULL)
        {
            FailActive = TRUE;
            RenameCalls = 0;
            ok_long(PowerReplaceDefaultPowerSchemes(), ERROR_NO_SYSTEM_RESOURCES);
            ok_long(RenameCalls, 4);
            ok_long(PowerCanRestoreIndividualDefaultPowerScheme(Added), ERROR_SUCCESS);
            ok(PowerCanRestoreIndividualDefaultPowerScheme(Late) != ERROR_SUCCESS, "The new store is in use\n");
            ok_long(CountOtherStores(Stores[1].Root, Stores[1].Path, Kept, &Found), 1);

            /* The new store cannot be moved away, so it stays whole and the previous one is kept beside it */
            RenameCalls = 0;
            FailedRenames = 1 << 2;
            ok_long(PowerReplaceDefaultPowerSchemes(), ERROR_NO_SYSTEM_RESOURCES);
            ok_long(RenameCalls, 3);
            ok_long(PowerCanRestoreIndividualDefaultPowerScheme(Late), ERROR_SUCCESS);
            ok_long(CountOtherStores(Stores[1].Root, Stores[1].Path, Added, &Found), 2);
            FailedRenames = 0;

            /* Another writer takes the name while the previous store comes back */
            CollidingRename = 3;
            RenameCalls = 0;
            ok_long(PowerReplaceDefaultPowerSchemes(), ERROR_NO_SYSTEM_RESOURCES);
            ok_long(RenameCalls, 4);
            TakeMarker(Stores[1].Root, Stores[1].Path, L"PowerSchemes");
            ok_long(CountOtherStores(Stores[1].Root, Stores[1].Path, Late, &Found), 3);
            CollidingRename = ~0u;

            /* Another writer replaces the new store before it is taken back: its store and the previous one stay */
            for (OtherWriter = DeletesStore; OtherWriter <= MovesStore; OtherWriter++)
            {
                FailActive = FALSE;
                ok_long(PowerReplaceDefaultPowerSchemes(), ERROR_SUCCESS);
                i = CountOtherStores(Stores[1].Root, Stores[1].Path, Late, &Found);
                FailActive = TRUE;
                RenameCalls = 0;
                ok_long(PowerReplaceDefaultPowerSchemes(), ERROR_NO_SYSTEM_RESOURCES);
                ok_long(RenameCalls, 2);
                TakeMarker(Stores[1].Root, Stores[1].Path, L"PowerSchemes");
                /* The store that was moved also keeps the name that the other writer gave it */
                ok_long(CountOtherStores(Stores[1].Root, Stores[1].Path, Late, &Found), i + OtherWriter);
                ok(Found, "The previous schemes are lost\n");
            }
            OtherWriter = NoWriter;
            FailActive = FALSE;
            ok_long(PowerReplaceDefaultPowerSchemes(), ERROR_SUCCESS);
            LocalFree(Late);
        }
        FailActive = FALSE;
        RestoreIat(GetModuleHandleW(L"powrprof.dll"), "advapi32.dll", "RegSetValueExW", (ULONG_PTR)RealSetValue);
    }

    /* Another writer takes the name before the new store gets it: that key and the previous store both stay */
    CollidingRename = 1;
    RenameCalls = 0;
    i = CountOtherStores(Stores[1].Root, Stores[1].Path, Kept, &Found);
    ok(PowerReplaceDefaultPowerSchemes() != ERROR_SUCCESS, "The key of another writer was replaced\n");
    ok_long(RenameCalls, 3);
    TakeMarker(Stores[1].Root, Stores[1].Path, L"PowerSchemes");
    ok_long(CountOtherStores(Stores[1].Root, Stores[1].Path, Kept, &Found), i + 1);
    CollidingRename = ~0u;

    RestoreIat(GetModuleHandleW(L"powrprof.dll"), "advapi32.dll", "RegRenameKey", (ULONG_PTR)RealRenameKey);
    LocalFree(Added);
    LocalFree(Kept);
}

static DWORD WINAPI WriteSetting(PVOID Value)
{
    return PowerWriteACValueIndex(NULL, &PowerSaver, &ProcessorSubgroup, &ProcessorMinimum, *(DWORD *)Value);
}

/* A change waits for another program of the same user, whatever its session is */
static void TestStoreLock(void)
{
    DECLSPEC_ALIGN(8) BYTE Buffer[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE];
    PSID Sid;
    HANDLE Token, Boundary, Namespace, Mutex, Thread;
    DWORD Size, Value, Result;

    if (!is_reactos())
    {
        skip("The lock of this system is not known\n");
        return;
    }
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &Token))
    {
        ok(FALSE, "Error %lu\n", GetLastError());
        return;
    }
    ok(GetTokenInformation(Token, TokenUser, Buffer, sizeof(Buffer), &Size), "Error %lu\n", GetLastError());
    CloseHandle(Token);
    Sid = ((TOKEN_USER *)Buffer)->User.Sid;
    if (IsWellKnownSid(Sid, WinLocalSystemSid))
    {
        skip("The system has no schemes of its own\n");
        return;
    }

    /* The first change creates the lock */
    ok_long(PowerReadACValueIndex(NULL, &PowerSaver, &ProcessorSubgroup, &ProcessorMinimum, &Value), ERROR_SUCCESS);
    ok_long(WriteSetting(&Value), ERROR_SUCCESS);
    Boundary = CreateBoundaryDescriptorW(L"LiberNT power schemes", 0);
    ok(AddSIDToBoundaryDescriptor(&Boundary, Sid), "Error %lu\n", GetLastError());
    Namespace = OpenPrivateNamespaceW(Boundary, L"SchemeStoreTest");
    ok(Namespace != NULL, "Error %lu\n", GetLastError());
    DeleteBoundaryDescriptor(Boundary);
    if (!Namespace)
        return;
    Mutex = OpenMutexW(SYNCHRONIZE | MUTEX_MODIFY_STATE, FALSE, L"SchemeStoreTest\\Lock");
    ok(Mutex != NULL, "Error %lu\n", GetLastError());
    if (Mutex)
    {
        ok_long(WaitForSingleObject(Mutex, 5000), WAIT_OBJECT_0);
        Thread = CreateThread(NULL, 0, WriteSetting, &Value, 0, NULL);
        ok(Thread != NULL, "Error %lu\n", GetLastError());
        if (Thread)
            ok_long(WaitForSingleObject(Thread, 500), WAIT_TIMEOUT);
        ok(ReleaseMutex(Mutex), "Error %lu\n", GetLastError());
        if (Thread)
        {
            ok_long(WaitForSingleObject(Thread, 10000), WAIT_OBJECT_0);
            ok(GetExitCodeThread(Thread, &Result) && Result == ERROR_SUCCESS, "The change returned %lu\n", Result);
            CloseHandle(Thread);
        }
        CloseHandle(Mutex);
    }
    ClosePrivateNamespace(Namespace, 0);
}

/* These tests replace the schemes of the user and of the default user */
static void TestStores(void)
{
    WCHAR Name[64];
    GUID *Active = NULL;
    BOOL Restored;
    HKEY Backup;

    if (!IsDisposableMachine())
        return;
    ok_long(PowerGetActiveScheme(NULL, &Active), ERROR_SUCCESS);
    if (Active == NULL)
        return;
    swprintf(Name, ARRAYSIZE(Name), L"Software\\LiberNT_powrprof_%lx_%lx", GetCurrentProcessId(), GetTickCount());
    if (RegCreateKeyExW(HKEY_CURRENT_USER, Name, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &Backup, NULL) != ERROR_SUCCESS)
    {
        skip("No key for the copy of the schemes\n");
        LocalFree(Active);
        return;
    }

    Restored = TRUE;
    if (SaveStores(Backup))
    {
        TestStoreLock();
        TestRestoreOne();
        TestRestoreAll();
        TestFailedReplace();
        Restored = RestoreStores(Backup);
        ok_long(PowerSetActiveScheme(NULL, Active), ERROR_SUCCESS);
    }
    RegCloseKey(Backup);
    if (Restored)
        RegDeleteTreeW(HKEY_CURRENT_USER, Name);
    LocalFree(Active);
}

START_TEST(SchemeStore)
{
    ok(PowerIsSettingRangeDefined(&ProcessorSubgroup, &ProcessorMinimum), "The minimum processor state is no range\n");
    ok(!PowerIsSettingRangeDefined(&ProcessorSubgroup, &CoolingPolicy), "The cooling policy is a range\n");

    TestIcon();
    TestModes();
    TestImport();
    TestStores();
}
