/*
 * PROJECT:     LiberNT Offline Registry Library
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Hive file format 1.3 to 1.6
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "offreg_private.h"

#define BLOCK 4096
#define NIL 0xFFFFFFFF

#define SIGNATURE_BASE 0x66676572
#define SIGNATURE_BIN 0x6E696268
#define SIGNATURE_NODE 0x6B6E
#define SIGNATURE_VALUE 0x6B76
#define SIGNATURE_SECURITY 0x6B73
#define SIGNATURE_BIG_DATA 0x6264
#define SIGNATURE_INDEX_LEAF 0x696C
#define SIGNATURE_FAST_LEAF 0x666C
#define SIGNATURE_HASH_LEAF 0x686C
#define SIGNATURE_INDEX_ROOT 0x6972

#define VALUE_INLINE 0x80000000
#define VALUE_NARROW_NAME 1
#define BIG_DATA_PART 16344
#define LEAF_ENTRIES 507

typedef struct _BASE_BLOCK
{
    ULONG Signature;
    ULONG Sequence1;
    ULONG Sequence2;
    ULONG TimeLow;
    ULONG TimeHigh;
    ULONG Major;
    ULONG Minor;
    ULONG Type;
    ULONG Format;
    ULONG Root;
    ULONG Length;
    ULONG Cluster;
    ULONG Reserved[115];
    ULONG Checksum;
} BASE_BLOCK;

typedef struct _BIN
{
    ULONG Signature;
    ULONG Offset;
    ULONG Size;
    ULONG Reserved[2];
    ULONG TimeLow;
    ULONG TimeHigh;
    ULONG Spare;
} BIN;

typedef struct _NODE
{
    USHORT Signature;
    USHORT Flags;
    ULONG TimeLow;
    ULONG TimeHigh;
    ULONG Access;
    ULONG Parent;
    ULONG KeyCount;
    ULONG VolatileKeyCount;
    ULONG KeyList;
    ULONG VolatileKeyList;
    ULONG ValueCount;
    ULONG ValueList;
    ULONG Security;
    ULONG Class;
    ULONG MaxNameSize;
    ULONG MaxClassSize;
    ULONG MaxValueNameSize;
    ULONG MaxValueSize;
    ULONG WorkVar;
    USHORT NameSize;
    USHORT ClassSize;
} NODE;

typedef struct _VALUE_CELL
{
    USHORT Signature;
    USHORT NameSize;
    ULONG Size;
    ULONG Data;
    ULONG Type;
    USHORT Flags;
    USHORT Spare;
} VALUE_CELL;

typedef struct _SECURITY_CELL
{
    USHORT Signature;
    USHORT Reserved;
    ULONG Next;
    ULONG Previous;
    ULONG References;
    ULONG Size;
} SECURITY_CELL;

typedef struct _LIST_CELL
{
    USHORT Signature;
    USHORT Count;
    ULONG Item[ANYSIZE_ARRAY];
} LIST_CELL;

C_ASSERT(sizeof(BASE_BLOCK) == 512);
C_ASSERT(sizeof(BIN) == 32);
C_ASSERT(sizeof(NODE) == 76);
C_ASSERT(sizeof(VALUE_CELL) == 20);
C_ASSERT(sizeof(SECURITY_CELL) == 20);

typedef struct _LOADER
{
    HIVE *Hive;
    const BYTE *Cells;
    ULONG Length;
    ULONG Minor;
    PBYTE Seen;
} LOADER;

typedef struct _BUILDER
{
    PBYTE Cells;
    ULONG Space;
    ULONG Length;
    ULONG Used;
    ULONG FirstSecurity;
    ULONG LastSecurity;
    FILETIME Now;
} BUILDER;

static ULONG
Checksum(
    const void *Block)
{
    const ULONG *Data = Block;
    ULONG Sum = 0, i;

    for (i = 0; i < FIELD_OFFSET(BASE_BLOCK, Checksum) / sizeof(ULONG); i++)
        Sum ^= Data[i];

    return Sum == 0 ? 1 : Sum == 0xFFFFFFFF ? 0xFFFFFFFE : Sum;
}

static const void *
GetCell(
    const LOADER *Loader,
    ULONG Index,
    ULONG Needed,
    ULONG *Size)
{
    LONG Length;

    if (Index >= Loader->Length || (Index & 7))
        return NULL;

    Length = *(const LONG *)(Loader->Cells + Index);
    if (Length >= 0 || Length == (LONG)0x80000000)
        return NULL;

    Length = -Length;
    if ((ULONG)Length > Loader->Length - Index || (ULONG)Length < sizeof(LONG) + Needed)
        return NULL;

    if (Size)
        *Size = Length - sizeof(LONG);

    return Loader->Cells + Index + sizeof(LONG);
}

static BOOL
SeeCell(
    LOADER *Loader,
    ULONG Index)
{
    BYTE Bit = 1 << (Index >> 3 & 7);

    if (Loader->Seen[Index >> 6] & Bit)
        return FALSE;

    Loader->Seen[Index >> 6] |= Bit;
    return TRUE;
}

static PWSTR
LoadName(
    const void *Source,
    ULONG Size,
    BOOL Narrow,
    ULONG *Length)
{
    ULONG i;
    PWSTR Name;

    *Length = Narrow ? Size : Size / sizeof(WCHAR);
    Name = Alloc((*Length + 1) * sizeof(WCHAR));
    if (!Name)
        return NULL;

    if (!Narrow)
        memcpy(Name, Source, *Length * sizeof(WCHAR));

    for (i = 0; Narrow && i < Size; i++)
        Name[i] = ((const BYTE *)Source)[i];

    return Name;
}

static DWORD
LoadBigData(
    LOADER *Loader,
    ULONG Index,
    PBYTE Data,
    ULONG Size)
{
    const LIST_CELL *Header = GetCell(Loader, Index, 2 * sizeof(ULONG), NULL);
    const ULONG *List;
    ULONG i;

    if (!Header || Header->Signature != SIGNATURE_BIG_DATA)
        return ERROR_BADDB;

    List = GetCell(Loader, Header->Item[0], Header->Count * sizeof(ULONG), NULL);
    if (!List)
        return ERROR_BADDB;

    for (i = 0; Size; i++)
    {
        ULONG Part = min(Size, BIG_DATA_PART);
        const void *Source = i < Header->Count ? GetCell(Loader, List[i], Part, NULL) : NULL;

        if (!Source)
            return ERROR_BADDB;

        memcpy(Data, Source, Part);
        Data += Part;
        Size -= Part;
    }

    return ERROR_SUCCESS;
}

static DWORD
LoadValue(
    LOADER *Loader,
    KEY *Key,
    ULONG Index)
{
    ULONG CellSize, Size, Length;
    const VALUE_CELL *Cell = GetCell(Loader, Index, sizeof(*Cell), &CellSize);
    const void *Source;
    PBYTE Buffer = NULL;
    PWSTR Name;
    DWORD Error;

    if (!Cell || Cell->Signature != SIGNATURE_VALUE || Cell->NameSize > CellSize - sizeof(*Cell))
        return ERROR_BADDB;

    Size = Cell->Size;
    if (Size & VALUE_INLINE)
    {
        Size &= ~VALUE_INLINE;
        if (Size > sizeof(ULONG))
            return ERROR_BADDB;
        Source = &Cell->Data;
    }
    else if (!Size)
    {
        Source = NULL;
    }
    else if (Size > BIG_DATA_PART && Loader->Minor >= 4)
    {
        if (Size > Loader->Length)
            return ERROR_BADDB;

        Buffer = Alloc(Size);
        if (!Buffer)
            return ERROR_NOT_ENOUGH_MEMORY;

        Error = LoadBigData(Loader, Cell->Data, Buffer, Size);
        if (Error)
        {
            Free(Buffer);
            return Error;
        }
        Source = Buffer;
    }
    else
    {
        Source = GetCell(Loader, Cell->Data, Size, NULL);
        if (!Source)
            return ERROR_BADDB;
    }

    Name = LoadName(Cell + 1, Cell->NameSize, Cell->Flags & VALUE_NARROW_NAME, &Length);
    Error = Name ? AddValue(Key, Name, Length, Cell->Type, Source, Size) : ERROR_NOT_ENOUGH_MEMORY;
    Free(Name);
    Free(Buffer);
    return Error;
}

static DWORD LoadKey(LOADER *Loader, ULONG Index, KEY *Parent, ULONG Depth, KEY **Result);

static DWORD
LoadKeyList(
    LOADER *Loader,
    ULONG Index,
    KEY *Parent,
    ULONG Depth,
    BOOL Nested)
{
    const LIST_CELL *List = GetCell(Loader, Index, FIELD_OFFSET(LIST_CELL, Item), NULL);
    ULONG i, Step;
    DWORD Error = ERROR_SUCCESS;
    KEY *Key;

    if (!List)
        return ERROR_BADDB;

    switch (List->Signature)
    {
        case SIGNATURE_INDEX_ROOT:
            if (Nested)
                return ERROR_BADDB;
        /* fallthrough */
        case SIGNATURE_INDEX_LEAF:
            Step = 1;
            break;
        case SIGNATURE_FAST_LEAF:
        case SIGNATURE_HASH_LEAF:
            Step = 2;
            break;
        default:
            return ERROR_BADDB;
    }

    if (!GetCell(Loader, Index, FIELD_OFFSET(LIST_CELL, Item) + List->Count * Step * sizeof(ULONG), NULL))
        return ERROR_BADDB;

    for (i = 0; i < List->Count && !Error; i++)
    {
        if (List->Signature == SIGNATURE_INDEX_ROOT)
            Error = LoadKeyList(Loader, List->Item[i], Parent, Depth, TRUE);
        else
            Error = LoadKey(Loader, List->Item[i * Step], Parent, Depth + 1, &Key);
    }

    return Error;
}

