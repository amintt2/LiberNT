/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Tests that copies past the edge of a mip level leave the other levels alone
 * COPYRIGHT:   Copyright 2026 amintt2
 */

#include <stdio.h>
#include <d3d11.h>
#include <libernt/d3d11guard.h>
#include <wine/test.h>

#define SIZE 64u
#define LEVELS 7u
#define NEW_BYTE 0xee

struct BOUNDS_CASE
{
    UINT Level, X, Y;
    BOOL HasBox;
    D3D11_BOX Box;
    BOOL Inside;
};

static ID3D11Texture2D *CreateTexture(ID3D11Device *Device, DXGI_FORMAT Format, UINT Levels, D3D11_USAGE Usage, const BYTE *Fill)
{
    static BYTE Data[LEVELS][SIZE * SIZE * 4];
    D3D11_TEXTURE2D_DESC Desc = { SIZE, SIZE, Levels, 1, Format, { 1 }, Usage };
    D3D11_SUBRESOURCE_DATA Initial[LEVELS] = {};
    ID3D11Texture2D *Texture = NULL;
    HRESULT hr;
    UINT Level;

    Desc.BindFlags = Usage == D3D11_USAGE_DEFAULT ? D3D11_BIND_SHADER_RESOURCE : 0;
    Desc.CPUAccessFlags = Usage == D3D11_USAGE_STAGING ? D3D11_CPU_ACCESS_READ : 0;
    for (Level = 0; Fill && Level < Levels; Level++)
    {
        memset(Data[Level], Fill[Level], sizeof(Data[Level]));
        Initial[Level].pSysMem = Data[Level];
        Initial[Level].SysMemPitch = SIZE * 4;
    }
    hr = Device->CreateTexture2D(&Desc, Fill ? Initial : NULL, &Texture);
    ok(hr == S_OK, "format %u, %u levels, usage %u: %#lx\n", Format, Levels, Usage, hr);
    return Texture;
}

static BOOL CreateDevice(ID3D11Device **Device, ID3D11DeviceContext **Context)
{
    HRESULT hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, Device, NULL, Context);

    ok(hr == S_OK, "D3D11CreateDevice returned %#lx\n", hr);
    return hr == S_OK;
}

static void TestCopies(DXGI_FORMAT Format, UINT Edge, UINT Block)
{
    static const BYTE Old[LEVELS] = { 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16 }, New[1] = { NEW_BYTE };
    static const BOUNDS_CASE Cases[] =
    {
        { 0, 0, 0, FALSE, {}, TRUE },
        { 1, 0, 0, TRUE, { 0, 0, 0, 32, 32, 1 }, TRUE },
        { 1, 16, 16, TRUE, { 0, 0, 0, 16, 16, 1 }, TRUE },
        { 6, 0, 0, TRUE, { 0, 0, 0, 1, 1, 1 }, TRUE },
        { 1, 0, 0, FALSE, {}, FALSE },
        { 2, 0, 0, FALSE, {}, FALSE },
        { 1, 0, 0, TRUE, { 0, 0, 0, 32, 64, 1 }, FALSE },
        { 1, 0, 0, TRUE, { 0, 0, 0, 64, 32, 1 }, FALSE },
        { 1, 20, 0, TRUE, { 0, 0, 0, 16, 16, 1 }, FALSE },
        { 1, 0, 20, TRUE, { 0, 0, 0, 16, 16, 1 }, FALSE },
        { 1, 0xfffffff0, 0, TRUE, { 0, 0, 0, 32, 32, 1 }, FALSE },
    };
    ID3D11DeviceContext *Context;
    ID3D11Device *Device;
    UINT Index, Level, X, Y;

    for (Index = 0; Index < ARRAYSIZE(Cases) && CreateDevice(&Device, &Context); Index++)
    {
        const BOUNDS_CASE &Case = Cases[Index];
        ID3D11Texture2D *Source = CreateTexture(Device, Format, 1, D3D11_USAGE_DEFAULT, New);
        ID3D11Texture2D *Texture = CreateTexture(Device, Format, LEVELS, D3D11_USAGE_DEFAULT, Old);
        ID3D11Texture2D *Staging = CreateTexture(Device, Format, LEVELS, D3D11_USAGE_STAGING, NULL);
        D3D11_BOX Box = Case.Box;

        Box.right = (Box.right + Edge - 1) / Edge * Edge;
        Box.bottom = (Box.bottom + Edge - 1) / Edge * Edge;
        if (Source && Texture && Staging)
        {
            Context->CopySubresourceRegion(Texture, Case.Level, Case.X, Case.Y, 0, Source, 0, Case.HasBox ? &Box : NULL);
            Context->CopyResource(Staging, Texture);
        }
        for (Level = 0; Source && Texture && Staging && Level < LEVELS; Level++)
        {
            const UINT Rows = (max(1u, SIZE >> Level) + Edge - 1) / Edge, Bytes = Rows * Block;
            D3D11_MAPPED_SUBRESOURCE Map = {};
            UINT Changed = 0, Strange = 0;
            HRESULT hr = Context->Map(Staging, Level, D3D11_MAP_READ, 0, &Map);

            if (!Case.Inside && hr == DXGI_ERROR_DEVICE_REMOVED && FAILED(Device->GetDeviceRemovedReason()))
            {
                trace("format %u, case %u: the device was removed\n", Format, Index);
                break;
            }
            ok(hr == S_OK, "format %u, case %u: map of level %u: %#lx\n", Format, Index, Level, hr);
            if (!Map.pData)
                continue;
            for (Y = 0; Y < Rows; Y++)
            {
                for (X = 0; X < Bytes; X++)
                {
                    const BYTE Value = static_cast<const BYTE *>(Map.pData)[Y * Map.RowPitch + X];

                    Changed += Value == NEW_BYTE;
                    Strange += Value != NEW_BYTE && Value != Old[Level];
                }
            }
            Context->Unmap(Staging, Level);
            if (Level != Case.Level)
                ok(!Changed && !Strange, "format %u, case %u: %u bytes of level %u changed\n", Format, Index, Changed + Strange, Level);
            else if (Case.Inside)
            {
                const UINT Width = Case.HasBox ? Box.right : SIZE, Height = Case.HasBox ? Box.bottom : SIZE;
                const UINT Wanted = Width / Edge * Block * (Height / Edge);

                ok(Changed == Wanted && !Strange, "format %u, case %u: %u of %u bytes copied\n", Format, Index, Changed, Wanted);
            }
        }
        if (Staging)
            Staging->Release();
        if (Texture)
            Texture->Release();
        if (Source)
            Source->Release();
        Context->Release();
        Device->Release();
    }
}

