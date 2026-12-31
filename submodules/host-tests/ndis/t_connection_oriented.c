/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Drive a client, a call manager and a miniport through the connection-oriented NDIS services
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "drivers/network/ndis/ndis/co.c"
#include "drivers/network/ndis/ndis/cl.c"
#include "drivers/network/ndis/ndis/cm.c"
#include <hostrt.h>

#define CTX(Value) ((NDIS_HANDLE)(ULONG_PTR)(Value))

enum { CM_BINDING = 0x100, CM_AF, CM_SAP, CM_VC, CM_PARTY, CL_BINDING = 0x200, CL_AF, CL_SAP, CL_VC, CL_PARTY, MP_ADAPTER = 0x300, MP_VC };

static char Trace[4096];
static NDIS_STATUS NextStatus = NDIS_STATUS_SUCCESS, MiniportStatus = NDIS_STATUS_SUCCESS;
static NDIS_HANDLE SeenAf, SeenSap, SeenVc, SeenParty, CompletedHandle;
static CO_CALL_PARAMETERS Params;
static CO_SAP Sap;
static UINT ReceiveReferences;
static ULONG Returned;

static void Note(const char *Name, NDIS_HANDLE Context)
{
    size_t Length = strlen(Trace);

    snprintf(Trace + Length, sizeof(Trace) - Length, "%s(%lx) ", Name, (unsigned long)(ULONG_PTR)Context);
}

static void Expect(const char *Expected, int Line)
{
    HOST_CHECK_MSG(strcmp(Trace, Expected) == 0, "line %d: expected \"%s\", got \"%s\"", Line, Expected, Trace);
    Trace[0] = 0;
}
#define EXPECT(Text) Expect(Text, __LINE__)

VOID NTAPI MiniRequestComplete(IN NDIS_HANDLE Adapter, IN NDIS_STATUS Status) { (void)Adapter; (void)Status; Note("MiniRequestComplete", NULL); }

NTSTATUS NTAPI RtlInt64ToUnicodeString(ULONGLONG Value, ULONG Base, PUNICODE_STRING String)
{
    char Digits[24];
    int i, Length = snprintf(Digits, sizeof(Digits), "%llu", (unsigned long long)Value);

    HOST_CHECK(Base == 10 && String->MaximumLength >= (Length + 1) * sizeof(WCHAR));
    for (i = 0; i <= Length; i++)
        String->Buffer[i] = Digits[i];
    String->Length = Length * sizeof(WCHAR);
    return STATUS_SUCCESS;
}

static NDIS_STATUS NTAPI CmCreateVc(NDIS_HANDLE Af, NDIS_HANDLE Vc, PNDIS_HANDLE Context) { Note("CmCreateVc", Af); SeenVc = Vc; *Context = CTX(CM_VC); return NextStatus; }
static NDIS_STATUS NTAPI CmDeleteVc(NDIS_HANDLE Vc) { Note("CmDeleteVc", Vc); return NDIS_STATUS_SUCCESS; }
static NDIS_STATUS NTAPI CmOpenAf(NDIS_HANDLE Binding, PCO_ADDRESS_FAMILY Family, NDIS_HANDLE Af, PNDIS_HANDLE Context)
{
    HOST_CHECK(Family->AddressFamily == CO_ADDRESS_FAMILY_Q2931);
    Note("CmOpenAf", Binding); SeenAf = Af; *Context = CTX(CM_AF); return NextStatus;
}
static NDIS_STATUS NTAPI CmCloseAf(NDIS_HANDLE Af) { Note("CmCloseAf", Af); return NextStatus; }
static NDIS_STATUS NTAPI CmRegisterSap(NDIS_HANDLE Af, PCO_SAP S, NDIS_HANDLE Handle, PNDIS_HANDLE Context) { HOST_CHECK(S == &Sap); Note("CmRegisterSap", Af); SeenSap = Handle; *Context = CTX(CM_SAP); return NextStatus; }
static NDIS_STATUS NTAPI CmDeregisterSap(NDIS_HANDLE S) { Note("CmDeregisterSap", S); return NextStatus; }
static NDIS_STATUS NTAPI CmMakeCall(NDIS_HANDLE Vc, PCO_CALL_PARAMETERS P, NDIS_HANDLE Party, PNDIS_HANDLE Context) { HOST_CHECK(P == &Params); Note("CmMakeCall", Vc); SeenParty = Party; if (Context) *Context = CTX(CM_PARTY); return NextStatus; }
static NDIS_STATUS NTAPI CmCloseCall(NDIS_HANDLE Vc, NDIS_HANDLE Party, PVOID Data, UINT Size) { (void)Data; HOST_CHECK(Size == 7); Note("CmCloseCall", Vc); Note("party", Party); return NextStatus; }
static VOID NTAPI CmIncomingCallComplete(NDIS_STATUS Status, NDIS_HANDLE Vc, PCO_CALL_PARAMETERS P) { (void)P; HOST_CHECK(Status == NDIS_STATUS_SUCCESS); Note("CmIncomingCallComplete", Vc); }
static NDIS_STATUS NTAPI CmAddParty(NDIS_HANDLE Vc, PCO_CALL_PARAMETERS P, NDIS_HANDLE Party, PNDIS_HANDLE Context) { (void)P; Note("CmAddParty", Vc); SeenParty = Party; *Context = CTX(CM_PARTY); return NextStatus; }
static NDIS_STATUS NTAPI CmDropParty(NDIS_HANDLE Party, PVOID Data, UINT Size) { (void)Data; (void)Size; Note("CmDropParty", Party); return NextStatus; }
static VOID NTAPI CmActivateComplete(NDIS_STATUS Status, NDIS_HANDLE Vc, PCO_CALL_PARAMETERS P) { (void)Status; (void)P; Note("CmActivateComplete", Vc); }
static VOID NTAPI CmDeactivateComplete(NDIS_STATUS Status, NDIS_HANDLE Vc) { (void)Status; Note("CmDeactivateComplete", Vc); }
static NDIS_STATUS NTAPI CmModifyQoS(NDIS_HANDLE Vc, PCO_CALL_PARAMETERS P) { (void)P; Note("CmModifyQoS", Vc); return NextStatus; }
static NDIS_STATUS NTAPI CmRequest(NDIS_HANDLE Af, NDIS_HANDLE Vc, NDIS_HANDLE Party, PNDIS_REQUEST R) { (void)Party; (void)R; Note("CmRequest", Af); Note("vc", Vc); return NextStatus; }
static VOID NTAPI CmRequestComplete(NDIS_STATUS Status, NDIS_HANDLE Af, NDIS_HANDLE Vc, NDIS_HANDLE Party, PNDIS_REQUEST R) { (void)Status; (void)Vc; (void)Party; (void)R; Note("CmRequestComplete", Af); }

