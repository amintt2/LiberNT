/*
 * PROJECT:     LiberNT WinSock 2 API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Changing the protocol and name space catalogs in the registry
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <ws2_32.h>

#define NDEBUG
#include <debug.h>

#define CATALOG_VALUE_NAME_LENGTH 64
#define APPLICATION_CATALOG L"AppId_Catalog"

typedef struct _WS_PACKED_CATALOG_ITEM
{
    CHAR DllPath[MAX_PATH];
    WSAPROTOCOL_INFOW ProtocolInfo;
} WS_PACKED_CATALOG_ITEM, *PWS_PACKED_CATALOG_ITEM;

typedef struct _WS_STORE_VALUE
{
    struct _WS_STORE_VALUE *Next;
    WCHAR Name[CATALOG_VALUE_NAME_LENGTH];
    DWORD Type;
    DWORD Size;
    BYTE Data[ANYSIZE_ARRAY];
} WS_STORE_VALUE, *PWS_STORE_VALUE;

typedef struct _WS_STORE_ITEM
{
    PWS_STORE_VALUE Values;
    DWORD StoredIndex;
    BOOLEAN Dirty;
} WS_STORE_ITEM, *PWS_STORE_ITEM;

typedef struct _WS_STORE
{
    HKEY CatalogKey;
    HKEY EntriesKey;
    CHAR LockName[16];
    BOOLEAN Locked;
    BOOLEAN NameSpace;
    BOOLEAN Catalog32;
    PCSTR EntriesName;
    PCSTR CountName;
    DWORD Serial;
    DWORD StoredCount;
    DWORD Count;
    PWS_STORE_ITEM Items;
} WS_STORE, *PWS_STORE;

/*
 * Both catalogs of a 64-bit system have the same protocols and name spaces after the installation, and are
 * stored once. The first change gives 64-bit programs their own entries, so that it reaches only one of them.
 */
VOID
WSAAPI
WsGetCatalogNames(IN HKEY CatalogKey,
                  IN BOOLEAN Catalog32,
                  OUT PCSTR *EntriesName,
                  OUT PCSTR *CountName)
{
    if (sizeof(PVOID) == sizeof(ULONGLONG) && !Catalog32 &&
        RegQueryValueExA(CatalogKey, "Num_Catalog_Entries64", NULL, NULL, NULL, NULL) == ERROR_SUCCESS)
    {
        *EntriesName = "Catalog_Entries64";
        *CountName = "Num_Catalog_Entries64";
        return;
    }
    *EntriesName = "Catalog_Entries";
    *CountName = "Num_Catalog_Entries";
}

static
VOID
WsStoreFreeValues(IN PWS_STORE_ITEM Item)
{
    PWS_STORE_VALUE Value;

    while ((Value = Item->Values))
    {
        Item->Values = Value->Next;
        HeapFree(WsSockHeap, 0, Value);
    }
}

static
VOID
WsStoreClose(IN PWS_STORE Store)
{
    DWORD i;

    for (i = 0; i < Store->Count; i++)
        WsStoreFreeValues(&Store->Items[i]);
    if (Store->Items)
        HeapFree(WsSockHeap, 0, Store->Items);
    if (Store->Locked)
        RegDeleteKeyA(Store->CatalogKey, Store->LockName);
    if (Store->EntriesKey)
        RegCloseKey(Store->EntriesKey);
    if (Store->CatalogKey)
        RegCloseKey(Store->CatalogKey);
}

static
INT
WsStoreQueryDword(IN HKEY Key,
                  IN PCSTR Name,
                  OUT PDWORD Value)
{
    DWORD Type, Size = sizeof(*Value);

    if (RegQueryValueExA(Key, Name, NULL, &Type, (LPBYTE)Value, &Size) != ERROR_SUCCESS ||
        Type != REG_DWORD || Size != sizeof(*Value))
    {
        return WSANO_RECOVERY;
    }
    return ERROR_SUCCESS;
}

static
INT
WsStoreSetDword(IN HKEY Key,
                IN PCSTR Name,
                IN DWORD Value)
{
    if (RegSetValueExA(Key, Name, 0, REG_DWORD, (LPBYTE)&Value, sizeof(Value)) != ERROR_SUCCESS)
        return WSANO_RECOVERY;
    return ERROR_SUCCESS;
}

static
PWS_STORE_VALUE
WsStoreFindValue(IN PWS_STORE_ITEM Item,
                 IN PCWSTR Name)
{
    PWS_STORE_VALUE Value;

    for (Value = Item->Values; Value; Value = Value->Next)
    {
        if (!_wcsicmp(Value->Name, Name))
            break;
    }
    return Value;
}

static
INT
WsStoreSetValue(IN OUT PWS_STORE_ITEM Item,
                IN PCWSTR Name,
                IN DWORD Type,
                IN const VOID *Data,
                IN DWORD Size)
{
    PWS_STORE_VALUE Value, *Link;

    Value = HeapAlloc(WsSockHeap, 0, FIELD_OFFSET(WS_STORE_VALUE, Data) + (SIZE_T)Size);
    if (!Value)
        return WSA_NOT_ENOUGH_MEMORY;

    lstrcpynW(Value->Name, Name, ARRAYSIZE(Value->Name));
    Value->Type = Type;
    Value->Size = Size;
    if (Size)
        RtlCopyMemory(Value->Data, Data, Size);

    for (Link = &Item->Values; *Link; Link = &(*Link)->Next)
    {
        if (!_wcsicmp((*Link)->Name, Name))
            break;
    }
    Value->Next = *Link ? (*Link)->Next : NULL;
    if (*Link)
        HeapFree(WsSockHeap, 0, *Link);
    *Link = Value;
    Item->Dirty = TRUE;
    return ERROR_SUCCESS;
}

static
INT
WsStoreLoadItem(IN HKEY EntriesKey,
                IN DWORD Index,
                OUT PWS_STORE_ITEM Item)
{
    WCHAR Name[CATALOG_VALUE_NAME_LENGTH];
    CHAR KeyName[13];
    DWORD NameLength, Type, Size, MaxSize, i;
    LONG Status;
    PBYTE Data;
    HKEY Key;
    INT ErrorCode = ERROR_SUCCESS;

    Item->Values = NULL;
    sprintf(KeyName, "%0""12""lu", Index);
    if (RegOpenKeyExA(EntriesKey, KeyName, 0, KEY_READ, &Key) != ERROR_SUCCESS)
        return WSANO_RECOVERY;

    if (RegQueryInfoKeyW(Key, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, &MaxSize, NULL, NULL) != ERROR_SUCCESS)
    {
        RegCloseKey(Key);
        return WSANO_RECOVERY;
    }

    Data = HeapAlloc(WsSockHeap, 0, MaxSize + 1);
    if (!Data)
    {
        RegCloseKey(Key);
        return WSA_NOT_ENOUGH_MEMORY;
    }

    for (i = 0; ErrorCode == ERROR_SUCCESS; i++)
    {
        NameLength = ARRAYSIZE(Name);
        Size = MaxSize;
        Status = RegEnumValueW(Key, i, Name, &NameLength, NULL, &Type, Data, &Size);
        if (Status == ERROR_NO_MORE_ITEMS)
            break;
        if (Status != ERROR_SUCCESS)
            ErrorCode = WSANO_RECOVERY;
        else
            ErrorCode = WsStoreSetValue(Item, Name, Type, Data, Size);
    }

    HeapFree(WsSockHeap, 0, Data);
    RegCloseKey(Key);
    if (ErrorCode != ERROR_SUCCESS)
        WsStoreFreeValues(Item);

    Item->StoredIndex = Index;
    Item->Dirty = FALSE;
    return ErrorCode;
}

