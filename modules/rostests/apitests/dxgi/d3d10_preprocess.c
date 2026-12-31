/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     D3D10PreprocessShader expands macros and reports errors
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>

#define COBJMACROS
#include <d3dcommon.h>

typedef HRESULT (WINAPI *PREPROCESS)(LPCSTR, SIZE_T, LPCSTR, const D3D_SHADER_MACRO *, ID3DInclude *, ID3DBlob **, ID3DBlob **);

START_TEST(d3d10_preprocess)
{
    static const char Source[] = "#ifdef PART\nfloat first = VALUE;\n#else\nfloat second;\n#endif\n";
    static const char Broken[] = "#include \"nothing.fxh\"\n";
    static const D3D_SHADER_MACRO Macros[] = { { "PART", "1" }, { "VALUE", "42" }, { NULL, NULL } };
    HMODULE Module = LoadLibraryW(L"d3d10.dll");
    ID3DBlob *Text = NULL, *Errors = NULL;
    PREPROCESS Preprocess;
    HRESULT hr;

    ok(Module != NULL, "d3d10.dll failed to load, error %lu\n", GetLastError());
    if (!Module)
        return;
    Preprocess = (PREPROCESS)GetProcAddress(Module, "D3D10PreprocessShader");
    ok(Preprocess != NULL, "D3D10PreprocessShader is missing\n");
    if (!Preprocess)
        return;

    hr = Preprocess(Source, strlen(Source), NULL, Macros, NULL, &Text, NULL);
    ok(hr == S_OK && Text, "D3D10PreprocessShader returned %#lx\n", hr);
    if (hr == S_OK && Text)
    {
        const char *String = ID3D10Blob_GetBufferPointer(Text);

        ok(strstr(String, "first") && strstr(String, "42"), "text %s\n", String);
        ok(!strstr(String, "second") && !strstr(String, "VALUE"), "text %s\n", String);
        ID3D10Blob_Release(Text);
    }

    hr = Preprocess(Broken, strlen(Broken), NULL, NULL, NULL, &Text, &Errors);
    ok(FAILED(hr), "a missing include file: %#lx\n", hr);
    ok(Errors != NULL, "no message for a missing include file\n");
    if (Errors)
        ID3D10Blob_Release(Errors);
}