static NDIS_STATUS NTAPI ClCreateVc(NDIS_HANDLE Af, NDIS_HANDLE Vc, PNDIS_HANDLE Context) { Note("ClCreateVc", Af); SeenVc = Vc; *Context = CTX(CL_VC); return NextStatus; }
static NDIS_STATUS NTAPI ClDeleteVc(NDIS_HANDLE Vc) { Note("ClDeleteVc", Vc); return NDIS_STATUS_SUCCESS; }
static NDIS_STATUS NTAPI ClRequest(NDIS_HANDLE Af, NDIS_HANDLE Vc, NDIS_HANDLE Party, PNDIS_REQUEST R) { (void)Vc; (void)Party; (void)R; Note("ClRequest", Af); return NextStatus; }
static VOID NTAPI ClRequestComplete(NDIS_STATUS Status, NDIS_HANDLE Af, NDIS_HANDLE Vc, NDIS_HANDLE Party, PNDIS_REQUEST R) { (void)Status; (void)Party; (void)R; Note("ClRequestComplete", Af); Note("vc", Vc); }
static VOID NTAPI ClOpenAfComplete(NDIS_STATUS Status, NDIS_HANDLE Af, NDIS_HANDLE Handle) { (void)Status; Note("ClOpenAfComplete", Af); CompletedHandle = Handle; }
static VOID NTAPI ClCloseAfComplete(NDIS_STATUS Status, NDIS_HANDLE Af) { (void)Status; Note("ClCloseAfComplete", Af); }
static VOID NTAPI ClRegisterSapComplete(NDIS_STATUS Status, NDIS_HANDLE S, PCO_SAP P, NDIS_HANDLE Handle) { (void)Status; HOST_CHECK(P == &Sap); Note("ClRegisterSapComplete", S); CompletedHandle = Handle; }
static VOID NTAPI ClDeregisterSapComplete(NDIS_STATUS Status, NDIS_HANDLE S) { (void)Status; Note("ClDeregisterSapComplete", S); }
static VOID NTAPI ClMakeCallComplete(NDIS_STATUS Status, NDIS_HANDLE Vc, NDIS_HANDLE Party, PCO_CALL_PARAMETERS P) { (void)Status; (void)P; Note("ClMakeCallComplete", Vc); CompletedHandle = Party; }
static VOID NTAPI ClModifyComplete(NDIS_STATUS Status, NDIS_HANDLE Vc, PCO_CALL_PARAMETERS P) { (void)Status; (void)P; Note("ClModifyComplete", Vc); }
static VOID NTAPI ClCloseCallComplete(NDIS_STATUS Status, NDIS_HANDLE Vc, NDIS_HANDLE Party) { (void)Status; Note("ClCloseCallComplete", Vc); Note("party", Party); }
static VOID NTAPI ClAddPartyComplete(NDIS_STATUS Status, NDIS_HANDLE Party, NDIS_HANDLE Handle, PCO_CALL_PARAMETERS P) { (void)Status; (void)P; Note("ClAddPartyComplete", Party); CompletedHandle = Handle; }
static VOID NTAPI ClDropPartyComplete(NDIS_STATUS Status, NDIS_HANDLE Party) { (void)Status; Note("ClDropPartyComplete", Party); }
static NDIS_STATUS NTAPI ClIncomingCall(NDIS_HANDLE S, NDIS_HANDLE Vc, PCO_CALL_PARAMETERS P) { (void)P; Note("ClIncomingCall", S); Note("vc", Vc); return NextStatus; }
static VOID NTAPI ClIncomingQoS(NDIS_HANDLE Vc, PCO_CALL_PARAMETERS P) { (void)P; Note("ClIncomingQoS", Vc); }
static VOID NTAPI ClIncomingClose(NDIS_STATUS Status, NDIS_HANDLE Vc, PVOID Data, UINT Size) { (void)Status; (void)Data; (void)Size; Note("ClIncomingClose", Vc); }
static VOID NTAPI ClIncomingDrop(NDIS_STATUS Status, NDIS_HANDLE Party, PVOID Data, UINT Size) { (void)Status; (void)Data; (void)Size; Note("ClIncomingDrop", Party); }
static VOID NTAPI ClConnected(NDIS_HANDLE Vc) { Note("ClConnected", Vc); }

