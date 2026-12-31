/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Remove folders from the end of a cabinet
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <windef.h>
#include <winbase.h>
#include <fcntl.h>
#include <fdi.h>

#define FOLDERS 3

static BYTE Cabinet[512];
static LONG Size, Position, DataStart[FOLDERS];
static LONG OpenFiles;

static void
Put(ULONG Value, ULONG Bytes)
{
    while (Bytes--)
    {
        Cabinet[Size++] = (BYTE)Value;
        Value >>= 8;
    }
}

/* One stored file of four bytes in every folder: a, b, c */
static void
Build(void)
{
    ULONG i;

    ZeroMemory(Cabinet, sizeof(Cabinet));
    Size = 0;
    Put('FCSM', 4);
    Put(0, 4);
    Put(0, 4);
    Put(0, 4);
    Put(36 + FOLDERS * 8, 4);
    Put(0, 4);
    Put(0x0103, 2);
    Put(FOLDERS, 2);
    Put(FOLDERS, 2);
    Put(0, 2);
    Put(7, 2);
    Put(0, 2);
    for (i = 0; i < FOLDERS; i++)
    {
        DataStart[i] = 36 + FOLDERS * (8 + 18) + i * 12;
        Put(DataStart[i], 4);
        Put(1, 2);
        Put(0, 2);
    }
    for (i = 0; i < FOLDERS; i++)
    {
        Put(4, 4);
        Put(0, 4);
        Put(i, 2);
        Put(0x5c21, 2);
        Put(0, 2);
        Put(0x20, 2);
        Put('a' + i, 2);
    }
    for (i = 0; i < FOLDERS; i++)
    {
        Put(0, 4);
        Put(4, 2);
        Put(4, 2);
        Put(0x01010101 * ('a' + i), 4);
    }
    *(UNALIGNED LONG *)(Cabinet + 8) = Size;
}

static void * __cdecl
Allocate(ULONG Bytes)
{
    return HeapAlloc(GetProcessHeap(), 0, Bytes);
}

static void __cdecl
Release(void *Memory)
{
    HeapFree(GetProcessHeap(), 0, Memory);
}

static INT_PTR __cdecl
Open(char *Name, int Flags, int Mode)
{
    if (strcmp(Name, "test.cab"))
        return -1;
    OpenFiles++;
    Position = 0;
    return 1;
}

static UINT __cdecl
Read(INT_PTR File, void *Buffer, UINT Bytes)
{
    Bytes = min(Bytes, (UINT)max(Size - Position, 0));
    memcpy(Buffer, Cabinet + Position, Bytes);
    Position += Bytes;
    return Bytes;
}

static UINT __cdecl
Write(INT_PTR File, void *Buffer, UINT Bytes)
{
    if (!Bytes)
        Size = Position;
    if (Bytes > sizeof(Cabinet) - Position)
        return (UINT)-1;
    memcpy(Cabinet + Position, Buffer, Bytes);
    Position += Bytes;
    Size = max(Size, Position);
    return Bytes;
}

static int __cdecl
Close(INT_PTR File)
{
    OpenFiles--;
    return 0;
}

static LONG __cdecl
Seek(INT_PTR File, LONG Distance, int Origin)
{
    Position = Distance + (Origin == SEEK_CUR ? Position : Origin == SEEK_END ? Size : 0);
    return Position;
}

static INT_PTR __cdecl
Notify(FDINOTIFICATIONTYPE Type, PFDINOTIFICATION Data)
{
    if (Type == fdintCOPY_FILE)
    {
        *(PCHAR)Data->pv += 1;
        ((PCHAR)Data->pv)[(BYTE)*(PCHAR)Data->pv] = Data->psz1[0];
    }
    return 0;
}

START_TEST(FDITruncateCabinet)
{
    FDICABINETINFO Info;
    CHAR Names[8];
    ERF Error;
    HFDI Fdi;
    BOOL Result;
    USHORT Keep;

    Fdi = FDICreate(Allocate, Release, Open, Read, Write, Close, Seek, cpuUNKNOWN, &Error);
    ok(Fdi != NULL, "FDICreate failed\n");
    if (!Fdi)
        return;

    for (Keep = 1; Keep < FOLDERS; Keep++)
    {
        Build();
        Result = FDITruncateCabinet(Fdi, "test.cab", Keep);
        ok(Result, "Keep %u: error %d/%d\n", Keep, Error.erfOper, Error.erfType);
        ok(OpenFiles == 0, "%ld files are open\n", OpenFiles);
        ok(Size == DataStart[Keep], "Keep %u: size %ld, expected %ld\n", Keep, Size, DataStart[Keep]);

        ZeroMemory(&Info, sizeof(Info));
        Position = 0;
        Result = FDIIsCabinet(Fdi, 1, &Info);
        ok(Result, "Keep %u: no cabinet any more\n", Keep);
        ok(Info.cbCabinet == Size, "Keep %u: header says %ld\n", Keep, Info.cbCabinet);
        ok(Info.cFolders == Keep, "Keep %u: %u folders\n", Keep, Info.cFolders);
        ok(Info.cFiles == Keep, "Keep %u: %u files\n", Keep, Info.cFiles);
        ok(Info.setID == 7, "Keep %u: set %u\n", Keep, Info.setID);

        ZeroMemory(Names, sizeof(Names));
        Result = FDICopy(Fdi, "test.cab", "", 0, Notify, NULL, Names);
        ok(Result, "Keep %u: error %d/%d\n", Keep, Error.erfOper, Error.erfType);
        ok(Names[0] == Keep && !strncmp(Names + 1, "abc", Keep), "Keep %u: got %d files %s\n", Keep, Names[0], Names + 1);
    }

    Build();
    Result = FDITruncateCabinet(Fdi, "test.cab", FOLDERS);
    ok(!Result, "Removed a folder that is not there\n");
    ok(Size == *(UNALIGNED LONG *)(Cabinet + 8), "The cabinet changed\n");
    Result = FDITruncateCabinet(Fdi, "none.cab", 0);
    ok(!Result && Error.fError && Error.erfOper == FDIERROR_CABINET_NOT_FOUND, "Got %d, error %d\n", Result, Error.erfOper);
    Cabinet[0] = 'X';
    Result = FDITruncateCabinet(Fdi, "test.cab", 1);
    ok(!Result && Error.erfOper == FDIERROR_NOT_A_CABINET, "Got %d, error %d\n", Result, Error.erfOper);
    ok(OpenFiles == 0, "%ld files are open\n", OpenFiles);
    FDIDestroy(Fdi);
}
