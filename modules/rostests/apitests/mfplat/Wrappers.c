/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Streams over byte streams, WIC bitmap buffers and extension activation
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define COBJMACROS
#include <apitest.h>
#include <initguid.h>
#include <cguid.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <d3d11.h>
#include <evr.h>
#include <mediaobj.h>
#include <roapi.h>
#include <wincodec.h>

DEFINE_GUID(WRAPPED_OBJECT, 0x2b182c4c, 0xd6ac, 0x49f4, 0x89, 0x15, 0xf7, 0x18, 0x87, 0xdb, 0x70, 0xcd);
DEFINE_GUID(IID_RANDOM_STREAM, 0x905a0fe1, 0xbc53, 0x11df, 0x8c, 0x49, 0x00, 0x1e, 0x4f, 0xc6, 0x86, 0xda);
DEFINE_GUID(IID_INPUT_STREAM, 0x905a0fe2, 0xbc53, 0x11df, 0x8c, 0x49, 0x00, 0x1e, 0x4f, 0xc6, 0x86, 0xda);

#define PROPERTY_SET L"Windows.Foundation.Collections.PropertySet"

static HRESULT (WINAPI *pCreateStream)(IMFByteStream *, IStream **);
static HRESULT (WINAPI *pCreateStreamEx)(IMFByteStream *, REFIID, void **);
static HRESULT (WINAPI *pCreateByteStreamEx)(IUnknown *, IMFByteStream **);
static HRESULT (WINAPI *pCreateWicBuffer)(REFIID, IUnknown *, IMFMediaBuffer **);
static HRESULT (WINAPI *pGetManageMode)(IUnknown *, MF_DXGI_DEVICE_MANAGER_MODE *);
static HRESULT (WINAPI *pCreateExtension)(const WCHAR *, IUnknown *, REFIID, void **);
static HRESULT (WINAPI *pIsProtectionSupported)(REFGUID, BOOL *);
static HRESULT (WINAPI *pCreateLegacyBuffer)(IMFSample *, IMFMediaBuffer *, DWORD, IMediaBuffer **);

static const char Text[] = "0123456789abcdef";

static IMFByteStream *
CreateBytes(void)
{
    IMFByteStream *Bytes = NULL;
    HRESULT hr = MFCreateTempFile(MF_ACCESSMODE_READWRITE, MF_OPENMODE_DELETE_IF_EXIST, MF_FILEFLAGS_NONE, &Bytes);

    ok(hr == S_OK, "MFCreateTempFile returned %#lx\n", hr);
    return SUCCEEDED(hr) ? Bytes : NULL;
}

static HRESULT
SeekStream(IStream *Stream, LONGLONG Move, DWORD Origin, ULONGLONG *Position)
{
    ULARGE_INTEGER New = { { 0 } };
    LARGE_INTEGER Distance;
    HRESULT hr;

    Distance.QuadPart = Move;
    hr = IStream_Seek(Stream, Distance, Origin, &New);
    *Position = New.QuadPart;
    return hr;
}

