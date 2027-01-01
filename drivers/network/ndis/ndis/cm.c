/*
 * PROJECT:     LiberNT NDIS library
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Address families and calls of call managers
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "ndissys.h"
#include "condis.h"

/*
 * @implemented
 */
NDIS_STATUS
EXPORT
NdisCmRegisterAddressFamily(
    IN  NDIS_HANDLE                         NdisBindingHandle,
    IN  PCO_ADDRESS_FAMILY                  AddressFamily,
    IN  PNDIS_CALL_MANAGER_CHARACTERISTICS  CmCharacteristics,
    IN  UINT                                SizeOfCmCharacteristics)
{
    PADAPTER_BINDING Binding = GET_ADAPTER_BINDING(NdisBindingHandle);
    NDIS_STATUS Status;

    if (Binding->Adapter->IsNdis6)
        return NDIS_STATUS_NOT_SUPPORTED;
    if (Binding->ProtocolBinding->Chars.MajorNdisVersion != 5)
        return NDIS_STATUS_FAILURE;
    if (!NdisReferenceAdapterBinding(Binding))
        return NDIS_STATUS_FAILURE;

    Status = NdisCoRegisterFamily(Binding->Adapter, Binding, AddressFamily, CmCharacteristics, SizeOfCmCharacteristics);
    NdisDereferenceAdapterBinding(Binding);

    return Status;
}

/*
 * @implemented
 */
NDIS_STATUS
EXPORT
NdisMCmRegisterAddressFamily(
    IN  NDIS_HANDLE                         MiniportAdapterHandle,
    IN  PCO_ADDRESS_FAMILY                  AddressFamily,
    IN  PNDIS_CALL_MANAGER_CHARACTERISTICS  CmCharacteristics,
    IN  UINT                                SizeOfCmCharacteristics)
{
    PLOGICAL_ADAPTER Adapter = GET_LOGICAL_ADAPTER(MiniportAdapterHandle);

    if (Adapter->IsNdis6)
        return NDIS_STATUS_NOT_SUPPORTED;

    return NdisCoRegisterFamily(Adapter, NULL, AddressFamily, CmCharacteristics, SizeOfCmCharacteristics);
}

/*
 * @implemented
 */
VOID
EXPORT
NdisCmOpenAddressFamilyComplete(
    IN  NDIS_STATUS Status,
    IN  NDIS_HANDLE NdisAfHandle,
    IN  NDIS_HANDLE CallMgrAfContext)
{
    PNDIS_CO_AF Af = NdisCoAfFromHandle(NdisAfHandle);

    ASSERT(Af != NULL && Status != NDIS_STATUS_PENDING);

    Af->CallMgrContext = CallMgrAfContext;
    if (Status == NDIS_STATUS_SUCCESS)
    {
        Af->Chars.ClOpenAfCompleteHandler(Status, Af->ClientContext, Af);
    }
    else
    {
        Af->Chars.ClOpenAfCompleteHandler(Status, Af->ClientContext, NULL);
        NdisCoDereferenceObject(&Af->Object);
    }
}

/*
 * @implemented
 */
VOID
EXPORT
NdisCmCloseAddressFamilyComplete(
    IN  NDIS_STATUS Status,
    IN  NDIS_HANDLE NdisAfHandle)
{
    PNDIS_CO_AF Af = NdisCoAfFromHandle(NdisAfHandle);

    ASSERT(Af != NULL && Status != NDIS_STATUS_PENDING);

    Af->Chars.ClCloseAfCompleteHandler(Status, Af->ClientContext);
    if (Status == NDIS_STATUS_SUCCESS)
        NdisCoDereferenceObject(&Af->Object);
}

/*
 * @implemented
 */
VOID
EXPORT
NdisCmRegisterSapComplete(
    IN  NDIS_STATUS Status,
    IN  NDIS_HANDLE NdisSapHandle,
    IN  NDIS_HANDLE CallMgrSapContext)
{
    PNDIS_CO_SAP Sap = NdisCoSapFromHandle(NdisSapHandle);
    PNDIS_CO_AF Af;

    ASSERT(Sap != NULL && Status != NDIS_STATUS_PENDING);

    Af = Sap->Af;
    Sap->CallMgrContext = CallMgrSapContext;
    if (Status == NDIS_STATUS_SUCCESS)
    {
        Af->Chars.ClRegisterSapCompleteHandler(Status, Sap->ClientContext, Sap->Sap, Sap);
    }
    else
    {
        Af->Chars.ClRegisterSapCompleteHandler(Status, Sap->ClientContext, Sap->Sap, NULL);
        NdisCoDereferenceObject(&Sap->Object);
    }
}