static NDIS_STATUS NTAPI MpCreateVc(NDIS_HANDLE Adapter, NDIS_HANDLE Vc, PNDIS_HANDLE Context) { (void)Vc; Note("MpCreateVc", Adapter); *Context = CTX(MP_VC); return MiniportStatus; }
static NDIS_STATUS NTAPI MpDeleteVc(NDIS_HANDLE Vc) { Note("MpDeleteVc", Vc); return MiniportStatus; }
static NDIS_STATUS NTAPI MpActivateVc(NDIS_HANDLE Vc, PCO_CALL_PARAMETERS P) { (void)P; Note("MpActivateVc", Vc); return MiniportStatus; }
static NDIS_STATUS NTAPI MpDeactivateVc(NDIS_HANDLE Vc) { Note("MpDeactivateVc", Vc); return MiniportStatus; }
static VOID NTAPI MpSend(NDIS_HANDLE Vc, PPNDIS_PACKET Packets, UINT Count) { (void)Packets; Note("MpSend", Vc); Note("count", CTX(Count)); }
static NDIS_STATUS NTAPI MpRequest(NDIS_HANDLE Adapter, NDIS_HANDLE Vc, PNDIS_REQUEST R) { (void)Adapter; (void)R; Note("MpRequest", Vc); return MiniportStatus; }
static VOID NTAPI MpReturn(NDIS_HANDLE Adapter, PNDIS_PACKET Packet) { (void)Packet; HOST_CHECK(Adapter == CTX(MP_ADAPTER)); Returned++; }

static VOID NTAPI PrNotify(NDIS_HANDLE Binding, PCO_ADDRESS_FAMILY Family) { HOST_CHECK(KeGetCurrentIrql() == PASSIVE_LEVEL && Family->AddressFamily == CO_ADDRESS_FAMILY_Q2931); Note("Notify", Binding); }
static VOID NTAPI PrSendComplete(NDIS_STATUS Status, NDIS_HANDLE Vc, PNDIS_PACKET Packet) { (void)Packet; Note(Status == NDIS_STATUS_SUCCESS ? "Sent" : "SendFailed", Vc); }
static VOID NTAPI PrStatus(NDIS_HANDLE Binding, NDIS_HANDLE Vc, NDIS_STATUS Status, PVOID Buffer, UINT Size) { (void)Status; (void)Buffer; (void)Size; Note("Status", Binding); Note("vc", Vc); }
static UINT NTAPI PrReceive(NDIS_HANDLE Binding, NDIS_HANDLE Vc, PNDIS_PACKET Packet) { (void)Packet; Note("Receive", Binding); Note("vc", Vc); return ReceiveReferences; }
static VOID NTAPI PrReceiveComplete(NDIS_HANDLE Binding) { Note("ReceiveComplete", Binding); }
static VOID NTAPI PrRequestComplete(NDIS_HANDLE Binding, PNDIS_REQUEST R, NDIS_STATUS Status) { (void)R; (void)Status; Note("RequestComplete", Binding); }

static NDIS_CALL_MANAGER_CHARACTERISTICS CmChars = { 5, 0, 0, 0, CmCreateVc, CmDeleteVc, CmOpenAf, CmCloseAf, CmRegisterSap, CmDeregisterSap, CmMakeCall,
    CmCloseCall, CmIncomingCallComplete, CmAddParty, CmDropParty, CmActivateComplete, CmDeactivateComplete, CmModifyQoS, CmRequest, CmRequestComplete };
static NDIS_CLIENT_CHARACTERISTICS ClChars = { 5, 0, 0, 0, ClCreateVc, ClDeleteVc, ClRequest, ClRequestComplete, ClOpenAfComplete, ClCloseAfComplete,
    ClRegisterSapComplete, ClDeregisterSapComplete, ClMakeCallComplete, ClModifyComplete, ClCloseCallComplete, ClAddPartyComplete, ClDropPartyComplete,
    ClIncomingCall, ClIncomingQoS, ClIncomingClose, ClIncomingDrop, ClConnected };

static LOGICAL_ADAPTER Adapter;
static NDIS_M_DRIVER_BLOCK Driver;
static PROTOCOL_BINDING Protocol;
static ADAPTER_BINDING CallManager, Client;
static CO_ADDRESS_FAMILY Family = { CO_ADDRESS_FAMILY_Q2931, 3, 1 };

