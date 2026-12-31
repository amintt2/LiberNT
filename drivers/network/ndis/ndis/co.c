/*
 * PROJECT:     LiberNT NDIS library
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Virtual circuits, data and requests of connection-oriented drivers
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "ndissys.h"
#include "condis.h"

#include <ndistapi.h>

#define NDIS_CO_INLINE_BINDINGS 8
#define NDIS_CO_CALL_ID_DIGITS  16

typedef struct _NDIS_CO_BINDINGS
{
    ULONG Count;
    PADAPTER_BINDING *List;
    PADAPTER_BINDING Inline[NDIS_CO_INLINE_BINDINGS];
} NDIS_CO_BINDINGS, *PNDIS_CO_BINDINGS;

typedef struct _NDIS_CO_SEND_CONTEXT
{
    PNDIS_CO_VC Vc;
    PNDIS_PACKET Packet;
} NDIS_CO_SEND_CONTEXT, *PNDIS_CO_SEND_CONTEXT;

typedef enum _NDIS_CO_REQUESTER
{
    NdisCoRequesterNone,
    NdisCoRequesterBinding,
    NdisCoRequesterClient,
    NdisCoRequesterCallManager
} NDIS_CO_REQUESTER;

static KSPIN_LOCK NdisCoLock;
static LIST_ENTRY NdisCoFamilyList = { &NdisCoFamilyList, &NdisCoFamilyList };
static LIST_ENTRY NdisCoVcList = { &NdisCoVcList, &NdisCoVcList };
static ULONGLONG NdisCoSequence;

PVOID
NdisCoAllocateObject(
    _In_ ULONG Signature,
    _In_ SIZE_T Size)
{
    PNDIS_CO_OBJECT Object;

    ASSERT(Size >= sizeof(*Object));

    Object = ExAllocatePoolWithTag(NonPagedPool, Size, NDIS_CO_TAG);
    if (!Object)
        return NULL;

    RtlZeroMemory(Object, Size);
    Object->Signature = Signature;
    Object->References = 1;
    return Object;
}

PVOID
NdisCoValidateHandle(
    _In_opt_ NDIS_HANDLE Handle,
    _In_ ULONG Signature)
{
    PNDIS_CO_OBJECT Object = Handle;

    if (!Object || Object->Signature != Signature)
        return NULL;

    ASSERT(Object->References > 0);
    return Object;
}

VOID
NdisCoReferenceObject(
    _Inout_ PNDIS_CO_OBJECT Object)
{
    LONG References = InterlockedIncrement(&Object->References);

    ASSERT(References > 1);
    DBG_UNREFERENCED_LOCAL_VARIABLE(References);
}

VOID
NdisCoDereferenceFamily(
    _Inout_ PNDIS_CO_FAMILY Family)
{
    LONG References = InterlockedDecrement(&Family->References);

    ASSERT(References >= 0);
    if (References == 0)
        ExFreePoolWithTag(Family, NDIS_CO_TAG);
}

static
VOID
NdisCoDestroyVc(
    _In_ PNDIS_CO_VC Vc)
{
    KIRQL OldIrql;

    ASSERT(!Vc->Active);

    KeAcquireSpinLock(&NdisCoLock, &OldIrql);
    RemoveEntryList(&Vc->ListEntry);
    KeReleaseSpinLock(&NdisCoLock, OldIrql);

    if (Vc->InstanceName.Buffer)
        ExFreePoolWithTag(Vc->InstanceName.Buffer, NDIS_CO_TAG);

    if (Vc->Af)
        NdisCoDereferenceObject(&Vc->Af->Object);
    else
        NdisDereferenceAdapterBinding(Vc->OwnerBinding);
}

VOID
NdisCoDereferenceObject(
    _Inout_ PNDIS_CO_OBJECT Object)
{
    LONG References = InterlockedDecrement(&Object->References);
    ULONG Signature = Object->Signature;
    PADAPTER_BINDING Binding = NULL;

    ASSERT(References >= 0);
    if (References != 0)
        return;

    Object->Signature = 0;
    switch (Signature)
    {
        case NDIS_CO_AF_SIGNATURE:
            NdisCoDereferenceFamily(((PNDIS_CO_AF)Object)->Family);
            Binding = ((PNDIS_CO_AF)Object)->ClientBinding;
            break;

        case NDIS_CO_SAP_SIGNATURE:
            NdisCoDereferenceObject(&((PNDIS_CO_SAP)Object)->Af->Object);
            break;

        case NDIS_CO_VC_SIGNATURE:
            NdisCoDestroyVc((PNDIS_CO_VC)Object);
            break;

        case NDIS_CO_PARTY_SIGNATURE:
            NdisCoDereferenceObject(&((PNDIS_CO_PARTY)Object)->Vc->Object);
            break;

        default:
            ASSERT(FALSE);
            break;
    }

    ExFreePoolWithTag(Object, NDIS_CO_TAG);
    if (Binding)
        NdisDereferenceAdapterBinding(Binding);
}

BOOLEAN
NdisCoIsAdapter(
    _In_ PLOGICAL_ADAPTER Adapter)
{
    PNDIS_M_DRIVER_BLOCK Driver = Adapter->NdisMiniportBlock.DriverHandle;

    return !Adapter->IsNdis6 &&
           Driver->MiniportCharacteristics.MajorNdisVersion == 5 &&
           Driver->MiniportCharacteristics.CoSendPacketsHandler != NULL;
}

static
BOOLEAN
NdisCoIsManagedAdapter(
    _In_ PLOGICAL_ADAPTER Adapter)
{
    PNDIS_M_DRIVER_BLOCK Driver = Adapter->NdisMiniportBlock.DriverHandle;

    return NdisCoIsAdapter(Adapter) &&
           Driver->MiniportCharacteristics.CoCreateVcHandler != NULL &&
           Driver->MiniportCharacteristics.CoDeleteVcHandler != NULL &&
           Driver->MiniportCharacteristics.CoActivateVcHandler != NULL &&
           Driver->MiniportCharacteristics.CoDeactivateVcHandler != NULL;
}

static
VOID
NdisCoReferenceBindings(
    _In_ PLOGICAL_ADAPTER Adapter,
    _Out_ PNDIS_CO_BINDINGS Bindings)
{
    ULONG Capacity = NDIS_CO_INLINE_BINDINGS, Needed;
    PADAPTER_BINDING Binding;
    PLIST_ENTRY Entry;
    KIRQL OldIrql;

    Bindings->Count = 0;
    Bindings->List = Bindings->Inline;

    for (;;)
    {
        Needed = 0;
        KeAcquireSpinLock(&Adapter->NdisMiniportBlock.Lock, &OldIrql);
        for (Entry = Adapter->ProtocolListHead.Flink; Entry != &Adapter->ProtocolListHead; Entry = Entry->Flink)
            Needed++;
        if (Needed <= Capacity)
        {
            for (Entry = Adapter->ProtocolListHead.Flink; Entry != &Adapter->ProtocolListHead; Entry = Entry->Flink)
            {
                Binding = CONTAINING_RECORD(Entry, ADAPTER_BINDING, AdapterListEntry);
                if (NdisReferenceAdapterBinding(Binding))
                    Bindings->List[Bindings->Count++] = Binding;
            }
        }
        KeReleaseSpinLock(&Adapter->NdisMiniportBlock.Lock, OldIrql);

        if (Needed <= Capacity)
            return;

        if (Bindings->List != Bindings->Inline)
            ExFreePoolWithTag(Bindings->List, NDIS_CO_TAG);
        Capacity = Needed;
        Bindings->List = ExAllocatePoolWithTag(NonPagedPool, Capacity * sizeof(*Bindings->List), NDIS_CO_TAG);
        if (!Bindings->List)
        {
            Bindings->List = Bindings->Inline;
            return;
        }
    }
}

static
VOID
NdisCoDereferenceBindings(
    _In_ PNDIS_CO_BINDINGS Bindings)
{
    ULONG i;

    for (i = 0; i < Bindings->Count; i++)
        NdisDereferenceAdapterBinding(Bindings->List[i]);
    if (Bindings->List != Bindings->Inline)
        ExFreePoolWithTag(Bindings->List, NDIS_CO_TAG);
}

static
PNDIS_CO_FAMILY
NdisCoLocateFamily(
    _In_ PLOGICAL_ADAPTER Adapter,
    _In_ PCO_ADDRESS_FAMILY AddressFamily)
{
    PNDIS_CO_FAMILY Family;
    PLIST_ENTRY Entry;

    for (Entry = NdisCoFamilyList.Flink; Entry != &NdisCoFamilyList; Entry = Entry->Flink)
    {
        Family = CONTAINING_RECORD(Entry, NDIS_CO_FAMILY, ListEntry);
        if (Family->Adapter == Adapter && Family->AddressFamily.AddressFamily == AddressFamily->AddressFamily)
            return Family;
    }
    return NULL;
}

PNDIS_CO_FAMILY
NdisCoFindFamily(
    _In_ PLOGICAL_ADAPTER Adapter,
    _In_ PCO_ADDRESS_FAMILY AddressFamily)
{
    PNDIS_CO_FAMILY Family;
    KIRQL OldIrql;

    KeAcquireSpinLock(&NdisCoLock, &OldIrql);
    Family = NdisCoLocateFamily(Adapter, AddressFamily);
    if (Family)
        InterlockedIncrement(&Family->References);
    KeReleaseSpinLock(&NdisCoLock, OldIrql);

    return Family;
}

static
PNDIS_CO_FAMILY
NdisCoFindCallManager(
    _In_ PNDIS_CO_VC Vc)
{
    PNDIS_CO_FAMILY Family = NULL;
    PLIST_ENTRY Entry;
    KIRQL OldIrql;

    if (Vc->Af)
    {
        Family = Vc->Af->Family;
        InterlockedIncrement(&Family->References);
        return Family;
    }

    KeAcquireSpinLock(&NdisCoLock, &OldIrql);
    for (Entry = NdisCoFamilyList.Flink; Entry != &NdisCoFamilyList; Entry = Entry->Flink)
    {
        if (CONTAINING_RECORD(Entry, NDIS_CO_FAMILY, ListEntry)->Binding == Vc->OwnerBinding)
        {
            Family = CONTAINING_RECORD(Entry, NDIS_CO_FAMILY, ListEntry);
            InterlockedIncrement(&Family->References);
            break;
        }
    }
    KeReleaseSpinLock(&NdisCoLock, OldIrql);

    return Family;
}

static
VOID
NdisCoNotifyBinding(
    _In_ PADAPTER_BINDING Binding,
    _In_ PNDIS_CO_FAMILY Family)
{
    CO_ADDRESS_FAMILY AddressFamily = Family->AddressFamily;

    if (InterlockedCompareExchange(&Binding->Closing, FALSE, FALSE) == FALSE)
        Binding->ProtocolBinding->Chars.CoAfRegisterNotifyHandler(Binding->NdisOpenBlock.ProtocolBindingContext, &AddressFamily);
}

static
VOID
NTAPI
NdisCoFamilyWorker(
    _In_ PVOID Context)
{
    PNDIS_CO_FAMILY Family = Context;
    NDIS_CO_BINDINGS Bindings;
    ULONGLONG Sequence;
    KIRQL OldIrql;
    ULONG i;

    NdisCoReferenceBindings(Family->Adapter, &Bindings);
    for (i = 0; i < Bindings.Count; i++)
    {
        KeAcquireSpinLock(&NdisCoLock, &OldIrql);
        Sequence = Bindings.List[i]->CoSequence;
        KeReleaseSpinLock(&NdisCoLock, OldIrql);

        if (Sequence != 0 && Sequence < Family->Sequence)
            NdisCoNotifyBinding(Bindings.List[i], Family);
    }
    NdisCoDereferenceBindings(&Bindings);

    ExReleaseRundownProtection(&Family->Rundown);
    NdisCoDereferenceFamily(Family);
}

static
VOID
NTAPI
NdisCoBindingWorker(
    _In_ PVOID Context)
{
    PADAPTER_BINDING Binding = Context;
    PNDIS_CO_FAMILY Family, Candidate;
    ULONGLONG Last = 0;
    PLIST_ENTRY Entry;
    KIRQL OldIrql;

    for (;;)
    {
        Family = NULL;
        KeAcquireSpinLock(&NdisCoLock, &OldIrql);
        for (Entry = NdisCoFamilyList.Flink; Entry != &NdisCoFamilyList; Entry = Entry->Flink)
        {
            Candidate = CONTAINING_RECORD(Entry, NDIS_CO_FAMILY, ListEntry);
            if (Candidate->Adapter == Binding->Adapter &&
                Candidate->Sequence > Last &&
                Candidate->Sequence < Binding->CoSequence &&
                (!Family || Candidate->Sequence < Family->Sequence))
            {
                Family = Candidate;
            }
        }
        if (Family)
            InterlockedIncrement(&Family->References);
        KeReleaseSpinLock(&NdisCoLock, OldIrql);

        if (!Family)
            break;

        Last = Family->Sequence;
        NdisCoNotifyBinding(Binding, Family);
        NdisCoDereferenceFamily(Family);
    }

    NdisDereferenceAdapterBinding(Binding);
}

NDIS_STATUS
NdisCoRegisterFamily(
    _In_ PLOGICAL_ADAPTER Adapter,
    _In_opt_ PADAPTER_BINDING Binding,
    _In_ PCO_ADDRESS_FAMILY AddressFamily,
    _In_ PNDIS_CALL_MANAGER_CHARACTERISTICS Characteristics,
    _In_ UINT CharacteristicsSize)
{
    PNDIS_CO_FAMILY Family;
    KIRQL OldIrql;

    ASSERT(KeGetCurrentIrql() == PASSIVE_LEVEL);

    if (CharacteristicsSize < sizeof(*Characteristics))
        return NDIS_STATUS_BAD_CHARACTERISTICS;
    if (Characteristics->MajorVersion != 5)
        return NDIS_STATUS_BAD_VERSION;
    if (!Characteristics->CmOpenAfHandler || !Characteristics->CmCloseAfHandler ||
        !Characteristics->CmRegisterSapHandler || !Characteristics->CmDeregisterSapHandler ||
        !Characteristics->CmMakeCallHandler || !Characteristics->CmCloseCallHandler)
    {
        return NDIS_STATUS_BAD_CHARACTERISTICS;
    }
    if (Binding ? !NdisCoIsManagedAdapter(Adapter) : !NdisCoIsAdapter(Adapter))
        return NDIS_STATUS_FAILURE;

    Family = ExAllocatePoolWithTag(NonPagedPool, sizeof(*Family), NDIS_CO_TAG);
    if (!Family)
        return NDIS_STATUS_RESOURCES;

    RtlZeroMemory(Family, sizeof(*Family));
    Family->References = 2;
    Family->Adapter = Adapter;
    Family->Binding = Binding;
    Family->AddressFamily = *AddressFamily;
    Family->Chars = *Characteristics;
    ExInitializeRundownProtection(&Family->Rundown);
    ExInitializeWorkItem(&Family->WorkItem, NdisCoFamilyWorker, Family);
    if (!ExAcquireRundownProtection(&Family->Rundown))
        ASSERT(FALSE);

    KeAcquireSpinLock(&NdisCoLock, &OldIrql);
    if (NdisCoLocateFamily(Adapter, AddressFamily))
    {
        KeReleaseSpinLock(&NdisCoLock, OldIrql);
        ExFreePoolWithTag(Family, NDIS_CO_TAG);
        return NDIS_STATUS_FAILURE;
    }
    Family->Sequence = ++NdisCoSequence;
    InsertTailList(&NdisCoFamilyList, &Family->ListEntry);
    KeReleaseSpinLock(&NdisCoLock, OldIrql);

    ExQueueWorkItem(&Family->WorkItem, DelayedWorkQueue);
    return NDIS_STATUS_SUCCESS;
}

static
VOID
NdisCoRemoveFamilies(
    _In_ PLOGICAL_ADAPTER Adapter,
    _In_opt_ PADAPTER_BINDING Binding)
{
    PNDIS_CO_FAMILY Family;
    PLIST_ENTRY Entry;
    KIRQL OldIrql;

    ASSERT(KeGetCurrentIrql() == PASSIVE_LEVEL);

    for (;;)
    {
        KeAcquireSpinLock(&NdisCoLock, &OldIrql);
        for (Entry = NdisCoFamilyList.Flink; Entry != &NdisCoFamilyList; Entry = Entry->Flink)
        {
            Family = CONTAINING_RECORD(Entry, NDIS_CO_FAMILY, ListEntry);
            if (Family->Adapter == Adapter && (!Binding || Family->Binding == Binding))
                break;
        }
        if (Entry == &NdisCoFamilyList)
        {
            KeReleaseSpinLock(&NdisCoLock, OldIrql);
            return;
        }
        RemoveEntryList(Entry);
        KeReleaseSpinLock(&NdisCoLock, OldIrql);

        ExWaitForRundownProtectionRelease(&Family->Rundown);
        NdisCoDereferenceFamily(Family);
    }
}

VOID
NdisCoBindingOpened(
    _Inout_ PADAPTER_BINDING Binding)
{
    KIRQL OldIrql;

    if (!NdisCoIsAdapter(Binding->Adapter) ||
        Binding->ProtocolBinding->Chars.MajorNdisVersion != 5 ||
        !Binding->ProtocolBinding->Chars.CoAfRegisterNotifyHandler ||
        !NdisReferenceAdapterBinding(Binding))
    {
        return;
    }

    ExInitializeWorkItem(&Binding->CoWorkItem, NdisCoBindingWorker, Binding);
    KeAcquireSpinLock(&NdisCoLock, &OldIrql);
    Binding->CoSequence = ++NdisCoSequence;
    KeReleaseSpinLock(&NdisCoLock, OldIrql);
    ExQueueWorkItem(&Binding->CoWorkItem, DelayedWorkQueue);
}

VOID
NdisCoBindingClosing(
    _In_ PADAPTER_BINDING Binding)
{
    NdisCoRemoveFamilies(Binding->Adapter, Binding);
}

VOID
NdisCoAdapterStopping(
    _In_ PLOGICAL_ADAPTER Adapter)
{
    NdisCoRemoveFamilies(Adapter, NULL);
}

NDIS_STATUS
NdisCoBeginActivate(
    _Inout_ PNDIS_CO_VC Vc)
{
    NDIS_STATUS Status = NDIS_STATUS_SUCCESS;
    KIRQL OldIrql;

    KeAcquireSpinLock(&NdisCoLock, &OldIrql);
    if (Vc->Deactivating || Vc->Deleting)
        Status = NDIS_STATUS_CLOSING;
    else if (Vc->Activating)
        Status = NDIS_STATUS_FAILURE;
    else
        Vc->Activating = TRUE;
    KeReleaseSpinLock(&NdisCoLock, OldIrql);

    return Status;
}

VOID
NdisCoEndActivate(
    _Inout_ PNDIS_CO_VC Vc,
    _In_ NDIS_STATUS Status)
{
    KIRQL OldIrql;

    KeAcquireSpinLock(&NdisCoLock, &OldIrql);
    ASSERT(Vc->Activating);
    Vc->Activating = FALSE;
    if (Status == NDIS_STATUS_SUCCESS)
        Vc->Active = TRUE;
    KeReleaseSpinLock(&NdisCoLock, OldIrql);
}

NDIS_STATUS
NdisCoBeginDeactivate(
    _Inout_ PNDIS_CO_VC Vc)
{
    NDIS_STATUS Status = NDIS_STATUS_SUCCESS;
    KIRQL OldIrql;

    KeAcquireSpinLock(&NdisCoLock, &OldIrql);
    if (Vc->Deactivating || Vc->Deleting)
        Status = NDIS_STATUS_CLOSING;
    else if (!Vc->Active || Vc->Activating)
        Status = NDIS_STATUS_VC_NOT_ACTIVATED;
    else
        Vc->Deactivating = TRUE;
    KeReleaseSpinLock(&NdisCoLock, OldIrql);

    return Status;
}

VOID
NdisCoEndDeactivate(
    _Inout_ PNDIS_CO_VC Vc,
    _In_ NDIS_STATUS Status)
{
    KIRQL OldIrql;

    KeAcquireSpinLock(&NdisCoLock, &OldIrql);
    ASSERT(Vc->Deactivating);
    Vc->Deactivating = FALSE;
    if (Status == NDIS_STATUS_SUCCESS)
        Vc->Active = FALSE;
    KeReleaseSpinLock(&NdisCoLock, OldIrql);
}

static
PNDIS_CO_VC
NdisCoAllocateVc(
    _In_ PLOGICAL_ADAPTER Adapter,
    _In_ NDIS_CO_VC_CREATOR Creator)
{
    PNDIS_CO_VC Vc = NdisCoAllocateObject(NDIS_CO_VC_SIGNATURE, sizeof(*Vc));
    KIRQL OldIrql;

    if (!Vc)
        return NULL;

    Vc->Adapter = Adapter;
    Vc->Creator = Creator;
    KeAcquireSpinLock(&NdisCoLock, &OldIrql);
    Vc->Id = ++NdisCoSequence;
    InsertTailList(&NdisCoVcList, &Vc->ListEntry);
    KeReleaseSpinLock(&NdisCoLock, OldIrql);

    return Vc;
}

static
NDIS_STATUS
NdisCoCreateMiniportVc(
    _Inout_ PNDIS_CO_VC Vc)
{
    PNDIS_MINIPORT_BLOCK Block = &Vc->Adapter->NdisMiniportBlock;

    return Block->DriverHandle->MiniportCharacteristics.CoCreateVcHandler(Block->MiniportAdapterContext, Vc, &Vc->MiniportContext);
}

static
NDIS_STATUS
NdisCoDeleteMiniportVc(
    _In_ PNDIS_CO_VC Vc)
{
    return Vc->Adapter->NdisMiniportBlock.DriverHandle->MiniportCharacteristics.CoDeleteVcHandler(Vc->MiniportContext);
}

NDIS_STATUS
NdisCoCreateSharedCircuit(
    _In_ PNDIS_CO_AF Af,
    _In_ NDIS_CO_VC_CREATOR Creator,
    _In_ NDIS_HANDLE CreatorContext,
    _Out_ PNDIS_HANDLE NdisVcHandle)
{
    PNDIS_CO_FAMILY Family = Af->Family;
    NDIS_STATUS Status;
    PNDIS_CO_VC Vc;

    if (Creator == NdisCoVcCreatedByClient ? !Family->Chars.CmCreateVcHandler : !Af->Chars.ClCreateVcHandler)
        return NDIS_STATUS_NOT_SUPPORTED;

    Vc = NdisCoAllocateVc(Family->Adapter, Creator);
    if (!Vc)
        return NDIS_STATUS_RESOURCES;

    NdisCoReferenceObject(&Af->Object);
    Vc->Af = Af;
    Vc->OwnerBinding = Af->ClientBinding;
    if (Creator == NdisCoVcCreatedByClient)
        Vc->ClientContext = CreatorContext;
    else
        Vc->CallMgrContext = CreatorContext;

    if (Family->Binding)
    {
        Status = NdisCoCreateMiniportVc(Vc);
        if (Status != NDIS_STATUS_SUCCESS)
        {
            NdisCoDereferenceObject(&Vc->Object);
            return Status;
        }
    }

    if (Creator != NdisCoVcCreatedByClient)
    {
        Status = Af->Chars.ClCreateVcHandler(Af->ClientContext, Vc, &Vc->ClientContext);
    }
    else if (ExAcquireRundownProtection(&Family->Rundown))
    {
        Status = Family->Chars.CmCreateVcHandler(Af->CallMgrContext, Vc, &Vc->CallMgrContext);
        ExReleaseRundownProtection(&Family->Rundown);
    }
    else
    {
        Status = NDIS_STATUS_CLOSING;
    }

    ASSERT(Status != NDIS_STATUS_PENDING);
    if (Status != NDIS_STATUS_SUCCESS)
    {
        if (Family->Binding)
            NdisCoDeleteMiniportVc(Vc);
        NdisCoDereferenceObject(&Vc->Object);
        return Status;
    }

    if (!Family->Binding)
        Vc->MiniportContext = Vc->CallMgrContext;

    *NdisVcHandle = Vc;
    return NDIS_STATUS_SUCCESS;
}

/*
 * @implemented
 */
