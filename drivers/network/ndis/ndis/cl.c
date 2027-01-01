/*
 * PROJECT:     LiberNT NDIS library
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Address families and calls of connection-oriented clients
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "ndissys.h"
#include "condis.h"

/*
 * @implemented
 */
NDIS_STATUS
EXPORT
NdisClOpenAddressFamily(
    IN  NDIS_HANDLE                     NdisBindingHandle,
    IN  PCO_ADDRESS_FAMILY              AddressFamily,
    IN  NDIS_HANDLE                     ProtocolAfContext,
    IN  PNDIS_CLIENT_CHARACTERISTICS    ClCharacteristics,
    IN  UINT                            SizeOfClCharacteristics,
    OUT PNDIS_HANDLE                    NdisAfHandle)
{
    PADAPTER_BINDING Binding = GET_ADAPTER_BINDING(NdisBindingHandle);
    NDIS_HANDLE CallMgrBindingContext, CallMgrAfContext = NULL;
    PNDIS_CO_FAMILY Family;
    PNDIS_CO_AF Af;
    NDIS_STATUS Status;

    *NdisAfHandle = NULL;

    if (SizeOfClCharacteristics < sizeof(*ClCharacteristics))
        return NDIS_STATUS_BAD_CHARACTERISTICS;
    if (ClCharacteristics->MajorVersion != 5)
        return NDIS_STATUS_BAD_VERSION;
    if (Binding->Adapter->IsNdis6)
        return NDIS_STATUS_NOT_SUPPORTED;

    Family = NdisCoFindFamily(Binding->Adapter, AddressFamily);
    if (!Family)
        return NDIS_STATUS_FAILURE;

    Af = NdisCoAllocateObject(NDIS_CO_AF_SIGNATURE, sizeof(*Af));
    if (!Af)
    {
        NdisCoDereferenceFamily(Family);
        return NDIS_STATUS_RESOURCES;
    }
    Af->Family = Family;
    Af->ClientContext = ProtocolAfContext;
    Af->Chars = *ClCharacteristics;

    if (!NdisReferenceAdapterBinding(Binding))
    {
        NdisCoDereferenceObject(&Af->Object);
        return NDIS_STATUS_CLOSING;
    }
    Af->ClientBinding = Binding;

    if (!ExAcquireRundownProtection(&Family->Rundown))
    {
        NdisCoDereferenceObject(&Af->Object);
        return NDIS_STATUS_FAILURE;
    }

    if (Family->Binding)
        CallMgrBindingContext = Family->Binding->NdisOpenBlock.ProtocolBindingContext;
    else
        CallMgrBindingContext = Family->Adapter->NdisMiniportBlock.MiniportAdapterContext;

    NdisCoReferenceObject(&Af->Object);
    Status = Family->Chars.CmOpenAfHandler(CallMgrBindingContext, AddressFamily, Af, &CallMgrAfContext);
    ExReleaseRundownProtection(&Family->Rundown);

    if (Status == NDIS_STATUS_SUCCESS)
    {
        Af->CallMgrContext = CallMgrAfContext;
        *NdisAfHandle = Af;
    }
    else if (Status != NDIS_STATUS_PENDING)
    {
        NdisCoDereferenceObject(&Af->Object);
    }
    NdisCoDereferenceObject(&Af->Object);

    return Status;
}

/*
 * @implemented
 */
NDIS_STATUS
EXPORT
NdisClCloseAddressFamily(
    IN  NDIS_HANDLE NdisAfHandle)
{
    PNDIS_CO_AF Af = NdisCoAfFromHandle(NdisAfHandle);
    PNDIS_CO_FAMILY Family;
    NDIS_STATUS Status = NDIS_STATUS_SUCCESS;

    if (!Af)
        return NDIS_STATUS_FAILURE;

    NdisCoReferenceObject(&Af->Object);
    Family = Af->Family;
    if (ExAcquireRundownProtection(&Family->Rundown))
    {
        Status = Family->Chars.CmCloseAfHandler(Af->CallMgrContext);
        ExReleaseRundownProtection(&Family->Rundown);
    }

    if (Status == NDIS_STATUS_SUCCESS)
        NdisCoDereferenceObject(&Af->Object);
    NdisCoDereferenceObject(&Af->Object);

    return Status;
}

