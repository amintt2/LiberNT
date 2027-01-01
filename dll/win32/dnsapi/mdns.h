/*
 * PROJECT:     LiberNT DNS API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Multicast DNS messages
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#define MDNS_MAX_MESSAGE 1440
#define MDNS_MAX_PACKET 9000
#define MDNS_MAX_QUESTIONS 32
#define MDNS_MAX_RECORDS 128
#define MDNS_TTL_HOST 120
#define MDNS_TTL_OTHER 4500

typedef struct _MDNS_WRITER
{
    UCHAR Data[MDNS_MAX_MESSAGE];
    INT Length;
    WORD Counts[4];
} MDNS_WRITER, *PMDNS_WRITER;

typedef struct _MDNS_QUESTION
{
    WCHAR Name[DNS_MAX_NAME_BUFFER_LENGTH];
    WORD Type;
} MDNS_QUESTION, *PMDNS_QUESTION;

typedef struct _MDNS_MESSAGE
{
    WORD Id;
    BOOL Response;
    ULONG QuestionCount;
    MDNS_QUESTION Questions[MDNS_MAX_QUESTIONS];
    PDNS_RECORDW Records;
} MDNS_MESSAGE, *PMDNS_MESSAGE;

VOID MdnsBegin(PMDNS_WRITER Writer, WORD Id, BOOL Response);
BOOL MdnsAddQuestion(PMDNS_WRITER Writer, PCWSTR Name, WORD Type);
BOOL MdnsAddRecord(PMDNS_WRITER Writer, DNS_SECTION Section, const DNS_RECORDW *Record, DWORD Ttl, BOOL Flush);
VOID MdnsFinish(PMDNS_WRITER Writer);
BOOL MdnsParse(const UCHAR *Packet, INT Length, PMDNS_MESSAGE Message);
BOOL MdnsSameName(PCWSTR Left, PCWSTR Right);
BOOL MdnsSameData(const DNS_RECORDW *Left, const DNS_RECORDW *Right);
BOOL MdnsMatches(const DNS_RECORDW *Record, PCWSTR Name, WORD Type);
PDNS_RECORDW MdnsSelect(PDNS_RECORDW Records, PCWSTR Name, WORD Type);
PCWSTR MdnsServiceType(PCWSTR InstanceName);
PDNS_RECORDW MdnsServiceRecords(const DNS_SERVICE_INSTANCE *Instance);
PDNS_SERVICE_INSTANCE MdnsInstanceFromRecords(PCWSTR Name, PDNS_RECORDW Records);
BOOL MdnsNextName(PWSTR *Name);