static void TestGuardedCopies(ID3D11Device *Device, ID3D11DeviceContext *Context)
{
    static const BYTE Old[1] = { 0x10 }, New[1] = { NEW_BYTE };
    static const struct
    {
        UINT X, Y, Z;
        BOOL HasBox;
        D3D11_BOX Box;
        UINT Pixels;
    } Cases[] =
    {
        { 0, 0, 0, FALSE, {}, 32 * 32 },
        { 0, 0, 0, TRUE, { 0, 0, 0, 24, 24, 1 }, 8 * 8 },
        { 8, 8, 0, TRUE, { 0, 0, 0, 16, 16, 1 }, 8 * 8 },
        { 0, 0, 0, TRUE, { 32, 0, 0, SIZE * 4, 64, 1 }, 0 },
        { 0, 0, 0, TRUE, { 0, 32, 0, 64, SIZE * 4, 1 }, 0 },
        { 0, 0, 0, TRUE, { 0, 0, 1, 32, 32, 2 }, 0 },
        { 0, 0, 0, TRUE, { 0, 0, 0, 32, 32, 2 }, 0 },
        { 0, 0, 1, TRUE, { 0, 0, 0, 32, 32, 1 }, 0 },
        { 0xfffffff0, 0, 0, TRUE, { 0, 0, 0, 48, 48, 1 }, 0 },
        { 0, 0xfffffff0, 0, TRUE, { 0, 0, 0, 48, 48, 1 }, 0 },
    };
    const RECT Guard = { 16, 16, 48, 48 };
    ILiberNTGuardedDevice *Guarded = NULL;
    ID3D11Texture2D *Source;
    UINT Index, X, Y;

    if (FAILED(Device->QueryInterface(IID_ILiberNTGuardedDevice, reinterpret_cast<void **>(&Guarded))))
    {
        skip("the device has no guard rectangles\n");
        return;
    }
    Source = CreateTexture(Device, DXGI_FORMAT_R8G8B8A8_UNORM, 1, D3D11_USAGE_DEFAULT, New);
    for (Index = 0; Source && Index < ARRAYSIZE(Cases); Index++)
    {
        ID3D11Texture2D *Texture = CreateTexture(Device, DXGI_FORMAT_R8G8B8A8_UNORM, 1, D3D11_USAGE_DEFAULT, Old);
        ID3D11Texture2D *Staging = CreateTexture(Device, DXGI_FORMAT_R8G8B8A8_UNORM, 1, D3D11_USAGE_STAGING, NULL);
        D3D11_MAPPED_SUBRESOURCE Map = {};
        UINT Changed = 0, Strange = 0;
        HRESULT hr;

        if (Texture && Staging)
        {
            hr = Guarded->SetGuardRect(Texture, &Guard);
            ok(hr == S_OK, "case %u: SetGuardRect: %#lx\n", Index, hr);
            Context->CopySubresourceRegion(Texture, 0, Cases[Index].X, Cases[Index].Y, Cases[Index].Z, Source, 0,
                                           Cases[Index].HasBox ? &Cases[Index].Box : NULL);
            Guarded->SetGuardRect(Texture, NULL);
            Context->CopyResource(Staging, Texture);
            hr = Context->Map(Staging, 0, D3D11_MAP_READ, 0, &Map);
            ok(hr == S_OK, "case %u: map: %#lx\n", Index, hr);
        }
        for (Y = 0; Map.pData && Y < SIZE; Y++)
        {
            for (X = 0; X < SIZE * 4; X++)
            {
                const BYTE Value = static_cast<const BYTE *>(Map.pData)[Y * Map.RowPitch + X];
                const BOOL Inside = X / 4 >= 16 && X / 4 < 48 && Y >= 16 && Y < 48;

                Changed += Value == NEW_BYTE && Inside;
                Strange += Value != Old[0] && !(Value == NEW_BYTE && Inside);
            }
        }
        if (Map.pData)
        {
            ok(Changed == Cases[Index].Pixels * 4, "guard, case %u: %u of %u bytes copied\n", Index, Changed,
               Cases[Index].Pixels * 4);
            ok(!Strange, "guard, case %u: %u wrong bytes\n", Index, Strange);
            Context->Unmap(Staging, 0);
        }
        if (Staging)
            Staging->Release();
        if (Texture)
            Texture->Release();
    }
    if (Source)
        Source->Release();
    Guarded->Release();
}

START_TEST(copy_bounds)
{
    ID3D11DeviceContext *Context = NULL;
    ID3D11Device *Device = NULL;

    TestCopies(DXGI_FORMAT_R8G8B8A8_UNORM, 1, 4);
    TestCopies(DXGI_FORMAT_BC1_UNORM, 4, 8);
    if (!CreateDevice(&Device, &Context))
        return;
    TestGuardedCopies(Device, Context);
    Context->Release();
    Device->Release();
}