static DWORD
LoadSecurity(
    LOADER *Loader,
    KEY *Key,
    ULONG Index)
{
    ULONG Size;
    const SECURITY_CELL *Cell;
    SECURITY *Security;

    if (Index == NIL)
        return ERROR_SUCCESS;

    Cell = GetCell(Loader, Index, sizeof(*Cell), &Size);
    if (!Cell || Cell->Signature != SIGNATURE_SECURITY || Cell->Size > Size - sizeof(*Cell) ||
        !RtlValidRelativeSecurityDescriptor((PSECURITY_DESCRIPTOR)(Cell + 1), Cell->Size, 0))
    {
        return ERROR_BADDB;
    }

    Security = AddSecurity(Loader->Hive, Cell + 1, Cell->Size);
    if (!Security)
        return ERROR_NOT_ENOUGH_MEMORY;

    SetSecurity(Key, Security);
    return ERROR_SUCCESS;
}

static DWORD
LoadKey(
    LOADER *Loader,
    ULONG Index,
    KEY *Parent,
    ULONG Depth,
    KEY **Result)
{
    ULONG CellSize, Length, i;
    const NODE *Node = GetCell(Loader, Index, sizeof(*Node), &CellSize);
    const ULONG *List;
    const void *Class;
    PWSTR Name;
    KEY *Key;
    DWORD Error;

    /* A key that is reached twice would make the tree endless */
    if (!Node || Node->Signature != SIGNATURE_NODE || Node->NameSize > CellSize - sizeof(*Node) ||
        Depth > MAX_DEPTH || !SeeCell(Loader, Index))
    {
        return ERROR_BADDB;
    }

    Name = LoadName(Node + 1, Node->NameSize, Node->Flags & NODE_NARROW_NAME, &Length);
    Key = Name ? NewKey(Loader->Hive, Name, Length) : NULL;
    Free(Name);
    if (!Key)
        return ERROR_NOT_ENOUGH_MEMORY;

    Key->Flags = Node->Flags & NODE_KEEP_FLAGS;
    Key->UserFlags = Node->MaxNameSize >> 16 & 15;
    Key->VirtualFlags = Node->MaxNameSize >> 20 & 15;
    Key->Written.dwLowDateTime = Node->TimeLow;
    Key->Written.dwHighDateTime = Node->TimeHigh;

    if (Parent)
    {
        Error = LinkKey(Parent, Key);
        if (Error)
        {
            FreeKey(Key);
            return Error == ERROR_ALREADY_EXISTS ? ERROR_BADDB : Error;
        }
    }
    else
    {
        Loader->Hive->Root = Key;
    }
    *Result = Key;

    /* From here on the tree owns the key */
    if (Node->ClassSize && Node->Class != NIL)
    {
        Class = GetCell(Loader, Node->Class, Node->ClassSize, NULL);
        if (!Class)
            return ERROR_BADDB;

        Key->Class = LoadName(Class, Node->ClassSize, FALSE, &Key->ClassLength);
        if (!Key->Class)
            return ERROR_NOT_ENOUGH_MEMORY;
    }

    Error = LoadSecurity(Loader, Key, Node->Security);
    if (Error)
        return Error;

    if (Node->ValueCount)
    {
        if (Node->ValueCount > Loader->Length / sizeof(ULONG))
            return ERROR_BADDB;

        List = GetCell(Loader, Node->ValueList, Node->ValueCount * sizeof(ULONG), NULL);
        if (!List)
            return ERROR_BADDB;

        for (i = 0; i < Node->ValueCount; i++)
        {
            if (List[i] >= Loader->Length || !SeeCell(Loader, List[i]))
                return ERROR_BADDB;

            Error = LoadValue(Loader, Key, List[i]);
            if (Error)
                return Error;
        }
    }

    if (Node->KeyCount)
    {
        Error = LoadKeyList(Loader, Node->KeyList, Key, Depth, FALSE);
        if (Error)
            return Error;
    }

    return Key->KeyCount == Node->KeyCount ? ERROR_SUCCESS : ERROR_BADDB;
}

