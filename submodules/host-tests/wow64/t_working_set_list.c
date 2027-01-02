/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     A 32-bit program gets the list of its working set in 32-bit entries
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include <stdlib.h>
#include <string.h>
#include <hostcrt.h>
#include "ntstatus.h"
#define WIN32_NO_STATUS
#include "windef.h"
#include "winbase.h"
#include "winternl.h"
static struct { TEB Teb; TEB32 Teb32; } Thread;
#define NtCurrentTeb() (&Thread.Teb)
/* A pointer of this process has more than 32 bits: an argument is the index of one */
#define get_ptr ArgumentPointer
#include "dll/win32/wow64/wow64_private.h"
#undef get_ptr
static void *get_ptr(UINT **Values);
#include "dll/win32/wow64/virtual.c"
#include <hostcheck.h>

#define UNTOUCHED 0xCCCCCCCC
#define HIGH_PAGE 0x7FF612340000ULL

ULONG_PTR highest_user_address = 0x7ffeffff;
USHORT native_machine = IMAGE_FILE_MACHINE_TARGET_HOST, current_machine = IMAGE_FILE_MACHINE_I386;

static void *Pointers[3], *Blocks[64];
static ULONG BlockCount, Calls, Pages, HighPages;
static enum { STEADY, HIGH_GROWS, LOW_GROWS, ALWAYS_SHORT } Growth;
static BOOL NoMemory;
static NTSTATUS Failure;

static void *get_ptr(UINT **Values)
{
    return Pointers[*(*Values)++];
}

void *WINAPI Wow64AllocateTemp(SIZE_T Bytes)
{
    HOST_CHECK(BlockCount < RTL_NUMBER_OF(Blocks));
    return NoMemory ? NULL : (Blocks[BlockCount++] = malloc(Bytes));
}

static ULONG_PTR Entry(ULONG Index)
{
    return ((ULONG_PTR)Index * 0x1000) | (Index % 0x200);
}

/* The working set at each call: too large for a buffer with a quarter more room than the call before needed */
static const ULONG Totals[] = { 1024, 1400, 1900, 2500, 3200, 4100, 5200, 6700 };

/* What the kernel does: the low pages come first, and the count is right even when the buffer is too small */
NTSTATUS WINAPI NtQueryVirtualMemory(HANDLE Process, LPCVOID Address, MEMORY_INFORMATION_CLASS Class, PVOID Buffer, SIZE_T Length, SIZE_T *Returned)
{
    ULONG_PTR *List = Buffer;
    SIZE_T Capacity = Length / sizeof(*List) - 1, Total, Index;

    HOST_CHECK(Class == MemoryWorkingSetInformation && Process == (HANDLE)0x44 && Length >= 2 * sizeof(*List));
    Calls++;
    if (Failure)
        return Failure;
    Total = Totals[min(Calls, RTL_NUMBER_OF(Totals)) - 1];
    if (Growth == HIGH_GROWS)
        HighPages = Total - Pages;
    else if (Growth == LOW_GROWS)
        Pages = Total;
    else if (Growth == ALWAYS_SHORT)
    {
        Pages = min(Capacity + 1, 0x100000);
        HighPages = Capacity + 1 - Pages;
    }
    Total = Pages + HighPages;
    for (Index = 0; Index < min(Total, Capacity); Index++)
        List[Index + 1] = Index < Pages ? Entry(Index) : HIGH_PAGE + (Index - Pages) * 0x1000;
    List[0] = Total;
    if (Returned)
        *Returned = (min(Total, Capacity) + 1) * sizeof(*List);
    return Total > Capacity ? STATUS_INFO_LENGTH_MISMATCH : STATUS_SUCCESS;
}

