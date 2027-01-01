/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for string, bitmap, table, compression and security functions that ntdll shares with the kernel
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"

#define LOAD(Return, Name, ...) \
    Return (NTAPI *p##Name)(__VA_ARGS__) = (void *)GetProcAddress(GetModuleHandleA("ntdll.dll"), #Name); \
    ok(p##Name != NULL, #Name " is not exported\n")

static void TestStrings(void)
{
    /* U+0041 U+00E9 U+20AC U+1F600 and their UTF-8 forms from the Unicode standard */
    static const WCHAR Wide[] = L"A\x00e9\x20ac\xd83d\xde00";
    static const CHAR Utf8[] = "A\xc3\xa9\xe2\x82\xac\xf0\x9f\x98\x80";
    static CHAR Long[70001];
    UNICODE_STRING Source;
    ANSI_STRING String;
    CHAR Small[6];
    NTSTATUS Status;
    LOAD(NTSTATUS, RtlInitStringEx, PANSI_STRING, PCSZ);
    LOAD(NTSTATUS, RtlInitUTF8StringEx, PANSI_STRING, PCSZ);
    LOAD(NTSTATUS, RtlUnicodeStringToUTF8String, PANSI_STRING, PCUNICODE_STRING, BOOLEAN);
    LOAD(VOID, RtlFreeUTF8String, PANSI_STRING);
    NTSTATUS (NTAPI *Init[])(PANSI_STRING, PCSZ) = { pRtlInitStringEx, pRtlInitUTF8StringEx };
    ULONG i;

    memset(Long, 'a', sizeof(Long) - 1);
    for (i = 0; i < _countof(Init); i++)
    {
        if (!Init[i]) continue;
        ok_ntstatus(Init[i](&String, "abc"), STATUS_SUCCESS);
        ok_int(String.Length, 3);
        ok_int(String.MaximumLength, 4);
        ok_str(String.Buffer, "abc");
        ok_ntstatus(Init[i](&String, NULL), STATUS_SUCCESS);
        ok_int(String.Length, 0);
        ok_int(String.MaximumLength, 0);
        ok_ptr(String.Buffer, NULL);
        ok_ntstatus(Init[i](&String, Long), STATUS_NAME_TOO_LONG);
    }

    if (!pRtlUnicodeStringToUTF8String || !pRtlFreeUTF8String) return;
    RtlInitUnicodeString(&Source, Wide);
    ok_ntstatus(pRtlUnicodeStringToUTF8String(&String, &Source, TRUE), STATUS_SUCCESS);
    ok_int(String.Length, sizeof(Utf8) - 1);
    ok_int(String.MaximumLength, sizeof(Utf8));
    ok(!memcmp(String.Buffer, Utf8, sizeof(Utf8)), "%s\n", wine_dbgstr_an(String.Buffer, String.Length));
    pRtlFreeUTF8String(&String);
    ok_ptr(String.Buffer, NULL);

    String.Buffer = Small;
    String.MaximumLength = 5;
    RtlInitUnicodeString(&Source, L"abcd");
    ok_ntstatus(pRtlUnicodeStringToUTF8String(&String, &Source, FALSE), STATUS_SUCCESS);
    ok_int(String.Length, 4);
    ok_str(Small, "abcd");

    /* Open: the documentation has the first status, a kernel test that ran on Windows 11 the second. Utf8ShortBuffer
       prints what the function does. */
    RtlInitUnicodeString(&Source, L"abcde");
    Status = pRtlUnicodeStringToUTF8String(&String, &Source, FALSE);
    ok(Status == STATUS_BUFFER_OVERFLOW || Status == STATUS_BUFFER_TOO_SMALL, "status %08lx\n", Status);
}

static void TestBitmaps(void)
{
    ULONG Bits = 0xb5, Other = 0xffff, Long[2] = { 0x80000000, 0x00000001 };
    RTL_BITMAP Map, Target, LongMap;
    LOAD(VOID, RtlSetBit, PRTL_BITMAP, ULONG);
    LOAD(VOID, RtlClearBit, PRTL_BITMAP, ULONG);
    LOAD(ULONG, RtlNumberOfSetBitsInRange, PRTL_BITMAP, ULONG, ULONG);
    LOAD(ULONG, RtlNumberOfClearBitsInRange, PRTL_BITMAP, ULONG, ULONG);
    LOAD(VOID, RtlCopyBitMap, PRTL_BITMAP, PRTL_BITMAP, ULONG);
    LOAD(VOID, RtlExtractBitMap, PRTL_BITMAP, PRTL_BITMAP, ULONG, ULONG);

    RtlInitializeBitMap(&Map, &Bits, 8);
    RtlInitializeBitMap(&Target, &Other, 16);
    RtlInitializeBitMap(&LongMap, Long, 64);

    if (pRtlNumberOfSetBitsInRange)
    {
        /* 10110101: the bits 2 to 5 are 1, 0, 1, 1 */
        ok_int(pRtlNumberOfSetBitsInRange(&Map, 2, 4), 3);
        ok_int(pRtlNumberOfSetBitsInRange(&Map, 0, 8), 5);
        ok_int(pRtlNumberOfSetBitsInRange(&LongMap, 31, 2), 2);
        ok_int(pRtlNumberOfSetBitsInRange(&Map, 7, 2), -1);
    }
    if (pRtlNumberOfClearBitsInRange)
    {
        ok_int(pRtlNumberOfClearBitsInRange(&Map, 2, 4), 1);
        ok_int(pRtlNumberOfClearBitsInRange(&Map, 0, 8), 3);
        ok_int(pRtlNumberOfClearBitsInRange(&LongMap, 30, 4), 2);
        ok_int(pRtlNumberOfClearBitsInRange(&Map, 7, 2), -1);
    }
    if (pRtlCopyBitMap)
    {
        /* The whole source goes to the given bit of the destination */
        pRtlCopyBitMap(&Map, &Target, 4);
        ok_hex(Other, 0xfb5f);
        /* What does not fit is left out */
        pRtlCopyBitMap(&Map, &Target, 12);
        ok_hex(Other, 0x5b5f);
    }
    if (pRtlExtractBitMap)
    {
        /* The given bits of the source go to the start of the destination */
        Other = 0xff00;
        pRtlExtractBitMap(&Map, &Target, 2, 4);
        ok_hex(Other & 0xf, 0xd);
        ok_hex(Other & 0xfff0, 0xff00);
        Other = 0;
        pRtlExtractBitMap(&LongMap, &Target, 31, 2);
        ok_hex(Other, 3);
    }
    if (pRtlSetBit && pRtlClearBit)
    {
        pRtlSetBit(&Map, 1);
        ok_hex(Bits, 0xb7);
        pRtlSetBit(&Map, 1);
        ok_hex(Bits, 0xb7);
        pRtlClearBit(&Map, 0);
        ok_hex(Bits, 0xb6);
        pRtlClearBit(&LongMap, 32);
        ok_hex(Long[1], 0);
        ok_hex(Long[0], 0x80000000);
    }
}

static void TestHashTable(void)
{
    RTL_DYNAMIC_HASH_TABLE_ENTRY Entries[10], *Entry;
    RTL_DYNAMIC_HASH_TABLE_ENUMERATOR Enumerator;
    PRTL_DYNAMIC_HASH_TABLE Table = NULL;
    ULONG Seen = 0, i;
    LOAD(BOOLEAN, RtlCreateHashTableEx, PRTL_DYNAMIC_HASH_TABLE *, ULONG, ULONG, ULONG);
    LOAD(BOOLEAN, RtlInitStrongEnumerationHashTable, PRTL_DYNAMIC_HASH_TABLE, PRTL_DYNAMIC_HASH_TABLE_ENUMERATOR);
    LOAD(PRTL_DYNAMIC_HASH_TABLE_ENTRY, RtlStronglyEnumerateEntryHashTable, PRTL_DYNAMIC_HASH_TABLE, PRTL_DYNAMIC_HASH_TABLE_ENUMERATOR);
    LOAD(VOID, RtlEndStrongEnumerationHashTable, PRTL_DYNAMIC_HASH_TABLE, PRTL_DYNAMIC_HASH_TABLE_ENUMERATOR);

    LOAD(BOOLEAN, RtlInsertEntryHashTable, PRTL_DYNAMIC_HASH_TABLE, PRTL_DYNAMIC_HASH_TABLE_ENTRY, ULONG_PTR, PVOID);
    LOAD(BOOLEAN, RtlRemoveEntryHashTable, PRTL_DYNAMIC_HASH_TABLE, PRTL_DYNAMIC_HASH_TABLE_ENTRY, PVOID);
    LOAD(VOID, RtlDeleteHashTable, PRTL_DYNAMIC_HASH_TABLE);

    if (!pRtlInsertEntryHashTable || !pRtlRemoveEntryHashTable || !pRtlDeleteHashTable) return;
    if (!pRtlCreateHashTableEx || !pRtlInitStrongEnumerationHashTable || !pRtlStronglyEnumerateEntryHashTable || !pRtlEndStrongEnumerationHashTable) return;

    /* The size has to be a power of two */
    ok_int(pRtlCreateHashTableEx(&Table, 300, 0, 0), FALSE);
    Table = NULL;
    ok_int(pRtlCreateHashTableEx(&Table, 256, 0, 0), TRUE);
    if (!Table) return;
    ok_int(Table->TableSize, 256);
    ok_int(Table->NumEntries, 0);

    /* The signature 0 is reserved */
    for (i = 0; i < _countof(Entries); i++)
        ok_int(pRtlInsertEntryHashTable(Table, &Entries[i], (i + 1) * 7, NULL), TRUE);
    ok_int(Table->NumEntries, _countof(Entries));

    ok_int(pRtlInitStrongEnumerationHashTable(Table, &Enumerator), TRUE);
    while ((Entry = pRtlStronglyEnumerateEntryHashTable(Table, &Enumerator)))
    {
        i = (ULONG)(Entry - Entries);
        ok(i < _countof(Entries) && !(Seen & (1 << i)), "entry %lu is wrong or came twice\n", i);
        if (i >= _countof(Entries)) break;
        Seen |= 1 << i;
    }
    pRtlEndStrongEnumerationHashTable(Table, &Enumerator);
    ok_hex(Seen, 0x3ff);
    ok_int(Table->NumEnumerators, 0);

    for (i = 0; i < _countof(Entries); i++)
    {
        ok_int(pRtlRemoveEntryHashTable(Table, &Entries[i], NULL), TRUE);
        ok_int(Table->NumEntries, _countof(Entries) - 1 - i);
    }
    ok_int(pRtlInitStrongEnumerationHashTable(Table, &Enumerator), TRUE);
    ok_ptr(pRtlStronglyEnumerateEntryHashTable(Table, &Enumerator), NULL);
    pRtlEndStrongEnumerationHashTable(Table, &Enumerator);
    pRtlDeleteHashTable(Table);
}

typedef struct _ITEM { ULONG Key, Value; } ITEM;
static ULONG CompareMask = ~0u;

static RTL_GENERIC_COMPARE_RESULTS NTAPI Compare(PRTL_AVL_TABLE Table, PVOID First, PVOID Second)
{
    ULONG a = ((ITEM *)First)->Key & CompareMask, b = ((ITEM *)Second)->Key & CompareMask;
    return a < b ? GenericLessThan : a > b ? GenericGreaterThan : GenericEqual;
}
static PVOID NTAPI Allocate(PRTL_AVL_TABLE Table, CLONG Size) { return HeapAlloc(GetProcessHeap(), 0, Size); }
static VOID NTAPI Free(PRTL_AVL_TABLE Table, PVOID Buffer) { HeapFree(GetProcessHeap(), 0, Buffer); }

static void TestTree(void)
{
    RTL_AVL_TABLE Table;
    TABLE_SEARCH_RESULT Result;
    PVOID Node, Restart;
    ITEM Item, *Found;
    ULONG i;
    LOAD(PVOID, RtlLookupFirstMatchingElementGenericTableAvl, PRTL_AVL_TABLE, PVOID, PVOID *);
    LOAD(VOID, RtlDeleteElementGenericTableAvlEx, PRTL_AVL_TABLE, PVOID);

    RtlInitializeGenericTableAvl(&Table, Compare, Allocate, Free, NULL);
    for (i = 0; i < 32; i++)
    {
        Item.Key = i;
        Item.Value = i * 3;
        RtlInsertElementGenericTableAvl(&Table, &Item, sizeof(Item), NULL);
    }

    if (pRtlLookupFirstMatchingElementGenericTableAvl)
    {
        /* 16 to 23 are equal without their low bits: the first one in the order of the table is 16 */
        CompareMask = ~7u;
        Item.Key = 21;
        Found = pRtlLookupFirstMatchingElementGenericTableAvl(&Table, &Item, &Restart);
        ok(Found && Found->Key == 16 && Found->Value == 48, "key %ld\n", Found ? (LONG)Found->Key : -1);
        ok(Restart != NULL, "no restart key\n");
        Item.Key = 40;
        ok_ptr(pRtlLookupFirstMatchingElementGenericTableAvl(&Table, &Item, &Restart), NULL);
        CompareMask = ~0u;
    }
    if (pRtlDeleteElementGenericTableAvlEx)
    {
        Item.Key = 9;
        Found = RtlLookupElementGenericTableFullAvl(&Table, &Item, &Node, &Result);
        ok(Found && Result == TableFoundNode, "result %d\n", Result);
        pRtlDeleteElementGenericTableAvlEx(&Table, Node);
        ok_int(RtlNumberGenericTableElementsAvl(&Table), 31);
        ok_ptr(RtlLookupElementGenericTableAvl(&Table, &Item), NULL);
        Item.Key = 10;
        ok(RtlLookupElementGenericTableAvl(&Table, &Item) != NULL, "another element is gone\n");
    }
    while ((Found = RtlGetElementGenericTableAvl(&Table, 0)))
        if (!RtlDeleteElementGenericTableAvl(&Table, Found)) break;
}

static void TestCompression(void)
{
    /* A header, the flags of up to eight elements, then the elements: "Wine" and a copy of its four bytes */
    static UCHAR Literals[] = { 0x04, 0xb0, 0x00, 'W', 'i', 'n', 'e' }, Copy[] = { 0x06, 0xb0, 0x10, 'W', 'i', 'n', 'e', 0x01, 0x30 };
    static UCHAR Data[8192], Packed[16384], Read[8192];
    ULONG Size, Fragment, Length = 0, i;
    PVOID Workspace;
    LOAD(NTSTATUS, RtlDecompressBufferEx, USHORT, PUCHAR, ULONG, PUCHAR, ULONG, PULONG, PVOID);

    if (!pRtlDecompressBufferEx) return;
    for (i = 0; i < sizeof(Data); i++) Data[i] = (UCHAR)(i / 64 * 7 + i % 5);
    ok_ntstatus(RtlGetCompressionWorkSpaceSize(COMPRESSION_FORMAT_LZNT1, &Size, &Fragment), STATUS_SUCCESS);
    Workspace = HeapAlloc(GetProcessHeap(), 0, Size + Fragment);
    ok_ntstatus(RtlCompressBuffer(COMPRESSION_FORMAT_LZNT1, Data, sizeof(Data), Packed, sizeof(Packed), 4096, &Length, Workspace), STATUS_SUCCESS);
    ok(Length && Length < sizeof(Data), "%lu bytes\n", Length);

    ok_ntstatus(pRtlDecompressBufferEx(COMPRESSION_FORMAT_LZNT1, Read, sizeof(Read), Packed, Length, &Size, Workspace), STATUS_SUCCESS);
    ok_int(Size, sizeof(Data));
    ok(!memcmp(Read, Data, sizeof(Data)), "other data\n");
    ok_ntstatus(pRtlDecompressBufferEx(COMPRESSION_FORMAT_NONE, Read, sizeof(Read), Packed, Length, &Size, Workspace), STATUS_INVALID_PARAMETER);
    ok_ntstatus(pRtlDecompressBufferEx(COMPRESSION_FORMAT_DEFAULT, Read, sizeof(Read), Packed, Length, &Size, Workspace), STATUS_INVALID_PARAMETER);
    ok_ntstatus(pRtlDecompressBufferEx(0xf, Read, sizeof(Read), Packed, Length, &Size, Workspace), STATUS_UNSUPPORTED_COMPRESSION);

    memset(Read, 0x11, 16);
    ok_ntstatus(pRtlDecompressBufferEx(COMPRESSION_FORMAT_LZNT1, Read, 8, Copy, sizeof(Copy), &Size, Workspace), STATUS_SUCCESS);
    ok_int(Size, 8);
    ok(!memcmp(Read, "WineWine\x11", 9), "%s\n", wine_dbgstr_an((char *)Read, 9));
    /* RtlCompression: a copy is cut off where the buffer ends */
    memset(Read, 0x11, 16);
    Size = 0;
    ok_ntstatus(pRtlDecompressBufferEx(COMPRESSION_FORMAT_LZNT1, Read, 7, Copy, sizeof(Copy), &Size, Workspace), STATUS_SUCCESS);
    ok_int(Size, 7);
    ok(!memcmp(Read, "WineWin\x11", 8), "%s\n", wine_dbgstr_an((char *)Read, 8));
    /* ntdll_winetest rtl: Windows cuts single bytes off without an error */
    memset(Read, 0x11, 16);
    Size = 0;
    ok_ntstatus(pRtlDecompressBufferEx(COMPRESSION_FORMAT_LZNT1, Read, 3, Literals, sizeof(Literals), &Size, Workspace), STATUS_SUCCESS);
    ok_int(Size, 3);
    ok(!memcmp(Read, "Win\x11", 4), "%s\n", wine_dbgstr_an((char *)Read, 4));
    HeapFree(GetProcessHeap(), 0, Workspace);
}

/* The new identifier is shorter than the old one and ends where the readable memory ends */
static void TestShortSid(NTSTATUS (NTAPI *pRtlReplaceSidInSd)(PSECURITY_DESCRIPTOR, PSID, PSID, PULONG))
{
    static SID_IDENTIFIER_AUTHORITY Authority = { SECURITY_NT_AUTHORITY };
    UCHAR Old[SECURITY_MAX_SID_SIZE], Owner[SECURITY_MAX_SID_SIZE];
    SECURITY_DESCRIPTOR Descriptor;
    NTSTATUS Status = STATUS_SUCCESS;
    ULONG Changes = 99, OldProtect, i;
    UCHAR *Pages = VirtualAlloc(NULL, 0x2000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    PSID Short;

    ok(Pages != NULL, "error %lu\n", GetLastError());
    if (!Pages) return;
    Short = Pages + 0x1000 - RtlLengthRequiredSid(1);
    RtlInitializeSid(Short, &Authority, 1);
    *RtlSubAuthoritySid(Short, 0) = 18;
    ok(VirtualProtect(Pages + 0x1000, 0x1000, PAGE_NOACCESS, &OldProtect), "error %lu\n", GetLastError());
    RtlInitializeSid(Old, &Authority, 5);
    for (i = 0; i < 5; i++) *RtlSubAuthoritySid(Old, i) = 21 + i;
    RtlCopySid(sizeof(Owner), Owner, Old);
    RtlCreateSecurityDescriptor(&Descriptor, SECURITY_DESCRIPTOR_REVISION);
    RtlSetOwnerSecurityDescriptor(&Descriptor, Owner, FALSE);

    _SEH2_TRY
    {
        Status = pRtlReplaceSidInSd(&Descriptor, Old, Short, &Changes);
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        ok(FALSE, "exception %08lx: read past the end of the new identifier\n", _SEH2_GetExceptionCode());
    }
    _SEH2_END;
    ok(!NT_SUCCESS(Status), "status %08lx\n", Status);
    ok_int(Changes, 0);
    ok(RtlEqualSid(Owner, Old), "the owner was changed\n");
    VirtualFree(Pages, 0, MEM_RELEASE);
}

static void TestSecurity(void)
{
    static SID_IDENTIFIER_AUTHORITY Authority = { SECURITY_NT_AUTHORITY };
    PSID Old, New, Other, Owner, Sid;
    UCHAR AclBuffer[256];
    PACL Acl = (PACL)AclBuffer;
    SECURITY_DESCRIPTOR Descriptor;
    PACCESS_ALLOWED_ACE Ace;
    BOOLEAN Defaulted;
    ULONG Changes = 0;
    LOAD(NTSTATUS, RtlReplaceSidInSd, PSECURITY_DESCRIPTOR, PSID, PSID, PULONG);
    LOAD(BOOLEAN, RtlIsNonEmptyDirectoryReparsePointAllowed, ULONG);

    if (pRtlReplaceSidInSd)
    {
        RtlAllocateAndInitializeSid(&Authority, 5, 21, 1, 2, 3, 1000, 0, 0, 0, &Old);
        RtlAllocateAndInitializeSid(&Authority, 5, 21, 4, 5, 6, 2000, 0, 0, 0, &New);
        RtlAllocateAndInitializeSid(&Authority, 2, 32, 544, 0, 0, 0, 0, 0, 0, &Other);
        RtlCreateSecurityDescriptor(&Descriptor, SECURITY_DESCRIPTOR_REVISION);
        RtlCreateAcl(Acl, sizeof(AclBuffer), ACL_REVISION);
        RtlAddAccessAllowedAce(Acl, ACL_REVISION, GENERIC_READ, Other);
        RtlAddAccessAllowedAce(Acl, ACL_REVISION, GENERIC_ALL, Old);
        RtlSetDaclSecurityDescriptor(&Descriptor, TRUE, Acl, FALSE);
        RtlSetGroupSecurityDescriptor(&Descriptor, Other, FALSE);
        Owner = RtlAllocateHeap(RtlGetProcessHeap(), 0, RtlLengthSid(Old));
        RtlCopySid(RtlLengthSid(Old), Owner, Old);
        RtlSetOwnerSecurityDescriptor(&Descriptor, Owner, FALSE);

        /* The owner and one entry of the list have the old identifier */
        ok_ntstatus(pRtlReplaceSidInSd(&Descriptor, Old, New, &Changes), STATUS_SUCCESS);
        ok_int(Changes, 2);
        RtlGetOwnerSecurityDescriptor(&Descriptor, &Sid, &Defaulted);
        ok(RtlEqualSid(Sid, New), "another owner\n");
        RtlGetGroupSecurityDescriptor(&Descriptor, &Sid, &Defaulted);
        ok(RtlEqualSid(Sid, Other), "another group\n");
        RtlGetAce(Acl, 0, (PVOID *)&Ace);
        ok(RtlEqualSid(&Ace->SidStart, Other), "the first entry was changed\n");
        RtlGetAce(Acl, 1, (PVOID *)&Ace);
        ok(RtlEqualSid(&Ace->SidStart, New), "the second entry was not changed\n");
        ok_ntstatus(pRtlReplaceSidInSd(&Descriptor, Old, New, &Changes), STATUS_SUCCESS);
        ok_int(Changes, 0);
        TestShortSid(pRtlReplaceSidInSd);
        RtlFreeHeap(RtlGetProcessHeap(), 0, Owner);
        RtlFreeSid(Old);
        RtlFreeSid(New);
        RtlFreeSid(Other);
    }
    if (pRtlIsNonEmptyDirectoryReparsePointAllowed)
    {
        /* The directory bit of a tag, 0x10000000, allows it */
        ok_int(pRtlIsNonEmptyDirectoryReparsePointAllowed(0x9000001a), TRUE);
        ok_int(pRtlIsNonEmptyDirectoryReparsePointAllowed(IO_REPARSE_TAG_MOUNT_POINT), FALSE);
        ok_int(pRtlIsNonEmptyDirectoryReparsePointAllowed(IO_REPARSE_TAG_SYMLINK), FALSE);
    }
}

START_TEST(RtlLibraryExports)
{
    TestStrings();
    TestBitmaps();
    TestHashTable();
    TestTree();
    TestCompression();
    TestSecurity();
}