DWORD
LoadHive(
    HIVE *Hive,
    const BYTE *File,
    SIZE_T Size)
{
    const BASE_BLOCK *Base = (const BASE_BLOCK *)File;
    LOADER Loader = { Hive };
    ULONG Offset;
    KEY *Root;
    DWORD Error;

    if (Size < BLOCK || Base->Signature != SIGNATURE_BASE || Base->Major != 1 || Base->Minor < 3 || Base->Minor > 6 ||
        Base->Type != 0 || Base->Format != 1)
    {
        return ERROR_NOT_REGISTRY_FILE;
    }

    /* TODO: a hive that was not closed needs the changes from its log files */
    if (Base->Checksum != Checksum(Base) || Base->Sequence1 != Base->Sequence2 ||
        !Base->Length || Base->Length % BLOCK || Base->Length > Size - BLOCK || Base->Length > 0x7FFFF000)
    {
        return ERROR_BADDB;
    }

    Loader.Cells = File + BLOCK;
    Loader.Length = Base->Length;
    Loader.Minor = Base->Minor;

    for (Offset = 0; Offset < Loader.Length;)
    {
        const BIN *Bin = (const BIN *)(Loader.Cells + Offset);

        if (Bin->Signature != SIGNATURE_BIN || Bin->Offset != Offset || !Bin->Size || Bin->Size % BLOCK ||
            Bin->Size > Loader.Length - Offset)
        {
            return ERROR_BADDB;
        }

        Offset += Bin->Size;
    }

    Loader.Seen = Alloc(Loader.Length / 64 + 1);
    if (!Loader.Seen)
        return ERROR_NOT_ENOUGH_MEMORY;

    Error = LoadKey(&Loader, Base->Root, NULL, 0, &Root);
    Free(Loader.Seen);
    return Error;
}

