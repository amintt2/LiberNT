/*
 * PROJECT:     LiberNT host-native network tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     TransmitFile sends the head and the tail together with the file
 * COPYRIGHT:   Copyright 2026 LiberNT
 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef int NTSTATUS, OBJECT_ATTRIBUTES;
typedef unsigned int ULONG;
typedef uint64_t ULONGLONG;
typedef uintptr_t ULONG_PTR, *PULONG_PTR;
typedef void VOID, *PVOID, *HANDLE;
typedef unsigned char BOOLEAN, *PUCHAR;
typedef struct { int64_t QuadPart; } LARGE_INTEGER;
typedef struct { NTSTATUS Status; ULONG_PTR Information; } IO_STATUS_BLOCK;
typedef struct { IO_STATUS_BLOCK IoStatus; } IRP, *PIRP;
typedef struct { const char *Data; int64_t Size, KnownSize; } FILE_OBJECT, *PFILE_OBJECT;
typedef struct { ULONG len; char *buf; } AFD_WSABUF, *PAFD_WSABUF;
typedef struct
{
    PIRP Irp;
    PFILE_OBJECT SocketObject, FileObject;
    LARGE_INTEGER Offset;
    ULONG References, WriteLength, PacketLength, Flags, HeadLength, TailLength;
    PVOID Head, Tail;
    AFD_WSABUF SendBuffers[3];
    struct { PAFD_WSABUF BufferArray; ULONG BufferCount, AfdFlags, TdiFlags; } SendInfo;
    struct { ULONG DisconnectType; LARGE_INTEGER Timeout; } DisconnectInfo;
} CONTEXT, *PAFD_TRANSMIT_CONTEXT;

#define NTAPI
#define ASSERT assert
#define NT_SUCCESS(Status) ((Status) >= 0)
#define STATUS_SUCCESS 0
#define STATUS_PENDING 1
#define STATUS_END_OF_FILE (-1)
#define STATUS_INSUFFICIENT_RESOURCES (-3)
#define STATUS_UNSUCCESSFUL (-4)
#define STATUS_INVALID_PARAMETER (-5)
#define MAXLONGLONG INT64_MAX
#define AFD_TRANSMIT_BUFFERS 3
#define AFD_TF_DISCONNECT 1
#define AFD_DISCONNECT_SEND 1
#define AFD_OVERLAPPED 2
#define IOCTL_AFD_SEND 1
#define IOCTL_AFD_DISCONNECT 2
#define PASSIVE_LEVEL 0
#define KeGetCurrentIrql() PASSIVE_LEVEL
#define ExAllocatePoolWithTag(Pool, Size, Tag) malloc(Size)
#define ExFreePoolWithTag(Buffer, Tag) free(Buffer)
#define ObOpenObjectByPointer(File, a, b, c, d, e, Handle) (*(Handle) = (File), STATUS_SUCCESS)
#define ObDereferenceObject(Object) ((void)(Object))
#define InitializeObjectAttributes(a, ...) ((void)(a))
#define ZwCreateEvent(Handle, ...) (*(Handle) = NULL, STATUS_SUCCESS)
#define ZwClearEvent(Handle) ((void)(Handle))
#define ZwClose(Handle) ((void)(Handle))
#define ZwWaitForSingleObject(...) abort()
#define FsRtlGetFileSize(File, Length) ((Length)->QuadPart = (File)->KnownSize, (File)->KnownSize < 0 ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS)
#define AfdStopTransmitCancel(Context) ((void)0)
#define AfdDereferenceTransmit(Context) ((void)0)
#define PsTerminateSystemThread(Status) ((void)0)
#define IoCompleteRequest(Irp, Boost) ((void)0)

static char Stream[64];
static ULONG StreamLength, Sends, Room;
static BOOLEAN CountOnly;

static NTSTATUS
AfdTransmitCall(CONTEXT *Context, ULONG Code, PVOID Info, ULONG Size, PULONG_PTR Sent)
{
    ULONG Index, Left = Room;

    assert(Code == IOCTL_AFD_SEND && Info == &Context->SendInfo && Size == sizeof(Context->SendInfo));
    Sends++;
    *Sent = 0;
    if (CountOnly)
    {
        for (Index = 0; Index < Context->SendInfo.BufferCount; Index++)
            *Sent += Context->SendInfo.BufferArray[Index].len;
        return STATUS_SUCCESS;
    }
    for (Index = 0; Index < Context->SendInfo.BufferCount && Left; Index++)
    {
        AFD_WSABUF *Buffer = &Context->SendInfo.BufferArray[Index];
        ULONG Length = Buffer->len < Left ? Buffer->len : Left;

        assert(Length != 0 && StreamLength + Length <= sizeof(Stream));
        memcpy(Stream + StreamLength, Buffer->buf, Length);
        StreamLength += Length;
        Left -= Length;
        *Sent += Length;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS
LntReadFileAt(FILE_OBJECT *File, HANDLE Event, IO_STATUS_BLOCK *Io, PVOID Buffer, ULONG Length, LARGE_INTEGER *Offset)
{
    (void)Event;
    if (Offset->QuadPart >= File->Size)
        return STATUS_END_OF_FILE;
    if (Length > File->Size - Offset->QuadPart)
        Length = (ULONG)(File->Size - Offset->QuadPart);
    if (!CountOnly)
        memcpy(Buffer, File->Data + Offset->QuadPart, Length);
    Io->Information = Length;
    return STATUS_SUCCESS;
}

#include "afd_transmit_file.h"

static PVOID Copy(const char *Text)
{
    return *Text ? strdup(Text) : NULL;
}

static unsigned
Check(const char *Head, const char *Data, const char *Tail, ULONG Length, ULONG Packet, ULONG Space,
      const char *Expected, ULONG ExpectedSends)
{
    int64_t Size = Data ? (int64_t)strlen(Data) : 0;
    FILE_OBJECT File = { Data, Size, Size };
    IRP Irp = { { 0, 0 } };
    CONTEXT Context = { .Irp = &Irp, .References = 1, .FileObject = Data ? &File : NULL, .WriteLength = Length,
                        .PacketLength = Packet, .Head = Copy(Head), .HeadLength = (ULONG)strlen(Head),
                        .Tail = Copy(Tail), .TailLength = (ULONG)strlen(Tail) };

    StreamLength = Sends = 0;
    Room = Space;
    AfdTransmitThread(&Context);
    printf("\"%.*s\" in %u sends, expected \"%s\" in %u\n", (int)StreamLength, Stream, Sends, Expected, ExpectedSends);
    return Irp.IoStatus.Status != STATUS_SUCCESS || Irp.IoStatus.Information != strlen(Expected) ||
           StreamLength != strlen(Expected) || memcmp(Stream, Expected, StreamLength) || Sends != ExpectedSends;
}

/* A file of the given size, of which the file system reports KnownSize, with a head and a tail of 4 bytes each */
static unsigned
CheckLarge(int64_t Size, int64_t KnownSize, int64_t Offset, ULONG Length, NTSTATUS CheckStatus, NTSTATUS SendStatus, uint64_t Expected)
{
    FILE_OBJECT File = { NULL, Size, KnownSize };
    IRP Irp = { { 0, 0 } };
    CONTEXT Context = { .Irp = &Irp, .References = 1, .FileObject = &File, .Offset = { Offset }, .WriteLength = Length,
                        .PacketLength = 0x1000000, .Head = strdup("head"), .HeadLength = 4, .Tail = strdup("tail"), .TailLength = 4 };
    NTSTATUS Status = AfdCheckTransmitFile(&Context);
    unsigned Failed = Status != CheckStatus;

    CountOnly = 1;
    AfdTransmitThread(&Context);
    CountOnly = 0;
    Failed |= Irp.IoStatus.Status != SendStatus;
    if (SendStatus == STATUS_SUCCESS)
        Failed |= Irp.IoStatus.Information != Expected;
    else
        Failed |= Irp.IoStatus.Information > AFD_TRANSMIT_MAXIMUM;
    printf("%lld bytes: check %d, status %d, %llu sent%s\n", (long long)Size, Status, Irp.IoStatus.Status,
           (unsigned long long)Irp.IoStatus.Information, Failed ? ", wrong" : "");
    return Failed;
}

