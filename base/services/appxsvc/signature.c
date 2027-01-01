/*
 * PROJECT:     LiberNT AppX Deployment Service
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tells whether a folder holds a signed package that no user can change
 * COPYRIGHT:   Copyright 2026 LiberNT
 *
 * An elevated process loads code only from a package that passes here. Every doubt counts against the package, which
 * then stays usable for programs without more rights than the user.
 */

#define CERT_CHAIN_PARA_HAS_EXTRA_FIELDS
#include "appxsvc.h"
#include <aclapi.h>
#include <bcrypt.h>
#include <wincrypt.h>
#include <mssip.h>
#include <shlwapi.h>

#define MANIFEST_NAME L"AppxManifest.xml"
#define BLOCK_MAP_NAME L"AppxBlockMap.xml"
#define SIGNATURE_NAME L"AppxSignature.p7x"

#define SIGNATURE_MAGIC 0x58434B50 /* PKCX */
#define INDIRECT_DATA_ID "1.3.6.1.4.1.311.2.1.4"
#define DIGEST_TAG_SIZE 4
#define MAX_SIGNATURE_SIZE (1024 * 1024)
#define MAX_BLOCK_MAP_SIZE (256 * 1024 * 1024)
#define MAX_ITEMS 0x40000
#define BLOCK_SIZE 0x10000
/* For all certificates of the chain together, in milliseconds */
#define REVOCATION_TIMEOUT 15000
#define LONG_PATH_SIZE (APPX_PATH_SIZE + 4)

/* Lets the holder take an item out of its place or take it over */
#define REPLACE_ACCESS (DELETE | WRITE_DAC | WRITE_OWNER | FILE_DELETE_CHILD)
/* FILE_WRITE_DATA and FILE_APPEND_DATA stand for new files and new folders in a folder */
#define CHANGE_ACCESS (REPLACE_ACCESS | FILE_WRITE_DATA | FILE_APPEND_DATA | FILE_WRITE_EA | FILE_WRITE_ATTRIBUTES)

typedef struct _PACKAGE_ITEM
{
    BOOL Folder;
    BOOL Verified;
    /* Relative to the folder of the package */
    WCHAR Name[ANYSIZE_ARRAY];
} PACKAGE_ITEM, *PPACKAGE_ITEM;

typedef struct _PACKAGE_TREE
{
    PPACKAGE_ITEM *Items;
    ULONG Count;
    ULONG Capacity;
    DWORD Volume;
    /* The file whose blocks are compared now */
    PPACKAGE_ITEM Current;
    HANDLE File;
    ULONGLONG Remaining;
    SIZE_T RootLength;
    WCHAR Path[LONG_PATH_SIZE];
    BYTE Buffer[BLOCK_SIZE];
} PACKAGE_TREE, *PPACKAGE_TREE;

typedef struct _SIGNATURE
{
    HCERTSTORE Store;
    HCRYPTMSG Message;
    PCCERT_CONTEXT Certificate;
} SIGNATURE, *PSIGNATURE;

static
BOOL
IsTrustedSid(
    _In_ PSID Sid)
{
    /* NT SERVICE\TrustedInstaller */
    static const struct
    {
        BYTE Revision;
        BYTE Count;
        SID_IDENTIFIER_AUTHORITY Authority;
        DWORD SubAuthorities[6];
    } TrustedInstaller =
        { SID_REVISION, 6, SECURITY_NT_AUTHORITY, { 80, 956008885, 3418522649, 1831038044, 1853292631, 2271478464 } };

    return IsWellKnownSid(Sid, WinLocalSystemSid) || IsWellKnownSid(Sid, WinBuiltinAdministratorsSid) ||
           EqualSid(Sid, (PSID)&TrustedInstaller);
}

