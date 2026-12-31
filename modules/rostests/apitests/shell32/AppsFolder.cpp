/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests which programs the Applications folder shows, how it uninstalls one and which folders it offers to recycle
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "shelltest.h"
#include <atlstr.h>
#include <atlsimpcoll.h>
#include <knownfolders.h>
#include <shellutils.h>
#include <strsafe.h>

#define UNINSTALL_KEY L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\"
#define COUNT_KEY L"Software\\LntAppsFolderTest"
#define LEFTOVER_LIST 502

typedef void (WINAPI *PFN_REFERENCE)(IUnknown *);

static WCHAR g_Program[MAX_PATH], g_Folder[MAX_PATH], g_Data[MAX_PATH], g_Shared[MAX_PATH], g_Link[MAX_PATH];
static int g_Answer, g_LeftoverAnswer;
static UINT g_Questions, g_Offers;
static CSimpleArray<CStringW> g_Offered;
static CSimpleArray<BOOL> g_Ticked;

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
UninstallCount(void)
{
    DWORD Count = 0, Size = sizeof(Count);

    SHGetValueW(HKEY_CURRENT_USER, COUNT_KEY, L"Count", NULL, &Count, &Size);
    return Count;
}

static void
SetText(HKEY Root, REGSAM View, PCWSTR App, PCWSTR Value, PCWSTR Text)
{
    CStringW Path = CStringW(UNINSTALL_KEY) + App;
    HKEY Key;
    LONG Error = RegCreateKeyExW(Root, Path, 0, NULL, 0, KEY_WRITE | View, NULL, &Key, NULL);

    ok(Error == ERROR_SUCCESS, "Cannot create %ls: %ld\n", (PCWSTR)Path, Error);
    if (Error != ERROR_SUCCESS)
        return;
    RegSetValueExW(Key, Value, 0, REG_SZ, (const BYTE *)Text, (lstrlenW(Text) + 1) * sizeof(WCHAR));
    RegCloseKey(Key);
}

static void
SetNumber(HKEY Root, REGSAM View, PCWSTR App, PCWSTR Value, DWORD Number)
{
    HKEY Key;

    if (RegOpenKeyExW(Root, CStringW(UNINSTALL_KEY) + App, 0, KEY_WRITE | View, &Key) != ERROR_SUCCESS)
        return;
    RegSetValueExW(Key, Value, 0, REG_DWORD, (const BYTE *)&Number, sizeof(Number));
    RegCloseKey(Key);
}

static BOOL
HasEntry(PCWSTR App)
{
    HKEY Key;

    if (RegOpenKeyExW(HKEY_CURRENT_USER, CStringW(UNINSTALL_KEY) + App, 0, KEY_READ, &Key) != ERROR_SUCCESS)
        return FALSE;
    RegCloseKey(Key);
    return TRUE;
}

static void
Install(PCWSTR App, PCWSTR Name, PCWSTR Location)
{
    CStringW Command;

    Command.Format(L"\"%s\" AppsFolder uninstall %s", g_Program, App);
    SetText(HKEY_CURRENT_USER, 0, App, L"DisplayName", Name);
    SetText(HKEY_CURRENT_USER, 0, App, L"Publisher", L"LNT Tests");
    SetText(HKEY_CURRENT_USER, 0, App, L"DisplayVersion", L"1.10");
    SetText(HKEY_CURRENT_USER, 0, App, L"InstallLocation", Location);
    SetText(HKEY_CURRENT_USER, 0, App, L"UninstallString", Command);
}

static BOOL
MakeFile(PCWSTR Folder, PCWSTR Name)
{
    WCHAR Path[MAX_PATH];
    HANDLE File;

    if (SHCreateDirectoryExW(NULL, Folder, NULL) != ERROR_SUCCESS && !PathIsDirectoryW(Folder))
        return FALSE;
    PathCombineW(Path, Folder, Name);
    File = CreateFileW(Path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (File == INVALID_HANDLE_VALUE)
        return FALSE;
    CloseHandle(File);
    return TRUE;
}

static void
MakeLink(PCWSTR Target)
{
    CComPtr<IShellLinkW> Link;
    CComPtr<IPersistFile> File;
    HRESULT hr = CoCreateInstance(CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, IID_PPV_ARG(IShellLinkW, &Link));

    if (SUCCEEDED(hr))
        hr = Link->SetPath(Target);
    if (SUCCEEDED(hr))
        hr = Link->QueryInterface(IID_PPV_ARG(IPersistFile, &File));
    if (SUCCEEDED(hr))
        hr = File->Save(g_Link, TRUE);
    ok(hr == S_OK, "Cannot write %ls: 0x%lx\n", g_Link, hr);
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
            g_Ticked.Add(ListView_GetCheckState(List, i));
        }
        PostMessageW(Window, WM_COMMAND, g_LeftoverAnswer, 0);
    }
    else if (GetDlgItem(Window, IDYES))
    {
        g_Questions++;
        PostMessageW(Window, WM_COMMAND, g_Answer, 0);
    }
}

