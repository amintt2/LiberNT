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

static HRESULT
SeekTo(IStream *Stream, ULONG Position)
{
    LARGE_INTEGER Offset;

    Offset.QuadPart = Position;
    return IStream_Seek(Stream, Offset, STREAM_SEEK_SET, NULL);
}

static VOID
WriteSecret(IStream *Stream, const BYTE *Secret)
{
    ULONG Done = 0;
    HRESULT Result;

    Result = SeekTo(Stream, SECRET_OFFSET);
    ok(Result == S_OK, "Seek: 0x%lx\n", Result);
    Result = IStream_Write(Stream, Secret, sizeof(GUID), &Done);
    ok(Result == S_OK && Done == sizeof(GUID), "Write: 0x%lx, %lu\n", Result, Done);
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

/* Secret replaces the one of this process, NULL leaves the stream as it is */
static VOID
TestStream(IUri *Uri, IMarshal *Source, const BYTE *Secret, BOOL Release)
{
    BYTE Original[sizeof(GUID)];
    ULONG References = GetReferences(Uri), Now, Done = 0;
    IMarshal *Target;
    IStream *Stream;
    IUri *Copy = NULL;
    HRESULT Result;

    Result = CreateStreamOnHGlobal(NULL, TRUE, &Stream);
    ok(Result == S_OK, "CreateStreamOnHGlobal: 0x%lx\n", Result);
    if (FAILED(Result))
        return;
    Result = IMarshal_MarshalInterface(Source, Stream, &IID_IUri, Uri, MSHCTX_INPROC, NULL, MSHLFLAGS_NORMAL);
    ok(Result == S_OK, "MarshalInterface: 0x%lx\n", Result);
    if (FAILED(Result))
    {
        IStream_Release(Stream);
        return;
    }
    ok(GetReferences(Uri) == References + 1, "the stream has no reference\n");

    Result = SeekTo(Stream, SECRET_OFFSET);
    ok(Result == S_OK, "Seek: 0x%lx\n", Result);
    Result = IStream_Read(Stream, Original, sizeof(Original), &Done);
    ok(Result == S_OK && Done == sizeof(Original), "Read: 0x%lx, %lu\n", Result, Done);
    if (Secret)
        WriteSecret(Stream, Secret);

    Target = CreateTarget(Source, Uri);
    if (Target)
    {
        Result = SeekTo(Stream, 0);
        ok(Result == S_OK, "Seek: 0x%lx\n", Result);
        if (Release)
            Result = IMarshal_ReleaseMarshalData(Target, Stream);
        else
            Result = IMarshal_UnmarshalInterface(Target, Stream, &IID_IUri, (void **)&Copy);
        if (Secret)
            ok(Result == (Release ? S_OK : E_UNEXPECTED) && !Copy, "forged %u, release %d: 0x%lx, %p\n", Secret[0], Release, Result, Copy);
        else
            ok(Result == S_OK && (Release || Copy), "release %d: 0x%lx, %p\n", Release, Result, Copy);
        if (Copy)
        {
            CheckUrl(Copy);
            IUri_Release(Copy);
        }
        IMarshal_Release(Target);
    }

    Now = GetReferences(Uri);
    ok(Now == References + (Secret ? 1 : 0), "forged %d, release %d: %lu references, %lu before\n", Secret != NULL, Release, Now, References);
    if (Now == References + 1)
    {
        /* The stream still has its reference: give it back once, with the true secret */
        WriteSecret(Stream, Original);
        Result = SeekTo(Stream, 0);
        ok(Result == S_OK, "Seek: 0x%lx\n", Result);
        Result = IMarshal_ReleaseMarshalData(Source, Stream);
        ok(Result == S_OK, "ReleaseMarshalData: 0x%lx\n", Result);
        ok(GetReferences(Uri) == References, "the reference is not given back\n");
    }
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
    static const BYTE Secrets[][sizeof(GUID)] = { { 0 }, { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 } };
    IMarshal *Source = NULL;
    IUri *Uri = NULL;
    HRESULT Result;
    ULONG Index;
    BOOL Release;

    CoInitialize(NULL);
    Result = CreateUri(Url, 0, 0, &Uri);
    ok(Result == S_OK, "CreateUri: 0x%lx\n", Result);
    if (Uri)
    {
        Result = IUri_QueryInterface(Uri, &IID_IMarshal, (void **)&Source);
        ok(Result == S_OK, "IMarshal: 0x%lx\n", Result);
        if (Source)
        {
            for (Release = FALSE; Release <= TRUE; Release++)
            {
                TestStream(Uri, Source, NULL, Release);
                for (Index = 0; Index < ARRAYSIZE(Secrets); Index++)
                    TestStream(Uri, Source, Secrets[Index], Release);
            }
            IMarshal_Release(Source);
        }
        TestComStream(Uri);
        IUri_Release(Uri);
    }
    CoUninitialize();
}
