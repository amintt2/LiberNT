/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests which programs the Applications folder shows, how it adds and uninstalls one and which folders it offers to recycle
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "shelltest.h"
#include <atlstr.h>
#include <atlsimpcoll.h>
#include <knownfolders.h>
#include <shellutils.h>
#include <sddl.h>
#include <strsafe.h>
#include "../include/shellfixture.h"

#define UNINSTALL_KEY L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\"
#define COUNT_KEY L"Software\\LntAppsFolder"
#define USER_VARIABLE L"LNT_APITEST_USER"
#define LEFTOVER_LIST 502
#define REPORT_TEXT 0xFFFF
#define TEST_PUBLISHER L"LNT Tests"

typedef void (WINAPI *PFN_REFERENCE)(IUnknown *);

enum { APP_ALPHA, APP_BETA, APP_GAMMA, APP_DELTA, APP_SHARED, APP_OTHER, APPS };

/* Registrations of this run: nothing that was there before is ever opened for writing or deleted */
static struct { HKEY Root; REGSAM View; PCWSTR Name; WCHAR Key[32]; WCHAR Title[64]; BOOL Owned; } g_Apps[APPS] =
{
    { HKEY_CURRENT_USER, 0, L"Alpha" }, { HKEY_LOCAL_MACHINE, KEY_WOW64_32KEY, L"Beta" }, { HKEY_CURRENT_USER, 0, L"Gamma" },
    { HKEY_LOCAL_MACHINE, KEY_WOW64_64KEY, L"Delta" }, { HKEY_CURRENT_USER, 0, L"Shared" }, { HKEY_CURRENT_USER, 0, L"Other" }
};
static WCHAR g_Program[MAX_PATH], g_Folder[MAX_PATH], g_Data[MAX_PATH], g_Shared[MAX_PATH], g_Link[MAX_PATH];
static WCHAR g_Token[FIXTURE_TOKEN], g_CountKey[64], g_Report[1024];
static int g_Answer, g_LeftoverAnswer;
static BOOL g_Tick, g_Stuck;
static UINT g_Questions, g_Offers, g_Reports;
static DWORD g_ChildEnded;
static CSimpleArray<CStringW> g_Offered;
static FIXTURE_USER g_User;

class CEndRef : public IUnknown
{
private:
    LONG m_Refs = 1;

public:
    HANDLE m_Free = CreateEventW(NULL, FALSE, FALSE, NULL);

    STDMETHOD(QueryInterface)(REFIID riid, void **ppv) override
    {
        *ppv = NULL;
        if (!IsEqualIID(riid, IID_IUnknown))
            return E_NOINTERFACE;
        *ppv = this;
        AddRef();
        return S_OK;
    }
    STDMETHOD_(ULONG, AddRef)() override
    {
        return InterlockedIncrement(&m_Refs);
    }
    STDMETHOD_(ULONG, Release)() override
    {
        LONG Refs = InterlockedDecrement(&m_Refs);

        if (Refs == 1)
            SetEvent(m_Free);
        return Refs;
    }
    BOOL Busy() const
    {
        return m_Refs > 1;
    }
};

static CEndRef g_Threads;

static DWORD
RunValue(PCWSTR Value)
{
    DWORD Count = 0, Size = sizeof(Count);

    SHGetValueW(HKEY_CURRENT_USER, g_CountKey, Value, NULL, &Count, &Size);
    return Count;
}

static DWORD
UninstallCount(void)
{
    return RunValue(L"Count");
}

static CStringW
AppPath(UINT App)
{
    return CStringW(UNINSTALL_KEY) + g_Apps[App].Key;
}

static BOOL
HasEntry(UINT App)
{
    HKEY Key;

    if (RegOpenKeyExW(g_Apps[App].Root, AppPath(App), 0, KEY_READ | g_Apps[App].View, &Key) != ERROR_SUCCESS)
        return FALSE;
    RegCloseKey(Key);
    return TRUE;
}

static void
RemoveApp(UINT App)
{
    if (g_Apps[App].Owned)
        RegDeleteKeyExW(g_Apps[App].Root, AppPath(App), g_Apps[App].View, 0);
    g_Apps[App].Owned = FALSE;
}

static HKEY
AddApp(UINT App, PCWSTR Publisher)
{
    HKEY Key = NULL;

    if (g_Apps[App].Owned && !HasEntry(App))
        g_Apps[App].Owned = FALSE;
    if (g_Apps[App].Owned || !FixtureKey(g_Apps[App].Root, g_Apps[App].View, AppPath(App), &Key))
    {
        ok(FALSE, "%ls is already registered or cannot be\n", g_Apps[App].Key);
        return NULL;
    }
    g_Apps[App].Owned = TRUE;
    RegSetKeyValueW(Key, NULL, L"DisplayName", REG_SZ, g_Apps[App].Title, (lstrlenW(g_Apps[App].Title) + 1) * sizeof(WCHAR));
    if (Publisher)
        RegSetKeyValueW(Key, NULL, L"Publisher", REG_SZ, Publisher, (lstrlenW(Publisher) + 1) * sizeof(WCHAR));
    return Key;
}

static BOOL
Install(UINT App, PCWSTR Location, PCWSTR Mode)
{
    static const WCHAR Version[] = L"1.10";
    HKEY Key = AddApp(App, TEST_PUBLISHER);
    CStringW Command;

    if (!Key)
        return FALSE;
    Command.Format(L"\"%s\" AppsFolder uninstall %s %s %s", g_Program, g_Apps[App].Key, g_Token, Mode);
    RegSetKeyValueW(Key, NULL, L"DisplayVersion", REG_SZ, Version, sizeof(Version));
    RegSetKeyValueW(Key, NULL, L"InstallLocation", REG_SZ, Location, (lstrlenW(Location) + 1) * sizeof(WCHAR));
    RegSetKeyValueW(Key, NULL, L"UninstallString", REG_SZ, (PCWSTR)Command, (Command.GetLength() + 1) * sizeof(WCHAR));
    RegCloseKey(Key);
    return TRUE;
}

/* The name is new in this run; only a folder that the test itself recycled is made again */
static BOOL
MakeFolder(WCHAR (&Folder)[MAX_PATH], PCWSTR File)
{
    WCHAR Path[MAX_PATH];

    if (!CreateDirectoryW(Folder, NULL))
    {
        /* It belongs to somebody else: the cleanup must not find it */
        Folder[0] = UNICODE_NULL;
        return FALSE;
    }
    return PathCombineW(Path, Folder, File) && FixtureFile(Path, "x", 1, 0);
}

