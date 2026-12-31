/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the disk space lists filled from INF sections and the source file sizes
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <windows.h>
#include <setupapi.h>

static const char InfText[] =
    "[Version]\r\n"
    "Signature=\"$WINDOWS NT$\"\r\n"
    "[DestinationDirs]\r\n"
    "DefaultDestDir=-1,Q:\\lnt\r\n"
    "Copy.Other=-1,R:\\other\r\n"
    "[Install]\r\n"
    "CopyFiles=Copy.Main,@single.bin\r\n"
    "CopyFiles=Copy.Other\r\n"
    "DelFiles=Delete.Main\r\n"
    "[Copy.Main]\r\n"
    "first.bin\r\n"
    "renamed.bin,second.bin\r\n"
    "[Copy.Other]\r\n"
    "third.bin\r\n"
    "[Copy.Unknown]\r\n"
    "missing.bin\r\n"
    "[Delete.Main]\r\n"
    "old.bin\r\n"
    "[Empty]\r\n"
    "[SourceDisksNames]\r\n"
    "1=Disk\r\n"
    "[SourceDisksFiles]\r\n"
    "first.bin=1,,5000\r\n"
    "second.bin=1,,100\r\n"
    "third.bin=1,,4096\r\n"
    "single.bin=1,,1\r\n";

static VOID
CheckSpace(HDSKSPC List, const WCHAR *Drive, LONGLONG Expected, const char *Stage)
{
    LONGLONG Space = 0x5555;
    BOOL Ret;

    SetLastError(0xdeadbeef);
    Ret = SetupQuerySpaceRequiredOnDriveW(List, Drive, &Space, NULL, 0);
    ok(Ret, "%s: %ls failed with %lu\n", Stage, Drive, GetLastError());
    ok(Space == Expected, "%s: %ls needs %I64d, expected %I64d\n", Stage, Drive, Space, Expected);
}

static VOID
TestSizes(HINF Inf)
{
    INFCONTEXT Context;
    DWORD Size;

    Size = 1;
    ok(SetupGetSourceFileSizeW(Inf, NULL, L"first.bin", NULL, &Size, 0), "Error %lu\n", GetLastError());
    ok(Size == 5000, "Size %lu\n", Size);
    ok(SetupGetSourceFileSizeA(Inf, NULL, "first.bin", NULL, &Size, 512), "Error %lu\n", GetLastError());
    ok(Size == 5120, "Size %lu\n", Size);
    ok(SetupGetSourceFileSizeW(Inf, NULL, NULL, L"Copy.Main", &Size, 0), "Error %lu\n", GetLastError());
    ok(Size == 5100, "Size %lu\n", Size);
    ok(SetupGetSourceFileSizeA(Inf, NULL, NULL, "Copy.Main", &Size, 4096), "Error %lu\n", GetLastError());
    ok(Size == 12288, "Size %lu\n", Size);

    ok(SetupFindFirstLineW(Inf, L"Copy.Main", NULL, &Context), "Error %lu\n", GetLastError());
    ok(SetupFindNextLine(&Context, &Context), "Error %lu\n", GetLastError());
    ok(SetupGetSourceFileSizeW(Inf, &Context, NULL, NULL, &Size, 0), "Error %lu\n", GetLastError());
    ok(Size == 100, "Size %lu\n", Size);

    ok(!SetupGetSourceFileSizeW(Inf, NULL, L"missing.bin", NULL, &Size, 0), "An unlisted file has a size\n");
    ok(!SetupGetSourceFileSizeW(Inf, NULL, NULL, L"Copy.Unknown", &Size, 0), "An unlisted file has a size\n");
}