static void Bind(PADAPTER_BINDING Binding, ULONG_PTR Context)
{
    memset(Binding, 0, sizeof(*Binding));
    Binding->Adapter = &Adapter;
    Binding->ProtocolBinding = &Protocol;
    Binding->NdisOpenBlock.ProtocolBindingContext = CTX(Context);
    ExInitializeRundownProtection(&Binding->RundownRef);
    InsertTailList(&Adapter.ProtocolListHead, &Binding->AdapterListEntry);
    NdisCoBindingOpened(Binding);
}

static void Unbind(PADAPTER_BINDING Binding)
{
    Binding->Closing = TRUE;
    RemoveEntryList(&Binding->AdapterListEntry);
    HOST_CHECK_MSG((Binding->RundownRef.Count & ~(ULONG_PTR)1) == 0, "a binding is still referenced");
    NdisCoBindingClosing(Binding);
}

static NDIS_HANDLE OpenAf(void)
{
    NDIS_HANDLE Af = NULL;

    NextStatus = NDIS_STATUS_SUCCESS;
    HOST_CHECK(NdisClOpenAddressFamily(&Client, &Family, CTX(CL_AF), &ClChars, sizeof(ClChars), &Af) == NDIS_STATUS_SUCCESS && Af == SeenAf && Af != NULL);
    return Af;
}

static void TestFamilies(void)
{
    CO_ADDRESS_FAMILY Other = { CO_ADDRESS_FAMILY_L2TP, 1, 0 };
    NDIS_HANDLE Af;

    Bind(&CallManager, CM_BINDING);
    Bind(&Client, CL_BINDING);
    HostRunWorkItems();
    EXPECT("");

    HOST_CHECK(NdisCmRegisterAddressFamily(&CallManager, &Family, &CmChars, sizeof(CmChars) - 1) == NDIS_STATUS_BAD_CHARACTERISTICS);
    HOST_CHECK(NdisCmRegisterAddressFamily(&CallManager, &Family, &CmChars, sizeof(CmChars)) == NDIS_STATUS_SUCCESS);
    HOST_CHECK_MSG(NdisCmRegisterAddressFamily(&CallManager, &Family, &CmChars, sizeof(CmChars)) == NDIS_STATUS_FAILURE, "an address family was registered twice");
    HostRunWorkItems();
    EXPECT("Notify(100) Notify(200) ");

    Unbind(&Client);
    Bind(&Client, CL_BINDING);
    HostRunWorkItems();
    EXPECT("Notify(200) ");

    HOST_CHECK(NdisClOpenAddressFamily(&Client, &Other, CTX(CL_AF), &ClChars, sizeof(ClChars), &Af) == NDIS_STATUS_FAILURE && Af == NULL);
    EXPECT("");

    Af = OpenAf();
    EXPECT("CmOpenAf(100) ");
    HOST_CHECK(NdisClCloseAddressFamily(Af) == NDIS_STATUS_SUCCESS);
    EXPECT("CmCloseAf(101) ");

    NextStatus = NDIS_STATUS_PENDING;
    HOST_CHECK(NdisClOpenAddressFamily(&Client, &Family, CTX(CL_AF), &ClChars, sizeof(ClChars), &Af) == NDIS_STATUS_PENDING);
    NdisCmOpenAddressFamilyComplete(NDIS_STATUS_SUCCESS, SeenAf, CTX(CM_AF));
    HOST_CHECK(CompletedHandle == SeenAf);
    HOST_CHECK(NdisClCloseAddressFamily(SeenAf) == NDIS_STATUS_PENDING);
    NdisCmCloseAddressFamilyComplete(NDIS_STATUS_SUCCESS, SeenAf);
    EXPECT("CmOpenAf(100) ClOpenAfComplete(201) CmCloseAf(101) ClCloseAfComplete(201) ");

    HOST_CHECK(NdisClOpenAddressFamily(&Client, &Family, CTX(CL_AF), &ClChars, sizeof(ClChars), &Af) == NDIS_STATUS_PENDING);
    NdisCmOpenAddressFamilyComplete(NDIS_STATUS_RESOURCES, SeenAf, NULL);
    HOST_CHECK(CompletedHandle == NULL);
    EXPECT("CmOpenAf(100) ClOpenAfComplete(201) ");
    NextStatus = NDIS_STATUS_RESOURCES;
    HOST_CHECK(NdisClOpenAddressFamily(&Client, &Family, CTX(CL_AF), &ClChars, sizeof(ClChars), &Af) == NDIS_STATUS_RESOURCES && Af == NULL);
    EXPECT("CmOpenAf(100) ");
    NextStatus = NDIS_STATUS_SUCCESS;
}