static BOOL
HasFile(PCWSTR Folder, PCWSTR File)
{
    WCHAR Path[MAX_PATH];

    return PathCombineW(Path, Folder, File) && GetFileAttributesW(Path) != INVALID_FILE_ATTRIBUTES;
}

static void
MakeLink(PCWSTR Target, PCWSTR Path, PCWSTR Arguments = NULL, PCWSTR Folder = NULL)
{
    CComPtr<IShellLinkW> Link;
    CComPtr<IPersistFile> File;
    HRESULT hr = CoCreateInstance(CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, IID_PPV_ARG(IShellLinkW, &Link));

    if (SUCCEEDED(hr) && Target)
        hr = Link->SetPath(Target);
    if (SUCCEEDED(hr) && Arguments)
        hr = Link->SetArguments(Arguments);
    if (SUCCEEDED(hr) && Folder)
        hr = Link->SetWorkingDirectory(Folder);
    if (SUCCEEDED(hr))
        hr = Link->QueryInterface(IID_PPV_ARG(IPersistFile, &File));
    if (SUCCEEDED(hr))
        hr = File->Save(Path, TRUE);
    ok(hr == S_OK, "Cannot write %ls: 0x%lx\n", Path, hr);
}

static VOID CALLBACK
DialogShown(HWINEVENTHOOK Hook, DWORD Event, HWND Window, LONG Object, LONG Child, DWORD Thread, DWORD Time)
{
    WCHAR Class[16];
    HWND List;

    if (Object != OBJID_WINDOW || !GetClassNameW(Window, Class, _countof(Class)) || lstrcmpW(Class, L"#32770"))
        return;
    List = GetDlgItem(Window, LEFTOVER_LIST);
    if (List)
    {
        g_Offers++;
        for (int i = 0; i < ListView_GetItemCount(List); i++)
        {
            WCHAR Text[MAX_PATH] = L"";

            ListView_GetItemText(List, i, 0, Text, _countof(Text));
            g_Offered.Add(CStringW(Text));
            ok(!ListView_GetCheckState(List, i), "%ls is chosen before the user chose it\n", Text);
        }
        g_ChildEnded = RunValue(L"ChildEnded");
        ok(!IsWindowEnabled(GetDlgItem(Window, IDOK)), "Nothing is chosen but the button can be pressed\n");
        if (g_Tick)
        {
            ListView_SetCheckState(List, -1, TRUE);
            ok(IsWindowEnabled(GetDlgItem(Window, IDOK)), "The chosen folders cannot be moved\n");
        }
        PostMessageW(Window, WM_COMMAND, g_LeftoverAnswer, 0);
    }
    else if (GetDlgItem(Window, IDYES))
    {
        g_Questions++;
        PostMessageW(Window, WM_COMMAND, g_Answer, 0);
    }
    else if (GetDlgItem(Window, REPORT_TEXT))
    {
        g_Reports++;
        GetDlgItemTextW(Window, REPORT_TEXT, g_Report, _countof(g_Report));
        PostMessageW(Window, WM_COMMAND, IDOK, 0);
    }
}

static void
WaitForThreads(void)
{
    while (g_Threads.Busy() && !g_Stuck)
    {
        if (!FixtureWait(NULL, g_Threads.m_Free))
        {
            ok(FALSE, "The removal does not end\n");
            g_Stuck = TRUE;
        }
    }
}

static CStringW
NameOf(IShellFolder *Folder, PCUITEMID_CHILD Item)
{
    STRRET Name;
    WCHAR Text[MAX_PATH] = L"";

    if (FAILED(Folder->GetDisplayNameOf(Item, SHGDN_INFOLDER, &Name)) ||
        FAILED(StrRetToBufW(&Name, Item, Text, _countof(Text))))
        return CStringW();
    return CStringW(Text);
}

static UINT
FindItem(IShellFolder *Folder, PCWSTR Name, CComHeapPtr<ITEMIDLIST> &Found)
{
    CComPtr<IEnumIDList> Enum;
    LPITEMIDLIST Item;
    UINT Count = 0;

    Found.Free();
    if (Folder->EnumObjects(NULL, SHCONTF_FOLDERS | SHCONTF_NONFOLDERS, &Enum) != S_OK)
        return 0;
    while (Enum->Next(1, &Item, NULL) == S_OK)
    {
        if (NameOf(Folder, Item) == Name)
        {
            Count++;
            Found.Free();
            Found.Attach(Item);
        }
        else
            ILFree(Item);
    }
    return Count;
}

static HRESULT
Invoke(IShellFolder *Folder, PCUITEMID_CHILD Item, PCSTR Verb, DWORD Mask)
{
    CMINVOKECOMMANDINFO Info = { sizeof(Info), Mask, NULL, Verb, NULL, NULL, SW_SHOWNORMAL };
    CComPtr<IContextMenu> Menu;
    HRESULT hr = Folder->GetUIObjectOf(NULL, 1, &Item, IID_IContextMenu, NULL, (void **)&Menu);

    return SUCCEEDED(hr) ? Menu->InvokeCommand(&Info) : hr;
}

static BOOL
HasVerb(IShellFolder *Folder, PCUITEMID_CHILD Item, PCWSTR Verb)
{
    CComPtr<IContextMenu> Menu;
    HMENU Popup = CreatePopupMenu();
    BOOL Found = FALSE;

    if (SUCCEEDED(Folder->GetUIObjectOf(NULL, 1, &Item, IID_IContextMenu, NULL, (void **)&Menu)) &&
        SUCCEEDED(Menu->QueryContextMenu(Popup, 0, 1, 100, CMF_NORMAL)))
    {
        for (int i = 0; i < GetMenuItemCount(Popup) && !Found; i++)
        {
            WCHAR Text[64] = L"";
            UINT Id = GetMenuItemID(Popup, i);

            Found = Id && Id != (UINT)-1 && SUCCEEDED(Menu->GetCommandString(Id - 1, GCS_VERBW, NULL, (LPSTR)Text, _countof(Text))) &&
                    !lstrcmpiW(Text, Verb);
        }
    }
    DestroyMenu(Popup);
    return Found;
}

static BOOL
CanDelete(IShellFolder *Folder, PCUITEMID_CHILD Item)
{
    SFGAOF Attributes = SFGAO_CANDELETE;

    return Folder->GetAttributesOf(1, &Item, &Attributes) == S_OK && (Attributes & SFGAO_CANDELETE);
}

