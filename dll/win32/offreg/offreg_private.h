/*
 * PROJECT:     LiberNT Offline Registry Library
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Hive in memory
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#define WIN32_NO_STATUS
#include <windef.h>
#include <winbase.h>
#include <winerror.h>
#include <winnls.h>
#include <winreg.h>
#define NTOS_MODE_USER
#include <ndk/rtlfuncs.h>

WINADVAPI
BOOL
WINAPI
CreatePrivateObjectSecurityEx(
    PSECURITY_DESCRIPTOR ParentDescriptor,
    PSECURITY_DESCRIPTOR CreatorDescriptor,
    PSECURITY_DESCRIPTOR *NewDescriptor,
    GUID *ObjectType,
    BOOL IsContainerObject,
    ULONG AutoInheritFlags,
    HANDLE Token,
    PGENERIC_MAPPING GenericMapping);

#define KEY_TAG 0x59454B4F
#define MAX_KEY_NAME 255
#define MAX_VALUE_NAME 16383
#define MAX_DEPTH 512

#define NODE_ROOT 0x0004
#define NODE_NO_DELETE 0x0008
#define NODE_LINK 0x0010
#define NODE_NARROW_NAME 0x0020
#define NODE_KEEP_FLAGS (NODE_LINK)

typedef struct _SECURITY
{
    struct _SECURITY *Next;
    ULONG References;
    ULONG Size;
    ULONG Cell;
    ULONG Uses;
    BYTE Descriptor[ANYSIZE_ARRAY];
} SECURITY;

typedef struct _VALUE
{
    PWSTR Name;
    PBYTE Data;
    ULONG NameLength;
    ULONG Size;
    ULONG Type;
} VALUE;

typedef struct _KEY
{
    ULONG Tag;
    ULONG Handles;
    struct _HIVE *Hive;
    struct _KEY *Parent;
    struct _KEY **Keys;
    ULONG KeyCount;
    ULONG KeySpace;
    VALUE *Values;
    ULONG ValueCount;
    ULONG ValueSpace;
    PWSTR Name;
    ULONG NameLength;
    PWSTR Class;
    ULONG ClassLength;
    SECURITY *Security;
    FILETIME Written;
    USHORT Flags;
    BYTE UserFlags;
    BYTE VirtualFlags;
    BOOLEAN Deleted;
} KEY;

typedef struct _HIVE
{
    SRWLOCK Lock;
    KEY *Root;
    KEY *Orphans;
    SECURITY *Security;
} HIVE;

PVOID Alloc(SIZE_T Size);
VOID Free(PVOID Block);
LONG CompareNames(PCWSTR First, ULONG FirstLength, PCWSTR Second, ULONG SecondLength);
PWSTR CopyName(PCWSTR Name, ULONG Length);

KEY *NewKey(HIVE *Hive, PCWSTR Name, ULONG Length);
VOID FreeKey(KEY *Key);
BOOL FindKey(const KEY *Parent, PCWSTR Name, ULONG Length, ULONG *Index);
DWORD LinkKey(KEY *Parent, KEY *Key);
VOID UnlinkKey(KEY *Key);
BOOL FindValue(const KEY *Key, PCWSTR Name, ULONG Length, ULONG *Index);
DWORD AddValue(KEY *Key, PCWSTR Name, ULONG Length, ULONG Type, const void *Data, ULONG Size);
SECURITY *AddSecurity(HIVE *Hive, const void *Descriptor, ULONG Size);
VOID SetSecurity(KEY *Key, SECURITY *Security);
HIVE *NewHive(VOID);
VOID FreeHive(HIVE *Hive);

DWORD LoadHive(HIVE *Hive, const BYTE *File, SIZE_T Size);
DWORD BuildHive(KEY *Root, PBYTE *File, SIZE_T *Size);
