/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     The Raspberry Pi 3 driver reads the header of a submission once, while the program changes it
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define SOFTGPU_PLATFORM_HARDWARE_3D 1
#include "vc4_drv.h"
#include "program_ring.h"
#include "drivers/directx/rpi3vc4/rpi3vc4_validate.c"

#define BUFFERS 2
#define BIN_BYTES 64

typedef struct _SUBMISSION
{
    RPI3VC4_SUBMIT_CL Header;
    ULONG Flags[BUFFERS];
    UCHAR Bin[BIN_BYTES];
} SUBMISSION, *PSUBMISSION;

static SOFTGPU_DEVICE Device;
static SOFTGPU_KMD_DEVICE KmdDevice;
static RPI3VC4_CONTEXT Platform;
static SOFTGPU_OPENALLOC Open;
static SUBMISSION Submission;
static UCHAR *Dma;
static struct drm_vc4_submit_cl Seen;
static ULONG SeenBuffers;
static BOOLEAN BinSeen, BinIntact;

int
vc4_get_rcl(struct drm_device *Drm, struct vc4_exec_info *Exec)
{
    Seen = *Exec->args;
    SeenBuffers = Exec->bo_count;
    return 0;
}

int
vc4_validate_bin_cl(struct drm_device *Drm, void *Validated, void *Unvalidated, struct vc4_exec_info *Exec)
{
    BinSeen = TRUE;
    BinIntact = RtlEqualMemory(Unvalidated, Submission.Bin, BIN_BYTES);
    return -1;
}

int
vc4_validate_shader_recs(struct drm_device *Drm, struct vc4_exec_info *Exec)
{
    return -1;
}

struct vc4_validated_shader_info *
vc4_validate_shader(struct drm_gem_cma_object *Shader)
{
    HOST_CHECK_MSG(FALSE, "a buffer becomes a shader after the check");
    return NULL;
}

static VOID
ChangeHeader(VOID)
{
    PSUBMISSION Program = (PSUBMISSION)Ring;

    Program->Header.BoHandleCount = 1;
    Program->Header.BinClSize = RPI3VC4_MAX_SUBMIT_STREAM_BYTES;
    Program->Header.ResourceFlagsOffset = 0x7FFFFFF0;
    Program->Header.ScratchBytes = MAXULONG;
    Program->Header.Width = 1;
}

static VOID
ChangeBin(VOID)
{
    memset(((PSUBMISSION)Ring)->Bin, 0xEE, BIN_BYTES);
}

static NTSTATUS
Run(ULONG AtCopy, BOOLEAN After, VOID (*Routine)(VOID))
{
    DXGK_ALLOCATIONLIST Allocations[BUFFERS];
    DXGKARG_RENDER Render;
    LONG Before = (LONG)(HostPoolAllocations - HostPoolFrees);
    NTSTATUS Status;
    ULONG Index;

    RingStart(&Submission, sizeof(Submission), AtCopy, After, Routine);
    RtlZeroMemory(Allocations, sizeof(Allocations));
    for (Index = 0; Index < BUFFERS; Index++)
    {
        Allocations[Index].hDeviceSpecificAllocation = &Open;
        Allocations[Index].SegmentId = SOFTGPU_SEGMENT_ID;
        Allocations[Index].PhysicalAddress.QuadPart = Device.FrameBufferPhys.QuadPart;
    }
    RtlZeroMemory(&Seen, sizeof(Seen));
    BinSeen = BinIntact = FALSE;
    SeenBuffers = 0;
    RtlZeroMemory(&Render, sizeof(Render));
    Render.pCommand = Ring;
    Render.CommandLength = sizeof(Submission);
    Render.pDmaBuffer = Dma;
    Render.DmaSize = RPI3VC4_SUBMIT_SCRATCH_MINIMUM + PAGE_SIZE;
    Render.pAllocationList = Allocations;
    Render.AllocationListSize = BUFFERS;
    Status = Rpi3Vc4ValidateRender(&Device, &KmdDevice, &Render);
    HOST_CHECK((LONG)(HostPoolAllocations - HostPoolFrees) == Before);
    return Status;
}

int
main(void)
{
    Device.Magic = SOFTGPU_DEVICE_MAGIC;
    Device.PlatformContext = &Platform;
    Device.FrameBufferPhys.QuadPart = 0x10000000;
    Device.FrameBufferSize = 0x100000;
    Platform.V3dReady = TRUE;
    Platform.BusAlias = 0xC0000000;
    Open.Magic = SOFTGPU_OPENALLOC_MAGIC;
    Open.Device = &KmdDevice;
    Open.Size = PAGE_SIZE;
    Dma = mmap(NULL, RPI3VC4_SUBMIT_SCRATCH_MINIMUM + PAGE_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    HOST_CHECK(Dma != MAP_FAILED);

    Submission.Header.Version = RPI3VC4_SUBMIT_CL_VERSION;
    Submission.Header.Size = sizeof(Submission.Header);
    Submission.Header.BoHandleCount = BUFFERS;
    Submission.Header.Width = 640;
    Submission.Header.Height = 480;
    Submission.Header.ScratchBytes = RPI3VC4_SUBMIT_SCRATCH_MINIMUM;
    Submission.Header.BinClOffset = Submission.Header.ShaderRecOffset = Submission.Header.UniformsOffset = FIELD_OFFSET(SUBMISSION, Bin);
    Submission.Header.ResourceFlagsOffset = FIELD_OFFSET(SUBMISSION, Flags);
    memset(Submission.Bin, 0x11, BIN_BYTES);

    HOST_CHECK(Run(0, FALSE, NULL) == STATUS_SUCCESS);
    HOST_CHECK(Seen.width == 640 && SeenBuffers == BUFFERS);
    HOST_CHECK_MSG(!NT_SUCCESS(Run(1, FALSE, ChangeHeader)), "a header changed before the copy is accepted");
    HOST_CHECK_MSG(Run(1, TRUE, ChangeHeader) == STATUS_SUCCESS, "a change after the copy matters");
    HOST_CHECK(Seen.width == 640 && Seen.bin_cl_size == 0 && SeenBuffers == BUFFERS);

    /* Copies: the header, the flags of each buffer, then the three streams */
    Submission.Header.BinClSize = BIN_BYTES;
    HOST_CHECK(Run(2 + BUFFERS, TRUE, ChangeBin) == STATUS_ILLEGAL_INSTRUCTION);
    HOST_CHECK_MSG(BinSeen && BinIntact, "the list is checked in the program's memory");
    return HOST_CHECK_DONE();
}
