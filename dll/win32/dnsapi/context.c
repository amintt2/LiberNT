/*
 * COPYRIGHT:   See COPYING in the top level directory
 * PROJECT:     ReactOS system libraries
 * FILE:        lib/dnsapi/dnsapi/context.c
 * PURPOSE:     Context handles for dynamic updates
 * PROGRAMER:   Art Yerkes
 * UPDATE HISTORY:
 *              12/15/03 -- Created
 */

#include "precomp.h"

#define NDEBUG
#include <debug.h>

DNS_STATUS
WINAPI
DnsAcquireContextHandle_W(DWORD CredentialsFlags, PVOID Credentials, HANDLE *ContextHandle)
{
    PWINDNS_CONTEXT Context = RtlAllocateHeap(RtlGetProcessHeap(), 0, sizeof(*Context));

    /* TODO: use the credentials when secure updates (RFC 3645) exist */
    *ContextHandle = Context;
    if (!Context)
        return ERROR_OUTOFMEMORY;
    Context->CredentialsFlags = CredentialsFlags;
    return ERROR_SUCCESS;
}

DNS_STATUS
WINAPI
DnsAcquireContextHandle_UTF8(DWORD CredentialsFlags, PVOID Credentials, HANDLE *ContextHandle)
{
    return DnsAcquireContextHandle_W(CredentialsFlags, Credentials, ContextHandle);
}

DNS_STATUS
WINAPI
DnsAcquireContextHandle_A(DWORD CredentialsFlags, PVOID Credentials, HANDLE *ContextHandle)
{
    return DnsAcquireContextHandle_W(CredentialsFlags, Credentials, ContextHandle);
}

VOID
WINAPI
DnsReleaseContextHandle(HANDLE ContextHandle)
{
    RtlFreeHeap(RtlGetProcessHeap(), 0, ContextHandle);
}
