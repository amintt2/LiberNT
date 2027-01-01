/*
 * PROJECT:     LiberNT Offline Registry Library
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tree of keys and values
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "offreg_private.h"

PVOID
Alloc(
    SIZE_T Size)
{
    return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, Size);
}

VOID
Free(
    PVOID Block)
{
    if (Block)
        HeapFree(GetProcessHeap(), 0, Block);
}

LONG
CompareNames(
    PCWSTR First,
    ULONG FirstLength,
    PCWSTR Second,
    ULONG SecondLength)
{
    ULONG i;

    for (i = 0; i < FirstLength && i < SecondLength; i++)
    {
        WCHAR Left = First[i], Right = Second[i];

        if (Left == Right)
            continue;

        Left = RtlUpcaseUnicodeChar(Left);
        Right = RtlUpcaseUnicodeChar(Right);
        if (Left != Right)
            return (LONG)Left - (LONG)Right;
    }

    return (LONG)FirstLength - (LONG)SecondLength;
}

PWSTR
CopyName(
    PCWSTR Name,
    ULONG Length)
{
    PWSTR Copy = Alloc((Length + 1) * sizeof(WCHAR));

    if (Copy)
        memcpy(Copy, Name, Length * sizeof(WCHAR));

    return Copy;
}

KEY *
NewKey(
    HIVE *Hive,
    PCWSTR Name,
    ULONG Length)
{
    KEY *Key = Alloc(sizeof(*Key));

    if (!Key)
        return NULL;

    Key->Name = CopyName(Name, Length);
    if (!Key->Name)
    {
        Free(Key);
        return NULL;
    }

    Key->Tag = KEY_TAG;
    Key->NameLength = Length;
    Key->Hive = Hive;
    GetSystemTimeAsFileTime(&Key->Written);
    return Key;
}

VOID
FreeKey(
    KEY *Key)
{
    ULONG i;

    for (i = 0; i < Key->KeyCount; i++)
        FreeKey(Key->Keys[i]);

    for (i = 0; i < Key->ValueCount; i++)
    {
        Free(Key->Values[i].Name);
        Free(Key->Values[i].Data);
    }

    SetSecurity(Key, NULL);
    Free(Key->Keys);
    Free(Key->Values);
    Free(Key->Name);
    Free(Key->Class);
    Key->Tag = 0;
    Free(Key);
}

/* Subkeys stay sorted, because the file format needs them in this order */
BOOL
FindKey(
    const KEY *Parent,
    PCWSTR Name,
    ULONG Length,
    ULONG *Index)
{
    ULONG Low = 0, High = Parent->KeyCount;

    while (Low < High)
    {
        ULONG Middle = Low + (High - Low) / 2;
        LONG Order = CompareNames(Name, Length, Parent->Keys[Middle]->Name, Parent->Keys[Middle]->NameLength);

        if (!Order)
        {
            *Index = Middle;
            return TRUE;
        }

        if (Order < 0)
            High = Middle;
        else
            Low = Middle + 1;
    }

    *Index = Low;
    return FALSE;
}

static DWORD
Grow(
    PVOID *Array,
    ULONG Count,
    ULONG *Space,
    SIZE_T Size)
{
    ULONG Wanted;
    PVOID Bigger;

    if (Count < *Space)
        return ERROR_SUCCESS;

    Wanted = *Space ? *Space * 2 : 8;
    Bigger = Alloc(Wanted * Size);
    if (!Bigger)
        return ERROR_NOT_ENOUGH_MEMORY;

    if (Count)
        memcpy(Bigger, *Array, Count * Size);

    Free(*Array);
    *Array = Bigger;
    *Space = Wanted;
    return ERROR_SUCCESS;
}

