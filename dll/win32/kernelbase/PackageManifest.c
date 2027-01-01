/*
 * PROJECT:     LiberNT KernelBase
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Reads the properties, applications, dependencies and classes from the manifest of a package
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define COBJMACROS
#include <windows.h>
#include <objbase.h>
#include <initguid.h>
#include <xmllite.h>
#include <appmodel.h>
#include <appxindex.h>
#include <strsafe.h>
#include "PackageNames.h"
#include "PackageManifest.h"

#define MANIFEST_NAME L"\\AppxManifest.xml"
#define MANIFEST_MAX_SIZE (4 * 1024 * 1024)
/* Far more than a real package has; a damaged manifest cannot make a query run for long */
#define MANIFEST_MAX_ITEMS 1024

#define FOUNDATION_NAMESPACE L"http://schemas.microsoft.com/appx/manifest/foundation/windows10"
#define OPTIONAL_NAMESPACE L"http://schemas.microsoft.com/appx/manifest/uap/windows10/3"
#define HOST_NAMESPACE L"http://schemas.microsoft.com/appx/manifest/uap/windows10/10"

#define KNOWN_DEPTH 5
#define ELEMENT_NAME_SIZE 32

#define INVALID_MANIFEST HRESULT_FROM_WIN32(ERROR_INVALID_DATA)

typedef HRESULT (WINAPI *PFN_CREATE_XML_READER)(REFIID, PVOID *, IMalloc *);

typedef struct _MANIFEST_READER
{
    IXmlReader *Xml;
    PPACKAGE_MANIFEST Manifest;
    ULONG Depth;
    /* The elements open at the first levels, empty when they are not from the foundation namespace */
    WCHAR Path[KNOWN_DEPTH][ELEMENT_NAME_SIZE];
    WCHAR Text[MAX_PATH];
    /* The library of the classes in the InProcessServer element that is open */
    WCHAR Library[MAX_PATH];
} MANIFEST_READER, *PMANIFEST_READER;

/* The bytes of the manifest for the XML reader. It lives on the stack of ReadPackageManifest, longer than the reader */
typedef struct _MANIFEST_STREAM
{
    ISequentialStream ISequentialStream_iface;
    const BYTE *Data;
    ULONG Size;
    ULONG Position;
} MANIFEST_STREAM, *PMANIFEST_STREAM;

static
HRESULT
STDMETHODCALLTYPE
StreamQueryInterface(
    _In_ ISequentialStream *Interface,
    _In_ REFIID Iid,
    _Outptr_ PVOID *Object)
{
    if (!IsEqualIID(Iid, &IID_IUnknown) && !IsEqualIID(Iid, &IID_ISequentialStream))
    {
        *Object = NULL;
        return E_NOINTERFACE;
    }
    *Object = Interface;
    return S_OK;
}

static
ULONG
STDMETHODCALLTYPE
StreamAddRef(
    _In_ ISequentialStream *Interface)
{
    UNREFERENCED_PARAMETER(Interface);

    return 2;
}

static
ULONG
STDMETHODCALLTYPE
StreamRelease(
    _In_ ISequentialStream *Interface)
{
    UNREFERENCED_PARAMETER(Interface);

    return 1;
}

static
HRESULT
STDMETHODCALLTYPE
StreamRead(
    _In_ ISequentialStream *Interface,
    _Out_writes_bytes_(Size) PVOID Buffer,
    _In_ ULONG Size,
    _Out_opt_ ULONG *Read)
{
    PMANIFEST_STREAM Stream = CONTAINING_RECORD(Interface, MANIFEST_STREAM, ISequentialStream_iface);
    ULONG Part = min(Size, Stream->Size - Stream->Position);

    CopyMemory(Buffer, Stream->Data + Stream->Position, Part);
    Stream->Position += Part;
    if (Read)
        *Read = Part;
    return S_OK;
}

static
HRESULT
STDMETHODCALLTYPE
StreamWrite(
    _In_ ISequentialStream *Interface,
    _In_reads_bytes_(Size) const VOID *Buffer,
    _In_ ULONG Size,
    _Out_opt_ ULONG *Written)
{
    UNREFERENCED_PARAMETER(Interface);
    UNREFERENCED_PARAMETER(Buffer);
    UNREFERENCED_PARAMETER(Size);

    if (Written)
        *Written = 0;
    return STG_E_ACCESSDENIED;
}