static VOID
TestSections(HINF Inf)
{
    HDSKSPC List, Copy;

    List = SetupCreateDiskSpaceListW(NULL, 0, SPDSL_IGNORE_DISK);
    ok(List != NULL, "Error %lu\n", GetLastError());
    if (!List)
        return;

    ok(SetupAddSectionToDiskSpaceListW(List, Inf, NULL, L"Copy.Main", FILEOP_COPY, NULL, 0), "Error %lu\n", GetLastError());
    CheckSpace(List, L"Q:", 12288, "section");
    ok(SetupAddSectionToDiskSpaceListA(List, Inf, Inf, "Copy.Other", FILEOP_COPY, NULL, 0), "Error %lu\n", GetLastError());
    CheckSpace(List, L"R:", 4096, "other section");

    ok(SetupRemoveFromDiskSpaceListW(List, L"Q:\\lnt\\renamed.bin", FILEOP_COPY, NULL, 0), "Error %lu\n", GetLastError());
    ok(GetLastError() == NO_ERROR, "Error %lu\n", GetLastError());
    CheckSpace(List, L"Q:", 8192, "file removed");
    SetLastError(0xdeadbeef);
    ok(SetupRemoveFromDiskSpaceListA(List, "Q:\\lnt\\renamed.bin", FILEOP_COPY, NULL, 0), "Error %lu\n", GetLastError());
    ok(GetLastError() == ERROR_INVALID_NAME || GetLastError() == ERROR_INVALID_DRIVE, "Error %lu\n", GetLastError());
    CheckSpace(List, L"Q:", 8192, "file removed twice");

    ok(SetupAdjustDiskSpaceListW(List, L"Q:\\", 1000, NULL, 0), "Error %lu\n", GetLastError());
    CheckSpace(List, L"Q:", 9192, "space added");
    Copy = SetupDuplicateDiskSpaceListW(List, NULL, 0, 0);
    ok(Copy != NULL, "Error %lu\n", GetLastError());
    ok(SetupAdjustDiskSpaceListA(List, "Q:\\", -1000, NULL, 0), "Error %lu\n", GetLastError());
    CheckSpace(List, L"Q:", 8192, "space removed");
    if (Copy)
    {
        CheckSpace(Copy, L"Q:", 9192, "duplicate");
        SetupDestroyDiskSpaceList(Copy);
    }
    ok(SetupAdjustDiskSpaceListW(List, L"S:\\", 77, NULL, 0), "Error %lu\n", GetLastError());
    CheckSpace(List, L"S:", 77, "new drive");

    SetLastError(0xdeadbeef);
    ok(!SetupAddSectionToDiskSpaceListW(List, Inf, NULL, L"NoSuchSection", FILEOP_COPY, NULL, 0), "Section found\n");
    ok(GetLastError() == ERROR_SECTION_NOT_FOUND, "Error %lu\n", GetLastError());
    ok(!SetupAddSectionToDiskSpaceListW(List, Inf, NULL, L"Copy.Unknown", FILEOP_COPY, NULL, 0), "Unlisted file added\n");
    ok(SetupDestroyDiskSpaceList(List), "Error %lu\n", GetLastError());
}

static VOID
TestInstallSection(HINF Inf)
{
    WCHAR Drives[16] = L"";
    HDSKSPC List;

    List = SetupCreateDiskSpaceListW(NULL, 0, SPDSL_IGNORE_DISK);
    ok(List != NULL, "Error %lu\n", GetLastError());
    if (!List)
        return;

    ok(SetupAddInstallSectionToDiskSpaceListW(List, Inf, NULL, L"Install", NULL, 0), "Error %lu\n", GetLastError());
    CheckSpace(List, L"Q:", 16384, "install section");
    CheckSpace(List, L"R:", 4096, "install section");
    ok(SetupQueryDrivesInDiskSpaceListW(List, Drives, ARRAYSIZE(Drives), NULL), "Error %lu\n", GetLastError());
    ok(!memcmp(Drives, L"q:\0r:\0", 7 * sizeof(WCHAR)), "Drives %ls\n", Drives);

    ok(SetupRemoveSectionFromDiskSpaceListW(List, Inf, NULL, L"Copy.Main", FILEOP_COPY, NULL, 0), "Error %lu\n", GetLastError());
    CheckSpace(List, L"Q:", 4096, "section removed");
    ok(SetupAddInstallSectionToDiskSpaceListA(List, Inf, NULL, "Install", NULL, 0), "Error %lu\n", GetLastError());
    CheckSpace(List, L"Q:", 16384, "added again");
    ok(SetupAdjustDiskSpaceListW(List, L"Q:\\", 5, NULL, 0), "Error %lu\n", GetLastError());
    ok(SetupRemoveInstallSectionFromDiskSpaceListW(List, Inf, NULL, L"Install", NULL, 0), "Error %lu\n", GetLastError());
    CheckSpace(List, L"Q:", 5, "install section removed");

    SetLastError(0xdeadbeef);
    ok(!SetupAddInstallSectionToDiskSpaceListW(List, Inf, NULL, L"NoSuchSection", NULL, 0), "Section found\n");
    ok(GetLastError() == ERROR_SECTION_NOT_FOUND, "Error %lu\n", GetLastError());
    ok(SetupDestroyDiskSpaceList(List), "Error %lu\n", GetLastError());
}

START_TEST(DiskSpaceSections)
{
    WCHAR Temp[MAX_PATH], Path[MAX_PATH];
    HANDLE File;
    DWORD Written;
    BOOL Ret;
    HINF Inf;

    ok(GetTempPathW(ARRAYSIZE(Temp), Temp) && GetTempFileNameW(Temp, L"lnt", 0, Path), "Error %lu\n", GetLastError());
    File = CreateFileW(Path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    ok(File != INVALID_HANDLE_VALUE, "Error %lu\n", GetLastError());
    if (File == INVALID_HANDLE_VALUE)
        return;
    Ret = WriteFile(File, InfText, sizeof(InfText) - 1, &Written, NULL);
    CloseHandle(File);
    ok(Ret && Written == sizeof(InfText) - 1, "The INF was not written\n");

    Inf = SetupOpenInfFileW(Path, NULL, INF_STYLE_WIN4, NULL);
    ok(Inf != INVALID_HANDLE_VALUE, "Error %lu\n", GetLastError());
    if (Inf != INVALID_HANDLE_VALUE)
    {
        TestSizes(Inf);
        TestSections(Inf);
        TestInstallSection(Inf);
        SetupCloseInfFile(Inf);
    }
    DeleteFileW(Path);
}