/* A denial is not counted in favor of the item */
static
BOOL
IsAclTight(
    _In_ PACL Acl,
    _In_ ACCESS_MASK Forbidden)
{
    static const GENERIC_MAPPING Mapping =
        { FILE_GENERIC_READ, FILE_GENERIC_WRITE, FILE_GENERIC_EXECUTE, FILE_ALL_ACCESS };
    PACCESS_ALLOWED_ACE Ace;
    ACCESS_MASK Access;
    ULONG Index;

    for (Index = 0; Index < Acl->AceCount; Index++)
    {
        if (!GetAce(Acl, Index, (PVOID *)&Ace))
            return FALSE;
        if ((Ace->Header.AceFlags & INHERIT_ONLY_ACE) || Ace->Header.AceType == ACCESS_DENIED_ACE_TYPE)
            continue;
        /* Both have the same layout, and the condition of the second is taken as met */
        if (Ace->Header.AceType != ACCESS_ALLOWED_ACE_TYPE && Ace->Header.AceType != ACCESS_ALLOWED_CALLBACK_ACE_TYPE)
            return FALSE;
        Access = Ace->Mask;
        MapGenericMask(&Access, (PGENERIC_MAPPING)&Mapping);
        if ((Access & Forbidden) && !IsTrustedSid(&Ace->SidStart))
            return FALSE;
    }
    return TRUE;
}

static
BOOL
IsSecured(
    _In_ HANDLE File,
    _In_ ACCESS_MASK Forbidden)
{
    PSECURITY_DESCRIPTOR Descriptor;
    PSID Owner;
    PACL Acl;
    BOOL Secured;

    if (GetSecurityInfo(File, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, &Owner, NULL,
                        &Acl, NULL, &Descriptor) != ERROR_SUCCESS)
    {
        return FALSE;
    }
    Secured = Owner && Acl && IsTrustedSid(Owner) && IsAclTight(Acl, Forbidden);
    LocalFree(Descriptor);
    return Secured;
}

