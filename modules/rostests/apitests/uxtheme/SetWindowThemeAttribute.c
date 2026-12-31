/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for SetWindowThemeAttribute
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <windows.h>
#include <uxtheme.h>
#include <vssym32.h>

START_TEST(SetWindowThemeAttribute)
{
    WTA_OPTIONS Options = {WTNCA_NODRAWCAPTION | WTNCA_NODRAWICON, WTNCA_NODRAWCAPTION | WTNCA_NODRAWICON};
    HWND Window = CreateWindowW(L"static", L"attribute", WS_OVERLAPPEDWINDOW, 0, 0, 200, 100, NULL, NULL, NULL, NULL);
    HRESULT hr;

    ok(Window != NULL, "No window: %lu\n", GetLastError());

    hr = SetWindowThemeAttribute(Window, WTA_NONCLIENT, &Options, sizeof(Options));
    ok(hr == S_OK, "Got 0x%08lx\n", hr);
    hr = SetWindowThemeAttribute(Window, WTA_NONCLIENT, &Options, sizeof(Options));
    ok(hr == S_OK, "Got 0x%08lx\n", hr);
    Options.dwFlags = 0;
    hr = SetWindowThemeAttribute(Window, WTA_NONCLIENT, &Options, sizeof(Options));
    ok(hr == S_OK, "Got 0x%08lx\n", hr);
    Options.dwMask = 0;
    hr = SetWindowThemeAttribute(Window, WTA_NONCLIENT, &Options, sizeof(Options));
    ok(hr == S_OK, "Got 0x%08lx\n", hr);

    hr = SetWindowThemeAttribute(NULL, WTA_NONCLIENT, &Options, sizeof(Options));
    ok(FAILED(hr), "Got 0x%08lx\n", hr);
    hr = SetWindowThemeAttribute(Window, WTA_NONCLIENT, NULL, sizeof(Options));
    ok(FAILED(hr), "Got 0x%08lx\n", hr);
    hr = SetWindowThemeAttribute(Window, WTA_NONCLIENT, &Options, sizeof(Options) - 1);
    ok(FAILED(hr), "Got 0x%08lx\n", hr);
    hr = SetWindowThemeAttribute(Window, 0, &Options, sizeof(Options));
    ok(FAILED(hr), "Got 0x%08lx\n", hr);

    DestroyWindow(Window);
}