static
INT
WsStoreWriteItem(IN HKEY EntriesKey,
                 IN DWORD Index,
                 IN PWS_STORE_ITEM Item)
{
    PWS_STORE_VALUE Value;
    CHAR KeyName[13];
    LONG Status;
    HKEY Key;

    sprintf(KeyName, "%0""12""lu", Index);
    Status = RegDeleteKeyA(EntriesKey, KeyName);
    if (Status != ERROR_SUCCESS && Status != ERROR_FILE_NOT_FOUND)
        return WSANO_RECOVERY;

    if (!Item)
        return ERROR_SUCCESS;

    if (RegCreateKeyExA(EntriesKey,
                        KeyName,
                        0,
                        NULL,
                        REG_OPTION_NON_VOLATILE,
                        KEY_ALL_ACCESS,
                        NULL,
                        &Key,
                        NULL) != ERROR_SUCCESS)
    {
        return WSANO_RECOVERY;
    }

    for (Value = Item->Values; Value && Status != ERROR_WRITE_FAULT; Value = Value->Next)
    {
        if (RegSetValueExW(Key, Value->Name, 0, Value->Type, Value->Data, Value->Size) != ERROR_SUCCESS)
            Status = ERROR_WRITE_FAULT;
    }
    RegCloseKey(Key);
    return Status == ERROR_WRITE_FAULT ? WSANO_RECOVERY : ERROR_SUCCESS;
}

static
INT
WsStoreLock(IN OUT PWS_STORE Store)
{
    DWORD Serial, Disposition;
    HKEY LockKey;
    INT ErrorCode;

    ErrorCode = WsStoreQueryDword(Store->CatalogKey, "Serial_Access_Num", &Store->Serial);
    if (ErrorCode != ERROR_SUCCESS)
        return ErrorCode;

    sprintf(Store->LockName, "%8.8lX", Store->Serial);
    if (RegCreateKeyExA(Store->CatalogKey,
                        Store->LockName,
                        0,
                        NULL,
                        REG_OPTION_VOLATILE,
                        KEY_ALL_ACCESS,
                        NULL,
                        &LockKey,
                        &Disposition) != ERROR_SUCCESS)
    {
        return WSANO_RECOVERY;
    }
    RegCloseKey(LockKey);
    if (Disposition != REG_CREATED_NEW_KEY)
        return WSATRY_AGAIN;
    Store->Locked = TRUE;

    ErrorCode = WsStoreQueryDword(Store->CatalogKey, "Serial_Access_Num", &Serial);
    if (ErrorCode == ERROR_SUCCESS && Serial != Store->Serial)
        ErrorCode = WSATRY_AGAIN;
    return ErrorCode;
}

static
INT
WsStoreSplit(IN PWS_STORE Store)
{
    PCSTR EntriesName, CountName;
    HKEY SourceKey, TargetKey;
    WS_STORE_ITEM Item;
    BOOL Wow64 = FALSE;
    INT ErrorCode;
    DWORD Count, i;

    ASSERT(Store->Locked);

    if (sizeof(PVOID) != sizeof(ULONGLONG) && (!IsWow64Process(GetCurrentProcess(), &Wow64) || !Wow64))
        return ERROR_SUCCESS;
    if (RegQueryValueExA(Store->CatalogKey, "Num_Catalog_Entries64", NULL, NULL, NULL, NULL) == ERROR_SUCCESS)
        return ERROR_SUCCESS;

    WsGetCatalogNames(Store->CatalogKey, TRUE, &EntriesName, &CountName);
    ErrorCode = WsStoreQueryDword(Store->CatalogKey, CountName, &Count);
    if (ErrorCode != ERROR_SUCCESS)
        return ErrorCode;
    if (RegOpenKeyExA(Store->CatalogKey, EntriesName, 0, KEY_READ, &SourceKey) != ERROR_SUCCESS)
        return WSANO_RECOVERY;
    if (RegCreateKeyExA(Store->CatalogKey, "Catalog_Entries64", 0, NULL, REG_OPTION_NON_VOLATILE, KEY_ALL_ACCESS,
                        NULL, &TargetKey, NULL) != ERROR_SUCCESS)
    {
        RegCloseKey(SourceKey);
        return WSANO_RECOVERY;
    }

    for (i = 1; i <= Count && ErrorCode == ERROR_SUCCESS; i++)
    {
        ErrorCode = WsStoreLoadItem(SourceKey, i, &Item);
        if (ErrorCode == ERROR_SUCCESS)
        {
            ErrorCode = WsStoreWriteItem(TargetKey, i, &Item);
            WsStoreFreeValues(&Item);
        }
    }
    RegCloseKey(TargetKey);
    RegCloseKey(SourceKey);

    /* Nobody uses the new entries before this value exists */
    if (ErrorCode == ERROR_SUCCESS)
        ErrorCode = WsStoreSetDword(Store->CatalogKey, "Num_Catalog_Entries64", Count);
    return ErrorCode;
}

static
INT
WsStoreOpen(OUT PWS_STORE Store,
            IN BOOLEAN NameSpace,
            IN BOOLEAN Catalog32,
            IN BOOLEAN Write)
{
    PCWSTR CurrentName = NameSpace ? L"Current_NameSpace_Catalog" : L"Current_Protocol_Catalog";
    WCHAR CatalogName[64];
    DWORD Type, Size = sizeof(CatalogName) - sizeof(WCHAR);
    REGSAM Access = Write ? KEY_ALL_ACCESS : KEY_READ;
    INT ErrorCode = WSANO_RECOVERY;
    HKEY RootKey;
    DWORD i;

    RtlZeroMemory(Store, sizeof(*Store));
    Store->NameSpace = NameSpace;
    Store->Catalog32 = Catalog32;

    RootKey = WsOpenRegistryRoot();
    if (!RootKey)
        return WSANO_RECOVERY;

    RtlZeroMemory(CatalogName, sizeof(CatalogName));
    if (RegQueryValueExW(RootKey, CurrentName, NULL, &Type, (LPBYTE)CatalogName, &Size) != ERROR_SUCCESS ||
        Type != REG_SZ)
    {
        wcscpy(CatalogName, NameSpace ? L"NameSpace_Catalog5" : L"Protocol_Catalog9");
    }

    if (RegOpenKeyExW(RootKey, CatalogName, 0, Access, &Store->CatalogKey) != ERROR_SUCCESS)
        Store->CatalogKey = NULL;
    RegCloseKey(RootKey);
    if (!Store->CatalogKey)
        return WSANO_RECOVERY;

    if (Write && ((ErrorCode = WsStoreLock(Store)) != ERROR_SUCCESS || (ErrorCode = WsStoreSplit(Store)) != ERROR_SUCCESS))
        goto Failure;

    WsGetCatalogNames(Store->CatalogKey, Catalog32, &Store->EntriesName, &Store->CountName);
    if (RegOpenKeyExA(Store->CatalogKey, Store->EntriesName, 0, Access, &Store->EntriesKey) != ERROR_SUCCESS)
    {
        Store->EntriesKey = NULL;
        ErrorCode = WSANO_RECOVERY;
        goto Failure;
    }

    ErrorCode = WsStoreQueryDword(Store->CatalogKey, Store->CountName, &Store->StoredCount);
    if (ErrorCode != ERROR_SUCCESS)
        goto Failure;

    Store->Items = HeapAlloc(WsSockHeap, HEAP_ZERO_MEMORY, ((SIZE_T)Store->StoredCount + 1) * sizeof(*Store->Items));
    if (!Store->Items)
    {
        ErrorCode = WSA_NOT_ENOUGH_MEMORY;
        goto Failure;
    }

    for (i = 0; i < Store->StoredCount; i++)
    {
        ErrorCode = WsStoreLoadItem(Store->EntriesKey, i + 1, &Store->Items[i]);
        if (ErrorCode != ERROR_SUCCESS)
            goto Failure;
        Store->Count++;
    }
    return ERROR_SUCCESS;

Failure:
    WsStoreClose(Store);
    return ErrorCode;
}

