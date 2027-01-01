/*
 * PROJECT:     LiberNT CryptoAPI
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Properties kept for a key identifier, in the registry of the user or of the computer
 * COPYRIGHT:   Copyright 2026 Ahmed ARIF <arif.ing@outlook.com>
 */

#include <stdarg.h>
#include <stdlib.h>
#include <windef.h>
#include <winbase.h>
#include <winreg.h>
#include <winuser.h>
#include <wincrypt.h>
#include "crypt32_private.h"

#define KEYS_PATH L"Software\\Microsoft\\SystemCertificates\\My\\Keys"
#define MAX_IDENTIFIER 64
#define MAX_PROPERTY (1024 * 1024)

/* a CRYPT_KEY_PROV_INFO as it is stored: this, both names, then each parameter with its data */
typedef struct _STORED_PROVIDER
{
    DWORD Type;
    DWORD Flags;
    DWORD KeySpec;
    DWORD ParameterCount;
    DWORD ContainerSize;
    DWORD NameSize;
} STORED_PROVIDER;

typedef struct _STORED_PARAMETER
{
    DWORD Parameter;
    DWORD Flags;
    DWORD Size;
} STORED_PARAMETER;

static DWORD
StringSize(LPCWSTR String)
{
    return String ? (lstrlenW(String) + 1) * sizeof(WCHAR) : 0;
}

static BYTE *
StoreProvider(const CRYPT_KEY_PROV_INFO *Info, DWORD *Size)
{
    STORED_PROVIDER Header = { Info->dwProvType, Info->dwFlags, Info->dwKeySpec, Info->cProvParam };
    ULONGLONG Total = sizeof(Header);
    STORED_PARAMETER Parameter;
    BYTE *Data, *Position;
    DWORD i;

    Header.ContainerSize = StringSize(Info->pwszContainerName);
    Header.NameSize = StringSize(Info->pwszProvName);
    Total += (ULONGLONG)Header.ContainerSize + Header.NameSize;
    for (i = 0; i < Info->cProvParam && Total <= MAX_PROPERTY; i++)
        Total += sizeof(Parameter) + (ULONGLONG)Info->rgProvParam[i].cbData;
    if (Total > MAX_PROPERTY)
    {
        SetLastError(E_INVALIDARG);
        return NULL;
    }
    if (!(Data = Position = CryptMemAlloc((ULONG)Total)))
        return NULL;
    memcpy(Position, &Header, sizeof(Header));
    Position += sizeof(Header);
    if (Header.ContainerSize)
        memcpy(Position, Info->pwszContainerName, Header.ContainerSize);
    Position += Header.ContainerSize;
    if (Header.NameSize)
        memcpy(Position, Info->pwszProvName, Header.NameSize);
    Position += Header.NameSize;
    for (i = 0; i < Info->cProvParam; i++)
    {
        Parameter.Parameter = Info->rgProvParam[i].dwParam;
        Parameter.Flags = Info->rgProvParam[i].dwFlags;
        Parameter.Size = Info->rgProvParam[i].cbData;
        memcpy(Position, &Parameter, sizeof(Parameter));
        Position += sizeof(Parameter);
        if (Parameter.Size)
            memcpy(Position, Info->rgProvParam[i].pbData, Parameter.Size);
        Position += Parameter.Size;
    }
    *Size = (DWORD)Total;
    return Data;
}

static BOOL
TakeString(const BYTE **Data, DWORD *Left, DWORD Size, BYTE **Output, LPWSTR *String)
{
    WCHAR Last;

    *String = NULL;
    if (!Size)
        return TRUE;
    if (Size > *Left || Size % sizeof(WCHAR))
        return FALSE;
    memcpy(&Last, *Data + Size - sizeof(WCHAR), sizeof(Last));
    if (Last)
        return FALSE;
    if (*Output)
    {
        memcpy(*Output, *Data, Size);
        *String = (LPWSTR)*Output;
        *Output += Size;
    }
    *Data += Size;
    *Left -= Size;
    return TRUE;
}

