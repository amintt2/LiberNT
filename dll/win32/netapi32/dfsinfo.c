/*
 * PROJECT:     LiberNT NetAPI DLL
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Copy DFS information into one buffer
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "netapi32.h"

#include <rpc.h>
#include "netdfs_c.h"
#include "dfsinfo.h"

#define NO_FIELD 0xffff
#define FIELD(Level, Name) FIELD_OFFSET(DFS_INFO_##Level, Name)

typedef struct _DFS_LEVEL
{
    USHORT Level;
    USHORT Size;
    USHORT Strings[2];
    USHORT Storage;
    USHORT StorageCount;
    USHORT StorageSize;
    USHORT Security;
    USHORT SecurityLength;
} DFS_LEVEL;

static const DFS_LEVEL DfsLevels[] =
{
    {1, sizeof(DFS_INFO_1), {FIELD(1, EntryPath), NO_FIELD}, NO_FIELD, 0, 0, NO_FIELD, 0},
    {2, sizeof(DFS_INFO_2), {FIELD(2, EntryPath), FIELD(2, Comment)}, NO_FIELD, 0, 0, NO_FIELD, 0},
    {3, sizeof(DFS_INFO_3), {FIELD(3, EntryPath), FIELD(3, Comment)}, FIELD(3, Storage), FIELD(3, NumberOfStorages),
     sizeof(DFS_STORAGE_INFO), NO_FIELD, 0},
    {4, sizeof(DFS_INFO_4), {FIELD(4, EntryPath), FIELD(4, Comment)}, FIELD(4, Storage), FIELD(4, NumberOfStorages),
     sizeof(DFS_STORAGE_INFO), NO_FIELD, 0},
    {5, sizeof(DFS_INFO_5), {FIELD(5, EntryPath), FIELD(5, Comment)}, NO_FIELD, 0, 0, NO_FIELD, 0},
    {6, sizeof(DFS_INFO_6), {FIELD(6, EntryPath), FIELD(6, Comment)}, FIELD(6, Storage), FIELD(6, NumberOfStorages),
     sizeof(DFS_STORAGE_INFO_1), NO_FIELD, 0},
    {7, sizeof(DFS_INFO_7), {NO_FIELD, NO_FIELD}, NO_FIELD, 0, 0, NO_FIELD, 0},
    {8, sizeof(DFS_INFO_8), {FIELD(8, EntryPath), FIELD(8, Comment)}, NO_FIELD, 0, 0,
     FIELD(8, pSecurityDescriptor), FIELD(8, SecurityDescriptorLength)},
    {9, sizeof(DFS_INFO_9), {FIELD(9, EntryPath), FIELD(9, Comment)}, FIELD(9, Storage), FIELD(9, NumberOfStorages),
     sizeof(DFS_STORAGE_INFO_1), FIELD(9, pSecurityDescriptor), FIELD(9, SecurityDescriptorLength)},
    {50, sizeof(DFS_INFO_50), {NO_FIELD, NO_FIELD}, NO_FIELD, 0, 0, NO_FIELD, 0},
    {100, sizeof(DFS_INFO_100), {FIELD(100, Comment), NO_FIELD}, NO_FIELD, 0, 0, NO_FIELD, 0},
    {150, sizeof(DFS_INFO_150), {NO_FIELD, NO_FIELD}, NO_FIELD, 0, 0,
     FIELD(150, pSecurityDescriptor), FIELD(150, SecurityDescriptorLength)},
    {200, sizeof(DFS_INFO_200), {FIELD(200, FtDfsName), NO_FIELD}, NO_FIELD, 0, 0, NO_FIELD, 0},
    {300, sizeof(DFS_INFO_300), {FIELD(300, DfsName), NO_FIELD}, NO_FIELD, 0, 0, NO_FIELD, 0},
};

C_ASSERT(FIELD_OFFSET(DFS_STORAGE_INFO, ServerName) == FIELD_OFFSET(DFS_STORAGE_INFO_1, ServerName));
C_ASSERT(FIELD_OFFSET(DFS_STORAGE_INFO, ShareName) == FIELD_OFFSET(DFS_STORAGE_INFO_1, ShareName));

static const DFS_LEVEL *
DfsFindLevel(DWORD Level)
{
    ULONG Index;

    for (Index = 0; Index < _countof(DfsLevels); Index++)
    {
        if (DfsLevels[Index].Level == Level)
            return &DfsLevels[Index];
    }
    return NULL;
}

BOOL
DfsIsKnownLevel(
    _In_ DWORD Level)
{
    return DfsFindLevel(Level) != NULL;
}

static BOOL
DfsReserve(SIZE_T *Used, SIZE_T Count, SIZE_T Size, SIZE_T *Offset)
{
    SIZE_T Start = ALIGN_UP_BY(*Used, sizeof(PVOID));

    if (Size != 0 && Count > (MAXDWORD - Start) / Size)
        return FALSE;
    *Offset = Start;
    *Used = Start + Count * Size;
    return *Used <= MAXDWORD - sizeof(PVOID);
}

static BOOL
DfsPackBytes(PBYTE Buffer, SIZE_T *Used, PVOID *Target, const void *Source, SIZE_T Count, SIZE_T Size)
{
    SIZE_T Offset;

    if (Source == NULL)
        return TRUE;
    if (!DfsReserve(Used, Count, Size, &Offset))
        return FALSE;
    if (Buffer != NULL)
    {
        CopyMemory(Buffer + Offset, Source, Count * Size);
        *Target = Buffer + Offset;
    }
    return TRUE;
}

static BOOL
DfsPackText(PBYTE Buffer, SIZE_T *Used, PVOID *Target, PCWSTR Source)
{
    return DfsPackBytes(Buffer, Used, Target, Source, Source != NULL ? wcslen(Source) + 1 : 0, sizeof(WCHAR));
}

static BOOL
DfsPackEntries(const DFS_LEVEL *Layout, const BYTE *Source, DWORD Count, PBYTE Buffer, SIZE_T *Used)
{
    DWORD Index, Field, Storage;
    PVOID Entries = NULL, Unused;

    if (!DfsPackBytes(Buffer, Used, &Entries, Source, Count, Layout->Size))
        return FALSE;
    for (Index = 0; Index < Count; Index++, Source += Layout->Size)
    {
        PBYTE Target = Buffer != NULL ? (PBYTE)Entries + Index * Layout->Size : NULL;

        for (Field = 0; Field < _countof(Layout->Strings); Field++)
        {
            USHORT Offset = Layout->Strings[Field];

            if (Offset != NO_FIELD &&
                !DfsPackText(Buffer, Used, Target ? (PVOID *)(Target + Offset) : &Unused, *(PCWSTR *)(Source + Offset)))
                return FALSE;
        }
        if (Layout->Security != NO_FIELD &&
            !DfsPackBytes(Buffer, Used, Target ? (PVOID *)(Target + Layout->Security) : &Unused,
                          *(PVOID *)(Source + Layout->Security), *(PULONG)(Source + Layout->SecurityLength), 1))
            return FALSE;
        if (Layout->Storage != NO_FIELD)
        {
            const BYTE *Item = *(const BYTE **)(Source + Layout->Storage);
            DWORD StorageCount = *(PDWORD)(Source + Layout->StorageCount);
            PVOID Items = NULL;

            if (Item == NULL && StorageCount != 0)
                return FALSE;
            if (!DfsPackBytes(Buffer, Used, &Items, Item, StorageCount, Layout->StorageSize))
                return FALSE;
            if (Target != NULL)
                *(PVOID *)(Target + Layout->Storage) = Items;
            for (Storage = 0; Storage < StorageCount; Storage++, Item += Layout->StorageSize)
            {
                const DFS_STORAGE_INFO *From = (const DFS_STORAGE_INFO *)Item;
                DFS_STORAGE_INFO *To = NULL;

                if (Items != NULL)
                    To = (DFS_STORAGE_INFO *)((PBYTE)Items + Storage * Layout->StorageSize);

                if (!DfsPackText(Buffer, Used, To ? (PVOID *)&To->ServerName : &Unused, From->ServerName) ||
                    !DfsPackText(Buffer, Used, To ? (PVOID *)&To->ShareName : &Unused, From->ShareName))
                    return FALSE;
            }
        }
    }
    return TRUE;
}

NET_API_STATUS
DfsPackInfo(
    _In_ DWORD Level,
    _In_opt_ const void *Source,
    _In_ DWORD Count,
    _Outptr_result_maybenull_ LPBYTE *Buffer)
{
    const DFS_LEVEL *Layout = DfsFindLevel(Level);
    NET_API_STATUS Status;
    SIZE_T Used = 0;
    PVOID Packed;

    *Buffer = NULL;
    if (Layout == NULL)
        return ERROR_INVALID_LEVEL;
    if (Count == 0)
        return NERR_Success;
    if (Source == NULL || !DfsPackEntries(Layout, Source, Count, NULL, &Used))
        return ERROR_INVALID_DATA;
    Status = NetApiBufferAllocate((DWORD)Used, &Packed);
    if (Status != NERR_Success)
        return Status;
    Used = 0;
    DfsPackEntries(Layout, Source, Count, Packed, &Used);
    *Buffer = Packed;
    return NERR_Success;
}

VOID
DfsFreeInfo(
    _In_ DWORD Level,
    _In_opt_ PVOID Source,
    _In_ DWORD Count)
{
    const DFS_LEVEL *Layout = DfsFindLevel(Level);
    PBYTE Entry = Source;
    DWORD Index, Field, Storage;

    if (Source == NULL || Layout == NULL)
        return;
    for (Index = 0; Index < Count; Index++, Entry += Layout->Size)
    {
        for (Field = 0; Field < _countof(Layout->Strings); Field++)
        {
            if (Layout->Strings[Field] != NO_FIELD)
                midl_user_free(*(PVOID *)(Entry + Layout->Strings[Field]));
        }
        if (Layout->Security != NO_FIELD)
            midl_user_free(*(PVOID *)(Entry + Layout->Security));
        if (Layout->Storage != NO_FIELD)
        {
            PBYTE Items = *(PBYTE *)(Entry + Layout->Storage);

            for (Storage = 0; Items != NULL && Storage < *(PDWORD)(Entry + Layout->StorageCount); Storage++)
            {
                DFS_STORAGE_INFO *Item = (DFS_STORAGE_INFO *)(Items + Storage * Layout->StorageSize);

                midl_user_free(Item->ServerName);
                midl_user_free(Item->ShareName);
            }
            midl_user_free(Items);
        }
    }
    midl_user_free(Source);
}