static
INT
WsStoreCommit(IN PWS_STORE Store)
{
    INT ErrorCode = ERROR_SUCCESS;
    DWORD i;

    ASSERT(Store->Locked);

    for (i = 0; i < Store->Count && ErrorCode == ERROR_SUCCESS; i++)
    {
        if (Store->Items[i].Dirty || Store->Items[i].StoredIndex != i + 1)
            ErrorCode = WsStoreWriteItem(Store->EntriesKey, i + 1, &Store->Items[i]);
    }
    if (ErrorCode == ERROR_SUCCESS && Store->Count != Store->StoredCount)
        ErrorCode = WsStoreSetDword(Store->CatalogKey, Store->CountName, Store->Count);
    for (i = Store->Count; i < Store->StoredCount && ErrorCode == ERROR_SUCCESS; i++)
        ErrorCode = WsStoreWriteItem(Store->EntriesKey, i + 1, NULL);
    if (ErrorCode == ERROR_SUCCESS)
        ErrorCode = WsStoreSetDword(Store->CatalogKey, "Serial_Access_Num", Store->Serial + 1);
    return ErrorCode;
}

static
PWS_PACKED_CATALOG_ITEM
WsStoreGetProtocol(IN PWS_STORE_ITEM Item)
{
    PWS_STORE_VALUE Value = WsStoreFindValue(Item, L"PackedCatalogItem");

    if (!Value || Value->Size < sizeof(WS_PACKED_CATALOG_ITEM))
        return NULL;
    return (PWS_PACKED_CATALOG_ITEM)Value->Data;
}

static
BOOL
WsStoreMatchProvider(IN PWS_STORE Store,
                     IN DWORD Index,
                     IN LPGUID ProviderId)
{
    PWS_PACKED_CATALOG_ITEM Protocol;
    PWS_STORE_VALUE Value;

    if (Store->NameSpace)
    {
        Value = WsStoreFindValue(&Store->Items[Index], L"ProviderId");
        return Value && Value->Size == sizeof(GUID) && !memcmp(Value->Data, ProviderId, sizeof(GUID));
    }

    Protocol = WsStoreGetProtocol(&Store->Items[Index]);
    return Protocol && !memcmp(&Protocol->ProtocolInfo.ProviderId, ProviderId, sizeof(GUID));
}

static
DWORD
WsStoreRemoveProvider(IN OUT PWS_STORE Store,
                      IN LPGUID ProviderId)
{
    DWORD i, Kept = 0, Removed;

    for (i = 0; i < Store->Count; i++)
    {
        if (WsStoreMatchProvider(Store, i, ProviderId))
            WsStoreFreeValues(&Store->Items[i]);
        else
            Store->Items[Kept++] = Store->Items[i];
    }
    Removed = Store->Count - Kept;
    Store->Count = Kept;
    return Removed;
}

static
INT
WsStoreRemoveAndCommit(IN BOOLEAN NameSpace,
                       IN BOOLEAN Catalog32,
                       IN LPGUID ProviderId)
{
    WS_STORE Store;
    INT ErrorCode;

    if (!ProviderId)
        return WSAEFAULT;

    ErrorCode = WsStoreOpen(&Store, NameSpace, Catalog32, TRUE);
    if (ErrorCode != ERROR_SUCCESS)
        return ErrorCode;

    ErrorCode = WsStoreRemoveProvider(&Store, ProviderId) ? WsStoreCommit(&Store) : WSAEINVAL;
    WsStoreClose(&Store);
    return ErrorCode;
}

static
BOOL
WsStoreMatchKey(IN PWS_STORE Store,
                IN DWORD Index,
                IN const VOID *Keys,
                IN DWORD KeyIndex)
{
    PWS_PACKED_CATALOG_ITEM Protocol;

    if (Store->NameSpace)
        return WsStoreMatchProvider(Store, Index, (LPGUID)Keys + KeyIndex);

    Protocol = WsStoreGetProtocol(&Store->Items[Index]);
    return Protocol && Protocol->ProtocolInfo.dwCatalogEntryId == ((const DWORD *)Keys)[KeyIndex];
}

static
INT
WsStoreReorder(IN BOOLEAN NameSpace,
               IN BOOLEAN Catalog32,
               IN const VOID *Keys,
               IN DWORD KeyCount)
{
    WS_STORE_ITEM Item;
    WS_STORE Store;
    INT ErrorCode;
    DWORD i, j;

    if (!Keys)
        return NameSpace ? WSAEFAULT : WSAEINVAL;

    ErrorCode = WsStoreOpen(&Store, NameSpace, Catalog32, TRUE);
    if (ErrorCode != ERROR_SUCCESS)
        return ErrorCode;

    if (KeyCount != Store.Count)
        ErrorCode = WSAEINVAL;

    for (i = 0; i < KeyCount && ErrorCode == ERROR_SUCCESS; i++)
    {
        for (j = i; j < Store.Count && !WsStoreMatchKey(&Store, j, Keys, i); j++);
        if (j == Store.Count)
        {
            ErrorCode = WSAEINVAL;
            break;
        }
        Item = Store.Items[j];
        RtlMoveMemory(&Store.Items[i + 1], &Store.Items[i], (j - i) * sizeof(Item));
        Store.Items[i] = Item;
    }

    if (ErrorCode == ERROR_SUCCESS)
        ErrorCode = WsStoreCommit(&Store);
    WsStoreClose(&Store);
    return ErrorCode;
}

static
INT
WsReturnLastError(IN INT ErrorCode)
{
    SetLastError(ErrorCode);
    return ErrorCode == ERROR_SUCCESS ? NO_ERROR : SOCKET_ERROR;
}

static
INT
WsReturnErrno(IN INT ErrorCode,
              OUT LPINT lpErrno)
{
    if (ErrorCode == ERROR_SUCCESS)
        return NO_ERROR;
    if (lpErrno)
        *lpErrno = ErrorCode;
    return SOCKET_ERROR;
}

static
INT
WsEnableNSProvider(IN BOOLEAN Catalog32,
                   IN LPGUID lpProviderId,
                   IN BOOL fEnable)
{
    DWORD Enabled = !!fEnable, i;
    WS_STORE Store;
    INT ErrorCode;

    if (!lpProviderId)
        return WsReturnLastError(WSAEFAULT);

    ErrorCode = WsStoreOpen(&Store, TRUE, Catalog32, TRUE);
    if (ErrorCode != ERROR_SUCCESS)
        return WsReturnLastError(ErrorCode);

    for (i = 0; i < Store.Count && !WsStoreMatchProvider(&Store, i, lpProviderId); i++);
    if (i == Store.Count)
        ErrorCode = WSAEINVAL;
    else
        ErrorCode = WsStoreSetValue(&Store.Items[i], L"Enabled", REG_DWORD, &Enabled, sizeof(Enabled));

    if (ErrorCode == ERROR_SUCCESS)
        ErrorCode = WsStoreCommit(&Store);
    WsStoreClose(&Store);
    return WsReturnLastError(ErrorCode);
}