/* With access to the data, the open fails while anybody has the item open for writing or deleting */
static
HANDLE
OpenSecured(
    _In_ PPACKAGE_TREE Tree,
    _In_ PCWSTR Path,
    _In_ BOOL Folder,
    _In_ ACCESS_MASK Forbidden)
{
    const BOOL Whole = Forbidden == CHANGE_ACCESS;
    BY_HANDLE_FILE_INFORMATION Info;
    HANDLE File;

    File = CreateFileW(Path, READ_CONTROL | FILE_READ_ATTRIBUTES | (Whole ? FILE_READ_DATA | SYNCHRONIZE : 0),
                       Whole ? FILE_SHARE_READ : FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                       OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (File == INVALID_HANDLE_VALUE)
        return File;
    if (GetFileInformationByHandle(File, &Info) && !(Info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
        !(Info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == !Folder && Info.dwVolumeSerialNumber == Tree->Volume &&
        IsSecured(File, Forbidden))
    {
        return File;
    }
    CloseHandle(File);
    return INVALID_HANDLE_VALUE;
}

static
BOOL
CheckSecured(
    _In_ PPACKAGE_TREE Tree,
    _In_ PCWSTR Path,
    _In_ BOOL Folder,
    _In_ ACCESS_MASK Forbidden)
{
    HANDLE File = OpenSecured(Tree, Path, Folder, Forbidden);

    if (File == INVALID_HANDLE_VALUE)
        return FALSE;
    CloseHandle(File);
    return TRUE;
}

static
PCWSTR
ItemPath(
    _In_ PPACKAGE_TREE Tree,
    _In_ PCWSTR Name)
{
    Tree->Path[Tree->RootLength] = UNICODE_NULL;
    if (*Name && (FAILED(StringCchCatW(Tree->Path, ARRAYSIZE(Tree->Path), L"\\")) ||
                  FAILED(StringCchCatW(Tree->Path, ARRAYSIZE(Tree->Path), Name))))
    {
        return NULL;
    }
    return Tree->Path;
}

static
BOOL
AddItem(
    _In_ PPACKAGE_TREE Tree,
    _In_ PCWSTR Parent,
    _In_ PCWSTR Name,
    _In_ BOOL Folder)
{
    const SIZE_T Length = wcslen(Parent) + wcslen(Name) + 2;
    PPACKAGE_ITEM Item, *Items;
    ULONG Capacity;

    if (Tree->Count == MAX_ITEMS)
        return FALSE;
    if (Tree->Count == Tree->Capacity)
    {
        Capacity = Tree->Capacity ? 2 * Tree->Capacity : 64;
        Items = Tree->Items ? HeapReAlloc(GetProcessHeap(), 0, Tree->Items, Capacity * sizeof(*Items))
                            : HeapAlloc(GetProcessHeap(), 0, Capacity * sizeof(*Items));
        if (!Items)
            return FALSE;
        Tree->Items = Items;
        Tree->Capacity = Capacity;
    }
    Item = HeapAlloc(GetProcessHeap(), 0, FIELD_OFFSET(PACKAGE_ITEM, Name[Length]));
    if (!Item)
        return FALSE;
    Item->Folder = Folder;
    Item->Verified = FALSE;
    StringCchPrintfW(Item->Name, Length, L"%s%s%s", Parent, *Parent ? L"\\" : L"", Name);
    Tree->Items[Tree->Count++] = Item;
    return TRUE;
}

static
BOOL
AddChildren(
    _In_ PPACKAGE_TREE Tree,
    _In_ PCWSTR Parent)
{
    WIN32_FIND_DATAW Data;
    BOOL Success = TRUE;
    HANDLE Find;

    if (!ItemPath(Tree, Parent) || FAILED(StringCchCatW(Tree->Path, ARRAYSIZE(Tree->Path), L"\\*")))
        return FALSE;
    Find = FindFirstFileW(Tree->Path, &Data);
    if (Find == INVALID_HANDLE_VALUE)
        return FALSE;
    do
    {
        if (wcscmp(Data.cFileName, L".") && wcscmp(Data.cFileName, L".."))
            Success = AddItem(Tree, Parent, Data.cFileName, (Data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0);
    } while (Success && FindNextFileW(Find, &Data));
    if (Success)
        Success = GetLastError() == ERROR_NO_MORE_FILES;
    FindClose(Find);
    return Success;
}

static
int
__cdecl
CompareItems(
    const void *First,
    const void *Second)
{
    const PPACKAGE_ITEM *Left = First, *Right = Second;

    return CompareStringOrdinal((*Left)->Name, -1, (*Right)->Name, -1, TRUE) - CSTR_EQUAL;
}

static
PPACKAGE_ITEM
FindItem(
    _In_ PPACKAGE_TREE Tree,
    _In_ PCWSTR Name)
{
    ULONG Low = 0, High = Tree->Count, Middle;
    int Order;

    while (Low < High)
    {
        Middle = Low + (High - Low) / 2;
        Order = CompareStringOrdinal(Name, -1, Tree->Items[Middle]->Name, -1, TRUE) - CSTR_EQUAL;
        if (!Order)
            return Tree->Items[Middle];
        if (Order < 0)
            High = Middle;
        else
            Low = Middle + 1;
    }
    return NULL;
}

/* From the root of the volume down, so that no name below can come to stand for something else */
static
BOOL
CheckAncestors(
    _In_ PPACKAGE_TREE Tree,
    _In_ PCWSTR Folder)
{
    WCHAR Root[] = L"C:\\";
    PWSTR Separator, Name;
    DWORD Flags;
    BOOL Secured;

    /* A path of a server or a folder that is the whole volume */
    if (!iswalpha(Folder[0]) || Folder[1] != L':' || Folder[2] != L'\\' || !Folder[3])
        return FALSE;
    Root[0] = Folder[0];
    if (GetDriveTypeW(Root) != DRIVE_FIXED ||
        !GetVolumeInformationW(Root, NULL, 0, &Tree->Volume, NULL, &Flags, NULL, 0) ||
        !(Flags & FILE_PERSISTENT_ACLS) || !CheckSecured(Tree, Root, TRUE, REPLACE_ACCESS) ||
        FAILED(StringCchPrintfW(Tree->Path, ARRAYSIZE(Tree->Path), L"\\\\?\\%s", Folder)))
    {
        return FALSE;
    }
    Tree->RootLength = wcslen(Tree->Path);
    Name = Tree->Path + 4 + 3;
    while ((Separator = wcschr(Name, L'\\')) != NULL)
    {
        *Separator = UNICODE_NULL;
        Secured = CheckSecured(Tree, Tree->Path, TRUE, REPLACE_ACCESS);
        *Separator = L'\\';
        if (!Secured)
            return FALSE;
        Name = Separator + 1;
    }
    return TRUE;
}

/* A folder is checked before its items are listed, so no user can add one to the part that is done */
static
BOOL
ListItems(
    _In_ PPACKAGE_TREE Tree)
{
    PPACKAGE_ITEM Item;
    PCWSTR Path;
    ULONG Index;

    if (!AddItem(Tree, L"", L"", TRUE))
        return FALSE;
    for (Index = 0; Index < Tree->Count; Index++)
    {
        Item = Tree->Items[Index];
        Path = ItemPath(Tree, Item->Name);
        if (!Path || !CheckSecured(Tree, Path, Item->Folder, CHANGE_ACCESS))
            return FALSE;
        if (Item->Folder && !AddChildren(Tree, Item->Name))
            return FALSE;
    }
    qsort(Tree->Items, Tree->Count, sizeof(*Tree->Items), CompareItems);
    return TRUE;
}

static
HANDLE
OpenItem(
    _In_ PPACKAGE_TREE Tree,
    _In_ PPACKAGE_ITEM Item,
    _Out_ PULONGLONG Size)
{
    PCWSTR Path = ItemPath(Tree, Item->Name);
    LARGE_INTEGER Length;
    HANDLE File;

    *Size = 0;
    if (!Path || Item->Folder)
        return INVALID_HANDLE_VALUE;
    File = OpenSecured(Tree, Path, FALSE, CHANGE_ACCESS);
    if (File == INVALID_HANDLE_VALUE)
        return File;
    if (!GetFileSizeEx(File, &Length))
    {
        CloseHandle(File);
        return INVALID_HANDLE_VALUE;
    }
    *Size = Length.QuadPart;
    return File;
}

static
PBYTE
ReadItem(
    _In_ PPACKAGE_TREE Tree,
    _In_ PCWSTR Name,
    _In_ ULONG Limit,
    _Out_ PULONG Size)
{
    PPACKAGE_ITEM Item = FindItem(Tree, Name);
    PBYTE Data = NULL;
    ULONGLONG Length;
    DWORD Read = 0;
    HANDLE File;

    *Size = 0;
    File = Item ? OpenItem(Tree, Item, &Length) : INVALID_HANDLE_VALUE;
    if (File == INVALID_HANDLE_VALUE)
        return NULL;
    if (Length && Length <= Limit)
        Data = HeapAlloc(GetProcessHeap(), 0, (SIZE_T)Length);
    if (Data && (!ReadFile(File, Data, (DWORD)Length, &Read, NULL) || Read != Length))
    {
        HeapFree(GetProcessHeap(), 0, Data);
        Data = NULL;
    }
    CloseHandle(File);
    *Size = Read;
    return Data;
}

static
BOOL
HasHash(
    _In_ PBYTE Data,
    _In_ ULONG Size,
    _In_reads_(APPX_HASH_SIZE) const BYTE *Expected)
{
    BYTE Hash[APPX_HASH_SIZE];

    return BCRYPT_SUCCESS(BCryptHash(BCRYPT_SHA256_ALG_HANDLE, NULL, 0, Data, Size, Hash, sizeof(Hash))) &&
           !memcmp(Hash, Expected, sizeof(Hash));
}

static
BOOL
HasItemHash(
    _In_ PPACKAGE_TREE Tree,
    _In_ PCWSTR Name,
    _In_reads_(APPX_HASH_SIZE) const BYTE *Expected)
{
    PBYTE Data;
    ULONG Size;
    BOOL Same;

    Data = ReadItem(Tree, Name, APPX_MANIFEST_MAX_SIZE, &Size);
    if (!Data)
        return FALSE;
    Same = HasHash(Data, Size, Expected);
    HeapFree(GetProcessHeap(), 0, Data);
    return Same;
}

static
PVOID
ReadMessage(
    _In_ HCRYPTMSG Message,
    _In_ DWORD Parameter,
    _Out_ PDWORD Size)
{
    PVOID Data;

    *Size = 0;
    if (!CryptMsgGetParam(Message, Parameter, 0, NULL, Size) || !*Size)
        return NULL;
    Data = HeapAlloc(GetProcessHeap(), 0, *Size);
    if (Data && !CryptMsgGetParam(Message, Parameter, 0, Data, Size))
    {
        HeapFree(GetProcessHeap(), 0, Data);
        Data = NULL;
    }
    return Data;
}

static
BOOL
OpenSignature(
    _In_ PBYTE Data,
    _In_ ULONG Size,
    _Out_ PSIGNATURE Signature)
{
    CMSG_CTRL_VERIFY_SIGNATURE_EX_PARA Parameters = { sizeof(Parameters) };
    DWORD Encoding, InfoSize;
    CRYPT_DATA_BLOB Blob;
    PCERT_INFO Info;

    ZeroMemory(Signature, sizeof(*Signature));
    if (Size <= sizeof(DWORD) || *(DWORD UNALIGNED *)Data != SIGNATURE_MAGIC)
        return FALSE;
    Blob.pbData = Data + sizeof(DWORD);
    Blob.cbData = Size - sizeof(DWORD);
    if (!CryptQueryObject(CERT_QUERY_OBJECT_BLOB, &Blob, CERT_QUERY_CONTENT_FLAG_PKCS7_SIGNED,
                          CERT_QUERY_FORMAT_FLAG_BINARY, 0, &Encoding, NULL, NULL, &Signature->Store,
                          &Signature->Message, NULL))
    {
        return FALSE;
    }
    Info = ReadMessage(Signature->Message, CMSG_SIGNER_CERT_INFO_PARAM, &InfoSize);
    if (!Info)
        return FALSE;
    Signature->Certificate = CertFindCertificateInStore(Signature->Store, Encoding, 0, CERT_FIND_SUBJECT_CERT, Info,
                                                        NULL);
    HeapFree(GetProcessHeap(), 0, Info);
    if (!Signature->Certificate)
        return FALSE;
    Parameters.dwSignerType = CMSG_VERIFY_SIGNER_CERT;
    Parameters.pvSigner = (PVOID)Signature->Certificate;
    return CryptMsgControl(Signature->Message, 0, CMSG_CTRL_VERIFY_SIGNATURE_EX, &Parameters);
}

static
VOID
CloseSignature(
    _In_ PSIGNATURE Signature)
{
    if (Signature->Certificate)
        CertFreeCertificateContext(Signature->Certificate);
    if (Signature->Message)
        CryptMsgClose(Signature->Message);
    if (Signature->Store)
        CertCloseStore(Signature->Store, 0);
}

/*
 * A certificate is good for signing code and leads to a root that the computer trusts. Without a network nobody can ask
 * whether it was revoked, and that alone does not count against it.
 * TODO: a certificate that ran out after it signed; the time stamp is not read, so the package counts as not signed
 */
static
BOOL
IsCertificateTrusted(
    _In_ const SIGNATURE *Signature)
{
    static PCHAR Usage = szOID_PKIX_KP_CODE_SIGNING;
    const DWORD Unknown = CERT_TRUST_REVOCATION_STATUS_UNKNOWN | CERT_TRUST_IS_OFFLINE_REVOCATION;
    CERT_CHAIN_POLICY_STATUS Status = { sizeof(Status) };
    CERT_CHAIN_POLICY_PARA Policy = { sizeof(Policy) };
    CERT_CHAIN_PARA Parameters = { sizeof(Parameters) };
    PCCERT_CHAIN_CONTEXT Chain;
    BOOL Trusted;

    Parameters.RequestedUsage.dwType = USAGE_MATCH_TYPE_AND;
    Parameters.RequestedUsage.Usage.cUsageIdentifier = 1;
    Parameters.RequestedUsage.Usage.rgpszUsageIdentifier = &Usage;
    Parameters.dwUrlRetrievalTimeout = REVOCATION_TIMEOUT;
    if (!CertGetCertificateChain(NULL, Signature->Certificate, NULL, Signature->Store, &Parameters,
                                 CERT_CHAIN_REVOCATION_CHECK_CHAIN_EXCLUDE_ROOT |
                                 CERT_CHAIN_REVOCATION_ACCUMULATIVE_TIMEOUT, NULL, &Chain))
    {
        return FALSE;
    }
    Policy.dwFlags = CERT_CHAIN_POLICY_IGNORE_ALL_REV_UNKNOWN_FLAGS;
    Trusted = !(Chain->TrustStatus.dwErrorStatus & ~Unknown) &&
              CertVerifyCertificateChainPolicy(CERT_CHAIN_POLICY_AUTHENTICODE, Chain, &Policy, &Status) &&
              Status.dwError == ERROR_SUCCESS;
    CertFreeCertificateChain(Chain);
    return Trusted;
}

static
BOOL
IsPublisher(
    _In_ PCCERT_CONTEXT Certificate,
    _In_ PCWSTR Publisher)
{
    const DWORD Format = CERT_X500_NAME_STR | CERT_NAME_STR_REVERSE_FLAG;
    PCERT_NAME_BLOB Subject = &Certificate->pCertInfo->Subject;
    PWSTR Name;
    DWORD Size;
    BOOL Same;

    Size = CertNameToStrW(X509_ASN_ENCODING, Subject, Format, NULL, 0);
    Name = HeapAlloc(GetProcessHeap(), 0, Size * sizeof(WCHAR));
    if (!Name)
        return FALSE;
    Same = Size > 1 && CertNameToStrW(X509_ASN_ENCODING, Subject, Format, Name, Size) == Size &&
           !wcscmp(Name, Publisher);
    HeapFree(GetProcessHeap(), 0, Name);
    return Same;
}

/* The signed data is "APPX" and then, for each signed part of the package, a tag and a hash */
static
const BYTE *
FindDigest(
    _In_ const CRYPT_HASH_BLOB *Digests,
    _In_reads_(DIGEST_TAG_SIZE) PCSTR Tag)
{
    const DWORD EntrySize = DIGEST_TAG_SIZE + APPX_HASH_SIZE;
    DWORD Offset;

    if (Digests->cbData < DIGEST_TAG_SIZE || memcmp(Digests->pbData, "APPX", DIGEST_TAG_SIZE) ||
        (Digests->cbData - DIGEST_TAG_SIZE) % EntrySize)
    {
        return NULL;
    }
    for (Offset = DIGEST_TAG_SIZE; Offset < Digests->cbData; Offset += EntrySize)
    {
        if (!memcmp(Digests->pbData + Offset, Tag, DIGEST_TAG_SIZE))
            return Digests->pbData + Offset + DIGEST_TAG_SIZE;
    }
    return NULL;
}

/* The files that the block map cannot name, because they come into the package after it */
static
BOOL
VerifySignedItems(
    _In_ PPACKAGE_TREE Tree,
    _In_ const CRYPT_HASH_BLOB *Digests,
    _In_ PBYTE BlockMap,
    _In_ ULONG BlockMapSize)
{
    static const struct
    {
        PCWSTR Name;
        PCSTR Tag;
    } Items[] =
    {
        { L"[Content_Types].xml", "AXCT" },
        { L"AppxMetadata\\CodeIntegrity.cat", "AXCI" },
    };
    PPACKAGE_ITEM Item;
    const BYTE *Hash;
    ULONG Index;

    Hash = FindDigest(Digests, "AXBM");
    if (!Hash || !HasHash(BlockMap, BlockMapSize, Hash))
        return FALSE;
    FindItem(Tree, BLOCK_MAP_NAME)->Verified = TRUE;
    FindItem(Tree, SIGNATURE_NAME)->Verified = TRUE;
    for (Index = 0; Index < ARRAYSIZE(Items); Index++)
    {
        Item = FindItem(Tree, Items[Index].Name);
        if (!Item)
            continue;
        Hash = FindDigest(Digests, Items[Index].Tag);
        if (!Hash || !HasItemHash(Tree, Items[Index].Name, Hash))
            return FALSE;
        Item->Verified = TRUE;
    }
    return TRUE;
}

static
BOOL
VerifySignature(
    _In_ PPACKAGE_TREE Tree,
    _In_ PCWSTR Publisher,
    _In_ PBYTE BlockMap,
    _In_ ULONG BlockMapSize)
{
    PSIP_INDIRECT_DATA Indirect = NULL;
    DWORD ContentSize, IndirectSize;
    BOOL Verified = FALSE;
    SIGNATURE Signature;
    PVOID Content;
    PBYTE Data;
    ULONG Size;

    Data = ReadItem(Tree, SIGNATURE_NAME, MAX_SIGNATURE_SIZE, &Size);
    if (!Data)
        return FALSE;
    if (OpenSignature(Data, Size, &Signature) && IsPublisher(Signature.Certificate, Publisher) &&
        IsCertificateTrusted(&Signature))
    {
        Content = ReadMessage(Signature.Message, CMSG_CONTENT_PARAM, &ContentSize);
        if (Content && CryptDecodeObjectEx(X509_ASN_ENCODING, INDIRECT_DATA_ID, Content, ContentSize,
                                           CRYPT_DECODE_ALLOC_FLAG, NULL, &Indirect, &IndirectSize))
        {
            Verified = Indirect->DigestAlgorithm.pszObjId &&
                       !strcmp(Indirect->DigestAlgorithm.pszObjId, szOID_NIST_sha256) &&
                       VerifySignedItems(Tree, &Indirect->Digest, BlockMap, BlockMapSize);
            LocalFree(Indirect);
        }
        if (Content)
            HeapFree(GetProcessHeap(), 0, Content);
    }
    CloseSignature(&Signature);
    HeapFree(GetProcessHeap(), 0, Data);
    return Verified;
}

static
HRESULT
BeginFile(
    _In_ PVOID Context,
    _In_ PCWSTR Name,
    _In_ ULONGLONG Size)
{
    PPACKAGE_TREE Tree = Context;
    ULONGLONG Length;

    assert(Tree->File == INVALID_HANDLE_VALUE);
    Tree->Current = FindItem(Tree, Name);
    if (!Tree->Current || Tree->Current->Verified)
        return APPX_E_INVALID_BLOCKMAP;
    Tree->File = OpenItem(Tree, Tree->Current, &Length);
    Tree->Remaining = Size;
    return Tree->File != INVALID_HANDLE_VALUE && Length == Size ? S_OK : APPX_E_CORRUPT_CONTENT;
}

static
HRESULT
CompareBlock(
    _In_ PVOID Context,
    _In_reads_(APPX_HASH_SIZE) const BYTE *Hash)
{
    PPACKAGE_TREE Tree = Context;
    const DWORD Size = (DWORD)min(Tree->Remaining, sizeof(Tree->Buffer));
    DWORD Read;

    if (!Size || !ReadFile(Tree->File, Tree->Buffer, Size, &Read, NULL) || Read != Size ||
        !HasHash(Tree->Buffer, Size, Hash))
    {
        return APPX_E_CORRUPT_CONTENT;
    }
    Tree->Remaining -= Size;
    return S_OK;
}

static
HRESULT
EndFile(
    _In_ PVOID Context)
{
    PPACKAGE_TREE Tree = Context;

    CloseHandle(Tree->File);
    Tree->File = INVALID_HANDLE_VALUE;
    if (Tree->Remaining)
        return APPX_E_CORRUPT_CONTENT;
    Tree->Current->Verified = TRUE;
    return S_OK;
}

static
BOOL
VerifyBlocks(
    _In_ PPACKAGE_TREE Tree,
    _In_ PBYTE BlockMap,
    _In_ ULONG Size)
{
    const APPX_BLOCK_MAP_SINK Sink = { Tree, BeginFile, CompareBlock, EndFile };
    IStream *Stream;
    ULONG Index;
    HRESULT hr;

    Stream = SHCreateMemStream(BlockMap, Size);
    if (!Stream)
        return FALSE;
    hr = AppxParseBlockMap(Stream, &Sink);
    IStream_Release(Stream);
    if (Tree->File != INVALID_HANDLE_VALUE)
        CloseHandle(Tree->File);
    Tree->File = INVALID_HANDLE_VALUE;
    if (FAILED(hr))
        return FALSE;
    /* A file that nobody signed could be loaded by one that somebody did */
    for (Index = 0; Index < Tree->Count; Index++)
    {
        if (!Tree->Items[Index]->Folder && !Tree->Items[Index]->Verified)
            return FALSE;
    }
    return TRUE;
}

/* The rights come first: until no user can change a file, what it holds says nothing about what it will hold */
BOOL
AppxIsSealed(
    _In_ PCWSTR Folder,
    _In_ PCWSTR Publisher,
    _In_reads_(APPX_HASH_SIZE) const BYTE *ManifestHash)
{
    BOOL Sealed = FALSE;
    PPACKAGE_TREE Tree;
    PBYTE BlockMap;
    ULONG Size;

    Tree = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*Tree));
    if (!Tree)
        return FALSE;
    Tree->File = INVALID_HANDLE_VALUE;
    if (CheckAncestors(Tree, Folder) && ListItems(Tree))
    {
        BlockMap = ReadItem(Tree, BLOCK_MAP_NAME, MAX_BLOCK_MAP_SIZE, &Size);
        if (BlockMap)
        {
            /* The service read the manifest before, when its folder was not checked yet */
            Sealed = VerifySignature(Tree, Publisher, BlockMap, Size) && VerifyBlocks(Tree, BlockMap, Size) &&
                     HasItemHash(Tree, MANIFEST_NAME, ManifestHash);
            HeapFree(GetProcessHeap(), 0, BlockMap);
        }
    }
    while (Tree->Count)
        HeapFree(GetProcessHeap(), 0, Tree->Items[--Tree->Count]);
    if (Tree->Items)
        HeapFree(GetProcessHeap(), 0, Tree->Items);
    HeapFree(GetProcessHeap(), 0, Tree);
    return Sealed;
}