static void TestOutgoingCall(void)
{
    NDIS_HANDLE Af = OpenAf(), Vc, Party, Second;
    struct { VAR_STRING Header; WCHAR Text[17]; } Id;
    UNICODE_STRING Name, Again, Base = RTL_CONSTANT_STRING(L"Circuit");
    UNICODE_STRING Text;
    NDIS_HANDLE Context;
    NDIS_PACKET Packet;
    PNDIS_PACKET Packets[2] = { &Packet, &Packet };

    memset(&Packet, 0, sizeof(Packet));
    Trace[0] = 0;

    MiniportStatus = NDIS_STATUS_RESOURCES;
    HOST_CHECK(NdisCoCreateVc(&Client, Af, CTX(CL_VC), &Vc) == NDIS_STATUS_RESOURCES && Vc == NULL);
    EXPECT("MpCreateVc(300) ");
    MiniportStatus = NDIS_STATUS_SUCCESS;
    NextStatus = NDIS_STATUS_FAILURE;
    HOST_CHECK(NdisCoCreateVc(&Client, Af, CTX(CL_VC), &Vc) == NDIS_STATUS_FAILURE && Vc == NULL);
    EXPECT("MpCreateVc(300) CmCreateVc(101) MpDeleteVc(301) ");
    NextStatus = NDIS_STATUS_SUCCESS;
    HOST_CHECK(NdisCoCreateVc(&Client, Af, CTX(CL_VC), &Vc) == NDIS_STATUS_SUCCESS && Vc == SeenVc);
    EXPECT("MpCreateVc(300) CmCreateVc(101) ");

    NdisCoSendPackets(Vc, Packets, 1);
    EXPECT("SendFailed(203) ");

    NextStatus = NDIS_STATUS_PENDING;
    HOST_CHECK(NdisClMakeCall(Vc, &Params, CTX(CL_PARTY), &Party) == NDIS_STATUS_PENDING);
    MiniportStatus = NDIS_STATUS_PENDING;
    HOST_CHECK(NdisCmActivateVc(Vc, &Params) == NDIS_STATUS_PENDING);
    HOST_CHECK(NdisCoDeleteVc(Vc) == NDIS_STATUS_NOT_ACCEPTED);
    NdisMCoActivateVcComplete(NDIS_STATUS_SUCCESS, Vc, &Params);
    NdisCmMakeCallComplete(NDIS_STATUS_SUCCESS, Vc, SeenParty, CTX(CM_PARTY), &Params);
    Party = CompletedHandle;
    HOST_CHECK(Party == SeenParty && Party != NULL);
    EXPECT("CmMakeCall(103) MpActivateVc(301) CmActivateComplete(103) ClMakeCallComplete(203) ");

    HOST_CHECK(NdisClAddParty(Vc, CTX(CL_PARTY), &Params, &Second) == NDIS_STATUS_PENDING);
    NdisCmAddPartyComplete(NDIS_STATUS_SUCCESS, SeenParty, CTX(CM_PARTY), &Params);
    Second = CompletedHandle;
    NdisCmDispatchIncomingDropParty(NDIS_STATUS_SUCCESS, Second, NULL, 0);
    HOST_CHECK(NdisClDropParty(Second, NULL, 0) == NDIS_STATUS_PENDING);
    NdisCmDropPartyComplete(NDIS_STATUS_SUCCESS, Second);
    EXPECT("CmAddParty(103) ClAddPartyComplete(204) ClIncomingDrop(204) CmDropParty(104) ClDropPartyComplete(204) ");

    HOST_CHECK(NdisClModifyCallQoS(Vc, &Params) == NDIS_STATUS_PENDING);
    NdisCmModifyCallQoSComplete(NDIS_STATUS_SUCCESS, Vc, &Params);
    EXPECT("CmModifyQoS(103) ClModifyComplete(203) ");

    NdisCoSendPackets(Vc, Packets, 2);
    NdisMCoSendComplete(NDIS_STATUS_SUCCESS, Vc, &Packet);
    EXPECT("MpSend(301) count(2) Sent(203) ");

    Id.Header.ulTotalSize = sizeof(VAR_STRING);
    HOST_CHECK(NdisCoGetTapiCallId(Vc, &Id.Header) == NDIS_STATUS_BUFFER_TOO_SHORT && Id.Header.ulNeededSize == sizeof(VAR_STRING) + sizeof(Id.Text));
    Id.Header.ulTotalSize = sizeof(Id);
    HOST_CHECK(NdisCoGetTapiCallId(Vc, &Id.Header) == NDIS_STATUS_SUCCESS && Id.Header.ulStringFormat == STRINGFORMAT_UNICODE);
    HOST_CHECK(NdisCoGetTapiCallId(Af, &Id.Header) == NDIS_STATUS_INVALID_DATA);
    Text.Buffer = (PWSTR)((PUCHAR)&Id + Id.Header.ulStringOffset);
    Text.Length = Text.MaximumLength = (USHORT)Id.Header.ulStringSize;
    HOST_CHECK(NdisClGetProtocolVcContextFromTapiCallId(Text, &Context) == NDIS_STATUS_SUCCESS && Context == CTX(CL_VC));

    HOST_CHECK(NdisCoAssignInstanceName(Vc, &Base, &Name) == NDIS_STATUS_SUCCESS && Name.Length > Base.Length && memcmp(Name.Buffer, Base.Buffer, Base.Length) == 0);
    HOST_CHECK(NdisCoAssignInstanceName(Vc, &Text, &Again) == NDIS_STATUS_SUCCESS && Again.Length == Name.Length && memcmp(Again.Buffer, Name.Buffer, Name.Length) == 0);
    ExFreePool(Name.Buffer);
    ExFreePool(Again.Buffer);

    HOST_CHECK(NdisClCloseCall(Vc, Party, NULL, 7) == NDIS_STATUS_PENDING);
    HOST_CHECK(NdisCmDeactivateVc(Vc) == NDIS_STATUS_PENDING);
    HOST_CHECK(NdisCoDeleteVc(Vc) == NDIS_STATUS_CLOSING);
    NdisMCoDeactivateVcComplete(NDIS_STATUS_SUCCESS, Vc);
    NdisCmCloseCallComplete(NDIS_STATUS_SUCCESS, Vc, Party);
    EXPECT("CmCloseCall(103) party(104) MpDeactivateVc(301) CmDeactivateComplete(103) ClCloseCallComplete(203) party(204) ");

    MiniportStatus = NextStatus = NDIS_STATUS_SUCCESS;
    HOST_CHECK(NdisCoDeleteVc(Vc) == NDIS_STATUS_SUCCESS);
    HOST_CHECK(NdisClGetProtocolVcContextFromTapiCallId(Text, &Context) == NDIS_STATUS_FAILURE);
    HOST_CHECK(NdisClCloseAddressFamily(Af) == NDIS_STATUS_SUCCESS);
    EXPECT("MpDeleteVc(301) CmDeleteVc(103) CmCloseAf(101) ");
}