static ISequentialStreamVtbl StreamVtbl =
{
    StreamQueryInterface,
    StreamAddRef,
    StreamRelease,
    StreamRead,
    StreamWrite
};

/* Makes room for one more item; the capacity is the next power of two, so it needs no variable */
static
HRESULT
GrowArray(
    _Inout_ PVOID *Items,
    _In_ ULONG Count,
    _In_ SIZE_T ItemSize)
{
    PVOID Memory;

    if (Count >= MANIFEST_MAX_ITEMS)
        return INVALID_MANIFEST;
    if (Count & (Count - 1))
        return S_OK;
    if (*Items)
        Memory = HeapReAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, *Items, Count * 2 * ItemSize);
    else
        Memory = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, ItemSize);
    if (!Memory)
        return E_OUTOFMEMORY;
    *Items = Memory;
    return S_OK;
}

/* Gives the decoded value, which is valid until the reader moves. S_FALSE: the element has no such attribute */
static
HRESULT
GetAttribute(
    _In_ IXmlReader *Xml,
    _In_ PCWSTR Name,
    _Outptr_result_maybenull_ PCWSTR *Value)
{
    HRESULT hr;

    *Value = NULL;
    hr = IXmlReader_MoveToAttributeByName(Xml, Name, NULL);
    return hr == S_OK ? IXmlReader_GetValue(Xml, Value, NULL) : hr;
}

static
HRESULT
CopyAttribute(
    _In_ IXmlReader *Xml,
    _In_ PCWSTR Name,
    _Out_writes_(Size) PWSTR Value,
    _In_ SIZE_T Size)
{
    PCWSTR Text;
    HRESULT hr = GetAttribute(Xml, Name, &Text);

    if (hr == S_OK)
        hr = StringCchCopyW(Value, Size, Text);
    return hr == S_OK || hr == E_OUTOFMEMORY ? hr : INVALID_MANIFEST;
}

static
BOOL
ParseVersion(
    _In_ PCWSTR Text,
    _Out_ PULONGLONG Version)
{
    ULONG Part, Digits, Value;

    *Version = 0;
    for (Part = 0; Part < 4; Part++)
    {
        Value = 0;
        for (Digits = 0; Text[Digits] >= L'0' && Text[Digits] <= L'9' && Digits < 5; Digits++)
            Value = Value * 10 + (Text[Digits] - L'0');
        if (!Digits || Value > 0xFFFF || Text[Digits] != (Part < 3 ? L'.' : UNICODE_NULL))
            return FALSE;
        *Version = (*Version << 16) | Value;
        Text += Digits + 1;
    }
    return TRUE;
}

static
HRESULT
ReadFamily(
    _In_ IXmlReader *Xml,
    _In_ PWSTR Name,
    _Out_writes_(APPX_FAMILY_NAME_SIZE) PWSTR Family)
{
    UINT32 Length = APPX_FAMILY_NAME_SIZE;
    PACKAGE_ID Id = { 0 };
    PCWSTR Publisher;
    HRESULT hr;

    Family[0] = UNICODE_NULL;
    hr = GetAttribute(Xml, L"Publisher", &Publisher);
    if (hr != S_OK)
        return hr;
    Id.name = Name;
    Id.publisher = (PWSTR)Publisher;
    if (PackageFamilyNameFromId(&Id, &Length, Family) != ERROR_SUCCESS ||
        !IsValidPackageFamilyName(Family, lstrlenW(Family)))
    {
        return INVALID_MANIFEST;
    }
    return S_OK;
}

