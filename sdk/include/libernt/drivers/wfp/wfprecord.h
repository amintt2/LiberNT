/*
 * PROJECT:     LiberNT NetIO driver
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Records of WFP objects between fwpuclnt.dll and the WFP filter engine
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#ifndef _WFPRECORD_H_
#define _WFPRECORD_H_

typedef enum _WFP_OBJECT_KIND
{
    WfpObjectFilter,
    WfpObjectSession,
    WfpObjectProvider,
    WfpObjectContext,
    WfpObjectSubLayer,
    WfpObjectCallout,
    WfpObjectKindMax
} WFP_OBJECT_KIND;

typedef enum _WFP_RECORD_SECTION
{
    WfpSectionName,
    WfpSectionDescription,
    WfpSectionProviderData,
    WfpSectionExtra,
    WfpSectionMax
} WFP_RECORD_SECTION;

#define WFP_SELECT_KEY      0x01
#define WFP_SELECT_ID       0x02
#define WFP_SELECT_PROVIDER 0x04
#define WFP_SELECT_LAYER    0x08
#define WFP_SELECT_TYPE     0x10 /* of a provider context */
#define WFP_SELECT_ALL      0x1F

typedef struct _WFP_IOCTL_SELECTION
{
    ULONG64 Id;
    GUID Key;
    GUID ProviderKey;
    GUID LayerKey;
    ULONG Kind;
    ULONG Select;
    ULONG Type;
    ULONG Reserved;
} WFP_IOCTL_SELECTION, *PWFP_IOCTL_SELECTION;

/* The data of a context with classify options is an array of these. FWPM_CLASSIFY_OPTION0 has a pointer in it, so its
 * size is not the same for a 32-bit caller. Value has no bytes that the caller did not set. */
typedef struct _WFP_IOCTL_CLASSIFY_OPTION
{
    ULONG64 Value;
    ULONG Type;
    ULONG ValueType;
    ULONG64 Reserved;
} WFP_IOCTL_CLASSIFY_OPTION, *PWFP_IOCTL_CLASSIFY_OPTION;

/* The sections follow in their order, each at a multiple of eight bytes. Extra is the service name of a provider,
 * the data of a context and the SID of a session. Size is where WFP_FILTER_RESULT has it. */
typedef struct _WFP_IOCTL_RECORD
{
    ULONG64 Id;
    ULONG64 Reserved;
    ULONG Size;
    ULONG Kind;
    GUID Key;
    GUID ProviderKey;
    GUID LayerKey;
    ULONG Flags;
    ULONG Value;
    ULONG ProcessId;
    ULONG KernelMode;
    ULONG HasProvider;
    ULONG Lengths[WfpSectionMax];
    ULONG Padding;
} WFP_IOCTL_RECORD, *PWFP_IOCTL_RECORD;

C_ASSERT(sizeof(WFP_IOCTL_SELECTION) == 72);
C_ASSERT(sizeof(WFP_IOCTL_CLASSIFY_OPTION) == 24);
C_ASSERT(sizeof(FWPM_CLASSIFY_OPTION0) <= sizeof(WFP_IOCTL_CLASSIFY_OPTION));
C_ASSERT(sizeof(WFP_IOCTL_RECORD) == 112);

typedef union _WFP_OBJECT_COPY
{
    FWPM_SESSION0 Session;
    FWPM_PROVIDER0 Provider;
    FWPM_SUBLAYER0 SubLayer;
    FWPM_CALLOUT0 Callout;
    struct
    {
        FWPM_PROVIDER_CONTEXT0 Context;
        union
        {
            FWP_BYTE_BLOB Blob;
            FWPM_CLASSIFY_OPTIONS0 Options;
        };
    };
} WFP_OBJECT_COPY, *PWFP_OBJECT_COPY;

static __inline
ULONG
WfpTextLength(
    _In_opt_ PCWSTR Text)
{
    SIZE_T Length = Text ? (wcslen(Text) + 1) * sizeof(WCHAR) : 0;

    return Length > MAXULONG ? MAXULONG : (ULONG)Length;
}

