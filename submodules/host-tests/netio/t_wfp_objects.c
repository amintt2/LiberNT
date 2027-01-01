/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Snapshots of WFP objects and the checks of their records
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "drivers/network/netio/wfp/engine.c"
#include "drivers/network/netio/wfp/layers.c"
#include <hostrt.h>

static const GUID ProviderKey = { 1, 2, 3, { 4 } }, SubLayerKey = { 2 }, CalloutKey = { 3 }, OtherKey = { 9 };
static SID_AND_ATTRIBUTES User;
static SID UserSid = { SID_REVISION, 1, SECURITY_NT_AUTHORITY, { SECURITY_LOCAL_SYSTEM_RID } };
static ULONG Uuids;

NDIS_HANDLE NTAPI NdisAllocateNetBufferListPool(NDIS_HANDLE Handle, PNET_BUFFER_LIST_POOL_PARAMETERS Parameters)
{
    return (NDIS_HANDLE)1;
}

NTSTATUS NTAPI ExUuidCreate(UUID *Uuid)
{
    RtlZeroMemory(Uuid, sizeof(*Uuid));
    Uuid->Data1 = 0x100 + ++Uuids;
    return STATUS_SUCCESS;
}

VOID NTAPI SeCaptureSubjectContext(PSECURITY_SUBJECT_CONTEXT Subject) { RtlZeroMemory(Subject, sizeof(*Subject)); }
VOID NTAPI SeReleaseSubjectContext(PSECURITY_SUBJECT_CONTEXT Subject) { }
HANDLE NTAPI PsGetCurrentProcessId(VOID) { return UlongToHandle(1234); }
ULONG NTAPI RtlLengthSid(PSID Sid) { return FIELD_OFFSET(SID, SubAuthority[((PISID)Sid)->SubAuthorityCount]); }
NTSTATUS NTAPI SeQueryInformationToken(PACCESS_TOKEN Token, TOKEN_INFORMATION_CLASS Class, PVOID *Information)
{
    PTOKEN_USER Result = ExAllocatePoolWithTag(PagedPool, sizeof(*Result), 'tseT');

    User.Sid = &UserSid;
    Result->User = User;
    *Information = Result;
    return STATUS_SUCCESS;
}

static PWFP_IOCTL_RECORD
Snapshot(HANDLE Engine, WFP_OBJECT_KIND Kind, ULONG Select, const GUID *Key, UINT64 Id, ULONG Expected)
{
    WFP_IOCTL_SELECTION Selection = { 0 };
    PWFP_IOCTL_RECORD Records, Record;
    ULONG Length, Count, Offset = 0, Seen = 0;

    Selection.Kind = Kind;
    Selection.Select = Select;
    Selection.Id = Id;
    if (Key)
        Selection.Key = Selection.ProviderKey = Selection.LayerKey = *Key;
    HOST_CHECK(NT_SUCCESS(WfpSnapshotObjects(Engine, &Selection, 0, (PVOID *)&Records, &Length, &Count)));
    HOST_CHECK_MSG(Count == Expected, "kind %u: %u objects, expected %u", Kind, (unsigned)Count, (unsigned)Expected);
    for (; Offset < Length; Offset += Record->Size, Seen++)
    {
        Record = (PWFP_IOCTL_RECORD)((PUCHAR)Records + Offset);
        HOST_CHECK(WfpValidRecord(Record, Length - Offset, Kind));
        if (!Record->Size)
            break;
    }
    HOST_CHECK(Seen == Count && Offset == Length);
    return Records;
}

