/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests the drawing, the size, the errors and the memory of virtual composition surfaces
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define COBJMACROS
#include <apitest.h>
#include <initguid.h>
#include <winuser.h>
#include <wingdi.h>
#include <d3d11.h>
#include <d2d1_1.h>
#include <dxgi1_2.h>
#include <dcomp.h>

#define WINDOW_SIZE 400
#define BACKGROUND 0xffffff
#define LARGE_SIZE 16777216

typedef struct
{
    LONG X, Y;
    DWORD Color;
} PIXEL;

typedef struct
{
    IUnknown IUnknown_iface;
    LONG Ref;
    LONG Bytes;
} TEXTURE_WATCH;

typedef HRESULT (STDMETHODCALLTYPE *CREATE_TEXTURE)(ID3D11Device *, const D3D11_TEXTURE2D_DESC *,
                                                    const D3D11_SUBRESOURCE_DATA *, ID3D11Texture2D **);

DEFINE_GUID(TextureWatchId, 0x2b6f0a51, 0x7d0e, 0x4c43, 0x9a, 0x35, 0x61, 0x1c, 0x5e, 0x0f, 0x88, 0x27);

static HWND Window;
static ID3D11Device *D3dDevice;
static ID3D11DeviceContext *Context;
static IDXGIDevice *DxgiDevice;
static IDCompositionDevice *Device;
static IDCompositionTarget *Target;
static IDCompositionVisual *Visual;
static HRESULT (WINAPI *pCreateDevice)(IDXGIDevice *, REFIID, void **);
static HRESULT (WINAPI *pDwmFlush)(void);
static CREATE_TEXTURE OriginalCreateTexture;
static LONG LiveBytes, PeakBytes, TextureCount;

static HRESULT STDMETHODCALLTYPE Watch_QueryInterface(IUnknown *Iface, REFIID Iid, void **Out)
{
    if (!IsEqualIID(Iid, &IID_IUnknown))
    {
        *Out = NULL;
        return E_NOINTERFACE;
    }
    IUnknown_AddRef(Iface);
    *Out = Iface;
    return S_OK;
}

static ULONG STDMETHODCALLTYPE Watch_AddRef(IUnknown *Iface)
{
    return InterlockedIncrement(&CONTAINING_RECORD(Iface, TEXTURE_WATCH, IUnknown_iface)->Ref);
}

static ULONG STDMETHODCALLTYPE Watch_Release(IUnknown *Iface)
{
    TEXTURE_WATCH *Watch = CONTAINING_RECORD(Iface, TEXTURE_WATCH, IUnknown_iface);
    ULONG Ref = InterlockedDecrement(&Watch->Ref);

    if (!Ref)
    {
        InterlockedExchangeAdd(&LiveBytes, -Watch->Bytes);
        HeapFree(GetProcessHeap(), 0, Watch);
    }
    return Ref;
}

static IUnknownVtbl WatchVtbl = { Watch_QueryInterface, Watch_AddRef, Watch_Release };

static HRESULT STDMETHODCALLTYPE WatchCreateTexture(ID3D11Device *Iface, const D3D11_TEXTURE2D_DESC *Desc,
                                                    const D3D11_SUBRESOURCE_DATA *Data, ID3D11Texture2D **Texture)
{
    HRESULT hr = OriginalCreateTexture(Iface, Desc, Data, Texture);
    TEXTURE_WATCH *Watch;
    LONG Live;

    if (FAILED(hr) || !Texture)
        return hr;
    Watch = HeapAlloc(GetProcessHeap(), 0, sizeof(*Watch));
    if (!Watch)
    {
        ok(FALSE, "No memory\n");
        return hr;
    }
    Watch->IUnknown_iface.lpVtbl = &WatchVtbl;
    Watch->Ref = 1;
    Watch->Bytes = Desc->Width * Desc->Height * (Desc->Format == DXGI_FORMAT_R16G16B16A16_FLOAT ? 8 : 4);
    Live = InterlockedExchangeAdd(&LiveBytes, Watch->Bytes) + Watch->Bytes;
    PeakBytes = max(PeakBytes, Live);
    TextureCount++;
    ok_hex(ID3D11Texture2D_SetPrivateDataInterface(*Texture, &TextureWatchId, &Watch->IUnknown_iface), S_OK);
    IUnknown_Release(&Watch->IUnknown_iface);
    return hr;
}

static void SetCreateTexture(CREATE_TEXTURE New)
{
    CREATE_TEXTURE *Slot = (CREATE_TEXTURE *)&D3dDevice->lpVtbl->CreateTexture2D;
    DWORD Protect;

    ok(VirtualProtect(Slot, sizeof(*Slot), PAGE_EXECUTE_READWRITE, &Protect), "Error %lu\n", GetLastError());
    OriginalCreateTexture = *Slot;
    *Slot = New;
    VirtualProtect(Slot, sizeof(*Slot), Protect, &Protect);
}

