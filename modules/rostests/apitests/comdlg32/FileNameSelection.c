/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests which part of the proposed file name the item dialogs select
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>

#define COBJMACROS
#include <windows.h>
#include <shobjidl.h>

#define SHOWN_NAME L"shown.lntsel"

static IFileDialog *g_dialog;
static PCWSTR g_name;
static BOOL g_checked;

static BOOL CALLBACK find_name(HWND hwnd, LPARAM param)
{
    WCHAR text[MAX_PATH];

    if (!GetClassNameW(hwnd, text, ARRAYSIZE(text)) || lstrcmpiW(text, L"Edit") || !IsWindowVisible(hwnd))
        return TRUE;
    SendMessageW(hwnd, WM_GETTEXT, ARRAYSIZE(text), (LPARAM)text);
    if (wcscmp(text, g_name))
        return TRUE;
    *(HWND *)param = hwnd;
    return FALSE;
}

static void check_dialog(HWND dialog)
{
    DWORD first = MAXDWORD, last = MAXDWORD;
    WCHAR text[MAX_PATH];
    HWND edit = NULL;

    EnumChildWindows(dialog, find_name, (LPARAM)&edit);
    ok(edit != NULL, "\"%ls\": no file name box holds it\n", g_name);
    if (!edit)
        return;
    ok(GetFocus() == edit, "\"%ls\": the focus is on %p, not on the file name box %p\n", g_name, GetFocus(), edit);
    SendMessageW(edit, EM_GETSEL, (WPARAM)&first, (LPARAM)&last);
    ok(first == 0 && last == wcslen(g_name), "\"%ls\": selected %lu to %lu\n", g_name, first, last);

    SendMessageW(edit, WM_CHAR, L'q', 1);
    SendMessageW(edit, WM_GETTEXT, ARRAYSIZE(text), (LPARAM)text);
    ok(!wcscmp(text, L"q"), "\"%ls\": typing a letter gave \"%ls\"\n", g_name, text);

    ok_hex(IFileDialog_SetFileName(g_dialog, SHOWN_NAME), S_OK);
    SendMessageW(edit, WM_GETTEXT, ARRAYSIZE(text), (LPARAM)text);
    ok_wstr(text, SHOWN_NAME);
    SendMessageW(edit, EM_GETSEL, (WPARAM)&first, (LPARAM)&last);
    trace("SetFileName while shown selects %lu to %lu of %u\n", first, last, (UINT)wcslen(SHOWN_NAME));
}

static LRESULT CALLBACK owner_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_ENTERIDLE && wParam == MSGF_DIALOGBOX && !g_checked)
    {
        g_checked = TRUE;
        check_dialog((HWND)lParam);
        PostMessageW((HWND)lParam, WM_COMMAND, IDCANCEL, 0);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

static void test_selection(HWND owner, REFCLSID clsid, FILEOPENDIALOGOPTIONS options, PCWSTR name)
{
    FILEOPENDIALOGOPTIONS defaults;
    HRESULT hr;

    hr = CoCreateInstance(clsid, NULL, CLSCTX_INPROC_SERVER, &IID_IFileDialog, (void **)&g_dialog);
    ok_hex(hr, S_OK);
    if (FAILED(hr))
        return;
    ok_hex(IFileDialog_GetOptions(g_dialog, &defaults), S_OK);
    ok_hex(IFileDialog_SetOptions(g_dialog, defaults | options), S_OK);
    ok_hex(IFileDialog_SetFileName(g_dialog, name), S_OK);
    g_name = name;
    g_checked = FALSE;
    ok_hex(IFileDialog_Show(g_dialog, owner), HRESULT_FROM_WIN32(ERROR_CANCELLED));
    ok(g_checked, "\"%ls\": the dialog never became idle\n", name);
    IFileDialog_Release(g_dialog);
}

START_TEST(FileNameSelection)
{
    WNDCLASSW wc = { 0 };
    HWND owner;
    HRESULT hr;

    hr = CoInitialize(NULL);
    ok(SUCCEEDED(hr), "CoInitialize returned 0x%08lx\n", hr);
    wc.lpfnWndProc = owner_proc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = L"FileNameSelectionOwner";
    ok(RegisterClassW(&wc) != 0, "RegisterClassW failed: %lu\n", GetLastError());
    owner = CreateWindowW(wc.lpszClassName, L"FileNameSelection", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                          CW_USEDEFAULT, CW_USEDEFAULT, 320, 200, NULL, NULL, wc.hInstance, NULL);
    ok(owner != NULL, "CreateWindowW failed: %lu\n", GetLastError());
    SetForegroundWindow(owner);

    test_selection(owner, &CLSID_FileSaveDialog, 0, L"Passwords.lntsel");
    test_selection(owner, &CLSID_FileSaveDialog, 0, L"two.dots.lntsel");
    test_selection(owner, &CLSID_FileSaveDialog, 0, L"plain");
    test_selection(owner, &CLSID_FileOpenDialog, 0, L"Passwords.lntsel");
    test_selection(owner, &CLSID_FileOpenDialog, 0, L"plain");
    test_selection(owner, &CLSID_FileOpenDialog, FOS_PICKFOLDERS, L"folder.lntsel");

    DestroyWindow(owner);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    CoUninitialize();
}