static void
Test_Stream(void)
{
    IMFByteStream *Bytes = CreateBytes();
    ULARGE_INTEGER Size, Read, Written;
    ULONGLONG Position;
    IStream *Stream, *Memory;
    char Buffer[32];
    STATSTG Stat;
    ULONG Done;
    QWORD Length;
    HRESULT hr;

    if (!Bytes)
        return;
    hr = pCreateStream(Bytes, &Stream);
    ok(hr == S_OK, "MFCreateStreamOnMFByteStream returned %#lx\n", hr);
    if (FAILED(hr))
    {
        IMFByteStream_Release(Bytes);
        return;
    }

    hr = IStream_Write(Stream, Text, 16, &Done);
    ok(hr == S_OK && Done == 16, "Write returned %#lx, %lu\n", hr, Done);
    hr = SeekStream(Stream, 0, STREAM_SEEK_CUR, &Position);
    ok(hr == S_OK && Position == 16, "the position is %I64u, %#lx\n", Position, hr);
    hr = SeekStream(Stream, -6, STREAM_SEEK_END, &Position);
    ok(hr == S_OK && Position == 10, "seeking from the end gave %I64u, %#lx\n", Position, hr);
    hr = SeekStream(Stream, -2, STREAM_SEEK_CUR, &Position);
    ok(hr == S_OK && Position == 8, "seeking back gave %I64u, %#lx\n", Position, hr);
    hr = SeekStream(Stream, -9, STREAM_SEEK_CUR, &Position);
    ok(FAILED(hr), "seeking before the start gave %#lx\n", hr);
    memset(Buffer, 0, sizeof(Buffer));
    hr = IStream_Read(Stream, Buffer, sizeof(Buffer), &Done);
    ok(hr == S_FALSE && Done == 8 && !strcmp(Buffer, "89abcdef"), "Read returned %#lx, %lu, %s\n", hr, Done, Buffer);
    Done = 0xdead;
    hr = IStream_Read(Stream, Buffer, sizeof(Buffer), &Done);
    ok(hr == S_FALSE && Done == 0, "Read at the end returned %#lx, %lu\n", hr, Done);
    SeekStream(Stream, 8, STREAM_SEEK_SET, &Position);
    hr = IStream_Read(Stream, Buffer, 8, &Done);
    ok(hr == S_OK && Done == 8, "a full Read returned %#lx, %lu\n", hr, Done);

    hr = IStream_Stat(Stream, &Stat, STATFLAG_NONAME);
    ok(hr == S_OK, "Stat returned %#lx\n", hr);
    ok(Stat.type == STGTY_STREAM && Stat.cbSize.QuadPart == 16 && !Stat.pwcsName, "type %lu, size %I64u, name %p\n",
       Stat.type, Stat.cbSize.QuadPart, Stat.pwcsName);
    ok((Stat.grfMode & 3) == STGM_READWRITE, "the mode is %#lx\n", Stat.grfMode);

    CreateStreamOnHGlobal(NULL, TRUE, &Memory);
    SeekStream(Stream, 4, STREAM_SEEK_SET, &Position);
    Size.QuadPart = 100;
    hr = IStream_CopyTo(Stream, Memory, Size, &Read, &Written);
    ok(hr == S_OK && Read.QuadPart == 12 && Written.QuadPart == 12, "CopyTo returned %#lx, %I64u, %I64u\n",
       hr, Read.QuadPart, Written.QuadPart);
    SeekStream(Memory, 0, STREAM_SEEK_SET, &Position);
    memset(Buffer, 0, sizeof(Buffer));
    IStream_Read(Memory, Buffer, sizeof(Buffer), &Done);
    ok(!strcmp(Buffer, "456789abcdef"), "the copy is %s\n", Buffer);
    IStream_Release(Memory);

    Size.QuadPart = 5;
    hr = IStream_SetSize(Stream, Size);
    ok(hr == S_OK, "SetSize returned %#lx\n", hr);
    hr = IMFByteStream_GetLength(Bytes, &Length);
    ok(hr == S_OK && Length == 5, "the length is %I64u, %#lx\n", Length, hr);
    IStream_Release(Stream);
    IMFByteStream_Release(Bytes);
}

static void
Test_RandomStream(void)
{
    IMFByteStream *Bytes = CreateBytes(), *Wrapped, *Again;
    IUnknown *Random, *Input, *Identity, *Other;
    IMFGetService *Service;
    char Buffer[32] = "";
    QWORD Length = 0;
    ULONG Done;
    HRESULT hr;

    if (!Bytes)
        return;
    IMFByteStream_Write(Bytes, (const BYTE *)Text, 16, &Done);
    hr = pCreateStreamEx(Bytes, &IID_RANDOM_STREAM, (void **)&Random);
    ok(hr == S_OK, "MFCreateStreamOnMFByteStreamEx returned %#lx\n", hr);
    if (FAILED(hr))
    {
        IMFByteStream_Release(Bytes);
        return;
    }
    hr = IUnknown_QueryInterface(Random, &IID_IMFGetService, (void **)&Service);
    ok(hr == S_OK, "no IMFGetService: %#lx\n", hr);
    if (SUCCEEDED(hr))
    {
        hr = IMFGetService_GetService(Service, &WRAPPED_OBJECT, &IID_IMFByteStream, (void **)&Wrapped);
        ok(hr == S_OK && Wrapped == Bytes, "the wrapped object is %p, not %p: %#lx\n", Wrapped, Bytes, hr);
        if (SUCCEEDED(hr))
            IMFByteStream_Release(Wrapped);
        hr = IMFGetService_GetService(Service, &GUID_NULL, &IID_IMFByteStream, (void **)&Wrapped);
        ok(hr == MF_E_UNSUPPORTED_SERVICE, "an unknown service returned %#lx\n", hr);
        IMFGetService_Release(Service);
    }
    hr = IUnknown_QueryInterface(Random, &IID_INPUT_STREAM, (void **)&Input);
    ok(hr == S_OK, "no IInputStream: %#lx\n", hr);
    if (SUCCEEDED(hr))
    {
        IUnknown_QueryInterface(Random, &IID_IUnknown, (void **)&Identity);
        IUnknown_QueryInterface(Input, &IID_IUnknown, (void **)&Other);
        ok(Identity == Other, "the interfaces belong to two objects\n");
        IUnknown_Release(Identity);
        IUnknown_Release(Other);
        IUnknown_Release(Input);
    }

    hr = pCreateByteStreamEx(Random, &Again);
    ok(hr == S_OK, "MFCreateMFByteStreamOnStreamEx returned %#lx\n", hr);
    if (SUCCEEDED(hr))
    {
        hr = IMFByteStream_GetLength(Again, &Length);
        ok(hr == S_OK && Length == 16, "the length is %I64u, %#lx\n", Length, hr);
        hr = IMFByteStream_SetCurrentPosition(Again, 6);
        ok(hr == S_OK, "SetCurrentPosition returned %#lx\n", hr);
        hr = IMFByteStream_Read(Again, (BYTE *)Buffer, 4, &Done);
        ok(hr == S_OK && Done == 4 && !strcmp(Buffer, "6789"), "Read returned %#lx, %lu, %s\n", hr, Done, Buffer);
        IMFByteStream_Release(Again);
    }
    IUnknown_Release(Random);
    IMFByteStream_Release(Bytes);
}