static IDCompositionVirtualSurface *Create(UINT Width, UINT Height)
{
    IDCompositionVirtualSurface *Surface = NULL;
    HRESULT hr;

    hr = IDCompositionDevice_CreateVirtualSurface(Device, Width, Height, DXGI_FORMAT_B8G8R8A8_UNORM,
                                                  DXGI_ALPHA_MODE_PREMULTIPLIED, &Surface);
    ok(hr == S_OK, "%ux%u: got 0x%08lx\n", Width, Height, hr);
    return SUCCEEDED(hr) ? Surface : NULL;
}

static HRESULT Begin(IDCompositionVirtualSurface *Surface, const RECT *Rect, ID3D11Texture2D **Texture, POINT *Offset)
{
    *Texture = NULL;
    return IDCompositionVirtualSurface_BeginDraw(Surface, Rect, &IID_ID3D11Texture2D, (void **)Texture, Offset);
}

static HRESULT Fill(IDCompositionVirtualSurface *Surface, LONG X, LONG Y, LONG Width, LONG Height, DWORD Color)
{
    RECT Rect = { X, Y, X + Width, Y + Height };
    ID3D11Texture2D *Texture;
    D3D11_TEXTURE2D_DESC Desc;
    D3D11_BOX Box;
    DWORD *Pixels;
    POINT Offset;
    HRESULT hr;
    LONG i;

    hr = Begin(Surface, &Rect, &Texture, &Offset);
    if (FAILED(hr))
        return hr;
    ID3D11Texture2D_GetDesc(Texture, &Desc);
    ok(Offset.x >= 0 && Offset.y >= 0 && Offset.x + Width <= (LONG)Desc.Width && Offset.y + Height <= (LONG)Desc.Height,
       "The update at %ld,%ld of %ldx%ld is outside of the texture of %ux%u\n", Offset.x, Offset.y, Width, Height,
       Desc.Width, Desc.Height);
    Pixels = HeapAlloc(GetProcessHeap(), 0, Width * Height * sizeof(*Pixels));
    ok(Pixels != NULL, "No memory\n");
    if (Pixels)
    {
        for (i = 0; i < Width * Height; i++)
            Pixels[i] = 0xff000000 | Color;
        Box.left = Offset.x;
        Box.top = Offset.y;
        Box.front = 0;
        Box.right = Offset.x + Width;
        Box.bottom = Offset.y + Height;
        Box.back = 1;
        ID3D11DeviceContext_UpdateSubresource(Context, (ID3D11Resource *)Texture, 0, &Box, Pixels,
                                              Width * sizeof(*Pixels), 0);
        HeapFree(GetProcessHeap(), 0, Pixels);
    }
    ID3D11Texture2D_Release(Texture);
    return IDCompositionVirtualSurface_EndDraw(Surface);
}

static void Commit(void)
{
    ok_hex(IDCompositionDevice_Commit(Device), S_OK);
    ok_hex(IDCompositionDevice_WaitForCommitCompletion(Device), S_OK);
}

static void Show(IDCompositionVirtualSurface *Surface, LONG X, LONG Y)
{
    ok_hex(IDCompositionVisual_SetContent(Visual, (IUnknown *)Surface), S_OK);
    ok_hex(IDCompositionVisual_SetOffsetX(Visual, (float)-X), S_OK);
    ok_hex(IDCompositionVisual_SetOffsetY(Visual, (float)-Y), S_OK);
}

static void Check(const char *Case, LONG X, LONG Y, const PIXEL *Pixels, UINT Count)
{
    COLORREF Color;
    POINT Point;
    HDC Screen;
    DWORD Want;
    UINT i;

    Commit();
    pDwmFlush();
    pDwmFlush();
    Screen = GetDC(NULL);
    for (i = 0; i < Count; i++)
    {
        Point.x = Pixels[i].X - X;
        Point.y = Pixels[i].Y - Y;
        ClientToScreen(Window, &Point);
        Color = GetPixel(Screen, Point.x, Point.y);
        Want = Pixels[i].Color;
        ok(Color == RGB((Want >> 16) & 0xff, (Want >> 8) & 0xff, Want & 0xff), "%s, %ld,%ld: got %06lx, not %06lx\n",
           Case, Pixels[i].X, Pixels[i].Y, Color, Want);
    }
    ReleaseDC(NULL, Screen);
}