/*
 * @implemented
 */
NDIS_STATUS
EXPORT
NdisClRegisterSap(
    IN  NDIS_HANDLE     NdisAfHandle,
    IN  NDIS_HANDLE     ProtocolSapContext,
    IN  PCO_SAP         Sap,
    OUT PNDIS_HANDLE    NdisSapHandle)
{
    PNDIS_CO_AF Af = NdisCoAfFromHandle(NdisAfHandle);
    NDIS_HANDLE CallMgrSapContext = NULL;
    PNDIS_CO_SAP SapObject;
    NDIS_STATUS Status;

    *NdisSapHandle = NULL;

    if (!Af)
        return NDIS_STATUS_FAILURE;

    SapObject = NdisCoAllocateObject(NDIS_CO_SAP_SIGNATURE, sizeof(*SapObject));
    if (!SapObject)
        return NDIS_STATUS_RESOURCES;

    NdisCoReferenceObject(&Af->Object);
    SapObject->Af = Af;
    SapObject->Sap = Sap;
    SapObject->ClientContext = ProtocolSapContext;

    if (!ExAcquireRundownProtection(&Af->Family->Rundown))
    {
        NdisCoDereferenceObject(&SapObject->Object);
        return NDIS_STATUS_CLOSING;
    }

    NdisCoReferenceObject(&SapObject->Object);
    Status = Af->Family->Chars.CmRegisterSapHandler(Af->CallMgrContext, Sap, SapObject, &CallMgrSapContext);
    ExReleaseRundownProtection(&Af->Family->Rundown);

    if (Status == NDIS_STATUS_SUCCESS)
    {
        SapObject->CallMgrContext = CallMgrSapContext;
        *NdisSapHandle = SapObject;
    }
    else if (Status != NDIS_STATUS_PENDING)
    {
        NdisCoDereferenceObject(&SapObject->Object);
    }
    NdisCoDereferenceObject(&SapObject->Object);

    return Status;
}

/*
 * @implemented
 */
NDIS_STATUS
EXPORT
NdisClDeregisterSap(
    IN  NDIS_HANDLE NdisSapHandle)
{
    PNDIS_CO_SAP Sap = NdisCoSapFromHandle(NdisSapHandle);
    PNDIS_CO_FAMILY Family;
    NDIS_STATUS Status = NDIS_STATUS_SUCCESS;

    if (!Sap)
        return NDIS_STATUS_FAILURE;

    NdisCoReferenceObject(&Sap->Object);
    Family = Sap->Af->Family;
    if (ExAcquireRundownProtection(&Family->Rundown))
    {
        Status = Family->Chars.CmDeregisterSapHandler(Sap->CallMgrContext);
        ExReleaseRundownProtection(&Family->Rundown);
    }

    if (Status == NDIS_STATUS_SUCCESS)
        NdisCoDereferenceObject(&Sap->Object);
    NdisCoDereferenceObject(&Sap->Object);

    return Status;
}

static
PNDIS_CO_PARTY
NdisClCreateParty(
    _In_ PNDIS_CO_VC Vc,
    _In_ NDIS_HANDLE ProtocolPartyContext)
{
    PNDIS_CO_PARTY Party = NdisCoAllocateObject(NDIS_CO_PARTY_SIGNATURE, sizeof(*Party));

    if (Party)
    {
        NdisCoReferenceObject(&Vc->Object);
        Party->Vc = Vc;
        Party->ClientContext = ProtocolPartyContext;
    }
    return Party;
}

/*
 * @implemented
 */
