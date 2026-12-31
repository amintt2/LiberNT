/*
 * PROJECT:     LiberNT CryptoAPI
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Certificate trust list searches and usage checks
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdarg.h>
#include <windef.h>
#include <winbase.h>
#include <wincrypt.h>
#include "crypt32_private.h"

#define VERIFY_USAGE_FLAGS                                                                              \
    (CERT_VERIFY_INHIBIT_CTL_UPDATE_FLAG | CERT_VERIFY_TRUSTED_SIGNERS_FLAG | CERT_VERIFY_NO_TIME_CHECK_FLAG | \
     CERT_VERIFY_ALLOW_MORE_USAGE_FLAG)

typedef BOOL(WINAPI *PFN_VERIFY_CTL_USAGE)(DWORD, DWORD, void *, PCTL_USAGE, DWORD, PCTL_VERIFY_USAGE_PARA,
                                           PCTL_VERIFY_USAGE_STATUS);

static BOOL
CtlMatchesUsages(const CTL_USAGE *Listed, const CTL_USAGE *Wanted, BOOL Same)
{
    DWORD i, j;

    if (!Wanted->cUsageIdentifier)
        return TRUE;
    if (Same && Listed->cUsageIdentifier != Wanted->cUsageIdentifier)
        return FALSE;
    for (i = 0; i < Wanted->cUsageIdentifier; i++)
    {
        for (j = 0; j < Listed->cUsageIdentifier; j++)
        {
            if (!strcmp(Listed->rgpszUsageIdentifier[j], Wanted->rgpszUsageIdentifier[i]))
                break;
        }
        if (j == Listed->cUsageIdentifier)
            return FALSE;
    }
    return TRUE;
}

static BOOL
CtlMatchesListIdentifier(const CRYPT_DATA_BLOB *Listed, const CRYPT_DATA_BLOB *Wanted)
{
    if (!Wanted->cbData)
        return TRUE;
    if (Wanted->cbData == CTL_FIND_NO_LIST_ID_CBDATA)
        return !Listed->cbData;
    return Listed->cbData == Wanted->cbData && !memcmp(Listed->pbData, Wanted->pbData, Listed->cbData);
}

static BOOL
CtlIsSignedBy(PCCTL_CONTEXT Ctl, DWORD Index, CERT_INFO *Wanted)
{
    CERT_INFO *Signer;
    DWORD Size = 0;
    BOOL Matches;

    if (!CryptMsgGetParam(Ctl->hCryptMsg, CMSG_SIGNER_CERT_INFO_PARAM, Index, NULL, &Size) || !(Signer = CryptMemAlloc(Size)))
        return FALSE;
    Matches = CryptMsgGetParam(Ctl->hCryptMsg, CMSG_SIGNER_CERT_INFO_PARAM, Index, Signer, &Size) &&
              CertCompareCertificateName(X509_ASN_ENCODING, &Signer->Issuer, &Wanted->Issuer) &&
              CertCompareIntegerBlob(&Signer->SerialNumber, &Wanted->SerialNumber);
    CryptMemFree(Signer);
    return Matches;
}

static BOOL
CtlMatchesSigner(PCCTL_CONTEXT Ctl, CERT_INFO *Wanted)
{
    DWORD Count = 0, Size = sizeof(Count), i;

    if (!Wanted)
        return TRUE;
    if (!CryptMsgGetParam(Ctl->hCryptMsg, CMSG_SIGNER_COUNT_PARAM, 0, &Count, &Size))
        return FALSE;
    if (Wanted == CTL_FIND_NO_SIGNER_PTR)
        return !Count;
    for (i = 0; i < Count; i++)
    {
        if (CtlIsSignedBy(Ctl, i, Wanted))
            return TRUE;
    }
    return FALSE;
}

BOOL
CtlIsSearchValid(DWORD Type, const void *Parameter)
{
    const CTL_FIND_SUBJECT_PARA *Subject = Parameter;

    if (Type == CTL_FIND_USAGE)
        return Parameter && ((const CTL_FIND_USAGE_PARA *)Parameter)->cbSize >= sizeof(CTL_FIND_USAGE_PARA);
    return Subject && Subject->cbSize >= sizeof(*Subject) && Subject->pvSubject &&
           (Subject->dwSubjectType == CTL_CERT_SUBJECT_TYPE || Subject->dwSubjectType == CTL_ANY_SUBJECT_TYPE) &&
           (!Subject->pUsagePara || CtlIsSearchValid(CTL_FIND_USAGE, Subject->pUsagePara));
}

BOOL
CtlMatchesUsage(PCCTL_CONTEXT Ctl, DWORD Type, DWORD Flags, const void *Parameter)
{
    const CTL_FIND_USAGE_PARA *Para = Parameter;

    return CtlMatchesUsages(&Ctl->pCtlInfo->SubjectUsage, &Para->SubjectUsage, (Flags & CTL_FIND_SAME_USAGE_FLAG) != 0) &&
           CtlMatchesListIdentifier(&Ctl->pCtlInfo->ListIdentifier, &Para->ListIdentifier) &&
           CtlMatchesSigner(Ctl, Para->pSigner);
}

BOOL
CtlMatchesSubject(PCCTL_CONTEXT Ctl, DWORD Type, DWORD Flags, const void *Parameter)
{
    const CTL_FIND_SUBJECT_PARA *Para = Parameter;

    return (!Para->pUsagePara || CtlMatchesUsage(Ctl, CTL_FIND_USAGE, Flags, Para->pUsagePara)) &&
           CertFindSubjectInCTL(X509_ASN_ENCODING | PKCS_7_ASN_ENCODING, Para->dwSubjectType, Para->pvSubject, Ctl, 0);
}

static BOOL
CtlIsTimeValid(PCCTL_CONTEXT Ctl)
{
    const FILETIME *Next = &Ctl->pCtlInfo->NextUpdate;
    FILETIME Now;

    GetSystemTimeAsFileTime(&Now);
    return CompareFileTime(&Ctl->pCtlInfo->ThisUpdate, &Now) <= 0 &&
           ((!Next->dwLowDateTime && !Next->dwHighDateTime) || CompareFileTime(&Now, Next) <= 0);
}

static HCERTSTORE
CtlOpenSignerStores(const CTL_VERIFY_USAGE_PARA *Para, DWORD Flags)
{
    static const PCWSTR SystemStores[] = { L"Trust", L"CA", L"Root", L"SPC" };
    HCERTSTORE Signers = CertOpenStore(CERT_STORE_PROV_COLLECTION, 0, 0, CERT_STORE_CREATE_NEW_FLAG, NULL), Store;
    DWORD i;

    if (!Signers)
        return NULL;
    for (i = 0; Para && i < Para->cSignerStore; i++)
        CertAddStoreToCollection(Signers, Para->rghSignerStore[i], 0, 0);
    for (i = 0; !(Flags & CERT_VERIFY_TRUSTED_SIGNERS_FLAG) && i < ARRAYSIZE(SystemStores); i++)
    {
        Store = CertOpenStore(CERT_STORE_PROV_SYSTEM_W, 0, 0, CERT_SYSTEM_STORE_CURRENT_USER | CERT_STORE_READONLY_FLAG,
                              SystemStores[i]);
        if (!Store)
            continue;
        CertAddStoreToCollection(Signers, Store, 0, 0);
        CertCloseStore(Store, 0);
    }
    return Signers;
}

static DWORD
CtlVerifyEntry(PCCTL_CONTEXT Ctl, DWORD SubjectType, void *Subject, DWORD Flags, HCERTSTORE Signers,
               CTL_VERIFY_USAGE_STATUS *Status)
{
    const DWORD SignerFlags = (Flags & CERT_VERIFY_TRUSTED_SIGNERS_FLAG) ? CMSG_TRUSTED_SIGNER_FLAG : 0;
    const CTL_ENTRY *Entry =
        CertFindSubjectInCTL(X509_ASN_ENCODING | PKCS_7_ASN_ENCODING, SubjectType, Subject, Ctl, 0);
    DWORD SignerIndex = 0;

    if (!Entry)
        return CRYPT_E_NOT_IN_CTL;
    if (!(Flags & CERT_VERIFY_NO_TIME_CHECK_FLAG) && !CtlIsTimeValid(Ctl))
        return CRYPT_E_VERIFY_USAGE_OFFLINE;
    if (!CryptMsgGetAndVerifySigner(Ctl->hCryptMsg, 1, &Signers, SignerFlags, Status->ppSigner, &SignerIndex))
        return CRYPT_E_NO_TRUSTED_SIGNER;
    Status->dwCtlEntryIndex = Entry - Ctl->pCtlInfo->rgCTLEntry;
    Status->dwSignerIndex = SignerIndex;
    if (Status->ppCtl)
        *Status->ppCtl = CertDuplicateCTLContext(Ctl);
    return ERROR_SUCCESS;
}

static DWORD
CtlVerifyUsage(DWORD SubjectType, void *Subject, const CTL_USAGE *Usage, DWORD Flags, const CTL_VERIFY_USAGE_PARA *Para,
               CTL_VERIFY_USAGE_STATUS *Status)
{
    const DWORD FindFlags = (Flags & CERT_VERIFY_ALLOW_MORE_USAGE_FLAG) ? 0 : CTL_FIND_SAME_USAGE_FLAG;
    static const DWORD Order[] = { CRYPT_E_NO_VERIFY_USAGE_CHECK, CRYPT_E_NOT_IN_CTL, CRYPT_E_VERIFY_USAGE_OFFLINE,
                                   CRYPT_E_NO_TRUSTED_SIGNER };
    const BOOL System = !Para || !Para->cCtlStore;
    CTL_FIND_USAGE_PARA Find = { sizeof(Find), *Usage };
    HCERTSTORE Trust = NULL, Signers = CtlOpenSignerStores(Para, Flags);
    DWORD Best = 0, Error = Order[0], i, j;
    PCCTL_CONTEXT Ctl;

    if (!Signers)
        return CRYPT_E_NO_VERIFY_USAGE_CHECK;
    if (Para)
        Find.ListIdentifier = Para->ListIdentifier;
    if (System)
        Trust = CertOpenStore(CERT_STORE_PROV_SYSTEM_W, 0, 0, CERT_SYSTEM_STORE_CURRENT_USER | CERT_STORE_READONLY_FLAG, L"Trust");
    for (i = 0; Error && i < (System ? 1 : Para->cCtlStore); i++)
    {
        HCERTSTORE Store = System ? Trust : Para->rghCtlStore[i];

        Ctl = NULL;
        while (Error && Store && (Ctl = CertFindCTLInStore(Store, X509_ASN_ENCODING | PKCS_7_ASN_ENCODING, FindFlags, CTL_FIND_USAGE,
                                                           &Find, Ctl)))
        {
            Error = CtlVerifyEntry(Ctl, SubjectType, Subject, Flags, Signers, Status);
            for (j = Best + 1; j < ARRAYSIZE(Order); j++)
            {
                if (Error == Order[j])
                    Best = j;
            }
        }
        CertFreeCTLContext(Ctl);
    }
    if (Trust)
        CertCloseStore(Trust, 0);
    CertCloseStore(Signers, 0);
    return Error ? Order[Best] : ERROR_SUCCESS;
}

static void
CtlResetStatus(CTL_VERIFY_USAGE_STATUS *Status)
{
    Status->dwError = ERROR_SUCCESS;
    Status->dwFlags = 0;
    Status->dwCtlEntryIndex = 0;
    Status->dwSignerIndex = 0;
    if (Status->ppCtl)
        *Status->ppCtl = NULL;
    if (Status->ppSigner)
        *Status->ppSigner = NULL;
}

static BOOL
CtlAskDefaultProviders(HCRYPTOIDFUNCSET FunctionSet, DWORD EncodingType, DWORD SubjectType, void *Subject, CTL_USAGE *Usage,
                       DWORD Flags, CTL_VERIFY_USAGE_PARA *Para, CTL_VERIFY_USAGE_STATUS *Status)
{
    PFN_VERIFY_CTL_USAGE Function;
    HCRYPTOIDFUNCADDR Address;
    BOOL Trusted = FALSE;
    DWORD Length = 0;
    PWSTR List, Dll;

    if (!CryptGetDefaultOIDDllList(FunctionSet, EncodingType, NULL, &Length) || !(List = CryptMemAlloc(Length * sizeof(WCHAR))))
        return FALSE;
    if (CryptGetDefaultOIDDllList(FunctionSet, EncodingType, List, &Length))
    {
        for (Dll = List; !Trusted && *Dll; Dll += lstrlenW(Dll) + 1)
        {
            if (!CryptGetDefaultOIDFunctionAddress(FunctionSet, EncodingType, Dll, 0, (void **)&Function, &Address))
                continue;
            CtlResetStatus(Status);
            Trusted = Function(EncodingType, SubjectType, Subject, Usage, Flags, Para, Status);
            CryptFreeOIDFunctionAddress(Address, 0);
        }
    }
    CryptMemFree(List);
    return Trusted;
}

BOOL WINAPI
CertVerifyCTLUsage(DWORD EncodingType, DWORD SubjectType, void *Subject, PCTL_USAGE Usage, DWORD Flags,
                   PCTL_VERIFY_USAGE_PARA Para, PCTL_VERIFY_USAGE_STATUS Status)
{
    HCRYPTOIDFUNCSET FunctionSet;
    PFN_VERIFY_CTL_USAGE Function = NULL;
    HCRYPTOIDFUNCADDR Address = NULL;
    BOOL Trusted;

    if (!Status || Status->cbSize < sizeof(*Status) || (Para && Para->cbSize < sizeof(*Para)) || !Subject || !Usage ||
        !Usage->cUsageIdentifier ||
        (SubjectType != CTL_CERT_SUBJECT_TYPE && SubjectType != CTL_ANY_SUBJECT_TYPE) || (Flags & ~VERIFY_USAGE_FLAGS))
    {
        SetLastError(E_INVALIDARG);
        return FALSE;
    }
    CtlResetStatus(Status);

    FunctionSet = CryptInitOIDFunctionSet(CRYPT_OID_VERIFY_CTL_USAGE_FUNC, 0);
    if (!FunctionSet)
    {
        Status->dwError = ERROR_OUTOFMEMORY;
        SetLastError(ERROR_OUTOFMEMORY);
        return FALSE;
    }
    if (CryptGetOIDFunctionAddress(FunctionSet, EncodingType, Usage->rgpszUsageIdentifier[0], 0, (void **)&Function, &Address))
    {
        Trusted = Function(EncodingType, SubjectType, Subject, Usage, Flags, Para, Status);
        CryptFreeOIDFunctionAddress(Address, 0);
        return Trusted;
    }
    if (CtlAskDefaultProviders(FunctionSet, EncodingType, SubjectType, Subject, Usage, Flags, Para, Status))
        return TRUE;
    CtlResetStatus(Status);
    Status->dwError = CtlVerifyUsage(SubjectType, Subject, Usage, Flags, Para, Status);
    if (Status->dwError)
        SetLastError(Status->dwError);
    return !Status->dwError;
}