DWORD
LinkKey(
    KEY *Parent,
    KEY *Key)
{
    ULONG Index;
    DWORD Error;

    if (FindKey(Parent, Key->Name, Key->NameLength, &Index))
        return ERROR_ALREADY_EXISTS;

    Error = Grow((PVOID *)&Parent->Keys, Parent->KeyCount, &Parent->KeySpace, sizeof(*Parent->Keys));
    if (Error)
        return Error;

    memmove(&Parent->Keys[Index + 1], &Parent->Keys[Index], (Parent->KeyCount - Index) * sizeof(*Parent->Keys));
    Parent->Keys[Index] = Key;
    Parent->KeyCount++;
    Key->Parent = Parent;
    return ERROR_SUCCESS;
}

VOID
UnlinkKey(
    KEY *Key)
{
    KEY *Parent = Key->Parent;
    ULONG Index;

    if (!FindKey(Parent, Key->Name, Key->NameLength, &Index))
        return;

    Parent->KeyCount--;
    memmove(&Parent->Keys[Index], &Parent->Keys[Index + 1], (Parent->KeyCount - Index) * sizeof(*Parent->Keys));
    Key->Parent = NULL;
}

BOOL
FindValue(
    const KEY *Key,
    PCWSTR Name,
    ULONG Length,
    ULONG *Index)
{
    for (*Index = 0; *Index < Key->ValueCount; ++*Index)
    {
        const VALUE *Value = &Key->Values[*Index];

        if (Value->NameLength == Length && !CompareNames(Value->Name, Length, Name, Length))
            return TRUE;
    }

    return FALSE;
}

DWORD
AddValue(
    KEY *Key,
    PCWSTR Name,
    ULONG Length,
    ULONG Type,
    const void *Data,
    ULONG Size)
{
    PWSTR NameCopy = CopyName(Name, Length);
    PBYTE DataCopy = Alloc(Size ? Size : 1);
    VALUE *Value;
    DWORD Error = Grow((PVOID *)&Key->Values, Key->ValueCount, &Key->ValueSpace, sizeof(*Key->Values));

    if (Error || !NameCopy || !DataCopy)
    {
        Free(NameCopy);
        Free(DataCopy);
        return ERROR_NOT_ENOUGH_MEMORY;
    }

    if (Size)
        memcpy(DataCopy, Data, Size);

    Value = &Key->Values[Key->ValueCount++];
    Value->Name = NameCopy;
    Value->NameLength = Length;
    Value->Data = DataCopy;
    Value->Size = Size;
    Value->Type = Type;
    return ERROR_SUCCESS;
}

/* Keys with the same descriptor share one copy, in memory as in the file */
SECURITY *
AddSecurity(
    HIVE *Hive,
    const void *Descriptor,
    ULONG Size)
{
    SECURITY *Security;

    for (Security = Hive->Security; Security; Security = Security->Next)
    {
        if (Security->Size == Size && !memcmp(Security->Descriptor, Descriptor, Size))
            return Security;
    }

    Security = Alloc(FIELD_OFFSET(SECURITY, Descriptor) + Size);
    if (!Security)
        return NULL;

    memcpy(Security->Descriptor, Descriptor, Size);
    Security->Size = Size;
    Security->Next = Hive->Security;
    Hive->Security = Security;
    return Security;
}

VOID
SetSecurity(
    KEY *Key,
    SECURITY *Security)
{
    SECURITY *Old = Key->Security, **Link;

    if (Security)
        Security->References++;

    Key->Security = Security;
    if (!Old || --Old->References)
        return;

    for (Link = &Key->Hive->Security; *Link; Link = &(*Link)->Next)
    {
        if (*Link == Old)
        {
            *Link = Old->Next;
            Free(Old);
            return;
        }
    }
}

HIVE *
NewHive(VOID)
{
    return Alloc(sizeof(HIVE));
}

VOID
FreeHive(
    HIVE *Hive)
{
    SECURITY *Security;

    if (Hive->Root)
        FreeKey(Hive->Root);

    while (Hive->Orphans)
    {
        KEY *Key = Hive->Orphans;

        Hive->Orphans = Key->Parent;
        FreeKey(Key);
    }

    while ((Security = Hive->Security) != NULL)
    {
        Hive->Security = Security->Next;
        Free(Security);
    }

    Free(Hive);
}
