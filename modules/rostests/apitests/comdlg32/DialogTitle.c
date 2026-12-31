/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests the default and custom titles of the item dialogs
 * COPYRIGHT:   Copyright 2026 mikuta0407 <mikuta0407@mikuta0407.net>
 */

#include <apitest.h>

#define COBJMACROS
#include <windows.h>
#include <commdlg.h>
#include <shobjidl.h>

static HHOOK g_hook;
static WCHAR g_title[128];
static UINT g_activations;
static IFileDialog *g_retitle;

static LRESULT CALLBACK cbt_proc(int code, WPARAM wParam, LPARAM lParam)
{
    if (code == HCBT_ACTIVATE)
    {
        HWND hwnd = (HWND)wParam;
        WCHAR name[16];

        if (GetClassNameW(hwnd, name, ARRAYSIZE(name)) && !wcscmp(name, L"#32770") && GetDlgItem(hwnd, IDOK))
        {
            g_activations++;
            if (g_retitle)
            {
                ok_hex(IFileDialog_SetTitle(g_retitle, L"Shown"), S_OK);
                GetWindowTextW(hwnd, g_title, ARRAYSIZE(g_title));
                ok_wstr(g_title, L"Shown");
                ok_hex(IFileDialog_SetTitle(g_retitle, L""), S_OK);
                g_retitle = NULL;
            }
            GetWindowTextW(hwnd, g_title, ARRAYSIZE(g_title));
            PostMessageW(hwnd, WM_COMMAND, IDCANCEL, 0);
        }
    }
    return CallNextHookEx(g_hook, code, wParam, lParam);
}

static UINT_PTR CALLBACK hook_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    return 0;
}

static void classic_title(BOOL save, PWSTR title, UINT size)
{
    WCHAR file[MAX_PATH] = L"";
    OPENFILENAMEW ofn = { sizeof(ofn) };

    ofn.lpstrFile = file;
    ofn.nMaxFile = ARRAYSIZE(file);
    ofn.Flags = OFN_EXPLORER | OFN_ENABLEHOOK;
    ofn.lpfnHook = hook_proc;
    g_activations = 0;
    g_title[0] = 0;
    ok_int(save ? GetSaveFileNameW(&ofn) : GetOpenFileNameW(&ofn), FALSE);
    ok(g_activations != 0, "The classic dialog was never activated\n");
    lstrcpynW(title, g_title, size);
}

static void item_title(REFCLSID clsid, PCWSTR const *titles, UINT count, FILEOPENDIALOGOPTIONS options, BOOL retitle,
                       PWSTR title, UINT size)
{
    FILEOPENDIALOGOPTIONS defaults;
    IFileDialog *dialog;
    HRESULT hr;
    UINT i;

    hr = CoCreateInstance(clsid, NULL, CLSCTX_INPROC_SERVER, &IID_IFileDialog, (void **)&dialog);
    ok(hr == S_OK, "CoCreateInstance returned 0x%08lx\n", hr);
    title[0] = 0;
    if (FAILED(hr))
        return;
    for (i = 0; i < count; i++)
        ok_hex(IFileDialog_SetTitle(dialog, titles[i]), S_OK);
    if (options)
    {
        ok_hex(IFileDialog_GetOptions(dialog, &defaults), S_OK);
        ok_hex(IFileDialog_SetOptions(dialog, defaults | options), S_OK);
    }
    g_activations = 0;
    g_title[0] = 0;
    g_retitle = retitle ? dialog : NULL;
    hr = IFileDialog_Show(dialog, NULL);
    ok(hr == HRESULT_FROM_WIN32(ERROR_CANCELLED), "Show returned 0x%08lx\n", hr);
    ok(g_activations != 0, "The item dialog was never activated\n");
    g_retitle = NULL;
    lstrcpynW(title, g_title, size);
    IFileDialog_Release(dialog);
}

static void test_titles(REFCLSID clsid, FILEOPENDIALOGOPTIONS options, PCWSTR expected)
{
    static const PCWSTR empty[] = { L"" }, null[] = { NULL }, custom[] = { L"Custom" }, reset[] = { L"Custom", L"" };
    WCHAR title[128];

    item_title(clsid, empty, ARRAYSIZE(empty), options, FALSE, title, ARRAYSIZE(title));
    ok(!wcscmp(title, expected), "Empty title: got \"%ls\", expected \"%ls\"\n", title, expected);
    item_title(clsid, null, ARRAYSIZE(null), options, FALSE, title, ARRAYSIZE(title));
    ok(!wcscmp(title, expected), "NULL title: got \"%ls\", expected \"%ls\"\n", title, expected);
    item_title(clsid, reset, ARRAYSIZE(reset), options, FALSE, title, ARRAYSIZE(title));
    ok(!wcscmp(title, expected), "Reset title: got \"%ls\", expected \"%ls\"\n", title, expected);
    item_title(clsid, NULL, 0, options, TRUE, title, ARRAYSIZE(title));
    ok(!wcscmp(title, expected), "Title reset while shown: got \"%ls\", expected \"%ls\"\n", title, expected);
    item_title(clsid, custom, ARRAYSIZE(custom), options, FALSE, title, ARRAYSIZE(title));
    ok(!wcscmp(title, L"Custom"), "Custom title: got \"%ls\"\n", title);
}

START_TEST(DialogTitle)
{
    WCHAR save[128], open[128], folder[128], item[128];
    HRESULT hr;

    hr = CoInitialize(NULL);
    ok(SUCCEEDED(hr), "CoInitialize returned 0x%08lx\n", hr);
    g_hook = SetWindowsHookExW(WH_CBT, cbt_proc, NULL, GetCurrentThreadId());
    ok(g_hook != NULL, "SetWindowsHookExW failed: %lu\n", GetLastError());

    classic_title(TRUE, save, ARRAYSIZE(save));
    item_title(&CLSID_FileSaveDialog, NULL, 0, 0, FALSE, item, ARRAYSIZE(item));
    ok(save[0] && !wcscmp(item, save), "The save dialog is titled \"%ls\", the classic one \"%ls\"\n", item, save);
    classic_title(FALSE, open, ARRAYSIZE(open));
    item_title(&CLSID_FileOpenDialog, NULL, 0, 0, FALSE, item, ARRAYSIZE(item));
    ok(open[0] && !wcscmp(item, open), "The open dialog is titled \"%ls\", the classic one \"%ls\"\n", item, open);
    item_title(&CLSID_FileOpenDialog, NULL, 0, FOS_PICKFOLDERS, FALSE, folder, ARRAYSIZE(folder));
    ok(folder[0] && wcscmp(folder, open), "The folder dialog is titled \"%ls\"\n", folder);
    trace("Default titles: \"%ls\", \"%ls\", \"%ls\"\n", save, open, folder);

    test_titles(&CLSID_FileSaveDialog, 0, save);
    test_titles(&CLSID_FileOpenDialog, 0, open);
    test_titles(&CLSID_FileOpenDialog, FOS_PICKFOLDERS, folder);

    UnhookWindowsHookEx(g_hook);
    CoUninitialize();
}