static void
Reset(int Answer, int LeftoverAnswer, BOOL Tick)
{
    g_Answer = Answer;
    g_LeftoverAnswer = LeftoverAnswer;
    g_Tick = Tick;
    g_Questions = 0;
    g_Offers = 0;
    g_Reports = 0;
    g_Report[0] = UNICODE_NULL;
    g_Offered.RemoveAll();
}

static int
OfferOf(PCWSTR Path)
{
    for (int i = 0; i < g_Offered.GetSize(); i++)
    {
        if (!g_Offered[i].CompareNoCase(Path))
            return i;
    }
    return -1;
}

static void
Test_List(IShellFolder *Folder)
{
    CComHeapPtr<ITEMIDLIST> Item;
    UINT Count;

    Count = FindItem(Folder, g_Apps[APP_ALPHA].Title, Item);
    ok(Count == 1, "The program with a link and a registration is shown %u times\n", Count);
    if (Count)
    {
        ok(CanDelete(Folder, Item), "The program cannot be uninstalled\n");
        ok(HasVerb(Folder, Item, L"open"), "The program cannot be opened\n");
        ok(HasVerb(Folder, Item, L"uninstall"), "The menu does not uninstall the program\n");
    }
    Count = FindItem(Folder, g_Apps[APP_BETA].Title, Item);
    ok(Count == 1, "The 32-bit program is shown %u times\n", Count);
    if (Count)
    {
        ok(!CanDelete(Folder, Item), "A program without an uninstaller can be deleted\n");
        ok(!HasVerb(Folder, Item, L"uninstall"), "A program without an uninstaller can be uninstalled\n");
    }
    Count = FindItem(Folder, g_Apps[APP_GAMMA].Title, Item);
    ok(Count == 0, "The hidden component is shown %u times\n", Count);
    Count = FindItem(Folder, g_Apps[APP_DELTA].Title, Item);
    ok(Count == 1, "The 64-bit program is shown %u times\n", Count);
    if (Count)
        ok(!CanDelete(Folder, Item), "A program that refuses removal can be deleted\n");
}

static void
Test_Question(IShellFolder *Folder)
{
    CComHeapPtr<ITEMIDLIST> Item;
    HRESULT hr;

    if (!FindItem(Folder, g_Apps[APP_ALPHA].Title, Item))
        return;
    Reset(IDYES, IDCANCEL, FALSE);
    hr = Invoke(Folder, Item, "delete", CMIC_MASK_FLAG_NO_UI);
    ok(FAILED(hr), "A silent deletion returned 0x%lx\n", hr);
    ok(g_Questions == 0, "A silent deletion asked %u questions\n", g_Questions);
    ok(UninstallCount() == 0, "A silent deletion started the uninstaller\n");

    Reset(IDNO, IDCANCEL, FALSE);
    hr = Invoke(Folder, Item, "uninstall", 0);
    ok(hr == HRESULT_FROM_WIN32(ERROR_CANCELLED), "The refused removal returned 0x%lx\n", hr);
    ok(g_Questions == 1, "%u questions were asked\n", g_Questions);
    WaitForThreads();
    ok(UninstallCount() == 0, "The uninstaller started after No\n");
    ok(HasEntry(APP_ALPHA), "The refused removal removed the registration\n");
    ok(PathIsDirectoryW(g_Folder) && PathIsDirectoryW(g_Data), "The refused removal removed a folder\n");
}

/* Installs the program again if needed, uninstalls it and waits for all windows of the removal */
static BOOL
Remove(IShellFolder *Folder, UINT App, PCWSTR Location, PCWSTR Mode, int LeftoverAnswer, BOOL Tick)
{
    CComHeapPtr<ITEMIDLIST> Item;
    DWORD Before = UninstallCount();
    HRESULT hr;

    if (g_Stuck || (!HasEntry(App) && !Install(App, Location, Mode)))
        return FALSE;
    if (!FindItem(Folder, g_Apps[App].Title, Item))
    {
        ok(FALSE, "%ls is not shown\n", g_Apps[App].Title);
        return FALSE;
    }
    Reset(IDYES, LeftoverAnswer, Tick);
    hr = Invoke(Folder, Item, "uninstall", 0);
    ok(hr == S_OK, "%ls: the removal returned 0x%lx\n", Mode, hr);
    if (hr != S_OK)
        return FALSE;
    if (!lstrcmpW(Mode, L"interrupted"))
        RemoveApp(App);
    WaitForThreads();
    ok(g_Questions == 1, "%ls: %u questions were asked\n", Mode, g_Questions);
    ok(UninstallCount() == Before + 1, "%ls: the uninstaller ran %lu times\n", Mode, UninstallCount() - Before);
    ok(!HasEntry(App), "%ls: the registration is still there\n", Mode);
    return !g_Stuck;
}

static void
CheckKept(PCSTR Case)
{
    ok(HasFile(g_Folder, L"alpha.exe"), "%s: the folder of the program is damaged\n", Case);
    ok(HasFile(g_Data, L"settings.txt"), "%s: the settings are damaged\n", Case);
}

static void
Test_Leftovers(IShellFolder *Folder)
{
    if (!Remove(Folder, APP_ALPHA, g_Folder, L"normal", IDCANCEL, FALSE))
        return;
    ok(g_Offers == 1, "The left folders were offered %u times\n", g_Offers);
    ok(g_Offered.GetSize() == 2, "%d folders are offered\n", g_Offered.GetSize());
    ok(OfferOf(g_Folder) >= 0, "The program's own folder is not offered\n");
    ok(OfferOf(g_Data) >= 0, "The settings folder is not offered\n");
    CheckKept("Refused");

    if (!Remove(Folder, APP_ALPHA, g_Folder, L"normal", IDOK, FALSE))
        return;
    ok(g_Reports == 0, "Nothing was chosen but '%ls' is reported\n", g_Report);
    CheckKept("Nothing chosen");

    if (Remove(Folder, APP_ALPHA, g_Folder, L"child", IDCANCEL, FALSE))
    {
        ok(g_Offers == 1, "The left folders were offered %u times\n", g_Offers);
        ok(g_ChildEnded == 1, "The folders were offered while the uninstaller was still at work\n");
        CheckKept("Child");
    }
}

