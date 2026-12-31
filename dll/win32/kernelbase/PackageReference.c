/*
 * PROJECT:     LiberNT KernelBase
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     References to installed packages and the information behind them
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <windows.h>
#include <winternl.h>
#include <appmodel.h>
#include <appxindex.h>
#include <strsafe.h>
#include "PackageNames.h"

#define REFERENCE_MAGIC 0x52676B50
#define MANIFEST_NAME L"\\AppxManifest.xml"
#define MANIFEST_MAX_SIZE (4 * 1024 * 1024)
#define APPLICATION_ID_SIZE 65

typedef struct _PACKAGE_REFERENCE
{
    ULONG Magic;
    PWSTR Path;
    PWSTR Publisher;
    WCHAR FullName[APPX_FULL_NAME_SIZE];
    WCHAR FamilyName[APPX_FAMILY_NAME_SIZE];
} PACKAGE_REFERENCE, *PPACKAGE_REFERENCE;

typedef struct _APPLICATION_LIST
{
    ULONG Count;
    WCHAR Ids[ANYSIZE_ARRAY][APPLICATION_ID_SIZE];
} APPLICATION_LIST, *PAPPLICATION_LIST;

static
VOID
FreeReference(
    _In_ PPACKAGE_REFERENCE Reference)
{
    AppxIndexFree(Reference->Path);
    AppxIndexFree(Reference->Publisher);
    Reference->Magic = 0;
    HeapFree(GetProcessHeap(), 0, Reference);
}

static
PPACKAGE_REFERENCE
ReferenceFromHandle(
    _In_opt_ PACKAGE_INFO_REFERENCE Handle)
{
    PPACKAGE_REFERENCE Reference = (PPACKAGE_REFERENCE)Handle;

    return Reference && Reference->Magic == REFERENCE_MAGIC ? Reference : NULL;
}

static
LONG
OpenReference(
    _In_ PCWSTR Sid,
    _In_ PCWSTR FullName,
    _Out_ PACKAGE_INFO_REFERENCE *Handle)
{
    PPACKAGE_REFERENCE Reference;
    LONG Error;

    if (!AppxIndexHasUser(Sid, FullName))
        return ERROR_NOT_FOUND;

    Reference = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*Reference));
    if (!Reference)
        return ERROR_NOT_ENOUGH_MEMORY;
    if (FAILED(StringCchCopyW(Reference->FullName, ARRAYSIZE(Reference->FullName), FullName)) ||
        !AppxNameFamily(FullName, Reference->FamilyName))
    {
        FreeReference(Reference);
        return ERROR_INVALID_PARAMETER;
    }

    Error = AppxIndexReadStagedPath(FullName, &Reference->Path);
    if (Error == ERROR_SUCCESS)
    {
        Error = AppxIndexReadString(FullName, APPX_VALUE_PUBLISHER, &Reference->Publisher);
        /* Only the caller that asks for full information needs the publisher */
        if (Error == ERROR_FILE_NOT_FOUND)
            Error = ERROR_SUCCESS;
    }
    if (Error != ERROR_SUCCESS)
    {
        FreeReference(Reference);
        return Error;
    }
    Reference->Magic = REFERENCE_MAGIC;
    *Handle = (PACKAGE_INFO_REFERENCE)Reference;
    return ERROR_SUCCESS;
}

