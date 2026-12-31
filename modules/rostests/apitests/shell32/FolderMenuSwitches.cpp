/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests the hidden file and extension switches of a folder and the record of opened files
 * COPYRIGHT:   Copyright 2026 mikuta0407 <mikuta0407@mikuta0407.net>
 *              Copyright 2026 LiberNT
 */

#include "shelltest.h"
#include <shldisp.h>
#include <shdispid.h>
#include <strsafe.h>
#include <shellutils.h>
#include "../include/shellfixture.h"

enum { FILE_SHOWN, FILE_HIDDEN, FILE_PRINTED, FILES };

static WCHAR g_Names[FILES][64], g_Paths[FILES][MAX_PATH], g_Keys[4][128];
static WCHAR g_Dir[MAX_PATH], g_Recent[MAX_PATH];
static UINT g_OwnedKeys;
static const WCHAR g_Advanced[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced";

static LRESULT CALLBACK
HostWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

class CHostBrowser : public IShellBrowser
{
public:
    HWND m_hwnd;

    CHostBrowser() : m_hwnd(NULL)
    {
        WNDCLASSW wc = { 0 };
        wc.lpfnWndProc = HostWndProc;
        wc.hInstance = GetModuleHandleW(NULL);
        wc.lpszClassName = L"FolderMenuSwitchesHost";
        RegisterClassW(&wc);
        m_hwnd = CreateWindowExW(0, wc.lpszClassName, L"host", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                 0, 0, 400, 300, NULL, NULL, wc.hInstance, NULL);
    }

    ~CHostBrowser()
    {
        if (m_hwnd)
            DestroyWindow(m_hwnd);
    }

    STDMETHODIMP QueryInterface(REFIID riid, void **ppv) override
    {
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_IOleWindow) || IsEqualIID(riid, IID_IShellBrowser))
        {
            *ppv = static_cast<IShellBrowser *>(this);
            return S_OK;
        }
        *ppv = NULL;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return 2; }
    STDMETHODIMP_(ULONG) Release() override { return 1; }
    STDMETHODIMP GetWindow(HWND *phwnd) override { *phwnd = m_hwnd; return S_OK; }
    STDMETHODIMP ContextSensitiveHelp(BOOL) override { return E_NOTIMPL; }
    STDMETHODIMP InsertMenusSB(HMENU, LPOLEMENUGROUPWIDTHS) override { return E_NOTIMPL; }
    STDMETHODIMP SetMenuSB(HMENU, HOLEMENU, HWND) override { return E_NOTIMPL; }
    STDMETHODIMP RemoveMenusSB(HMENU) override { return E_NOTIMPL; }
    STDMETHODIMP SetStatusTextSB(LPCOLESTR) override { return E_NOTIMPL; }
    STDMETHODIMP EnableModelessSB(BOOL) override { return E_NOTIMPL; }
    STDMETHODIMP TranslateAcceleratorSB(MSG *, WORD) override { return E_NOTIMPL; }
    STDMETHODIMP BrowseObject(PCUIDLIST_RELATIVE, UINT) override { return E_NOTIMPL; }
    STDMETHODIMP GetViewStateStream(DWORD, IStream **) override { return E_NOTIMPL; }
    STDMETHODIMP GetControlWindow(UINT, HWND *) override { return E_NOTIMPL; }
    STDMETHODIMP SendControlMsg(UINT, UINT, WPARAM, LPARAM, LRESULT *) override { return E_NOTIMPL; }
    STDMETHODIMP QueryActiveShellView(IShellView **) override { return E_NOTIMPL; }
    STDMETHODIMP OnViewWindowActive(IShellView *) override { return E_NOTIMPL; }
    STDMETHODIMP SetToolbarItems(LPTBBUTTONSB, UINT, UINT) override { return E_NOTIMPL; }
};

class CEnumDoneSink : public IDispatch
{
public:
    BOOL m_Done;

    CEnumDoneSink() : m_Done(FALSE)
    {
    }