NDIS_STATUS
EXPORT
NdisCoCreateVc(
    IN  NDIS_HANDLE         NdisBindingHandle,
    IN  NDIS_HANDLE         NdisAfHandle  OPTIONAL,
    IN  NDIS_HANDLE         ProtocolVcContext,
    IN  OUT PNDIS_HANDLE    NdisVcHandle)
{
    PADAPTER_BINDING Binding = GET_ADAPTER_BINDING(NdisBindingHandle);
    NDIS_STATUS Status;
    PNDIS_CO_AF Af;
    PNDIS_CO_VC Vc;

    *NdisVcHandle = NULL;

    if (NdisAfHandle)
    {
        Af = NdisCoAfFromHandle(NdisAfHandle);
        if (!Af)
            return NDIS_STATUS_FAILURE;
        if (Af->ClientBinding == Binding)
            return NdisCoCreateSharedCircuit(Af, NdisCoVcCreatedByClient, ProtocolVcContext, NdisVcHandle);
        if (Af->Family->Binding == Binding)
            return NdisCoCreateSharedCircuit(Af, NdisCoVcCreatedByCallManager, ProtocolVcContext, NdisVcHandle);
        return NDIS_STATUS_FAILURE;
    }

    if (!NdisCoIsManagedAdapter(Binding->Adapter))
        return NDIS_STATUS_NOT_SUPPORTED;
    if (!NdisReferenceAdapterBinding(Binding))
        return NDIS_STATUS_CLOSING;

    Vc = NdisCoAllocateVc(Binding->Adapter, NdisCoVcCreatedByCallManager);
    if (!Vc)
    {
        NdisDereferenceAdapterBinding(Binding);
        return NDIS_STATUS_RESOURCES;
    }
    Vc->OwnerBinding = Binding;
    Vc->CallMgrContext = ProtocolVcContext;

    Status = NdisCoCreateMiniportVc(Vc);
    if (Status != NDIS_STATUS_SUCCESS)
    {
        NdisCoDereferenceObject(&Vc->Object);
        return Status;
    }

    *NdisVcHandle = Vc;
    return NDIS_STATUS_SUCCESS;
}