static
HRESULT
ReadDependency(
    _Inout_ PMANIFEST_READER Reader,
    _In_ UINT32 Property)
{
    PPACKAGE_MANIFEST Manifest = Reader->Manifest;
    WCHAR Name[APPX_FAMILY_NAME_SIZE], Version[24];
    PMANIFEST_DEPENDENCY Dependency;
    HRESULT hr;

    hr = GrowArray((PVOID *)&Manifest->Dependencies, Manifest->DependencyCount, sizeof(*Dependency));
    if (FAILED(hr))
        return hr;
    Dependency = &Manifest->Dependencies[Manifest->DependencyCount];
    Dependency->Property = Property;
    hr = CopyAttribute(Reader->Xml, L"Name", Name, ARRAYSIZE(Name));
    if (SUCCEEDED(hr))
        hr = CopyAttribute(Reader->Xml, L"MinVersion", Version, ARRAYSIZE(Version));
    if (SUCCEEDED(hr) && !ParseVersion(Version, &Dependency->MinVersion))
        hr = INVALID_MANIFEST;
    if (SUCCEEDED(hr))
        hr = ReadFamily(Reader->Xml, Name, Dependency->Family);
    if (hr == S_FALSE)
        hr = INVALID_MANIFEST;
    if (SUCCEEDED(hr))
        Manifest->DependencyCount++;
    return hr;
}

static
HRESULT
ReadMainPackage(
    _Inout_ PMANIFEST_READER Reader)
{
    PPACKAGE_MANIFEST Manifest = Reader->Manifest;
    HRESULT hr;

    hr = CopyAttribute(Reader->Xml, L"Name", Manifest->MainName, ARRAYSIZE(Manifest->MainName));
    if (SUCCEEDED(hr))
        hr = ReadFamily(Reader->Xml, Manifest->MainName, Manifest->MainFamily);
    if (SUCCEEDED(hr))
        Manifest->Properties |= PACKAGE_PROPERTY_OPTIONAL;
    return hr;
}

static
HRESULT
ReadApplication(
    _Inout_ PMANIFEST_READER Reader)
{
    PPACKAGE_MANIFEST Manifest = Reader->Manifest;
    PWSTR Id;
    HRESULT hr;

    hr = GrowArray((PVOID *)&Manifest->Applications, Manifest->ApplicationCount, sizeof(Manifest->Applications[0]));
    if (FAILED(hr))
        return hr;
    Id = Manifest->Applications[Manifest->ApplicationCount];
    hr = CopyAttribute(Reader->Xml, L"Id", Id, APPLICATION_ID_SIZE);
    if (FAILED(hr))
        return hr;
    if (!IsValidPackageRelativeApplicationId(Id))
        return INVALID_MANIFEST;
    Manifest->ApplicationCount++;
    return S_OK;
}

static
PWSTR
DuplicateText(
    _In_ PCWSTR Text)
{
    SIZE_T Size = (wcslen(Text) + 1) * sizeof(WCHAR);
    PWSTR Copy = HeapAlloc(GetProcessHeap(), 0, Size);

    if (Copy)
        CopyMemory(Copy, Text, Size);
    return Copy;
}

static
HRESULT
ReadClass(
    _Inout_ PMANIFEST_READER Reader)
{
    PPACKAGE_MANIFEST Manifest = Reader->Manifest;
    PMANIFEST_CLASS Class;
    PCWSTR Name;
    HRESULT hr;

    hr = GrowArray((PVOID *)&Manifest->Classes, Manifest->ClassCount, sizeof(*Class));
    if (SUCCEEDED(hr))
        hr = GetAttribute(Reader->Xml, L"ActivatableClassId", &Name);
    if (FAILED(hr))
        return hr;
    /* The schema has the library before its classes */
    if (hr != S_OK || !*Name || !Reader->Library[0])
        return INVALID_MANIFEST;
    Class = &Manifest->Classes[Manifest->ClassCount++];
    Class->Name = DuplicateText(Name);
    Class->Library = DuplicateText(Reader->Library);
    return Class->Name && Class->Library ? S_OK : E_OUTOFMEMORY;
}

/* Takes the text of a Path element. A library is always inside the package */
static
HRESULT
ReadLibrary(
    _Inout_ PMANIFEST_READER Reader)
{
    PWSTR Text = Reader->Text + wcsspn(Reader->Text, L" \t\r\n");
    SIZE_T Length = wcslen(Text);

    /* A full buffer can be a path that was cut */
    if (Text + Length == Reader->Text + ARRAYSIZE(Reader->Text) - 1)
        return INVALID_MANIFEST;
    while (Length && wcschr(L" \t\r\n", Text[Length - 1]))
        Length--;
    Text[Length] = UNICODE_NULL;
    if (!Length || Text[0] == L'\\' || Text[0] == L'/' || wcschr(Text, L':') || wcsstr(Text, L".."))
        return INVALID_MANIFEST;
    return StringCchCopyW(Reader->Library, ARRAYSIZE(Reader->Library), Text);
}

