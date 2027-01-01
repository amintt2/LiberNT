/*
 * PROJECT:     LiberNT DNS API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Writing and reading DNS messages for callers that do their own transport
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"

#define NDEBUG
#include <debug.h>

#define DNS_CLASS_IN 1
#define DNS_MAX_LABEL 63
#define DNS_MAX_WIRE_NAME 255
/* The size Windows asks for, whatever the length of the question */
#define DNS_QUESTION_BUFFER_SIZE 1472
#define DNS_RCODE_STATUS(Code) (DNS_ERROR_RESPONSE_CODES_BASE + (Code))

static
INT
MessageEncodeName(PCSTR Name, PUCHAR Wire)
{
    INT Out = 0;

    if (!strcmp(Name, "."))
        Name++;
    while (*Name)
    {
        PCSTR End = strchr(Name, '.');
        SIZE_T Length = End ? (SIZE_T)(End - Name) : strlen(Name);

        if (!Length || Length > DNS_MAX_LABEL || Out + Length + 2 > DNS_MAX_WIRE_NAME)
            return -1;
        Wire[Out++] = (UCHAR)Length;
        RtlCopyMemory(Wire + Out, Name, Length);
        Out += (INT)Length;
        Name += Length;
        if (End)
            Name++;
    }
    Wire[Out++] = 0;
    return Out;
}

BOOL
WINAPI
DnsWriteQuestionToBuffer_UTF8(PDNS_MESSAGE_BUFFER pDnsBuffer, PDWORD pdwBufferSize, LPSTR pszName, WORD wType, WORD Xid,
                              BOOL fRecursionDesired)
{
    UCHAR Wire[DNS_MAX_WIRE_NAME + sizeof(DNS_WIRE_QUESTION)];
    INT Length;

    if (!pdwBufferSize || !pszName)
        return FALSE;
    Length = MessageEncodeName(pszName, Wire);
    if (Length < 0)
        return FALSE;
    Wire[Length++] = (UCHAR)(wType >> 8);
    Wire[Length++] = (UCHAR)wType;
    Wire[Length++] = 0;
    Wire[Length++] = DNS_CLASS_IN;

    if (!pDnsBuffer || *pdwBufferSize < DNS_QUESTION_BUFFER_SIZE)
    {
        *pdwBufferSize = DNS_QUESTION_BUFFER_SIZE;
        return FALSE;
    }
    RtlZeroMemory(&pDnsBuffer->MessageHead, sizeof(DNS_HEADER));
    pDnsBuffer->MessageHead.Xid = Xid;
    pDnsBuffer->MessageHead.RecursionDesired = fRecursionDesired != FALSE;
    pDnsBuffer->MessageHead.QuestionCount = 1;
    RtlCopyMemory(pDnsBuffer->MessageBody, Wire, Length);
    *pdwBufferSize = sizeof(DNS_HEADER) + Length;
    return TRUE;
}

BOOL
WINAPI
DnsWriteQuestionToBuffer_W(PDNS_MESSAGE_BUFFER pDnsBuffer, PDWORD pdwBufferSize, LPWSTR pszName, WORD wType, WORD Xid,
                           BOOL fRecursionDesired)
{
    CHAR Name[DNS_MAX_NAME_BUFFER_LENGTH * 3];

    if (!pszName || !WideCharToMultiByte(CP_UTF8, 0, pszName, -1, Name, sizeof(Name), NULL, NULL))
        return FALSE;
    return DnsWriteQuestionToBuffer_UTF8(pDnsBuffer, pdwBufferSize, Name, wType, Xid, fRecursionDesired);
}