NDIS_STATUS
NdisCoDeleteCircuit(
    _In_ NDIS_HANDLE NdisVcHandle,
    _In_ BOOLEAN ByMiniport)
{
    PNDIS_CO_VC Vc = NdisCoVcFromHandle(NdisVcHandle);
    NDIS_STATUS Status = NDIS_STATUS_SUCCESS;
    PNDIS_CO_FAMILY Family;
    KIRQL OldIrql;

    if (!Vc || (Vc->Creator == NdisCoVcCreatedByMiniport) != ByMiniport)
        return NDIS_STATUS_FAILURE;

    KeAcquireSpinLock(&NdisCoLock, &OldIrql);
    if (Vc->Deactivating || Vc->Deleting)
        Status = NDIS_STATUS_CLOSING;
    else if (Vc->Active || Vc->Activating)
        Status = NDIS_STATUS_NOT_ACCEPTED;
    else
        Vc->Deleting = TRUE;
    KeReleaseSpinLock(&NdisCoLock, OldIrql);
    if (Status != NDIS_STATUS_SUCCESS)
        return Status;

    if (!Vc->Af || Vc->Af->Family->Binding)
    {
        Status = NdisCoDeleteMiniportVc(Vc);
        if (Status != NDIS_STATUS_SUCCESS)
        {
            KeAcquireSpinLock(&NdisCoLock, &OldIrql);
            Vc->Deleting = FALSE;
            KeReleaseSpinLock(&NdisCoLock, OldIrql);
            return Status;
        }
    }

    if (Vc->Af && Vc->Creator != NdisCoVcCreatedByClient)
    {
        if (Vc->Af->Chars.ClDeleteVcHandler)
            Vc->Af->Chars.ClDeleteVcHandler(Vc->ClientContext);
    }
    else if (Vc->Af)
    {
        Family = Vc->Af->Family;
        if (Family->Chars.CmDeleteVcHandler && ExAcquireRundownProtection(&Family->Rundown))
        {
            Family->Chars.CmDeleteVcHandler(Vc->CallMgrContext);
            ExReleaseRundownProtection(&Family->Rundown);
        }
    }

    NdisCoDereferenceObject(&Vc->Object);
    return NDIS_STATUS_SUCCESS;
}