static VOID
TestObjects(VOID)
{
    static UCHAR Bytes[] = { 1, 2, 3, 4, 5 };
    FWPM_PROVIDER0 Provider = { 0 };
    FWPM_SUBLAYER0 SubLayer = { 0 };
    FWPM_CALLOUT0 Callout = { 0 };
    FWPM_SESSION0 Session = { 0 };
    PWFP_IOCTL_RECORD Records;
    WFP_OBJECT_COPY Copy;
    HANDLE Engine, Other;
    UINT32 Id;

    Session.flags = FWPM_SESSION_FLAG_DYNAMIC;
    Session.txnWaitTimeoutInMSec = 7;
    Session.displayData.name = L"test";
    HOST_CHECK(NT_SUCCESS(WfpOpenSession(&Session, FALSE, &Engine)));
    HOST_CHECK(NT_SUCCESS(FwpmEngineOpen0(NULL, 0, NULL, NULL, &Other)));
    Records = Snapshot(Engine, WfpObjectSession, 0, NULL, 0, 2);
    WfpExpandRecord(Records, &Copy);
    HOST_CHECK(!wcscmp(Copy.Session.displayData.name, L"test") && !Copy.Session.displayData.description);
    HOST_CHECK(Copy.Session.processId == 1234 && !Copy.Session.kernelMode && Copy.Session.txnWaitTimeoutInMSec == 7);
    HOST_CHECK(Copy.Session.flags == FWPM_SESSION_FLAG_DYNAMIC && Copy.Session.sessionKey.Data1 == 0x101);
    HOST_CHECK(Copy.Session.sid && !memcmp(Copy.Session.sid, &UserSid, sizeof(UserSid)));
    WfpExpandRecord((PWFP_IOCTL_RECORD)((PUCHAR)Records + Records->Size), &Copy);
    HOST_CHECK(Copy.Session.kernelMode && !Copy.Session.displayData.name);
    ExFreePoolWithTag(Records, WFP_TAG);

    Provider.providerKey = ProviderKey;
    Provider.displayData.name = L"provider";
    Provider.serviceName = L"service";
    Provider.providerData.size = sizeof(Bytes);
    Provider.providerData.data = Bytes;
    HOST_CHECK(NT_SUCCESS(FwpmProviderAdd0(Engine, &Provider, NULL)));
    Records = Snapshot(Other, WfpObjectProvider, 0, NULL, 0, 1);
    WfpExpandRecord(Records, &Copy);
    HOST_CHECK(!wcscmp(Copy.Provider.displayData.name, L"provider") && !wcscmp(Copy.Provider.serviceName, L"service"));
    HOST_CHECK(Copy.Provider.providerData.size == 5 && !memcmp(Copy.Provider.providerData.data, Bytes, 5));
    ExFreePoolWithTag(Records, WFP_TAG);

    SubLayer.subLayerKey = SubLayerKey;
    SubLayer.displayData.name = L"sub";
    SubLayer.displayData.description = L"layer";
    SubLayer.providerKey = (GUID *)&ProviderKey;
    SubLayer.weight = 0xFFF0;
    HOST_CHECK(NT_SUCCESS(FwpmSubLayerAdd0(Engine, &SubLayer, NULL)));
    ExFreePoolWithTag(Snapshot(Engine, WfpObjectSubLayer, 0, NULL, 0, 2), WFP_TAG);
    ExFreePoolWithTag(Snapshot(Engine, WfpObjectSubLayer, WFP_SELECT_PROVIDER, &OtherKey, 0, 0), WFP_TAG);
    ExFreePoolWithTag(Snapshot(Engine, WfpObjectSubLayer, WFP_SELECT_PROVIDER, &ProviderKey, 0, 1), WFP_TAG);
    Records = Snapshot(Engine, WfpObjectSubLayer, WFP_SELECT_KEY, &SubLayerKey, 0, 1);
    WfpExpandRecord(Records, &Copy);
    HOST_CHECK(Copy.SubLayer.weight == 0xFFF0 && !wcscmp(Copy.SubLayer.displayData.description, L"layer"));
    HOST_CHECK(Copy.SubLayer.providerKey && IsEqualGUID(Copy.SubLayer.providerKey, &ProviderKey));
    ExFreePoolWithTag(Records, WFP_TAG);
    SubLayer.subLayerKey = (GUID){ 0 };
    HOST_CHECK(NT_SUCCESS(FwpmSubLayerAdd0(Engine, &SubLayer, NULL)));
    HOST_CHECK(NT_SUCCESS(FwpmSubLayerAdd0(Engine, &SubLayer, NULL)));
    ExFreePoolWithTag(Snapshot(Engine, WfpObjectSubLayer, 0, NULL, 0, 4), WFP_TAG);

    Callout.calloutKey = CalloutKey;
    Callout.displayData.name = L"callout";
    Callout.applicableLayer = WfpLayers[4].Key;
    HOST_CHECK(NT_SUCCESS(FwpmTransactionBegin0(Engine, 0)));
    HOST_CHECK(NT_SUCCESS(FwpmCalloutAdd0(Engine, &Callout, NULL, &Id)));
    ExFreePoolWithTag(Snapshot(Engine, WfpObjectCallout, WFP_SELECT_LAYER, &WfpLayers[4].Key, 0, 1), WFP_TAG);
    ExFreePoolWithTag(Snapshot(Engine, WfpObjectCallout, WFP_SELECT_LAYER, &WfpLayers[5].Key, 0, 0), WFP_TAG);
    ExFreePoolWithTag(Snapshot(Engine, WfpObjectCallout, WFP_SELECT_ID, NULL, Id, 1), WFP_TAG);
    HOST_CHECK(NT_SUCCESS(FwpmCalloutDeleteById0(Engine, Id)));
    ExFreePoolWithTag(Snapshot(Engine, WfpObjectCallout, 0, NULL, 0, 0), WFP_TAG);
    HOST_CHECK(NT_SUCCESS(FwpmTransactionAbort0(Engine)));
    ExFreePoolWithTag(Snapshot(Engine, WfpObjectCallout, 0, NULL, 0, 0), WFP_TAG);

    HOST_CHECK(NT_SUCCESS(FwpmEngineClose0(Engine)));
    ExFreePoolWithTag(Snapshot(Other, WfpObjectSubLayer, 0, NULL, 0, 1), WFP_TAG);
    ExFreePoolWithTag(Snapshot(Other, WfpObjectProvider, 0, NULL, 0, 0), WFP_TAG);
    HOST_CHECK(NT_SUCCESS(FwpmEngineClose0(Other)));
}