DNS_STATUS
WINAPI
DnsExtractRecordsFromMessage_W(PDNS_MESSAGE_BUFFER pDnsBuffer, WORD wMessageLength, PDNS_RECORD *ppRecord)
{
    WCHAR Owner[DNS_MAX_NAME_BUFFER_LENGTH];
    const UCHAR *Packet = (const UCHAR *)pDnsBuffer;
    PDNS_RECORDW First = NULL, *Tail = &First, Record;
    ULONG Counts[3], Section, i;
    INT Offset = sizeof(DNS_HEADER);

    if (!pDnsBuffer || !ppRecord || wMessageLength < sizeof(DNS_HEADER))
        return ERROR_INVALID_PARAMETER;
    if (pDnsBuffer->MessageHead.ResponseCode)
        return DNS_RCODE_STATUS(pDnsBuffer->MessageHead.ResponseCode);
    if (!pDnsBuffer->MessageHead.AnswerCount)
        return DNS_ERROR_BAD_PACKET;

    for (i = 0; i < pDnsBuffer->MessageHead.QuestionCount; i++)
    {
        Offset = ResolverReadName(Packet, wMessageLength, Offset, Owner, ARRAYSIZE(Owner));
        if (Offset < 0 || Offset + (INT)sizeof(DNS_WIRE_QUESTION) > wMessageLength)
            return DNS_ERROR_BAD_PACKET;
        Offset += sizeof(DNS_WIRE_QUESTION);
    }

    Counts[0] = pDnsBuffer->MessageHead.AnswerCount;
    Counts[1] = pDnsBuffer->MessageHead.NameServerCount;
    Counts[2] = pDnsBuffer->MessageHead.AdditionalCount;
    for (Section = 0; Section < ARRAYSIZE(Counts); Section++)
    {
        for (i = 0; i < Counts[Section]; i++)
        {
            WORD Type, DataLength;
            DWORD Ttl;

            Offset = ResolverReadName(Packet, wMessageLength, Offset, Owner, ARRAYSIZE(Owner));
            if (Offset < 0 || Offset + (INT)sizeof(DNS_WIRE_RECORD) > wMessageLength)
                goto Malformed;
            Type = (WORD)((Packet[Offset] << 8) | Packet[Offset + 1]);
            Ttl = ((DWORD)Packet[Offset + 4] << 24) | (Packet[Offset + 5] << 16) | (Packet[Offset + 6] << 8) | Packet[Offset + 7];
            DataLength = (WORD)((Packet[Offset + 8] << 8) | Packet[Offset + 9]);
            Offset += sizeof(DNS_WIRE_RECORD);
            if (Offset + DataLength > wMessageLength)
                goto Malformed;
            if (ResolverCanParseType(Type))
            {
                Record = ResolverParseRecord(Packet, wMessageLength, Owner, Type, Ttl, Offset, DataLength);
                if (!Record)
                    goto Malformed;
                Record->Flags.S.Section = DnsSectionAnswer + Section;
                *Tail = Record;
                Tail = &Record->pNext;
            }
            Offset += DataLength;
        }
    }
    if (!First)
        return DNS_INFO_NO_RECORDS;
    *ppRecord = (PDNS_RECORD)First;
    return ERROR_SUCCESS;

Malformed:
    DnsIntFreeRecordList((PDNS_RECORD)First);
    return DNS_ERROR_BAD_PACKET;
}

DNS_STATUS
WINAPI
DnsExtractRecordsFromMessage_UTF8(PDNS_MESSAGE_BUFFER pDnsBuffer, WORD wMessageLength, PDNS_RECORD *ppRecord)
{
    PDNS_RECORD Wide, Narrow;
    DNS_STATUS Status;

    if (!ppRecord)
        return ERROR_INVALID_PARAMETER;
    Status = DnsExtractRecordsFromMessage_W(pDnsBuffer, wMessageLength, &Wide);
    if (Status != ERROR_SUCCESS)
        return Status;
    Narrow = DnsRecordSetCopyEx(Wide, DnsCharSetUnicode, DnsCharSetUtf8);
    DnsIntFreeRecordList(Wide);
    if (!Narrow)
        return ERROR_OUTOFMEMORY;
    *ppRecord = Narrow;
    return ERROR_SUCCESS;
}

DNS_STATUS
WINAPI
DnsIsFlatRecord(PDNS_RECORD pRecord, ULONG64 ullFlags, BOOL *pfFlat)
{
    UNREFERENCED_PARAMETER(ullFlags);

    if (!pRecord || !pfFlat)
        return ERROR_INVALID_PARAMETER;
    *pfFlat = ResolverIsFlatType(pRecord->wType);
    return ERROR_SUCCESS;
}

VOID
WINAPI
DnsQueryRawResultFree(DNS_QUERY_RAW_RESULT *queryResults)
{
    if (!queryResults)
        return;
    DnsIntFreeRecordList(queryResults->queryRecords);
    RtlFreeHeap(RtlGetProcessHeap(), 0, queryResults->queryRawResponse);
    RtlFreeHeap(RtlGetProcessHeap(), 0, queryResults);
}
