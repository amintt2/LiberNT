/*
 * PROJECT:     LiberNT DNS API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     What a single query may ask of the resolver instead of the configured servers
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#define DNS_MAX_SERVERS 32

typedef struct _RESOLVER_RAW
{
    PUCHAR Query;
    ULONG QueryLength;
    PUCHAR Response;
    ULONG ResponseLength;
    SOCKADDR_INET Server;
    BOOL Tcp;
    ULONG64 Options;
} RESOLVER_RAW, *PRESOLVER_RAW;

typedef struct _RESOLVER_OVERRIDE
{
    SOCKADDR_INET Servers[DNS_MAX_SERVERS];
    ULONG ServerCount;
    ULONG InterfaceIndex;
    volatile LONG *Cancelled;
    PRESOLVER_RAW Raw;
} RESOLVER_OVERRIDE, *PRESOLVER_OVERRIDE;

DNS_STATUS DnsIntResolveWith(LPCWSTR Name, WORD Type, DWORD Options, const RESOLVER_OVERRIDE *Override, PDNS_RECORDW *Result);
DNS_STATUS DnsIntResolveApplication(LPCWSTR Name, WORD Type, DWORD Options, PDNS_RECORDW *Result, PBOOL Exclusive);