/*
 * @implemented
 */
NDIS_STATUS
EXPORT
NdisCoDeleteVc(
    IN  NDIS_HANDLE NdisVcHandle)
{
    return NdisCoDeleteCircuit(NdisVcHandle, FALSE);
}

/*
 * @implemented
 */
VOID
EXPORT
NdisMCoActivateVcComplete(
    IN  NDIS_STATUS         Status,
    IN  NDIS_HANDLE         NdisVcHandle,
    IN  PCO_CALL_PARAMETERS CallParameters)
{
    PNDIS_CO_VC Vc = NdisCoVcFromHandle(NdisVcHandle);
    PNDIS_CO_FAMILY Family;

    ASSERT(Vc != NULL && Status != NDIS_STATUS_PENDING);

    NdisCoEndActivate(Vc, Status);

    Family = NdisCoFindCallManager(Vc);
    if (!Family)
        return;
    if (Family->Chars.CmActivateVcCompleteHandler && ExAcquireRundownProtection(&Family->Rundown))
    {
        Family->Chars.CmActivateVcCompleteHandler(Status, Vc->CallMgrContext, CallParameters);
        ExReleaseRundownProtection(&Family->Rundown);
    }
    NdisCoDereferenceFamily(Family);
}

/*
 * @implemented
 */