#define CHECK(Case, X, Y, ...) \
    do \
    { \
        const PIXEL Pixels[] = { __VA_ARGS__ }; \
        Check(Case, X, Y, Pixels, ARRAYSIZE(Pixels)); \
    } while (0)

static void Test_Creation(void)
{
    static const struct { UINT Width, Height; DXGI_FORMAT Format; } Invalid[] =
    {
        { 0, 16, DXGI_FORMAT_B8G8R8A8_UNORM },
        { 16, 0, DXGI_FORMAT_B8G8R8A8_UNORM },
        { LARGE_SIZE + 1, 16, DXGI_FORMAT_B8G8R8A8_UNORM },
        { 16, LARGE_SIZE + 1, DXGI_FORMAT_B8G8R8A8_UNORM },
        { 16, 16, DXGI_FORMAT_R8_UNORM },
    };
    static const DXGI_FORMAT Formats[] =
    {
        DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R16G16B16A16_FLOAT,
    };
    IDCompositionVirtualSurface *Surface;
    IDCompositionSurface *Base;
    IUnknown *Unknown;
    HRESULT hr;
    UINT i;

    for (i = 0; i < ARRAYSIZE(Formats); i++)
    {
        Surface = NULL;
        hr = IDCompositionDevice_CreateVirtualSurface(Device, 1, 1, Formats[i], DXGI_ALPHA_MODE_PREMULTIPLIED, &Surface);
        ok(hr == S_OK, "Format %d: got 0x%08lx\n", Formats[i], hr);
        if (FAILED(hr))
            continue;
        hr = IDCompositionVirtualSurface_QueryInterface(Surface, &IID_IDCompositionSurface, (void **)&Base);
        ok_hex(hr, S_OK);
        if (SUCCEEDED(hr))
            IDCompositionSurface_Release(Base);
        hr = IDCompositionVirtualSurface_QueryInterface(Surface, &IID_IDCompositionVisual, (void **)&Unknown);
        ok_hex(hr, E_NOINTERFACE);
        ok(IDCompositionVirtualSurface_Release(Surface) == 0, "Format %d: still referenced\n", Formats[i]);
    }
    for (i = 0; i < ARRAYSIZE(Invalid); i++)
    {
        Surface = NULL;
        hr = IDCompositionDevice_CreateVirtualSurface(Device, Invalid[i].Width, Invalid[i].Height, Invalid[i].Format,
                                                      DXGI_ALPHA_MODE_PREMULTIPLIED, &Surface);
        ok(FAILED(hr) && hr != E_NOTIMPL, "Case %u: got 0x%08lx\n", i, hr);
        ok(Surface == NULL, "Case %u: got surface %p\n", i, Surface);
        if (Surface)
            IDCompositionVirtualSurface_Release(Surface);
    }
}

static void Test_AlphaModes(void)
{
    static const struct { DXGI_ALPHA_MODE Mode; HRESULT Result; } Modes[] =
    {
        { DXGI_ALPHA_MODE_UNSPECIFIED, S_OK },
        { DXGI_ALPHA_MODE_PREMULTIPLIED, S_OK },
        { DXGI_ALPHA_MODE_STRAIGHT, E_INVALIDARG },
        { DXGI_ALPHA_MODE_IGNORE, S_OK },
        { 4, E_INVALIDARG },
    };
    IDCompositionVirtualSurface *Surface;
    HRESULT hr;
    UINT i;

    for (i = 0; i < ARRAYSIZE(Modes); i++)
    {
        Surface = NULL;
        hr = IDCompositionDevice_CreateVirtualSurface(Device, 16, 16, DXGI_FORMAT_B8G8R8A8_UNORM, Modes[i].Mode, &Surface);
        ok(hr == Modes[i].Result, "Alpha mode %d: got 0x%08lx\n", Modes[i].Mode, hr);
        ok((Surface != NULL) == SUCCEEDED(hr), "Alpha mode %d: got surface %p\n", Modes[i].Mode, Surface);
        if (Surface)
            IDCompositionVirtualSurface_Release(Surface);
    }
}

/* The device of these surfaces has no Direct2D device */
static void Test_DeviceContext(void)
{
    IDCompositionVirtualSurface *Surface = Create(64, 64);
    RECT Rect = { 0, 0, 32, 32 };
    void *Out = &Rect;
    POINT Offset;

    if (!Surface)
        return;
    ok_hex(IDCompositionVirtualSurface_BeginDraw(Surface, &Rect, &IID_ID2D1DeviceContext, &Out, &Offset), E_INVALIDARG);
    ok(Out == NULL, "got object %p\n", Out);
    ok_hex(Fill(Surface, 0, 0, 32, 32, 0x204060), S_OK);
    IDCompositionVirtualSurface_Release(Surface);
}