/* Returns 0 when the record would not fit in 32 bits */
static __inline
ULONG
WfpRecordSize(
    _In_ const WFP_IOCTL_RECORD *Record)
{
    ULONG64 Size = sizeof(*Record);
    ULONG Index;

    for (Index = 0; Index < WfpSectionMax; Index++)
        Size += ((ULONG64)Record->Lengths[Index] + sizeof(ULONG64) - 1) & ~(ULONG64)(sizeof(ULONG64) - 1);
    return Size > MAXULONG ? 0 : (ULONG)Size;
}

static __inline
VOID
WfpPackRecord(
    _In_ const WFP_IOCTL_RECORD *Header,
    _In_reads_(WfpSectionMax) const VOID *const *Sections,
    _Out_ PWFP_IOCTL_RECORD Record)
{
    PUCHAR Cursor = (PUCHAR)(Record + 1);
    ULONG Index, Length, Aligned;

    *Record = *Header;
    for (Index = 0; Index < WfpSectionMax; Index++)
    {
        Length = Header->Lengths[Index];
        Aligned = (Length + sizeof(ULONG64) - 1) & ~(ULONG)(sizeof(ULONG64) - 1);
        if (Length)
            RtlCopyMemory(Cursor, Sections[Index], Length);
        RtlZeroMemory(Cursor + Length, Aligned - Length);
        Cursor += Aligned;
    }
}

static __inline
PVOID
WfpRecordSection(
    _In_ const WFP_IOCTL_RECORD *Record,
    _In_ WFP_RECORD_SECTION Section)
{
    PUCHAR Cursor = (PUCHAR)(Record + 1);
    ULONG Index;

    if (!Record->Lengths[Section])
        return NULL;
    for (Index = 0; Index < (ULONG)Section; Index++)
        Cursor += (Record->Lengths[Index] + sizeof(ULONG64) - 1) & ~(ULONG)(sizeof(ULONG64) - 1);
    return Cursor;
}

static __inline
BOOLEAN
WfpValidText(
    _In_ const WFP_IOCTL_RECORD *Record,
    _In_ WFP_RECORD_SECTION Section)
{
    ULONG Length = Record->Lengths[Section];

    return !Length || (Length % sizeof(WCHAR) == 0 &&
                       !((PCWSTR)WfpRecordSection(Record, Section))[Length / sizeof(WCHAR) - 1]);
}

static __inline
BOOLEAN
WfpValidRecord(
    _In_reads_bytes_(Available) const WFP_IOCTL_RECORD *Record,
    _In_ ULONG Available,
    _In_ WFP_OBJECT_KIND Kind)
{
    if (Available < sizeof(*Record) || Record->Kind != (ULONG)Kind || Record->Size > Available ||
        Record->Size != WfpRecordSize(Record) || Record->HasProvider > 1 ||
        !WfpValidText(Record, WfpSectionName) || !WfpValidText(Record, WfpSectionDescription))
        return FALSE;
    if (Kind == WfpObjectProvider)
        return WfpValidText(Record, WfpSectionExtra);
    if (Kind == WfpObjectContext)
    {
        return Record->Value == FWPM_GENERAL_CONTEXT ||
               (Record->Value == FWPM_CLASSIFY_OPTIONS_CONTEXT &&
                Record->Lengths[WfpSectionExtra] % sizeof(WFP_IOCTL_CLASSIFY_OPTION) == 0);
    }
    if (Kind == WfpObjectSession)
    {
        return !Record->Lengths[WfpSectionExtra] ||
               (Record->Lengths[WfpSectionExtra] >= FIELD_OFFSET(SID, SubAuthority) &&
                Record->Lengths[WfpSectionExtra] ==
                    FIELD_OFFSET(SID, SubAuthority[((SID *)WfpRecordSection(Record, WfpSectionExtra))->SubAuthorityCount]));
    }
    return TRUE;
}

