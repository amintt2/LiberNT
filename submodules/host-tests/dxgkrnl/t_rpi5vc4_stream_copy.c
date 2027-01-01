/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     The Raspberry Pi 5 driver checks the copy of a command stream that the program changes meanwhile
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#ifndef _M_ARM64
#define _ARM64_BARRIER_SY 0xF
#define __dsb(Type) __sync_synchronize()
#endif

#include "rpi5vc4.h"
#include "program_ring.h"
#include "drivers/directx/rpi5vc4/rpi5vc4_wddm.c"

#define PACKETS 3

static RPI5VC4_WDDM_DEVICE Device;
static RPI5VC4_DMA_PACKET Stream[PACKETS], Dma[PACKETS];

/* A length that leads the walk back to the first packet */
static VOID
WrapLength(VOID)
{
    ((PRPI5VC4_DMA_PACKET)Ring)[1].Length = 0 - (ULONG)sizeof(RPI5VC4_DMA_PACKET);
}

static NTSTATUS
Run(ULONG AtCopy, BOOLEAN After)
{
    DXGKARG_RENDER Render;
    NTSTATUS Status;

    RingStart(Stream, sizeof(Stream), AtCopy, After, WrapLength);
    RtlZeroMemory(Dma, sizeof(Dma));
    RtlZeroMemory(&Render, sizeof(Render));
    Render.pCommand = Ring;
    Render.CommandLength = sizeof(Stream);
    Render.pDmaBuffer = Dma;
    Render.DmaSize = sizeof(Dma);
    Status = Rpi5Vc4DdiRender(&Device, &Render);
    HOST_CHECK_MSG(RingCopies == 1, "the stream is copied %u times", (unsigned)RingCopies);
    HOST_CHECK(Render.pDmaBuffer == (NT_SUCCESS(Status) ? (PVOID)(Dma + PACKETS) : (PVOID)Dma));
    return Status;
}

int
main(void)
{
    ULONG Index;

    Device.Magic = RPI5VC4_DEVICE_MAGIC;
    for (Index = 0; Index < PACKETS; Index++)
    {
        Stream[Index].Magic = RPI5VC4_DMA_PACKET_MAGIC;
        Stream[Index].Op = RPI5VC4_DMA_OP_NOP;
        Stream[Index].Length = sizeof(Stream[Index]);
    }
    HOST_CHECK(Run(0, FALSE) == STATUS_SUCCESS);
    HOST_CHECK(RtlEqualMemory(Dma, Stream, sizeof(Dma)));
    HOST_CHECK_MSG(Run(1, FALSE) == STATUS_INVALID_PARAMETER, "a stream changed before the copy is accepted");
    HOST_CHECK_MSG(Run(1, TRUE) == STATUS_SUCCESS, "a change after the copy matters");
    HOST_CHECK(RtlEqualMemory(Dma, Stream, sizeof(Dma)));
    return HOST_CHECK_DONE();
}