/*
 * @implemented
 */
VOID
EXPORT
NdisCmDeregisterSapComplete(
    IN  NDIS_STATUS Status,
    IN  NDIS_HANDLE NdisSapHandle)
{
    PNDIS_CO_SAP Sap = NdisCoSapFromHandle(NdisSapHandle);

    ASSERT(Sap != NULL && Status != NDIS_STATUS_PENDING);

    Sap->Af->Chars.ClDeregisterSapCompleteHandler(Status, Sap->ClientContext);
    if (Status == NDIS_STATUS_SUCCESS)
        NdisCoDereferenceObject(&Sap->Object);
}

/*
 * @implemented
 */
VOID
EXPORT
NdisCmMakeCallComplete(
    IN  NDIS_STATUS         Status,
    IN  NDIS_HANDLE         NdisVcHandle,
    IN  NDIS_HANDLE         NdisPartyHandle     OPTIONAL,
    IN  NDIS_HANDLE         CallMgrPartyContext OPTIONAL,
    IN  PCO_CALL_PARAMETERS CallParameters)
{
    PNDIS_CO_VC Vc = NdisCoVcFromHandle(NdisVcHandle);
    PNDIS_CO_PARTY Party = NdisCoPartyFromHandle(NdisPartyHandle);

    ASSERT(Vc != NULL && Vc->Af != NULL && Status != NDIS_STATUS_PENDING);

    if (Party)
        Party->CallMgrContext = CallMgrPartyContext;

    if (Status == NDIS_STATUS_SUCCESS)
    {
        Vc->Af->Chars.ClMakeCallCompleteHandler(Status, Vc->ClientContext, Party, CallParameters);
    }
    else
    {
        Vc->Af->Chars.ClMakeCallCompleteHandler(Status, Vc->ClientContext, NULL, CallParameters);
        if (Party)
            NdisCoDereferenceObject(&Party->Object);
    }
}

/*
 * @implemented
 */
VOID
EXPORT
NdisCmCloseCallComplete(
    IN  NDIS_STATUS Status,
    IN  NDIS_HANDLE NdisVcHandle,
    IN  NDIS_HANDLE NdisPartyHandle OPTIONAL)
{
    PNDIS_CO_VC Vc = NdisCoVcFromHandle(NdisVcHandle);
    PNDIS_CO_PARTY Party = NdisCoPartyFromHandle(NdisPartyHandle);

    ASSERT(Vc != NULL && Vc->Af != NULL && Status != NDIS_STATUS_PENDING);

    Vc->Af->Chars.ClCloseCallCompleteHandler(Status, Vc->ClientContext, Party ? Party->ClientContext : NULL);
    if (Party && Status == NDIS_STATUS_SUCCESS)
        NdisCoDereferenceObject(&Party->Object);
}

/*
 * @implemented
 */
VOID
EXPORT
NdisCmAddPartyComplete(
    IN  NDIS_STATUS         Status,
    IN  NDIS_HANDLE         NdisPartyHandle,
    IN  NDIS_HANDLE         CallMgrPartyContext OPTIONAL,
    IN  PCO_CALL_PARAMETERS CallParameters)
{
    PNDIS_CO_PARTY Party = NdisCoPartyFromHandle(NdisPartyHandle);
    CL_ADD_PARTY_COMPLETE_HANDLER Handler;

    ASSERT(Party != NULL && Status != NDIS_STATUS_PENDING);

    Handler = Party->Vc->Af->Chars.ClAddPartyCompleteHandler;
    Party->CallMgrContext = CallMgrPartyContext;
    if (Status == NDIS_STATUS_SUCCESS)
    {
        Handler(Status, Party->ClientContext, Party, CallParameters);
    }
    else
    {
        Handler(Status, Party->ClientContext, NULL, CallParameters);
        NdisCoDereferenceObject(&Party->Object);
    }
}

/*
 * @implemented
 */
VOID
EXPORT
NdisCmDropPartyComplete(
    IN  NDIS_STATUS Status,
    IN  NDIS_HANDLE NdisPartyHandle)
{
    PNDIS_CO_PARTY Party = NdisCoPartyFromHandle(NdisPartyHandle);

    ASSERT(Party != NULL && Status != NDIS_STATUS_PENDING);

    Party->Vc->Af->Chars.ClDropPartyCompleteHandler(Status, Party->ClientContext);
    if (Status == NDIS_STATUS_SUCCESS)
        NdisCoDereferenceObject(&Party->Object);
}