static PVOID
Cell(
    const BUILDER *Builder,
    ULONG Index)
{
    return Builder->Cells + Index + sizeof(LONG);
}

static VOID
CloseBin(
    BUILDER *Builder)
{
    if (Builder->Used < Builder->Length)
        *(LONG *)(Builder->Cells + Builder->Used) = Builder->Length - Builder->Used;
}

static ULONG
NewCell(
    BUILDER *Builder,
    ULONG Size)
{
    ULONG Index, Total = (Size + sizeof(LONG) + 7) & ~7;

    if (Total > Builder->Length - Builder->Used)
    {
        ULONG BinSize = (sizeof(BIN) + Total + BLOCK - 1) & ~(BLOCK - 1);
        BIN *Bin;

        if (BinSize > 0x7FFFF000 - Builder->Length)
            return NIL;

        CloseBin(Builder);
        if (BinSize > Builder->Space - Builder->Length)
        {
            ULONG Space = max(Builder->Space * 2, Builder->Length + BinSize);
            PBYTE Bigger = Alloc(Space);

            if (!Bigger)
                return NIL;

            if (Builder->Length)
                memcpy(Bigger, Builder->Cells, Builder->Length);

            Free(Builder->Cells);
            Builder->Cells = Bigger;
            Builder->Space = Space;
        }

        Bin = (BIN *)(Builder->Cells + Builder->Length);
        Bin->Signature = SIGNATURE_BIN;
        Bin->Offset = Builder->Length;
        Bin->Size = BinSize;
        Bin->TimeLow = Builder->Now.dwLowDateTime;
        Bin->TimeHigh = Builder->Now.dwHighDateTime;
        Builder->Used = Builder->Length + sizeof(BIN);
        Builder->Length += BinSize;
    }

    Index = Builder->Used;
    *(LONG *)(Builder->Cells + Index) = -(LONG)Total;
    Builder->Used += Total;
    return Index;
}