static
INT
WsInstallNameSpaceEx(IN BOOLEAN Catalog32,
                     IN LPWSTR lpszIdentifier,
                     IN LPWSTR lpszPathName,
                     IN DWORD dwNameSpace,
                     IN DWORD dwVersion,
                     IN LPGUID lpProviderId,
                     IN LPBLOB lpProviderSpecific)
{
    DWORD Enabled = TRUE, StoresClasses = FALSE, i;
    PWS_STORE_ITEM Item;
    WS_STORE Store;
    INT ErrorCode;

    if (!lpszIdentifier || !lpszPathName || !lpProviderId || wcslen(lpszPathName) >= MAX_PATH ||
        (lpProviderSpecific && lpProviderSpecific->cbSize && !lpProviderSpecific->pBlobData))
    {
        return WsReturnLastError(WSAEINVAL);
    }

    ErrorCode = WsStoreOpen(&Store, TRUE, Catalog32, TRUE);
    if (ErrorCode != ERROR_SUCCESS)
        return WsReturnLastError(ErrorCode);

    for (i = 0; i < Store.Count; i++)
    {
        if (WsStoreMatchProvider(&Store, i, lpProviderId))
        {
            WsStoreClose(&Store);
            return WsReturnLastError(WSANO_RECOVERY);
        }
    }

    Item = &Store.Items[Store.Count++];
    if ((ErrorCode = WsStoreSetValue(Item, L"LibraryPath", REG_EXPAND_SZ, lpszPathName,
                                     (DWORD)(wcslen(lpszPathName) + 1) * sizeof(WCHAR))) == ERROR_SUCCESS &&
        (ErrorCode = WsStoreSetValue(Item, L"DisplayString", REG_SZ, lpszIdentifier,
                                     (DWORD)(wcslen(lpszIdentifier) + 1) * sizeof(WCHAR))) == ERROR_SUCCESS &&
        (ErrorCode = WsStoreSetValue(Item, L"ProviderId", REG_BINARY, lpProviderId,
                                     sizeof(*lpProviderId))) == ERROR_SUCCESS &&
        (ErrorCode = WsStoreSetValue(Item, L"SupportedNameSpace", REG_DWORD, &dwNameSpace,
                                     sizeof(dwNameSpace))) == ERROR_SUCCESS &&
        (ErrorCode = WsStoreSetValue(Item, L"Enabled", REG_DWORD, &Enabled, sizeof(Enabled))) == ERROR_SUCCESS &&
        (ErrorCode = WsStoreSetValue(Item, L"Version", REG_DWORD, &dwVersion, sizeof(dwVersion))) == ERROR_SUCCESS &&
        (ErrorCode = WsStoreSetValue(Item, L"StoresServiceClassInfo", REG_DWORD, &StoresClasses,
                                     sizeof(StoresClasses))) == ERROR_SUCCESS &&
        (ErrorCode = WsStoreSetValue(Item, L"ProviderInfo", REG_BINARY,
                                     lpProviderSpecific ? lpProviderSpecific->pBlobData : NULL,
                                     lpProviderSpecific ? lpProviderSpecific->cbSize : 0)) == ERROR_SUCCESS)
    {
        ErrorCode = WsStoreCommit(&Store);
    }

    WsStoreClose(&Store);
    return WsReturnLastError(ErrorCode);
}

INT
WSPAPI
WSCUnInstallNameSpace(IN LPGUID lpProviderId)
{
    return WsReturnLastError(WsStoreRemoveAndCommit(TRUE, FALSE, lpProviderId));
}

INT
WSPAPI
WSCWriteNameSpaceOrder(IN LPGUID lpProviderId,
                       IN DWORD dwNumberOfEntries)
{
    return WsStoreReorder(TRUE, FALSE, lpProviderId, dwNumberOfEntries);
}

INT
WSPAPI
WSCWriteProviderOrder(IN LPDWORD lpwdCatalogEntryId,
                      IN DWORD dwNumberOfEntries)
{
    return WsStoreReorder(FALSE, FALSE, lpwdCatalogEntryId, dwNumberOfEntries);
}

INT
WSPAPI
WSCDeinstallProvider(IN LPGUID lpProviderId,
                     OUT LPINT lpErrno)
{
    return WsReturnErrno(WsStoreRemoveAndCommit(FALSE, FALSE, lpProviderId), lpErrno);
}

static
INT
WsUpdateProvider(IN BOOLEAN Catalog32,
                 IN LPGUID lpProviderId,
                 IN const WCHAR FAR *lpszProviderDllPath,
                 IN const LPWSAPROTOCOL_INFOW lpProtocolInfoList,
                 IN DWORD dwNumberOfEntries,
                 OUT LPINT lpErrno)
{
    PWS_PACKED_CATALOG_ITEM Protocol;
    CHAR DllPath[MAX_PATH];
    WS_STORE Store;
    INT ErrorCode;
    DWORD i, j;

    if (!lpProviderId || !lpszProviderDllPath || !lpProtocolInfoList)
        return WsReturnErrno(WSAEFAULT, lpErrno);

    RtlZeroMemory(DllPath, sizeof(DllPath));
    if (!dwNumberOfEntries ||
        !WideCharToMultiByte(CP_ACP, 0, lpszProviderDllPath, -1, DllPath, sizeof(DllPath), NULL, NULL))
    {
        return WsReturnErrno(WSAEINVAL, lpErrno);
    }

    ErrorCode = WsStoreOpen(&Store, FALSE, Catalog32, TRUE);
    if (ErrorCode != ERROR_SUCCESS)
        return WsReturnErrno(ErrorCode, lpErrno);

    for (i = 0; i < dwNumberOfEntries && ErrorCode == ERROR_SUCCESS; i++)
    {
        for (j = 0; j < Store.Count; j++)
        {
            if (WsStoreMatchProvider(&Store, j, lpProviderId) &&
                WsStoreMatchKey(&Store, j, &lpProtocolInfoList[i].dwCatalogEntryId, 0))
            {
                break;
            }
        }
        if (j == Store.Count)
        {
            ErrorCode = WSAEINVAL;
            break;
        }

        Protocol = WsStoreGetProtocol(&Store.Items[j]);
        Protocol->ProtocolInfo = lpProtocolInfoList[i];
        Protocol->ProtocolInfo.ProviderId = *lpProviderId;
        RtlCopyMemory(Protocol->DllPath, DllPath, sizeof(DllPath));
        Store.Items[j].Dirty = TRUE;
    }

    if (ErrorCode == ERROR_SUCCESS)
        ErrorCode = WsStoreCommit(&Store);
    WsStoreClose(&Store);
    return WsReturnErrno(ErrorCode, lpErrno);
}

static
INT
WsSetProviderInfo(IN BOOLEAN Catalog32,
                  IN LPGUID lpProviderId,
                  IN WSC_PROVIDER_INFO_TYPE InfoType,
                  IN PBYTE Info,
                  IN size_t InfoSize,
                  IN DWORD Flags,
                  OUT LPINT lpErrno)
{
    WS_STORE Store;
    INT ErrorCode;
    DWORD i, Found = 0;

    if (InfoType == ProviderInfoAudit)
        return WsReturnErrno(ERROR_CALL_NOT_IMPLEMENTED, lpErrno);
    if (!lpProviderId || !Info)
        return WsReturnErrno(WSAEFAULT, lpErrno);
    if (InfoType != ProviderInfoLspCategories || InfoSize != sizeof(DWORD))
        return WsReturnErrno(WSAEINVAL, lpErrno);

    ErrorCode = WsStoreOpen(&Store, FALSE, Catalog32, TRUE);
    if (ErrorCode != ERROR_SUCCESS)
        return WsReturnErrno(ErrorCode, lpErrno);

    for (i = 0; i < Store.Count && ErrorCode == ERROR_SUCCESS; i++)
    {
        if (!WsStoreMatchProvider(&Store, i, lpProviderId))
            continue;
        ErrorCode = WsStoreSetValue(&Store.Items[i], L"LspCategories", REG_DWORD, Info, sizeof(DWORD));
        Found++;
    }

    if (ErrorCode == ERROR_SUCCESS)
        ErrorCode = Found ? WsStoreCommit(&Store) : WSAEINVALIDPROVIDER;
    WsStoreClose(&Store);
    return WsReturnErrno(ErrorCode, lpErrno);
}

