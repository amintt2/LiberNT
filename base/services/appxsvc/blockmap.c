/*
 * PROJECT:     LiberNT AppX Deployment Service
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Reads a package block map
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "appxsvc.h"
#include <xmllite.h>

#define BLOCK_MAP_NAMESPACE L"http://schemas.microsoft.com/appx/2010/blockmap"
#define SHA256_METHOD L"http://www.w3.org/2001/04/xmlenc#sha256"
/* 32 bytes in Base64 */
#define HASH_TEXT_LENGTH 44

/* The element that is expected at each depth */
static const PCWSTR ElementNames[] = { L"BlockMap", L"File", L"Block" };

static
BOOL
ParseHash(
    _In_ PCWSTR Text,
    _Out_writes_(APPX_HASH_SIZE) PBYTE Hash)
{
    static const WCHAR Digits[] = L"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    ULONG Index, Bits = 0, Value = 0, Count = 0;
    PCWSTR Digit;

    if (wcslen(Text) != HASH_TEXT_LENGTH || Text[HASH_TEXT_LENGTH - 1] != L'=')
        return FALSE;
    for (Index = 0; Index < HASH_TEXT_LENGTH - 1; Index++)
    {
        Digit = wcschr(Digits, Text[Index]);
        if (!Digit)
            return FALSE;
        Value = (Value << 6) | (ULONG)(Digit - Digits);
        Bits += 6;
        if (Bits >= 8)
        {
            Bits -= 8;
            Hash[Count++] = (BYTE)(Value >> Bits);
            Value &= (1 << Bits) - 1;
        }
    }
    assert(Count == APPX_HASH_SIZE);
    return Value == 0;
}

static
BOOL
ParseSize(
    _In_ PCWSTR Text,
    _Out_ PULONGLONG Size)
{
    ULONG Digit;

    *Size = 0;
    if (!*Text)
        return FALSE;
    for (; *Text; Text++)
    {
        Digit = *Text - L'0';
        if (Digit > 9 || *Size > (MAXLONGLONG - Digit) / 10)
            return FALSE;
        *Size = *Size * 10 + Digit;
    }
    return TRUE;
}

static
HRESULT
ReadAttribute(
    _In_ IXmlReader *Xml,
    _In_ PCWSTR Name,
    _Out_writes_(Size) PWSTR Value,
    _In_ SIZE_T Size)
{
    PCWSTR Text;
    HRESULT hr;

    hr = IXmlReader_MoveToAttributeByName(Xml, Name, NULL);
    if (hr == S_OK)
        hr = IXmlReader_GetValue(Xml, &Text, NULL);
    else if (hr == S_FALSE)
        hr = APPX_E_INVALID_BLOCKMAP;
    if (SUCCEEDED(hr))
        hr = StringCchCopyW(Value, Size, Text);
    IXmlReader_MoveToElement(Xml);
    return hr;
}

static
HRESULT
ReadElement(
    _In_ IXmlReader *Xml,
    _In_ ULONG Depth,
    _In_ const APPX_BLOCK_MAP_SINK *Sink)
{
    WCHAR Text[APPX_PATH_SIZE], Number[24];
    BYTE Hash[APPX_HASH_SIZE];
    ULONGLONG Size;
    HRESULT hr;

    if (Depth == 0)
    {
        hr = ReadAttribute(Xml, L"HashMethod", Text, ARRAYSIZE(Text));
        return SUCCEEDED(hr) && wcscmp(Text, SHA256_METHOD) ? HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED) : hr;
    }
    if (Depth == 1)
    {
        hr = ReadAttribute(Xml, L"Name", Text, ARRAYSIZE(Text));
        if (SUCCEEDED(hr))
            hr = ReadAttribute(Xml, L"Size", Number, ARRAYSIZE(Number));
        if (FAILED(hr))
            return hr;
        if (!Text[0] || !ParseSize(Number, &Size))
            return APPX_E_INVALID_BLOCKMAP;
        return Sink->BeginFile(Sink->Context, Text, Size);
    }
    hr = ReadAttribute(Xml, L"Hash", Text, ARRAYSIZE(Text));
    if (FAILED(hr))
        return hr;
    return ParseHash(Text, Hash) ? Sink->Block(Sink->Context, Hash) : APPX_E_INVALID_BLOCKMAP;
}

/* Elements of other namespaces, which newer versions of the format add, are left out with all they hold */
HRESULT
AppxParseBlockMap(
    _In_ IStream *Stream,
    _In_ const APPX_BLOCK_MAP_SINK *Sink)
{
    ULONG Depth = 0, Foreign = 0;
    PCWSTR Name, Namespace;
    BOOL Empty, Found = FALSE;
    XmlNodeType Type;
    IXmlReader *Xml;
    HRESULT hr;

    hr = CreateXmlReader(&IID_IXmlReader, (PVOID *)&Xml, NULL);
    if (FAILED(hr))
        return hr;
    hr = IXmlReader_SetProperty(Xml, XmlReaderProperty_DtdProcessing, DtdProcessing_Prohibit);
    if (SUCCEEDED(hr))
        hr = IXmlReader_SetInput(Xml, (IUnknown *)Stream);
    while (SUCCEEDED(hr) && (hr = IXmlReader_Read(Xml, &Type)) == S_OK)
    {
        if (Type == XmlNodeType_Element)
        {
            Empty = IXmlReader_IsEmptyElement(Xml);
            hr = IXmlReader_GetNamespaceUri(Xml, &Namespace, NULL);
            if (FAILED(hr))
                break;
            if (Foreign || (Depth && wcscmp(Namespace, BLOCK_MAP_NAMESPACE)))
            {
                if (!Empty)
                    Foreign++;
                continue;
            }
            hr = IXmlReader_GetLocalName(Xml, &Name, NULL);
            if (FAILED(hr))
                break;
            if (wcscmp(Namespace, BLOCK_MAP_NAMESPACE) || Depth == ARRAYSIZE(ElementNames) ||
                wcscmp(Name, ElementNames[Depth]))
            {
                hr = APPX_E_INVALID_BLOCKMAP;
                break;
            }
            Found = TRUE;
            hr = ReadElement(Xml, Depth, Sink);
            if (!Empty)
                Depth++;
            else if (SUCCEEDED(hr) && Depth == 1)
                hr = Sink->EndFile(Sink->Context);
        }
        else if (Type == XmlNodeType_EndElement)
        {
            if (Foreign)
            {
                Foreign--;
                continue;
            }
            assert(Depth > 0);
            Depth--;
            if (Depth == 1)
                hr = Sink->EndFile(Sink->Context);
        }
    }
    IXmlReader_Release(Xml);
    if (FAILED(hr))
        return hr;
    return Found && !Depth && !Foreign ? S_OK : APPX_E_INVALID_BLOCKMAP;
}