static void Test_Rectangles(void)
{
    static const RECT Invalid[] =
    {
        { -1, 0, 10, 10 }, { 0, -1, 10, 10 }, { 0, 0, 101, 10 }, { 0, 0, 10, 81 },
        { 100, 0, 110, 10 }, { 10, 10, 10, 20 }, { 10, 10, 20, 10 }, { 20, 20, 10, 10 },
    };
    IDCompositionVirtualSurface *Surface = Create(100, 80);
    ID3D11Texture2D *Texture;
    POINT Offset;
    HRESULT hr;
    UINT i;

    if (!Surface)
        return;
    for (i = 0; i < ARRAYSIZE(Invalid); i++)
    {
        hr = Begin(Surface, &Invalid[i], &Texture, &Offset);
        ok(hr == E_INVALIDARG, "Rectangle %u: got 0x%08lx\n", i, hr);
        ok(Texture == NULL, "Rectangle %u: got texture %p\n", i, Texture);
        if (SUCCEEDED(hr))
        {
            ID3D11Texture2D_Release(Texture);
            IDCompositionVirtualSurface_EndDraw(Surface);
        }
    }
    ok_hex(Fill(Surface, 0, 0, 100, 80, 0x204060), S_OK);
    hr = Begin(Surface, NULL, &Texture, &Offset);
    ok_hex(hr, S_OK);
    if (SUCCEEDED(hr))
    {
        ID3D11Texture2D_Release(Texture);
        ok_hex(IDCompositionVirtualSurface_EndDraw(Surface), S_OK);
    }
    ok_hex(IDCompositionVirtualSurface_Resize(Surface, 50, 40), S_OK);
    ok_hex(Fill(Surface, 40, 30, 20, 5, 0), E_INVALIDARG);
    ok_hex(IDCompositionVirtualSurface_Resize(Surface, 200, 200), S_OK);
    ok_hex(Fill(Surface, 150, 150, 50, 50, 0), S_OK);
    ok(FAILED(IDCompositionVirtualSurface_Resize(Surface, 0, 10)), "A surface without width\n");
    ok(FAILED(IDCompositionVirtualSurface_Resize(Surface, 10, LARGE_SIZE + 1)), "A surface that is too high\n");
    ok(FAILED(IDCompositionVirtualSurface_Trim(Surface, NULL, 1)), "A missing rectangle was accepted\n");
    IDCompositionVirtualSurface_Release(Surface);
}

static void Test_DrawState(void)
{
    IDCompositionVirtualSurface *First = Create(64, 64), *Second = Create(64, 64);
    ID3D11Texture2D *Texture, *Other;
    RECT Rect = { 0, 0, 32, 32 };
    POINT Offset;
    HRESULT hr;

    if (!First || !Second)
        goto Done;
    ok_hex(IDCompositionVirtualSurface_EndDraw(First), DCOMPOSITION_ERROR_SURFACE_NOT_BEING_RENDERED);
    ok_hex(IDCompositionVirtualSurface_SuspendDraw(First), DCOMPOSITION_ERROR_SURFACE_NOT_BEING_RENDERED);
    ok_hex(IDCompositionVirtualSurface_ResumeDraw(First), DCOMPOSITION_ERROR_SURFACE_NOT_BEING_RENDERED);

    hr = Begin(First, &Rect, &Texture, &Offset);
    ok_hex(hr, S_OK);
    if (FAILED(hr))
        goto Done;
    ok_hex(Begin(First, &Rect, &Other, &Offset), DCOMPOSITION_ERROR_SURFACE_BEING_RENDERED);
    ok_hex(Begin(Second, &Rect, &Other, &Offset), DCOMPOSITION_ERROR_SURFACE_BEING_RENDERED);
    ok(FAILED(IDCompositionVirtualSurface_Resize(First, 32, 32)), "Resize during a drawing\n");
    ok(FAILED(IDCompositionVirtualSurface_Trim(First, NULL, 0)), "Trim during a drawing\n");
    ok_hex(IDCompositionVirtualSurface_Resize(Second, 48, 48), S_OK);

    ok_hex(IDCompositionVirtualSurface_SuspendDraw(First), S_OK);
    hr = Begin(Second, &Rect, &Other, &Offset);
    ok_hex(hr, S_OK);
    if (SUCCEEDED(hr))
    {
        ok_hex(IDCompositionVirtualSurface_ResumeDraw(First), DCOMPOSITION_ERROR_SURFACE_BEING_RENDERED);
        ID3D11Texture2D_Release(Other);
        ok_hex(IDCompositionVirtualSurface_EndDraw(Second), S_OK);
    }
    ok_hex(IDCompositionVirtualSurface_ResumeDraw(First), S_OK);
    ID3D11Texture2D_Release(Texture);
    ok_hex(IDCompositionVirtualSurface_EndDraw(First), S_OK);
    ok_hex(IDCompositionVirtualSurface_EndDraw(First), DCOMPOSITION_ERROR_SURFACE_NOT_BEING_RENDERED);

Done:
    if (First)
        IDCompositionVirtualSurface_Release(First);
    if (Second)
        IDCompositionVirtualSurface_Release(Second);
}

