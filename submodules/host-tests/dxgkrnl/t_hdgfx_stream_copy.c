/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     The Intel driver emits the same copy of a 2D command that it checked, while the program changes it
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "hdgfx.h"
#include "program_ring.h"
#include "drivers/directx/hdgfx/hdgfx_dma.c"

#define WIDTH 64
#define HEIGHT 32
#define PITCH (WIDTH * SOFTGPU_DISPLAY_BYTES_PER_PIXEL)

static HDGFX_ADAPTER Adapter;
static HDGFX_PROCESS Process;
static HDGFX_DEVICE KmdDevice;
static HDGFX_OPEN Open;
static SOFTGPU_CMD Command;
static UCHAR Dma[PAGE_SIZE];

ULONGLONG
HdgfxMaxAllocationSize(PHDGFX_ADAPTER Owner, BOOLEAN Standard)
{
    return Owner->SlabSize;
}

static VOID
LeaveSurface(VOID)
{
    ((PSOFTGPU_CMD)Ring)->DstRect.top += HEIGHT * 1000;
    ((PSOFTGPU_CMD)Ring)->DstRect.bottom += HEIGHT * 1000;
}

static NTSTATUS
Run(ULONG AtCopy, BOOLEAN After)
{
    D3DDDI_PATCHLOCATIONLIST Patches[2], PatchesOut[4];
    DXGK_ALLOCATIONLIST Allocation;
    DXGKARG_RENDER Render;

    RingStart(&Command, sizeof(Command), AtCopy, After, LeaveSurface);
    RtlZeroMemory(Patches, sizeof(Patches));
    Patches[0].PatchOffset = FIELD_OFFSET(SOFTGPU_CMD, SrcAddress);
    Patches[1].PatchOffset = FIELD_OFFSET(SOFTGPU_CMD, DstAddress);
    RtlZeroMemory(&Allocation, sizeof(Allocation));
    Allocation.hDeviceSpecificAllocation = &Open;
    Allocation.WriteOperation = 1;
    RtlZeroMemory(Dma, sizeof(Dma));
    RtlZeroMemory(&Render, sizeof(Render));
    Render.pCommand = Ring;
    Render.CommandLength = sizeof(Command);
    Render.pDmaBuffer = Dma;
    Render.DmaSize = sizeof(Dma);
    Render.pAllocationList = &Allocation;
    Render.AllocationListSize = 1;
    Render.pPatchLocationListIn = Patches;
    Render.PatchLocationListInSize = 2;
    Render.pPatchLocationListOut = PatchesOut;
    Render.PatchLocationListOutSize = 4;
    return HdgfxDdiRender(&KmdDevice, &Render);
}

static VOID
ExpectCommand(VOID)
{
    PHDGFX_DMA_RECORD Record = (PHDGFX_DMA_RECORD)Dma;
    PSOFTGPU_CMD Emitted = (PSOFTGPU_CMD)(Record + 1);

    HOST_CHECK(Record->Type == HDGFX_DMA_CPU);
    HOST_CHECK_MSG(RtlEqualMemory(&Emitted->DstRect, &Command.DstRect, sizeof(RECT)), "another rectangle than the checked one is emitted");
}

int
main(void)
{
    Adapter.Magic = HDGFX_ADAPTER_MAGIC;
    Adapter.SlabSize = 0x1000000;
    Process.Magic = HDGFX_PROCESS_MAGIC;
    Process.Adapter = &Adapter;
    KmdDevice.Magic = HDGFX_DEVICE_MAGIC;
    KmdDevice.Adapter = &Adapter;
    KmdDevice.Process = &Process;
    Open.Magic = HDGFX_OPEN_MAGIC;
    Open.Device = &KmdDevice;
    Open.Width = WIDTH;
    Open.Height = HEIGHT;
    Open.Pitch = PITCH;
    Open.Size = PITCH * HEIGHT;
    Open.Format = D3DDDIFMT_X8R8G8B8;
    Command.Magic = SOFTGPU_CMD_MAGIC;
    Command.Op = SOFTGPU_CMD_OP_BLT;
    Command.Size = sizeof(Command);
    /* Overlapping, so the whole command goes into the DMA buffer for the processor */
    Command.SrcRect.right = Command.DstRect.right = WIDTH;
    Command.SrcRect.bottom = HEIGHT / 2;
    Command.DstRect.top = 1;
    Command.DstRect.bottom = HEIGHT / 2 + 1;
    Command.SrcPitch = Command.DstPitch = PITCH;

    HOST_CHECK(Run(0, FALSE) == STATUS_SUCCESS);
    HOST_CHECK_MSG(RingCopies == 2, "the command is copied %u times", (unsigned)RingCopies);
    ExpectCommand();
    HOST_CHECK_MSG(Run(1, FALSE) == STATUS_INVALID_PARAMETER, "a command changed before the check is accepted");
    HOST_CHECK_MSG(Run(2, FALSE) == STATUS_INVALID_PARAMETER, "a command changed between check and emission is accepted");
    HOST_CHECK_MSG(Run(2, TRUE) == STATUS_SUCCESS, "a change after the last copy matters");
    ExpectCommand();
    return HOST_CHECK_DONE();
}