static void TestIncomingCall(void)
{
    NDIS_HANDLE Af = OpenAf(), Vc, SapHandle, Own;
    NDIS_PACKET Packet;
    PNDIS_PACKET Packets[1] = { &Packet };
    UCHAR Memory[sizeof(NDIS_PACKET) + sizeof(NDIS_PACKET_OOB_DATA)];
    PNDIS_PACKET Received = (PNDIS_PACKET)Memory;

    (void)Packets;
    Trace[0] = 0;
    HOST_CHECK(NdisClRegisterSap(Af, CTX(CL_SAP), &Sap, &SapHandle) == NDIS_STATUS_SUCCESS && SapHandle == SeenSap);
    HOST_CHECK(NdisCoCreateVc(&CallManager, Af, CTX(CM_VC), &Vc) == NDIS_STATUS_SUCCESS && Vc == SeenVc);
    HOST_CHECK(NdisCmActivateVc(Vc, &Params) == NDIS_STATUS_SUCCESS);
    NextStatus = NDIS_STATUS_PENDING;
    HOST_CHECK(NdisCmDispatchIncomingCall(SapHandle, Vc, &Params) == NDIS_STATUS_PENDING);
    NdisClIncomingCallComplete(NDIS_STATUS_SUCCESS, Vc, &Params);
    NdisCmDispatchCallConnected(Vc);
    NdisCmDispatchIncomingCallQoSChange(Vc, &Params);
    EXPECT("CmRegisterSap(101) MpCreateVc(300) ClCreateVc(201) MpActivateVc(301) ClIncomingCall(202) vc(203) CmIncomingCallComplete(103) ClConnected(203) ClIncomingQoS(203) ");

    memset(Memory, 0, sizeof(Memory));
    Received->Private.NdisPacketOobOffset = sizeof(NDIS_PACKET);
    Packets[0] = Received;
    NDIS_SET_PACKET_STATUS(Received, NDIS_STATUS_SUCCESS);
    ReceiveReferences = 0;
    NdisMCoIndicateReceivePacket(Vc, Packets, 1);
    HOST_CHECK_MSG(Returned == 1, "a packet nobody keeps was not returned to the miniport");
    ReceiveReferences = 2;
    NdisMCoIndicateReceivePacket(Vc, Packets, 1);
    HOST_CHECK(Returned == 1 && MINI_PACKET_REFERENCE_COUNT(Received) == 2 && !MINI_PACKET_INDICATION_ACTIVE(Received));
    HOST_CHECK(Received->Reserved[1] == (ULONG_PTR)&Adapter);
    ReceiveReferences = 0;
    NDIS_SET_PACKET_STATUS(Received, NDIS_STATUS_RESOURCES);
    NdisMCoIndicateReceivePacket(Vc, Packets, 1);
    HOST_CHECK_MSG(Returned == 1, "a packet the miniport kept was returned to it");
    EXPECT("Receive(200) vc(203) Receive(200) vc(203) Receive(200) vc(203) ");

    NdisMCoReceiveComplete(&Adapter);
    NdisMCoIndicateStatus(&Adapter, Vc, NDIS_STATUS_MEDIA_CONNECT, NULL, 0);
    NdisMCoIndicateStatus(&Adapter, NULL, NDIS_STATUS_MEDIA_CONNECT, NULL, 0);
    EXPECT("ReceiveComplete(100) ReceiveComplete(200) Status(200) vc(203) Status(100) vc(0) Status(200) vc(0) ");

    NdisCmDispatchIncomingCloseCall(NDIS_STATUS_SUCCESS, Vc, NULL, 0);
    HOST_CHECK(NdisCmDeactivateVc(Vc) == NDIS_STATUS_SUCCESS);
    HOST_CHECK(NdisCmDeactivateVc(Vc) == NDIS_STATUS_VC_NOT_ACTIVATED);
    HOST_CHECK(NdisMCmDeleteVc(Vc) == NDIS_STATUS_FAILURE);
    HOST_CHECK(NdisCoDeleteVc(Vc) == NDIS_STATUS_SUCCESS);
    EXPECT("ClIncomingClose(203) MpDeactivateVc(301) MpDeleteVc(301) ClDeleteVc(203) ");

    HOST_CHECK(NdisClDeregisterSap(SapHandle) == NDIS_STATUS_PENDING);
    NdisCmDeregisterSapComplete(NDIS_STATUS_SUCCESS, SapHandle);
    HOST_CHECK(NdisClRegisterSap(Af, CTX(CL_SAP), &Sap, &SapHandle) == NDIS_STATUS_PENDING);
    NdisCmRegisterSapComplete(NDIS_STATUS_FAILURE, SeenSap, NULL);
    HOST_CHECK(CompletedHandle == NULL);
    EXPECT("CmDeregisterSap(102) ClDeregisterSapComplete(202) CmRegisterSap(101) ClRegisterSapComplete(202) ");

    HOST_CHECK(NdisCoCreateVc(&CallManager, NULL, CTX(CM_VC), &Own) == NDIS_STATUS_SUCCESS);
    MiniportStatus = NDIS_STATUS_PENDING;
    HOST_CHECK(NdisCmActivateVc(Own, &Params) == NDIS_STATUS_PENDING);
    NdisMCoActivateVcComplete(NDIS_STATUS_FAILURE, Own, &Params);
    MiniportStatus = NDIS_STATUS_SUCCESS;
    NdisMCoIndicateStatus(&Adapter, Own, NDIS_STATUS_MEDIA_CONNECT, NULL, 0);
    HOST_CHECK(NdisCoDeleteVc(Own) == NDIS_STATUS_SUCCESS);
    EXPECT("MpCreateVc(300) MpActivateVc(301) CmActivateComplete(103) Status(100) vc(103) MpDeleteVc(301) ");

    NextStatus = NDIS_STATUS_SUCCESS;
    HOST_CHECK(NdisClCloseAddressFamily(Af) == NDIS_STATUS_SUCCESS);
    Trace[0] = 0;
}