VOID
EXPORT
NdisMCoDeactivateVcComplete(
    IN  NDIS_STATUS Status,
    IN  NDIS_HANDLE NdisVcHandle)
{
    PNDIS_CO_VC Vc = NdisCoVcFromHandle(NdisVcHandle);
    PNDIS_CO_FAMILY Family;

    ASSERT(Vc != NULL && Status != NDIS_STATUS_PENDING);

    NdisCoEndDeactivate(Vc, Status);

    Family = NdisCoFindCallManager(Vc);
    if (!Family)
        return;
    if (Family->Chars.CmDeactivateVcCompleteHandler && ExAcquireRundownProtection(&Family->Rundown))
    {
        Family->Chars.CmDeactivateVcCompleteHandler(Status, Vc->CallMgrContext);
        ExReleaseRundownProtection(&Family->Rundown);
    }
    NdisCoDereferenceFamily(Family);
}

static
NDIS_HANDLE
NdisCoOwnerContext(
    _In_ PNDIS_CO_VC Vc)
{
    return Vc->Af ? Vc->ClientContext : Vc->CallMgrContext;
}

static
VOID
NdisCoCompleteSend(
    _In_ PNDIS_CO_VC Vc,
    _In_ PNDIS_PACKET Packet,
    _In_ NDIS_STATUS Status)
{
    CO_SEND_COMPLETE_HANDLER Handler = Vc->OwnerBinding->ProtocolBinding->Chars.CoSendCompleteHandler;
    KIRQL OldIrql;

    ASSERT(Handler != NULL);

    KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
    Handler(Status, NdisCoOwnerContext(Vc), Packet);
    KeLowerIrql(OldIrql);
}

static
VOID
NTAPI
NdisCoSendMappedPacket(
    _In_ PDEVICE_OBJECT DeviceObject,
    _In_ PIRP Irp,
    _In_ PSCATTER_GATHER_LIST ScatterGather,
    _In_ PVOID Context)
{
    NDIS_CO_SEND_CONTEXT Send = *(PNDIS_CO_SEND_CONTEXT)Context;

    UNREFERENCED_PARAMETER(DeviceObject);
    UNREFERENCED_PARAMETER(Irp);

    ExFreePoolWithTag(Context, NDIS_CO_TAG);
    NDIS_PER_PACKET_INFO_FROM_PACKET(Send.Packet, ScatterGatherListPacketInfo) = ScatterGather;
    Send.Vc->Adapter->NdisMiniportBlock.DriverHandle->MiniportCharacteristics.CoSendPacketsHandler(Send.Vc->MiniportContext, &Send.Packet, 1);
}

static
VOID
NdisCoMapAndSend(
    _In_ PNDIS_CO_VC Vc,
    _In_ PNDIS_PACKET Packet)
{
    PNDIS_MINIPORT_BLOCK Block = &Vc->Adapter->NdisMiniportBlock;
    PNDIS_CO_SEND_CONTEXT Context;
    PNDIS_BUFFER Buffer;
    NTSTATUS Status;
    KIRQL OldIrql;
    UINT Length;

    Context = ExAllocatePoolWithTag(NonPagedPool, sizeof(*Context), NDIS_CO_TAG);
    if (!Context)
    {
        NdisCoCompleteSend(Vc, Packet, NDIS_STATUS_RESOURCES);
        return;
    }
    Context->Vc = Vc;
    Context->Packet = Packet;

    NdisQueryPacket(Packet, NULL, NULL, &Buffer, &Length);

    KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
    KeFlushIoBuffers(Buffer, FALSE, TRUE);
    Status = Block->SystemAdapterObject->DmaOperations->GetScatterGatherList(Block->SystemAdapterObject,
                                                                             Block->PhysicalDeviceObject,
                                                                             Buffer,
                                                                             MmGetMdlVirtualAddress(Buffer),
                                                                             Length,
                                                                             NdisCoSendMappedPacket,
                                                                             Context,
                                                                             TRUE);
    KeLowerIrql(OldIrql);

    if (!NT_SUCCESS(Status))
    {
        ExFreePoolWithTag(Context, NDIS_CO_TAG);
        NdisCoCompleteSend(Vc, Packet, NDIS_STATUS_RESOURCES);
    }
}

/*
 * @implemented
 */
VOID
EXPORT
NdisCoSendPackets(
    IN  NDIS_HANDLE     NdisVcHandle,
    IN  PPNDIS_PACKET   PacketArray,
    IN  UINT            NumberOfPackets)
{
    PNDIS_CO_VC Vc = NdisCoVcFromHandle(NdisVcHandle);
    PNDIS_MINIPORT_BLOCK Block;
    UINT i;

    ASSERT(Vc != NULL);

    if (!Vc->Active || Vc->Deactivating)
    {
        for (i = 0; i < NumberOfPackets; i++)
            NdisCoCompleteSend(Vc, PacketArray[i], NDIS_STATUS_VC_NOT_ACTIVATED);
        return;
    }

    Block = &Vc->Adapter->NdisMiniportBlock;
    if (Block->ScatterGatherListSize != 0)
    {
        for (i = 0; i < NumberOfPackets; i++)
            NdisCoMapAndSend(Vc, PacketArray[i]);
        return;
    }

    Block->DriverHandle->MiniportCharacteristics.CoSendPacketsHandler(Vc->MiniportContext, PacketArray, NumberOfPackets);
}