/* Tells whether the reader is directly in the named child of Package */
static
BOOL
IsIn(
    _In_ const MANIFEST_READER *Reader,
    _In_ PCWSTR Section)
{
    return Reader->Depth == 2 && !wcscmp(Reader->Path[1], Section);
}

static
BOOL
IsInServer(
    _In_ const MANIFEST_READER *Reader)
{
    return Reader->Depth == 4 && !wcscmp(Reader->Path[1], L"Extensions") && !wcscmp(Reader->Path[2], L"Extension") &&
           !wcscmp(Reader->Path[3], L"InProcessServer");
}

static
HRESULT
ReadElement(
    _Inout_ PMANIFEST_READER Reader,
    _In_ PCWSTR Name,
    _In_ PCWSTR Namespace)
{
    BOOL Foundation = !wcscmp(Namespace, FOUNDATION_NAMESPACE);

    if (Reader->Depth < KNOWN_DEPTH)
    {
        /* A name that does not fit is none the parser knows, and stays different once cut */
        StringCchCopyW(Reader->Path[Reader->Depth], ELEMENT_NAME_SIZE, Foundation ? Name : L"");
    }
    Reader->Text[0] = UNICODE_NULL;

    if (Reader->Depth == 0)
        return Foundation && !wcscmp(Name, L"Package") ? S_OK : INVALID_MANIFEST;
    if (IsIn(Reader, L"Applications") && Foundation && !wcscmp(Name, L"Application"))
        return ReadApplication(Reader);
    if (IsIn(Reader, L"Dependencies"))
    {
        if (Foundation && !wcscmp(Name, L"PackageDependency"))
            return ReadDependency(Reader, 0);
        if (!wcscmp(Namespace, HOST_NAMESPACE) && !wcscmp(Name, L"HostRuntimeDependency"))
            return ReadDependency(Reader, PACKAGE_PROPERTY_HOSTRUNTIME);
        if (!wcscmp(Namespace, OPTIONAL_NAMESPACE) && !wcscmp(Name, L"MainPackageDependency"))
            return ReadMainPackage(Reader);
    }
    if (Reader->Depth == 3)
        Reader->Library[0] = UNICODE_NULL;
    if (IsInServer(Reader) && Foundation && !wcscmp(Name, L"ActivatableClass"))
        return ReadClass(Reader);
    return S_OK;
}

static
BOOL
ParseBoolean(
    _In_ PCWSTR Text,
    _Out_ PBOOL Value)
{
    static const PCWSTR Names[] = { L"false", L"true", L"0", L"1" };
    SIZE_T Length;
    ULONG Index;

    Text += wcsspn(Text, L" \t\r\n");
    Length = wcscspn(Text, L" \t\r\n");
    if (Text[Length + wcsspn(Text + Length, L" \t\r\n")])
        return FALSE;
    for (Index = 0; Index < ARRAYSIZE(Names); Index++)
    {
        if (Length == wcslen(Names[Index]) && !wcsncmp(Text, Names[Index], Length))
        {
            *Value = Index & 1;
            return TRUE;
        }
    }
    return FALSE;
}

/* The element that ends is at the depth that the reader has once it is closed */
static
HRESULT
ReadEndElement(
    _Inout_ PMANIFEST_READER Reader)
{
    UINT32 Property;
    BOOL Value;

    if (IsInServer(Reader) && !wcscmp(Reader->Path[4], L"Path"))
        return ReadLibrary(Reader);
    if (!IsIn(Reader, L"Properties"))
        return S_OK;
    if (!wcscmp(Reader->Path[2], L"Framework"))
        Property = PACKAGE_PROPERTY_FRAMEWORK;
    else if (!wcscmp(Reader->Path[2], L"ResourcePackage"))
        Property = PACKAGE_PROPERTY_RESOURCE;
    else
        return S_OK;
    if (!ParseBoolean(Reader->Text, &Value))
        return INVALID_MANIFEST;
    if (Value)
        Reader->Manifest->Properties |= Property;
    return S_OK;
}

