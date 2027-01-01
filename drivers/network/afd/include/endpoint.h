/*
 * PROJECT:     LiberNT Ancillary Function Driver
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     A socket from its creation to its end. The socket is locked wherever it is passed, unless noted otherwise
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

static inline VOID
AfdFreeIfSet(PVOID Block, ULONG Tag)
{
    if (Block)
        ExFreePoolWithTag(Block, Tag);
}

/* For the completion routines of the driver, with the socket locked */
static inline VOID
AfdTakeAnswer(PAFD_TRANSPORT_REQUEST Request, PIRP Irp)
{
    ASSERT(Request->Irp == Irp);
    Request->Irp = NULL;
}

/* endpoint.c */
VOID AfdCloseTransportFile(PAFD_TRANSPORT_FILE File);
VOID AfdCloseConnection(PAFD_TRANSPORT_FILE Connection);
VOID AfdTransportAnswered(PAFD_FCB FCB);

/* bind.c */
NTSTATUS AfdBindToAny(PAFD_FCB FCB, USHORT AddressType);

/* connect.c */
NTSTATUS AfdSetPeer(PAFD_FCB FCB, PTRANSPORT_ADDRESS Address);
VOID AfdForgetPeer(PAFD_FCB FCB);
NTSTATUS AfdOpenConnection(PAFD_FCB FCB);
NTSTATUS AfdStartStream(PAFD_FCB FCB);
BOOLEAN AfdStopConnecting(PAFD_FCB FCB);

/* connectdata.c */
VOID AfdOfferBytes(PAFD_FCB FCB, BOOLEAN AtEnd);
VOID AfdTakeBytes(PAFD_FCB FCB, BOOLEAN AtEnd);
VOID AfdFreeBytes(PAFD_FCB FCB);

/* disconnect.c */
KDEFERRED_ROUTINE AfdDrainTimeout;
VOID AfdSendsDone(PAFD_FCB FCB);
VOID AfdAbortConnection(PAFD_FCB FCB, BOOLEAN TellPeer);
VOID AfdResetPeer(PAFD_FCB FCB);
VOID AfdCloseStream(PAFD_FCB FCB);
VOID AfdDropDeadline(PAFD_FCB FCB);

/* addresslist.c: these lock the socket themselves */
VOID AfdStartAddressList(VOID);
VOID AfdStopAddressList(VOID);
VOID AfdForgetAddressList(PAFD_FCB FCB);

/* poll.c, events.c */
VOID AfdAnswerPolls(PAFD_FCB FCB);
VOID AfdReportEvents(PAFD_FCB FCB);

/* rawaccess.c: none of these needs the lock of a socket */
NTSTATUS AfdCreateRawSecurity(VOID);
BOOLEAN AfdCallerMayUseRaw(PIRP Irp, PIO_STACK_LOCATION IrpSp);
BOOLEAN AfdAsksForRaw(PAFD_CREATE_PACKET Packet);
BOOLEAN AfdIsRawTransport(PFILE_OBJECT FileObject);

/* A helper only sends control requests through its handle and waits for them. Setting an option needs the write access */
#define AFD_TRANSPORT_USER_ACCESS (FILE_WRITE_DATA | SYNCHRONIZE)

/* transport.c */
NTSTATUS AfdCheckTransportName(PCUNICODE_STRING Name);
BOOLEAN AfdIsTransportFile(PFILE_OBJECT FileObject);

/* info.c */
NTSTATUS AfdApplyQosMarking(PAFD_FCB FCB);

/* owedsends.c */
BOOLEAN AfdKeepWaitingSends(PAFD_FCB FCB);