static void Test_Updates(void)
{
    IDCompositionVirtualSurface *Surface = Create(1200, 1200);
    RECT Keep[2] = { { 440, 440, 500, 500 }, { 600, 600, 640, 640 } };
    static const RECT Drawn = { 420, 420, 720, 720 };

    if (!Surface)
        return;
    Show(Surface, 400, 400);
    CHECK("not drawn", 400, 400, { 410, 410, BACKGROUND }, { 790, 790, BACKGROUND });

    ok_hex(Fill(Surface, 420, 420, 300, 300, 0x305070), S_OK);
    CHECK("an update over four tiles", 400, 400, { 410, 410, BACKGROUND }, { 421, 421, 0x305070 },
          { 511, 511, 0x305070 }, { 512, 511, 0x305070 }, { 511, 512, 0x305070 }, { 512, 512, 0x305070 },
          { 719, 719, 0x305070 }, { 721, 721, BACKGROUND });

    ok_hex(Fill(Surface, 500, 500, 24, 24, 0xf01020), S_OK);
    ok_hex(Fill(Surface, 700, 430, 60, 20, 0x10c0f0), S_OK);
    ok_hex(Fill(Surface, 505, 505, 4, 4, 0x20f030), S_OK);
    CHECK("three updates for one frame", 400, 400, { 499, 499, 0x305070 }, { 501, 501, 0xf01020 },
          { 507, 507, 0x20f030 }, { 523, 523, 0xf01020 }, { 524, 524, 0x305070 }, { 759, 449, 0x10c0f0 },
          { 761, 449, BACKGROUND });

    ok_hex(Fill(Surface, 440, 600, 10, 10, 0x8040c0), S_OK);
    CHECK("one more update", 400, 400, { 445, 605, 0x8040c0 }, { 507, 507, 0x20f030 }, { 600, 600, 0x305070 });

    ok_hex(IDCompositionVirtualSurface_Scroll(Surface, &Drawn, NULL, 20, -10), S_OK);
    CHECK("scrolled", 400, 400, { 465, 595, 0x8040c0 }, { 527, 497, 0x20f030 }, { 521, 491, 0xf01020 });

    ok_hex(IDCompositionVirtualSurface_Trim(Surface, Keep, ARRAYSIZE(Keep)), S_OK);
    CHECK("trimmed", 400, 400, { 450, 450, 0x305070 }, { 620, 620, 0x305070 }, { 550, 550, BACKGROUND },
          { 527, 497, BACKGROUND });

    ok_hex(Fill(Surface, 0, 0, 1200, 1200, 0x104060), S_OK);
    CHECK("everything", 400, 400, { 401, 401, 0x104060 }, { 550, 550, 0x104060 }, { 799, 799, 0x104060 });
    ok_hex(Fill(Surface, 500, 500, 30, 30, 0x80f010), S_OK);
    CHECK("an update after everything", 400, 400, { 499, 499, 0x104060 }, { 515, 515, 0x80f010 },
          { 531, 531, 0x104060 });

    ok_hex(IDCompositionVirtualSurface_Resize(Surface, 520, 600), S_OK);
    CHECK("smaller", 400, 400, { 401, 401, 0x104060 }, { 515, 515, 0x80f010 }, { 521, 515, BACKGROUND },
          { 450, 601, BACKGROUND });
    ok_hex(IDCompositionVirtualSurface_Resize(Surface, 1200, 1200), S_OK);
    CHECK("larger again", 400, 400, { 515, 515, 0x80f010 }, { 525, 515, BACKGROUND }, { 450, 610, BACKGROUND });

    ok_hex(IDCompositionVirtualSurface_Trim(Surface, NULL, 0), S_OK);
    CHECK("empty", 400, 400, { 401, 401, BACKGROUND }, { 515, 515, BACKGROUND });
    Show(NULL, 0, 0);
    Commit();
    ok(IDCompositionVirtualSurface_Release(Surface) == 0, "The surface is still referenced\n");
}