/*
 * @implemented
 */
VOID
EXPORT
NdisCmModifyCallQoSComplete(
    IN  NDIS_STATUS         Status,
    IN  NDIS_HANDLE         NdisVcHandle,
    IN  PCO_CALL_PARAMETERS CallParameters)
{
    PNDIS_CO_VC Vc = NdisCoVcFromHandle(NdisVcHandle);

    ASSERT(Vc != NULL && Vc->Af != NULL && Status != NDIS_STATUS_PENDING);

    Vc->Af->Chars.ClModifyCallQoSCompleteHandler(Status, Vc->ClientContext, CallParameters);
}

/*
 * @implemented
 */
NDIS_STATUS
EXPORT
NdisCmDispatchIncomingCall(
    IN  NDIS_HANDLE         NdisSapHandle,
    IN  NDIS_HANDLE         NdisVcHandle,
    IN  PCO_CALL_PARAMETERS CallParameters)
{
    PNDIS_CO_SAP Sap = NdisCoSapFromHandle(NdisSapHandle);
    PNDIS_CO_VC Vc = NdisCoVcFromHandle(NdisVcHandle);

    if (!Sap || !Vc || Vc->Af != Sap->Af)
        return NDIS_STATUS_FAILURE;
    if (!Sap->Af->Chars.ClIncomingCallHandler)
        return NDIS_STATUS_NOT_SUPPORTED;

    return Sap->Af->Chars.ClIncomingCallHandler(Sap->ClientContext, Vc->ClientContext, CallParameters);
}

/*
 * @implemented
 */
VOID
EXPORT
NdisCmDispatchCallConnected(
    IN  NDIS_HANDLE NdisVcHandle)
{
    PNDIS_CO_VC Vc = NdisCoVcFromHandle(NdisVcHandle);

    ASSERT(Vc != NULL && Vc->Af != NULL);

    if (Vc->Af->Chars.ClCallConnectedHandler)
        Vc->Af->Chars.ClCallConnectedHandler(Vc->ClientContext);
}

/*
 * @implemented
 */
VOID
EXPORT
NdisCmDispatchIncomingCallQoSChange(
    IN  NDIS_HANDLE         NdisVcHandle,
    IN  PCO_CALL_PARAMETERS CallParameters)
{
    PNDIS_CO_VC Vc = NdisCoVcFromHandle(NdisVcHandle);

    ASSERT(Vc != NULL && Vc->Af != NULL);

    if (Vc->Af->Chars.ClIncomingCallQoSChangeHandler)
        Vc->Af->Chars.ClIncomingCallQoSChangeHandler(Vc->ClientContext, CallParameters);
}

/*
 * @implemented
 */
VOID
EXPORT
NdisCmDispatchIncomingCloseCall(
    IN  NDIS_STATUS CloseStatus,
    IN  NDIS_HANDLE NdisVcHandle,
    IN  PVOID       Buffer  OPTIONAL,
    IN  UINT        Size)
{
    PNDIS_CO_VC Vc = NdisCoVcFromHandle(NdisVcHandle);

    ASSERT(Vc != NULL && Vc->Af != NULL);

    if (Vc->Af->Chars.ClIncomingCloseCallHandler)
        Vc->Af->Chars.ClIncomingCloseCallHandler(CloseStatus, Vc->ClientContext, Buffer, Size);
}

/*
 * @implemented
 */
VOID
EXPORT
NdisCmDispatchIncomingDropParty(
    IN  NDIS_STATUS DropStatus,
    IN  NDIS_HANDLE NdisPartyHandle,
    IN  PVOID       Buffer  OPTIONAL,
    IN  UINT        Size)
{
    PNDIS_CO_PARTY Party = NdisCoPartyFromHandle(NdisPartyHandle);

    ASSERT(Party != NULL);

    if (Party->Vc->Af->Chars.ClIncomingDropPartyHandler)
        Party->Vc->Af->Chars.ClIncomingDropPartyHandler(DropStatus, Party->ClientContext, Buffer, Size);
}

/*
 * @implemented
 */
