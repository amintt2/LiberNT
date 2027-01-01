/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     The software graphics engine checks the copy of a command stream that the program changes meanwhile
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "sdk/lib/drivers/softgpu/softgpu.h"
#include "program_ring.h"
#include "sdk/lib/drivers/softgpu/dma.c"

#define WIDTH 64
#define HEIGHT 32
#define PITCH (WIDTH * SOFTGPU_DISPLAY_BYTES_PER_PIXEL)

static SOFTGPU_DEVICE Device;
static SOFTGPU_PROCESS Process;
static SOFTGPU_KMD_DEVICE KmdDevice;
static SOFTGPU_OPENALLOC Open;
static SOFTGPU_CMD Stream[2], Dma[2];

static VOID
LeaveSurface(VOID)
{
    ((PSOFTGPU_CMD)Ring)[1].DstRect.bottom = HEIGHT * 1000;
}

static VOID
PagingCommand(VOID)
{
    ((PSOFTGPU_CMD)Ring)[1].Op = 0x7777;
}

static NTSTATUS
Run(ULONG AtCopy, BOOLEAN After, VOID (*Routine)(VOID))
{
    D3DDDI_PATCHLOCATIONLIST Patches[2], PatchesOut[2];
    DXGK_ALLOCATIONLIST Allocation;
    DXGKARG_RENDER Render;
    NTSTATUS Status;
    ULONG Index;

    RingStart(Stream, sizeof(Stream), AtCopy, After, Routine);
    RtlZeroMemory(Patches, sizeof(Patches));
    for (Index = 0; Index < 2; Index++)
        Patches[Index].PatchOffset = Index * sizeof(SOFTGPU_CMD) + FIELD_OFFSET(SOFTGPU_CMD, DstAddress);
    RtlZeroMemory(&Allocation, sizeof(Allocation));
    Allocation.hDeviceSpecificAllocation = &Open;
    Allocation.WriteOperation = 1;
    RtlZeroMemory(Dma, sizeof(Dma));
    RtlZeroMemory(&Render, sizeof(Render));
    Render.pCommand = Ring;
    Render.CommandLength = sizeof(Stream);
    Render.pDmaBuffer = Dma;
    Render.DmaSize = sizeof(Dma);
    Render.pAllocationList = &Allocation;
    Render.AllocationListSize = 1;
    Render.pPatchLocationListIn = Patches;
    Render.PatchLocationListInSize = 2;
    Render.pPatchLocationListOut = PatchesOut;
    Render.PatchLocationListOutSize = 2;
    Status = SoftGpuDdiRender(&KmdDevice, &Render);
    HOST_CHECK_MSG(RingCopies == 1, "the stream is copied %u times", (unsigned)RingCopies);
    HOST_CHECK(Render.pDmaBuffer == (NT_SUCCESS(Status) ? (PVOID)(Dma + 2) : (PVOID)Dma));
    return Status;
}

int
main(void)
{
    ULONG Index;

    Device.Magic = SOFTGPU_DEVICE_MAGIC;
    Device.FrameBufferSize = 0x100000;
    Process.Magic = SOFTGPU_PROCESS_MAGIC;
    Process.Adapter = &Device;
    KmdDevice.Magic = SOFTGPU_KMD_DEVICE_MAGIC;
    KmdDevice.Adapter = &Device;
    KmdDevice.Process = &Process;
    Open.Magic = SOFTGPU_OPENALLOC_MAGIC;
    Open.Device = &KmdDevice;
    Open.Width = WIDTH;
    Open.Height = HEIGHT;
    Open.Pitch = PITCH;
    Open.Size = PITCH * HEIGHT;
    Open.Format = D3DDDIFMT_X8R8G8B8;
    for (Index = 0; Index < 2; Index++)
    {
        Stream[Index].Magic = SOFTGPU_CMD_MAGIC;
        Stream[Index].Op = SOFTGPU_CMD_OP_FILL;
        Stream[Index].Size = sizeof(Stream[Index]);
        Stream[Index].DstRect.right = WIDTH;
        Stream[Index].DstRect.bottom = HEIGHT;
        Stream[Index].DstPitch = PITCH;
    }
    HOST_CHECK(Run(0, FALSE, NULL) == STATUS_SUCCESS);
    HOST_CHECK(RtlEqualMemory(Dma, Stream, sizeof(Dma)));
    HOST_CHECK_MSG(!NT_SUCCESS(Run(1, FALSE, LeaveSurface)), "a rectangle changed before the copy is accepted");
    HOST_CHECK_MSG(Run(1, FALSE, PagingCommand) == STATUS_INVALID_PARAMETER, "a command changed before the copy is accepted");
    HOST_CHECK_MSG(Run(1, TRUE, LeaveSurface) == STATUS_SUCCESS, "a change after the copy matters");
    HOST_CHECK(RtlEqualMemory(Dma, Stream, sizeof(Dma)));
    return HOST_CHECK_DONE();
}