static void Test_FullRedraw(void)
{
    static const struct { UINT Size; DWORD Color; } Frames[] =
    {
        { 100, 0x203040 }, { 100, 0x405060 }, { 300, 0x607080 }, { 220, 0x8090a0 },
    };
    IDCompositionVirtualSurface *Surface = Create(1, 1);
    LONG Size;
    UINT i;

    if (!Surface)
        return;
    for (i = 0; i < ARRAYSIZE(Frames); i++)
    {
        Size = Frames[i].Size;
        ok_hex(IDCompositionVirtualSurface_Resize(Surface, Size, Size), S_OK);
        Show(Surface, 0, 0);
        ok_hex(Fill(Surface, 0, 0, Size, Size, Frames[i].Color), S_OK);
        CHECK("a new size for each frame", 0, 0, { 0, 0, Frames[i].Color }, { Size - 1, Size - 1, Frames[i].Color },
              { Size, Size - 1, BACKGROUND });
    }
    Show(NULL, 0, 0);
    Commit();
    IDCompositionVirtualSurface_Release(Surface);
}

static LONG GetLiveBytes(void)
{
    ID3D11DeviceContext_Flush(Context);
    return LiveBytes;
}

static void Test_Memory(void)
{
    static const LONG Far = 9000000;
    IDCompositionVirtualSurface *Surface;
    LONG Before, One, Two;
    ID3D11Texture2D *Texture;
    POINT Offset;
    RECT Keep;

    SetCreateTexture(WatchCreateTexture);
    Before = GetLiveBytes();
    Surface = Create(LARGE_SIZE, LARGE_SIZE);
    if (!Surface)
        goto Done;
    ok(GetLiveBytes() == Before, "A new surface takes %ld bytes\n", GetLiveBytes() - Before);
    ok_hex(Fill(Surface, Far, Far, 100, 100, 0x305070), S_OK);
    if (!TextureCount)
    {
        skip("The textures of the surface are not visible here\n");
        IDCompositionVirtualSurface_Release(Surface);
        goto Done;
    }
    One = GetLiveBytes() - Before;
    ok(One >= 100 * 100 * 4 && One <= 4 * 1024 * 1024 * 2, "One small update takes %ld bytes\n", One);
    ok_hex(Fill(Surface, Far + 10, Far + 10, 20, 20, 0x10c0f0), S_OK);
    ok(GetLiveBytes() - Before == One, "An update of the same place takes %ld bytes\n", GetLiveBytes() - Before);
    ok_hex(Fill(Surface, 10, 10, 20, 20, 0xf01020), S_OK);
    Two = GetLiveBytes() - Before;
    ok(Two > One && Two <= 2 * One + 4 * 1024 * 1024, "Two small updates take %ld bytes\n", Two);
    trace("Surface of %u x %u: %ld bytes for one update, %ld for two, at most %ld\n", LARGE_SIZE, LARGE_SIZE, One, Two,
          PeakBytes - Before);

    Show(Surface, Far, Far);
    CHECK("far away", Far, Far, { Far + 5, Far + 5, 0x305070 }, { Far + 15, Far + 15, 0x10c0f0 },
          { Far + 105, Far + 5, BACKGROUND });
    ok(FAILED(Begin(Surface, NULL, &Texture, &Offset)), "A drawing of the whole surface\n");
    ok(GetLiveBytes() - Before == Two, "A failed drawing takes %ld bytes\n", GetLiveBytes() - Before - Two);

    SetRect(&Keep, Far, Far, Far + 50, Far + 50);
    ok_hex(IDCompositionVirtualSurface_Trim(Surface, &Keep, 1), S_OK);
    CHECK("trimmed far away", Far, Far, { Far + 5, Far + 5, 0x305070 }, { Far + 60, Far + 60, BACKGROUND });
    ok(GetLiveBytes() - Before == One, "After Trim: %ld bytes, not %ld\n", GetLiveBytes() - Before, One);

    ok_hex(IDCompositionVirtualSurface_Resize(Surface, 1000, 1000), S_OK);
    Commit();
    ok(GetLiveBytes() == Before, "After Resize: %ld bytes\n", GetLiveBytes() - Before);
    ok_hex(Fill(Surface, 0, 0, 100, 100, 0x305070), S_OK);
    ok_hex(IDCompositionVirtualSurface_Trim(Surface, NULL, 0), S_OK);
    Commit();
    ok(GetLiveBytes() == Before, "After an empty Trim: %ld bytes\n", GetLiveBytes() - Before);

    ok_hex(Fill(Surface, 0, 0, 1000, 1000, 0x305070), S_OK);
    Show(NULL, 0, 0);
    Commit();
    IDCompositionVirtualSurface_Release(Surface);
    ok(GetLiveBytes() == Before, "After Release: %ld bytes\n", GetLiveBytes() - Before);

Done:
    SetCreateTexture(OriginalCreateTexture);
}