static void
Test_NoOffer(IShellFolder *Folder)
{
    PSECURITY_DESCRIPTOR Denied = NULL, Granted = NULL;
    HKEY Key;

    if (Remove(Folder, APP_ALPHA, g_Folder, L"failed", IDOK, TRUE))
    {
        ok(g_Offers == 0, "Folders are offered after a failed removal\n");
        CheckKept("Failed");
    }
    if (Remove(Folder, APP_ALPHA, g_Folder, L"interrupted", IDOK, TRUE))
    {
        ok(g_Offers == 0, "Folders are offered after an interrupted removal\n");
        CheckKept("Interrupted");
    }

    Key = AddApp(APP_OTHER, TEST_PUBLISHER);
    if (!Key)
        return;
    if (Remove(Folder, APP_ALPHA, g_Folder, L"normal", IDOK, TRUE))
    {
        ok(g_Offers == 0, "Folders are offered although a program of the same publisher does not tell where it is\n");
        CheckKept("Unknown place");
    }
    RegSetKeyValueW(Key, NULL, L"InstallLocation", REG_SZ, g_Shared, (lstrlenW(g_Shared) + 1) * sizeof(WCHAR));
    if (ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(D;;KA;;;WD)", SDDL_REVISION_1, &Denied, NULL) &&
        ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;;KA;;;WD)", SDDL_REVISION_1, &Granted, NULL) &&
        RegSetKeySecurity(Key, DACL_SECURITY_INFORMATION, Denied) == ERROR_SUCCESS)
    {
        ok(!HasEntry(APP_OTHER), "The closed registration can still be read\n");
        if (Remove(Folder, APP_ALPHA, g_Folder, L"normal", IDOK, TRUE))
        {
            ok(g_Offers == 0, "Folders are offered although a registration cannot be read\n");
            CheckKept("Unreadable registration");
        }
        ok(RegSetKeySecurity(Key, DACL_SECURITY_INFORMATION, Granted) == ERROR_SUCCESS, "The registration stays closed\n");
    }
    else
        ok(FALSE, "The registration could not be closed: %lu\n", GetLastError());
    LocalFree(Denied);
    LocalFree(Granted);
    RegCloseKey(Key);
    RemoveApp(APP_OTHER);
}

static void
CheckReported(PCSTR Case)
{
    ok(g_Offers == 1, "%s: the left folders were offered %u times\n", Case, g_Offers);
    ok(g_Reports == 1, "%s: %u reports were shown\n", Case, g_Reports);
    ok(wcsstr(g_Report, g_Folder) && wcsstr(g_Report, g_Data), "%s: the report '%ls' does not name both folders\n", Case, g_Report);
    CheckKept(Case);
}

static void
Test_Recycle(IShellFolder *Folder)
{
    HANDLE Lock;

    ok(FixtureNukeOnDelete(&g_User, g_Folder, 1), "The recycle bin could not be turned off\n");
    if (Remove(Folder, APP_ALPHA, g_Folder, L"normal", IDOK, TRUE))
        CheckReported("Recycle bin off");
    ok(FixtureNukeOnDelete(&g_User, g_Folder, 0), "The recycle bin could not be turned on\n");

    /* Whoever holds the folder open keeps it from moving */
    Lock = CreateFileW(g_Folder, FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
                       FILE_FLAG_BACKUP_SEMANTICS, NULL);
    ok(Lock != INVALID_HANDLE_VALUE, "The folder cannot be held: %lu\n", GetLastError());
    if (Lock != INVALID_HANDLE_VALUE)
    {
        if (Remove(Folder, APP_ALPHA, g_Folder, L"normal", IDOK, TRUE))
            CheckReported("Folder in use");
        CloseHandle(Lock);
    }

    if (Remove(Folder, APP_ALPHA, g_Folder, L"normal", IDOK, TRUE))
    {
        ok(g_Reports == 0, "'%ls' is reported\n", g_Report);
        ok(!PathIsDirectoryW(g_Folder) && !PathIsDirectoryW(g_Data), "A chosen folder is still there\n");
        ok(HasFile(g_Shared, L"common.txt"), "The folder of another program is damaged\n");
    }
}

static void
Test_Shared(IShellFolder *Folder)
{
    if (g_Stuck || !Install(APP_OTHER, g_Shared, L"normal"))
        return;
    if (Remove(Folder, APP_SHARED, g_Shared, L"normal", IDOK, TRUE))
    {
        ok(HasEntry(APP_OTHER), "The wrong registration is gone\n");
        ok(g_Offers == 0, "A folder that another program uses is offered\n");
        ok(HasFile(g_Shared, L"common.txt"), "A folder that another program uses is damaged\n");
    }
}

/* The programs that a test starts find its settings through the environment */
static void
ShareUser(void)
{
    WCHAR Path[_countof(g_User.Path)];
    HKEY Key;

    if (!GetEnvironmentVariableW(USER_VARIABLE, Path, _countof(Path)))
        return;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, Path, 0, KEY_ALL_ACCESS, &Key) != ERROR_SUCCESS ||
        RegOverridePredefKey(HKEY_CURRENT_USER, Key) != ERROR_SUCCESS)
        ExitProcess(1);
}

/* What the uninstaller of a test program does: AppsFolder uninstall KEY TOKEN MODE */
static void
Uninstall(PCSTR App, PCSTR Mode)
{
    DWORD Count = UninstallCount() + 1;
    WCHAR Command[2 * MAX_PATH];
    STARTUPINFOW Startup = { sizeof(Startup) };
    PROCESS_INFORMATION Process;
    HANDLE Self;

    SHSetValueW(HKEY_CURRENT_USER, g_CountKey, L"Count", REG_DWORD, &Count, sizeof(Count));
    if (!strcmp(Mode, "interrupted"))
        ExitProcess(1);
    if (!strcmp(Mode, "child"))
    {
        if (!DuplicateHandle(GetCurrentProcess(), GetCurrentProcess(), GetCurrentProcess(), &Self, SYNCHRONIZE, TRUE, 0))
            ExitProcess(1);
        StringCchPrintfW(Command, _countof(Command), L"\"%s\" AppsFolder child %Iu %s", g_Program, (SIZE_T)Self, g_Token);
        if (!CreateProcessW(g_Program, Command, NULL, NULL, TRUE, 0, NULL, NULL, &Startup, &Process))
            ExitProcess(1);
    }
    RegDeleteKeyExW(HKEY_CURRENT_USER, CStringW(UNINSTALL_KEY) + CStringW(App), 0, 0);
    ExitProcess(strcmp(Mode, "failed") ? 0 : 1);
}

static void
EndAfter(PCSTR Parent)
{
    DWORD Ended = 1;

    WaitForSingleObject((HANDLE)(SIZE_T)_strtoui64(Parent, NULL, 10), INFINITE);
    SHSetValueW(HKEY_CURRENT_USER, g_CountKey, L"ChildEnded", REG_DWORD, &Ended, sizeof(Ended));
    ExitProcess(0);
}