static void
Test_WicBuffer(void)
{
    IWICImagingFactory *Factory;
    BYTE Pixels[48], *Data;
    IMFMediaBuffer *Buffer;
    IWICBitmap *Bitmap, *Same;
    IMF2DBuffer *Buffer2d;
    DWORD Maximum, Current, i;
    LONG Pitch = 0;
    HRESULT hr;

    hr = CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER, &IID_IWICImagingFactory, (void **)&Factory);
    ok(hr == S_OK, "no imaging factory: %#lx\n", hr);
    if (FAILED(hr))
        return;
    hr = IWICImagingFactory_CreateBitmap(Factory, 4, 3, &GUID_WICPixelFormat32bppBGRA, WICBitmapCacheOnLoad, &Bitmap);
    ok(hr == S_OK, "CreateBitmap returned %#lx\n", hr);
    IWICImagingFactory_Release(Factory);
    if (FAILED(hr))
        return;

    hr = pCreateWicBuffer(&IID_IWICBitmap, (IUnknown *)Bitmap, &Buffer);
    ok(hr == S_OK, "MFCreateWICBitmapBuffer returned %#lx\n", hr);
    if (SUCCEEDED(hr))
    {
        hr = IMFMediaBuffer_GetMaxLength(Buffer, &Maximum);
        ok(hr == S_OK && Maximum == 48, "the buffer has %lu bytes, %#lx\n", Maximum, hr);
        hr = IMFMediaBuffer_SetCurrentLength(Buffer, 49);
        ok(FAILED(hr), "a length above the size gave %#lx\n", hr);
        hr = IMFMediaBuffer_SetCurrentLength(Buffer, 48);
        ok(hr == S_OK, "SetCurrentLength returned %#lx\n", hr);
        hr = IMFMediaBuffer_Lock(Buffer, &Data, &Maximum, &Current);
        ok(hr == S_OK && Maximum == 48 && Current == 48, "Lock returned %#lx, %lu, %lu\n", hr, Maximum, Current);
        if (SUCCEEDED(hr))
        {
            for (i = 0; i < 48; i++)
                Data[i] = i + 1;
            hr = IMFMediaBuffer_Unlock(Buffer);
            ok(hr == S_OK, "Unlock returned %#lx\n", hr);
        }
        memset(Pixels, 0, sizeof(Pixels));
        hr = IWICBitmap_CopyPixels(Bitmap, NULL, 16, sizeof(Pixels), Pixels);
        ok(hr == S_OK && Pixels[0] == 1 && Pixels[47] == 48, "the bitmap has %u, %u, %#lx\n", Pixels[0], Pixels[47], hr);
        hr = IMFMediaBuffer_Unlock(Buffer);
        ok(FAILED(hr), "a second Unlock returned %#lx\n", hr);

        hr = IMFMediaBuffer_QueryInterface(Buffer, &IID_IMF2DBuffer, (void **)&Buffer2d);
        ok(hr == S_OK, "no IMF2DBuffer: %#lx\n", hr);
        if (SUCCEEDED(hr))
        {
            hr = IMF2DBuffer_Lock2D(Buffer2d, &Data, &Pitch);
            ok(hr == S_OK && Pitch == 16 && Data[16] == 17, "Lock2D returned %#lx, pitch %ld\n", hr, Pitch);
            IMF2DBuffer_Unlock2D(Buffer2d);
            IMF2DBuffer_Release(Buffer2d);
        }
        hr = MFGetService((IUnknown *)Buffer, &MR_BUFFER_SERVICE, &IID_IWICBitmap, (void **)&Same);
        ok(hr == S_OK && Same == Bitmap, "the bitmap of the buffer is %p, not %p: %#lx\n", Same, Bitmap, hr);
        if (SUCCEEDED(hr))
            IWICBitmap_Release(Same);
        IMFMediaBuffer_Release(Buffer);
    }
    IWICBitmap_Release(Bitmap);
}