LONG
WINAPI
OpenPackageInfoByFullNameForUser(
    _In_opt_ PSID UserSid,
    _In_ PCWSTR PackageFullName,
    _Reserved_ const UINT32 Reserved,
    _Out_ PACKAGE_INFO_REFERENCE *PackageInfoReference)
{
    WCHAR Sid[APPX_INDEX_NAME_SIZE];
    UNICODE_STRING Text;
    NTSTATUS Status;
    LONG Error;

    UNREFERENCED_PARAMETER(Reserved);

    if (!PackageFullName || !PackageInfoReference || !IsValidPackageFullName(PackageFullName))
        return ERROR_INVALID_PARAMETER;

    if (!UserSid)
    {
        Error = AppxIndexCurrentUser(Sid);
        if (Error != ERROR_SUCCESS)
            return Error;
    }
    else
    {
        if (!IsValidSid(UserSid))
            return ERROR_INVALID_PARAMETER;
        Text.Buffer = Sid;
        Text.Length = 0;
        Text.MaximumLength = sizeof(Sid);
        Status = RtlConvertSidToUnicodeString(&Text, UserSid, FALSE);
        if (!NT_SUCCESS(Status))
            return RtlNtStatusToDosError(Status);
    }
    return OpenReference(Sid, PackageFullName, PackageInfoReference);
}

LONG
WINAPI
OpenPackageInfoByFullName(
    _In_ PCWSTR PackageFullName,
    _Reserved_ const UINT32 Reserved,
    _Out_ PACKAGE_INFO_REFERENCE *PackageInfoReference)
{
    return OpenPackageInfoByFullNameForUser(NULL, PackageFullName, Reserved, PackageInfoReference);
}

LONG
WINAPI
ClosePackageInfo(
    _In_ PACKAGE_INFO_REFERENCE PackageInfoReference)
{
    PPACKAGE_REFERENCE Reference = ReferenceFromHandle(PackageInfoReference);

    if (!Reference)
        return ERROR_INVALID_PARAMETER;
    FreeReference(Reference);
    return ERROR_SUCCESS;
}

static
PWSTR
AppendString(
    _Inout_ PBYTE *Position,
    _In_ PCWSTR Text)
{
    SIZE_T Size = (lstrlenW(Text) + 1) * sizeof(WCHAR);
    PWSTR Start = (PWSTR)*Position;

    CopyMemory(Start, Text, Size);
    *Position += Size;
    return Start;
}

LONG
WINAPI
GetPackageInfo2(
    _In_ PACKAGE_INFO_REFERENCE PackageInfoReference,
    _In_ const UINT32 Flags,
    _In_ PackagePathType PathType,
    _Inout_ UINT32 *BufferLength,
    _Out_writes_bytes_opt_(*BufferLength) BYTE *Buffer,
    _Out_opt_ UINT32 *Count)
{
    static const UINT32 Filters = PACKAGE_FILTER_HEAD | PACKAGE_FILTER_DIRECT | PACKAGE_FILTER_RESOURCE |
                                  PACKAGE_FILTER_BUNDLE | PACKAGE_FILTER_OPTIONAL | PACKAGE_FILTER_IS_IN_RELATED_SET |
                                  PACKAGE_FILTER_STATIC | PACKAGE_FILTER_DYNAMIC | PACKAGE_FILTER_HOSTRUNTIME;
    PPACKAGE_REFERENCE Reference = ReferenceFromHandle(PackageInfoReference);
    PACKAGE_INFO *Info = (PACKAGE_INFO *)Buffer;
    PCWSTR Publisher = NULL;
    UINT32 IdSize = 0, Required, Available;
    PBYTE Position;
    LONG Error;

    if (!Reference || !BufferLength || (!Buffer && *BufferLength))
        return ERROR_INVALID_PARAMETER;
    Error = CheckPackagePathType(PathType);
    if (Error != ERROR_SUCCESS)
        return Error;

    /* The index has no dependencies, so the package itself is the only member of its graph */
    if ((Flags & Filters) && !(Flags & PACKAGE_FILTER_HEAD))
    {
        *BufferLength = 0;
        if (Count)
            *Count = 0;
        return ERROR_SUCCESS;
    }

    Error = PackageIdFromFullName(Reference->FullName, 0, &IdSize, NULL);
    if (Error != ERROR_INSUFFICIENT_BUFFER)
        return Error == ERROR_SUCCESS ? ERROR_INVALID_DATA : Error;
    if (Flags & PACKAGE_INFORMATION_FULL)
        Publisher = Reference->Publisher;

    Required = FIELD_OFFSET(PACKAGE_INFO, packageId) + IdSize +
               (lstrlenW(Reference->Path) + 1 + lstrlenW(Reference->FullName) + 1 +
                lstrlenW(Reference->FamilyName) + 1 + (Publisher ? lstrlenW(Publisher) + 1 : 0)) * sizeof(WCHAR);
    Available = *BufferLength;
    *BufferLength = Required;
    if (Count)
        *Count = 1;
    if (Available < Required)
        return ERROR_INSUFFICIENT_BUFFER;

    /* The strings of the identifier follow the structure, which it ends */
    Error = PackageIdFromFullName(Reference->FullName, 0, &IdSize, (PBYTE)&Info->packageId);
    if (Error != ERROR_SUCCESS)
        return Error;
    Position = (PBYTE)&Info->packageId + IdSize;
    Info->reserved = 0;
    Info->flags = 0;
    Info->path = AppendString(&Position, Reference->Path);
    Info->packageFullName = AppendString(&Position, Reference->FullName);
    Info->packageFamilyName = AppendString(&Position, Reference->FamilyName);
    if (Publisher)
        Info->packageId.publisher = AppendString(&Position, Publisher);
    return ERROR_SUCCESS;
}

