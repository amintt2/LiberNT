/*
 * PROJECT:     LiberNT crypt32
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Distrust of the certificates blocked in the Disallowed store
 * COPYRIGHT:   Copyright 2026 Ahmed ARIF <arif.ing@outlook.com>
 */

#include <stdarg.h>
#include <windef.h>
#include <winbase.h>
#include <winreg.h>
#include <wincrypt.h>
#include "wine/debug.h"
#include "crypt32_private.h"

WINE_DEFAULT_DEBUG_CHANNEL(chain);

#define SIGNATURE_HASH_SIZE 64
#define KEY_HASH_SIZE 16

typedef struct _BLOCKED_SUBJECT
{
    PCCERT_CONTEXT Certificate;
    CRYPT_HASH_BLOB Signature;
    BYTE SignatureHash[SIGNATURE_HASH_SIZE];
    BYTE KeyHash[KEY_HASH_SIZE];
} BLOCKED_SUBJECT;

/* A missing key is an empty store, every other failure is an error: an unreadable list must not count as empty */
static BOOL
ReadContexts(HKEY StoreKey, PCWSTR Name, DWORD Type, HCERTSTORE Store)
{
    DWORD Count = 0, Read = 0;
    HKEY Key;
    LSTATUS Status = RegOpenKeyExW(StoreKey, Name, 0, KEY_READ, &Key);

    if (Status == ERROR_FILE_NOT_FOUND)
        return TRUE;
    if (Status == ERROR_SUCCESS)
    {
        HCERTSTORE Part = CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, CERT_STORE_CREATE_NEW_FLAG, NULL);

        Status = Part ? RegQueryInfoKeyW(Key, NULL, NULL, NULL, &Count, NULL, NULL, NULL, NULL, NULL, NULL, NULL) :
                        ERROR_OUTOFMEMORY;
        if (Status == ERROR_SUCCESS)
        {
            PCCERT_CONTEXT Certificate = NULL;
            PCCTL_CONTEXT Ctl = NULL;

            /* One entry that cannot be opened or read may be the one that blocks this certificate */
            Status = CRYPT_RegReadSerializedFromReg(Key, Type, Part, CERT_STORE_ADD_ALWAYS);
            while ((Certificate = CertEnumCertificatesInStore(Part, Certificate)))
                Read += CertAddCertificateContextToStore(Store, Certificate, CERT_STORE_ADD_ALWAYS, NULL);
            while ((Ctl = CertEnumCTLsInStore(Part, Ctl)))
                Read += CertAddCTLContextToStore(Store, Ctl, CERT_STORE_ADD_ALWAYS, NULL);
            /* TODO: INFO_NEEDED: the form of an entry without a certificate, which has a hash only */
            if (Read < Count)
                ERR("%lu of %lu entries of the Disallowed store are not understood\n", Count - Read, Count);
        }
        CertCloseStore(Part, 0);
        RegCloseKey(Key);
    }
    SetLastError(Status);
    return Status == ERROR_SUCCESS;
}

static HCERTSTORE
ReadDisallowedStore(DWORD Location)
{
    static const struct { HKEY Root; PCWSTR Path; } Keys[] =
    {
        { HKEY_LOCAL_MACHINE, L"Software\\Microsoft\\SystemCertificates\\Disallowed" },
        { HKEY_LOCAL_MACHINE, L"Software\\Policies\\Microsoft\\SystemCertificates\\Disallowed" },
        { HKEY_LOCAL_MACHINE, L"Software\\Microsoft\\EnterpriseCertificates\\Disallowed" },
        { HKEY_CURRENT_USER, L"Software\\Microsoft\\SystemCertificates\\Disallowed" },
        { HKEY_CURRENT_USER, L"Software\\Policies\\Microsoft\\SystemCertificates\\Disallowed" },
    };
    HCERTSTORE Store = CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, CERT_STORE_CREATE_NEW_FLAG, NULL);
    DWORD i;

    for (i = 0; Store && i < ARRAY_SIZE(Keys); i++)
    {
        LSTATUS Status;
        HKEY Key;
        BOOL Ret;

        if (Keys[i].Root == HKEY_CURRENT_USER && Location != CERT_SYSTEM_STORE_CURRENT_USER)
            continue;
        Status = RegOpenKeyExW(Keys[i].Root, Keys[i].Path, 0, KEY_READ, &Key);
        if (Status == ERROR_FILE_NOT_FOUND)
            continue;
        SetLastError(Status);
        Ret = Status == ERROR_SUCCESS;
        if (Ret)
        {
            Ret = ReadContexts(Key, L"Certificates", CERT_STORE_CERTIFICATE_CONTEXT_FLAG, Store) &&
                  ReadContexts(Key, L"CTLs", CERT_STORE_CTL_CONTEXT_FLAG, Store);
            RegCloseKey(Key);
        }
        if (!Ret)
        {
            DWORD Error = GetLastError();

            ERR("The Disallowed store %s cannot be read, error %lu\n", debugstr_w(Keys[i].Path), Error);
            CertCloseStore(Store, 0);
            SetLastError(Error);
            Store = NULL;
        }
    }
    return Store;
}