    STDMETHODIMP QueryInterface(REFIID riid, void **ppv) override
    {
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_IDispatch) ||
            IsEqualIID(riid, DIID_DShellFolderViewEvents))
        {
            *ppv = static_cast<IDispatch *>(this);
            return S_OK;
        }
        *ppv = NULL;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return 2; }
    STDMETHODIMP_(ULONG) Release() override { return 1; }
    STDMETHODIMP GetTypeInfoCount(UINT *pctinfo) override { *pctinfo = 0; return S_OK; }
    STDMETHODIMP GetTypeInfo(UINT, LCID, ITypeInfo **) override { return E_NOTIMPL; }
    STDMETHODIMP GetIDsOfNames(REFIID, LPOLESTR *, UINT, LCID, DISPID *) override { return E_NOTIMPL; }
    STDMETHODIMP Invoke(DISPID dispid, REFIID, LCID, WORD, DISPPARAMS *, VARIANT *, EXCEPINFO *, UINT *) override
    {
        if (dispid == DISPID_FILELISTENUMDONE)
            m_Done = TRUE;
        return S_OK;
    }
};

static int
FindItem(IFolderView *View, IShellFolder *Folder, PCWSTR Name)
{
    int Count = 0;

    if (FAILED(View->ItemCount(SVGIO_ALLVIEW, &Count)))
        return -1;
    for (int i = 0; i < Count; i++)
    {
        PITEMID_CHILD Child = NULL;
        STRRET Str;
        WCHAR Text[MAX_PATH];
        BOOL Match = FALSE;

        if (SUCCEEDED(View->Item(i, &Child)) &&
            SUCCEEDED(Folder->GetDisplayNameOf(Child, SHGDN_INFOLDER | SHGDN_FORPARSING, &Str)) &&
            SUCCEEDED(StrRetToBufW(&Str, Child, Text, _countof(Text))))
            Match = !_wcsicmp(Text, Name);
        ILFree(Child);
        if (Match)
            return i;
    }
    return -1;
}

static void
WaitForList(CEnumDoneSink &Sink)
{
    ok(FixtureWait(&Sink.m_Done, NULL), "The view was not filled\n");
    Sink.m_Done = FALSE;
}

static HMENU
QueryBackground(IShellView *ShellView, CComPtr<IContextMenu> &Menu)
{
    HMENU hMenu;

    Menu.Release();
    if (FAILED(ShellView->GetItemObject(SVGIO_BACKGROUND, IID_PPV_ARG(IContextMenu, &Menu))))
        return NULL;
    hMenu = CreatePopupMenu();
    ok(SUCCEEDED(Menu->QueryContextMenu(hMenu, 0, 1, 0x7FFF, CMF_NORMAL)), "QueryContextMenu failed\n");
    return hMenu;
}

static UINT
FindVerb(IContextMenu *Menu, HMENU hMenu, PCWSTR Verb)
{
    int Count = GetMenuItemCount(hMenu);

    for (int i = 0; i < Count; i++)
    {
        UINT Id = GetMenuItemID(hMenu, i);
        WCHAR Name[64];

        if (Id && Id < 0x7FFF && SUCCEEDED(Menu->GetCommandString(Id - 1, GCS_VERBW, NULL, (LPSTR)Name, _countof(Name))) &&
            !lstrcmpW(Name, Verb))
            return Id;
    }
    return 0;
}

static int
SwitchState(IShellView *ShellView, PCWSTR Verb)
{
    CComPtr<IContextMenu> Menu;
    HMENU hMenu = QueryBackground(ShellView, Menu);
    UINT Id = hMenu ? FindVerb(Menu, hMenu, Verb) : 0;
    int State = Id ? !!(GetMenuState(hMenu, Id, MF_BYCOMMAND) & MF_CHECKED) : -1;

    if (hMenu)
        DestroyMenu(hMenu);
    return State;
}

static HRESULT
Switch(IShellView *ShellView, HWND Owner, PCWSTR Verb)
{
    CComPtr<IContextMenu> Menu;
    HMENU hMenu = QueryBackground(ShellView, Menu);
    CMINVOKECOMMANDINFO Info = { sizeof(Info) };
    UINT Id = hMenu ? FindVerb(Menu, hMenu, Verb) : 0;
    HRESULT hr = E_FAIL;

    if (Id)
    {
        Info.hwnd = Owner;
        Info.lpVerb = MAKEINTRESOURCEA(Id - 1);
        Info.nShow = SW_SHOWNORMAL;
        hr = Menu->InvokeCommand(&Info);
    }
    if (hMenu)
        DestroyMenu(hMenu);
    return hr;
}