/* The options may be in the same memory as the data they come from */
static __inline
VOID
WfpExpandOptions(
    _In_ const WFP_IOCTL_CLASSIFY_OPTION *Data,
    _In_ ULONG Count,
    _Out_ FWPM_CLASSIFY_OPTION0 *Options)
{
    WFP_IOCTL_CLASSIFY_OPTION Option;
    ULONG Index;

    for (Index = 0; Index < Count; Index++)
    {
        RtlCopyMemory(&Option, &Data[Index], sizeof(Option));
        RtlZeroMemory(&Options[Index], sizeof(Options[Index]));
        Options[Index].type = (FWP_CLASSIFY_OPTION_TYPE)Option.Type;
        Options[Index].value.type = (FWP_DATA_TYPE)Option.ValueType;
        Options[Index].value.uint32 = (UINT32)Option.Value;
    }
}

/* The copy points into the record, so the record must live as long as the copy. A record is expanded once, because
 * classify options are converted where they are */
static __inline
VOID
WfpExpandRecord(
    _In_ PWFP_IOCTL_RECORD Record,
    _Out_ PWFP_OBJECT_COPY Copy)
{
    GUID *ProviderKey = Record->HasProvider ? &Record->ProviderKey : NULL;
    PVOID Extra = WfpRecordSection(Record, WfpSectionExtra);
    FWPM_DISPLAY_DATA0 Display;
    FWP_BYTE_BLOB Data;

    Display.name = WfpRecordSection(Record, WfpSectionName);
    Display.description = WfpRecordSection(Record, WfpSectionDescription);
    Data.size = Record->Lengths[WfpSectionProviderData];
    Data.data = WfpRecordSection(Record, WfpSectionProviderData);

    RtlZeroMemory(Copy, sizeof(*Copy));
    switch (Record->Kind)
    {
        case WfpObjectSession:
            Copy->Session.sessionKey = Record->Key;
            Copy->Session.displayData = Display;
            Copy->Session.flags = Record->Flags;
            Copy->Session.txnWaitTimeoutInMSec = Record->Value;
            Copy->Session.processId = Record->ProcessId;
            Copy->Session.sid = Extra;
            Copy->Session.kernelMode = Record->KernelMode;
            break;

        case WfpObjectProvider:
            Copy->Provider.providerKey = Record->Key;
            Copy->Provider.displayData = Display;
            Copy->Provider.flags = Record->Flags;
            Copy->Provider.providerData = Data;
            Copy->Provider.serviceName = Extra;
            break;

        case WfpObjectContext:
            Copy->Context.providerContextKey = Record->Key;
            Copy->Context.displayData = Display;
            Copy->Context.flags = Record->Flags;
            Copy->Context.providerKey = ProviderKey;
            Copy->Context.providerData = Data;
            Copy->Context.type = (FWPM_PROVIDER_CONTEXT_TYPE)Record->Value;
            Copy->Context.providerContextId = Record->Id;
            if (Record->Value == FWPM_CLASSIFY_OPTIONS_CONTEXT)
            {
                Copy->Context.classifyOptions = &Copy->Options;
                Copy->Options.numOptions = Record->Lengths[WfpSectionExtra] / sizeof(WFP_IOCTL_CLASSIFY_OPTION);
                Copy->Options.options = Extra;
                WfpExpandOptions(Extra, Copy->Options.numOptions, Extra);
                break;
            }
            Copy->Context.dataBuffer = &Copy->Blob;
            Copy->Blob.size = Record->Lengths[WfpSectionExtra];
            Copy->Blob.data = Extra;
            break;

        case WfpObjectSubLayer:
            Copy->SubLayer.subLayerKey = Record->Key;
            Copy->SubLayer.displayData = Display;
            Copy->SubLayer.flags = Record->Flags;
            Copy->SubLayer.providerKey = ProviderKey;
            Copy->SubLayer.providerData = Data;
            Copy->SubLayer.weight = (UINT16)Record->Value;
            break;

        case WfpObjectCallout:
            Copy->Callout.calloutKey = Record->Key;
            Copy->Callout.displayData = Display;
            Copy->Callout.flags = Record->Flags;
            Copy->Callout.providerKey = ProviderKey;
            Copy->Callout.providerData = Data;
            Copy->Callout.applicableLayer = Record->LayerKey;
            Copy->Callout.calloutId = (UINT32)Record->Id;
            break;

        default:
            break;
    }
}

#endif
