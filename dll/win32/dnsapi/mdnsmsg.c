/*
 * PROJECT:     LiberNT DNS API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Multicast DNS messages and DNS-SD records (RFC 6762, RFC 6763)
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"

#define NDEBUG
#include <debug.h>

#include "mdns.h"

#define MDNS_CLASS_IN 1
#define MDNS_CLASS_ANY 255
#define MDNS_CLASS_TOP_BIT 0x8000
#define MDNS_SERVICES_NAME L"_services._dns-sd._udp.local"

BOOL
MdnsSameName(PCWSTR Left, PCWSTR Right)
{
    SIZE_T LeftLength = wcslen(Left), RightLength = wcslen(Right);

    if (LeftLength && Left[LeftLength - 1] == L'.')
        LeftLength--;
    if (RightLength && Right[RightLength - 1] == L'.')
        RightLength--;
    return LeftLength == RightLength && !_wcsnicmp(Left, Right, LeftLength);
}

PCWSTR
MdnsServiceType(PCWSTR InstanceName)
{
    PCWSTR Protocol, Next, Type;

    Protocol = NULL;
    for (Next = InstanceName; (Next = wcsstr(Next, L"._")) != NULL; Next++)
    {
        if ((!_wcsnicmp(Next, L"._tcp", 5) || !_wcsnicmp(Next, L"._udp", 5)) && (!Next[5] || Next[5] == L'.'))
            Protocol = Next;
    }
    if (!Protocol)
        return NULL;
    for (Type = Protocol; Type > InstanceName && Type[-1] != L'.'; Type--);
    if (Type == InstanceName || *Type != L'_')
        return NULL;
    return Type;
}

static
INT
MdnsEncodeLabel(PUCHAR Wire, INT Out, PCWSTR Label, SIZE_T Length)
{
    INT Bytes;

    if (!Length || Length > 63 || Out >= DNS_MAX_NAME_LENGTH)
        return -1;
    Bytes = WideCharToMultiByte(CP_UTF8, 0, Label, (INT)Length, (LPSTR)Wire + Out + 1, 63, NULL, NULL);
    if (Bytes <= 0 || Out + Bytes + 2 > DNS_MAX_NAME_LENGTH)
        return -1;
    Wire[Out] = (UCHAR)Bytes;
    return Out + Bytes + 1;
}

static
INT
MdnsEncodeName(PCWSTR Name, UCHAR Wire[DNS_MAX_NAME_LENGTH + 65])
{
    PCWSTR Type = MdnsServiceType(Name), End;
    INT Out = 0;

    /* The instance part of a service name is one label and can contain dots. */
    if (Type && (Type - Name < 6 || _wcsnicmp(Type - 6, L"._sub.", 6)))
    {
        Out = MdnsEncodeLabel(Wire, 0, Name, Type - Name - 1);
        Name = Type;
    }
    while (Out >= 0 && *Name)
    {
        End = wcschr(Name, L'.');
        Out = MdnsEncodeLabel(Wire, Out, Name, End ? (SIZE_T)(End - Name) : wcslen(Name));
        if (!End)
            break;
        Name = End + 1;
    }
    if (Out <= 0)
        return -1;
    Wire[Out++] = 0;
    return Out;
}

static
PUCHAR
MdnsPutWord(PUCHAR Out, WORD Value)
{
    *Out++ = (UCHAR)(Value >> 8);
    *Out++ = (UCHAR)Value;
    return Out;
}

static
WORD
MdnsGetWord(const UCHAR *In)
{
    return (WORD)((In[0] << 8) | In[1]);
}

VOID
MdnsBegin(PMDNS_WRITER Writer, WORD Id, BOOL Response)
{
    RtlZeroMemory(Writer, sizeof(*Writer));
    MdnsPutWord(Writer->Data, Id);
    if (Response)
        Writer->Data[2] = 0x84;
    Writer->Length = sizeof(DNS_HEADER);
}

VOID
MdnsFinish(PMDNS_WRITER Writer)
{
    ULONG i;

    for (i = 0; i < ARRAYSIZE(Writer->Counts); i++)
        MdnsPutWord(Writer->Data + 4 + i * 2, Writer->Counts[i]);
}