static void
TestSwitches(IShellView *ShellView, IFolderView *View, IShellFolder *Folder, HWND Owner, CEnumDoneSink &Sink)
{
    SHELLSTATE State = {};

    ok_int(SwitchState(ShellView, L"showhidden"), 0);
    ok_int(SwitchState(ShellView, L"showextensions"), 0);
    ok(FindItem(View, Folder, g_Names[FILE_HIDDEN]) < 0, "The hidden file is shown before the switch\n");

    Sink.m_Done = FALSE;
    ok_hex(Switch(ShellView, Owner, L"showhidden"), S_OK);
    SHGetSetSettings(&State, SSF_SHOWALLOBJECTS | SSF_SHOWEXTENSIONS, FALSE);
    ok(State.fShowAllObjects, "The switch did not change the setting\n");
    ok(!State.fShowExtensions, "The hidden file switch changed the extensions\n");
    if (State.fShowAllObjects)
    {
        WaitForList(Sink);
        ok(FindItem(View, Folder, g_Names[FILE_HIDDEN]) >= 0, "The hidden file is not shown after the switch\n");
        ok_int(SwitchState(ShellView, L"showhidden"), 1);

        ok_hex(Switch(ShellView, Owner, L"showhidden"), S_OK);
        WaitForList(Sink);
        ok(FindItem(View, Folder, g_Names[FILE_HIDDEN]) < 0, "The hidden file is still shown\n");
        ok_int(SwitchState(ShellView, L"showhidden"), 0);
    }

    ok_hex(Switch(ShellView, Owner, L"showextensions"), S_OK);
    SHGetSetSettings(&State, SSF_SHOWALLOBJECTS | SSF_SHOWEXTENSIONS, FALSE);
    ok(State.fShowExtensions, "The switch did not change the extensions\n");
    ok(!State.fShowAllObjects, "The extension switch changed the hidden files\n");
    ok_int(SwitchState(ShellView, L"showextensions"), 1);
    if (State.fShowExtensions)
        WaitForList(Sink);
}

static void
SetTrack(DWORD Track)
{
    SHSetValueW(HKEY_CURRENT_USER, g_Advanced, L"Start_TrackDocs", REG_DWORD, &Track, sizeof(Track));
}

static BOOL
SelectFile(IFolderView *View, IShellFolder *Folder, UINT Index)
{
    int Item = FindItem(View, Folder, g_Names[Index]);

    ok(Item >= 0, "%ls is not in the view\n", g_Names[Index]);
    return Item >= 0 && SUCCEEDED(View->SelectItem(Item, SVSI_SELECT | SVSI_FOCUSED | SVSI_DESELECTOTHERS));
}

static void
TestOpenedFile(IFolderView *View, IShellFolder *Folder)
{
    CComPtr<IFolderView2> View2;

    if (FAILED(View->QueryInterface(IID_PPV_ARG(IFolderView2, &View2))) || !SelectFile(View, Folder, FILE_SHOWN))
        return;
    SetTrack(0);
    ok_hex(View2->InvokeVerbOnSelection(NULL), S_OK);
    ok(!FixtureIsRecent(g_Recent, g_Paths[FILE_SHOWN]), "An opened file was recorded although recent files are off\n");

    SetTrack(1);
    ok(FAILED(View2->InvokeVerbOnSelection("lnt-no-such-verb")), "An unknown command succeeded\n");
    ok(!FixtureIsRecent(g_Recent, g_Paths[FILE_SHOWN]), "A command that opens nothing recorded the file\n");
    ok_hex(View2->InvokeVerbOnSelection(NULL), S_OK);
    ok(FixtureIsRecent(g_Recent, g_Paths[FILE_SHOWN]), "The opened file was not recorded\n");
    FixtureForget(g_Recent, g_Paths[FILE_SHOWN]);

    if (SelectFile(View, Folder, FILE_PRINTED))
    {
        ok_hex(View2->InvokeVerbOnSelection(NULL), S_OK);
        ok(!FixtureIsRecent(g_Recent, g_Paths[FILE_PRINTED]), "A printed file was recorded as opened\n");
    }
}