int main(void)
{
    const int64_t Most = 2147483646, FourGiB = 0x100000000;
    unsigned Failures = 0;

    Failures += Check("head", NULL, "tail", 0, 8, 64, "headtail", 1);
    Failures += Check("head", "file", "tail", 0, 8, 64, "headfiletail", 1);
    Failures += Check("head", "file", "tail", 0, 4, 64, "headfiletail", 1);
    Failures += Check("head", "file", "tail", 2, 8, 64, "headfitail", 1);
    Failures += Check("head", "longer file", "tail", 0, 8, 64, "headlonger filetail", 2);
    Failures += Check("head", "", "tail", 0, 8, 64, "headtail", 1);
    Failures += Check("", "file", "", 0, 8, 64, "file", 1);
    Failures += Check("", "", "", 0, 8, 64, "", 0);
    /* The socket takes less than it is given */
    Failures += Check("head", "file", "tail", 0, 8, 5, "headfiletail", 3);
    Failures += Check("head", "file", "tail", 0, 8, 4, "headfiletail", 3);

    Failures += CheckLarge(Most - 8, Most - 8, 0, 0, STATUS_SUCCESS, STATUS_SUCCESS, Most);
    Failures += CheckLarge(Most - 7, Most - 7, 0, 0, STATUS_INVALID_PARAMETER, STATUS_INVALID_PARAMETER, 0);
    Failures += CheckLarge(FourGiB + 100, FourGiB + 100, 0, 0, STATUS_INVALID_PARAMETER, STATUS_INVALID_PARAMETER, 0);
    /* The rest of a large file, and a part of it */
    Failures += CheckLarge(FourGiB + 100, FourGiB + 100, FourGiB, 0, STATUS_SUCCESS, STATUS_SUCCESS, 108);
    Failures += CheckLarge(FourGiB + 100, FourGiB + 100, 0, (ULONG)Most - 8, STATUS_SUCCESS, STATUS_SUCCESS, Most);
    Failures += CheckLarge(FourGiB + 100, FourGiB + 100, 0, (ULONG)Most - 7, STATUS_INVALID_PARAMETER, STATUS_INVALID_PARAMETER, 0);
    /* The size is not known before the end */
    Failures += CheckLarge(FourGiB + 100, -1, 0, 0, STATUS_SUCCESS, STATUS_INVALID_PARAMETER, 0);
    return Failures != 0;
}