BOOL
MdnsAddQuestion(PMDNS_WRITER Writer, PCWSTR Name, WORD Type)
{
    UCHAR Wire[DNS_MAX_NAME_LENGTH + 65];
    INT Length = MdnsEncodeName(Name, Wire);
    PUCHAR Out = Writer->Data + Writer->Length;

    if (Length < 0 || Writer->Length + Length + 4 > (INT)sizeof(Writer->Data))
        return FALSE;
    RtlCopyMemory(Out, Wire, Length);
    MdnsPutWord(MdnsPutWord(Out + Length, Type), MDNS_CLASS_IN);
    Writer->Length += Length + 4;
    Writer->Counts[DnsSectionQuestion]++;
    return TRUE;
}

static
INT
MdnsEncodeData(const DNS_RECORDW *Record, PUCHAR Out, INT Room)
{
    UCHAR Wire[DNS_MAX_NAME_LENGTH + 65];
    INT Length = 0, Used = 0;
    DWORD i;

    switch (Record->wType)
    {
    case DNS_TYPE_A:
        if (Room < 4)
            return -1;
        RtlCopyMemory(Out, &Record->Data.A.IpAddress, 4);
        return 4;

    case DNS_TYPE_AAAA:
        if (Room < 16)
            return -1;
        RtlCopyMemory(Out, &Record->Data.AAAA.Ip6Address, 16);
        return 16;

    case DNS_TYPE_SRV:
        Used = 6;
        Length = MdnsEncodeName(Record->Data.SRV.pNameTarget, Wire);
        if (Length < 0 || Used + Length > Room)
            return -1;
        MdnsPutWord(MdnsPutWord(MdnsPutWord(Out, Record->Data.SRV.wPriority), Record->Data.SRV.wWeight),
                    Record->Data.SRV.wPort);
        break;

    case DNS_TYPE_PTR:
        Length = MdnsEncodeName(Record->Data.PTR.pNameHost, Wire);
        if (Length < 0 || Length > Room)
            return -1;
        break;

    case DNS_TYPE_TEXT:
        for (i = 0; i < Record->Data.TXT.dwStringCount; i++)
        {
            PCWSTR String = Record->Data.TXT.pStringArray[i];
            INT Chars = (INT)wcslen(String), Bytes = 0;

            if (Chars)
            {
                Bytes = WideCharToMultiByte(CP_UTF8, 0, String, Chars, NULL, 0, NULL, NULL);
                if (Bytes <= 0 || Bytes > 255)
                    return -1;
            }
            if (Used + Bytes + 1 > Room)
                return -1;
            Out[Used++] = (UCHAR)Bytes;
            if (Bytes)
                WideCharToMultiByte(CP_UTF8, 0, String, Chars, (LPSTR)Out + Used, Bytes, NULL, NULL);
            Used += Bytes;
        }
        return Used;

    default:
        return -1;
    }
    RtlCopyMemory(Out + Used, Wire, Length);
    return Used + Length;
}

BOOL
MdnsAddRecord(PMDNS_WRITER Writer, DNS_SECTION Section, const DNS_RECORDW *Record, DWORD Ttl, BOOL Flush)
{
    UCHAR Wire[DNS_MAX_NAME_LENGTH + 65];
    INT Length = MdnsEncodeName(Record->pName, Wire), Data;
    INT Room = (INT)sizeof(Writer->Data) - Writer->Length - Length - (INT)sizeof(DNS_WIRE_RECORD);
    PUCHAR Out = Writer->Data + Writer->Length;

    if (Length < 0 || Room < 0)
        return FALSE;
    Data = MdnsEncodeData(Record, Out + Length + sizeof(DNS_WIRE_RECORD), Room);
    if (Data < 0)
        return FALSE;
    RtlCopyMemory(Out, Wire, Length);
    Out = MdnsPutWord(Out + Length, Record->wType);
    Out = MdnsPutWord(Out, MDNS_CLASS_IN | (Flush ? MDNS_CLASS_TOP_BIT : 0));
    Out = MdnsPutWord(MdnsPutWord(Out, (WORD)(Ttl >> 16)), (WORD)Ttl);
    MdnsPutWord(Out, (WORD)Data);
    Writer->Length += Length + sizeof(DNS_WIRE_RECORD) + Data;
    Writer->Counts[Section]++;
    return TRUE;
}