/* Checks the stored form and computes the size of the structure; fills it when there is an Info. */
static BOOL
LoadProvider(const BYTE *Data, DWORD Left, CRYPT_KEY_PROV_INFO *Info, DWORD *Size)
{
    CRYPT_KEY_PROV_INFO Result = { 0 };
    STORED_PROVIDER Header;
    STORED_PARAMETER Parameter;
    BYTE *Output = NULL;
    DWORD i;

    if (Left < sizeof(Header))
        return FALSE;
    memcpy(&Header, Data, sizeof(Header));
    Data += sizeof(Header);
    Left -= sizeof(Header);
    if (Header.ParameterCount > Left / sizeof(Parameter))
        return FALSE;
    /* what is stored for a parameter is smaller than its structure, the rest is copied as it is */
    *Size = sizeof(*Info) + Header.ParameterCount * sizeof(CRYPT_KEY_PROV_PARAM) + Left -
            Header.ParameterCount * sizeof(Parameter);
    if (Info)
    {
        Result.rgProvParam = Header.ParameterCount ? (CRYPT_KEY_PROV_PARAM *)(Info + 1) : NULL;
        Output = (BYTE *)(Info + 1) + Header.ParameterCount * sizeof(CRYPT_KEY_PROV_PARAM);
    }
    if (!TakeString(&Data, &Left, Header.ContainerSize, &Output, &Result.pwszContainerName) ||
        !TakeString(&Data, &Left, Header.NameSize, &Output, &Result.pwszProvName))
        return FALSE;
    for (i = 0; i < Header.ParameterCount; i++)
    {
        if (Left < sizeof(Parameter))
            return FALSE;
        memcpy(&Parameter, Data, sizeof(Parameter));
        Data += sizeof(Parameter);
        Left -= sizeof(Parameter);
        if (Parameter.Size > Left)
            return FALSE;
        if (Info)
        {
            Result.rgProvParam[i].dwParam = Parameter.Parameter;
            Result.rgProvParam[i].dwFlags = Parameter.Flags;
            Result.rgProvParam[i].cbData = Parameter.Size;
            Result.rgProvParam[i].pbData = Parameter.Size ? Output : NULL;
            memcpy(Output, Data, Parameter.Size);
            Output += Parameter.Size;
        }
        Data += Parameter.Size;
        Left -= Parameter.Size;
    }
    if (Left)
        return FALSE;
    if (Info)
    {
        Result.dwProvType = Header.Type;
        Result.dwFlags = Header.Flags;
        Result.dwKeySpec = Header.KeySpec;
        Result.cProvParam = Header.ParameterCount;
        *Info = Result;
    }
    return TRUE;
}

static BOOL
IdentifierName(const CRYPT_HASH_BLOB *Identifier, WCHAR Name[MAX_IDENTIFIER * 2 + 1])
{
    DWORD i;

    if (!Identifier || !Identifier->cbData || Identifier->cbData > MAX_IDENTIFIER || !Identifier->pbData)
    {
        SetLastError(E_INVALIDARG);
        return FALSE;
    }
    for (i = 0; i < Identifier->cbData; i++)
        wsprintfW(Name + i * 2, L"%02X", Identifier->pbData[i]);
    return TRUE;
}

static BOOL
NameIdentifier(LPCWSTR Name, BYTE Data[MAX_IDENTIFIER], DWORD *Size)
{
    DWORD Length = lstrlenW(Name);

    *Size = MAX_IDENTIFIER;
    return Length && !(Length % 2) && CryptStringToBinaryW(Name, Length, CRYPT_STRING_HEXRAW, Data, Size, NULL, NULL);
}

/* the key that has one subkey for each identifier */
static LSTATUS
OpenKeys(DWORD Flags, LPCWSTR Computer, REGSAM Access, HKEY *Keys)
{
    HKEY Root = Flags & CRYPT_KEYID_MACHINE_FLAG ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER, Remote = NULL;
    LSTATUS Status;

    /* the keys of a user are only those of the user who calls */
    if (Computer && !(Flags & CRYPT_KEYID_MACHINE_FLAG))
        return E_INVALIDARG;
    if (Computer && (Status = RegConnectRegistryW(Computer, Root, &Remote)))
        return Status;
    if (Access & KEY_SET_VALUE)
        Status = RegCreateKeyExW(Remote ? Remote : Root, KEYS_PATH, 0, NULL, 0, Access, NULL, Keys, NULL);
    else
        Status = RegOpenKeyExW(Remote ? Remote : Root, KEYS_PATH, 0, Access, Keys);
    if (Remote)
        RegCloseKey(Remote);
    return Status;
}

static BOOL
Fail(LSTATUS Status)
{
    SetLastError(Status == ERROR_FILE_NOT_FOUND ? CRYPT_E_NOT_FOUND : Status);
    return FALSE;
}

