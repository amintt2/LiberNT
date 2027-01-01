/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     TransmitFile sends the head and the tail together with the file
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "transmit.h"

#define UNKNOWN_SIZE (-1)

static FILE_OBJECT File;
static PCSTR Data;
static LONGLONG FileSize, KnownSize;
static ULONG Reads, GrownLength;

NTSTATUS NTAPI
FsRtlGetFileSize(PFILE_OBJECT FileObject, PLARGE_INTEGER Size)
{
    HOST_CHECK(FileObject == &File);
    Size->QuadPart = KnownSize;
    return KnownSize == UNKNOWN_SIZE ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}

NTSTATUS NTAPI
LntReadFileAt(HANDLE Handle, HANDLE Event, PIO_STATUS_BLOCK Iosb, PVOID Buffer, ULONG Length, PLARGE_INTEGER Offset)
{
    HOST_CHECK(Handle == &File && Length);
    Reads++;
    if (Offset->QuadPart >= FileSize)
        return STATUS_END_OF_FILE;
    Iosb->Status = STATUS_SUCCESS;
    Iosb->Information = (ULONG_PTR)min(Length, FileSize - Offset->QuadPart);
    if (Data)
        memcpy(Buffer, Data + Offset->QuadPart, Iosb->Information);
    return STATUS_SUCCESS;
}

static IO_STATUS_BLOCK
SendFile(PCSTR Head, PCSTR Tail, BOOLEAN HasFile, LONGLONG Offset, ULONG Length, ULONG Packet, NTSTATUS Dispatch)
{
    AFD_TRANSMIT_FILE_INFO Info = {{{0}}};

    Info.Offset.QuadPart = Offset;
    Info.FileHandle = HasFile ? (ULONG_PTR)&File : 0;
    Info.Head = (ULONG_PTR)Head;
    Info.HeadLength = (ULONG)strlen(Head);
    Info.Tail = (ULONG_PTR)Tail;
    Info.TailLength = (ULONG)strlen(Tail);
    Info.WriteLength = Length;
    Info.SendPacketLength = Packet;
    Reads = 0;
    OpenSocket(FALSE);
    return Transmit(AfdTransmitFile, &Info, sizeof(Info), Dispatch);
}

static VOID
Check(PCSTR Head, PCSTR Content, PCSTR Tail, ULONG Length, ULONG Packet, ULONG Space, PCSTR Expected, ULONG ExpectedSends)
{
    IO_STATUS_BLOCK Iosb;

    Data = Content;
    FileSize = KnownSize = Content ? strlen(Content) : 0;
    Room = Space;
    Iosb = SendFile(Head, Tail, Content != NULL, 0, Length, Packet, STATUS_PENDING);
    HOST_CHECK_MSG(Iosb.Status == STATUS_SUCCESS && Iosb.Information == strlen(Expected) && Sends == ExpectedSends &&
                   SentBytes == strlen(Expected) && !memcmp(Sent, Expected, SentBytes),
                   "\"%.*s\" in %u sends, expected \"%s\" in %u", (int)SentBytes, (PCSTR)Sent, Sends, Expected, ExpectedSends);
}

static VOID
Grow(PAFD_TRANSMIT_CONTEXT Context)
{
    KnownSize = FileSize;
    Context->WriteLength = GrownLength;
}

/*
 * A head and a tail of 4 bytes each around a file whose size is known before, or only when its end is read, or which
 * was empty when the request came. Known and Unknown are what the request returns in the first two cases. The last one
 * checks the limit of the worker on its own.
 */
static VOID
CheckLarge(LONGLONG Size, LONGLONG Offset, ULONG Length, NTSTATUS Known, NTSTATUS Unknown, NTSTATUS Expected, ULONG_PTR ExpectedBytes)
{
    NTSTATUS Dispatch[] = { Known, Unknown, STATUS_PENDING };
    LONGLONG Sizes[] = { Size, UNKNOWN_SIZE, Offset };
    IO_STATUS_BLOCK Iosb;
    ULONG Case;

    Data = NULL;
    FileSize = Size;
    Room = MAXULONG;
    CountOnly = TRUE;
    GrownLength = Length;
    for (Case = 0; Case < RTL_NUMBER_OF(Sizes); Case++)
    {
        KnownSize = Sizes[Case];
        BeforeWorker = Case == 2 ? Grow : NULL;
        Iosb = SendFile("head", "tail", TRUE, Offset, Case == 2 ? 0 : Length, 0, Dispatch[Case]);
        HOST_CHECK_MSG(Iosb.Status == Expected, "%lld bytes, case %u: status %#x", (long long)Size, Case, (unsigned)Iosb.Status);
        HOST_CHECK(Iosb.Information == SentBytes);
        HOST_CHECK((Reads != 0) == (Dispatch[Case] == STATUS_PENDING));
        if (NT_SUCCESS(Expected))
            HOST_CHECK(Iosb.Information == ExpectedBytes);
        else
            HOST_CHECK(Iosb.Information <= AFD_TRANSMIT_MAXIMUM);
    }
    BeforeWorker = NULL;
    CountOnly = FALSE;
}

int main(void)
{
    const LONGLONG Most = 2147483646, FourGiB = 0x100000000LL;

    HOST_CHECK(AFD_TRANSMIT_MAXIMUM == Most);
    MaximumBuffers = 3;
    Check("head", NULL, "tail", 0, 8, 64, "headtail", 1);
    Check("head", "file", "tail", 0, 8, 64, "headfiletail", 1);
    Check("head", "file", "tail", 0, 4, 64, "headfiletail", 1);
    Check("head", "file", "tail", 2, 8, 64, "headfitail", 1);
    Check("head", "longer file", "tail", 0, 8, 64, "headlonger filetail", 2);
    Check("head", "", "tail", 0, 8, 64, "headtail", 1);
    Check("", "file", "", 0, 8, 64, "file", 1);
    Check("", "", "", 0, 8, 64, "", 0);
    /* The socket takes less than it is given */
    Check("head", "file", "tail", 0, 8, 5, "headfiletail", 3);
    Check("head", "file", "tail", 0, 8, 4, "headfiletail", 3);

    CheckLarge(Most - 8, 0, 0, STATUS_PENDING, STATUS_PENDING, STATUS_SUCCESS, Most);
    CheckLarge(Most - 7, 0, 0, STATUS_INVALID_PARAMETER, STATUS_PENDING, STATUS_INVALID_PARAMETER, 0);
    CheckLarge(FourGiB + 100, 0, 0, STATUS_INVALID_PARAMETER, STATUS_PENDING, STATUS_INVALID_PARAMETER, 0);
    /* The rest of a large file, and a part of it */
    CheckLarge(FourGiB + 100, FourGiB, 0, STATUS_PENDING, STATUS_PENDING, STATUS_SUCCESS, 108);
    CheckLarge(FourGiB + 100, 0, (ULONG)Most - 8, STATUS_PENDING, STATUS_PENDING, STATUS_SUCCESS, Most);
    CheckLarge(FourGiB + 100, 0, (ULONG)Most - 7, STATUS_INVALID_PARAMETER, STATUS_INVALID_PARAMETER, STATUS_INVALID_PARAMETER, 0);
    return HOST_CHECK_DONE();
}
