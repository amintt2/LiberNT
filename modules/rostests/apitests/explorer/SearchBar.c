/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The search bar of Win+S: place, focus, results, filter, copying and keyboard, read as a screen reader does
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define COBJMACROS
#include <apitest.h>
#include <windows.h>
#include <oleacc.h>
#include <shlobj.h>
#include <shlwapi.h>
#include "../../../../base/shell/explorer/resource.h"

#define BAR_CLASS L"LiberNTSearchBar"
#define ADVANCED_KEY L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced"
/* The copy test replaces what the user has copied. It runs with an empty clipboard, or if this variable is 1 */
#define CLIPBOARD_VARIABLE L"LIBERNT_TEST_CLIPBOARD"
#define HANG_LIMIT_MS 10000

static HMODULE Explorer;
static HWND Bar, Edit;
static WCHAR FileName[64], FileQuery[64], File[MAX_PATH], Link[MAX_PATH];
static BOOL FileOwned, LinkOwned;

static PCWSTR
Text(UINT Id)
{
    static WCHAR Buffers[4][128];
    static UINT Next;
    PWSTR Buffer = Buffers[Next++ % _countof(Buffers)];

    if (!LoadStringW(Explorer, Id, Buffer, 128))
        Buffer[0] = UNICODE_NULL;
    return Buffer;
}

static void
Press(const WORD *Keys, UINT Count)
{
    INPUT Input[8] = { 0 };
    UINT i;

    for (i = 0; i < 2 * Count; i++)
    {
        Input[i].type = INPUT_KEYBOARD;
        Input[i].ki.wVk = i < Count ? Keys[i] : Keys[2 * Count - 1 - i];
        Input[i].ki.dwFlags = i < Count ? 0 : KEYEVENTF_KEYUP;
    }
    ok(SendInput(2 * Count, Input, sizeof(INPUT)) == 2 * Count, "The keys were not sent, error %lu\n", GetLastError());
}

static BOOL
WaitShown(BOOL Shown)
{
    ULONGLONG End = GetTickCount64() + HANG_LIMIT_MS;

    do
    {
        MSG Message;

        while (PeekMessageW(&Message, NULL, 0, 0, PM_REMOVE))
            DispatchMessageW(&Message);
        Bar = FindWindowW(BAR_CLASS, NULL);
        if ((Bar && IsWindowVisible(Bar) && GetForegroundWindow() == Bar) == Shown && (Shown || !Bar || !IsWindowVisible(Bar)))
            return TRUE;
        Sleep(10);
    } while (GetTickCount64() < End);
    return FALSE;
}

static BOOL
Open(WORD Key)
{
    const WORD Keys[] = { VK_LWIN, Key };

    Press(Keys, 2);
    ok(WaitShown(TRUE), "Win+%c did not open the search bar\n", Key);
    Edit = Bar ? FindWindowExW(Bar, NULL, L"EDIT", NULL) : NULL;
    ok(Edit != NULL, "The search bar has no field\n");
    /* The lists are read again behind the first picture */
    if (Bar)
        SendMessageW(Bar, WM_NULL, 0, 0);
    return Edit && IsWindowVisible(Bar);
}

static BOOL
ReadItem(LONG Role, UINT Skip, PWSTR Name, PRECT Rect, PLONG State)
{
    IAccessible *Root = NULL;
    LONG Count = 0, i;
    BOOL Found = FALSE;
    VARIANT Id, Value;
    BSTR String;

    Name[0] = UNICODE_NULL;
    if (AccessibleObjectFromWindow(Bar, OBJID_CLIENT, &IID_IAccessible, (void **)&Root) != S_OK)
        return FALSE;
    IAccessible_get_accChildCount(Root, &Count);
    V_VT(&Id) = VT_I4;
    for (i = 1; i <= Count && !Found; i++)
    {
        V_I4(&Id) = i;
        VariantInit(&Value);
        if (IAccessible_get_accRole(Root, Id, &Value) != S_OK || V_I4(&Value) != Role || Skip--)
            continue;
        Found = TRUE;
        String = NULL;
        if (IAccessible_get_accName(Root, Id, &String) == S_OK && String)
            lstrcpynW(Name, String, MAX_PATH);
        SysFreeString(String);
        if (Rect)
        {
            IAccessible_accLocation(Root, &Rect->left, &Rect->top, &Rect->right, &Rect->bottom, Id);
            Rect->right += Rect->left;
            Rect->bottom += Rect->top;
        }
        if (State && IAccessible_get_accState(Root, Id, &Value) == S_OK)
            *State = V_I4(&Value);
    }
    IAccessible_Release(Root);
    return Found;
}