static void
Test_ManageMode(void)
{
    MF_DXGI_DEVICE_MANAGER_MODE Mode = MF_DXGI_DEVICE_MANAGER_MODE_D3D12;
    IMFDXGIDeviceManager *Manager;
    ID3D11Device *Device;
    UINT Token;
    HRESULT hr;

    hr = MFCreateDXGIDeviceManager(&Token, &Manager);
    ok(hr == S_OK, "MFCreateDXGIDeviceManager returned %#lx\n", hr);
    if (FAILED(hr))
        return;
    pGetManageMode((IUnknown *)Manager, &Mode);
    ok(Mode == MF_DXGI_DEVICE_MANAGER_MODE_INVALID, "the mode without a device is %d\n", Mode);
    hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_WARP, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &Device, NULL, NULL);
    ok(hr == S_OK, "D3D11CreateDevice returned %#lx\n", hr);
    if (SUCCEEDED(hr))
    {
        hr = IMFDXGIDeviceManager_ResetDevice(Manager, (IUnknown *)Device, Token);
        ok(hr == S_OK, "ResetDevice returned %#lx\n", hr);
        hr = pGetManageMode((IUnknown *)Manager, &Mode);
        ok(hr == S_OK && Mode == MF_DXGI_DEVICE_MANAGER_MODE_D3D11, "the mode is %d, %#lx\n", Mode, hr);
        ID3D11Device_Release(Device);
    }
    IMFDXGIDeviceManager_Release(Manager);
}

static void
Test_Extension(void)
{
    IUnknown *First, *Second, *Third;
    IClassFactory *Factory;
    IMFActivate *Activate;
    UINT32 Value = 0;
    HRESULT hr;

    hr = pCreateExtension(L"LiberNT.NoSuchClass", NULL, &IID_IMFActivate, (void **)&Activate);
    ok(hr == S_OK, "an activation object for an unknown class: %#lx\n", hr);
    if (SUCCEEDED(hr))
    {
        hr = IMFActivate_ActivateObject(Activate, &IID_IUnknown, (void **)&First);
        ok(hr == REGDB_E_CLASSNOTREG, "activating an unknown class returned %#lx\n", hr);
        IMFActivate_Release(Activate);
    }

    hr = pCreateExtension(PROPERTY_SET, NULL, &IID_IMFActivate, (void **)&Activate);
    ok(hr == S_OK, "MFCreateMediaExtensionActivate returned %#lx\n", hr);
    if (FAILED(hr))
        return;
    hr = IMFActivate_SetUINT32(Activate, &MF_MT_SAMPLE_SIZE, 7);
    ok(hr == S_OK, "SetUINT32 returned %#lx\n", hr);
    hr = IMFActivate_GetUINT32(Activate, &MF_MT_SAMPLE_SIZE, &Value);
    ok(hr == S_OK && Value == 7, "GetUINT32 returned %#lx, %u\n", hr, Value);
    hr = IMFActivate_ActivateObject(Activate, &IID_IUnknown, (void **)&First);
    ok(hr == S_OK, "ActivateObject returned %#lx\n", hr);
    if (SUCCEEDED(hr))
    {
        hr = IMFActivate_ActivateObject(Activate, &IID_IUnknown, (void **)&Second);
        ok(hr == S_OK && First == Second, "the second activation gave %p, not %p\n", Second, First);
        if (SUCCEEDED(hr))
            IUnknown_Release(Second);
        hr = IMFActivate_QueryInterface(Activate, &IID_IClassFactory, (void **)&Factory);
        ok(hr == S_OK, "no IClassFactory: %#lx\n", hr);
        if (SUCCEEDED(hr))
        {
            hr = IClassFactory_CreateInstance(Factory, NULL, &IID_IUnknown, (void **)&Third);
            ok(hr == S_OK && Third != First, "CreateInstance returned %#lx, %p\n", hr, Third);
            if (SUCCEEDED(hr))
                IUnknown_Release(Third);
            IClassFactory_Release(Factory);
        }
        IMFActivate_ShutdownObject(Activate);
        IMFActivate_Release(Activate);

        /* A property set is no media extension and cannot be configured. */
        hr = pCreateExtension(PROPERTY_SET, First, &IID_IMFActivate, (void **)&Activate);
        ok(hr == S_OK, "MFCreateMediaExtensionActivate returned %#lx\n", hr);
        if (SUCCEEDED(hr))
        {
            hr = IMFActivate_ActivateObject(Activate, &IID_IUnknown, (void **)&Second);
            ok(FAILED(hr), "a configured class without SetProperties gave %#lx\n", hr);
            IMFActivate_Release(Activate);
        }
        IUnknown_Release(First);
    }
    else
        IMFActivate_Release(Activate);
}

