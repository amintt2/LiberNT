/*
 * PROJECT:     LiberNT DNS API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Protection of queries against answers from other hosts
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#define DNS_MAX_LINK_PREFIXES 64

typedef struct _DNS_LINK_PREFIX
{
    SOCKADDR_INET Address;
    ULONG Index;
    UCHAR Length;
} DNS_LINK_PREFIX, *PDNS_LINK_PREFIX;

typedef struct _DNS_LINK_PREFIXES
{
    DNS_LINK_PREFIX Prefixes[DNS_MAX_LINK_PREFIXES];
    ULONG Count;
} DNS_LINK_PREFIXES, *PDNS_LINK_PREFIXES;

BOOL DnsIntRandomId(PWORD Id);
VOID DnsIntBindRandomPort(SOCKET Socket, ADDRESS_FAMILY Family);
VOID DnsIntAddLinkPrefix(PDNS_LINK_PREFIXES Links, ULONG Index, const SOCKADDR *Address, UCHAR Length);
BOOL DnsIntIsOnLink(const DNS_LINK_PREFIXES *Links, ULONG Index, const SOCKADDR_INET *From);