static
INT
WsGetProviderInfo(IN BOOLEAN Catalog32,
                  IN LPGUID lpProviderId,
                  IN WSC_PROVIDER_INFO_TYPE InfoType,
                  OUT PBYTE Info,
                  IN OUT size_t *InfoSize,
                  IN DWORD Flags,
                  OUT LPINT lpErrno)
{
    PWS_STORE_VALUE Value;
    DWORD Categories = 0, i;
    WS_STORE Store;
    INT ErrorCode;

    if (InfoType == ProviderInfoAudit)
        return WsReturnErrno(ERROR_CALL_NOT_IMPLEMENTED, lpErrno);
    if (!lpProviderId || !InfoSize)
        return WsReturnErrno(WSAEFAULT, lpErrno);
    if (InfoType != ProviderInfoLspCategories)
        return WsReturnErrno(WSAEINVAL, lpErrno);

    ErrorCode = WsStoreOpen(&Store, FALSE, Catalog32, FALSE);
    if (ErrorCode != ERROR_SUCCESS)
        return WsReturnErrno(ErrorCode, lpErrno);

    for (i = 0; i < Store.Count && !WsStoreMatchProvider(&Store, i, lpProviderId); i++);
    if (i == Store.Count)
    {
        ErrorCode = WSAEINVALIDPROVIDER;
    }
    else
    {
        Value = WsStoreFindValue(&Store.Items[i], L"LspCategories");
        if (Value && Value->Size == sizeof(Categories))
            RtlCopyMemory(&Categories, Value->Data, sizeof(Categories));
        if (!Info || *InfoSize < sizeof(Categories))
            ErrorCode = WSAEFAULT;
        else
            RtlCopyMemory(Info, &Categories, sizeof(Categories));
        *InfoSize = sizeof(Categories);
    }

    WsStoreClose(&Store);
    return WsReturnErrno(ErrorCode, lpErrno);
}

static
LPWSTR
WsExpandCountedString(IN LPCWSTR String,
                      IN DWORD Length)
{
    LPWSTR Copy, Expanded = NULL;
    DWORD Size;

    if (Length > MAXUSHORT)
        return NULL;
    Copy = HeapAlloc(WsSockHeap, 0, (Length + 1) * sizeof(WCHAR));
    if (!Copy)
        return NULL;
    RtlCopyMemory(Copy, String, Length * sizeof(WCHAR));
    Copy[Length] = UNICODE_NULL;

    Size = ExpandEnvironmentStringsW(Copy, NULL, 0);
    if (Size)
        Expanded = HeapAlloc(WsSockHeap, 0, Size * sizeof(WCHAR));
    if (Expanded)
        ExpandEnvironmentStringsW(Copy, Expanded, Size);
    HeapFree(WsSockHeap, 0, Copy);
    return Expanded;
}

static
BOOL
WsApplicationValueEquals(IN HKEY Key,
                         IN PCWSTR Name,
                         IN LPCWSTR Expected)
{
    DWORD Type, Size = 0;
    LPWSTR Data;
    BOOL Equal;

    if (RegQueryValueExW(Key, Name, NULL, &Type, NULL, &Size) != ERROR_SUCCESS)
        return !*Expected;
    if (Type != REG_SZ)
        return FALSE;

    Data = HeapAlloc(WsSockHeap, HEAP_ZERO_MEMORY, Size + sizeof(WCHAR));
    if (!Data)
        return FALSE;
    Equal = RegQueryValueExW(Key, Name, NULL, NULL, (LPBYTE)Data, &Size) == ERROR_SUCCESS &&
            !_wcsicmp(Data, Expected);
    HeapFree(WsSockHeap, 0, Data);
    return Equal;
}

static
HKEY
WsFindApplication(IN HKEY CatalogKey,
                  IN LPCWSTR Path,
                  IN LPCWSTR Arguments,
                  IN REGSAM Access)
{
    WCHAR Name[32];
    DWORD Length, i;
    HKEY Key;

    for (i = 0; Length = ARRAYSIZE(Name),
                RegEnumKeyExW(CatalogKey, i, Name, &Length, NULL, NULL, NULL, NULL) == ERROR_SUCCESS; i++)
    {
        if (RegOpenKeyExW(CatalogKey, Name, 0, Access, &Key) != ERROR_SUCCESS)
            continue;
        if (WsApplicationValueEquals(Key, L"AppFullPath", Path) &&
            WsApplicationValueEquals(Key, L"AppArgs", Arguments))
        {
            return Key;
        }
        RegCloseKey(Key);
    }
    return NULL;
}

static
HKEY
WsCreateApplication(IN HKEY CatalogKey,
                    IN LPCWSTR Path,
                    IN LPCWSTR Arguments)
{
    DWORD Disposition = REG_OPENED_EXISTING_KEY, Id = 0;
    WCHAR Name[16];
    HKEY Key = NULL;
    LPCWSTR Char;

    for (Char = Path; *Char; Char++)
        Id = Id * 31 + towlower(*Char);

    for (;; Id++)
    {
        swprintf(Name, ARRAYSIZE(Name), L"%08lX", Id);
        if (RegCreateKeyExW(CatalogKey, Name, 0, NULL, REG_OPTION_NON_VOLATILE, KEY_ALL_ACCESS, NULL,
                            &Key, &Disposition) != ERROR_SUCCESS)
        {
            return NULL;
        }
        if (Disposition == REG_CREATED_NEW_KEY)
            break;
        RegCloseKey(Key);
    }

    if (RegSetValueExW(Key, L"AppFullPath", 0, REG_SZ, (LPBYTE)Path,
                       (DWORD)(wcslen(Path) + 1) * sizeof(WCHAR)) != ERROR_SUCCESS ||
        (*Arguments && RegSetValueExW(Key, L"AppArgs", 0, REG_SZ, (LPBYTE)Arguments,
                                      (DWORD)(wcslen(Arguments) + 1) * sizeof(WCHAR)) != ERROR_SUCCESS))
    {
        RegCloseKey(Key);
        RegDeleteKeyW(CatalogKey, Name);
        return NULL;
    }
    return Key;
}

static
INT
WsApplicationCategory(IN LPCWSTR Path,
                      IN DWORD PathLength,
                      IN LPCWSTR Extra,
                      IN DWORD ExtraLength,
                      IN BOOLEAN Write,
                      IN DWORD NewCategories,
                      OUT LPDWORD OldCategories)
{
    LPWSTR FullPath = NULL, Arguments = NULL;
    HKEY RootKey = NULL, CatalogKey = NULL, Key = NULL;
    INT ErrorCode;

    *OldCategories = 0;
    if (!Path)
        return WSAEFAULT;
    if (!PathLength || (ExtraLength && !Extra))
        return WSAEINVAL;

    FullPath = WsExpandCountedString(Path, PathLength);
    Arguments = WsExpandCountedString(Extra ? Extra : L"", Extra ? ExtraLength : 0);
    ErrorCode = WSA_NOT_ENOUGH_MEMORY;
    if (!FullPath || !Arguments)
        goto Quit;

    ErrorCode = WSANO_RECOVERY;
    RootKey = WsOpenRegistryRoot();
    if (!RootKey)
        goto Quit;

    if (Write)
    {
        if (RegCreateKeyExW(RootKey, APPLICATION_CATALOG, 0, NULL, REG_OPTION_NON_VOLATILE, KEY_ALL_ACCESS,
                            NULL, &CatalogKey, NULL) != ERROR_SUCCESS)
        {
            CatalogKey = NULL;
            goto Quit;
        }
    }
    else if (RegOpenKeyExW(RootKey, APPLICATION_CATALOG, 0, KEY_READ, &CatalogKey) != ERROR_SUCCESS)
    {
        CatalogKey = NULL;
        ErrorCode = WSASERVICE_NOT_FOUND;
        goto Quit;
    }

    Key = WsFindApplication(CatalogKey, FullPath, Arguments, Write ? KEY_ALL_ACCESS : KEY_READ);
    if (Key)
    {
        ErrorCode = WsStoreQueryDword(Key, "PermittedLspCategories", OldCategories);
        if (Write && ErrorCode != ERROR_SUCCESS)
            ErrorCode = ERROR_SUCCESS;
    }
    else if (!Write)
    {
        ErrorCode = WSASERVICE_NOT_FOUND;
    }
    else
    {
        Key = WsCreateApplication(CatalogKey, FullPath, Arguments);
        ErrorCode = Key ? ERROR_SUCCESS : WSANO_RECOVERY;
    }

    if (Write && ErrorCode == ERROR_SUCCESS)
        ErrorCode = WsStoreSetDword(Key, "PermittedLspCategories", *OldCategories | NewCategories);

Quit:
    if (Key) RegCloseKey(Key);
    if (CatalogKey) RegCloseKey(CatalogKey);
    if (RootKey) RegCloseKey(RootKey);
    if (FullPath) HeapFree(WsSockHeap, 0, FullPath);
    if (Arguments) HeapFree(WsSockHeap, 0, Arguments);
    return ErrorCode;
}

