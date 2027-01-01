/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     A marshalled IUri gives its pointer only to the process that wrote it
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#define COBJMACROS
#include <apitest.h>
#include <urlmon.h>

#define SECRET_OFFSET (2 * sizeof(DWORD))

static const WCHAR Url[] = L"http://example.com/path?query";

static VOID
Rewind(IStream *Stream)
{
    LARGE_INTEGER Zero = { { 0 } };

    IStream_Seek(Stream, Zero, STREAM_SEEK_SET, NULL);
}

static ULONG
GetReferences(IUri *Uri)
{
    IUri_AddRef(Uri);
    return IUri_Release(Uri);
}

static VOID
CheckUrl(IUri *Uri)
{
    BSTR Raw = NULL;
    HRESULT Result = IUri_GetRawUri(Uri, &Raw);

    ok(Result == S_OK && Raw && !lstrcmpW(Raw, Url), "0x%lx, %ls\n", Result, Raw ? Raw : L"(null)");
    SysFreeString(Raw);
}

/* A new object, as CoUnmarshalInterface makes it for the class in a reference */
static IMarshal *
CreateTarget(IMarshal *Source, IUri *Uri)
{
    IMarshal *Target = NULL;
    CLSID Class;
    HRESULT Result;

    Result = IMarshal_GetUnmarshalClass(Source, &IID_IUri, Uri, MSHCTX_INPROC, NULL, MSHLFLAGS_NORMAL, &Class);
    ok(Result == S_OK, "GetUnmarshalClass: 0x%lx\n", Result);
    if (SUCCEEDED(Result))
    {
        Result = CoCreateInstance(&Class, NULL, CLSCTX_INPROC_SERVER, &IID_IMarshal, (void **)&Target);
        ok(Result == S_OK, "CoCreateInstance: 0x%lx\n", Result);
    }
    return Target;
}

static VOID
TestStream(IUri *Uri, IMarshal *Source, BOOL Forged, BOOL Release)
{
    static const BYTE Secrets[][sizeof(GUID)] = { { 0 }, { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 } };
    LARGE_INTEGER Offset = { { SECRET_OFFSET } };
    ULONG References = GetReferences(Uri), Index;
    IMarshal *Target;
    IStream *Stream;
    IUri *Copy;
    HRESULT Result;

    Result = CreateStreamOnHGlobal(NULL, TRUE, &Stream);
    ok(Result == S_OK, "CreateStreamOnHGlobal: 0x%lx\n", Result);
    if (FAILED(Result))
        return;
    Result = IMarshal_MarshalInterface(Source, Stream, &IID_IUri, Uri, MSHCTX_INPROC, NULL, MSHLFLAGS_NORMAL);
    ok(Result == S_OK, "MarshalInterface: 0x%lx\n", Result);
    ok(GetReferences(Uri) == References + 1, "the stream has no reference\n");

    for (Index = 0; Index < (Forged ? ARRAYSIZE(Secrets) : 1); Index++)
    {
        if (Forged)
        {
            IStream_Seek(Stream, Offset, STREAM_SEEK_SET, NULL);
            IStream_Write(Stream, Secrets[Index], sizeof(Secrets[Index]), NULL);
        }
        Rewind(Stream);
        Target = CreateTarget(Source, Uri);
        if (!Target)
            continue;
        Copy = NULL;
        if (Release)
            Result = IMarshal_ReleaseMarshalData(Target, Stream);
        else
            Result = IMarshal_UnmarshalInterface(Target, Stream, &IID_IUri, (void **)&Copy);
        if (Forged)
        {
            ok(Result == (Release ? S_OK : E_UNEXPECTED) && !Copy, "forged %lu, release %d: 0x%lx, %p\n", Index, Release, Result, Copy);
            ok(GetReferences(Uri) == References + 1, "forged %lu, release %d: the pointer was used\n", Index, Release);
        }
        else
        {
            ok(Result == S_OK && (Release || Copy), "release %d: 0x%lx, %p\n", Release, Result, Copy);
            ok(GetReferences(Uri) == References, "release %d: wrong number of references\n", Release);
            if (Copy)
                CheckUrl(Copy);
        }
        if (Copy)
            IUri_Release(Copy);
        IMarshal_Release(Target);
    }
    /* Nobody has taken the reference of a forged stream */
    while (GetReferences(Uri) > References)
        IUri_Release(Uri);
    IStream_Release(Stream);
}

static VOID
TestComStream(IUri *Uri)
{
    IStream *Stream = NULL;
    IUri *Copy = NULL;
    HRESULT Result;

    Result = CoMarshalInterThreadInterfaceInStream(&IID_IUri, (IUnknown *)Uri, &Stream);
    ok(Result == S_OK, "CoMarshalInterThreadInterfaceInStream: 0x%lx\n", Result);
    if (FAILED(Result))
        return;
    Result = CoGetInterfaceAndReleaseStream(Stream, &IID_IUri, (void **)&Copy);
    ok(Result == S_OK && Copy, "CoGetInterfaceAndReleaseStream: 0x%lx, %p\n", Result, Copy);
    if (Copy)
    {
        CheckUrl(Copy);
        IUri_Release(Copy);
    }
}

START_TEST(UriMarshal)
{
    IMarshal *Source = NULL;
    IUri *Uri = NULL;
    HRESULT Result;

    CoInitialize(NULL);
    Result = CreateUri(Url, 0, 0, &Uri);
    ok(Result == S_OK, "CreateUri: 0x%lx\n", Result);
    if (Uri)
    {
        Result = IUri_QueryInterface(Uri, &IID_IMarshal, (void **)&Source);
        ok(Result == S_OK, "IMarshal: 0x%lx\n", Result);
        if (Source)
        {
            TestStream(Uri, Source, FALSE, FALSE);
            TestStream(Uri, Source, FALSE, TRUE);
            TestStream(Uri, Source, TRUE, FALSE);
            TestStream(Uri, Source, TRUE, TRUE);
            IMarshal_Release(Source);
        }
        TestComStream(Uri);
        IUri_Release(Uri);
    }
    CoUninitialize();
}