/* reads one property as the caller gets it; the block is from LocalAlloc */
static LSTATUS
ReadProperty(HKEY Key, DWORD Property, void **Result, DWORD *ResultSize)
{
    CRYPT_KEY_PROV_INFO *Info;
    WCHAR Name[16];
    DWORD Type, Size = 0;
    LSTATUS Status;
    BYTE *Data;

    wsprintfW(Name, L"%lu", Property);
    if ((Status = RegQueryValueExW(Key, Name, NULL, &Type, NULL, &Size)))
        return Status;
    if (Type != REG_BINARY || Size > MAX_PROPERTY)
        return ERROR_INVALID_DATA;
    if (!(Data = LocalAlloc(LPTR, Size ? Size : 1)))
        return ERROR_OUTOFMEMORY;
    if ((Status = RegQueryValueExW(Key, Name, NULL, &Type, Data, &Size)))
    {
        LocalFree(Data);
        return Status;
    }
    *Result = Data;
    *ResultSize = Size;
    if (Property != CERT_KEY_PROV_INFO_PROP_ID)
        return ERROR_SUCCESS;

    if (!LoadProvider(Data, Size, NULL, ResultSize))
        Status = ERROR_INVALID_DATA;
    else if (!(Info = LocalAlloc(LPTR, *ResultSize)))
        Status = ERROR_OUTOFMEMORY;
    else
    {
        LoadProvider(Data, Size, Info, ResultSize);
        *Result = Info;
    }
    LocalFree(Data);
    return Status;
}

BOOL WINAPI
CryptGetKeyIdentifierProperty(const CRYPT_HASH_BLOB *pKeyIdentifier, DWORD dwPropId, DWORD dwFlags,
                              LPCWSTR pwszComputerName, void *pvReserved, void *pvData, DWORD *pcbData)
{
    WCHAR Name[MAX_IDENTIFIER * 2 + 1];
    void *Property = NULL;
    HKEY Keys, Key;
    DWORD Size = 0;
    LSTATUS Status;

    if (!pcbData || !dwPropId || (dwFlags & ~(CRYPT_KEYID_ALLOC_FLAG | CRYPT_KEYID_MACHINE_FLAG)) ||
        ((dwFlags & CRYPT_KEYID_ALLOC_FLAG) && !pvData))
        return Fail(E_INVALIDARG);
    if (!IdentifierName(pKeyIdentifier, Name))
        return FALSE;
    if ((Status = OpenKeys(dwFlags, pwszComputerName, KEY_READ, &Keys)))
        return Fail(Status);
    Status = RegOpenKeyExW(Keys, Name, 0, KEY_READ, &Key);
    RegCloseKey(Keys);
    if (Status)
        return Fail(Status);
    Status = ReadProperty(Key, dwPropId, &Property, &Size);
    RegCloseKey(Key);
    if (Status)
        return Fail(Status);

    if (dwFlags & CRYPT_KEYID_ALLOC_FLAG)
    {
        *(void **)pvData = Property;
        *pcbData = Size;
        return TRUE;
    }
    if (pvData && *pcbData < Size)
        Status = ERROR_MORE_DATA;
    else if (pvData && dwPropId == CERT_KEY_PROV_INFO_PROP_ID)
    {
        const CRYPT_KEY_PROV_INFO *From = Property;
        CRYPT_KEY_PROV_INFO *To = pvData;
        DWORD i;

        /* the pointers lead into the block: move them along with it */
        memcpy(To, From, Size);
        if (From->pwszContainerName)
            To->pwszContainerName = (LPWSTR)((BYTE *)To + ((BYTE *)From->pwszContainerName - (BYTE *)From));
        if (From->pwszProvName)
            To->pwszProvName = (LPWSTR)((BYTE *)To + ((BYTE *)From->pwszProvName - (BYTE *)From));
        if (From->rgProvParam)
            To->rgProvParam = (CRYPT_KEY_PROV_PARAM *)(To + 1);
        for (i = 0; i < From->cProvParam; i++)
            if (From->rgProvParam[i].pbData)
                To->rgProvParam[i].pbData = (BYTE *)To + (From->rgProvParam[i].pbData - (BYTE *)From);
    }
    else if (pvData)
        memcpy(pvData, Property, Size);
    *pcbData = Size;
    LocalFree(Property);
    return Status ? Fail(Status) : TRUE;
}