static BOOL
HasResult(PCWSTR Name)
{
    WCHAR Found[MAX_PATH];
    UINT i;

    for (i = 0; ReadItem(ROLE_SYSTEM_LISTITEM, i, Found, NULL, NULL); i++)
    {
        if (!lstrcmpW(Found, Name))
            return TRUE;
    }
    return FALSE;
}

static void
Type(PCWSTR Query)
{
    SendMessageW(Edit, WM_SETTEXT, 0, (LPARAM)Query);
}

static void
SetAdvanced(PCWSTR Name, DWORD Value)
{
    ok(RegSetKeyValueW(HKEY_CURRENT_USER, ADVANCED_KEY, Name, REG_DWORD, &Value, sizeof(Value)) == ERROR_SUCCESS,
       "%ls was not stored\n", Name);
}

static BOOL
CreateOwned(PCWSTR Path, PBOOL Owned)
{
    HANDLE Handle = CreateFileW(Path, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);

    *Owned = Handle != INVALID_HANDLE_VALUE;
    if (*Owned)
        CloseHandle(Handle);
    return *Owned;
}

static BOOL
CreateRecent(void)
{
    ULONG Number = GetCurrentProcessId() ^ (ULONG)GetTickCount64();
    IShellLinkW *Shell = NULL;
    IPersistFile *Persist = NULL;
    WCHAR Folder[MAX_PATH], LinkName[MAX_PATH];
    BOOL Created = FALSE;

    wsprintfW(FileName, L"LiberNT Rech\u00E9rche %08lx.txt", Number);
    wsprintfW(FileQuery, L"%08lx RECHERCHE", Number);
    wsprintfW(LinkName, L"%s.lnk", FileName);
    if (!GetTempPathW(MAX_PATH, Folder) || !GetLongPathNameW(Folder, Folder, MAX_PATH) || !PathCombineW(File, Folder, FileName) ||
        !CreateOwned(File, &FileOwned) || SHGetFolderPathW(NULL, CSIDL_RECENT | CSIDL_FLAG_CREATE, NULL, 0, Folder) != S_OK ||
        !PathCombineW(Link, Folder, LinkName) || !CreateOwned(Link, &LinkOwned))
    {
        return FALSE;
    }
    if (CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **)&Shell) == S_OK &&
        IShellLinkW_SetPath(Shell, File) == S_OK && IShellLinkW_QueryInterface(Shell, &IID_IPersistFile, (void **)&Persist) == S_OK)
    {
        Created = IPersistFile_Save(Persist, Link, TRUE) == S_OK;
    }
    if (Persist)
        IPersistFile_Release(Persist);
    if (Shell)
        IShellLinkW_Release(Shell);
    return Created;
}

static void
DeleteRecent(void)
{
    if (LinkOwned)
        ok(DeleteFileW(Link), "%ls was not deleted, error %lu\n", Link, GetLastError());
    if (FileOwned)
        ok(DeleteFileW(File), "%ls was not deleted, error %lu\n", File, GetLastError());
}