static BOOL
Prepare(void)
{
    static const DWORD Yes = 1;
    WCHAR Local[MAX_PATH], Programs[MAX_PATH], Roaming[MAX_PATH], Target[MAX_PATH];
    HKEY Key;

    for (UINT i = 0; i < APPS; i++)
    {
        StringCchPrintfW(g_Apps[i].Key, _countof(g_Apps[i].Key), L"lntapps%u_%s", i, g_Token);
        StringCchPrintfW(g_Apps[i].Title, _countof(g_Apps[i].Title), L"LNT %s %s", g_Apps[i].Name, g_Token);
    }
    if (FAILED(SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, SHGFP_TYPE_CURRENT, Local)) ||
        FAILED(SHGetFolderPathW(NULL, CSIDL_APPDATA, NULL, SHGFP_TYPE_CURRENT, Roaming)) ||
        FAILED(SHGetFolderPathW(NULL, CSIDL_PROGRAMS, NULL, SHGFP_TYPE_CURRENT, Programs)))
        return FALSE;
    StringCchPrintfW(g_Link, _countof(g_Link), L"%s\\%s.lnk", Programs, g_Apps[APP_ALPHA].Title);
    StringCchPrintfW(Programs, _countof(Programs), L"%s\\Programs", Local);
    if (!CreateDirectoryW(Programs, NULL) && GetLastError() != ERROR_ALREADY_EXISTS)
        return FALSE;
    if (GetFileAttributesW(g_Link) != INVALID_FILE_ATTRIBUTES)
    {
        g_Link[0] = UNICODE_NULL;
        return FALSE;
    }
    StringCchPrintfW(g_Folder, _countof(g_Folder), L"%s\\%s", Programs, g_Apps[APP_ALPHA].Title);
    if (!MakeFolder(g_Folder, L"alpha.exe"))
        return FALSE;
    StringCchPrintfW(g_Data, _countof(g_Data), L"%s\\%s", Roaming, g_Apps[APP_ALPHA].Title);
    if (!MakeFolder(g_Data, L"settings.txt"))
        return FALSE;
    StringCchPrintfW(g_Shared, _countof(g_Shared), L"%s\\%s", Programs, g_Apps[APP_SHARED].Title);
    if (!MakeFolder(g_Shared, L"common.txt"))
        return FALSE;
    PathCombineW(Target, g_Folder, L"alpha.exe");
    MakeLink(Target, g_Link);

    if (!Install(APP_ALPHA, g_Folder, L"normal") || !(Key = AddApp(APP_BETA, L"LNT Others")))
        return FALSE;
    RegCloseKey(Key);
    Key = AddApp(APP_GAMMA, L"LNT Others");
    if (!Key)
        return FALSE;
    RegSetKeyValueW(Key, NULL, L"UninstallString", REG_SZ, g_Program, (lstrlenW(g_Program) + 1) * sizeof(WCHAR));
    RegSetKeyValueW(Key, NULL, L"SystemComponent", REG_DWORD, &Yes, sizeof(Yes));
    RegCloseKey(Key);
    Key = AddApp(APP_DELTA, L"LNT Others");
    if (!Key)
        return FALSE;
    RegSetKeyValueW(Key, NULL, L"UninstallString", REG_SZ, g_Program, (lstrlenW(g_Program) + 1) * sizeof(WCHAR));
    RegSetKeyValueW(Key, NULL, L"NoRemove", REG_DWORD, &Yes, sizeof(Yes));
    RegCloseKey(Key);
    return TRUE;
}

static HRESULT
FileData(PCWSTR Path, CComPtr<IDataObject> &Data)
{
    CComHeapPtr<ITEMIDLIST> Pidl;
    CComPtr<IShellFolder> Parent;
    PCUITEMID_CHILD Child;
    HRESULT hr = SHParseDisplayName(Path, NULL, &Pidl, 0, NULL);

    Data.Release();
    if (SUCCEEDED(hr))
        hr = SHBindToParent(Pidl, IID_PPV_ARG(IShellFolder, &Parent), &Child);
    return SUCCEEDED(hr) ? Parent->GetUIObjectOf(NULL, 1, &Child, IID_IDataObject, NULL, (void **)&Data) : hr;
}

static DWORD
DropOn(IDropTarget *Target, IDataObject *Data, DWORD Allowed)
{
    DWORD Effect = Allowed, Dropped = Allowed;
    POINTL Point = { 0, 0 };

    if (Target->DragEnter(Data, MK_LBUTTON, Point, &Effect) != S_OK || !Effect)
    {
        Target->DragLeave();
        return DROPEFFECT_NONE;
    }
    Target->Drop(Data, 0, Point, &Dropped);
    WaitForThreads();
    ok(Effect == Dropped, "The drop returned %lu after %lu\n", Dropped, Effect);
    return Dropped;
}

static const BYTE *
ProgramData(BOOL Installer, BYTE (&Data)[1024])
{
    static const BYTE Nsis[] = { 0xEF, 0xBE, 0xAD, 0xDE, 'N', 'u', 'l', 'l', 's', 'o', 'f', 't', 'I', 'n', 's', 't' };
    IMAGE_DOS_HEADER *Dos = (IMAGE_DOS_HEADER *)Data;
    IMAGE_NT_HEADERS64 *Image = (IMAGE_NT_HEADERS64 *)(Dos + 1);

    ZeroMemory(Data, sizeof(Data));
    Dos->e_magic = IMAGE_DOS_SIGNATURE;
    Dos->e_lfanew = sizeof(*Dos);
    Image->Signature = IMAGE_NT_SIGNATURE;
    Image->FileHeader.Machine = IMAGE_FILE_MACHINE_AMD64;
    Image->FileHeader.SizeOfOptionalHeader = sizeof(Image->OptionalHeader);
    Image->FileHeader.Characteristics = IMAGE_FILE_EXECUTABLE_IMAGE;
    Image->OptionalHeader.Magic = IMAGE_NT_OPTIONAL_HDR64_MAGIC;
    Image->OptionalHeader.Subsystem = IMAGE_SUBSYSTEM_WINDOWS_GUI;
    if (Installer)
        CopyMemory(Data + 516, Nsis, sizeof(Nsis));
    return Data;
}