static
HRESULT
ReadNodes(
    _Inout_ PMANIFEST_READER Reader)
{
    PCWSTR Name, Namespace, Text;
    BOOL Found = FALSE, Empty;
    XmlNodeType Type;
    HRESULT hr;

    while ((hr = IXmlReader_Read(Reader->Xml, &Type)) == S_OK)
    {
        if (Type == XmlNodeType_Element)
        {
            Found = TRUE;
            hr = IXmlReader_GetLocalName(Reader->Xml, &Name, NULL);
            if (SUCCEEDED(hr))
                hr = IXmlReader_GetNamespaceUri(Reader->Xml, &Namespace, NULL);
            if (FAILED(hr))
                return hr;
            Empty = IXmlReader_IsEmptyElement(Reader->Xml);
            hr = ReadElement(Reader, Name, Namespace);
            if (SUCCEEDED(hr))
                hr = IXmlReader_MoveToElement(Reader->Xml);
            if (SUCCEEDED(hr) && Empty)
                hr = ReadEndElement(Reader);
            if (!Empty)
                Reader->Depth++;
        }
        else if (Type == XmlNodeType_EndElement)
        {
            if (!Reader->Depth)
                return INVALID_MANIFEST;
            Reader->Depth--;
            hr = ReadEndElement(Reader);
        }
        else if ((Type == XmlNodeType_Text || Type == XmlNodeType_CDATA) && Reader->Depth <= KNOWN_DEPTH)
        {
            hr = IXmlReader_GetValue(Reader->Xml, &Text, NULL);
            /* A text that is cut fails where its value matters */
            if (SUCCEEDED(hr))
                StringCchCatW(Reader->Text, ARRAYSIZE(Reader->Text), Text);
        }
        if (FAILED(hr))
            return hr;
    }
    if (FAILED(hr))
        return hr;
    return Found && !Reader->Depth ? S_OK : INVALID_MANIFEST;
}