NDIS_STATUS
EXPORT
NdisClMakeCall(
    IN      NDIS_HANDLE         NdisVcHandle,
    IN OUT  PCO_CALL_PARAMETERS CallParameters,
    IN      NDIS_HANDLE         ProtocolPartyContext    OPTIONAL,
    OUT     PNDIS_HANDLE        NdisPartyHandle         OPTIONAL)
{
    PNDIS_CO_VC Vc = NdisCoVcFromHandle(NdisVcHandle);
    NDIS_HANDLE CallMgrPartyContext = NULL;
    PNDIS_CO_PARTY Party = NULL;
    PNDIS_CO_FAMILY Family;
    NDIS_STATUS Status;

    if (NdisPartyHandle)
        *NdisPartyHandle = NULL;

    if (!Vc || !Vc->Af)
        return NDIS_STATUS_FAILURE;

    if (ProtocolPartyContext && NdisPartyHandle)
    {
        Party = NdisClCreateParty(Vc, ProtocolPartyContext);
        if (!Party)
            return NDIS_STATUS_RESOURCES;
    }

    Family = Vc->Af->Family;
    if (!ExAcquireRundownProtection(&Family->Rundown))
    {
        if (Party)
            NdisCoDereferenceObject(&Party->Object);
        return NDIS_STATUS_CLOSING;
    }

    if (Party)
        NdisCoReferenceObject(&Party->Object);
    Status = Family->Chars.CmMakeCallHandler(Vc->CallMgrContext, CallParameters, Party, Party ? &CallMgrPartyContext : NULL);
    ExReleaseRundownProtection(&Family->Rundown);

    if (Party)
    {
        if (Status == NDIS_STATUS_SUCCESS)
        {
            Party->CallMgrContext = CallMgrPartyContext;
            *NdisPartyHandle = Party;
        }
        else if (Status != NDIS_STATUS_PENDING)
        {
            NdisCoDereferenceObject(&Party->Object);
        }
        NdisCoDereferenceObject(&Party->Object);
    }

    return Status;
}

/*
 * @implemented
 */
NDIS_STATUS
EXPORT
NdisClAddParty(
    IN      NDIS_HANDLE         NdisVcHandle,
    IN      NDIS_HANDLE         ProtocolPartyContext,
    IN OUT  PCO_CALL_PARAMETERS CallParameters,
    OUT     PNDIS_HANDLE        NdisPartyHandle)
{
    PNDIS_CO_VC Vc = NdisCoVcFromHandle(NdisVcHandle);
    NDIS_HANDLE CallMgrPartyContext = NULL;
    PNDIS_CO_FAMILY Family;
    PNDIS_CO_PARTY Party;
    NDIS_STATUS Status;

    *NdisPartyHandle = NULL;

    if (!Vc || !Vc->Af)
        return NDIS_STATUS_FAILURE;

    Family = Vc->Af->Family;
    if (!Family->Chars.CmAddPartyHandler)
        return NDIS_STATUS_NOT_SUPPORTED;

    Party = NdisClCreateParty(Vc, ProtocolPartyContext);
    if (!Party)
        return NDIS_STATUS_RESOURCES;

    if (!ExAcquireRundownProtection(&Family->Rundown))
    {
        NdisCoDereferenceObject(&Party->Object);
        return NDIS_STATUS_CLOSING;
    }

    NdisCoReferenceObject(&Party->Object);
    Status = Family->Chars.CmAddPartyHandler(Vc->CallMgrContext, CallParameters, Party, &CallMgrPartyContext);
    ExReleaseRundownProtection(&Family->Rundown);

    if (Status == NDIS_STATUS_SUCCESS)
    {
        Party->CallMgrContext = CallMgrPartyContext;
        *NdisPartyHandle = Party;
    }
    else if (Status != NDIS_STATUS_PENDING)
    {
        NdisCoDereferenceObject(&Party->Object);
    }
    NdisCoDereferenceObject(&Party->Object);

    return Status;
}

/*
 * @implemented
 */
