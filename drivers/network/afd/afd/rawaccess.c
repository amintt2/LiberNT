/*
 * PROJECT:     LiberNT Ancillary Function Driver
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Keep raw sockets for administrators and the system
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "afd.h"
#include "endpoint.h"

static const UNICODE_STRING AfdRawDevice = RTL_CONSTANT_STRING(L"\\Device\\RawIp");

static SECURITY_DESCRIPTOR AfdRawSecurity;
static ULONG AfdRawAcl[32];

NTSTATUS
AfdCreateRawSecurity(VOID)
{
    PACL Acl = (PACL)AfdRawAcl;
    NTSTATUS Status;

    Status = RtlCreateAcl(Acl, sizeof(AfdRawAcl), ACL_REVISION);
    if (NT_SUCCESS(Status))
        Status = RtlAddAccessAllowedAce(Acl, ACL_REVISION, FILE_ALL_ACCESS, SeExports->SeLocalSystemSid);
    if (NT_SUCCESS(Status))
        Status = RtlAddAccessAllowedAce(Acl, ACL_REVISION, FILE_ALL_ACCESS, SeExports->SeAliasAdminsSid);
    if (NT_SUCCESS(Status))
        Status = RtlCreateSecurityDescriptor(&AfdRawSecurity, SECURITY_DESCRIPTOR_REVISION);
    if (NT_SUCCESS(Status))
        Status = RtlSetDaclSecurityDescriptor(&AfdRawSecurity, TRUE, Acl, FALSE);
    if (NT_SUCCESS(Status))
        Status = RtlSetOwnerSecurityDescriptor(&AfdRawSecurity, SeExports->SeAliasAdminsSid, FALSE);
    if (NT_SUCCESS(Status))
        Status = RtlSetGroupSecurityDescriptor(&AfdRawSecurity, SeExports->SeLocalSystemSid, FALSE);
    return Status;
}

BOOLEAN
AfdCallerMayUseRaw(PIRP Irp, PIO_STACK_LOCATION IrpSp)
{
    ACCESS_MASK Granted;
    NTSTATUS Status;

    if (Irp->RequestorMode == KernelMode)
        return TRUE;

    return SeAccessCheck(&AfdRawSecurity, &IrpSp->Parameters.Create.SecurityContext->AccessState->SubjectSecurityContext, FALSE,
                         FILE_WRITE_DATA, 0, NULL, IoGetFileObjectGenericMapping(), UserMode, &Granted, &Status);
}

BOOLEAN
AfdAsksForRaw(PAFD_CREATE_PACKET Packet)
{
    UNICODE_STRING Name;

    Name.Buffer = Packet->TransportName;
    Name.Length = Name.MaximumLength = (USHORT)Packet->SizeOfTransportName;
    return (Packet->EndpointFlags & AFD_ENDPOINT_RAW) || RtlPrefixUnicodeString(&AfdRawDevice, &Name, TRUE);
}

/* A link can lead to the raw device under any name, so the opened address file is asked too */
BOOLEAN
AfdIsRawTransport(PFILE_OBJECT FileObject)
{
    union
    {
        OBJECT_NAME_INFORMATION Info;
        UCHAR Buffer[sizeof(OBJECT_NAME_INFORMATION) + 64 * sizeof(WCHAR)];
    } Name;
    ULONG Length;
    NTSTATUS Status;

    Status = ObQueryNameString(FileObject->DeviceObject, &Name.Info, sizeof(Name), &Length);
    if (Status == STATUS_INFO_LENGTH_MISMATCH || Status == STATUS_BUFFER_OVERFLOW)
        return FALSE;

    return !NT_SUCCESS(Status) || RtlEqualUnicodeString(&Name.Info.Name, &AfdRawDevice, TRUE);
}
