/*
 * PROJECT:     LiberNT DNS API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Dynamic update messages (RFC 2136)
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#define UPDATE_MAX_MESSAGE 16384

typedef struct _UPDATE_WRITER
{
    PUCHAR Data;
    INT Length;
    WORD Count;
} UPDATE_WRITER, *PUPDATE_WRITER;

BOOL UpdateBegin(PUPDATE_WRITER Writer, PUCHAR Data, WORD Id, PCWSTR Zone);
BOOL UpdateDeleteSet(PUPDATE_WRITER Writer, PCWSTR Name, WORD Type);
BOOL UpdateDeleteRecord(PUPDATE_WRITER Writer, const DNS_RECORDW *Record);
BOOL UpdateAddRecord(PUPDATE_WRITER Writer, const DNS_RECORDW *Record);
VOID UpdateFinish(PUPDATE_WRITER Writer);
BOOL UpdateReadReply(const UCHAR *Packet, INT Length, const UPDATE_WRITER *Request, DNS_STATUS *Status);