static void Test_ReleaseOrder(void)
{
    IDCompositionVirtualSurface *Surface = Create(300, 300), *Other;
    IDCompositionDevice *Second;
    ID3D11Texture2D *Texture;
    RECT Rect = { 0, 0, 40, 40 };
    POINT Offset;
    HRESULT hr;

    if (!Surface)
        return;
    ok_hex(Fill(Surface, 0, 0, 100, 100, 0x305070), S_OK);
    Show(Surface, 0, 0);
    Commit();
    IDCompositionVirtualSurface_Release(Surface);
    CHECK("the visual keeps the surface", 0, 0, { 50, 50, 0x305070 }, { 110, 50, BACKGROUND });
    Show(NULL, 0, 0);
    CHECK("no content", 0, 0, { 50, 50, BACKGROUND });

    Surface = Create(64, 64);
    Other = Create(64, 64);
    if (Surface && Other)
    {
        hr = Begin(Surface, &Rect, &Texture, &Offset);
        ok_hex(hr, S_OK);
        ok(IDCompositionVirtualSurface_Release(Surface) == 0, "The open surface is still referenced\n");
        Surface = NULL;
        ok_hex(Fill(Other, 0, 0, 64, 64, 0x102030), S_OK);
        if (SUCCEEDED(hr))
            ID3D11Texture2D_Release(Texture);
    }
    if (Surface)
        IDCompositionVirtualSurface_Release(Surface);
    if (Other)
        IDCompositionVirtualSurface_Release(Other);

    hr = pCreateDevice(DxgiDevice, &IID_IDCompositionDevice, (void **)&Second);
    ok_hex(hr, S_OK);
    if (FAILED(hr))
        return;
    hr = IDCompositionDevice_CreateVirtualSurface(Second, 64, 64, DXGI_FORMAT_B8G8R8A8_UNORM,
                                                  DXGI_ALPHA_MODE_PREMULTIPLIED, &Surface);
    ok_hex(hr, S_OK);
    if (SUCCEEDED(hr))
        ok_hex(Fill(Surface, 0, 0, 64, 64, 0x102030), S_OK);
    IDCompositionDevice_Release(Second);
    if (SUCCEEDED(hr))
    {
        ok_hex(Fill(Surface, 0, 0, 32, 32, 0x203040), S_OK);
        ok(IDCompositionVirtualSurface_Release(Surface) == 0, "The surface is still referenced\n");
    }
}

typedef struct
{
    IDCompositionVirtualSurface *Surface;
    HANDLE Start;
    HRESULT Result;
} END_CALL;

static DWORD WINAPI EndThread(void *Parameter)
{
    END_CALL *Call = Parameter;

    WaitForSingleObject(Call->Start, INFINITE);
    Call->Result = IDCompositionVirtualSurface_EndDraw(Call->Surface);
    return 0;
}

/* One of two threads ends the drawing, and the other one is told that there is none */
static void Test_TwoEnds(void)
{
    RECT Rect = { 0, 0, 32, 32 };
    ID3D11Texture2D *Texture;
    HANDLE Thread;
    POINT Offset;
    END_CALL Call;
    HRESULT hr;
    UINT i;

    Call.Surface = Create(64, 64);
    Call.Start = CreateEventW(NULL, FALSE, FALSE, NULL);
    ok(Call.Start != NULL, "Error %lu\n", GetLastError());
    for (i = 0; i < 50 && Call.Surface && Call.Start; i++)
    {
        hr = Begin(Call.Surface, &Rect, &Texture, &Offset);
        ok_hex(hr, S_OK);
        if (FAILED(hr))
            break;
        ID3D11Texture2D_Release(Texture);
        Thread = CreateThread(NULL, 0, EndThread, &Call, 0, NULL);
        ok(Thread != NULL, "Error %lu\n", GetLastError());
        SetEvent(Call.Start);
        hr = IDCompositionVirtualSurface_EndDraw(Call.Surface);
        if (!Thread)
            break;
        WaitForSingleObject(Thread, INFINITE);
        CloseHandle(Thread);
        ok((hr == S_OK && Call.Result == DCOMPOSITION_ERROR_SURFACE_NOT_BEING_RENDERED) ||
           (hr == DCOMPOSITION_ERROR_SURFACE_NOT_BEING_RENDERED && Call.Result == S_OK),
           "Round %u: got 0x%08lx and 0x%08lx\n", i, hr, Call.Result);
    }
    if (Call.Start)
        CloseHandle(Call.Start);
    if (Call.Surface)
        IDCompositionVirtualSurface_Release(Call.Surface);
}