static ULONG
CopyCell(
    BUILDER *Builder,
    const void *Data,
    ULONG Size)
{
    ULONG Index = NewCell(Builder, Size);

    if (Index != NIL)
        memcpy(Cell(Builder, Index), Data, Size);

    return Index;
}

static BOOL
IsNarrow(
    PCWSTR Name,
    ULONG Length)
{
    while (Length--)
    {
        if (*Name++ > 0xFF)
            return FALSE;
    }

    return TRUE;
}

static VOID
StoreName(
    PVOID Target,
    PCWSTR Name,
    ULONG Length,
    BOOL Narrow)
{
    ULONG i;

    if (!Narrow)
        memcpy(Target, Name, Length * sizeof(WCHAR));

    for (i = 0; Narrow && i < Length; i++)
        ((PBYTE)Target)[i] = (BYTE)Name[i];
}

static ULONG
StoreBigData(
    BUILDER *Builder,
    const BYTE *Data,
    ULONG Size)
{
    ULONG Count = (Size + BIG_DATA_PART - 1) / BIG_DATA_PART, i, Header, List, Part;
    LIST_CELL *Target;

    if (Count > 0xFFFF)
        return NIL;

    Header = NewCell(Builder, 2 * sizeof(ULONG));
    List = Header == NIL ? NIL : NewCell(Builder, Count * sizeof(ULONG));
    if (List == NIL)
        return NIL;

    Target = Cell(Builder, Header);
    Target->Signature = SIGNATURE_BIG_DATA;
    Target->Count = (USHORT)Count;
    Target->Item[0] = List;

    for (i = 0; i < Count; i++)
    {
        Part = CopyCell(Builder, Data + i * BIG_DATA_PART, min(Size - i * BIG_DATA_PART, BIG_DATA_PART));
        if (Part == NIL)
            return NIL;

        ((ULONG *)Cell(Builder, List))[i] = Part;
    }

    return Header;
}

static ULONG
StoreValue(
    BUILDER *Builder,
    const VALUE *Value)
{
    BOOL Narrow = IsNarrow(Value->Name, Value->NameLength);
    ULONG NameSize = Value->NameLength * (Narrow ? 1 : sizeof(WCHAR)), Data = NIL, Index;
    VALUE_CELL *Target;

    if (Value->Size > sizeof(ULONG))
    {
        Data = Value->Size > BIG_DATA_PART ? StoreBigData(Builder, Value->Data, Value->Size)
                                           : CopyCell(Builder, Value->Data, Value->Size);
        if (Data == NIL)
            return NIL;
    }

    Index = NewCell(Builder, sizeof(*Target) + NameSize);
    if (Index == NIL)
        return NIL;

    Target = Cell(Builder, Index);
    Target->Signature = SIGNATURE_VALUE;
    Target->NameSize = (USHORT)NameSize;
    Target->Size = Value->Size;
    Target->Data = Data;
    Target->Type = Value->Type;
    Target->Flags = Narrow && NameSize ? VALUE_NARROW_NAME : 0;
    StoreName(Target + 1, Value->Name, Value->NameLength, Narrow);

    if (Value->Size <= sizeof(ULONG))
    {
        Target->Size |= VALUE_INLINE;
        Target->Data = 0;
        memcpy(&Target->Data, Value->Data, Value->Size);
    }

    return Index;
}