BOOL WINAPI
CryptSetKeyIdentifierProperty(const CRYPT_HASH_BLOB *pKeyIdentifier, DWORD dwPropId, DWORD dwFlags,
                              LPCWSTR pwszComputerName, void *pvReserved, const void *pvData)
{
    const CRYPT_DATA_BLOB *Blob = pvData;
    WCHAR Name[MAX_IDENTIFIER * 2 + 1], Value[16];
    BYTE *Stored = NULL;
    DWORD Size = 0;
    HKEY Keys, Key;
    LSTATUS Status;

    if (dwFlags & ~(CRYPT_KEYID_DELETE_FLAG | CRYPT_KEYID_MACHINE_FLAG | CRYPT_KEYID_SET_NEW_FLAG))
        return Fail(E_INVALIDARG);
    if (!IdentifierName(pKeyIdentifier, Name))
        return FALSE;
    if (dwFlags & CRYPT_KEYID_DELETE_FLAG)
    {
        if ((Status = OpenKeys(dwFlags, pwszComputerName, KEY_READ, &Keys)))
            return Fail(Status);
        Status = RegDeleteKeyW(Keys, Name);
        RegCloseKey(Keys);
        return Status ? Fail(Status) : TRUE;
    }
    if (!dwPropId)
        return Fail(E_INVALIDARG);
    wsprintfW(Value, L"%lu", dwPropId);
    if (!pvData)
    {
        if ((Status = OpenKeys(dwFlags, pwszComputerName, KEY_READ, &Keys)))
            return Fail(Status);
        Status = RegOpenKeyExW(Keys, Name, 0, KEY_SET_VALUE, &Key);
        RegCloseKey(Keys);
        if (Status)
            return Fail(Status);
        Status = RegDeleteValueW(Key, Value);
        RegCloseKey(Key);
        return Status ? Fail(Status) : TRUE;
    }

    if (dwPropId == CERT_KEY_PROV_INFO_PROP_ID)
    {
        if (!(Stored = StoreProvider(pvData, &Size)))
            return FALSE;
    }
    else if (Blob->cbData > MAX_PROPERTY || (Blob->cbData && !Blob->pbData))
        return Fail(E_INVALIDARG);
    Status = OpenKeys(dwFlags, pwszComputerName, KEY_READ | KEY_WRITE, &Keys);
    if (!Status)
    {
        Status = RegCreateKeyExW(Keys, Name, 0, NULL, 0, KEY_READ | KEY_WRITE, NULL, &Key, NULL);
        RegCloseKey(Keys);
    }
    if (!Status)
    {
        if ((dwFlags & CRYPT_KEYID_SET_NEW_FLAG) && !RegQueryValueExW(Key, Value, NULL, NULL, NULL, NULL))
            Status = CRYPT_E_EXISTS;
        else
            Status = RegSetValueExW(Key, Value, 0, REG_BINARY, Stored ? Stored : Blob->pbData,
                                    Stored ? Size : Blob->cbData);
        RegCloseKey(Key);
    }
    CryptMemFree(Stored);
    return Status ? Fail(Status) : TRUE;
}

/* Calls back with the properties of one identifier; one without the wanted property is passed over. */
static BOOL
EnumOne(HKEY Keys, LPCWSTR Name, DWORD Property, DWORD Flags, void *Argument, PFN_CRYPT_ENUM_KEYID_PROP Callback,
        LSTATUS *Status)
{
    BYTE Data[MAX_IDENTIFIER];
    CRYPT_HASH_BLOB Identifier = { 0, Data };
    DWORD Values = 0, Count = 0, Length, i, *Ids, *Sizes;
    void **Properties;
    WCHAR Value[16], *End;
    BOOL Ret = TRUE;
    HKEY Key;

    if (!NameIdentifier(Name, Data, &Identifier.cbData))
        return TRUE;
    if ((*Status = RegOpenKeyExW(Keys, Name, 0, KEY_READ, &Key)))
        return FALSE;
    RegQueryInfoKeyW(Key, NULL, NULL, NULL, NULL, NULL, NULL, &Values, NULL, NULL, NULL, NULL);
    Properties = CryptMemAlloc((Values + 1) * sizeof(*Properties));
    Ids = CryptMemAlloc((Values + 1) * sizeof(*Ids));
    Sizes = CryptMemAlloc((Values + 1) * sizeof(*Sizes));
    if (!Properties || !Ids || !Sizes)
    {
        *Status = ERROR_OUTOFMEMORY;
        Ret = FALSE;
    }
    for (i = 0; Ret && i < Values; i++)
    {
        Length = ARRAY_SIZE(Value);
        if (RegEnumValueW(Key, i, Value, &Length, NULL, NULL, NULL, NULL))
            continue;
        Ids[Count] = wcstoul(Value, &End, 10);
        if (*End || !Ids[Count] || (Property && Ids[Count] != Property))
            continue;
        if (!ReadProperty(Key, Ids[Count], &Properties[Count], &Sizes[Count]))
            Count++;
    }
    RegCloseKey(Key);
    if (Ret && (Count || !Property))
        Ret = Callback(&Identifier, Flags, NULL, Argument, Count, Ids, Properties, Sizes);
    for (i = 0; i < Count; i++)
        LocalFree(Properties[i]);
    CryptMemFree(Properties);
    CryptMemFree(Ids);
    CryptMemFree(Sizes);
    return Ret;
}