NDIS_STATUS
EXPORT
NdisCmActivateVc(
    IN      NDIS_HANDLE         NdisVcHandle,
    IN OUT  PCO_CALL_PARAMETERS CallParameters)
{
    PNDIS_CO_VC Vc = NdisCoVcFromHandle(NdisVcHandle);
    NDIS_STATUS Status;

    if (!Vc || (Vc->Af && !Vc->Af->Family->Binding))
        return NDIS_STATUS_FAILURE;

    Status = NdisCoBeginActivate(Vc);
    if (Status != NDIS_STATUS_SUCCESS)
        return Status;

    Status = Vc->Adapter->NdisMiniportBlock.DriverHandle->MiniportCharacteristics.CoActivateVcHandler(Vc->MiniportContext, CallParameters);
    if (Status != NDIS_STATUS_PENDING)
        NdisCoEndActivate(Vc, Status);

    return Status;
}

/*
 * @implemented
 */
NDIS_STATUS
EXPORT
NdisCmDeactivateVc(
    IN  NDIS_HANDLE NdisVcHandle)
{
    PNDIS_CO_VC Vc = NdisCoVcFromHandle(NdisVcHandle);
    NDIS_STATUS Status;

    if (!Vc || (Vc->Af && !Vc->Af->Family->Binding))
        return NDIS_STATUS_FAILURE;

    Status = NdisCoBeginDeactivate(Vc);
    if (Status != NDIS_STATUS_SUCCESS)
        return Status;

    Status = Vc->Adapter->NdisMiniportBlock.DriverHandle->MiniportCharacteristics.CoDeactivateVcHandler(Vc->MiniportContext);
    if (Status != NDIS_STATUS_PENDING)
        NdisCoEndDeactivate(Vc, Status);

    return Status;
}

/*
 * @implemented
 */
NDIS_STATUS
EXPORT
NdisMCmActivateVc(
    IN  NDIS_HANDLE         NdisVcHandle,
    IN  PCO_CALL_PARAMETERS CallParameters)
{
    PNDIS_CO_VC Vc = NdisCoVcFromHandle(NdisVcHandle);
    NDIS_STATUS Status;

    UNREFERENCED_PARAMETER(CallParameters);

    if (!Vc || !Vc->Af || Vc->Af->Family->Binding)
        return NDIS_STATUS_FAILURE;

    Status = NdisCoBeginActivate(Vc);
    if (Status == NDIS_STATUS_SUCCESS)
        NdisCoEndActivate(Vc, Status);

    return Status;
}

/*
 * @implemented
 */
NDIS_STATUS
EXPORT
NdisMCmDeactivateVc(
    IN  NDIS_HANDLE NdisVcHandle)
{
    PNDIS_CO_VC Vc = NdisCoVcFromHandle(NdisVcHandle);
    NDIS_STATUS Status;

    if (!Vc || !Vc->Af || Vc->Af->Family->Binding)
        return NDIS_STATUS_FAILURE;

    Status = NdisCoBeginDeactivate(Vc);
    if (Status == NDIS_STATUS_SUCCESS)
        NdisCoEndDeactivate(Vc, Status);

    return Status;
}

/*
 * @implemented
 */
NDIS_STATUS
EXPORT
NdisMCmCreateVc(
    IN  NDIS_HANDLE     MiniportAdapterHandle,
    IN  NDIS_HANDLE     NdisAfHandle,
    IN  NDIS_HANDLE     MiniportVcContext,
    OUT PNDIS_HANDLE    NdisVcHandle)
{
    PNDIS_CO_AF Af = NdisCoAfFromHandle(NdisAfHandle);

    *NdisVcHandle = NULL;

    if (!Af || Af->Family->Binding || Af->Family->Adapter != GET_LOGICAL_ADAPTER(MiniportAdapterHandle))
        return NDIS_STATUS_FAILURE;

    return NdisCoCreateSharedCircuit(Af, NdisCoVcCreatedByMiniport, MiniportVcContext, NdisVcHandle);
}

/*
 * @implemented
 */
NDIS_STATUS
EXPORT
NdisMCmDeleteVc(
    IN  NDIS_HANDLE NdisVcHandle)
{
    return NdisCoDeleteCircuit(NdisVcHandle, TRUE);
}

/*
 * @implemented
 */
NDIS_STATUS
EXPORT
NdisMCmRequest(
    IN      NDIS_HANDLE     NdisAfHandle,
    IN      NDIS_HANDLE     NdisVcHandle    OPTIONAL,
    IN      NDIS_HANDLE     NdisPartyHandle OPTIONAL,
    IN OUT  PNDIS_REQUEST   NdisRequest)
{
    return NdisCoForwardRequest(TRUE, NdisAfHandle, NdisVcHandle, NdisPartyHandle, NdisRequest);
}
