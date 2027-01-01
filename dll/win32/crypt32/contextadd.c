/*
 * PROJECT:     LiberNT CryptoAPI
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Adding CRLs, trust lists and links to them to a store
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdarg.h>
#include <windef.h>
#include <winbase.h>
#include <wincrypt.h>
#include "crypt32_private.h"

typedef struct _CONTEXT_KIND
{
    const WINE_CONTEXT_INTERFACE **Interface;
    const CONTEXT_FUNCS *(*GetFunctions)(const WINECRYPT_CERTSTORE *Store);
    const FILETIME *(*GetUpdateTime)(const void *Context);
} CONTEXT_KIND;

static const CONTEXT_FUNCS *
CrlGetFunctions(const WINECRYPT_CERTSTORE *Store)
{
    return &Store->vtbl->crls;
}

static const FILETIME *
CrlGetUpdateTime(const void *Context)
{
    return &((PCCRL_CONTEXT)Context)->pCrlInfo->ThisUpdate;
}

static const CONTEXT_FUNCS *
CtlGetFunctions(const WINECRYPT_CERTSTORE *Store)
{
    return &Store->vtbl->ctls;
}

static const FILETIME *
CtlGetUpdateTime(const void *Context)
{
    return &((PCCTL_CONTEXT)Context)->pCtlInfo->ThisUpdate;
}

static const CONTEXT_KIND CrlKind = { &pCRLInterface, CrlGetFunctions, CrlGetUpdateTime };
static const CONTEXT_KIND CtlKind = { &pCTLInterface, CtlGetFunctions, CtlGetUpdateTime };

static BOOL
ContextIsRefused(const CONTEXT_KIND *Kind, const void *Existing, const void *Context, DWORD Disposition)
{
    switch (Disposition)
    {
        case CERT_STORE_ADD_NEW:
            return Existing != NULL;
        case CERT_STORE_ADD_NEWER:
        case CERT_STORE_ADD_NEWER_INHERIT_PROPERTIES:
            return Existing && CompareFileTime(Kind->GetUpdateTime(Existing), Kind->GetUpdateTime(Context)) >= 0;
        default:
            return FALSE;
    }
}

static BOOL
ContextInsert(const CONTEXT_KIND *Kind, WINECRYPT_CERTSTORE *Store, const void *Context, const void *Existing, BOOL Inherit,
              BOOL Link, const void **Added)
{
    context_t *New;

    if (!Store)
    {
        if (Added)
            *Added = (*Kind->Interface)->duplicateContext(Context);
        return TRUE;
    }
    if (!Kind->GetFunctions(Store)->addContext(Store, context_from_ptr(Context), Existing ? context_from_ptr(Existing) : NULL,
                                               &New, Link))
        return FALSE;
    if (Existing && Inherit)
        Context_CopyProperties(context_ptr(New), Existing);
    CertControlStore(Store, CERT_STORE_CTRL_COMMIT_FORCE_FLAG, CERT_STORE_CTRL_COMMIT, NULL);
    if (Added)
        *Added = context_ptr(New);
    else
        Context_Release(New);
    return TRUE;
}

static BOOL
ContextAddToStore(const CONTEXT_KIND *Kind, WINECRYPT_CERTSTORE *Store, const void *Context, DWORD Disposition, BOOL Link,
                  const void **Added)
{
    const BOOL Inherit = Disposition == CERT_STORE_ADD_REPLACE_EXISTING_INHERIT_PROPERTIES ||
                         Disposition == CERT_STORE_ADD_NEWER_INHERIT_PROPERTIES;
    const void *Existing = NULL;
    BOOL Success = TRUE;

    if (Disposition < CERT_STORE_ADD_NEW || Disposition > CERT_STORE_ADD_NEWER_INHERIT_PROPERTIES)
    {
        SetLastError(E_INVALIDARG);
        return FALSE;
    }
    if (Disposition != CERT_STORE_ADD_ALWAYS)
        Existing = (*Kind->Interface)->findContextByContext(Store, Context);

    if (ContextIsRefused(Kind, Existing, Context, Disposition))
    {
        SetLastError(CRYPT_E_EXISTS);
        Success = FALSE;
    }
    else if (Existing && Disposition == CERT_STORE_ADD_USE_EXISTING)
    {
        Context_CopyProperties(Existing, Context);
        if (Added)
            *Added = (*Kind->Interface)->duplicateContext(Existing);
    }
    else
        Success = ContextInsert(Kind, Store, Context, Existing, Inherit, Link, Added);
    if (Existing)
        (*Kind->Interface)->freeContext(Existing);
    return Success;
}

static BOOL
ContextLinkToStore(const CONTEXT_KIND *Kind, WINECRYPT_CERTSTORE *Store, const void *Context, DWORD Disposition,
                   const void **Added)
{
    if (!Store || Store->dwMagic != WINE_CRYPTCERTSTORE_MAGIC || Store->type == StoreTypeCollection || !Context)
    {
        SetLastError(E_INVALIDARG);
        return FALSE;
    }
    return ContextAddToStore(Kind, Store, Context, Disposition, TRUE, Added);
}

BOOL WINAPI
CertAddCRLContextToStore(HCERTSTORE Store, PCCRL_CONTEXT Context, DWORD Disposition, PCCRL_CONTEXT *Added)
{
    if (!Disposition)
    {
        SetLastError(STATUS_ACCESS_VIOLATION);
        return FALSE;
    }
    return ContextAddToStore(&CrlKind, Store, Context, Disposition, FALSE, (const void **)Added);
}

BOOL WINAPI
CertAddCTLContextToStore(HCERTSTORE Store, PCCTL_CONTEXT Context, DWORD Disposition, PCCTL_CONTEXT *Added)
{
    return ContextAddToStore(&CtlKind, Store, Context, Disposition, FALSE, (const void **)Added);
}

BOOL WINAPI
CertAddCRLLinkToStore(HCERTSTORE Store, PCCRL_CONTEXT Context, DWORD Disposition, PCCRL_CONTEXT *Added)
{
    return ContextLinkToStore(&CrlKind, Store, Context, Disposition, (const void **)Added);
}

BOOL WINAPI
CertAddCTLLinkToStore(HCERTSTORE Store, PCCTL_CONTEXT Context, DWORD Disposition, PCCTL_CONTEXT *Added)
{
    return ContextLinkToStore(&CtlKind, Store, Context, Disposition, (const void **)Added);
}