BOOL WINAPI
CryptEnumKeyIdentifierProperties(const CRYPT_HASH_BLOB *pKeyIdentifier, DWORD dwPropId, DWORD dwFlags,
                                 LPCWSTR pwszComputerName, void *pvReserved, void *pvArg,
                                 PFN_CRYPT_ENUM_KEYID_PROP pfnEnum)
{
    WCHAR Name[MAX_IDENTIFIER * 2 + 1], (*Names)[MAX_IDENTIFIER * 2 + 1];
    DWORD Total = 0, Count = 0, Length, i;
    LSTATUS Status;
    BOOL Ret = TRUE;
    HKEY Keys;

    if (!pfnEnum || (dwFlags & ~CRYPT_KEYID_MACHINE_FLAG))
        return Fail(E_INVALIDARG);
    if (pKeyIdentifier && !IdentifierName(pKeyIdentifier, Name))
        return FALSE;
    Status = OpenKeys(dwFlags, pwszComputerName, KEY_READ, &Keys);
    if (Status)
        return Status == ERROR_FILE_NOT_FOUND && !pKeyIdentifier ? TRUE : Fail(Status);
    if (pKeyIdentifier)
        Ret = EnumOne(Keys, Name, dwPropId, dwFlags, pvArg, pfnEnum, &Status);
    else
    {
        /* the callback may delete what it is given: take the names first */
        RegQueryInfoKeyW(Keys, NULL, NULL, NULL, &Total, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
        if (!(Names = CryptMemAlloc((Total + 1) * sizeof(*Names))))
        {
            RegCloseKey(Keys);
            return Fail(ERROR_OUTOFMEMORY);
        }
        for (i = 0; i < Total; i++)
        {
            Length = ARRAY_SIZE(*Names);
            if (!RegEnumKeyExW(Keys, i, Names[Count], &Length, NULL, NULL, NULL, NULL))
                Count++;
        }
        for (i = 0; Ret && i < Count; i++)
        {
            Ret = EnumOne(Keys, Names[i], dwPropId, dwFlags, pvArg, pfnEnum, &Status);
            /* one that has gone since is no error */
            if (!Ret && Status == ERROR_FILE_NOT_FOUND)
            {
                Status = ERROR_SUCCESS;
                Ret = TRUE;
            }
        }
        CryptMemFree(Names);
    }
    RegCloseKey(Keys);
    return Status ? Fail(Status) : Ret;
}

/* The identifier of an RSA key is the SHA-1 hash of its PKCS #1 form, as in the subject key identifier. */
BOOL WINAPI
CryptCreateKeyIdentifierFromCSP(DWORD dwCertEncodingType, LPCSTR pszPubKeyOID, const PUBLICKEYSTRUC *pPubKeyStruc,
                                DWORD cbPubKeyStruc, DWORD dwFlags, void *pvReserved, BYTE *pbHash, DWORD *pcbHash)
{
    const RSAPUBKEY *Rsa = (const RSAPUBKEY *)(pPubKeyStruc + 1);
    BYTE *Encoded;
    DWORD Size;
    BOOL Ret;

    if (!pPubKeyStruc || !pcbHash || dwFlags || pvReserved || cbPubKeyStruc < sizeof(*pPubKeyStruc))
        return Fail(E_INVALIDARG);
    if (pPubKeyStruc->bType != PUBLICKEYBLOB || GET_ALG_TYPE(pPubKeyStruc->aiKeyAlg) != ALG_TYPE_RSA ||
        (pszPubKeyOID && strcmp(pszPubKeyOID, szOID_RSA_RSA)))
        return Fail(ERROR_FILE_NOT_FOUND);
    if (cbPubKeyStruc < sizeof(*pPubKeyStruc) + sizeof(*Rsa) || Rsa->bitlen % 8 ||
        Rsa->bitlen / 8 > cbPubKeyStruc - sizeof(*pPubKeyStruc) - sizeof(*Rsa))
        return Fail(NTE_BAD_DATA);
    if (!CryptEncodeObjectEx(X509_ASN_ENCODING, RSA_CSP_PUBLICKEYBLOB, pPubKeyStruc, CRYPT_ENCODE_ALLOC_FLAG, NULL,
                             &Encoded, &Size))
        return FALSE;
    Ret = CryptHashCertificate(0, CALG_SHA1, 0, Encoded, Size, pbHash, pcbHash);
    LocalFree(Encoded);
    return Ret;
}