static void
TestRecordAgain(void)
{
    WCHAR Path[MAX_PATH], Link[MAX_PATH];
    WIN32_FILE_ATTRIBUTE_DATA Data = {};
    FILETIME Old = { 0, 0x01C00000 };
    HANDLE File;

    SHAddToRecentDocs(SHARD_PATHW, g_Paths[FILE_SHOWN]);
    ok(FixtureIsRecent(g_Recent, g_Paths[FILE_SHOWN]), "The file was not recorded\n");
    StringCchPrintfW(Link, _countof(Link), L"%s\\%s.lnk", g_Recent, g_Names[FILE_SHOWN]);
    File = CreateFileW(Link, FILE_WRITE_ATTRIBUTES, 0, NULL, OPEN_EXISTING, 0, NULL);
    ok(File != INVALID_HANDLE_VALUE, "No recent link %ls\n", Link);
    if (File != INVALID_HANDLE_VALUE)
    {
        ok(SetFileTime(File, NULL, NULL, &Old), "SetFileTime failed: %lu\n", GetLastError());
        CloseHandle(File);
        SHAddToRecentDocs(SHARD_PATHW, g_Paths[FILE_SHOWN]);
        ok(GetFileAttributesExW(Link, GetFileExInfoStandard, &Data), "The recent link is gone\n");
        ok(CompareFileTime(&Data.ftLastWriteTime, &Old) > 0, "Opening a file again leaves its old place in the list\n");
    }

    StringCchPrintfW(Path, _countof(Path), L"%s\\not-yet-%s", g_Dir, g_Names[FILE_SHOWN]);
    SHAddToRecentDocs(SHARD_PATHW, Path);
    ok(FixtureIsRecent(g_Recent, Path), "A file about to be saved was not recorded\n");
    FixtureForget(g_Recent, Path);
    StringCchPrintfW(Path, _countof(Path), L"%s\\no-folder\\not-yet-%s", g_Dir, g_Names[FILE_SHOWN]);
    SHAddToRecentDocs(SHARD_PATHW, Path);
    ok(!FixtureIsRecent(g_Recent, Path), "A file in a missing folder was recorded\n");
}

/* One type opens by default, the other one prints */
static BOOL
RegisterTypes(PCWSTR Token)
{
    static const WCHAR Command[] = L"cmd.exe /c exit";
    static const PCWSTR Verbs[] = { L"open", L"print" };

    for (UINT i = 0; i < _countof(Verbs); i++)
    {
        WCHAR Class[64], Path[MAX_PATH];

        StringCchPrintfW(Class, _countof(Class), L"LiberNT.ApiTest.%s.%s", Token, Verbs[i]);
        StringCchPrintfW(g_Keys[g_OwnedKeys], _countof(g_Keys[0]), L"Software\\Classes\\%s", Class);
        if (!FixtureKey(HKEY_CURRENT_USER, 0, g_Keys[g_OwnedKeys], NULL))
            return FALSE;
        StringCchPrintfW(Path, _countof(Path), L"%s\\shell", g_Keys[g_OwnedKeys++]);
        SHSetValueW(HKEY_CURRENT_USER, Path, NULL, REG_SZ, Verbs[i], (lstrlenW(Verbs[i]) + 1) * sizeof(WCHAR));
        StringCchCatW(Path, _countof(Path), L"\\");
        StringCchCatW(Path, _countof(Path), Verbs[i]);
        StringCchCatW(Path, _countof(Path), L"\\command");
        SHSetValueW(HKEY_CURRENT_USER, Path, NULL, REG_SZ, Command, sizeof(Command));

        StringCchPrintfW(g_Keys[g_OwnedKeys], _countof(g_Keys[0]), L"Software\\Classes\\.%s%s", i ? L"p" : L"o", Token);
        if (!FixtureKey(HKEY_CURRENT_USER, 0, g_Keys[g_OwnedKeys], NULL))
            return FALSE;
        SHSetValueW(HKEY_CURRENT_USER, g_Keys[g_OwnedKeys++], NULL, REG_SZ, Class, (lstrlenW(Class) + 1) * sizeof(WCHAR));
    }
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST | SHCNF_FLUSH, NULL, NULL);
    return TRUE;
}

static BOOL
MakeFiles(PCWSTR Token)
{
    static const PCWSTR Formats[FILES] = { L"shown.o%s", L"hidden.o%s", L"printed.p%s" };

    for (UINT i = 0; i < FILES; i++)
    {
        StringCchPrintfW(g_Names[i], _countof(g_Names[i]), Formats[i], Token);
        StringCchPrintfW(g_Paths[i], _countof(g_Paths[i]), L"%s\\%s", g_Dir, g_Names[i]);
        if (!FixtureFile(g_Paths[i], NULL, 0, i == FILE_HIDDEN ? FILE_ATTRIBUTE_HIDDEN : FILE_ATTRIBUTE_NORMAL))
            return FALSE;
    }
    return TRUE;
}