/* An archive with one stored file, setup.exe */
static BOOL
MakeArchive(PCWSTR Path, const BYTE *Data, DWORD Size)
{
#pragma pack(push, 1)
    struct FIELDS { WORD Version, Flags, Method; DWORD Time, Sum, Packed, Size; WORD Name, Extra; };
    struct LOCAL { DWORD Signature; FIELDS Fields; char Name[9]; } Local = { 0x04034B50 };
    struct CENTRAL
    {
        DWORD Signature; WORD MadeBy; FIELDS Fields; WORD Comment, Disk, Internal; DWORD External, Offset; char Name[9];
    } Central = { 0x02014B50, 20 };
    struct END { DWORD Signature; WORD Disk, First, Here, Count; DWORD Size, Offset; WORD Comment; } End = { 0x06054B50 };
#pragma pack(pop)
    BYTE Archive[2048];
    DWORD Sum = 0xFFFFFFFF;

    for (DWORD i = 0; i < Size; i++)
    {
        Sum ^= Data[i];
        for (UINT Bit = 0; Bit < 8; Bit++)
            Sum = (Sum >> 1) ^ ((Sum & 1) ? 0xEDB88320 : 0);
    }
    Local.Fields = { 20, 0, 0, 0x5A210000, ~Sum, Size, Size, sizeof(Local.Name), 0 };
    Central.Fields = Local.Fields;
    CopyMemory(Local.Name, "setup.exe", sizeof(Local.Name));
    CopyMemory(Central.Name, Local.Name, sizeof(Local.Name));
    End.Here = End.Count = 1;
    End.Size = sizeof(Central);
    End.Offset = sizeof(Local) + Size;
    if (End.Offset + sizeof(Central) + sizeof(End) > sizeof(Archive))
        return FALSE;
    CopyMemory(Archive, &Local, sizeof(Local));
    CopyMemory(Archive + sizeof(Local), Data, Size);
    CopyMemory(Archive + End.Offset, &Central, sizeof(Central));
    CopyMemory(Archive + End.Offset + sizeof(Central), &End, sizeof(End));
    return FixtureFile(Path, Archive, End.Offset + sizeof(Central) + sizeof(End), 0);
}

static BOOL
HasDropped(PCWSTR Name)
{
    HKEY Key;

    if (RegOpenKeyExW(HKEY_CURRENT_USER, CStringW(UNINSTALL_KEY L"LntGetAdd_") + Name, 0, KEY_READ, &Key) != ERROR_SUCCESS)
        return FALSE;
    RegCloseKey(Key);
    return TRUE;
}

/* The registration that the add made under the random name, with the file that it installed */
static BOOL
IsInstalled(PCWSTR Name, PCWSTR Folder, PCWSTR File)
{
    WCHAR Path[MAX_PATH], Location[MAX_PATH] = L"", Target[MAX_PATH] = L"";
    DWORD Size = sizeof(Location), TargetSize = sizeof(Target);
    CStringW Key = CStringW(UNINSTALL_KEY L"LntGetAdd_") + Name;
    BOOL Good = PathCombineW(Path, Folder, File) &&
                RegGetValueW(HKEY_CURRENT_USER, Key, L"InstallLocation", RRF_RT_REG_SZ, NULL, Location, &Size) == ERROR_SUCCESS &&
                RegGetValueW(HKEY_CURRENT_USER, Key, L"TargetFullPath", RRF_RT_REG_SZ, NULL, Target, &TargetSize) == ERROR_SUCCESS &&
                !lstrcmpiW(Location, Folder) && !lstrcmpiW(Target, Path) && HasFile(Folder, File);

    ok(Good, "%ls was not added as %ls: '%ls', '%ls'\n", Name, Path, Location, Target);
    return Good;
}

static void
DropFile(IDropTarget *Target, PCWSTR Path, DWORD Expected)
{
    CComPtr<IDataObject> Data;
    DWORD Effect;
    HRESULT hr = FileData(Path, Data);

    ok(hr == S_OK, "No data for %ls: 0x%lx\n", Path, hr);
    if (FAILED(hr))
        return;
    Effect = DropOn(Target, Data, DROPEFFECT_COPY | DROPEFFECT_MOVE);
    ok(Effect == Expected, "%ls returned %lu\n", Path, Effect);
}

static void
UninstallDropped(IShellFolder *Folder, PCWSTR Name)
{
    CComHeapPtr<ITEMIDLIST> Item;
    HRESULT hr;

    ok(FindItem(Folder, Name, Item) == 1, "The program is not shown once\n");
    if (!Item)
        return;
    Reset(IDYES, IDCANCEL, FALSE);
    hr = Invoke(Folder, Item, "uninstall", 0);
    ok(hr == S_OK, "The removal returned 0x%lx\n", hr);
    WaitForThreads();
    ok(!HasDropped(Name), "The program is still registered\n");
}