static void
Test_LegacyBuffer(void)
{
    IMFMediaBuffer *Memory;
    IMediaBuffer *Legacy;
    BYTE *Data, *Inner;
    DWORD Length, i;
    HRESULT hr;

    MFCreateMemoryBuffer(20, &Memory);
    IMFMediaBuffer_Lock(Memory, &Data, NULL, NULL);
    for (i = 0; i < 20; i++)
        Data[i] = i;
    IMFMediaBuffer_Unlock(Memory);
    IMFMediaBuffer_SetCurrentLength(Memory, 16);

    hr = pCreateLegacyBuffer(NULL, Memory, 6, &Legacy);
    ok(hr == S_OK, "a buffer with an offset gave %#lx\n", hr);
    if (SUCCEEDED(hr))
    {
        hr = IMediaBuffer_GetMaxLength(Legacy, &Length);
        ok(hr == S_OK && Length == 14, "the largest length is %lu, %#lx\n", Length, hr);
        hr = IMediaBuffer_GetBufferAndLength(Legacy, &Data, &Length);
        ok(hr == S_OK && Length == 10 && Data[0] == 6, "%lu bytes, %#lx\n", Length, hr);
        hr = IMediaBuffer_GetBufferAndLength(Legacy, &Inner, &Length);
        ok(hr == S_OK && Inner == Data, "the second pointer is %p, not %p\n", Inner, Data);
        hr = IMediaBuffer_SetLength(Legacy, 3);
        ok(hr == S_OK, "SetLength returned %#lx\n", hr);
        IMFMediaBuffer_GetCurrentLength(Memory, &Length);
        ok(Length == 9, "the inner length is %lu\n", Length);
        IMediaBuffer_Release(Legacy);
    }
    hr = pCreateLegacyBuffer(NULL, Memory, 21, &Legacy);
    ok(FAILED(hr), "an offset after the end gave %#lx\n", hr);
    if (SUCCEEDED(hr))
        IMediaBuffer_Release(Legacy);
    IMFMediaBuffer_Release(Memory);
}

START_TEST(Wrappers)
{
    HMODULE Module = GetModuleHandleW(L"mfplat.dll");
    BOOL Supported = TRUE;
    HRESULT hr;

    RoInitialize(RO_INIT_MULTITHREADED);
    hr = MFStartup(MF_VERSION, MFSTARTUP_FULL);
    ok(hr == S_OK, "MFStartup returned %#lx\n", hr);

#define LOAD(Variable, Name) \
    Variable = (void *)GetProcAddress(Module, Name); \
    ok(Variable != NULL, "%s is missing\n", Name)
    LOAD(pCreateStream, "MFCreateStreamOnMFByteStream");
    LOAD(pCreateStreamEx, "MFCreateStreamOnMFByteStreamEx");
    LOAD(pCreateByteStreamEx, "MFCreateMFByteStreamOnStreamEx");
    LOAD(pCreateWicBuffer, "MFCreateWICBitmapBuffer");
    LOAD(pGetManageMode, "MFGetDXGIDeviceManageMode");
    LOAD(pCreateExtension, "MFCreateMediaExtensionActivate");
    LOAD(pIsProtectionSupported, "MFIsContentProtectionDeviceSupported");
    LOAD(pCreateLegacyBuffer, "MFCreateLegacyMediaBufferOnMFMediaBuffer");

    if (pCreateStream)
        Test_Stream();
    if (pCreateStreamEx && pCreateByteStreamEx)
        Test_RandomStream();
    if (pCreateWicBuffer)
        Test_WicBuffer();
    if (pGetManageMode)
        Test_ManageMode();
    if (pCreateExtension)
        Test_Extension();
    if (pCreateLegacyBuffer)
        Test_LegacyBuffer();
    if (pIsProtectionSupported)
    {
        hr = pIsProtectionSupported(&GUID_NULL, &Supported);
        ok(hr == S_OK && !Supported, "protection for no system: %#lx, %d\n", hr, Supported);
    }
    MFShutdown();
    RoUninitialize();
}