/*
 * @implemented
 */
VOID
EXPORT
NdisMCoSendComplete(
    IN  NDIS_STATUS     Status,
    IN  NDIS_HANDLE     NdisVcHandle,
    IN  PNDIS_PACKET    Packet)
{
    PNDIS_CO_VC Vc = NdisCoVcFromHandle(NdisVcHandle);
    PNDIS_MINIPORT_BLOCK Block;
    PSCATTER_GATHER_LIST List;
    KIRQL OldIrql;

    ASSERT(Vc != NULL && Status != NDIS_STATUS_PENDING);

    Block = &Vc->Adapter->NdisMiniportBlock;
    if (Block->ScatterGatherListSize != 0)
    {
        List = NDIS_PER_PACKET_INFO_FROM_PACKET(Packet, ScatterGatherListPacketInfo);
        NDIS_PER_PACKET_INFO_FROM_PACKET(Packet, ScatterGatherListPacketInfo) = NULL;
        KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
        Block->SystemAdapterObject->DmaOperations->PutScatterGatherList(Block->SystemAdapterObject, List, TRUE);
        KeLowerIrql(OldIrql);
    }

    NdisCoCompleteSend(Vc, Packet, Status);
}

/*
 * @implemented
 */
VOID
EXPORT
NdisMCoIndicateReceivePacket(
    IN  NDIS_HANDLE     NdisVcHandle,
    IN  PPNDIS_PACKET   PacketArray,
    IN  UINT            NumberOfPackets)
{
    PNDIS_CO_VC Vc = NdisCoVcFromHandle(NdisVcHandle);
    CO_RECEIVE_PACKET_HANDLER Handler;
    BOOLEAN ReturnPacket, Lent;
    PLOGICAL_ADAPTER Adapter;
    PNDIS_PACKET Packet;
    KIRQL OldIrql;
    UINT i, References;

    ASSERT(Vc != NULL);

    Adapter = Vc->Adapter;
    Handler = Vc->OwnerBinding->ProtocolBinding->Chars.CoReceivePacketHandler;

    for (i = 0; i < NumberOfPackets; i++)
    {
        Packet = PacketArray[i];
        Lent = NDIS_GET_PACKET_STATUS(Packet) == NDIS_STATUS_RESOURCES;
        Packet->Reserved[1] = (ULONG_PTR)Adapter;

        KeAcquireSpinLock(&Adapter->NdisMiniportBlock.Lock, &OldIrql);
        MINI_PACKET_REFERENCE_COUNT(Packet) = 0;
        MINI_PACKET_INDICATION_ACTIVE(Packet) = TRUE;
        KeReleaseSpinLock(&Adapter->NdisMiniportBlock.Lock, OldIrql);

        References = 0;
        if (Handler)
            References = Handler(Vc->OwnerBinding->NdisOpenBlock.ProtocolBindingContext, NdisCoOwnerContext(Vc), Packet);
        ASSERT(References <= MAXUCHAR && (!Lent || References == 0));

        KeAcquireSpinLock(&Adapter->NdisMiniportBlock.Lock, &OldIrql);
        MINI_PACKET_REFERENCE_COUNT(Packet) = (UCHAR)References;
        MINI_PACKET_INDICATION_ACTIVE(Packet) = FALSE;
        ReturnPacket = References == 0 && !Lent;
        KeReleaseSpinLock(&Adapter->NdisMiniportBlock.Lock, OldIrql);

        if (ReturnPacket)
        {
            KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
            Adapter->NdisMiniportBlock.DriverHandle->MiniportCharacteristics.ReturnPacketHandler(
                Adapter->NdisMiniportBlock.MiniportAdapterContext, Packet);
            KeLowerIrql(OldIrql);
        }
    }
}

/*
 * @implemented
 */
VOID
EXPORT
NdisMCoReceiveComplete(
    IN  NDIS_HANDLE MiniportAdapterHandle)
{
    NDIS_CO_BINDINGS Bindings;
    PPROTOCOL_BINDING Protocol;
    ULONG i;

    NdisCoReferenceBindings(GET_LOGICAL_ADAPTER(MiniportAdapterHandle), &Bindings);
    for (i = 0; i < Bindings.Count; i++)
    {
        Protocol = Bindings.List[i]->ProtocolBinding;
        if (Protocol->Chars.MajorNdisVersion == 5 && Protocol->Chars.CoReceivePacketHandler && Protocol->Chars.ReceiveCompleteHandler)
            Protocol->Chars.ReceiveCompleteHandler(Bindings.List[i]->NdisOpenBlock.ProtocolBindingContext);
    }
    NdisCoDereferenceBindings(&Bindings);
}

/*
 * @implemented
 */
VOID
EXPORT
NdisMCoIndicateStatus(
    IN  NDIS_HANDLE MiniportAdapterHandle,
    IN  NDIS_HANDLE NdisVcHandle    OPTIONAL,
    IN  NDIS_STATUS GeneralStatus,
    IN  PVOID       StatusBuffer    OPTIONAL,
    IN  ULONG       StatusBufferSize)
{
    NDIS_CO_BINDINGS Bindings;
    PPROTOCOL_BINDING Protocol;
    PADAPTER_BINDING Binding;
    PNDIS_CO_VC Vc;
    ULONG i;

    if (NdisVcHandle)
    {
        Vc = NdisCoVcFromHandle(NdisVcHandle);
        ASSERT(Vc != NULL);
        Binding = Vc->OwnerBinding;
        if (Binding->ProtocolBinding->Chars.CoStatusHandler)
        {
            Binding->ProtocolBinding->Chars.CoStatusHandler(Binding->NdisOpenBlock.ProtocolBindingContext,
                                                            NdisCoOwnerContext(Vc),
                                                            GeneralStatus,
                                                            StatusBuffer,
                                                            StatusBufferSize);
        }
        return;
    }

    NdisCoReferenceBindings(GET_LOGICAL_ADAPTER(MiniportAdapterHandle), &Bindings);
    for (i = 0; i < Bindings.Count; i++)
    {
        Protocol = Bindings.List[i]->ProtocolBinding;
        if (Protocol->Chars.MajorNdisVersion == 5 && Protocol->Chars.CoStatusHandler)
        {
            Protocol->Chars.CoStatusHandler(Bindings.List[i]->NdisOpenBlock.ProtocolBindingContext,
                                            NULL,
                                            GeneralStatus,
                                            StatusBuffer,
                                            StatusBufferSize);
        }
    }
    NdisCoDereferenceBindings(&Bindings);
}

static
VOID
NdisCoSetRequester(
    _Inout_ PNDIS_REQUEST NdisRequest,
    _In_opt_ PADAPTER_BINDING Binding,
    _In_ NDIS_CO_REQUESTER Requester)
{
    PNDIS_REQUEST_MAC_BLOCK MacBlock = (PNDIS_REQUEST_MAC_BLOCK)NdisRequest->MacReserved;

    MacBlock->Binding = Binding ? &Binding->NdisOpenBlock : NULL;
    MacBlock->Unknown4 = (PVOID)(ULONG_PTR)Requester;
}