static void
TestPlace(HWND Before)
{
    MONITORINFO Monitor = { sizeof(Monitor) };
    GUITHREADINFO Info = { sizeof(Info) };
    RECT Rect;

    if (!Open('S'))
        return;
    GetWindowRect(Bar, &Rect);
    GetMonitorInfoW(MonitorFromWindow(Before, MONITOR_DEFAULTTONEAREST), &Monitor);
    ok(abs(Rect.left + Rect.right - Monitor.rcWork.left - Monitor.rcWork.right) <= 1, "The bar %s is not centered on %s\n",
       wine_dbgstr_rect(&Rect), wine_dbgstr_rect(&Monitor.rcWork));
    ok(Rect.top > Monitor.rcWork.top && Rect.top < (Monitor.rcWork.top + Monitor.rcWork.bottom) / 2 && Rect.bottom <= Monitor.rcWork.bottom,
       "The bar is at %s on %s\n", wine_dbgstr_rect(&Rect), wine_dbgstr_rect(&Monitor.rcWork));
    ok(GetGUIThreadInfo(GetWindowThreadProcessId(Bar, NULL), &Info) && Info.hwndFocus == Edit, "The field has no keyboard focus\n");

    Type(L"zzqqxxzzqqxx");
    GetWindowRect(Bar, &Rect);
    ok(Rect.bottom <= Monitor.rcWork.bottom, "Without a result the bar is at %s\n", wine_dbgstr_rect(&Rect));
    ok(!HasResult(L""), "A result without a name is shown\n");
}

static void
TestKeys(HWND Before)
{
    static const WORD Escape[] = { VK_ESCAPE }, Search[] = { VK_LWIN, 'Q' };

    Type(L"abc");
    Press(Escape, 1);
    Sleep(100);
    SendMessageW(Bar, WM_NULL, 0, 0);
    ok(IsWindowVisible(Bar) && !GetWindowTextLengthW(Edit), "The first Escape did not only clear the field\n");
    Press(Escape, 1);
    ok(WaitShown(FALSE), "The second Escape did not close the bar\n");
    ok(GetForegroundWindow() == Before, "The window before the bar did not get the keyboard back\n");
    if (!Open('Q'))
        return;
    Press(Search, 2);
    ok(WaitShown(FALSE), "Win+Q did not close the bar\n");
}

static void
TestCopy(void)
{
    static const WORD Copy[] = { VK_CONTROL, VK_SHIFT, 'C' };
    WCHAR Allowed[2];
    HANDLE Data;
    PCWSTR Path;
    BOOL Owned = FALSE;

    if (CountClipboardFormats() && (GetEnvironmentVariableW(CLIPBOARD_VARIABLE, Allowed, _countof(Allowed)) != 1 || Allowed[0] != L'1'))
    {
        skip("The clipboard is in use. Set LIBERNT_TEST_CLIPBOARD=1 to replace what is in it\n");
        SendMessageW(Bar, WM_CLOSE, 0, 0);
        ok(WaitShown(FALSE), "The bar did not close\n");
        return;
    }
    Press(Copy, 3);
    ok(WaitShown(FALSE), "Copying did not close the bar\n");
    if (!OpenClipboard(NULL))
    {
        ok(FALSE, "The clipboard was not opened, error %lu\n", GetLastError());
        return;
    }
    Data = GetClipboardData(CF_UNICODETEXT);
    Path = Data ? GlobalLock(Data) : NULL;
    if (Path)
    {
        Owned = !lstrcmpiW(Path, File);
        ok(Owned, "The copied text is not %ls\n", File);
        GlobalUnlock(Data);
    }
    else
    {
        ok(FALSE, "Nothing was copied\n");
    }
    if (Owned)
        EmptyClipboard();
    CloseClipboard();
}

static void
TestResults(void)
{
    static const WORD Tab[] = { VK_TAB };
    WCHAR Name[MAX_PATH], Filter[MAX_PATH];
    LONG State = 0;
    UINT i;

    if (!Open('S'))
        return;
    Type(L"12*3");
    ok(ReadItem(ROLE_SYSTEM_LISTITEM, 0, Name, NULL, &State) && !lstrcmpW(Name, L"36"), "12*3 gave %ls\n", Name);
    ok(State & STATE_SYSTEM_SELECTED, "The first result is not selected, state %#lx\n", State);

    Type(FileQuery);
    ok(HasResult(FileName), "A recent file was not found by two words without accents\n");
    ok(ReadItem(ROLE_SYSTEM_PUSHBUTTON, 0, Filter, NULL, NULL) && !lstrcmpW(Filter, Text(IDS_SB_ALL)), "The filter is %ls\n", Filter);
    Press(Tab, 1);
    Sleep(100);
    SendMessageW(Bar, WM_NULL, 0, 0);
    ok(ReadItem(ROLE_SYSTEM_PUSHBUTTON, 0, Filter, NULL, NULL) && !lstrcmpW(Filter, Text(IDS_SM2_APPS)), "After Tab the filter is %ls\n", Filter);
    ok(!HasResult(FileName), "A file is shown among the apps\n");
    for (i = 0; i < 3; i++)
        Press(Tab, 1);
    Sleep(100);
    SendMessageW(Bar, WM_NULL, 0, 0);
    ok(HasResult(FileName), "The filter does not come back to all results\n");

    TestCopy();
}

