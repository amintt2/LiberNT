/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for window attributes and the retired frame functions of dwmapi
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <dwmapi.h>

#define COLORIZATION_VALUES 7

static HRESULT (WINAPI *pDwmpGetColorizationParameters)(DWORD *);

static void Test_WindowPolicies(HWND Window)
{
    DWORD Value;

    for (Value = DWMFLIP3D_DEFAULT; Value < DWMFLIP3D_LAST; Value++)
        ok_hex(DwmSetWindowAttribute(Window, DWMWA_FLIP3D_POLICY, &Value, sizeof(Value)), S_OK);
    ok_hex(DwmSetWindowAttribute(Window, DWMWA_FLIP3D_POLICY, &Value, sizeof(Value)), E_INVALIDARG);

    for (Value = DWMNCRP_USEWINDOWSTYLE; Value < DWMNCRP_LAST; Value++)
        ok_hex(DwmSetWindowAttribute(Window, DWMWA_NCRENDERING_POLICY, &Value, sizeof(Value)), S_OK);
    ok_hex(DwmSetWindowAttribute(Window, DWMWA_NCRENDERING_POLICY, &Value, sizeof(Value)), E_INVALIDARG);

    Value = DWMFLIP3D_DEFAULT;
    ok_hex(DwmSetWindowAttribute(NULL, DWMWA_FLIP3D_POLICY, &Value, sizeof(Value)), E_HANDLE);
    ok_hex(DwmSetWindowAttribute(Window, DWMWA_FLIP3D_POLICY, NULL, sizeof(Value)), E_INVALIDARG);
    ok_hex(DwmSetWindowAttribute(Window, DWMWA_FLIP3D_POLICY, &Value, sizeof(Value) - 1), E_INVALIDARG);
}

static void Test_Transport(void)
{
    BOOL Remoting = 0xdead, Connected = 0xdead;
    DWORD Generation = 0;

    ok_hex(DwmGetTransportAttributes(NULL, &Connected, &Generation), E_INVALIDARG);
    ok_hex(DwmGetTransportAttributes(&Remoting, NULL, &Generation), E_INVALIDARG);
    ok_hex(DwmGetTransportAttributes(&Remoting, &Connected, NULL), E_INVALIDARG);
    ok_int(Remoting, 0xdead);
    ok_int(Connected, 0xdead);

    ok_hex(DwmGetTransportAttributes(&Remoting, &Connected, &Generation), S_OK);
    ok_int(Remoting, GetSystemMetrics(SM_REMOTESESSION) != 0);
    ok_int(Connected, TRUE);
}

static void Test_RetiredFunctions(HWND Window)
{
    DWM_PRESENT_PARAMETERS Parameters = { sizeof(Parameters) };
    BOOL Before, After;

    ok_hex(DwmSetDxFrameDuration(Window, 1), E_NOTIMPL);
    ok_hex(DwmModifyPreviousDxFrameDuration(Window, 1, FALSE), E_NOTIMPL);
    ok_hex(DwmSetPresentParameters(Window, &Parameters), E_NOTIMPL);

    ok_hex(DwmIsCompositionEnabled(&Before), S_OK);
    ok_hex(DwmEnableComposition(DWM_EC_DISABLECOMPOSITION), S_OK);
    ok_hex(DwmIsCompositionEnabled(&After), S_OK);
    ok_int(After, Before);
    ok_hex(DwmEnableComposition(DWM_EC_ENABLECOMPOSITION), S_OK);

    ok_hex(DwmGetUnmetTabRequirements(Window, NULL), E_INVALIDARG);
}

static void Test_ColorizationParameters(void)
{
    static const WCHAR Path[] = L"Software\\Microsoft\\Windows\\DWM";
    static const WCHAR Name[] = L"ColorizationColor";
    DWORD Values[COLORIZATION_VALUES + 1], Again[COLORIZATION_VALUES + 1];
    DWORD Color, Saved = 0, Size = sizeof(Saved), Type = REG_NONE;
    LSTATUS SavedStatus, Status;
    HKEY Key;

    if (pDwmpGetColorizationParameters == NULL)
    {
        skip("DwmpGetColorizationParameters is missing\n");
        return;
    }

    ok_hex(pDwmpGetColorizationParameters(NULL), E_INVALIDARG);

    memset(Values, 0xcc, sizeof(Values));
    ok_hex(pDwmpGetColorizationParameters(Values), S_OK);
    ok(Values[0] != 0 && Values[0] != 0xcccccccc, "The color is %08lx\n", Values[0]);
    ok_hex(Values[COLORIZATION_VALUES], 0xcccccccc);

    Status = RegCreateKeyExW(HKEY_CURRENT_USER, Path, 0, NULL, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, NULL, &Key, NULL);
    ok_long(Status, ERROR_SUCCESS);
    if (Status != ERROR_SUCCESS)
        return;
    SavedStatus = RegQueryValueExW(Key, Name, NULL, &Type, (BYTE *)&Saved, &Size);
    if (SavedStatus != ERROR_FILE_NOT_FOUND && (SavedStatus != ERROR_SUCCESS || Type != REG_DWORD))
    {
        skip("The color cannot be saved: %ld\n", SavedStatus);
        RegCloseKey(Key);
        return;
    }

    Color = Values[0] ^ 0x00FFFFFF;
    ok_long(RegSetValueExW(Key, Name, 0, REG_DWORD, (const BYTE *)&Color, sizeof(Color)), ERROR_SUCCESS);
    ok_hex(pDwmpGetColorizationParameters(Again), S_OK);
    ok_hex(Again[0], Color);
    ok(memcmp(&Again[1], &Values[1], (COLORIZATION_VALUES - 1) * sizeof(DWORD)) == 0, "Other values changed\n");

    if (SavedStatus == ERROR_SUCCESS)
        Status = RegSetValueExW(Key, Name, 0, REG_DWORD, (const BYTE *)&Saved, sizeof(Saved));
    else
        Status = RegDeleteValueW(Key, Name);
    ok_long(Status, ERROR_SUCCESS);
    RegCloseKey(Key);
}

START_TEST(Attributes)
{
    HWND Window = CreateWindowW(L"static", L"dwmapi", WS_OVERLAPPEDWINDOW, 0, 0, 200, 200, NULL, NULL, NULL, NULL);

    pDwmpGetColorizationParameters = (void *)GetProcAddress(GetModuleHandleW(L"dwmapi.dll"), MAKEINTRESOURCEA(127));
    ok(Window != NULL, "No window: %lu\n", GetLastError());
    if (Window == NULL)
        return;

    Test_WindowPolicies(Window);
    Test_Transport();
    Test_RetiredFunctions(Window);
    Test_ColorizationParameters();
    DestroyWindow(Window);
}