LONG
WINAPI
GetPackageInfo(
    _In_ PACKAGE_INFO_REFERENCE PackageInfoReference,
    _In_ const UINT32 Flags,
    _Inout_ UINT32 *BufferLength,
    _Out_writes_bytes_opt_(*BufferLength) BYTE *Buffer,
    _Out_opt_ UINT32 *Count)
{
    return GetPackageInfo2(PackageInfoReference, Flags, PackagePathType_Install, BufferLength, Buffer, Count);
}

/* Reads the manifest as UTF-16 text; the package folder is not trusted, so its size has a limit */
static
LONG
ReadManifest(
    _In_ PCWSTR Folder,
    _Outptr_ PWSTR *Text)
{
    SIZE_T PathLength = lstrlenW(Folder) + ARRAYSIZE(MANIFEST_NAME);
    LARGE_INTEGER FileSize;
    PBYTE Data = NULL;
    PWSTR Path, Wide = NULL;
    DWORD Read;
    HANDLE File;
    INT Length;
    LONG Error = ERROR_SUCCESS;

    *Text = NULL;
    Path = HeapAlloc(GetProcessHeap(), 0, PathLength * sizeof(WCHAR));
    if (!Path)
        return ERROR_NOT_ENOUGH_MEMORY;
    StringCchCopyW(Path, PathLength, Folder);
    StringCchCatW(Path, PathLength, MANIFEST_NAME);
    File = CreateFileW(Path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    HeapFree(GetProcessHeap(), 0, Path);
    if (File == INVALID_HANDLE_VALUE)
        return GetLastError();

    if (!GetFileSizeEx(File, &FileSize))
        Error = GetLastError();
    else if (FileSize.QuadPart < 4 || FileSize.QuadPart > MANIFEST_MAX_SIZE)
        Error = ERROR_INVALID_DATA;
    else if (!(Data = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, FileSize.LowPart + 2 * sizeof(WCHAR))))
        Error = ERROR_NOT_ENOUGH_MEMORY;
    else if (!ReadFile(File, Data, FileSize.LowPart, &Read, NULL))
        Error = GetLastError();
    else if (Read != FileSize.LowPart)
        Error = ERROR_INVALID_DATA;
    CloseHandle(File);

    if (Error == ERROR_SUCCESS && Data[0] == 0xFF && Data[1] == 0xFE)
    {
        *Text = (PWSTR)Data;
        return ERROR_SUCCESS;
    }
    if (Error == ERROR_SUCCESS)
    {
        Length = MultiByteToWideChar(CP_UTF8, 0, (PCSTR)Data, Read, NULL, 0);
        Wide = Length ? HeapAlloc(GetProcessHeap(), 0, (Length + 1) * sizeof(WCHAR)) : NULL;
        if (!Length)
        {
            Error = ERROR_INVALID_DATA;
        }
        else if (!Wide)
        {
            Error = ERROR_NOT_ENOUGH_MEMORY;
        }
        else
        {
            MultiByteToWideChar(CP_UTF8, 0, (PCSTR)Data, Read, Wide, Length);
            Wide[Length] = UNICODE_NULL;
            *Text = Wide;
        }
    }
    if (Data)
        HeapFree(GetProcessHeap(), 0, Data);
    return Error;
}

