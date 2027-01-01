/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     A command buffer the program can write at any time, and that a driver may only read by copying it
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

/* Include this after the driver's header and before its source. */
#include <hostrt.h>
#include <sys/mman.h>

#define RING_BYTES 0x4000

static UCHAR *Ring;
static ULONG RingCopies, ChangeAtCopy;
static BOOLEAN ChangeAfterCopy;
static VOID (*Change)(VOID);

/* Outside RingCopy the memory cannot be read, so a driver that looks at it directly ends the test. */
static VOID
RingAccess(BOOLEAN Open)
{
    HOST_CHECK(mprotect(Ring, RING_BYTES, Open ? PROT_READ | PROT_WRITE : PROT_NONE) == 0);
}

static VOID
RingCopy(PVOID Destination, CONST VOID *Source, SIZE_T Length)
{
    if ((ULONG_PTR)Source - (ULONG_PTR)Ring >= RING_BYTES)
    {
        memmove(Destination, Source, Length);
        return;
    }
    HOST_CHECK_MSG(Length <= RING_BYTES - ((ULONG_PTR)Source - (ULONG_PTR)Ring), "the copy reads behind the command buffer");
    RingAccess(TRUE);
    RingCopies++;
    if (RingCopies == ChangeAtCopy && !ChangeAfterCopy)
        Change();
    memcpy(Destination, Source, Length);
    if (RingCopies == ChangeAtCopy && ChangeAfterCopy)
        Change();
    RingAccess(FALSE);
}

static VOID
RingStart(CONST VOID *Stream, SIZE_T Length, ULONG AtCopy, BOOLEAN After, VOID (*Routine)(VOID))
{
    if (Ring == NULL)
        Ring = mmap(NULL, RING_BYTES, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    HOST_CHECK(Ring != MAP_FAILED);
    RingAccess(TRUE);
    memset(Ring, 0, RING_BYTES);
    memcpy(Ring, Stream, Length);
    RingAccess(FALSE);
    RingCopies = 0;
    ChangeAtCopy = AtCopy;
    ChangeAfterCopy = After;
    Change = Routine;
}

#undef RtlCopyMemory
#define RtlCopyMemory(Destination, Source, Length) RingCopy((Destination), (Source), (Length))