static
HRESULT
ParseManifest(
    _In_ PMANIFEST_STREAM Stream,
    _Inout_ PPACKAGE_MANIFEST Manifest)
{
    MANIFEST_READER Reader = { 0 };
    PFN_CREATE_XML_READER Create;
    HMODULE XmlLite;
    HRESULT hr;

    /* Few processes ask for a manifest, so kernelbase does not import the library */
    XmlLite = LoadLibraryExW(L"xmllite.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!XmlLite)
        return HRESULT_FROM_WIN32(GetLastError());
    Create = (PFN_CREATE_XML_READER)GetProcAddress(XmlLite, "CreateXmlReader");
    hr = Create ? Create(&IID_IXmlReader, (PVOID *)&Reader.Xml, NULL) : HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
    if (SUCCEEDED(hr))
    {
        Reader.Manifest = Manifest;
        hr = IXmlReader_SetProperty(Reader.Xml, XmlReaderProperty_DtdProcessing, DtdProcessing_Prohibit);
        if (SUCCEEDED(hr))
            hr = IXmlReader_SetInput(Reader.Xml, (IUnknown *)&Stream->ISequentialStream_iface);
        if (SUCCEEDED(hr))
            hr = ReadNodes(&Reader);
        IXmlReader_Release(Reader.Xml);
    }
    FreeLibrary(XmlLite);
    return hr;
}

/* The package folder is not trusted, so the size of the file has a limit */
static
LONG
ReadManifestFile(
    _In_ PCWSTR Folder,
    _Outptr_ PBYTE *Data,
    _Out_ PDWORD Size)
{
    SIZE_T PathLength = lstrlenW(Folder) + ARRAYSIZE(MANIFEST_NAME);
    LARGE_INTEGER FileSize;
    PBYTE Buffer = NULL;
    LONG Error = ERROR_SUCCESS;
    HANDLE File;
    PWSTR Path;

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
    else if (!FileSize.QuadPart || FileSize.QuadPart > MANIFEST_MAX_SIZE)
        Error = ERROR_INVALID_DATA;
    else if (!(Buffer = HeapAlloc(GetProcessHeap(), 0, FileSize.LowPart)))
        Error = ERROR_NOT_ENOUGH_MEMORY;
    else if (!ReadFile(File, Buffer, FileSize.LowPart, Size, NULL))
        Error = GetLastError();
    else if (*Size != FileSize.LowPart)
        Error = ERROR_INVALID_DATA;
    CloseHandle(File);

    if (Error != ERROR_SUCCESS)
    {
        if (Buffer)
            HeapFree(GetProcessHeap(), 0, Buffer);
        return Error;
    }
    *Data = Buffer;
    return ERROR_SUCCESS;
}

VOID
FreePackageManifest(
    _In_opt_ PPACKAGE_MANIFEST Manifest)
{
    ULONG Index;

    if (!Manifest)
        return;
    for (Index = 0; Index < Manifest->ClassCount; Index++)
    {
        AppxIndexFree(Manifest->Classes[Index].Name);
        AppxIndexFree(Manifest->Classes[Index].Library);
    }
    AppxIndexFree(Manifest->Classes);
    AppxIndexFree(Manifest->Applications);
    AppxIndexFree(Manifest->Dependencies);
    HeapFree(GetProcessHeap(), 0, Manifest);
}

LONG
ReadPackageManifest(
    _In_ PCWSTR Folder,
    _Outptr_ PPACKAGE_MANIFEST *Manifest)
{
    MANIFEST_STREAM Stream = { { &StreamVtbl } };
    PPACKAGE_MANIFEST Result;
    PBYTE Data;
    LONG Error;
    HRESULT hr;

    *Manifest = NULL;
    Error = ReadManifestFile(Folder, &Data, &Stream.Size);
    if (Error != ERROR_SUCCESS)
        return Error;
    Stream.Data = Data;
    Result = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*Result));
    hr = Result ? ParseManifest(&Stream, Result) : E_OUTOFMEMORY;
    HeapFree(GetProcessHeap(), 0, Data);
    if (FAILED(hr))
    {
        FreePackageManifest(Result);
        if (hr == E_OUTOFMEMORY)
            return ERROR_NOT_ENOUGH_MEMORY;
        /* The codes of the XML reader have no Win32 form */
        return HRESULT_FACILITY(hr) == FACILITY_WIN32 ? HRESULT_CODE(hr) : ERROR_INVALID_DATA;
    }
    *Manifest = Result;
    return ERROR_SUCCESS;
}

/* Only a framework package serves others, and a resource package holds nothing but the resources of its family */
BOOL
IsFrameworkManifest(
    _In_ const PACKAGE_MANIFEST *Manifest)
{
    return (Manifest->Properties & (PACKAGE_PROPERTY_FRAMEWORK | PACKAGE_PROPERTY_RESOURCE)) ==
           PACKAGE_PROPERTY_FRAMEWORK;
}

/*
 * Tells whether a dependency can resolve to the package, which its name does not say: the resource packages of a
 * family have the same family name. A host runtime need not be a framework. A package that cannot be read serves
 * nobody; only a lack of memory is an error, because the result would differ the next time.
 */
LONG
CheckDependencyTarget(
    _In_ PCWSTR FullName,
    _In_ BOOL HostRuntime,
    _Out_ PBOOL Suitable)
{
    PPACKAGE_MANIFEST Manifest;
    PWSTR Path;
    LONG Error;

    *Suitable = FALSE;
    Error = AppxIndexReadStagedPath(FullName, &Path);
    if (Error == ERROR_SUCCESS)
    {
        Error = ReadPackageManifest(Path, &Manifest);
        AppxIndexFree(Path);
    }
    if (Error != ERROR_SUCCESS)
        return Error == ERROR_NOT_ENOUGH_MEMORY ? Error : ERROR_SUCCESS;
    *Suitable = HostRuntime ? !(Manifest->Properties & PACKAGE_PROPERTY_RESOURCE) : IsFrameworkManifest(Manifest);
    FreePackageManifest(Manifest);
    return ERROR_SUCCESS;
}