static VOID
TestRecords(VOID)
{
    const VOID *Sections[WfpSectionMax] = { L"ab", NULL, "xyz", &UserSid };
    UINT64 Storage[64];
    PWFP_IOCTL_RECORD Record = (PWFP_IOCTL_RECORD)Storage;
    WFP_IOCTL_RECORD Header = { 0 };

    Header.Kind = WfpObjectSession;
    Header.Lengths[WfpSectionName] = 6;
    Header.Lengths[WfpSectionProviderData] = 3;
    Header.Lengths[WfpSectionExtra] = sizeof(UserSid);
    Header.Size = WfpRecordSize(&Header);
    HOST_CHECK(Header.Size == sizeof(Header) + 8 + 8 + 16);
    WfpPackRecord(&Header, Sections, Record);
    HOST_CHECK(WfpValidRecord(Record, Header.Size, WfpObjectSession));
    HOST_CHECK(!WfpValidRecord(Record, Header.Size - 1, WfpObjectSession));
    HOST_CHECK(!WfpValidRecord(Record, sizeof(Header) - 1, WfpObjectSession));
    HOST_CHECK(!WfpValidRecord(Record, Header.Size, WfpObjectProvider));
    Record->Lengths[WfpSectionName] = 5;
    HOST_CHECK(!WfpValidRecord(Record, Header.Size, WfpObjectSession));
    Record->Lengths[WfpSectionName] = 4;
    HOST_CHECK(!WfpValidRecord(Record, Header.Size, WfpObjectSession));
    Record->Lengths[WfpSectionName] = 6;
    Record->Lengths[WfpSectionDescription] = 0xFFFFFFF8;
    HOST_CHECK(!WfpValidRecord(Record, Header.Size, WfpObjectSession));
    Record->Lengths[WfpSectionDescription] = 0;
    ((PISID)WfpRecordSection(Record, WfpSectionExtra))->SubAuthorityCount = 15;
    HOST_CHECK(!WfpValidRecord(Record, Header.Size, WfpObjectSession));
}

int main(void)
{
    HostIrql = PASSIVE_LEVEL;
    TestRecords();
    TestObjects();
    return HOST_CHECK_DONE();
}
