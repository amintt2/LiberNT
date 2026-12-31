/*
 * PROJECT:     LiberNT NDIS library
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Objects shared by connection-oriented clients, call managers and miniports
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#define NDIS_CO_TAG 'oCdN'

#define NDIS_CO_AF_SIGNATURE    'fAoC'
#define NDIS_CO_SAP_SIGNATURE   'pSoC'
#define NDIS_CO_VC_SIGNATURE    'cVoC'
#define NDIS_CO_PARTY_SIGNATURE 'aPoC'

typedef struct _NDIS_CO_FAMILY
{
    LIST_ENTRY ListEntry;
    LONG References;
    EX_RUNDOWN_REF Rundown;
    WORK_QUEUE_ITEM WorkItem;
    ULONGLONG Sequence;
    PLOGICAL_ADAPTER Adapter;
    PADAPTER_BINDING Binding;
    CO_ADDRESS_FAMILY AddressFamily;
    NDIS_CALL_MANAGER_CHARACTERISTICS Chars;
} NDIS_CO_FAMILY, *PNDIS_CO_FAMILY;

typedef struct _NDIS_CO_OBJECT
{
    ULONG Signature;
    LONG References;
} NDIS_CO_OBJECT, *PNDIS_CO_OBJECT;

typedef struct _NDIS_CO_AF
{
    NDIS_CO_OBJECT Object;
    PNDIS_CO_FAMILY Family;
    PADAPTER_BINDING ClientBinding;
    NDIS_HANDLE ClientContext;
    NDIS_HANDLE CallMgrContext;
    NDIS_CLIENT_CHARACTERISTICS Chars;
} NDIS_CO_AF, *PNDIS_CO_AF;

typedef struct _NDIS_CO_SAP
{
    NDIS_CO_OBJECT Object;
    PNDIS_CO_AF Af;
    PCO_SAP Sap;
    NDIS_HANDLE ClientContext;
    NDIS_HANDLE CallMgrContext;
} NDIS_CO_SAP, *PNDIS_CO_SAP;

typedef enum _NDIS_CO_VC_CREATOR
{
    NdisCoVcCreatedByClient,
    NdisCoVcCreatedByCallManager,
    NdisCoVcCreatedByMiniport
} NDIS_CO_VC_CREATOR;

typedef struct _NDIS_CO_VC
{
    NDIS_CO_OBJECT Object;
    LIST_ENTRY ListEntry;
    ULONGLONG Id;
    PLOGICAL_ADAPTER Adapter;
    PNDIS_CO_AF Af;
    PADAPTER_BINDING OwnerBinding;
    NDIS_CO_VC_CREATOR Creator;
    NDIS_HANDLE ClientContext;
    NDIS_HANDLE CallMgrContext;
    NDIS_HANDLE MiniportContext;
    BOOLEAN Active;
    BOOLEAN Activating;
    BOOLEAN Deactivating;
    BOOLEAN Deleting;
    UNICODE_STRING InstanceName;
} NDIS_CO_VC, *PNDIS_CO_VC;

typedef struct _NDIS_CO_PARTY
{
    NDIS_CO_OBJECT Object;
    PNDIS_CO_VC Vc;
    NDIS_HANDLE ClientContext;
    NDIS_HANDLE CallMgrContext;
} NDIS_CO_PARTY, *PNDIS_CO_PARTY;

PVOID NdisCoAllocateObject(_In_ ULONG Signature, _In_ SIZE_T Size);
PVOID NdisCoValidateHandle(_In_opt_ NDIS_HANDLE Handle, _In_ ULONG Signature);
VOID NdisCoReferenceObject(_Inout_ PNDIS_CO_OBJECT Object);
VOID NdisCoDereferenceObject(_Inout_ PNDIS_CO_OBJECT Object);

#define NdisCoAfFromHandle(Handle)    ((PNDIS_CO_AF)NdisCoValidateHandle(Handle, NDIS_CO_AF_SIGNATURE))
#define NdisCoSapFromHandle(Handle)   ((PNDIS_CO_SAP)NdisCoValidateHandle(Handle, NDIS_CO_SAP_SIGNATURE))
#define NdisCoVcFromHandle(Handle)    ((PNDIS_CO_VC)NdisCoValidateHandle(Handle, NDIS_CO_VC_SIGNATURE))
#define NdisCoPartyFromHandle(Handle) ((PNDIS_CO_PARTY)NdisCoValidateHandle(Handle, NDIS_CO_PARTY_SIGNATURE))

PNDIS_CO_FAMILY NdisCoFindFamily(_In_ PLOGICAL_ADAPTER Adapter, _In_ PCO_ADDRESS_FAMILY AddressFamily);
VOID NdisCoDereferenceFamily(_Inout_ PNDIS_CO_FAMILY Family);
NDIS_STATUS NdisCoRegisterFamily(_In_ PLOGICAL_ADAPTER Adapter, _In_opt_ PADAPTER_BINDING Binding, _In_ PCO_ADDRESS_FAMILY AddressFamily,
                                 _In_ PNDIS_CALL_MANAGER_CHARACTERISTICS Characteristics, _In_ UINT CharacteristicsSize);

NDIS_STATUS NdisCoBeginActivate(_Inout_ PNDIS_CO_VC Vc);
VOID NdisCoEndActivate(_Inout_ PNDIS_CO_VC Vc, _In_ NDIS_STATUS Status);
NDIS_STATUS NdisCoBeginDeactivate(_Inout_ PNDIS_CO_VC Vc);
VOID NdisCoEndDeactivate(_Inout_ PNDIS_CO_VC Vc, _In_ NDIS_STATUS Status);
NDIS_STATUS NdisCoDeleteCircuit(_In_ NDIS_HANDLE NdisVcHandle, _In_ BOOLEAN ByMiniport);
NDIS_STATUS NdisCoCreateSharedCircuit(_In_ PNDIS_CO_AF Af, _In_ NDIS_CO_VC_CREATOR Creator, _In_ NDIS_HANDLE CreatorContext,
                                      _Out_ PNDIS_HANDLE NdisVcHandle);
NDIS_STATUS NdisCoForwardRequest(_In_ BOOLEAN ToClient, _In_ NDIS_HANDLE NdisAfHandle, _In_opt_ NDIS_HANDLE NdisVcHandle,
                                 _In_opt_ NDIS_HANDLE NdisPartyHandle, _Inout_ PNDIS_REQUEST NdisRequest);

VOID NdisCoBindingOpened(_Inout_ PADAPTER_BINDING Binding);
VOID NdisCoBindingClosing(_In_ PADAPTER_BINDING Binding);
VOID NdisCoAdapterStopping(_In_ PLOGICAL_ADAPTER Adapter);
BOOLEAN NdisCoIsAdapter(_In_ PLOGICAL_ADAPTER Adapter);