static ULONG
StoreSecurity(
    BUILDER *Builder,
    SECURITY *Security)
{
    SECURITY_CELL *Target;

    if (!Security)
        return NIL;

    if (!Security->Uses)
    {
        ULONG Index = NewCell(Builder, sizeof(*Target) + Security->Size);

        if (Index == NIL)
            return NIL;

        if (Builder->FirstSecurity == NIL)
            Builder->FirstSecurity = Builder->LastSecurity = Index;

        Target = Cell(Builder, Index);
        Target->Signature = SIGNATURE_SECURITY;
        Target->Next = Builder->FirstSecurity;
        Target->Previous = Builder->LastSecurity;
        Target->Size = Security->Size;
        memcpy(Target + 1, Security->Descriptor, Security->Size);
        ((SECURITY_CELL *)Cell(Builder, Builder->LastSecurity))->Next = Index;
        ((SECURITY_CELL *)Cell(Builder, Builder->FirstSecurity))->Previous = Index;
        Builder->LastSecurity = Index;
        Security->Cell = Index;
    }

    Target = Cell(Builder, Security->Cell);
    Target->References = ++Security->Uses;
    return Security->Cell;
}

static ULONG
HashName(
    PCWSTR Name,
    ULONG Length)
{
    ULONG Hash = 0;

    while (Length--)
        Hash = Hash * 37 + RtlUpcaseUnicodeChar(*Name++);

    return Hash;
}

static ULONG
StoreLeaf(
    BUILDER *Builder,
    const KEY *Key,
    const ULONG *Cells,
    ULONG First,
    ULONG Count)
{
    ULONG Index = NewCell(Builder, FIELD_OFFSET(LIST_CELL, Item) + Count * 2 * sizeof(ULONG)), i;
    LIST_CELL *List;

    if (Index == NIL)
        return NIL;

    List = Cell(Builder, Index);
    List->Signature = SIGNATURE_HASH_LEAF;
    List->Count = (USHORT)Count;
    for (i = 0; i < Count; i++)
    {
        const KEY *Child = Key->Keys[First + i];

        List->Item[2 * i] = Cells[First + i];
        List->Item[2 * i + 1] = HashName(Child->Name, Child->NameLength);
    }

    return Index;
}

static ULONG
StoreKeyList(
    BUILDER *Builder,
    const KEY *Key,
    const ULONG *Cells)
{
    ULONG Leaves = (Key->KeyCount + LEAF_ENTRIES - 1) / LEAF_ENTRIES, Index, Leaf, i;
    LIST_CELL *List;

    if (Leaves == 1)
        return StoreLeaf(Builder, Key, Cells, 0, Key->KeyCount);

    if (Leaves > 0xFFFF)
        return NIL;

    Index = NewCell(Builder, FIELD_OFFSET(LIST_CELL, Item) + Leaves * sizeof(ULONG));
    if (Index == NIL)
        return NIL;

    List = Cell(Builder, Index);
    List->Signature = SIGNATURE_INDEX_ROOT;
    List->Count = (USHORT)Leaves;

    for (i = 0; i < Leaves; i++)
    {
        Leaf = StoreLeaf(Builder, Key, Cells, i * LEAF_ENTRIES, min(LEAF_ENTRIES, Key->KeyCount - i * LEAF_ENTRIES));
        if (Leaf == NIL)
            return NIL;

        ((LIST_CELL *)Cell(Builder, Index))->Item[i] = Leaf;
    }

    return Index;
}