static void
Test_Drop(IShellFolder *Folder)
{
    CComPtr<IDropTarget> Target;
    CComPtr<IDataObject> Data;
    CComHeapPtr<ITEMIDLIST> Item;
    WCHAR Source[MAX_PATH], Name[64], File[72], Program[MAX_PATH], Text[MAX_PATH], Archive[MAX_PATH], Setup[MAX_PATH];
    WCHAR Installed[MAX_PATH], Letter[MAX_PATH], Programs[MAX_PATH];
    BYTE Bytes[1024];
    BOOL Free;
    HRESULT hr = Folder->CreateViewObject(NULL, IID_PPV_ARG(IDropTarget, &Target));

    ok(hr == S_OK, "The folder has no drop target: 0x%lx\n", hr);
    if (FAILED(hr))
        return;
    SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, SHGFP_TYPE_CURRENT, Programs);
    PathAppendW(Programs, L"Programs");
    StringCchPrintfW(Name, _countof(Name), L"LNT Dropped %s", g_Token);
    StringCchPrintfW(File, _countof(File), L"%s.exe", Name);
    PathCombineW(Installed, Programs, Name);
    Free = !HasDropped(Name) && GetFileAttributesW(Installed) == INVALID_FILE_ATTRIBUTES;
    if (!Free || !FixtureFolder(NULL, L"lntdrop_", &Source))
    {
        ok(FALSE, "No folder for the dropped files: %lu\n", GetLastError());
        return;
    }
    PathCombineW(Program, Source, File);
    PathCombineW(Text, Source, L"text.txt");
    PathCombineW(Archive, Source, L"archive.zip");
    PathCombineW(Setup, Source, L"setup.exe");
    PathCombineW(Letter, Installed, L"letter.txt");
    if (!FixtureFile(Text, "text", 4, 0) || !MakeArchive(Archive, ProgramData(TRUE, Bytes), sizeof(Bytes)) ||
        !FixtureFile(Setup, Bytes, sizeof(Bytes), 0) || !FixtureFile(Program, ProgramData(FALSE, Bytes), sizeof(Bytes), 0))
    {
        ok(FALSE, "No files to drop: %lu\n", GetLastError());
        FixtureRemoveFolder(Source);
        return;
    }

    Reset(IDNO, IDCANCEL, FALSE);
    DropFile(Target, Text, DROPEFFECT_NONE);
    if (FindItem(Folder, g_Apps[APP_DELTA].Title, Item) &&
        SUCCEEDED(Folder->GetUIObjectOf(NULL, 1, (PCUITEMID_CHILD_ARRAY)&Item, IID_IDataObject, NULL, (void **)&Data)))
        ok(DropOn(Target, Data, DROPEFFECT_COPY) == DROPEFFECT_NONE, "A program of the folder is accepted\n");
    if (FileData(Program, Data) == S_OK)
        ok(DropOn(Target, Data, DROPEFFECT_MOVE) == DROPEFFECT_NONE, "The program would be moved\n");

    DropFile(Target, Setup, DROPEFFECT_COPY);
    ok(g_Questions == 1 && g_Reports == 0, "The installer: %u questions, %u messages\n", g_Questions, g_Reports);
    ok(!HasDropped(L"setup"), "The installer was added\n");

    /* Opening the archive would not start the installer, so the user is told what to do */
    Reset(IDYES, IDCANCEL, FALSE);
    DropFile(Target, Archive, DROPEFFECT_COPY);
    ok(g_Questions == 0 && g_Reports == 1, "The installer in an archive: %u questions, %u messages\n", g_Questions, g_Reports);
    ok(StrStrW(g_Report, L"archive.zip") != NULL, "The message is about something else: %ls\n", g_Report);

    Reset(IDNO, IDCANCEL, FALSE);
    DropFile(Target, Program, DROPEFFECT_COPY);
    ok(g_Questions == 0 && g_Reports == 0, "The program: %u questions, %u messages\n", g_Questions, g_Reports);
    ok(HasFile(Installed, File), "The program was not copied\n");
    ok(HasFile(Source, File), "The original is gone\n");
    if (IsInstalled(Name, Installed, File))
    {
        UninstallDropped(Folder, Name);
        ok(GetFileAttributesW(Installed) == INVALID_FILE_ATTRIBUTES, "The folder of the program is still there\n");
        ok(g_Offers == 0 && g_Reports == 0, "Nothing is left, but %u lists and %u messages came\n", g_Offers, g_Reports);

        if (!HasDropped(Name) && GetFileAttributesW(Installed) == INVALID_FILE_ATTRIBUTES)
        {
            Reset(IDNO, IDCANCEL, FALSE);
            DropFile(Target, Program, DROPEFFECT_COPY);
            if (IsInstalled(Name, Installed, File) && FixtureFile(Letter, "mine", 4, 0))
            {
                UninstallDropped(Folder, Name);
                ok(HasFile(Installed, L"letter.txt") && !HasFile(Installed, File), "The wrong files are gone\n");
                ok(OfferOf(Installed) >= 0 || (g_Reports == 1 && StrStrIW(g_Report, Installed)),
                   "The user does not learn that %ls is kept\n", Installed);
                DeleteFileW(Letter);
                ok(RemoveDirectoryW(Installed), "More than the document is left: %lu\n", GetLastError());
            }
            else
                ok(FALSE, "No second program with a document: %lu\n", GetLastError());
        }
    }
    FixtureRemoveFolder(Source);
}

static void
Test_Link(IShellFolder *Folder)
{
    /* The link opens a file of the folder, which therefore counts as used until the link is gone */
    if (Remove(Folder, APP_ALPHA, g_Folder, L"normal", IDOK, TRUE))
    {
        ok(g_Offers == 1 && g_Offered.GetSize() == 1 && OfferOf(g_Data) == 0,
           "A folder that a Start menu link opens is offered\n");
        ok(HasFile(g_Folder, L"alpha.exe"), "A folder that a Start menu link opens is damaged\n");
        ok(!PathIsDirectoryW(g_Data), "The chosen settings folder is still there\n");
        ok(MakeFolder(g_Data, L"settings.txt"), "The settings folder could not be made again: %lu\n", GetLastError());
    }
    ok(DeleteFileW(g_Link), "The link could not be deleted: %lu\n", GetLastError());
}

#define WORDS_8 L" x x x x x x x x"
#define WORDS_64 WORDS_8 WORDS_8 WORDS_8 WORDS_8 WORDS_8 WORDS_8 WORDS_8 WORDS_8