NDIS_STATUS
EXPORT
NdisClDropParty(
    IN  NDIS_HANDLE NdisPartyHandle,
    IN  PVOID       Buffer  OPTIONAL,
    IN  UINT        Size)
{
    PNDIS_CO_PARTY Party = NdisCoPartyFromHandle(NdisPartyHandle);
    PNDIS_CO_FAMILY Family;
    NDIS_STATUS Status = NDIS_STATUS_SUCCESS;

    if (!Party)
        return NDIS_STATUS_FAILURE;

    Family = Party->Vc->Af->Family;
    if (!Family->Chars.CmDropPartyHandler)
        return NDIS_STATUS_NOT_SUPPORTED;

    NdisCoReferenceObject(&Party->Object);
    if (ExAcquireRundownProtection(&Family->Rundown))
    {
        Status = Family->Chars.CmDropPartyHandler(Party->CallMgrContext, Buffer, Size);
        ExReleaseRundownProtection(&Family->Rundown);
    }

    if (Status == NDIS_STATUS_SUCCESS)
        NdisCoDereferenceObject(&Party->Object);
    NdisCoDereferenceObject(&Party->Object);

    return Status;
}

/*
 * @implemented
 */
NDIS_STATUS
EXPORT
NdisClCloseCall(
    IN  NDIS_HANDLE NdisVcHandle,
    IN  NDIS_HANDLE NdisPartyHandle OPTIONAL,
    IN  PVOID       Buffer          OPTIONAL,
    IN  UINT        Size)
{
    PNDIS_CO_VC Vc = NdisCoVcFromHandle(NdisVcHandle);
    PNDIS_CO_PARTY Party = NULL;
    PNDIS_CO_FAMILY Family;
    NDIS_STATUS Status = NDIS_STATUS_SUCCESS;

    if (!Vc || !Vc->Af)
        return NDIS_STATUS_FAILURE;

    if (NdisPartyHandle)
    {
        Party = NdisCoPartyFromHandle(NdisPartyHandle);
        if (!Party || Party->Vc != Vc)
            return NDIS_STATUS_FAILURE;
        NdisCoReferenceObject(&Party->Object);
    }

    Family = Vc->Af->Family;
    if (ExAcquireRundownProtection(&Family->Rundown))
    {
        Status = Family->Chars.CmCloseCallHandler(Vc->CallMgrContext, Party ? Party->CallMgrContext : NULL, Buffer, Size);
        ExReleaseRundownProtection(&Family->Rundown);
    }

    if (Party)
    {
        if (Status == NDIS_STATUS_SUCCESS)
            NdisCoDereferenceObject(&Party->Object);
        NdisCoDereferenceObject(&Party->Object);
    }

    return Status;
}

/*
 * @implemented
 */
NDIS_STATUS
EXPORT
NdisClModifyCallQoS(
    IN  NDIS_HANDLE         NdisVcHandle,
    IN  PCO_CALL_PARAMETERS CallParameters)
{
    PNDIS_CO_VC Vc = NdisCoVcFromHandle(NdisVcHandle);
    PNDIS_CO_FAMILY Family;
    NDIS_STATUS Status;

    if (!Vc || !Vc->Af)
        return NDIS_STATUS_FAILURE;

    Family = Vc->Af->Family;
    if (!Family->Chars.CmModifyCallQoSHandler)
        return NDIS_STATUS_NOT_SUPPORTED;
    if (!ExAcquireRundownProtection(&Family->Rundown))
        return NDIS_STATUS_CLOSING;

    Status = Family->Chars.CmModifyCallQoSHandler(Vc->CallMgrContext, CallParameters);
    ExReleaseRundownProtection(&Family->Rundown);

    return Status;
}

/*
 * @implemented
 */
VOID
EXPORT
NdisClIncomingCallComplete(
    IN  NDIS_STATUS         Status,
    IN  NDIS_HANDLE         NdisVcHandle,
    IN  PCO_CALL_PARAMETERS CallParameters)
{
    PNDIS_CO_VC Vc = NdisCoVcFromHandle(NdisVcHandle);
    PNDIS_CO_FAMILY Family;

    ASSERT(Vc != NULL && Vc->Af != NULL);

    Family = Vc->Af->Family;
    if (Family->Chars.CmIncomingCallCompleteHandler && ExAcquireRundownProtection(&Family->Rundown))
    {
        Family->Chars.CmIncomingCallCompleteHandler(Status, Vc->CallMgrContext, CallParameters);
        ExReleaseRundownProtection(&Family->Rundown);
    }
}
