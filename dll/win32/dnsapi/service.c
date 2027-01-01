/*
 * PROJECT:     LiberNT DNS API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     DNS service instances
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"

#define NDEBUG
#include <debug.h>

static
BOOL
ServiceCopyString(PCWSTR Source, PWSTR *Copy)
{
    *Copy = dns_strdup_w(Source);
    return !Source || *Copy;
}

static
BOOL
ServiceCopyProperties(PDNS_SERVICE_INSTANCE Instance, DWORD Count, PCWSTR *Keys, PCWSTR *Values)
{
    DWORD i;

    if (!Count)
        return TRUE;
    if (!Keys || !Values || Count > MAXDWORD / sizeof(PWSTR))
        return FALSE;
    Instance->keys = RtlAllocateHeap(RtlGetProcessHeap(), HEAP_ZERO_MEMORY, Count * sizeof(PWSTR));
    Instance->values = RtlAllocateHeap(RtlGetProcessHeap(), HEAP_ZERO_MEMORY, Count * sizeof(PWSTR));
    if (!Instance->keys || !Instance->values)
        return FALSE;
    Instance->dwPropertyCount = Count;
    for (i = 0; i < Count; i++)
    {
        if (!ServiceCopyString(Keys[i], &Instance->keys[i]) || !ServiceCopyString(Values[i], &Instance->values[i]))
            return FALSE;
    }
    return TRUE;
}

VOID
WINAPI
DnsServiceFreeInstance(PDNS_SERVICE_INSTANCE pInstance)
{
    DWORD i;

    if (!pInstance)
        return;
    for (i = 0; i < pInstance->dwPropertyCount; i++)
    {
        RtlFreeHeap(RtlGetProcessHeap(), 0, pInstance->keys[i]);
        RtlFreeHeap(RtlGetProcessHeap(), 0, pInstance->values[i]);
    }
    RtlFreeHeap(RtlGetProcessHeap(), 0, pInstance->keys);
    RtlFreeHeap(RtlGetProcessHeap(), 0, pInstance->values);
    RtlFreeHeap(RtlGetProcessHeap(), 0, pInstance->ip4Address);
    RtlFreeHeap(RtlGetProcessHeap(), 0, pInstance->ip6Address);
    RtlFreeHeap(RtlGetProcessHeap(), 0, pInstance->pszHostName);
    RtlFreeHeap(RtlGetProcessHeap(), 0, pInstance->pszInstanceName);
    RtlFreeHeap(RtlGetProcessHeap(), 0, pInstance);
}

PDNS_SERVICE_INSTANCE
WINAPI
DnsServiceConstructInstance(PCWSTR pServiceName, PCWSTR pHostName, PIP4_ADDRESS pIp4, PIP6_ADDRESS pIp6, WORD wPort,
                            WORD wPriority, WORD wWeight, DWORD dwPropertiesCount, PCWSTR *keys, PCWSTR *values)
{
    PDNS_SERVICE_INSTANCE Instance;

    if (!pServiceName)
        return NULL;
    Instance = RtlAllocateHeap(RtlGetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*Instance));
    if (!Instance)
        return NULL;
    Instance->wPort = wPort;
    Instance->wPriority = wPriority;
    Instance->wWeight = wWeight;
    if (!ServiceCopyString(pServiceName, &Instance->pszInstanceName) ||
        !ServiceCopyString(pHostName, &Instance->pszHostName) ||
        !ServiceCopyProperties(Instance, dwPropertiesCount, keys, values))
        goto Fail;
    if (pIp4)
    {
        Instance->ip4Address = RtlAllocateHeap(RtlGetProcessHeap(), 0, sizeof(*pIp4));
        if (!Instance->ip4Address)
            goto Fail;
        *Instance->ip4Address = *pIp4;
    }
    if (pIp6)
    {
        Instance->ip6Address = RtlAllocateHeap(RtlGetProcessHeap(), 0, sizeof(*pIp6));
        if (!Instance->ip6Address)
            goto Fail;
        *Instance->ip6Address = *pIp6;
    }
    return Instance;

Fail:
    DnsServiceFreeInstance(Instance);
    return NULL;
}

PDNS_SERVICE_INSTANCE
WINAPI
DnsServiceCopyInstance(PDNS_SERVICE_INSTANCE pOrig)
{
    PDNS_SERVICE_INSTANCE Copy;

    if (!pOrig)
        return NULL;
    Copy = DnsServiceConstructInstance(pOrig->pszInstanceName, pOrig->pszHostName, pOrig->ip4Address, pOrig->ip6Address,
                                       pOrig->wPort, pOrig->wPriority, pOrig->wWeight, pOrig->dwPropertyCount,
                                       (PCWSTR *)pOrig->keys, (PCWSTR *)pOrig->values);
    if (Copy)
        Copy->dwInterfaceIndex = pOrig->dwInterfaceIndex;
    return Copy;
}