BOOL
MdnsParse(const UCHAR *Packet, INT Length, PMDNS_MESSAGE Message)
{
    WCHAR Name[DNS_MAX_NAME_BUFFER_LENGTH];
    PDNS_RECORDW *Tail = &Message->Records, Record;
    INT Offset = sizeof(DNS_HEADER);
    ULONG Section, i, Count, Kept = 0;

    RtlZeroMemory(Message, sizeof(*Message));
    /* RFC 6762 18.3 and 18.11: ignore messages with another opcode or a response code. */
    if (Length < (INT)sizeof(DNS_HEADER) || (Packet[2] & 0x78) || (Packet[3] & 0x0f))
        return FALSE;
    Message->Id = MdnsGetWord(Packet);
    Message->Response = (Packet[2] & 0x80) != 0;

    Count = MdnsGetWord(Packet + 4);
    for (i = 0; i < Count; i++)
    {
        WORD Class;

        Offset = ResolverReadName(Packet, Length, Offset, Name, ARRAYSIZE(Name));
        if (Offset < 0 || Offset + 4 > Length)
            goto Malformed;
        Class = MdnsGetWord(Packet + Offset + 2) & ~MDNS_CLASS_TOP_BIT;
        if ((Class == MDNS_CLASS_IN || Class == MDNS_CLASS_ANY) && Message->QuestionCount < MDNS_MAX_QUESTIONS)
        {
            wcscpy(Message->Questions[Message->QuestionCount].Name, Name);
            Message->Questions[Message->QuestionCount++].Type = MdnsGetWord(Packet + Offset);
        }
        Offset += 4;
    }

    for (Section = DnsSectionAnswer; Section <= DnsSectionAdditional; Section++)
    {
        Count = MdnsGetWord(Packet + 4 + Section * 2);
        for (i = 0; i < Count; i++)
        {
            WORD Type, Class, DataLength;
            DWORD Ttl;

            Offset = ResolverReadName(Packet, Length, Offset, Name, ARRAYSIZE(Name));
            if (Offset < 0 || Offset + (INT)sizeof(DNS_WIRE_RECORD) > Length)
                goto Malformed;
            Type = MdnsGetWord(Packet + Offset);
            Class = MdnsGetWord(Packet + Offset + 2) & ~MDNS_CLASS_TOP_BIT;
            Ttl = ((DWORD)MdnsGetWord(Packet + Offset + 4) << 16) | MdnsGetWord(Packet + Offset + 6);
            DataLength = MdnsGetWord(Packet + Offset + 8);
            Offset += sizeof(DNS_WIRE_RECORD);
            if (Offset + DataLength > Length)
                goto Malformed;
            Record = NULL;
            if (Class == MDNS_CLASS_IN && Type != DNS_TYPE_OPT && Kept < MDNS_MAX_RECORDS)
                Record = ResolverParseRecord(Packet, Length, Name, Type, Ttl, Offset, DataLength);
            if (Record)
            {
                Record->Flags.S.Section = Section;
                *Tail = Record;
                Tail = &Record->pNext;
                Kept++;
            }
            Offset += DataLength;
        }
    }
    return TRUE;

Malformed:
    DnsIntFreeRecordList((PDNS_RECORD)Message->Records);
    Message->Records = NULL;
    return FALSE;
}

BOOL
MdnsMatches(const DNS_RECORDW *Record, PCWSTR Name, WORD Type)
{
    return (Type == DNS_TYPE_ANY || Record->wType == Type) && MdnsSameName(Record->pName, Name);
}

