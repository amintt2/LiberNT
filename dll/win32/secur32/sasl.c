/*
 * PROJECT:     LiberNT Security Support Provider Interface
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     SASL profiles over the security packages
 * COPYRIGHT:   Copyright 2026 Ahmed ARIF <arif.ing@outlook.com>
 */

#include "precomp.h"

/* [MS-ADTS] section 5.1.1.1.2: the names of the mechanisms and the packages behind them */
#define PROFILE_SPNEGO L"GSS-SPNEGO"
#define PROFILE_KERBEROS L"GSSAPI"
#define PACKAGE_SPNEGO L"Negotiate"
#define PACKAGE_KERBEROS L"Kerberos"

/* TODO: GSSAPI needs the exchange of the security layer of RFC 4752 section 3.1, so it is not in the list */
SECURITY_STATUS SEC_ENTRY
SaslEnumerateProfilesW(LPWSTR *ProfileList, ULONG *ProfileCount)
{
    static const WCHAR List[] = PROFILE_SPNEGO L"\0";

    *ProfileList = NULL;
    *ProfileCount = 0;
    if (!SECUR32_findPackageW(PACKAGE_SPNEGO))
        return SEC_E_OK;
    if (!(*ProfileList = HeapAlloc(GetProcessHeap(), 0, sizeof(List))))
        return SEC_E_INSUFFICIENT_MEMORY;
    RtlCopyMemory(*ProfileList, List, sizeof(List));
    *ProfileCount = 1;
    return SEC_E_OK;
}

SECURITY_STATUS SEC_ENTRY
SaslEnumerateProfilesA(LPSTR *ProfileList, ULONG *ProfileCount)
{
    SECURITY_STATUS Status;
    LPWSTR Wide, End;
    INT Size;

    *ProfileList = NULL;
    Status = SaslEnumerateProfilesW(&Wide, ProfileCount);
    if (Status != SEC_E_OK || !Wide)
        return Status;
    for (End = Wide; *End; End += lstrlenW(End) + 1)
        ;
    Size = (INT)(End - Wide) + 1;
    /* the names are ASCII: one byte for each character */
    if ((*ProfileList = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, Size)))
        WideCharToMultiByte(CP_ACP, 0, Wide, Size, *ProfileList, Size, NULL, NULL);
    else
    {
        *ProfileCount = 0;
        Status = SEC_E_INSUFFICIENT_MEMORY;
    }
    HeapFree(GetProcessHeap(), 0, Wide);
    return Status;
}

SECURITY_STATUS SEC_ENTRY
SaslGetProfilePackageW(LPWSTR ProfileName, PSecPkgInfoW *PackageInfo)
{
    if (ProfileName && !lstrcmpiW(ProfileName, PROFILE_SPNEGO))
        return QuerySecurityPackageInfoW((LPWSTR)PACKAGE_SPNEGO, PackageInfo);
    if (ProfileName && !lstrcmpiW(ProfileName, PROFILE_KERBEROS))
        return QuerySecurityPackageInfoW((LPWSTR)PACKAGE_KERBEROS, PackageInfo);
    return SEC_E_SECPKG_NOT_FOUND;
}

SECURITY_STATUS SEC_ENTRY
SaslGetProfilePackageA(LPSTR ProfileName, PSecPkgInfoA *PackageInfo)
{
    if (ProfileName && !lstrcmpiA(ProfileName, "GSS-SPNEGO"))
        return QuerySecurityPackageInfoA((LPSTR)"Negotiate", PackageInfo);
    if (ProfileName && !lstrcmpiA(ProfileName, "GSSAPI"))
        return QuerySecurityPackageInfoA((LPSTR)"Kerberos", PackageInfo);
    return SEC_E_SECPKG_NOT_FOUND;
}

/* the profile of a first token: RFC 2743 section 3.1, an application tag, its length and the mechanism */
static LPCWSTR
FindTokenProfile(const SecBufferDesc *Input)
{
    static const BYTE Spnego[] = { 0x06, 0x06, 0x2b, 0x06, 0x01, 0x05, 0x05, 0x02 };
    static const BYTE Kerberos[] = { 0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x12, 0x01, 0x02, 0x02 };
    const BYTE *Token;
    ULONG i, Size, Header;

    for (i = 0; Input && i < Input->cBuffers; i++)
    {
        if ((Input->pBuffers[i].BufferType & ~SECBUFFER_ATTRMASK) != SECBUFFER_TOKEN)
            continue;
        Token = Input->pBuffers[i].pvBuffer;
        Size = Input->pBuffers[i].cbBuffer;
        if (!Token || Size < 2 || Token[0] != 0x60)
            return NULL;
        Header = 2 + (Token[1] & 0x80 ? Token[1] & 0x7f : 0);
        if (Header > Size)
            return NULL;
        if (Size - Header >= sizeof(Spnego) && !memcmp(Token + Header, Spnego, sizeof(Spnego)))
            return PROFILE_SPNEGO;
        if (Size - Header >= sizeof(Kerberos) && !memcmp(Token + Header, Kerberos, sizeof(Kerberos)))
            return PROFILE_KERBEROS;
        return NULL;
    }
    return NULL;
}