static void
WaitForThreads(void)
{
    MSG Message;

    while (g_Threads.Busy())
    {
        MsgWaitForMultipleObjects(1, &g_Threads.m_Free, FALSE, INFINITE, QS_ALLINPUT);
        while (PeekMessageW(&Message, NULL, 0, 0, PM_REMOVE))
            DispatchMessageW(&Message);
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
Reset(int Answer, int LeftoverAnswer)
{
    g_Answer = Answer;
    g_LeftoverAnswer = LeftoverAnswer;
    g_Questions = 0;
    g_Offers = 0;
    g_Offered.RemoveAll();
    g_Ticked.RemoveAll();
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

    Count = FindItem(Folder, L"LNT Alpha", Item);
    ok(Count == 1, "The program with a link and a registration is shown %u times\n", Count);
    if (Count)
    {
        ok(CanDelete(Folder, Item), "The program cannot be uninstalled\n");
        ok(HasVerb(Folder, Item, L"open"), "The program cannot be opened\n");
        ok(HasVerb(Folder, Item, L"uninstall"), "The menu does not uninstall the program\n");
    }
    Count = FindItem(Folder, L"LNT Beta", Item);
    ok(Count == 1, "The 32-bit program is shown %u times\n", Count);
    if (Count)
    {
        ok(!CanDelete(Folder, Item), "A program without an uninstaller can be deleted\n");
        ok(!HasVerb(Folder, Item, L"uninstall"), "A program without an uninstaller can be uninstalled\n");
    }
    Count = FindItem(Folder, L"LNT Gamma", Item);
    ok(Count == 0, "The hidden component is shown %u times\n", Count);
    Count = FindItem(Folder, L"LNT Delta", Item);
    ok(Count == 1, "The 64-bit program is shown %u times\n", Count);
    if (Count)
        ok(!CanDelete(Folder, Item), "A program that refuses removal can be deleted\n");
}

static void
Test_Question(IShellFolder *Folder)
{
    CComHeapPtr<ITEMIDLIST> Item;
    HRESULT hr;

    if (!FindItem(Folder, L"LNT Alpha", Item))
        return;
    Reset(IDYES, IDCANCEL);
    hr = Invoke(Folder, Item, "delete", CMIC_MASK_FLAG_NO_UI);
    ok(FAILED(hr), "A silent deletion returned 0x%lx\n", hr);
    ok(g_Questions == 0, "A silent deletion asked %u questions\n", g_Questions);
    ok(UninstallCount() == 0, "A silent deletion started the uninstaller\n");

    Reset(IDNO, IDCANCEL);
    hr = Invoke(Folder, Item, "uninstall", 0);
    ok(hr == HRESULT_FROM_WIN32(ERROR_CANCELLED), "The refused removal returned 0x%lx\n", hr);
    ok(g_Questions == 1, "%u questions were asked\n", g_Questions);
    WaitForThreads();
    ok(UninstallCount() == 0, "The uninstaller started after No\n");
    ok(HasEntry(L"lntapps_a"), "The refused removal removed the registration\n");
    ok(PathIsDirectoryW(g_Folder) && PathIsDirectoryW(g_Data), "The refused removal removed a folder\n");
}

static void
Test_Leftovers(IShellFolder *Folder)
{
    CComHeapPtr<ITEMIDLIST> Item;
    HRESULT hr;
    int Program, Data;

    if (!FindItem(Folder, L"LNT Alpha", Item))
        return;
    Reset(IDYES, IDCANCEL);
    hr = Invoke(Folder, Item, "delete", 0);
    ok(hr == S_OK, "The removal returned 0x%lx\n", hr);
    WaitForThreads();
    ok(g_Questions == 1, "%u questions were asked\n", g_Questions);
    ok(UninstallCount() == 1, "The uninstaller ran %lu times\n", UninstallCount());
    ok(!HasEntry(L"lntapps_a"), "The registration is still there\n");
    ok(g_Offers == 1, "The left folders were offered %u times\n", g_Offers);
    Program = OfferOf(g_Folder);
    Data = OfferOf(g_Data);
    ok(g_Offered.GetSize() == 2, "%d folders are offered\n", g_Offered.GetSize());
    ok(Program >= 0 && g_Ticked[Program], "The program's own folder is not offered and ticked\n");
    ok(Data >= 0 && !g_Ticked[Data], "The settings folder is not offered without a tick\n");
    ok(PathIsDirectoryW(g_Folder) && PathIsDirectoryW(g_Data), "A folder that is kept is gone\n");

    Install(L"lntapps_a", L"LNT Alpha", g_Folder);
    if (!FindItem(Folder, L"LNT Alpha", Item))
        return;
    Reset(IDYES, IDOK);
    hr = Invoke(Folder, Item, "uninstall", 0);
    ok(hr == S_OK, "The second removal returned 0x%lx\n", hr);
    WaitForThreads();
    ok(UninstallCount() == 2, "The uninstaller ran %lu times\n", UninstallCount());
    ok(!PathIsDirectoryW(g_Folder), "The ticked folder is still there\n");
    ok(PathIsDirectoryW(g_Data), "The folder without a tick is gone\n");
    ok(PathIsDirectoryW(g_Shared), "The folder of another program is gone\n");
}

static void
Test_Shared(IShellFolder *Folder)
{
    CComHeapPtr<ITEMIDLIST> Item;
    HRESULT hr;

    Install(L"lntapps_e", L"LNT Shared", g_Shared);
    Install(L"lntapps_f", L"LNT Other", g_Shared);
    if (FindItem(Folder, L"LNT Shared", Item))
    {
        Reset(IDYES, IDOK);
        hr = Invoke(Folder, Item, "uninstall", 0);
        ok(hr == S_OK, "The removal returned 0x%lx\n", hr);
        WaitForThreads();
        ok(!HasEntry(L"lntapps_e") && HasEntry(L"lntapps_f"), "The wrong registration is gone\n");
        ok(g_Offers == 0, "A folder that another program uses is offered\n");
        ok(PathIsDirectoryW(g_Shared), "A folder that another program uses is gone\n");
    }
    else
        ok(FALSE, "The program without a link is missing\n");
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

static void
MakeProgram(PCWSTR Path, BOOL Installer)
{
    static const BYTE Nsis[] = { 0xEF, 0xBE, 0xAD, 0xDE, 'N', 'u', 'l', 'l', 's', 'o', 'f', 't', 'I', 'n', 's', 't' };
    BYTE Data[1024] = { 0 };
    IMAGE_DOS_HEADER *Dos = (IMAGE_DOS_HEADER *)Data;
    IMAGE_NT_HEADERS64 *Image = (IMAGE_NT_HEADERS64 *)(Dos + 1);
    HANDLE File = CreateFileW(Path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    DWORD Written = 0;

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
    ok(WriteFile(File, Data, sizeof(Data), &Written, NULL), "Cannot write %ls: %lu\n", Path, GetLastError());
    CloseHandle(File);
}

static void
Test_Drop(IShellFolder *Folder)
{
    static const WCHAR Added[] = L"LntGetAdd_LNT Dropped";
    CComPtr<IDropTarget> Target;
    CComPtr<IDataObject> Data;
    CComHeapPtr<ITEMIDLIST> Item;
    WCHAR Temp[MAX_PATH], Program[MAX_PATH], Text[MAX_PATH], Copy[MAX_PATH];
    DWORD Effect;
    HRESULT hr = Folder->CreateViewObject(NULL, IID_PPV_ARG(IDropTarget, &Target));

    ok(hr == S_OK, "The folder has no drop target: 0x%lx\n", hr);
    if (FAILED(hr))
        return;
    GetTempPathW(_countof(Temp), Temp);
    PathCombineW(Program, Temp, L"LNT Dropped.exe");
    PathCombineW(Text, Temp, L"LNT Dropped.txt");
    StringCchCopyW(Copy, _countof(Copy), g_Shared);
    PathRemoveFileSpecW(Copy);
    PathAppendW(Copy, L"LNT Dropped\\LNT Dropped.exe");
    ok(MakeFile(Temp, L"LNT Dropped.txt"), "No text file: %lu\n", GetLastError());

    Reset(IDNO, IDCANCEL);
    ok(FileData(Text, Data) == S_OK, "No data for the text file\n");
    if (Data)
        ok(DropOn(Target, Data, DROPEFFECT_COPY | DROPEFFECT_MOVE) == DROPEFFECT_NONE, "A text file is accepted\n");
    if (FindItem(Folder, L"LNT Delta", Item) &&
        SUCCEEDED(Folder->GetUIObjectOf(NULL, 1, (PCUITEMID_CHILD_ARRAY)&Item, IID_IDataObject, NULL, (void **)&Data)))
        ok(DropOn(Target, Data, DROPEFFECT_COPY) == DROPEFFECT_NONE, "A program of the folder is accepted\n");

    MakeProgram(Program, TRUE);
    ok(FileData(Program, Data) == S_OK, "No data for the program\n");
    if (Data)
    {
        ok(DropOn(Target, Data, DROPEFFECT_MOVE) == DROPEFFECT_NONE, "The program would be moved\n");
        Effect = DropOn(Target, Data, DROPEFFECT_COPY | DROPEFFECT_MOVE);
        ok(Effect == DROPEFFECT_COPY, "The installer returned %lu\n", Effect);
        ok(g_Questions == 1, "%u questions were asked about the installer\n", g_Questions);
        ok(!PathFileExistsW(Copy) && !HasEntry(Added), "The installer was added\n");

        Reset(IDNO, IDCANCEL);
        MakeProgram(Program, FALSE);
        Effect = DropOn(Target, Data, DROPEFFECT_COPY | DROPEFFECT_MOVE);
        ok(Effect == DROPEFFECT_COPY, "The program returned %lu\n", Effect);
        ok(g_Questions == 0, "%u questions were asked about the program\n", g_Questions);
        ok(PathFileExistsW(Copy), "The program was not copied\n");
        ok(PathFileExistsW(Program), "The original is gone\n");
        ok(FindItem(Folder, L"LNT Dropped", Item) == 1, "The program is not shown once\n");
        if (Item && HasEntry(Added))
        {
            Reset(IDYES, IDCANCEL);
            hr = Invoke(Folder, Item, "uninstall", 0);
            ok(hr == S_OK, "The removal returned 0x%lx\n", hr);
            WaitForThreads();
            ok(!PathFileExistsW(Copy) && !HasEntry(Added), "The program is still there\n");
            ok(g_Offers == 0, "%u lists of left folders were shown\n", g_Offers);
        }
    }
    DeleteFileW(Program);
    DeleteFileW(Text);
}

static void
Clean(void)
{
    static const PCWSTR Apps[] = { L"lntapps_a", L"lntapps_b", L"lntapps_c", L"lntapps_d", L"lntapps_e", L"lntapps_f" };
    WCHAR Path[MAX_PATH];

    for (UINT i = 0; i < _countof(Apps); i++)
    {
        CStringW Key = CStringW(UNINSTALL_KEY) + Apps[i];

        RegDeleteKeyExW(HKEY_CURRENT_USER, Key, 0, 0);
        RegDeleteKeyExW(HKEY_LOCAL_MACHINE, Key, KEY_WOW64_32KEY, 0);
        RegDeleteKeyExW(HKEY_LOCAL_MACHINE, Key, KEY_WOW64_64KEY, 0);
    }
    RegDeleteKeyW(HKEY_CURRENT_USER, COUNT_KEY);
    DeleteFileW(g_Link);
    DeleteFileW(PathCombineW(Path, g_Folder, L"alpha.exe"));
    RemoveDirectoryW(g_Folder);
    DeleteFileW(PathCombineW(Path, g_Data, L"settings.txt"));
    RemoveDirectoryW(g_Data);
    DeleteFileW(PathCombineW(Path, g_Shared, L"common.txt"));
    RemoveDirectoryW(g_Shared);
}

static void
Uninstall(PCSTR App)
{
    DWORD Count = UninstallCount() + 1;

    SHSetValueW(HKEY_CURRENT_USER, COUNT_KEY, L"Count", REG_DWORD, &Count, sizeof(Count));
    RegDeleteKeyExW(HKEY_CURRENT_USER, CStringW(UNINSTALL_KEY) + CStringW(App), 0, 0);
}

START_TEST(AppsFolder)
{
    CComPtr<IShellItem> Known;
    CComPtr<IShellFolder> Folder;
    HWINEVENTHOOK Hook;
    WCHAR Target[MAX_PATH];
    PFN_REFERENCE pSetReference;
    char **Arguments;
    HRESULT hr;

    if (winetest_get_mainargs(&Arguments) >= 4 && !strcmp(Arguments[2], "uninstall"))
    {
        Uninstall(Arguments[3]);
        return;
    }
    pSetReference = (PFN_REFERENCE)GetProcAddress(LoadLibraryW(L"shcore.dll"), "SetProcessReference");
    CoInitialize(NULL);
    GetModuleFileNameW(NULL, g_Program, _countof(g_Program));
    SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, SHGFP_TYPE_CURRENT, g_Folder);
    PathAppendW(g_Folder, L"Programs\\LNT Shared Folder");
    StringCchCopyW(g_Shared, _countof(g_Shared), g_Folder);
    PathRemoveFileSpecW(g_Folder);
    PathAppendW(g_Folder, L"LNT Alpha");
    SHGetFolderPathW(NULL, CSIDL_APPDATA, NULL, SHGFP_TYPE_CURRENT, g_Data);
    PathAppendW(g_Data, L"LNT Alpha");
    SHGetFolderPathW(NULL, CSIDL_PROGRAMS, NULL, SHGFP_TYPE_CURRENT, g_Link);
    PathAppendW(g_Link, L"LNT Alpha.lnk");
    Clean();

    ok(MakeFile(g_Folder, L"alpha.exe") && MakeFile(g_Data, L"settings.txt") && MakeFile(g_Shared, L"common.txt"),
       "The folders of the test could not be made: %lu\n", GetLastError());
    PathCombineW(Target, g_Folder, L"alpha.exe");
    MakeLink(Target);
    Install(L"lntapps_a", L"LNT Alpha", g_Folder);
    SetText(HKEY_LOCAL_MACHINE, KEY_WOW64_32KEY, L"lntapps_b", L"DisplayName", L"LNT Beta");
    SetText(HKEY_CURRENT_USER, 0, L"lntapps_c", L"DisplayName", L"LNT Gamma");
    SetText(HKEY_CURRENT_USER, 0, L"lntapps_c", L"UninstallString", g_Program);
    SetNumber(HKEY_CURRENT_USER, 0, L"lntapps_c", L"SystemComponent", 1);
    SetText(HKEY_LOCAL_MACHINE, KEY_WOW64_64KEY, L"lntapps_d", L"DisplayName", L"LNT Delta");
    SetText(HKEY_LOCAL_MACHINE, KEY_WOW64_64KEY, L"lntapps_d", L"UninstallString", g_Program);
    SetNumber(HKEY_LOCAL_MACHINE, KEY_WOW64_64KEY, L"lntapps_d", L"NoRemove", 1);

    hr = SHGetKnownFolderItem(FOLDERID_AppsFolder, KF_FLAG_DEFAULT, NULL, IID_PPV_ARG(IShellItem, &Known));
    ok(hr == S_OK, "The known folder returned 0x%lx\n", hr);
    if (SUCCEEDED(hr))
        hr = Known->BindToHandler(NULL, BHID_SFObject, IID_PPV_ARG(IShellFolder, &Folder));
    ok(hr == S_OK, "The folder returned 0x%lx\n", hr);
    Hook = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_SHOW, NULL, DialogShown, GetCurrentProcessId(), 0, WINEVENT_OUTOFCONTEXT);
    ok(Hook != NULL, "No event hook: %lu\n", GetLastError());
    ok(pSetReference != NULL, "SetProcessReference is missing\n");
    if (Folder && Hook && pSetReference)
    {
        pSetReference(&g_Threads);
        Test_List(Folder);
        Test_Question(Folder);
        Test_Leftovers(Folder);
        Test_Shared(Folder);
        Test_Drop(Folder);
        pSetReference(NULL);
    }
    if (Hook)
        UnhookWinEvent(Hook);
    Folder.Release();
    Known.Release();
    Clean();
    CoUninitialize();
}