BOOL
MdnsSameData(const DNS_RECORDW *Left, const DNS_RECORDW *Right)
{
    DWORD i;

    if (Left->wType != Right->wType)
        return FALSE;
    switch (Left->wType)
    {
    case DNS_TYPE_A:
        return Left->Data.A.IpAddress == Right->Data.A.IpAddress;
    case DNS_TYPE_AAAA:
        return !memcmp(&Left->Data.AAAA.Ip6Address, &Right->Data.AAAA.Ip6Address, sizeof(IP6_ADDRESS));
    case DNS_TYPE_PTR:
        return MdnsSameName(Left->Data.PTR.pNameHost, Right->Data.PTR.pNameHost);
    case DNS_TYPE_SRV:
        return Left->Data.SRV.wPort == Right->Data.SRV.wPort && Left->Data.SRV.wPriority == Right->Data.SRV.wPriority &&
               Left->Data.SRV.wWeight == Right->Data.SRV.wWeight &&
               MdnsSameName(Left->Data.SRV.pNameTarget, Right->Data.SRV.pNameTarget);
    case DNS_TYPE_TEXT:
        if (Left->Data.TXT.dwStringCount != Right->Data.TXT.dwStringCount)
            return FALSE;
        for (i = 0; i < Left->Data.TXT.dwStringCount; i++)
        {
            if (wcscmp(Left->Data.TXT.pStringArray[i], Right->Data.TXT.pStringArray[i]))
                return FALSE;
        }
        return TRUE;
    default:
        return FALSE;
    }
}

static
BOOL
MdnsWanted(PDNS_RECORDW Records, const DNS_RECORDW *Record, PCWSTR Name, WORD Type)
{
    PDNS_RECORDW Service, Pointer;
    PCWSTR Target = NULL;

    if (MdnsMatches(Record, Name, Type))
        return TRUE;
    for (Pointer = Records; Pointer; Pointer = Pointer->pNext)
    {
        if (Pointer->wType == DNS_TYPE_PTR && MdnsMatches(Pointer, Name, Type) &&
            MdnsSameName(Record->pName, Pointer->Data.PTR.pNameHost))
            return TRUE;
    }
    if (Record->wType != DNS_TYPE_A && Record->wType != DNS_TYPE_AAAA)
        return FALSE;
    for (Service = Records; Service; Service = Service->pNext)
    {
        if (Service->wType != DNS_TYPE_SRV || !MdnsSameName(Service->Data.SRV.pNameTarget, Record->pName))
            continue;
        Target = Service->pName;
        if (MdnsMatches(Service, Name, Type))
            return TRUE;
        for (Pointer = Records; Pointer; Pointer = Pointer->pNext)
        {
            if (Pointer->wType == DNS_TYPE_PTR && MdnsMatches(Pointer, Name, Type) &&
                MdnsSameName(Target, Pointer->Data.PTR.pNameHost))
                return TRUE;
        }
    }
    return FALSE;
}

PDNS_RECORDW
MdnsSelect(PDNS_RECORDW Records, PCWSTR Name, WORD Type)
{
    PDNS_RECORDW First = NULL, *Tail = &First, Record;
    BOOL Direct;

    for (Direct = TRUE; ; Direct = FALSE)
    {
        for (Record = Records; Record; Record = Record->pNext)
        {
            if (MdnsMatches(Record, Name, Type) != Direct || (!Direct && !MdnsWanted(Records, Record, Name, Type)))
                continue;
            *Tail = (PDNS_RECORDW)DnsRecordCopyEx((PDNS_RECORD)Record, DnsCharSetUnicode, DnsCharSetUnicode);
            if (!*Tail)
            {
                DnsIntFreeRecordList((PDNS_RECORD)First);
                return NULL;
            }
            (*Tail)->pNext = NULL;
            Tail = &(*Tail)->pNext;
        }
        if (!Direct || !First)
            break;
    }
    return First;
}

static
PDNS_RECORDW
MdnsNewRecord(PDNS_RECORDW **Tail, PCWSTR Name, WORD Type, DWORD Ttl, DWORD Strings)
{
    SIZE_T Size = max(sizeof(DNS_RECORDW), FIELD_OFFSET(DNS_RECORDW, Data.TXT.pStringArray[Strings]));
    PDNS_RECORDW Record = RtlAllocateHeap(RtlGetProcessHeap(), HEAP_ZERO_MEMORY, Size);

    if (!Record)
        return NULL;
    Record->wType = Type;
    Record->dwTtl = Ttl;
    Record->Flags.S.Section = DnsSectionAnswer;
    Record->Flags.S.CharSet = DnsCharSetUnicode;
    **Tail = Record;
    *Tail = &Record->pNext;
    Record->pName = dns_strdup_w(Name);
    return Record->pName ? Record : NULL;
}