SECURITY_STATUS SEC_ENTRY
SaslIdentifyPackageW(PSecBufferDesc pInput, PSecPkgInfoW *PackageInfo)
{
    return SaslGetProfilePackageW((LPWSTR)FindTokenProfile(pInput), PackageInfo);
}

SECURITY_STATUS SEC_ENTRY
SaslIdentifyPackageA(PSecBufferDesc pInput, PSecPkgInfoA *PackageInfo)
{
    LPCWSTR Profile = FindTokenProfile(pInput);

    if (!Profile)
        return SEC_E_SECPKG_NOT_FOUND;
    return SaslGetProfilePackageA((LPSTR)(lstrcmpiW(Profile, PROFILE_SPNEGO) ? "GSSAPI" : "GSS-SPNEGO"), PackageInfo);
}

/* [MS-ADTS]: GSS-SPNEGO carries the tokens of the package as they are; the other packages need more than that */
static SECURITY_STATUS
CheckPackage(PCredHandle Credential, PCtxtHandle Context)
{
    PSecHandle Handle = Credential ? Credential : Context;
    SecurePackage *Package = Handle ? SECUR32_handlePackage(Handle) : NULL;

    if (!Package)
        return SEC_E_INVALID_HANDLE;
    return lstrcmpiW(Package->infoW.Name, PACKAGE_SPNEGO) ? SEC_E_UNSUPPORTED_FUNCTION : SEC_E_OK;
}

SECURITY_STATUS SEC_ENTRY
SaslInitializeSecurityContextW(PCredHandle phCredential, PCtxtHandle phContext, LPWSTR pszTargetName, ULONG fContextReq,
                               ULONG Reserved1, ULONG TargetDataRep, PSecBufferDesc pInput, ULONG Reserved2,
                               PCtxtHandle phNewContext, PSecBufferDesc pOutput, ULONG *pfContextAttr,
                               PTimeStamp ptsExpiry)
{
    SECURITY_STATUS Status = CheckPackage(phCredential, phContext);

    if (Status != SEC_E_OK)
        return Status;
    return InitializeSecurityContextW(phCredential, phContext, pszTargetName, fContextReq, Reserved1, TargetDataRep,
                                      pInput, Reserved2, phNewContext, pOutput, pfContextAttr, ptsExpiry);
}

SECURITY_STATUS SEC_ENTRY
SaslInitializeSecurityContextA(PCredHandle phCredential, PCtxtHandle phContext, LPSTR pszTargetName, ULONG fContextReq,
                               ULONG Reserved1, ULONG TargetDataRep, PSecBufferDesc pInput, ULONG Reserved2,
                               PCtxtHandle phNewContext, PSecBufferDesc pOutput, ULONG *pfContextAttr,
                               PTimeStamp ptsExpiry)
{
    SECURITY_STATUS Status = CheckPackage(phCredential, phContext);

    if (Status != SEC_E_OK)
        return Status;
    return InitializeSecurityContextA(phCredential, phContext, pszTargetName, fContextReq, Reserved1, TargetDataRep,
                                      pInput, Reserved2, phNewContext, pOutput, pfContextAttr, ptsExpiry);
}

SECURITY_STATUS SEC_ENTRY
SaslAcceptSecurityContext(PCredHandle phCredential, PCtxtHandle phContext, PSecBufferDesc pInput, ULONG fContextReq,
                          ULONG TargetDataRep, PCtxtHandle phNewContext, PSecBufferDesc pOutput, ULONG *pfContextAttr,
                          PTimeStamp ptsExpiry)
{
    SECURITY_STATUS Status = CheckPackage(phCredential, phContext);

    if (Status != SEC_E_OK)
        return Status;
    return AcceptSecurityContext(phCredential, phContext, pInput, fContextReq, TargetDataRep, phNewContext, pOutput,
                                 pfContextAttr, ptsExpiry);
}

/* The options are for the security layer, which GSS-SPNEGO does not have. */
SECURITY_STATUS SEC_ENTRY
SaslSetContextOption(PCtxtHandle ContextHandle, ULONG Option, PVOID Value, ULONG Size)
{
    return SEC_E_UNSUPPORTED_FUNCTION;
}

SECURITY_STATUS SEC_ENTRY
SaslGetContextOption(PCtxtHandle ContextHandle, ULONG Option, PVOID Value, ULONG Size, PULONG Needed)
{
    return SEC_E_UNSUPPORTED_FUNCTION;
}