static ULONG
StoreKey(
    BUILDER *Builder,
    KEY *Key,
    ULONG Parent)
{
    BOOL Narrow = IsNarrow(Key->Name, Key->NameLength);
    ULONG NameSize = Key->NameLength * (Narrow ? 1 : sizeof(WCHAR)), Index, List, Item, i;
    ULONG MaxName = 0, MaxClass = 0, MaxValueName = 0, MaxValue = 0;
    ULONG *Cells;
    NODE *Node;

    Index = NewCell(Builder, sizeof(*Node) + NameSize);
    if (Index == NIL)
        return NIL;

    Node = Cell(Builder, Index);
    Node->Signature = SIGNATURE_NODE;
    Node->Flags = Key->Flags | (Narrow ? NODE_NARROW_NAME : 0) | (Parent == NIL ? NODE_ROOT | NODE_NO_DELETE : 0);
    Node->TimeLow = Key->Written.dwLowDateTime;
    Node->TimeHigh = Key->Written.dwHighDateTime;
    Node->Parent = Parent;
    Node->KeyCount = Key->KeyCount;
    Node->KeyList = NIL;
    Node->VolatileKeyList = NIL;
    Node->ValueCount = Key->ValueCount;
    Node->ValueList = NIL;
    Node->Class = NIL;
    Node->NameSize = (USHORT)NameSize;
    Node->ClassSize = (USHORT)(Key->ClassLength * sizeof(WCHAR));
    StoreName(Node + 1, Key->Name, Key->NameLength, Narrow);

    if (Key->ClassLength)
    {
        Item = CopyCell(Builder, Key->Class, Key->ClassLength * sizeof(WCHAR));
        if (Item == NIL)
            return NIL;

        ((NODE *)Cell(Builder, Index))->Class = Item;
    }

    Item = StoreSecurity(Builder, Key->Security);
    if (Item == NIL && Key->Security)
        return NIL;

    ((NODE *)Cell(Builder, Index))->Security = Item;

    if (Key->ValueCount)
    {
        List = NewCell(Builder, Key->ValueCount * sizeof(ULONG));
        if (List == NIL)
            return NIL;

        ((NODE *)Cell(Builder, Index))->ValueList = List;
        for (i = 0; i < Key->ValueCount; i++)
        {
            Item = StoreValue(Builder, &Key->Values[i]);
            if (Item == NIL)
                return NIL;

            ((ULONG *)Cell(Builder, List))[i] = Item;
            MaxValueName = max(MaxValueName, Key->Values[i].NameLength * sizeof(WCHAR));
            MaxValue = max(MaxValue, Key->Values[i].Size);
        }
    }

    if (Key->KeyCount)
    {
        Cells = Alloc(Key->KeyCount * sizeof(ULONG));
        if (!Cells)
            return NIL;

        for (i = 0; i < Key->KeyCount; i++)
        {
            Cells[i] = StoreKey(Builder, Key->Keys[i], Index);
            if (Cells[i] == NIL)
                break;

            MaxName = max(MaxName, Key->Keys[i]->NameLength * sizeof(WCHAR));
            MaxClass = max(MaxClass, Key->Keys[i]->ClassLength * sizeof(WCHAR));
        }

        List = i == Key->KeyCount ? StoreKeyList(Builder, Key, Cells) : NIL;
        Free(Cells);
        if (List == NIL)
            return NIL;

        ((NODE *)Cell(Builder, Index))->KeyList = List;
    }

    Node = Cell(Builder, Index);
    Node->MaxNameSize = MaxName | Key->UserFlags << 16 | Key->VirtualFlags << 20;
    Node->MaxClassSize = MaxClass;
    Node->MaxValueNameSize = MaxValueName;
    Node->MaxValueSize = MaxValue;
    return Index;
}

DWORD
BuildHive(
    KEY *Root,
    PBYTE *File,
    SIZE_T *Size)
{
    BUILDER Builder = { NULL };
    BASE_BLOCK *Base;
    SECURITY *Security;
    ULONG Index;

    Builder.FirstSecurity = Builder.LastSecurity = NIL;
    GetSystemTimeAsFileTime(&Builder.Now);
    for (Security = Root->Hive->Security; Security; Security = Security->Next)
        Security->Uses = 0;

    Index = StoreKey(&Builder, Root, NIL);
    if (Index == NIL)
    {
        Free(Builder.Cells);
        return ERROR_NOT_ENOUGH_MEMORY;
    }

    CloseBin(&Builder);
    *Size = (SIZE_T)BLOCK + Builder.Length;
    *File = Alloc(*Size);
    if (!*File)
    {
        Free(Builder.Cells);
        return ERROR_NOT_ENOUGH_MEMORY;
    }

    memcpy(*File + BLOCK, Builder.Cells, Builder.Length);
    Free(Builder.Cells);

    Base = (BASE_BLOCK *)*File;
    Base->Signature = SIGNATURE_BASE;
    Base->Sequence1 = 1;
    Base->Sequence2 = 1;
    Base->TimeLow = Builder.Now.dwLowDateTime;
    Base->TimeHigh = Builder.Now.dwHighDateTime;
    Base->Major = 1;
    Base->Minor = 5;
    Base->Format = 1;
    Base->Root = Index;
    Base->Length = Builder.Length;
    Base->Cluster = 1;
    Base->Checksum = Checksum(Base);
    return ERROR_SUCCESS;
}
