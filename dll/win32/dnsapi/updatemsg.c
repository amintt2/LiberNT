/*
 * PROJECT:     LiberNT DNS API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Dynamic update messages (RFC 2136)
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"

#include "update.h"

#define UPDATE_OPCODE 5
#define UPDATE_CLASS_IN 1
#define UPDATE_CLASS_NONE 254
#define UPDATE_CLASS_ANY 255
#define UPDATE_MAX_WIRE_NAME 255

static
BOOL
UpdatePutBytes(PUPDATE_WRITER Writer, const VOID *Bytes, INT Count)
{
    if (Writer->Length + Count > UPDATE_MAX_MESSAGE)
        return FALSE;
    RtlCopyMemory(Writer->Data + Writer->Length, Bytes, Count);
    Writer->Length += Count;
    return TRUE;
}

static
BOOL
UpdatePutWord(PUPDATE_WRITER Writer, WORD Value)
{
    UCHAR Bytes[2] = { (UCHAR)(Value >> 8), (UCHAR)Value };

    return UpdatePutBytes(Writer, Bytes, sizeof(Bytes));
}

static
BOOL
UpdatePutDword(PUPDATE_WRITER Writer, DWORD Value)
{
    return UpdatePutWord(Writer, (WORD)(Value >> 16)) && UpdatePutWord(Writer, (WORD)Value);
}

static
BOOL
UpdatePutText(PUPDATE_WRITER Writer, PCWSTR Text, INT Chars, INT Limit)
{
    CHAR Bytes[256];
    INT Length = 0;

    if (Chars)
    {
        Length = WideCharToMultiByte(CP_UTF8, 0, Text, Chars, Bytes + 1, sizeof(Bytes) - 1, NULL, NULL);
        if (Length <= 0 || Length > Limit)
            return FALSE;
    }
    Bytes[0] = (CHAR)Length;
    return UpdatePutBytes(Writer, Bytes, Length + 1);
}

static
BOOL
UpdatePutName(PUPDATE_WRITER Writer, PCWSTR Name)
{
    INT Start = Writer->Length;
    static const UCHAR Root = 0;

    if (!Name)
        return FALSE;
    if (!wcscmp(Name, L"."))
        Name++;
    while (*Name)
    {
        PCWSTR End = Name;

        while (*End && *End != L'.')
            End++;
        if (End == Name || !UpdatePutText(Writer, Name, (INT)(End - Name), 63))
            return FALSE;
        Name = *End ? End + 1 : End;
    }
    return UpdatePutBytes(Writer, &Root, 1) && Writer->Length - Start <= UPDATE_MAX_WIRE_NAME;
}

static
BOOL
UpdatePutData(PUPDATE_WRITER Writer, const DNS_RECORDW *Record)
{
    DWORD i;

    switch (Record->wType)
    {
    case DNS_TYPE_A:
        return UpdatePutBytes(Writer, &Record->Data.A.IpAddress, sizeof(IP4_ADDRESS));

    case DNS_TYPE_AAAA:
        return UpdatePutBytes(Writer, &Record->Data.AAAA.Ip6Address, sizeof(IP6_ADDRESS));

    case DNS_TYPE_NS:
    case DNS_TYPE_CNAME:
    case DNS_TYPE_PTR:
    case DNS_TYPE_DNAME:
        return UpdatePutName(Writer, Record->Data.PTR.pNameHost);

    case DNS_TYPE_MX:
    case DNS_TYPE_AFSDB:
    case DNS_TYPE_RT:
        return UpdatePutWord(Writer, Record->Data.MX.wPreference) && UpdatePutName(Writer, Record->Data.MX.pNameExchange);

    case DNS_TYPE_SRV:
        return UpdatePutWord(Writer, Record->Data.SRV.wPriority) && UpdatePutWord(Writer, Record->Data.SRV.wWeight) &&
               UpdatePutWord(Writer, Record->Data.SRV.wPort) && UpdatePutName(Writer, Record->Data.SRV.pNameTarget);

    case DNS_TYPE_SOA:
        return UpdatePutName(Writer, Record->Data.SOA.pNamePrimaryServer) &&
               UpdatePutName(Writer, Record->Data.SOA.pNameAdministrator) &&
               UpdatePutDword(Writer, Record->Data.SOA.dwSerialNo) && UpdatePutDword(Writer, Record->Data.SOA.dwRefresh) &&
               UpdatePutDword(Writer, Record->Data.SOA.dwRetry) && UpdatePutDword(Writer, Record->Data.SOA.dwExpire) &&
               UpdatePutDword(Writer, Record->Data.SOA.dwDefaultTtl);

    case DNS_TYPE_HINFO:
    case DNS_TYPE_ISDN:
    case DNS_TYPE_TEXT:
    case DNS_TYPE_X25:
        for (i = 0; i < Record->Data.TXT.dwStringCount; i++)
        {
            PCWSTR Text = Record->Data.TXT.pStringArray[i];

            if (!Text || !UpdatePutText(Writer, Text, (INT)wcslen(Text), 255))
                return FALSE;
        }
        return Record->Data.TXT.dwStringCount != 0;
    }
    return FALSE;
}

static
BOOL
UpdatePutRecord(PUPDATE_WRITER Writer, PCWSTR Name, WORD Type, WORD Class, DWORD Ttl, const DNS_RECORDW *Record)
{
    INT Start = Writer->Length, Data;

    if (Writer->Count == MAXWORD || !UpdatePutName(Writer, Name) || !UpdatePutWord(Writer, Type) ||
        !UpdatePutWord(Writer, Class) || !UpdatePutDword(Writer, Ttl) || !UpdatePutWord(Writer, 0))
        goto Failure;
    Data = Writer->Length;
    if (Record && !UpdatePutData(Writer, Record))
        goto Failure;
    Writer->Data[Data - 2] = (UCHAR)((Writer->Length - Data) >> 8);
    Writer->Data[Data - 1] = (UCHAR)(Writer->Length - Data);
    Writer->Count++;
    return TRUE;

Failure:
    Writer->Length = Start;
    return FALSE;
}

BOOL
UpdateBegin(PUPDATE_WRITER Writer, PUCHAR Data, WORD Id, PCWSTR Zone)
{
    Writer->Data = Data;
    Writer->Length = 0;
    Writer->Count = 0;
    return UpdatePutWord(Writer, Id) && UpdatePutWord(Writer, UPDATE_OPCODE << 11) && UpdatePutWord(Writer, 1) &&
           UpdatePutWord(Writer, 0) && UpdatePutWord(Writer, 0) && UpdatePutWord(Writer, 0) &&
           UpdatePutName(Writer, Zone) && UpdatePutWord(Writer, DNS_TYPE_SOA) && UpdatePutWord(Writer, UPDATE_CLASS_IN);
}

BOOL
UpdateDeleteSet(PUPDATE_WRITER Writer, PCWSTR Name, WORD Type)
{
    return UpdatePutRecord(Writer, Name, Type, UPDATE_CLASS_ANY, 0, NULL);
}

BOOL
UpdateDeleteRecord(PUPDATE_WRITER Writer, const DNS_RECORDW *Record)
{
    return UpdatePutRecord(Writer, Record->pName, Record->wType, UPDATE_CLASS_NONE, 0, Record);
}

BOOL
UpdateAddRecord(PUPDATE_WRITER Writer, const DNS_RECORDW *Record)
{
    return UpdatePutRecord(Writer, Record->pName, Record->wType, UPDATE_CLASS_IN, Record->dwTtl, Record);
}

VOID
UpdateFinish(PUPDATE_WRITER Writer)
{
    Writer->Data[8] = (UCHAR)(Writer->Count >> 8);
    Writer->Data[9] = (UCHAR)Writer->Count;
}

static
BOOL
UpdateSameZone(const UCHAR *Packet, INT Length, const UPDATE_WRITER *Request)
{
    WCHAR Zone[DNS_MAX_NAME_BUFFER_LENGTH], Asked[DNS_MAX_NAME_BUFFER_LENGTH];
    INT End = ResolverReadName(Packet, Length, sizeof(DNS_HEADER), Zone, ARRAYSIZE(Zone));
    INT AskedEnd = ResolverReadName(Request->Data, Request->Length, sizeof(DNS_HEADER), Asked, ARRAYSIZE(Asked));

    return End > 0 && AskedEnd > 0 && End + 4 <= Length && !_wcsicmp(Zone, Asked) &&
           !memcmp(Packet + End, Request->Data + AskedEnd, 4);
}

BOOL
UpdateReadReply(const UCHAR *Packet, INT Length, const UPDATE_WRITER *Request, DNS_STATUS *Status)
{
    if (Length < (INT)sizeof(DNS_HEADER) || memcmp(Packet, Request->Data, sizeof(WORD)) || !(Packet[2] & 0x80) ||
        ((Packet[2] >> 3) & 0x0f) != UPDATE_OPCODE)
        return FALSE;
    /* RFC 2136 3.8: a server sends the zone back or leaves all sections out. */
    if ((Packet[4] || Packet[5]) && (Packet[4] || Packet[5] != 1 || !UpdateSameZone(Packet, Length, Request)))
        return FALSE;
    *Status = Packet[3] & 0x0f ? DNS_ERROR_RESPONSE_CODES_BASE + (Packet[3] & 0x0f) : ERROR_SUCCESS;
    return TRUE;
}