INT
WSPAPI
WSCGetApplicationCategory(IN LPCWSTR Path,
                          IN DWORD PathLength,
                          IN LPCWSTR Extra,
                          IN DWORD ExtraLength,
                          OUT DWORD *pPermittedLspCategories,
                          OUT LPINT lpErrno)
{
    DWORD Categories;
    INT ErrorCode;

    if (!pPermittedLspCategories)
        return WsReturnErrno(WSAEFAULT, lpErrno);

    ErrorCode = WsApplicationCategory(Path, PathLength, Extra, ExtraLength, FALSE, 0, &Categories);
    if (ErrorCode == ERROR_SUCCESS)
        *pPermittedLspCategories = Categories;
    return WsReturnErrno(ErrorCode, lpErrno);
}

INT
WSPAPI
WSCSetApplicationCategory(IN LPCWSTR Path,
                          IN DWORD PathLength,
                          IN LPCWSTR Extra,
                          IN DWORD ExtraLength,
                          IN DWORD PermittedLspCategories,
                          OUT DWORD *pPrevPermLspCat,
                          OUT LPINT lpErrno)
{
    DWORD Categories;
    INT ErrorCode;

    ErrorCode = WsApplicationCategory(Path, PathLength, Extra, ExtraLength, TRUE, PermittedLspCategories, &Categories);
    if (ErrorCode == ERROR_SUCCESS && pPrevPermLspCat)
        *pPrevPermLspCat = Categories;
    return WsReturnErrno(ErrorCode, lpErrno);
}

static
INT
WsEnumNameSpaceProvidersEx(IN BOOLEAN Catalog32,
                           IN OUT LPDWORD BufferLength,
                           OUT LPWSANAMESPACE_INFOEXW Buffer,
                           IN BOOLEAN Unicode)
{
    PWS_STORE_VALUE Name, Blob, Id;
    LPWSANAMESPACE_INFOEXW Info = Buffer;
    DWORD NameSize, NameSpaceId, Active, Version, i;
    SIZE_T Needed = 0;
    WS_STORE Store;
    PBYTE Data;
    INT ErrorCode;

    C_ASSERT(sizeof(WSANAMESPACE_INFOEXA) == sizeof(WSANAMESPACE_INFOEXW));

    if ((ErrorCode = WsQuickProlog()) != ERROR_SUCCESS)
        return WsReturnLastError(ErrorCode);
    if (!BufferLength)
        return WsReturnLastError(WSAEFAULT);

    ErrorCode = WsStoreOpen(&Store, TRUE, Catalog32, FALSE);
    if (ErrorCode != ERROR_SUCCESS)
        return WsReturnLastError(ErrorCode);

    for (i = 0; i < Store.Count; i++)
    {
        Name = WsStoreFindValue(&Store.Items[i], L"DisplayString");
        Blob = WsStoreFindValue(&Store.Items[i], L"ProviderInfo");
        Needed += sizeof(*Info) + sizeof(PVOID);
        Needed += Name ? Name->Size + sizeof(WCHAR) : sizeof(WCHAR);
        Needed += Blob ? ALIGN_UP_BY(Blob->Size, sizeof(PVOID)) : 0;
    }

    if (!Buffer || Needed > *BufferLength)
    {
        *BufferLength = (DWORD)Needed;
        WsStoreClose(&Store);
        return WsReturnLastError(WSAEFAULT);
    }

    Data = (PBYTE)(Info + Store.Count);
    RtlZeroMemory(Buffer, Needed);
    for (i = 0; i < Store.Count; i++, Info++)
    {
        Name = WsStoreFindValue(&Store.Items[i], L"DisplayString");
        Blob = WsStoreFindValue(&Store.Items[i], L"ProviderInfo");
        Id = WsStoreFindValue(&Store.Items[i], L"ProviderId");

        if (Id && Id->Size == sizeof(GUID))
            RtlCopyMemory(&Info->NSProviderId, Id->Data, sizeof(GUID));
        NameSpaceId = Active = Version = 0;
        if ((Id = WsStoreFindValue(&Store.Items[i], L"SupportedNameSpace")) && Id->Size == sizeof(DWORD))
            NameSpaceId = *(PDWORD)Id->Data;
        if ((Id = WsStoreFindValue(&Store.Items[i], L"Enabled")) && Id->Size == sizeof(DWORD))
            Active = *(PDWORD)Id->Data;
        if ((Id = WsStoreFindValue(&Store.Items[i], L"Version")) && Id->Size == sizeof(DWORD))
            Version = *(PDWORD)Id->Data;
        Info->dwNameSpace = NameSpaceId;
        Info->fActive = !!Active;
        Info->dwVersion = Version;

        if (Blob && Blob->Size)
        {
            Info->ProviderSpecific.cbSize = Blob->Size;
            Info->ProviderSpecific.pBlobData = Data;
            RtlCopyMemory(Data, Blob->Data, Blob->Size);
            Data += ALIGN_UP_BY(Blob->Size, sizeof(PVOID));
        }

        NameSize = Name ? Name->Size : 0;
        Info->lpszIdentifier = (LPWSTR)Data;
        if (NameSize && Unicode)
            RtlCopyMemory(Data, Name->Data, NameSize);
        else if (NameSize)
            WideCharToMultiByte(CP_ACP, 0, (LPWSTR)Name->Data, NameSize / sizeof(WCHAR), (LPSTR)Data, NameSize, NULL, NULL);
        Data += ALIGN_UP_BY(NameSize + sizeof(WCHAR), sizeof(PVOID));
    }

    ErrorCode = (INT)Store.Count;
    WsStoreClose(&Store);
    return ErrorCode;
}

INT
WSAAPI
WSAEnumNameSpaceProvidersExW(IN OUT LPDWORD lpdwBufferLength,
                             OUT LPWSANAMESPACE_INFOEXW lpnspBuffer)
{
    return WsEnumNameSpaceProvidersEx(FALSE, lpdwBufferLength, lpnspBuffer, TRUE);
}

INT
WSAAPI
WSAEnumNameSpaceProvidersExA(IN OUT LPDWORD lpdwBufferLength,
                             OUT LPWSANAMESPACE_INFOEXA lpnspBuffer)
{
    return WsEnumNameSpaceProvidersEx(FALSE, lpdwBufferLength, (LPWSANAMESPACE_INFOEXW)lpnspBuffer, FALSE);
}

INT
WSPAPI
WSCEnableNSProvider(IN LPGUID lpProviderId,
                    IN BOOL fEnable)
{
    return WsEnableNSProvider(FALSE, lpProviderId, fEnable);
}

INT
WSPAPI
WSCEnableNSProvider32(IN LPGUID lpProviderId,
                      IN BOOL fEnable)
{
    return WsEnableNSProvider(TRUE, lpProviderId, fEnable);
}

INT
WSPAPI
WSCInstallNameSpaceEx(IN LPWSTR lpszIdentifier,
                      IN LPWSTR lpszPathName,
                      IN DWORD dwNameSpace,
                      IN DWORD dwVersion,
                      IN LPGUID lpProviderId,
                      IN LPBLOB lpProviderSpecific)
{
    return WsInstallNameSpaceEx(FALSE, lpszIdentifier, lpszPathName, dwNameSpace, dwVersion, lpProviderId, lpProviderSpecific);
}