static BOOL
HasProperty(PCCERT_CONTEXT Certificate, DWORD Property)
{
    DWORD Id = 0;

    while ((Id = CertEnumCertificateContextProperties(Certificate, Id)))
    {
        if (Id == Property)
            return TRUE;
    }
    return FALSE;
}

static BOOL
IsBlockedByCertificate(const BLOCKED_SUBJECT *Subject, PCCERT_CONTEXT Entry)
{
    BYTE Hash[SIGNATURE_HASH_SIZE];
    DWORD Size = sizeof(Hash);

    if (Entry->cbCertEncoded == Subject->Certificate->cbCertEncoded &&
        !memcmp(Entry->pbCertEncoded, Subject->Certificate->pbCertEncoded, Entry->cbCertEncoded))
        return TRUE;
    /* Only an entry that names a key blocks every certificate of that key */
    if (HasProperty(Entry, CERT_SUBJECT_PUBLIC_KEY_MD5_HASH_PROP_ID) &&
        CertGetCertificateContextProperty(Entry, CERT_SUBJECT_PUBLIC_KEY_MD5_HASH_PROP_ID, Hash, &Size) &&
        Size == KEY_HASH_SIZE && !memcmp(Hash, Subject->KeyHash, Size))
        return TRUE;
    Size = sizeof(Hash);
    return Subject->Signature.cbData &&
           CertGetCertificateContextProperty(Entry, CERT_SIGNATURE_HASH_PROP_ID, Hash, &Size) &&
           Size == Subject->Signature.cbData && !memcmp(Hash, Subject->SignatureHash, Size);
}

/* A trust list blocks its subjects only when it says so; in a list for another usage the list itself is blocked */
static BOOL
IsBlockedByList(const BLOCKED_SUBJECT *Subject, PCCTL_CONTEXT List, BOOL *Blocked)
{
    const CTL_INFO *Info = List->pCtlInfo;
    CTL_ANY_SUBJECT_INFO Any = { Info->SubjectAlgorithm, Subject->Signature };
    DWORD i;

    for (i = 0; i < Info->SubjectUsage.cUsageIdentifier; i++)
    {
        if (!strcmp(Info->SubjectUsage.rgpszUsageIdentifier[i], szOID_DISALLOWED_LIST))
            break;
    }
    if (i == Info->SubjectUsage.cUsageIdentifier)
        return TRUE;
    if (Info->SubjectAlgorithm.pszObjId && !strcmp(Info->SubjectAlgorithm.pszObjId, szOID_DISALLOWED_HASH))
    {
        if (!Subject->Signature.cbData)
            return TRUE;
        *Blocked = CertFindSubjectInCTL(List->dwMsgAndCertEncodingType, CTL_ANY_SUBJECT_TYPE, &Any, List, 0) != NULL;
    }
    else
    {
        *Blocked = CertFindSubjectInCTL(List->dwMsgAndCertEncodingType, CTL_CERT_SUBJECT_TYPE,
                                        (void *)Subject->Certificate, List, 0) != NULL;
    }
    /* A list with a hash algorithm that is not known here cannot be checked */
    return *Blocked || GetLastError() == CRYPT_E_NOT_FOUND;
}