static NTSTATUS Ask(ULONG *List, ULONG Length, ULONG *Returned)
{
    UINT Arguments[] = { 0x44, 0, MemoryWorkingSetInformation, 1, Length, 2 };
    NTSTATUS Status;
    ULONG Index;

    Pointers[0] = NULL;
    Pointers[1] = List;
    Pointers[2] = Returned;
    Calls = BlockCount = 0;
    Status = wow64_NtQueryVirtualMemory(Arguments);
    for (Index = 0; Index < BlockCount; Index++)
        free(Blocks[Index]);
    return Status;
}

static void Check(ULONG Low, ULONG High, ULONG Room)
{
    ULONG *List = malloc((Room + 1) * sizeof(ULONG)), Returned = UNTOUCHED, Index, Filled;
    NTSTATUS Status;

    memset(List, 0xCC, (Room + 1) * sizeof(ULONG));
    Pages = Low;
    HighPages = High;
    Status = Ask(List, (Room + 1) * sizeof(ULONG), &Returned);
    HOST_CHECK(Calls < 16);
    /* What the last call saw */
    Low = Pages;
    High = HighPages;
    Filled = min(Low, Room);
    HOST_CHECK_MSG(Status == (Low > Room ? STATUS_INFO_LENGTH_MISMATCH : STATUS_SUCCESS), "%u+%u in %u: status %x", Low, High, Room, Status);
    HOST_CHECK_MSG(List[0] == Low, "%u+%u in %u: count %u", Low, High, Room, List[0]);
    HOST_CHECK_MSG(Returned == (Filled + 1) * sizeof(ULONG), "%u+%u in %u: length %u", Low, High, Room, Returned);
    for (Index = 0; Index < Filled && List[Index + 1] == Entry(Index); Index++);
    HOST_CHECK_MSG(Index == Filled, "%u+%u in %u: entry %u is %x", Low, High, Room, Index, List[Index + 1]);
    for (Index = Filled; Index < Room && List[Index + 1] == UNTOUCHED; Index++);
    HOST_CHECK_MSG(Index == Room, "%u+%u in %u: entry %u was written", Low, High, Room, Index);
    free(List);
}

int main(void)
{
    static const ULONG Counts[] = { 0, 1, 2, 1022, 1023, 1024, 1025, 5000, 100000 };
    ULONG Low, High, Room, List[4], Returned;

    for (Low = 0; Low < RTL_NUMBER_OF(Counts); Low++)
    {
        for (High = 0; High < RTL_NUMBER_OF(Counts); High++)
        {
            for (Room = 1; Room < RTL_NUMBER_OF(Counts); Room++)
                Check(Counts[Low], Counts[High], Counts[Room]);
        }
    }

    /* The working set grows while it is read */
    for (Room = 1; Room < RTL_NUMBER_OF(Counts); Room++)
    {
        for (Growth = HIGH_GROWS; Growth <= ALWAYS_SHORT; Growth++)
        {
            Check(1024, 0, Counts[Room]);
            Check(1024, 0, 2048);
            Check(1024, 0, 8192);
        }
    }
    Growth = ALWAYS_SHORT;
    Check(0, 0, 0x100000);
    HOST_CHECK(Pages == 0x100000);
    Growth = STEADY;

    /* Too short for one entry, no memory, and an error of the kernel */
    Pages = 2;
    HighPages = 0;
    for (Room = 0; Room < 2 * sizeof(ULONG); Room++)
        HOST_CHECK(Ask(List, Room, NULL) == STATUS_INFO_LENGTH_MISMATCH && Calls == 0);
    memset(List, 0xCC, sizeof(List));
    Returned = UNTOUCHED;
    NoMemory = TRUE;
    HOST_CHECK(Ask(List, sizeof(List), &Returned) == STATUS_NO_MEMORY && Calls == 0);
    NoMemory = FALSE;
    Failure = STATUS_ACCESS_DENIED;
    HOST_CHECK(Ask(List, sizeof(List), &Returned) == STATUS_ACCESS_DENIED && Calls == 1);
    HOST_CHECK(List[0] == UNTOUCHED && Returned == UNTOUCHED);
    return HOST_CHECK_DONE();
}