static LONG StopCommits;

static DWORD WINAPI CommitThread(void *Parameter)
{
    HRESULT hr = S_OK;

    while (SUCCEEDED(hr) && !InterlockedCompareExchange(&StopCommits, 0, 0))
        hr = IDCompositionDevice_Commit(Device);
    return hr;
}

/* Commits of another thread go on while surfaces with tiles on and off the screen are released */
static void Test_ReleaseDuringCommit(void)
{
    IDCompositionVirtualSurface *Surfaces[24];
    DWORD Result = E_FAIL;
    HANDLE Thread;
    UINT i;

    for (i = 0; i < ARRAYSIZE(Surfaces); i++)
    {
        if ((Surfaces[i] = Create(1200, 1200)))
        {
            ok_hex(Fill(Surfaces[i], 10, 10, 20, 20, 0x305070), S_OK);
            ok_hex(Fill(Surfaces[i], 600, 600, 20, 20, 0x305070), S_OK);
        }
        if (i == ARRAYSIZE(Surfaces) / 2)
            Commit();
    }
    StopCommits = 0;
    Thread = CreateThread(NULL, 0, CommitThread, NULL, 0, NULL);
    ok(Thread != NULL, "Error %lu\n", GetLastError());
    for (i = 0; i < ARRAYSIZE(Surfaces); i++)
    {
        if (Surfaces[i])
            ok(IDCompositionVirtualSurface_Release(Surfaces[i]) == 0, "Surface %u is still referenced\n", i);
    }
    InterlockedExchange(&StopCommits, 1);
    if (Thread)
    {
        WaitForSingleObject(Thread, INFINITE);
        GetExitCodeThread(Thread, &Result);
        ok(Result == S_OK, "Commit returned 0x%08lx\n", Result);
        CloseHandle(Thread);
    }
    Commit();
}

START_TEST(virtual_surface)
{
    WNDCLASSW Class = { 0 };
    HRESULT hr;

    SetProcessDPIAware();
    pCreateDevice = (void *)GetProcAddress(LoadLibraryW(L"dcomp.dll"), "DCompositionCreateDevice");
    pDwmFlush = (void *)GetProcAddress(LoadLibraryW(L"dwmapi.dll"), "DwmFlush");
    ok(pCreateDevice && pDwmFlush, "A function is missing\n");
    if (!pCreateDevice || !pDwmFlush)
        return;
    Class.lpfnWndProc = DefWindowProcW;
    Class.lpszClassName = L"virtual_surface";
    Class.hbrBackground = GetStockObject(WHITE_BRUSH);
    RegisterClassW(&Class);
    Window = CreateWindowExW(WS_EX_TOPMOST, L"virtual_surface", NULL, WS_POPUP | WS_VISIBLE, 40, 40, WINDOW_SIZE, WINDOW_SIZE,
                             NULL, NULL, NULL, NULL);
    ok(Window != NULL, "Error %lu\n", GetLastError());
    RedrawWindow(Window, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ERASENOW | RDW_UPDATENOW);

    hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_WARP, NULL, D3D11_CREATE_DEVICE_BGRA_SUPPORT, NULL, 0, D3D11_SDK_VERSION,
                           &D3dDevice, NULL, &Context);
    ok_hex(hr, S_OK);
    if (FAILED(hr))
        return;
    ok_hex(ID3D11Device_QueryInterface(D3dDevice, &IID_IDXGIDevice, (void **)&DxgiDevice), S_OK);
    hr = pCreateDevice(DxgiDevice, &IID_IDCompositionDevice, (void **)&Device);
    ok_hex(hr, S_OK);
    if (FAILED(hr))
        return;
    ok_hex(IDCompositionDevice_CreateTargetForHwnd(Device, Window, TRUE, &Target), S_OK);
    ok_hex(IDCompositionDevice_CreateVisual(Device, &Visual), S_OK);
    ok_hex(IDCompositionTarget_SetRoot(Target, Visual), S_OK);

    Test_Creation();
    Test_AlphaModes();
    Test_DeviceContext();
    Test_Rectangles();
    Test_DrawState();
    Test_Updates();
    Test_FullRedraw();
    Test_Memory();
    Test_ReleaseOrder();
    Test_TwoEnds();
    Test_ReleaseDuringCommit();

    IDCompositionVisual_Release(Visual);
    IDCompositionTarget_Release(Target);
    IDCompositionDevice_Release(Device);
    IDXGIDevice_Release(DxgiDevice);
    ID3D11DeviceContext_Release(Context);
    ID3D11Device_Release(D3dDevice);
    DestroyWindow(Window);
}