static void TestRequests(void)
{
    NDIS_HANDLE Af = OpenAf(), Vc;
    NDIS_REQUEST Request;

    HOST_CHECK(NdisCoCreateVc(&Client, Af, CTX(CL_VC), &Vc) == NDIS_STATUS_SUCCESS);
    Trace[0] = 0;
    memset(&Request, 0xCC, sizeof(Request));
    NextStatus = MiniportStatus = NDIS_STATUS_PENDING;

    HOST_CHECK(NdisCoRequest(&Client, Af, Vc, NULL, &Request) == NDIS_STATUS_PENDING);
    NdisCoRequestComplete(NDIS_STATUS_SUCCESS, Af, Vc, NULL, &Request);
    EXPECT("CmRequest(101) vc(103) ClRequestComplete(201) vc(203) ");

    HOST_CHECK(NdisCoRequest(&CallManager, Af, NULL, NULL, &Request) == NDIS_STATUS_PENDING);
    NdisCoRequestComplete(NDIS_STATUS_SUCCESS, Af, NULL, NULL, &Request);
    EXPECT("ClRequest(201) CmRequestComplete(101) ");

    HOST_CHECK(NdisCoRequest(&Client, NULL, Vc, NULL, &Request) == NDIS_STATUS_PENDING);
    NdisMCoRequestComplete(NDIS_STATUS_SUCCESS, &Adapter, &Request);
    EXPECT("MpRequest(301) RequestComplete(200) ");

    HOST_CHECK(NdisCoRequest(&Client, Vc, NULL, NULL, &Request) == NDIS_STATUS_FAILURE);
    memset(&Request, 0, sizeof(Request));
    NdisMCoRequestComplete(NDIS_STATUS_SUCCESS, &Adapter, &Request);
    EXPECT("MiniRequestComplete(0) ");

    NextStatus = MiniportStatus = NDIS_STATUS_SUCCESS;
    HOST_CHECK(NdisCoDeleteVc(Vc) == NDIS_STATUS_SUCCESS);
    HOST_CHECK(NdisClCloseAddressFamily(Af) == NDIS_STATUS_SUCCESS);
    Trace[0] = 0;
}

static void TestLostCallManager(void)
{
    NDIS_HANDLE Af = OpenAf(), Vc, None;

    HOST_CHECK(NdisCoCreateVc(&Client, Af, CTX(CL_VC), &Vc) == NDIS_STATUS_SUCCESS);
    Trace[0] = 0;
    Unbind(&CallManager);
    HOST_CHECK(NdisClMakeCall(Vc, &Params, NULL, NULL) == NDIS_STATUS_CLOSING);
    HOST_CHECK(NdisClOpenAddressFamily(&Client, &Family, CTX(CL_AF), &ClChars, sizeof(ClChars), &None) == NDIS_STATUS_FAILURE);
    HOST_CHECK(NdisCoDeleteVc(Vc) == NDIS_STATUS_SUCCESS);
    HOST_CHECK(NdisClCloseAddressFamily(Af) == NDIS_STATUS_SUCCESS);
    EXPECT("MpDeleteVc(301) ");
    Unbind(&Client);
}