/* Links that the Applications folder does not show still tell that somebody uses a folder */
static void
Test_UnseenLinks(IShellFolder *Folder)
{
    static const struct { PCSTR Case; PCWSTR File; DWORD Attributes; BOOL Data; PCWSTR Arguments, Folder; } Links[] =
    {
        { "Hidden link to another program", L"other.exe", FILE_ATTRIBUTE_HIDDEN, TRUE },
        { "Link to a document", L"manual.txt", FILE_ATTRIBUTE_NORMAL, TRUE },
        { "Hidden link with an unknown target", NULL, FILE_ATTRIBUTE_HIDDEN, FALSE },
        { "Command with a variable", L"other.exe", FILE_ATTRIBUTE_NORMAL, TRUE, L"/c \"%%LOCALAPPDATA%%\\Programs\\%s\\other.exe\"" },
        { "Command without quotes", L"other.exe", FILE_ATTRIBUTE_NORMAL, TRUE, L"/c %%LOCALAPPDATA%%\\Programs\\%s\\other.exe /quiet" },
        { "Command with a relative path", L"other.exe", FILE_ATTRIBUTE_NORMAL, TRUE, L"/c \"%s\\other.exe\"", L"%%LOCALAPPDATA%%\\Programs" },
        { "Command with a relative file name with spaces", L"data file.ini", FILE_ATTRIBUTE_NORMAL, TRUE, L"/c \"%s\\data file.ini\" /q",
          L"%%LOCALAPPDATA%%\\Programs" },
        { "Command that works in the folder", L"other.exe", FILE_ATTRIBUTE_NORMAL, TRUE, L"/c", L"%%LOCALAPPDATA%%\\Programs\\%s" },
        { "Command with more names than anybody needs", L"other.exe", FILE_ATTRIBUTE_NORMAL, FALSE,
          L"/c" WORDS_64 WORDS_64 WORDS_64 WORDS_64 L" x", L"%%LOCALAPPDATA%%" },
        { "Command with an unknown variable", L"other.exe", FILE_ATTRIBUTE_NORMAL, FALSE, L"/c %%LNT_NO_SUCH_VARIABLE%%\\other.exe" },
    };

    for (UINT i = 0; i < _countof(Links); i++)
    {
        WCHAR Target[MAX_PATH], Link[MAX_PATH], Command[MAX_PATH], Arguments[3 * MAX_PATH] = L"", Working[MAX_PATH] = L"";

        GetSystemDirectoryW(Command, _countof(Command));
        PathAppendW(Command, L"cmd.exe");
        if (Links[i].Arguments)
            StringCchPrintfW(Arguments, _countof(Arguments), Links[i].Arguments, PathFindFileNameW(g_Folder));
        if (Links[i].Folder)
            StringCchPrintfW(Working, _countof(Working), Links[i].Folder, PathFindFileNameW(g_Folder));
        StringCchPrintfW(Link, _countof(Link), L"%.*s unseen.lnk", lstrlenW(g_Link) - 4, g_Link);
        if (GetFileAttributesW(Link) != INVALID_FILE_ATTRIBUTES ||
            (Links[i].File && (!PathCombineW(Target, g_Folder, Links[i].File) || !FixtureFile(Target, "x", 1, 0))))
        {
            ok(FALSE, "%s: no files: %lu\n", Links[i].Case, GetLastError());
            return;
        }
        MakeLink(Links[i].Arguments ? Command : Links[i].File ? Target : NULL, Link, Arguments, Working);
        ok(SetFileAttributesW(Link, Links[i].Attributes), "%s: no attributes: %lu\n", Links[i].Case, GetLastError());
        if (Remove(Folder, APP_ALPHA, g_Folder, L"normal", IDCANCEL, FALSE))
        {
            ok(OfferOf(g_Folder) < 0, "%s: the folder is offered\n", Links[i].Case);
            ok((OfferOf(g_Data) >= 0) == Links[i].Data, "%s: the settings are %s\n", Links[i].Case,
               Links[i].Data ? "not offered" : "offered");
            CheckKept(Links[i].Case);
        }
        ok(DeleteFileW(Link), "%s: the link stays: %lu\n", Links[i].Case, GetLastError());
        if (Links[i].File)
            DeleteFileW(Target);
    }
}

START_TEST(AppsFolder)
{
    CComPtr<IShellItem> Known;
    CComPtr<IShellFolder> Folder;
    HWINEVENTHOOK Hook;
    PFN_REFERENCE pSetReference;
    char **Arguments;
    int Count = winetest_get_mainargs(&Arguments);
    BOOL Ended;
    HRESULT hr;

    GetModuleFileNameW(NULL, g_Program, _countof(g_Program));
    if (Count >= 5 && (!strcmp(Arguments[2], "uninstall") || !strcmp(Arguments[2], "child")))
    {
        StringCchCopyW(g_Token, _countof(g_Token), CStringW(Arguments[4]));
        StringCchPrintfW(g_CountKey, _countof(g_CountKey), COUNT_KEY L"%s", g_Token);
        ShareUser();
        if (!strcmp(Arguments[2], "child"))
            EndAfter(Arguments[3]);
        Uninstall(Arguments[3], Count >= 6 ? Arguments[5] : "normal");
    }
    pSetReference = (PFN_REFERENCE)GetProcAddress(LoadLibraryW(L"shcore.dll"), "SetProcessReference");
    ok(pSetReference != NULL, "SetProcessReference is missing\n");
    CoInitialize(NULL);
    if (!FixtureToken(&g_Token) || FAILED(StringCchPrintfW(g_CountKey, _countof(g_CountKey), COUNT_KEY L"%s", g_Token)) ||
        !FixtureUserBegin(&g_User, NULL) || !SetEnvironmentVariableW(USER_VARIABLE, g_User.Path) ||
        !FixtureKey(HKEY_CURRENT_USER, 0, g_CountKey, NULL))
    {
        ok(FALSE, "The test has no names and settings of its own\n");
        ok(FixtureUserEnd(&g_User), "The settings of the test are left\n");
        CoUninitialize();
        return;
    }
    if (Prepare())
    {
        hr = SHGetKnownFolderItem(FOLDERID_AppsFolder, KF_FLAG_DEFAULT, NULL, IID_PPV_ARG(IShellItem, &Known));
        ok(hr == S_OK, "The known folder returned 0x%lx\n", hr);
        if (SUCCEEDED(hr))
            hr = Known->BindToHandler(NULL, BHID_SFObject, IID_PPV_ARG(IShellFolder, &Folder));
        ok(hr == S_OK, "The folder returned 0x%lx\n", hr);
        Hook = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_SHOW, NULL, DialogShown, GetCurrentProcessId(), 0,
                               WINEVENT_OUTOFCONTEXT);
        ok(Hook != NULL, "No event hook: %lu\n", GetLastError());
        if (Folder && Hook && pSetReference)
        {
            pSetReference(&g_Threads);
            Test_List(Folder);
            Test_Question(Folder);
            Test_Link(Folder);
            Test_UnseenLinks(Folder);
            Test_Leftovers(Folder);
            Test_NoOffer(Folder);
            Test_Recycle(Folder);
            Test_Shared(Folder);

            /* lntget is a process of its own with the settings of the user: this part shares them, under random names */
            for (UINT i = 0; i < APPS; i++)
            {
                if (g_Apps[i].Root == HKEY_CURRENT_USER)
                    RemoveApp(i);
            }
            SetEnvironmentVariableW(USER_VARIABLE, NULL);
            Ended = FixtureUserEnd(&g_User);
            ok(Ended, "The settings of the test are left\n");
            if (Ended)
                Test_Drop(Folder);
            pSetReference(NULL);
        }
        if (Hook)
            UnhookWinEvent(Hook);
        Folder.Release();
        Known.Release();
    }
    else
        ok(FALSE, "The programs of the test could not be made: %lu\n", GetLastError());
    for (UINT i = 0; i < APPS; i++)
        RemoveApp(i);
    SetEnvironmentVariableW(USER_VARIABLE, NULL);
    ok(FixtureUserEnd(&g_User), "The settings of the test are left\n");
    if (g_Link[0])
        DeleteFileW(g_Link);
    if (g_Folder[0])
        FixtureRemoveFolder(g_Folder);
    if (g_Data[0])
        FixtureRemoveFolder(g_Data);
    if (g_Shared[0])
        FixtureRemoveFolder(g_Shared);
    CoUninitialize();
}
