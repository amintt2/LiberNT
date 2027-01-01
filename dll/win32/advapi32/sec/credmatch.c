/*
 * PROJECT:     LiberNT Advanced API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Choose the domain credential that fits a target
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <advapi32.h>
#include <wincred.h>

#include "credmatch.h"

#define MATCH_NONE           0
#define MATCH_ANY            1
#define MATCH_SESSION        2
#define MATCH_NETBIOS_DOMAIN 3
#define MATCH_DNS_DOMAIN     4
#define MATCH_WILDCARD       5
#define MATCH_TARGET         6
#define MATCH_NETBIOS_SERVER 7
#define MATCH_DNS_SERVER     8
#define MATCH_DFS_SHARE      9

static BOOL
SameName(PCWSTR First, PCWSTR Second)
{
    return First != NULL && *First != 0 && _wcsicmp(First, Second) == 0;
}

static BOOL
MatchesDomain(PCWSTR Domain, PCWSTR Name)
{
    SIZE_T Length;

    if (Domain == NULL || *Domain == 0)
        return FALSE;
    Length = wcslen(Domain);
    return _wcsnicmp(Domain, Name, Length) == 0 && wcscmp(Name + Length, L"\\*") == 0;
}

static BOOL
MatchesWildcard(PCWSTR Server, PCWSTR Name)
{
    SIZE_T ServerLength, SuffixLength;

    if (Server == NULL || Name[0] != L'*' || Name[1] != L'.' || Name[2] == 0)
        return FALSE;
    ServerLength = wcslen(Server);
    SuffixLength = wcslen(Name + 1);
    return ServerLength > SuffixLength && _wcsicmp(Server + ServerLength - SuffixLength, Name + 1) == 0;
}

static ULONG
RateCredential(const CREDENTIAL_TARGET_INFORMATIONW *Target, PCWSTR Name)
{
    if (SameName(Target->TargetName, Name))
        return wcschr(Name, L'\\') != NULL ? MATCH_DFS_SHARE :
               SameName(Target->DnsServerName, Name) ? MATCH_DNS_SERVER :
               SameName(Target->NetbiosServerName, Name) ? MATCH_NETBIOS_SERVER : MATCH_TARGET;
    if (SameName(Target->DnsServerName, Name))
        return MATCH_DNS_SERVER;
    if (SameName(Target->NetbiosServerName, Name))
        return MATCH_NETBIOS_SERVER;
    if (MatchesWildcard(Target->DnsServerName, Name))
        return MATCH_WILDCARD;
    if (MatchesDomain(Target->DnsDomainName, Name))
        return MATCH_DNS_DOMAIN;
    if (MatchesDomain(Target->NetbiosDomainName, Name))
        return MATCH_NETBIOS_DOMAIN;
    if (_wcsicmp(Name, CRED_SESSION_WILDCARD_NAME_W) == 0)
        return MATCH_SESSION;
    return wcscmp(Name, L"*") == 0 ? MATCH_ANY : MATCH_NONE;
}

const CREDENTIALW *
FindDomainCredential(
    _In_ const CREDENTIAL_TARGET_INFORMATIONW *Target,
    _In_ DWORD Type,
    _In_reads_(Count) PCREDENTIALW *Credentials,
    _In_ DWORD Count)
{
    const CREDENTIALW *Best = NULL;
    ULONG BestRate = MATCH_NONE, Rate;
    DWORD Index;

    for (Index = 0; Index < Count; Index++)
    {
        const CREDENTIALW *Credential = Credentials[Index];

        if (Credential->Type != Type || Credential->TargetName == NULL ||
            (Credential->Flags & CRED_FLAGS_USERNAME_TARGET))
            continue;
        Rate = RateCredential(Target, Credential->TargetName);
        if (Rate > BestRate ||
            (Rate == MATCH_WILDCARD && Rate == BestRate && wcslen(Credential->TargetName) > wcslen(Best->TargetName)))
        {
            Best = Credential;
            BestRate = Rate;
        }
    }
    return Best;
}

static PVOID
PackBytes(PBYTE Buffer, SIZE_T Size, SIZE_T *Used, const void *Data, SIZE_T Length)
{
    PVOID Copy = NULL;

    if (Data == NULL)
        return NULL;
    if (Buffer != NULL && *Used <= Size && Length <= Size - *Used)
    {
        Copy = Buffer + *Used;
        RtlCopyMemory(Copy, Data, Length);
    }
    *Used += (Length + sizeof(PVOID) - 1) & ~(sizeof(PVOID) - 1);
    return Copy;
}

static PWSTR
PackText(PBYTE Buffer, SIZE_T Size, SIZE_T *Used, PCWSTR Text)
{
    return PackBytes(Buffer, Size, Used, Text, Text != NULL ? (wcslen(Text) + 1) * sizeof(WCHAR) : 0);
}

SIZE_T
PackCredentials(
    _In_reads_(Count) const CREDENTIALW **Credentials,
    _In_ DWORD Count,
    _Out_writes_bytes_opt_(Size) PCREDENTIALW *Buffer,
    _In_ SIZE_T Size)
{
    PBYTE Block = (PBYTE)Buffer;
    SIZE_T Used = Count * sizeof(PCREDENTIALW);
    DWORD Index, Attribute;

    for (Index = 0; Index < Count; Index++)
    {
        const CREDENTIALW *Source = Credentials[Index];
        PCREDENTIAL_ATTRIBUTEW Attributes;
        CREDENTIALW Unused, *Copy = PackBytes(Block, Size, &Used, Source, sizeof(*Source));

        if (Copy != NULL)
            Buffer[Index] = Copy;
        else
            Copy = &Unused;
        Copy->TargetName = PackText(Block, Size, &Used, Source->TargetName);
        Copy->Comment = PackText(Block, Size, &Used, Source->Comment);
        Copy->TargetAlias = PackText(Block, Size, &Used, Source->TargetAlias);
        Copy->UserName = PackText(Block, Size, &Used, Source->UserName);
        Copy->CredentialBlob = PackBytes(Block, Size, &Used, Source->CredentialBlob, Source->CredentialBlobSize);
        Attributes = Source->AttributeCount == 0 ? NULL :
                     PackBytes(Block, Size, &Used, Source->Attributes, Source->AttributeCount * sizeof(*Attributes));
        Copy->Attributes = Attributes;
        for (Attribute = 0; Attribute < Source->AttributeCount; Attribute++)
        {
            PWSTR Keyword = PackText(Block, Size, &Used, Source->Attributes[Attribute].Keyword);
            PBYTE Value = PackBytes(Block, Size, &Used, Source->Attributes[Attribute].Value,
                                    Source->Attributes[Attribute].ValueSize);

            if (Attributes != NULL)
            {
                Attributes[Attribute].Keyword = Keyword;
                Attributes[Attribute].Value = Value;
            }
        }
    }
    return Used;
}