static void TestMiniportCallManager(void)
{
    NDIS_PACKET Packet;
    PNDIS_PACKET Packets[1] = { &Packet };
    NDIS_HANDLE Af, Vc;
    NDIS_REQUEST Request;

    Driver.MiniportCharacteristics.CoCreateVcHandler = NULL;
    Driver.MiniportCharacteristics.CoDeleteVcHandler = NULL;
    HOST_CHECK(NdisMCmRegisterAddressFamily(&Adapter, &Family, &CmChars, sizeof(CmChars)) == NDIS_STATUS_SUCCESS);
    Bind(&Client, CL_BINDING);
    HostRunWorkItems();
    EXPECT("Notify(200) ");

    Af = OpenAf();
    HOST_CHECK(NdisCoCreateVc(&Client, Af, CTX(CL_VC), &Vc) == NDIS_STATUS_SUCCESS);
    HOST_CHECK(NdisMCmActivateVc(Vc, &Params) == NDIS_STATUS_SUCCESS);
    NdisCoSendPackets(Vc, Packets, 1);
    HOST_CHECK(NdisMCmRequest(Af, Vc, NULL, &Request) == NDIS_STATUS_SUCCESS);
    HOST_CHECK(NdisMCmDeleteVc(Vc) == NDIS_STATUS_FAILURE);
    HOST_CHECK(NdisMCmDeactivateVc(Vc) == NDIS_STATUS_SUCCESS);
    HOST_CHECK(NdisCoDeleteVc(Vc) == NDIS_STATUS_SUCCESS);
    EXPECT("CmOpenAf(300) CmCreateVc(101) MpSend(103) count(1) ClRequest(201) CmDeleteVc(103) ");

    HOST_CHECK(NdisMCmCreateVc(&Adapter, Af, CTX(CM_VC), &Vc) == NDIS_STATUS_SUCCESS);
    HOST_CHECK(NdisMCmActivateVc(Vc, &Params) == NDIS_STATUS_SUCCESS);
    HOST_CHECK(NdisMCmDeleteVc(Vc) == NDIS_STATUS_NOT_ACCEPTED);
    HOST_CHECK(NdisMCmDeactivateVc(Vc) == NDIS_STATUS_SUCCESS);
    HOST_CHECK(NdisMCmDeleteVc(Vc) == NDIS_STATUS_SUCCESS);
    HOST_CHECK(NdisClCloseAddressFamily(Af) == NDIS_STATUS_SUCCESS);
    EXPECT("ClCreateVc(201) ClDeleteVc(203) CmCloseAf(101) ");

    Unbind(&Client);
    NdisCoAdapterStopping(&Adapter);
    HOST_CHECK(IsListEmpty(&NdisCoFamilyList) && IsListEmpty(&NdisCoVcList));
}

int main(void)
{
    InitializeListHead(&Adapter.ProtocolListHead);
    Adapter.NdisMiniportBlock.DriverHandle = &Driver;
    Adapter.NdisMiniportBlock.MiniportAdapterContext = CTX(MP_ADAPTER);
    Driver.MiniportCharacteristics.MajorNdisVersion = 5;
    Driver.MiniportCharacteristics.CoCreateVcHandler = MpCreateVc;
    Driver.MiniportCharacteristics.CoDeleteVcHandler = MpDeleteVc;
    Driver.MiniportCharacteristics.CoActivateVcHandler = MpActivateVc;
    Driver.MiniportCharacteristics.CoDeactivateVcHandler = MpDeactivateVc;
    Driver.MiniportCharacteristics.CoSendPacketsHandler = MpSend;
    Driver.MiniportCharacteristics.CoRequestHandler = MpRequest;
    Driver.MiniportCharacteristics.ReturnPacketHandler = MpReturn;
    Protocol.Chars.MajorNdisVersion = 5;
    Protocol.Chars.CoSendCompleteHandler = PrSendComplete;
    Protocol.Chars.CoStatusHandler = PrStatus;
    Protocol.Chars.CoReceivePacketHandler = PrReceive;
    Protocol.Chars.CoAfRegisterNotifyHandler = PrNotify;
    Protocol.Chars.ReceiveCompleteHandler = PrReceiveComplete;
    Protocol.Chars.RequestCompleteHandler = PrRequestComplete;

    TestFamilies();
    TestOutgoingCall();
    TestIncomingCall();
    TestRequests();
    TestLostCallManager();
    TestMiniportCallManager();

    HOST_CHECK_MSG(HostPoolAllocations == HostPoolFrees, "%u allocations, %u frees", HostPoolAllocations, HostPoolFrees);
    HOST_CHECK(KeGetCurrentIrql() == PASSIVE_LEVEL);
    return HOST_CHECK_DONE();
}
