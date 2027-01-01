/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Check that enumerating Media Foundation transforms keeps nothing open
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define COBJMACROS
#include <apitest.h>
#include <mfapi.h>
#include <mfidl.h>
#include <leakcheck.h>

static void EnumDecoders(void *Context)
{
    MFT_REGISTER_TYPE_INFO Input = { MFMediaType_Audio, MFAudioFormat_MP3 };
    IMFActivate **List = NULL;
    UINT32 Count = 0, i;
    HRESULT hr;

    hr = MFTEnumEx(MFT_CATEGORY_AUDIO_DECODER, MFT_ENUM_FLAG_SYNCMFT | MFT_ENUM_FLAG_SORTANDFILTER, &Input, NULL, &List, &Count);
    ok(hr == S_OK, "got 0x%08lx\n", hr);
    ok(Count > 0, "no decoder\n");
    for (i = 0; i < Count; i++)
        IMFActivate_Release(List[i]);
    CoTaskMemFree(List);
}

START_TEST(TransformEnumLeak)
{
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    ok(MFStartup(MF_VERSION, MFSTARTUP_FULL) == S_OK, "MFStartup failed\n");
    ok_no_leak(EnumDecoders, NULL);
    MFShutdown();
    CoUninitialize();
}