static BOOL
IsBlocked(HCERTSTORE Store, PCCERT_CONTEXT Certificate, BOOL *Blocked)
{
    BLOCKED_SUBJECT Subject;
    PCCERT_CONTEXT Entry = NULL;
    PCCTL_CONTEXT List = NULL;
    DWORD Size = sizeof(Subject.KeyHash);
    BOOL Ret = TRUE;

    *Blocked = FALSE;
    /* The properties of the caller's context can be set to anything, those of a new one come from the certificate */
    Subject.Certificate = CertCreateCertificateContext(Certificate->dwCertEncodingType, Certificate->pbCertEncoded,
                                                       Certificate->cbCertEncoded);
    if (!Subject.Certificate)
        return FALSE;
    if (!CertGetCertificateContextProperty(Subject.Certificate, CERT_SUBJECT_PUBLIC_KEY_MD5_HASH_PROP_ID,
                                           Subject.KeyHash, &Size))
    {
        CertFreeCertificateContext(Subject.Certificate);
        return FALSE;
    }
    Subject.Signature.pbData = Subject.SignatureHash;
    Subject.Signature.cbData = sizeof(Subject.SignatureHash);
    if (!CertGetCertificateContextProperty(Subject.Certificate, CERT_SIGNATURE_HASH_PROP_ID, Subject.SignatureHash,
                                           &Subject.Signature.cbData))
    {
        DWORD Error = GetLastError();

        /* A signature of an unknown algorithm cannot be verified either, and the chain already has that error */
        if (Error != NTE_BAD_ALGID)
        {
            CertFreeCertificateContext(Subject.Certificate);
            SetLastError(Error);
            return FALSE;
        }
        Subject.Signature.cbData = 0;
    }

    while (!*Blocked && (Entry = CertEnumCertificatesInStore(Store, Entry)))
        *Blocked = IsBlockedByCertificate(&Subject, Entry);
    if (Entry)
        CertFreeCertificateContext(Entry);
    while (Ret && !*Blocked && (List = CertEnumCTLsInStore(Store, List)))
        Ret = IsBlockedByList(&Subject, List, Blocked);
    if (List)
    {
        DWORD Error = GetLastError();

        CertFreeCTLContext(List);
        SetLastError(Error);
    }
    CertFreeCertificateContext(Subject.Certificate);
    return Ret;
}

static BOOL
CheckChain(HCERTSTORE Store, CERT_CHAIN_CONTEXT *Chain)
{
    DWORD i, j;
    BOOL Blocked;

    for (i = 0; i < Chain->cChain; i++)
    {
        for (j = 0; j < Chain->rgpChain[i]->cElement; j++)
        {
            CERT_CHAIN_ELEMENT *Element = Chain->rgpChain[i]->rgpElement[j];

            if (!IsBlocked(Store, Element->pCertContext, &Blocked))
                return FALSE;
            if (!Blocked)
                continue;
            Element->TrustStatus.dwErrorStatus |= CERT_TRUST_IS_EXPLICIT_DISTRUST;
            Chain->rgpChain[i]->TrustStatus.dwErrorStatus |= CERT_TRUST_IS_EXPLICIT_DISTRUST;
            Chain->TrustStatus.dwErrorStatus |= CERT_TRUST_IS_EXPLICIT_DISTRUST;
        }
    }
    for (i = 0; i < Chain->cLowerQualityChainContext; i++)
    {
        if (!CheckChain(Store, (CERT_CHAIN_CONTEXT *)Chain->rgpLowerQualityChainContext[i]))
            return FALSE;
    }
    return TRUE;
}

/* The store is read for every chain, so that a change counts at once for every engine */
BOOL
CRYPT_CheckDisallowed(CERT_CHAIN_CONTEXT *Chain, DWORD Location)
{
    HCERTSTORE Store = ReadDisallowedStore(Location);
    PCCERT_CONTEXT Certificate;
    PCCTL_CONTEXT List;
    BOOL Ret = TRUE;
    DWORD Error;

    if (!Store)
        return FALSE;
    Certificate = CertEnumCertificatesInStore(Store, NULL);
    List = CertEnumCTLsInStore(Store, NULL);
    if (Certificate || List)
        Ret = CheckChain(Store, Chain);
    Error = GetLastError();
    if (Certificate)
        CertFreeCertificateContext(Certificate);
    if (List)
        CertFreeCTLContext(List);
    CertCloseStore(Store, 0);
    SetLastError(Error);
    return Ret;
}