static void
TestSettings(void)
{
    static const struct { UINT Title; PCWSTR Query; } Cases[] =
    {
        { 123, NULL }, { 138, NULL }, { 123, L"screen dpi" }, { 124, L"mute" },
    };
    HMODULE Settings;
    WCHAR Path[MAX_PATH], Title[128];
    UINT i;

    GetWindowsDirectoryW(Path, MAX_PATH);
    PathAppendW(Path, L"ImmersiveControlPanel\\SystemSettings.exe");
    Settings = LoadLibraryExW(Path, NULL, LOAD_LIBRARY_AS_DATAFILE);
    ok(Settings && FindResourceW(Settings, L"SEARCHLIST", (PCWSTR)RT_RCDATA), "Settings has no list for the search\n");
    if (Settings && Open('S'))
    {
        for (i = 0; i < _countof(Cases); i++)
        {
            ok(LoadStringW(Settings, Cases[i].Title, Title, _countof(Title)), "Title %u is missing\n", Cases[i].Title);
            Type(Cases[i].Query ? Cases[i].Query : Title);
            ok(HasResult(Title), "%ls does not find %ls\n", Cases[i].Query ? Cases[i].Query : Title, Title);
        }
        SendMessageW(Bar, WM_CLOSE, 0, 0);
        ok(WaitShown(FALSE), "The bar did not close\n");
    }
    FreeLibrary(Settings);
}

static void
TestPrivacy(void)
{
    static const WORD Search[] = { VK_LWIN, 'S' };

    SetAdvanced(L"Start_TrackDocs", 0);
    if (Open('S'))
    {
        Type(FileQuery);
        ok(!HasResult(FileName), "A recent file is found although they are turned off\n");
        Press(Search, 2);
        ok(WaitShown(FALSE), "Win+S did not close the bar\n");
    }
    SetAdvanced(L"Start_TrackDocs", 1);
}

START_TEST(SearchBar)
{
    DWORD Tracked = 1, Size = sizeof(Tracked);
    BOOL Stored;
    HWND Before;

    if (!GetShellWindow())
    {
        skip("The shell does not run\n");
        return;
    }
    CoInitialize(NULL);
    if (!CreateRecent())
    {
        ok(FALSE, "The recent file was not created, error %lu\n", GetLastError());
        DeleteRecent();
        CoUninitialize();
        return;
    }
    Explorer = LoadLibraryExW(L"explorer.exe", NULL, LOAD_LIBRARY_AS_DATAFILE);
    Stored = RegGetValueW(HKEY_CURRENT_USER, ADVANCED_KEY, L"Start_TrackDocs", RRF_RT_REG_DWORD, NULL, &Tracked, &Size) == ERROR_SUCCESS;
    SetAdvanced(L"Start_TrackDocs", 1);
    Before = CreateWindowExW(0, L"STATIC", L"SearchBar", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 100, 100, 300, 200, NULL, NULL, NULL, NULL);
    SwitchToThisWindow(Before, TRUE);

    TestPlace(Before);
    TestKeys(Before);
    TestResults();
    TestSettings();
    TestPrivacy();

    DestroyWindow(Before);
    DeleteRecent();
    if (Stored)
        SetAdvanced(L"Start_TrackDocs", Tracked);
    else
        RegDeleteKeyValueW(HKEY_CURRENT_USER, ADVANCED_KEY, L"Start_TrackDocs");
    FreeLibrary(Explorer);
    CoUninitialize();
}