static
BOOL
IsXmlSpace(
    _In_ WCHAR Character)
{
    return Character == L' ' || Character == L'\t' || Character == L'\r' || Character == L'\n';
}

static
BOOL
TokenEquals(
    _In_reads_(Length) PCWSTR Token,
    _In_ SIZE_T Length,
    _In_ PCWSTR Expected)
{
    return Length == (SIZE_T)lstrlenW(Expected) && !wcsncmp(Token, Expected, Length);
}

/* Gives the end of a tag, which is a '>' outside quotes, or NULL */
static
PCWSTR
FindTagEnd(
    _In_ PCWSTR Position)
{
    WCHAR Quote = UNICODE_NULL;

    for (; *Position; Position++)
    {
        if (Quote)
        {
            if (*Position == Quote)
                Quote = UNICODE_NULL;
        }
        else if (*Position == L'"' || *Position == L'\'')
        {
            Quote = *Position;
        }
        else if (*Position == L'>')
        {
            return Position;
        }
    }
    return NULL;
}

static
BOOL
ReadIdAttribute(
    _In_ PCWSTR Position,
    _In_ PCWSTR End,
    _Out_writes_(APPLICATION_ID_SIZE) PWSTR Id)
{
    PCWSTR Name, Value;
    SIZE_T NameLength, Length;
    WCHAR Quote;

    while (Position < End)
    {
        while (Position < End && (IsXmlSpace(*Position) || *Position == L'/'))
            Position++;
        Name = Position;
        while (Position < End && *Position != L'=' && !IsXmlSpace(*Position))
            Position++;
        NameLength = Position - Name;
        while (Position < End && *Position != L'"' && *Position != L'\'')
            Position++;
        if (Position == End)
            return FALSE;
        Quote = *Position++;
        Value = Position;
        while (Position < End && *Position != Quote)
            Position++;
        if (Position == End)
            return FALSE;
        Length = Position++ - Value;
        if (TokenEquals(Name, NameLength, L"Id"))
        {
            if (Length >= APPLICATION_ID_SIZE)
                return FALSE;
            CopyMemory(Id, Value, Length * sizeof(WCHAR));
            Id[Length] = UNICODE_NULL;
            return IsValidPackageRelativeApplicationId(Id);
        }
    }
    return FALSE;
}