static
NDIS_CO_REQUESTER
NdisCoGetRequester(
    _In_ PNDIS_REQUEST NdisRequest)
{
    return (NDIS_CO_REQUESTER)(ULONG_PTR)((PNDIS_REQUEST_MAC_BLOCK)NdisRequest->MacReserved)->Unknown4;
}

NDIS_STATUS
NdisCoForwardRequest(
    _In_ BOOLEAN ToClient,
    _In_ NDIS_HANDLE NdisAfHandle,
    _In_opt_ NDIS_HANDLE NdisVcHandle,
    _In_opt_ NDIS_HANDLE NdisPartyHandle,
    _Inout_ PNDIS_REQUEST NdisRequest)
{
    PNDIS_CO_AF Af = NdisCoAfFromHandle(NdisAfHandle);
    PNDIS_CO_VC Vc = NdisCoVcFromHandle(NdisVcHandle);
    PNDIS_CO_PARTY Party = NdisCoPartyFromHandle(NdisPartyHandle);
    PNDIS_CO_FAMILY Family;
    NDIS_STATUS Status;

    if (!Af || (NdisVcHandle && (!Vc || Vc->Af != Af)) || (NdisPartyHandle && !Party))
        return NDIS_STATUS_FAILURE;

    if (ToClient)
    {
        if (!Af->Chars.ClRequestHandler)
            return NDIS_STATUS_NOT_SUPPORTED;
        NdisCoSetRequester(NdisRequest, NULL, NdisCoRequesterCallManager);
        return Af->Chars.ClRequestHandler(Af->ClientContext,
                                          Vc ? Vc->ClientContext : NULL,
                                          Party ? Party->ClientContext : NULL,
                                          NdisRequest);
    }

    Family = Af->Family;
    if (!Family->Chars.CmRequestHandler)
        return NDIS_STATUS_NOT_SUPPORTED;
    if (!ExAcquireRundownProtection(&Family->Rundown))
        return NDIS_STATUS_CLOSING;

    NdisCoSetRequester(NdisRequest, NULL, NdisCoRequesterClient);
    Status = Family->Chars.CmRequestHandler(Af->CallMgrContext,
                                            Vc ? Vc->CallMgrContext : NULL,
                                            Party ? Party->CallMgrContext : NULL,
                                            NdisRequest);
    ExReleaseRundownProtection(&Family->Rundown);

    return Status;
}

/*
 * @implemented
 */
NDIS_STATUS
EXPORT
NdisCoRequest(
    IN      NDIS_HANDLE     NdisBindingHandle,
    IN      NDIS_HANDLE     NdisAfHandle    OPTIONAL,
    IN      NDIS_HANDLE     NdisVcHandle    OPTIONAL,
    IN      NDIS_HANDLE     NdisPartyHandle OPTIONAL,
    IN OUT  PNDIS_REQUEST   NdisRequest)
{
    PADAPTER_BINDING Binding = GET_ADAPTER_BINDING(NdisBindingHandle);
    PNDIS_MINIPORT_BLOCK Block = &Binding->Adapter->NdisMiniportBlock;
    PNDIS_CO_VC Vc = NdisCoVcFromHandle(NdisVcHandle);
    NDIS_STATUS Status;
    PNDIS_CO_AF Af;

    if (NdisAfHandle)
    {
        Af = NdisCoAfFromHandle(NdisAfHandle);
        if (!Af || (Af->ClientBinding != Binding && Af->Family->Binding != Binding))
            return NDIS_STATUS_FAILURE;
        return NdisCoForwardRequest(Af->ClientBinding != Binding, NdisAfHandle, NdisVcHandle, NdisPartyHandle, NdisRequest);
    }

    if (NdisVcHandle && (!Vc || Vc->Adapter != Binding->Adapter))
        return NDIS_STATUS_FAILURE;
    if (!NdisCoIsAdapter(Binding->Adapter) || !Block->DriverHandle->MiniportCharacteristics.CoRequestHandler)
        return NDIS_STATUS_NOT_SUPPORTED;
    if (!NdisReferenceAdapterBinding(Binding))
        return NDIS_STATUS_CLOSING;

    NdisCoSetRequester(NdisRequest, Binding, NdisCoRequesterBinding);
    Status = Block->DriverHandle->MiniportCharacteristics.CoRequestHandler(Block->MiniportAdapterContext,
                                                                           Vc ? Vc->MiniportContext : NULL,
                                                                           NdisRequest);
    if (Status != NDIS_STATUS_PENDING)
        NdisDereferenceAdapterBinding(Binding);

    return Status;
}

/*
 * @implemented
 */
VOID
EXPORT
NdisCoRequestComplete(
    IN  NDIS_STATUS     Status,
    IN  NDIS_HANDLE     NdisAfHandle,
    IN  NDIS_HANDLE     NdisVcHandle    OPTIONAL,
    IN  NDIS_HANDLE     NdisPartyHandle OPTIONAL,
    IN  PNDIS_REQUEST   NdisRequest)
{
    PNDIS_CO_AF Af = NdisCoAfFromHandle(NdisAfHandle);
    PNDIS_CO_VC Vc = NdisCoVcFromHandle(NdisVcHandle);
    PNDIS_CO_PARTY Party = NdisCoPartyFromHandle(NdisPartyHandle);
    PNDIS_CO_FAMILY Family;

    ASSERT(Af != NULL && Status != NDIS_STATUS_PENDING);

    if (NdisCoGetRequester(NdisRequest) == NdisCoRequesterClient)
    {
        if (Af->Chars.ClRequestCompleteHandler)
        {
            Af->Chars.ClRequestCompleteHandler(Status,
                                               Af->ClientContext,
                                               Vc ? Vc->ClientContext : NULL,
                                               Party ? Party->ClientContext : NULL,
                                               NdisRequest);
        }
        return;
    }

    ASSERT(NdisCoGetRequester(NdisRequest) == NdisCoRequesterCallManager);
    Family = Af->Family;
    if (Family->Chars.CmRequestCompleteHandler && ExAcquireRundownProtection(&Family->Rundown))
    {
        Family->Chars.CmRequestCompleteHandler(Status,
                                               Af->CallMgrContext,
                                               Vc ? Vc->CallMgrContext : NULL,
                                               Party ? Party->CallMgrContext : NULL,
                                               NdisRequest);
        ExReleaseRundownProtection(&Family->Rundown);
    }
}

/*
 * @implemented
 */
VOID
EXPORT
NdisMCoRequestComplete(
    IN  NDIS_STATUS     Status,
    IN  NDIS_HANDLE     MiniportAdapterHandle,
    IN  PNDIS_REQUEST   Request)
{
    PNDIS_REQUEST_MAC_BLOCK MacBlock = (PNDIS_REQUEST_MAC_BLOCK)Request->MacReserved;
    PADAPTER_BINDING Binding;

    ASSERT(Status != NDIS_STATUS_PENDING);

    if (NdisCoGetRequester(Request) != NdisCoRequesterBinding)
    {
        MiniRequestComplete(MiniportAdapterHandle, Status);
        return;
    }

    Binding = CONTAINING_RECORD(MacBlock->Binding, ADAPTER_BINDING, NdisOpenBlock);
    if (Binding->ProtocolBinding->Chars.RequestCompleteHandler)
        Binding->ProtocolBinding->Chars.RequestCompleteHandler(Binding->NdisOpenBlock.ProtocolBindingContext, Request, Status);
    NdisDereferenceAdapterBinding(Binding);
}