static void
TestView(PCWSTR Dir)
{
    CHostBrowser Browser;
    CComHeapPtr<ITEMIDLIST> Pidl;
    CComPtr<IShellFolder> Folder;
    CComPtr<IShellView> ShellView;
    CComPtr<IFolderView> View;
    CComPtr<IDispatch> Background;
    CComPtr<IConnectionPointContainer> Container;
    CComPtr<IConnectionPoint> Point;
    CEnumDoneSink Sink;
    FOLDERSETTINGS Settings = { FVM_DETAILS, 0 };
    RECT rc = { 0, 0, 300, 200 };
    HWND Window = NULL;
    DWORD Cookie = 0;
    int Count = 0;
    HRESULT hr;

    hr = SHParseDisplayName(Dir, NULL, &Pidl, 0, NULL);
    if (SUCCEEDED(hr))
        hr = SHBindToObject(NULL, Pidl, NULL, IID_PPV_ARG(IShellFolder, &Folder));
    if (SUCCEEDED(hr))
        hr = Folder->CreateViewObject(Browser.m_hwnd, IID_PPV_ARG(IShellView, &ShellView));
    if (SUCCEEDED(hr))
        hr = ShellView->CreateViewWindow(NULL, &Settings, &Browser, &rc, &Window);
    ok_hex(hr, S_OK);
    if (FAILED(hr))
        return;
    ShellView->UIActivate(SVUIA_ACTIVATE_NOFOCUS);
    hr = ShellView->QueryInterface(IID_PPV_ARG(IFolderView, &View));
    if (SUCCEEDED(hr))
        hr = ShellView->GetItemObject(SVGIO_BACKGROUND, IID_PPV_ARG(IDispatch, &Background));
    if (SUCCEEDED(hr))
        hr = Background->QueryInterface(IID_PPV_ARG(IConnectionPointContainer, &Container));
    if (SUCCEEDED(hr))
        hr = Container->FindConnectionPoint(DIID_DShellFolderViewEvents, &Point);
    if (SUCCEEDED(hr))
        hr = Point->Advise(&Sink, &Cookie);
    ok_hex(hr, S_OK);
    if (SUCCEEDED(hr))
    {
        if (SUCCEEDED(View->ItemCount(SVGIO_ALLVIEW, &Count)) && Count < 1)
            WaitForList(Sink);
        TestSwitches(ShellView, View, Folder, Browser.m_hwnd, Sink);
        TestOpenedFile(View, Folder);
        Point->Unadvise(Cookie);
    }
    ShellView->DestroyViewWindow();
}

START_TEST(FolderMenuSwitches)
{
    WCHAR Token[FIXTURE_TOKEN];
    SHELLSTATE Saved = {}, State = {};
    DWORD Track = 0, Size = sizeof(Track);
    FIXTURE_RECENT Recent = {};
    BOOL HadTrack;

    ok_hex(OleInitialize(NULL), S_OK);
    if (SHRestricted(REST_NORECENTDOCSHISTORY))
    {
        skip("Recent documents are off by policy\n");
        OleUninitialize();
        return;
    }
    if (!FixtureFolder(NULL, L"FolderMenuSwitches", &g_Dir))
    {
        ok(FALSE, "No folder for the test: %lu\n", GetLastError());
        OleUninitialize();
        return;
    }
    HadTrack = SHGetValueW(HKEY_CURRENT_USER, g_Advanced, L"Start_TrackDocs", NULL, &Track, &Size) == ERROR_SUCCESS;
    SHGetSetSettings(&Saved, SSF_SHOWALLOBJECTS | SSF_SHOWEXTENSIONS, FALSE);
    if (FixtureToken(&Token) && RegisterTypes(Token) && MakeFiles(Token) && FixtureFolder(g_Dir, L"recent", &g_Recent) &&
        FixtureRecentBegin(&Recent, g_Recent))
    {
        SHGetSetSettings(&State, SSF_SHOWALLOBJECTS | SSF_SHOWEXTENSIONS, TRUE);
        SetTrack(1);
        TestView(g_Dir);
        TestRecordAgain();
        SHGetSetSettings(&Saved, SSF_SHOWALLOBJECTS | SSF_SHOWEXTENSIONS, TRUE);
        if (HadTrack)
            SetTrack(Track);
        else
            SHDeleteValueW(HKEY_CURRENT_USER, g_Advanced, L"Start_TrackDocs");
    }
    else
        ok(FALSE, "The files of the test could not be made: %lu\n", GetLastError());
    FixtureRecentEnd(&Recent);
    while (g_OwnedKeys)
        SHDeleteKeyW(HKEY_CURRENT_USER, g_Keys[--g_OwnedKeys]);
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST | SHCNF_FLUSH, NULL, NULL);
    FixtureRemoveFolder(g_Dir);
    OleUninitialize();
}