INT
WSPAPI
WSCInstallNameSpaceEx32(IN LPWSTR lpszIdentifier,
                        IN LPWSTR lpszPathName,
                        IN DWORD dwNameSpace,
                        IN DWORD dwVersion,
                        IN LPGUID lpProviderId,
                        IN LPBLOB lpProviderSpecific)
{
    return WsInstallNameSpaceEx(TRUE, lpszIdentifier, lpszPathName, dwNameSpace, dwVersion, lpProviderId, lpProviderSpecific);
}

INT
WSPAPI
WSCUpdateProvider(IN LPGUID lpProviderId,
                  IN const WCHAR FAR *lpszProviderDllPath,
                  IN const LPWSAPROTOCOL_INFOW lpProtocolInfoList,
                  IN DWORD dwNumberOfEntries,
                  OUT LPINT lpErrno)
{
    return WsUpdateProvider(FALSE, lpProviderId, lpszProviderDllPath, lpProtocolInfoList, dwNumberOfEntries, lpErrno);
}

INT
WSPAPI
WSCUpdateProvider32(IN LPGUID lpProviderId,
                    IN const WCHAR FAR *lpszProviderDllPath,
                    IN const LPWSAPROTOCOL_INFOW lpProtocolInfoList,
                    IN DWORD dwNumberOfEntries,
                    OUT LPINT lpErrno)
{
    return WsUpdateProvider(TRUE, lpProviderId, lpszProviderDllPath, lpProtocolInfoList, dwNumberOfEntries, lpErrno);
}

INT
WSPAPI
WSCSetProviderInfo(IN LPGUID lpProviderId,
                   IN WSC_PROVIDER_INFO_TYPE InfoType,
                   IN PBYTE Info,
                   IN size_t InfoSize,
                   IN DWORD Flags,
                   OUT LPINT lpErrno)
{
    return WsSetProviderInfo(FALSE, lpProviderId, InfoType, Info, InfoSize, Flags, lpErrno);
}

INT
WSPAPI
WSCSetProviderInfo32(IN LPGUID lpProviderId,
                     IN WSC_PROVIDER_INFO_TYPE InfoType,
                     IN PBYTE Info,
                     IN size_t InfoSize,
                     IN DWORD Flags,
                     OUT LPINT lpErrno)
{
    return WsSetProviderInfo(TRUE, lpProviderId, InfoType, Info, InfoSize, Flags, lpErrno);
}

INT
WSPAPI
WSCGetProviderInfo(IN LPGUID lpProviderId,
                   IN WSC_PROVIDER_INFO_TYPE InfoType,
                   OUT PBYTE Info,
                   IN OUT size_t *InfoSize,
                   IN DWORD Flags,
                   OUT LPINT lpErrno)
{
    return WsGetProviderInfo(FALSE, lpProviderId, InfoType, Info, InfoSize, Flags, lpErrno);
}

INT
WSPAPI
WSCGetProviderInfo32(IN LPGUID lpProviderId,
                     IN WSC_PROVIDER_INFO_TYPE InfoType,
                     OUT PBYTE Info,
                     IN OUT size_t *InfoSize,
                     IN DWORD Flags,
                     OUT LPINT lpErrno)
{
    return WsGetProviderInfo(TRUE, lpProviderId, InfoType, Info, InfoSize, Flags, lpErrno);
}

INT
WSPAPI
WSCUnInstallNameSpace32(IN LPGUID lpProviderId)
{
    return WsReturnLastError(WsStoreRemoveAndCommit(TRUE, TRUE, lpProviderId));
}

INT
WSPAPI
WSCWriteNameSpaceOrder32(IN LPGUID lpProviderId,
                         IN DWORD dwNumberOfEntries)
{
    return WsStoreReorder(TRUE, TRUE, lpProviderId, dwNumberOfEntries);
}

INT
WSPAPI
WSCWriteProviderOrder32(IN LPDWORD lpwdCatalogEntryId,
                        IN DWORD dwNumberOfEntries)
{
    return WsStoreReorder(FALSE, TRUE, lpwdCatalogEntryId, dwNumberOfEntries);
}

INT
WSPAPI
WSCDeinstallProvider32(IN LPGUID lpProviderId,
                       OUT LPINT lpErrno)
{
    return WsReturnErrno(WsStoreRemoveAndCommit(FALSE, TRUE, lpProviderId), lpErrno);
}

INT
WSPAPI
WSCInstallNameSpace(IN LPWSTR lpszIdentifier,
                    IN LPWSTR lpszPathName,
                    IN DWORD dwNameSpace,
                    IN DWORD dwVersion,
                    IN LPGUID lpProviderId)
{
    return WsInstallNameSpaceEx(FALSE, lpszIdentifier, lpszPathName, dwNameSpace, dwVersion, lpProviderId, NULL);
}

INT
WSPAPI
WSCInstallNameSpace32(IN LPWSTR lpszIdentifier,
                      IN LPWSTR lpszPathName,
                      IN DWORD dwNameSpace,
                      IN DWORD dwVersion,
                      IN LPGUID lpProviderId)
{
    return WsInstallNameSpaceEx(TRUE, lpszIdentifier, lpszPathName, dwNameSpace, dwVersion, lpProviderId, NULL);
}

INT
WSPAPI
WSCEnumNameSpaceProvidersEx32(IN OUT LPDWORD lpdwBufferLength,
                              OUT LPWSANAMESPACE_INFOEXW lpnspBuffer)
{
    return WsEnumNameSpaceProvidersEx(TRUE, lpdwBufferLength, lpnspBuffer, TRUE);
}

INT
WSPAPI
WSCEnumNameSpaceProviders32(IN OUT LPDWORD lpdwBufferLength,
                            OUT LPWSANAMESPACE_INFOW lpnspBuffer)
{
    LPWSANAMESPACE_INFOEXW Info = NULL;
    DWORD Length = 0, Needed = 0;
    LPWSTR Name;
    INT Count, i;

    if (!lpdwBufferLength)
        return WsReturnLastError(WSAEFAULT);

    /* The catalog can grow between the two calls */
    while ((Count = WsEnumNameSpaceProvidersEx(TRUE, &Length, Info, TRUE)) == SOCKET_ERROR)
    {
        if (Info)
            HeapFree(WsSockHeap, 0, Info);
        if (GetLastError() != WSAEFAULT)
            return SOCKET_ERROR;
        Info = HeapAlloc(WsSockHeap, 0, max(Length, sizeof(*Info)));
        if (!Info)
            return WsReturnLastError(WSA_NOT_ENOUGH_MEMORY);
    }

    for (i = 0; i < Count; i++)
        Needed += sizeof(*lpnspBuffer) + (DWORD)(wcslen(Info[i].lpszIdentifier) + 1) * sizeof(WCHAR);
    if (!lpnspBuffer || *lpdwBufferLength < Needed)
    {
        *lpdwBufferLength = Needed;
        if (Info)
            HeapFree(WsSockHeap, 0, Info);
        return WsReturnLastError(WSAEFAULT);
    }

    Name = (LPWSTR)(lpnspBuffer + Count);
    for (i = 0; i < Count; i++)
    {
        lpnspBuffer[i].NSProviderId = Info[i].NSProviderId;
        lpnspBuffer[i].dwNameSpace = Info[i].dwNameSpace;
        lpnspBuffer[i].fActive = Info[i].fActive;
        lpnspBuffer[i].dwVersion = Info[i].dwVersion;
        lpnspBuffer[i].lpszIdentifier = Name;
        wcscpy(Name, Info[i].lpszIdentifier);
        Name += wcslen(Name) + 1;
    }
    if (Info)
        HeapFree(WsSockHeap, 0, Info);
    return Count;
}