static
PWSTR
MdnsProperty(PCWSTR Key, PCWSTR Value)
{
    SIZE_T KeyLength = wcslen(Key), ValueLength = Value ? wcslen(Value) + 1 : 0;
    PWSTR Text = RtlAllocateHeap(RtlGetProcessHeap(), HEAP_ZERO_MEMORY, (KeyLength + ValueLength + 1) * sizeof(WCHAR));

    if (!Text)
        return NULL;
    RtlCopyMemory(Text, Key, KeyLength * sizeof(WCHAR));
    if (Value)
    {
        Text[KeyLength] = L'=';
        RtlCopyMemory(Text + KeyLength + 1, Value, (ValueLength - 1) * sizeof(WCHAR));
    }
    return Text;
}

PDNS_RECORDW
MdnsServiceRecords(const DNS_SERVICE_INSTANCE *Instance)
{
    PCWSTR Type = MdnsServiceType(Instance->pszInstanceName);
    PDNS_RECORDW First = NULL, *Tail = &First, Record;
    DWORD Strings = max(Instance->dwPropertyCount, 1), i;

    if (!Type)
        return NULL;
    Record = MdnsNewRecord(&Tail, Type, DNS_TYPE_PTR, MDNS_TTL_OTHER, 0);
    if (!Record || !(Record->Data.PTR.pNameHost = dns_strdup_w(Instance->pszInstanceName)))
        goto Fail;
    Record = MdnsNewRecord(&Tail, MDNS_SERVICES_NAME, DNS_TYPE_PTR, MDNS_TTL_OTHER, 0);
    if (!Record || !(Record->Data.PTR.pNameHost = dns_strdup_w(Type)))
        goto Fail;

    Record = MdnsNewRecord(&Tail, Instance->pszInstanceName, DNS_TYPE_SRV, MDNS_TTL_HOST, 0);
    if (!Record || !(Record->Data.SRV.pNameTarget = dns_strdup_w(Instance->pszHostName)))
        goto Fail;
    Record->Data.SRV.wPort = Instance->wPort;
    Record->Data.SRV.wPriority = Instance->wPriority;
    Record->Data.SRV.wWeight = Instance->wWeight;

    Record = MdnsNewRecord(&Tail, Instance->pszInstanceName, DNS_TYPE_TEXT, MDNS_TTL_OTHER, Strings);
    if (!Record)
        goto Fail;
    for (i = 0; i < Strings; i++)
    {
        PCWSTR Key = Instance->dwPropertyCount && Instance->keys[i] ? Instance->keys[i] : L"";

        Record->Data.TXT.pStringArray[i] = MdnsProperty(Key, *Key ? Instance->values[i] : NULL);
        if (!Record->Data.TXT.pStringArray[i])
            goto Fail;
        Record->Data.TXT.dwStringCount++;
    }

    if (Instance->ip4Address)
    {
        Record = MdnsNewRecord(&Tail, Instance->pszHostName, DNS_TYPE_A, MDNS_TTL_HOST, 0);
        if (!Record)
            goto Fail;
        Record->Data.A.IpAddress = *Instance->ip4Address;
    }
    if (Instance->ip6Address)
    {
        Record = MdnsNewRecord(&Tail, Instance->pszHostName, DNS_TYPE_AAAA, MDNS_TTL_HOST, 0);
        if (!Record)
            goto Fail;
        Record->Data.AAAA.Ip6Address = *Instance->ip6Address;
    }
    return First;

Fail:
    DnsIntFreeRecordList((PDNS_RECORD)First);
    return NULL;
}