/* Collects the Id of each Application element directly below Applications; without a list it only counts */
static
LONG
ScanApplications(
    _In_ PCWSTR Text,
    _Inout_opt_ PAPPLICATION_LIST List,
    _Out_ PULONG Count)
{
    WCHAR Id[APPLICATION_ID_SIZE];
    ULONG Depth = 0, ListDepth = 0;
    PCWSTR Position = Text, End, Name;
    SIZE_T Length;
    BOOL Closing;

    *Count = 0;
    while ((Position = wcschr(Position, L'<')) != NULL)
    {
        Position++;
        if (!wcsncmp(Position, L"!--", 3))
            End = wcsstr(Position + 3, L"-->");
        else if (!wcsncmp(Position, L"![CDATA[", 8))
            End = wcsstr(Position + 8, L"]]>");
        else if (*Position == L'?')
            End = wcsstr(Position, L"?>");
        else if (*Position == L'!')
            return ERROR_INVALID_DATA;
        else
            End = FindTagEnd(Position);
        if (!End)
            return ERROR_INVALID_DATA;
        if (*Position == L'!' || *Position == L'?')
        {
            Position = End;
            continue;
        }

        Closing = *Position == L'/';
        if (Closing)
            Position++;
        for (Name = Position; Position < End && !IsXmlSpace(*Position) && *Position != L'/'; Position++)
        {
            if (*Position == L':')
                Name = Position + 1;
        }
        Length = Position - Name;

        if (Closing)
        {
            if (!Depth)
                return ERROR_INVALID_DATA;
            if (Depth == ListDepth)
                ListDepth = 0;
            Depth--;
        }
        else
        {
            if (ListDepth && Depth == ListDepth && TokenEquals(Name, Length, L"Application"))
            {
                if (!ReadIdAttribute(Position, End, Id))
                    return ERROR_INVALID_DATA;
                if (List)
                    CopyMemory(List->Ids[*Count], Id, sizeof(Id));
                (*Count)++;
            }
            if (End[-1] != L'/')
            {
                Depth++;
                if (Depth == 2 && TokenEquals(Name, Length, L"Applications"))
                    ListDepth = Depth;
            }
        }
        Position = End;
    }
    return Depth ? ERROR_INVALID_DATA : ERROR_SUCCESS;
}

LONG
WINAPI
GetPackageApplicationIds(
    _In_ PACKAGE_INFO_REFERENCE PackageInfoReference,
    _Inout_ UINT32 *BufferLength,
    _Out_writes_bytes_opt_(*BufferLength) BYTE *Buffer,
    _Out_opt_ UINT32 *Count)
{
    PPACKAGE_REFERENCE Reference = ReferenceFromHandle(PackageInfoReference);
    PAPPLICATION_LIST List;
    PWSTR Text, Position, *Pointers;
    UINT32 Required, Available, Length, FamilyLength;
    ULONG Total, Index;
    LONG Error;

    if (!Reference || !BufferLength || (!Buffer && *BufferLength))
        return ERROR_INVALID_PARAMETER;

    Error = ReadManifest(Reference->Path, &Text);
    if (Error != ERROR_SUCCESS)
        return Error;
    Error = ScanApplications(Text, NULL, &Total);
    if (Error != ERROR_SUCCESS)
    {
        HeapFree(GetProcessHeap(), 0, Text);
        return Error;
    }
    List = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY,
                     FIELD_OFFSET(APPLICATION_LIST, Ids) + (SIZE_T)max(Total, 1) * sizeof(List->Ids[0]));
    if (!List)
    {
        HeapFree(GetProcessHeap(), 0, Text);
        return ERROR_NOT_ENOUGH_MEMORY;
    }
    ScanApplications(Text, List, &List->Count);
    HeapFree(GetProcessHeap(), 0, Text);

    FamilyLength = lstrlenW(Reference->FamilyName);
    Required = List->Count * sizeof(PWSTR);
    for (Index = 0; Index < List->Count; Index++)
        Required += (FamilyLength + 1 + lstrlenW(List->Ids[Index]) + 1) * sizeof(WCHAR);

    Available = *BufferLength;
    *BufferLength = Required;
    if (Count)
        *Count = List->Count;
    if (Available < Required)
    {
        Error = ERROR_INSUFFICIENT_BUFFER;
    }
    else
    {
        Pointers = (PWSTR *)Buffer;
        Position = (PWSTR)(Buffer + List->Count * sizeof(PWSTR));
        for (Index = 0; Index < List->Count; Index++)
        {
            Length = lstrlenW(List->Ids[Index]) + 1;
            Pointers[Index] = Position;
            CopyMemory(Position, Reference->FamilyName, FamilyLength * sizeof(WCHAR));
            Position[FamilyLength] = L'!';
            CopyMemory(Position + FamilyLength + 1, List->Ids[Index], Length * sizeof(WCHAR));
            Position += FamilyLength + 1 + Length;
        }
    }
    HeapFree(GetProcessHeap(), 0, List);
    return Error;
}