INT
WSPAPI
WSCEnumProtocols32(IN LPINT lpiProtocols,
                   OUT LPWSAPROTOCOL_INFOW lpProtocolBuffer,
                   IN OUT LPDWORD lpdwBufferLength,
                   OUT LPINT lpErrno)
{
    PWS_PACKED_CATALOG_ITEM Protocol;
    DWORD Count = 0, Capacity, i;
    WS_STORE Store;
    INT ErrorCode;

    if (!lpdwBufferLength)
        return WsReturnErrno(WSAEFAULT, lpErrno);

    ErrorCode = WsStoreOpen(&Store, FALSE, TRUE, FALSE);
    if (ErrorCode != ERROR_SUCCESS)
        return WsReturnErrno(ErrorCode, lpErrno);

    Capacity = lpProtocolBuffer ? *lpdwBufferLength / sizeof(*lpProtocolBuffer) : 0;
    for (i = 0; i < Store.Count; i++)
    {
        Protocol = WsStoreGetProtocol(&Store.Items[i]);
        if (!Protocol || !CheckProtocolMatch(lpiProtocols, &Protocol->ProtocolInfo))
            continue;
        if (Count < Capacity)
            lpProtocolBuffer[Count] = Protocol->ProtocolInfo;
        Count++;
    }
    WsStoreClose(&Store);

    if (Count > Capacity)
    {
        *lpdwBufferLength = Count * sizeof(*lpProtocolBuffer);
        return WsReturnErrno(WSAENOBUFS, lpErrno);
    }
    return Count;
}

INT
WSPAPI
WSCGetProviderPath32(IN LPGUID lpProviderId,
                     OUT LPWSTR lpszProviderDllPath,
                     IN OUT LPINT lpProviderDllPathLen,
                     OUT LPINT lpErrno)
{
    PWS_PACKED_CATALOG_ITEM Protocol;
    WCHAR Path[MAX_PATH];
    WS_STORE Store;
    INT ErrorCode, Length;
    DWORD i;

    if (!lpProviderId || !lpszProviderDllPath || !lpProviderDllPathLen)
        return WsReturnErrno(WSAEFAULT, lpErrno);

    ErrorCode = WsStoreOpen(&Store, FALSE, TRUE, FALSE);
    if (ErrorCode != ERROR_SUCCESS)
        return WsReturnErrno(ErrorCode, lpErrno);

    for (i = 0; i < Store.Count && !WsStoreMatchProvider(&Store, i, lpProviderId); i++);
    if (i == Store.Count)
    {
        ErrorCode = WSAEINVAL;
    }
    else
    {
        Protocol = WsStoreGetProtocol(&Store.Items[i]);
        Protocol->DllPath[ARRAYSIZE(Protocol->DllPath) - 1] = ANSI_NULL;
        Length = MultiByteToWideChar(CP_ACP, 0, Protocol->DllPath, -1, Path, ARRAYSIZE(Path));
        if (!Length)
        {
            ErrorCode = WSANO_RECOVERY;
        }
        else if (Length > *lpProviderDllPathLen)
        {
            *lpProviderDllPathLen = Length;
            ErrorCode = WSAEFAULT;
        }
        else
        {
            /* Like WSCGetProviderPath, without the terminator */
            RtlCopyMemory(lpszProviderDllPath, Path, Length * sizeof(WCHAR));
            *lpProviderDllPathLen = Length - 1;
        }
    }
    WsStoreClose(&Store);
    return WsReturnErrno(ErrorCode, lpErrno);
}

/* FirstId is 0 to take new catalog identifiers, or the one that the other catalog has already used */
static
INT
WsInstallProtocols(IN BOOLEAN Catalog32,
                   IN LPGUID ProviderId,
                   IN LPCWSTR Path,
                   IN CONST WSAPROTOCOL_INFOW *Protocols,
                   IN DWORD ProtocolCount,
                   IN OUT PDWORD FirstId)
{
    WS_PACKED_CATALOG_ITEM Protocol;
    PWS_STORE_ITEM Items;
    DWORD NextId, i;
    WS_STORE Store;
    INT ErrorCode;

    if (!ProviderId || !Path || !Protocols || !ProtocolCount || ProtocolCount > MAXUSHORT)
        return WSAEINVAL;

    RtlZeroMemory(&Protocol, sizeof(Protocol));
    if (!WideCharToMultiByte(CP_ACP, 0, Path, -1, Protocol.DllPath, sizeof(Protocol.DllPath), NULL, NULL))
        return WSAEINVAL;

    ErrorCode = WsStoreOpen(&Store, FALSE, Catalog32, TRUE);
    if (ErrorCode != ERROR_SUCCESS)
        return ErrorCode;

    for (i = 0; i < Store.Count; i++)
    {
        if (WsStoreMatchProvider(&Store, i, ProviderId))
        {
            ErrorCode = WSANO_RECOVERY;
            goto Quit;
        }
    }

    ErrorCode = WsStoreQueryDword(Store.CatalogKey, "Next_Catalog_Entry_ID", &NextId);
    if (ErrorCode != ERROR_SUCCESS)
        goto Quit;

    Items = HeapReAlloc(WsSockHeap, HEAP_ZERO_MEMORY, Store.Items,
                        ((SIZE_T)Store.Count + ProtocolCount) * sizeof(*Items));
    if (!Items)
    {
        ErrorCode = WSA_NOT_ENOUGH_MEMORY;
        goto Quit;
    }
    Store.Items = Items;

    if (!*FirstId)
    {
        *FirstId = NextId;
        ErrorCode = WsStoreSetDword(Store.CatalogKey, "Next_Catalog_Entry_ID", NextId + ProtocolCount);
    }
    for (i = 0; i < ProtocolCount && ErrorCode == ERROR_SUCCESS; i++)
    {
        Protocol.ProtocolInfo = Protocols[i];
        Protocol.ProtocolInfo.ProviderId = *ProviderId;
        Protocol.ProtocolInfo.dwCatalogEntryId = *FirstId + i;
        ErrorCode = WsStoreSetValue(&Store.Items[Store.Count++], L"PackedCatalogItem", REG_BINARY, &Protocol, sizeof(Protocol));
    }
    if (ErrorCode == ERROR_SUCCESS)
        ErrorCode = WsStoreCommit(&Store);

Quit:
    WsStoreClose(&Store);
    return ErrorCode;
}

INT
WSPAPI
WSCInstallProvider(IN LPGUID lpProviderId,
                   IN CONST WCHAR *lpszProviderDllPath,
                   IN CONST LPWSAPROTOCOL_INFOW lpProtocolInfoList,
                   IN DWORD dwNumberOfEntries,
                   OUT LPINT lpErrno)
{
    DWORD FirstId = 0;

    return WsReturnErrno(WsInstallProtocols(FALSE, lpProviderId, lpszProviderDllPath, lpProtocolInfoList,
                                            dwNumberOfEntries, &FirstId), lpErrno);
}

INT
WSPAPI
WSCInstallProvider64_32(IN LPGUID lpProviderId,
                        IN CONST WCHAR *lpszProviderDllPath,
                        IN CONST LPWSAPROTOCOL_INFOW lpProtocolInfoList,
                        IN DWORD dwNumberOfEntries,
                        OUT LPINT lpErrno)
{
    DWORD FirstId = 0;
    INT ErrorCode;

    ErrorCode = WsInstallProtocols(FALSE, lpProviderId, lpszProviderDllPath, lpProtocolInfoList,
                                   dwNumberOfEntries, &FirstId);
    if (ErrorCode == ERROR_SUCCESS)
    {
        ErrorCode = WsInstallProtocols(TRUE, lpProviderId, lpszProviderDllPath, lpProtocolInfoList,
                                       dwNumberOfEntries, &FirstId);
        if (ErrorCode != ERROR_SUCCESS)
            WsStoreRemoveAndCommit(FALSE, FALSE, lpProviderId);
    }
    return WsReturnErrno(ErrorCode, lpErrno);
}