/*
 * @implemented
 */
NDIS_STATUS
EXPORT
NdisCoGetTapiCallId(
    IN NDIS_HANDLE  NdisVcHandle,
    IN OUT PVAR_STRING  TapiCallId)
{
    PNDIS_CO_VC Vc = NdisCoVcFromHandle(NdisVcHandle);
    WCHAR Text[NDIS_CO_CALL_ID_DIGITS + 1];
    ULONG i;

    if (!Vc)
        return NDIS_STATUS_INVALID_DATA;

    TapiCallId->ulNeededSize = sizeof(*TapiCallId) + sizeof(Text);
    if (TapiCallId->ulTotalSize < TapiCallId->ulNeededSize)
        return NDIS_STATUS_BUFFER_TOO_SHORT;

    for (i = 0; i < NDIS_CO_CALL_ID_DIGITS; i++)
        Text[i] = L"0123456789ABCDEF"[(Vc->Id >> (4 * (NDIS_CO_CALL_ID_DIGITS - 1 - i))) & 0xF];
    Text[NDIS_CO_CALL_ID_DIGITS] = UNICODE_NULL;

    TapiCallId->ulUsedSize = TapiCallId->ulNeededSize;
    TapiCallId->ulStringFormat = STRINGFORMAT_UNICODE;
    TapiCallId->ulStringSize = sizeof(Text);
    TapiCallId->ulStringOffset = sizeof(*TapiCallId);
    RtlCopyMemory(TapiCallId + 1, Text, sizeof(Text));

    return NDIS_STATUS_SUCCESS;
}

/*
 * @implemented
 */
NDIS_STATUS
EXPORT
NdisClGetProtocolVcContextFromTapiCallId(
    IN UNICODE_STRING  TapiCallId,
    OUT PNDIS_HANDLE  ProtocolVcContext)
{
    NDIS_STATUS Status = NDIS_STATUS_FAILURE;
    ULONG Length = TapiCallId.Length / sizeof(WCHAR);
    NDIS_HANDLE Context = NULL;
    ULONGLONG Id = 0;
    PLIST_ENTRY Entry;
    PNDIS_CO_VC Vc;
    KIRQL OldIrql;
    ULONG i;
    WCHAR c;

    *ProtocolVcContext = NULL;

    if (Length == NDIS_CO_CALL_ID_DIGITS + 1 && TapiCallId.Buffer[NDIS_CO_CALL_ID_DIGITS] == UNICODE_NULL)
        Length--;
    if (Length != NDIS_CO_CALL_ID_DIGITS)
        return NDIS_STATUS_FAILURE;

    for (i = 0; i < Length; i++)
    {
        c = TapiCallId.Buffer[i];
        if (c >= L'0' && c <= L'9')
            Id = (Id << 4) | (c - L'0');
        else if (c >= L'A' && c <= L'F')
            Id = (Id << 4) | (c - L'A' + 10);
        else
            return NDIS_STATUS_FAILURE;
    }

    KeAcquireSpinLock(&NdisCoLock, &OldIrql);
    for (Entry = NdisCoVcList.Flink; Entry != &NdisCoVcList; Entry = Entry->Flink)
    {
        Vc = CONTAINING_RECORD(Entry, NDIS_CO_VC, ListEntry);
        if (Vc->Id == Id && !Vc->Deleting)
        {
            Context = NdisCoOwnerContext(Vc);
            Status = NDIS_STATUS_SUCCESS;
            break;
        }
    }
    KeReleaseSpinLock(&NdisCoLock, OldIrql);

    *ProtocolVcContext = Context;
    return Status;
}

static
BOOLEAN
NdisCoDuplicateName(
    _In_ PCUNICODE_STRING Source,
    _Out_ PUNICODE_STRING Copy)
{
    RtlZeroMemory(Copy, sizeof(*Copy));
    Copy->Buffer = ExAllocatePoolWithTag(NonPagedPool, Source->MaximumLength, NDIS_CO_TAG);
    if (!Copy->Buffer)
        return FALSE;

    RtlCopyMemory(Copy->Buffer, Source->Buffer, Source->MaximumLength);
    Copy->Length = Source->Length;
    Copy->MaximumLength = Source->MaximumLength;
    return TRUE;
}

/*
 * @implemented
 */
NDIS_STATUS
EXPORT
NdisCoAssignInstanceName(
    IN NDIS_HANDLE  NdisVcHandle,
    IN PNDIS_STRING  BaseInstanceName,
    OUT PNDIS_STRING  VcInstanceName)
{
    PNDIS_CO_VC Vc = NdisCoVcFromHandle(NdisVcHandle);
    WCHAR IndexBuffer[24];
    UNICODE_STRING Index, Name;
    BOOLEAN Assigned = FALSE;
    KIRQL OldIrql;

    if (!Vc)
        return NDIS_STATUS_FAILURE;

    if (!Vc->InstanceName.Buffer)
    {
        RtlInitEmptyUnicodeString(&Index, IndexBuffer, sizeof(IndexBuffer));
        if (!NT_SUCCESS(RtlInt64ToUnicodeString(Vc->Id, 10, &Index)) ||
            BaseInstanceName->Length > UNICODE_STRING_MAX_BYTES - Index.Length - 2 * sizeof(WCHAR))
        {
            return NDIS_STATUS_FAILURE;
        }

        Name.Length = 0;
        Name.MaximumLength = BaseInstanceName->Length + Index.Length + 2 * sizeof(WCHAR);
        Name.Buffer = ExAllocatePoolWithTag(NonPagedPool, Name.MaximumLength, NDIS_CO_TAG);
        if (!Name.Buffer)
            return NDIS_STATUS_RESOURCES;

        RtlZeroMemory(Name.Buffer, Name.MaximumLength);
        RtlAppendUnicodeStringToString(&Name, BaseInstanceName);
        RtlAppendUnicodeToString(&Name, L" ");
        RtlAppendUnicodeStringToString(&Name, &Index);

        KeAcquireSpinLock(&NdisCoLock, &OldIrql);
        if (!Vc->InstanceName.Buffer)
        {
            Vc->InstanceName = Name;
            Assigned = TRUE;
        }
        KeReleaseSpinLock(&NdisCoLock, OldIrql);
        if (!Assigned)
            ExFreePoolWithTag(Name.Buffer, NDIS_CO_TAG);
    }

    /* TODO: register the instance name with WMI */
    if (VcInstanceName && !NdisCoDuplicateName(&Vc->InstanceName, VcInstanceName))
        return NDIS_STATUS_RESOURCES;

    return NDIS_STATUS_SUCCESS;
}
