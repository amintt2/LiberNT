/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     DFS information is packed into one buffer and freed completely
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdlib.h>
#include <string.h>
#include "dll/win32/netapi32/dfsinfo.c"
#include <hostcheck.h>

static ULONG Blocks;
static DWORD PackedSize;

NET_API_STATUS WINAPI NetApiBufferAllocate(DWORD Size, LPVOID *Buffer)
{
    PackedSize = Size;
    *Buffer = malloc(Size);
    memset(*Buffer, 0xcc, Size);
    return NERR_Success;
}

void __RPC_USER midl_user_free(void *Memory)
{
    if (Memory != NULL)
        Blocks--;
    free(Memory);
}

static PVOID Clone(const void *Data, SIZE_T Size)
{
    PVOID Copy = malloc(Size);

    Blocks++;
    memcpy(Copy, Data, Size);
    return Copy;
}

static PWSTR Text(PCWSTR Value)
{
    return Clone(Value, (wcslen(Value) + 1) * sizeof(WCHAR));
}

static BOOL Inside(const void *Pointer, const void *Buffer)
{
    return (PBYTE)Pointer >= (PBYTE)Buffer && (PBYTE)Pointer < (PBYTE)Buffer + PackedSize;
}

static void TestLevel9(void)
{
    static const BYTE Security[5] = {1, 2, 3, 4, 5};
    DFS_STORAGE_INFO_1 Storage[2] = {{0}};
    DFS_INFO_9 Source[2] = {{0}}, *Entries, *Packed;
    LPBYTE Buffer;

    Storage[0].State = 7;
    Storage[0].ServerName = Text(L"one");
    Storage[0].ShareName = Text(L"share");
    Storage[0].TargetPriority.TargetPriorityRank = 3;
    Storage[1].ServerName = Text(L"two");
    Source[0].EntryPath = Text(L"\\\\server\\root");
    Source[0].Comment = Text(L"");
    Source[0].Timeout = 300;
    Source[0].SecurityDescriptorLength = sizeof(Security);
    Source[0].pSecurityDescriptor = Clone(Security, sizeof(Security));
    Source[0].NumberOfStorages = 2;
    Source[0].Storage = Clone(Storage, sizeof(Storage));
    Source[1].EntryPath = Text(L"\\\\server\\root\\link");
    Entries = Clone(Source, sizeof(Source));

    HOST_CHECK(DfsPackInfo(9, Entries, 2, &Buffer) == NERR_Success);
    DfsFreeInfo(9, Entries, 2);
    HOST_CHECK(Blocks == 0);
    Packed = (DFS_INFO_9 *)Buffer;
    HOST_CHECK(wcscmp(Packed[0].EntryPath, L"\\\\server\\root") == 0 && Inside(Packed[0].EntryPath, Buffer));
    HOST_CHECK(Packed[0].Comment[0] == 0 && Inside(Packed[0].Comment, Buffer) && Packed[0].Timeout == 300);
    HOST_CHECK(Packed[0].SecurityDescriptorLength == 5 && Inside(Packed[0].pSecurityDescriptor, Buffer) &&
               memcmp(Packed[0].pSecurityDescriptor, Security, sizeof(Security)) == 0);
    HOST_CHECK(Packed[0].NumberOfStorages == 2 && Inside(Packed[0].Storage, Buffer));
    HOST_CHECK(Packed[0].Storage[0].State == 7 && Packed[0].Storage[0].TargetPriority.TargetPriorityRank == 3);
    HOST_CHECK(wcscmp(Packed[0].Storage[0].ServerName, L"one") == 0 && Inside(Packed[0].Storage[0].ServerName, Buffer));
    HOST_CHECK(wcscmp(Packed[0].Storage[0].ShareName, L"share") == 0 && Inside(Packed[0].Storage[0].ShareName, Buffer));
    HOST_CHECK(wcscmp(Packed[0].Storage[1].ServerName, L"two") == 0 && Packed[0].Storage[1].ShareName == NULL);
    HOST_CHECK(wcscmp(Packed[1].EntryPath, L"\\\\server\\root\\link") == 0 && Packed[1].Comment == NULL);
    HOST_CHECK(Packed[1].Storage == NULL && Packed[1].pSecurityDescriptor == NULL);
    HOST_CHECK((ULONG_PTR)Packed[0].Storage % sizeof(PVOID) == 0);
    free(Buffer);
}

static void TestLevels(void)
{
    static const DWORD Levels[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 50, 100, 150, 200, 300};
    static const DWORD Unknown[] = {0, 10, 51, 101, 107, 151, 201, 299, 65537};
    BYTE Empty[256] = {0};
    LPBYTE Buffer;
    ULONG Index;

    for (Index = 0; Index < _countof(Levels); Index++)
    {
        const DFS_LEVEL *Layout = DfsFindLevel(Levels[Index]);

        HOST_CHECK(DfsIsKnownLevel(Levels[Index]) && Layout->Size <= sizeof(Empty));
        HOST_CHECK(DfsPackInfo(Levels[Index], Empty, 1, &Buffer) == NERR_Success && Buffer != NULL);
        HOST_CHECK(PackedSize == Layout->Size && memcmp(Buffer, Empty, PackedSize) == 0);
        free(Buffer);
        DfsFreeInfo(Levels[Index], Clone(Empty, Layout->Size), 1);
        HOST_CHECK(Blocks == 0);
    }
    for (Index = 0; Index < _countof(Unknown); Index++)
        HOST_CHECK(!DfsIsKnownLevel(Unknown[Index]) &&
                   DfsPackInfo(Unknown[Index], Empty, 1, &Buffer) == ERROR_INVALID_LEVEL && Buffer == NULL);
}

static void TestDamage(void)
{
    DFS_INFO_3 Three = {0};
    DFS_INFO_150 Security = {0};
    LPBYTE Buffer;
    BYTE Byte = 0;

    HOST_CHECK(DfsPackInfo(1, NULL, 0, &Buffer) == NERR_Success && Buffer == NULL);
    HOST_CHECK(DfsPackInfo(1, NULL, 1, &Buffer) == ERROR_INVALID_DATA && Buffer == NULL);
    Three.NumberOfStorages = 1;
    HOST_CHECK(DfsPackInfo(3, &Three, 1, &Buffer) == ERROR_INVALID_DATA && Buffer == NULL);
    Security.pSecurityDescriptor = &Byte;
    Security.SecurityDescriptorLength = 0xffffffff;
    HOST_CHECK(DfsPackInfo(150, &Security, 1, &Buffer) == ERROR_INVALID_DATA && Buffer == NULL);
}

int main(void)
{
    TestLevel9();
    TestLevels();
    TestDamage();
    return HOST_CHECK_DONE();
}