PDNS_SERVICE_INSTANCE
MdnsInstanceFromRecords(PCWSTR Name, PDNS_RECORDW Records)
{
    PDNS_RECORDW Service = NULL, Text = NULL, Record;
    PDNS_SERVICE_INSTANCE Instance = NULL;
    PIP4_ADDRESS Ip4 = NULL;
    PIP6_ADDRESS Ip6 = NULL;
    PWSTR *Keys = NULL, *Values = NULL;
    DWORD Count = 0, i;

    for (Record = Records; Record; Record = Record->pNext)
    {
        if (Record->wType == DNS_TYPE_SRV && !Service && MdnsSameName(Record->pName, Name))
            Service = Record;
        else if (Record->wType == DNS_TYPE_TEXT && !Text && MdnsSameName(Record->pName, Name))
            Text = Record;
    }
    if (!Service)
        return NULL;
    for (Record = Records; Record; Record = Record->pNext)
    {
        if (!MdnsSameName(Record->pName, Service->Data.SRV.pNameTarget))
            continue;
        if (Record->wType == DNS_TYPE_A && !Ip4)
            Ip4 = &Record->Data.A.IpAddress;
        else if (Record->wType == DNS_TYPE_AAAA && !Ip6)
            Ip6 = &Record->Data.AAAA.Ip6Address;
    }

    if (Text)
    {
        Keys = RtlAllocateHeap(RtlGetProcessHeap(), HEAP_ZERO_MEMORY, Text->Data.TXT.dwStringCount * sizeof(PWSTR));
        Values = RtlAllocateHeap(RtlGetProcessHeap(), HEAP_ZERO_MEMORY, Text->Data.TXT.dwStringCount * sizeof(PWSTR));
        if (!Keys || !Values)
            goto Done;
        for (i = 0; i < Text->Data.TXT.dwStringCount; i++)
        {
            PWSTR String = Text->Data.TXT.pStringArray[i], Equal = wcschr(String, L'=');

            /* RFC 6763 6.4: a string without a key is ignored. */
            if (!*String || Equal == String)
                continue;
            Keys[Count] = String;
            if (Equal)
            {
                *Equal = UNICODE_NULL;
                Values[Count] = Equal + 1;
            }
            Count++;
        }
    }
    Instance = DnsServiceConstructInstance(Name, Service->Data.SRV.pNameTarget, Ip4, Ip6, Service->Data.SRV.wPort,
                                           Service->Data.SRV.wPriority, Service->Data.SRV.wWeight, Count,
                                           (PCWSTR *)Keys, (PCWSTR *)Values);
    for (i = 0; i < Count; i++)
    {
        if (Values[i])
            Values[i][-1] = L'=';
    }

Done:
    RtlFreeHeap(RtlGetProcessHeap(), 0, Keys);
    RtlFreeHeap(RtlGetProcessHeap(), 0, Values);
    return Instance;
}

BOOL
MdnsNextName(PWSTR *Name)
{
    PCWSTR Type = MdnsServiceType(*Name);
    WCHAR Suffix[16];
    SIZE_T Label, Digits, SuffixLength;
    ULONG Number = 1;
    PWSTR Fresh;

    if (!Type)
        return FALSE;
    Label = Type - *Name - 1;
    if (Label > 3 && (*Name)[Label - 1] == L')')
    {
        for (Digits = Label - 1; Digits > 0 && (*Name)[Digits - 1] >= L'0' && (*Name)[Digits - 1] <= L'9'; Digits--);
        if (Digits < Label - 1 && Digits > 2 && (*Name)[Digits - 1] == L'(' && (*Name)[Digits - 2] == L' ')
        {
            Number = wcstoul(*Name + Digits, NULL, 10);
            Label = Digits - 2;
        }
    }
    if (Number >= 9999)
        return FALSE;
    SuffixLength = swprintf(Suffix, ARRAYSIZE(Suffix), L" (%lu)", Number + 1);
    if (Label + SuffixLength > 63)
        Label = 63 - SuffixLength;
    Fresh = RtlAllocateHeap(RtlGetProcessHeap(), 0, (Label + SuffixLength + wcslen(Type) + 2) * sizeof(WCHAR));
    if (!Fresh)
        return FALSE;
    RtlCopyMemory(Fresh, *Name, Label * sizeof(WCHAR));
    wcscpy(Fresh + Label, Suffix);
    Fresh[Label + SuffixLength] = L'.';
    wcscpy(Fresh + Label + SuffixLength + 1, Type);
    RtlFreeHeap(RtlGetProcessHeap(), 0, *Name);
    *Name = Fresh;
    return TRUE;
}
