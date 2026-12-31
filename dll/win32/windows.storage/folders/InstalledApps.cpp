/*
 * PROJECT:     LiberNT Windows Storage
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Installed programs, their Start menu links and their removal
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <precomp.h>
#include <msi.h>
#include "InstalledApps.h"
#include "AppLeftovers.h"
#include "../resource.h"
#include "../../../../base/shell/explorer/uninstlink.h"

#define START_MENU_DEPTH 8
#define UNINSTALL_ENTRY_WAIT_MS (10 * 60 * 1000)
#define UNINSTALL_END_WAIT_MS (30 * 1000)

struct APP_REMOVAL
{
    CStringW Id;
    CStringW Name;
    CStringW Publisher;
    CStringW Folder;
    HANDLE Process;
    HANDLE Job;
    HANDLE Port;
};

struct LEFTOVER
{
    CStringW Path;
    BOOL Sure;
};

static HKEY
PlaceOf(WCHAR Place, REGSAM *View)
{
    *View = Place == L'M' ? KEY_WOW64_64KEY : Place == L'W' ? KEY_WOW64_32KEY : 0;
    return Place == L'M' || Place == L'W' ? HKEY_LOCAL_MACHINE : Place == L'U' ? HKEY_CURRENT_USER : NULL;
}

HKEY
InstalledAppOpen(PCWSTR Id, REGSAM Access)
{
    REGSAM View;
    HKEY Root = Id[0] && Id[1] == L'\\' && Id[2] && !StrChrW(Id + 2, L'\\') ? PlaceOf(Id[0], &View) : NULL, Key = NULL;
    CStringW Path(UNINSTALL_APPS L"\\");

    if (!Root)
        return NULL;
    Path += Id + 2;
    return RegOpenKeyExW(Root, Path, 0, Access | View, &Key) == ERROR_SUCCESS ? Key : NULL;
}

CStringW
InstalledAppText(PCWSTR Id, PCWSTR Value)
{
    WCHAR Text[MAX_PATH * 2] = L"";
    HKEY Key = InstalledAppOpen(Id, KEY_READ);

    if (Key)
    {
        if (!UninstallReadText(Key, Value, Text, _countof(Text)))
            Text[0] = UNICODE_NULL;
        RegCloseKey(Key);
    }
    return CStringW(Text);
}

BOOL
InstalledAppListed(HKEY Key)
{
    WCHAR Text[MAX_PATH * 2];

    if (UninstallIsSet(Key, L"SystemComponent") || UninstallReadText(Key, L"ParentKeyName", Text, _countof(Text)) ||
        !UninstallReadText(Key, L"DisplayName", Text, _countof(Text)))
        return FALSE;
    return !UninstallReadText(Key, L"ReleaseType", Text, _countof(Text)) ||
           (lstrcmpiW(Text, L"Update") && lstrcmpiW(Text, L"Hotfix") && lstrcmpiW(Text, L"Security Update"));
}

BOOL
InstalledAppRemovable(PCWSTR Id)
{
    HKEY Key = InstalledAppOpen(Id, KEY_READ);
    BOOL Removable = Key && UninstallIsOffered(Key);

    if (Key)
        RegCloseKey(Key);
    return Removable;
}

CStringW
InstalledAppFolder(PCWSTR Id)
{
    CStringW Text = InstalledAppText(Id, L"InstallLocation");
    WCHAR Path[MAX_PATH];

    if (Text.IsEmpty() || FAILED(StringCchCopyW(Path, _countof(Path), Text)))
        return CStringW();
    PathUnquoteSpacesW(Path);
    PathRemoveBackslashW(Path);
    return CStringW(Path);
}

static BOOL
IsFile(PCWSTR Path)
{
    DWORD Attributes = GetFileAttributesW(Path);

    return Attributes != INVALID_FILE_ATTRIBUTES && !(Attributes & FILE_ATTRIBUTE_DIRECTORY);
}

/* The longest start of an unquoted command that is a file, so that C:\Program.exe never runs instead */
static CStringW
CommandProgram(PCWSTR Command)
{
    WCHAR Path[MAX_PATH * 2], System[MAX_PATH];
    PWSTR End;

    while (*Command == L' ')
        Command++;
    if (*Command == L'"')
    {
        if (FAILED(StringCchCopyW(Path, _countof(Path), Command + 1)))
            return CStringW();
        End = StrChrW(Path, L'"');
        if (End)
            *End = UNICODE_NULL;
    }
    else
    {
        if (FAILED(StringCchCopyW(Path, _countof(Path), Command)))
            return CStringW();
        for (End = Path + lstrlenW(Path); End; End = StrRChrW(Path, End, L' '))
        {
            *End = UNICODE_NULL;
            if (!PathIsRelativeW(Path) && IsFile(Path))
                return CStringW(Path);
            if (!PathIsRelativeW(Path) && !PathFindExtensionW(Path)[0] && SUCCEEDED(StringCchCatW(Path, _countof(Path), L".exe")))
            {
                if (IsFile(Path))
                    return CStringW(Path);
                *End = UNICODE_NULL;
            }
        }
        StringCchCopyW(Path, _countof(Path), Command);
        End = StrChrW(Path, L' ');
        if (End)
            *End = UNICODE_NULL;
    }
    if (!PathIsRelativeW(Path))
        return IsFile(Path) ? CStringW(Path) : CStringW();
    if (PathFindFileNameW(Path) != Path)
        return CStringW();
    if (!PathFindExtensionW(Path)[0] && FAILED(StringCchCatW(Path, _countof(Path), L".exe")))
        return CStringW();
    if (!GetSystemDirectoryW(System, _countof(System)) || !PathAppendW(System, Path) || !IsFile(System))
        return CStringW();
    return CStringW(System);
}

CStringW
InstalledAppUninstaller(PCWSTR Id)
{
    return CommandProgram(InstalledAppText(Id, L"UninstallString"));
}

CInstalledApps::~CInstalledApps()
{
    for (int i = 0; i < m_Apps.GetSize(); i++)
        RegCloseKey(m_Apps[i].Key);
}

void
CInstalledApps::Load()
{
    static const WCHAR Places[] = { L'M', L'W', L'U' };

    for (UINT Place = 0; Place < _countof(Places); Place++)
    {
        WCHAR Name[256];
        REGSAM View;
        HKEY Root = PlaceOf(Places[Place], &View), Apps;

        if (RegOpenKeyExW(Root, UNINSTALL_APPS, 0, KEY_READ | View, &Apps) != ERROR_SUCCESS)
            continue;
        for (DWORD Index = 0; ; Index++)
        {
            DWORD Length = _countof(Name);
            INSTALLED_APP App;

            if (RegEnumKeyExW(Apps, Index, Name, &Length, NULL, NULL, NULL, NULL) != ERROR_SUCCESS)
                break;
            if (RegOpenKeyExW(Apps, Name, 0, KEY_READ | View, &App.Key) != ERROR_SUCCESS)
                continue;
            App.Id.Format(L"%c\\%s", Places[Place], Name);
            if (!m_Apps.Add(App))
                RegCloseKey(App.Key);
        }
        RegCloseKey(Apps);
    }
}

/* The Windows Installer product, then the program's own folder or icon: a name alone proves nothing */
CStringW
CInstalledApps::Match(PCWSTR Target, PCWSTR Product)
{
    UINT Best = 0;
    int Found = -1;

    for (int i = 0; i < m_Apps.GetSize() && Best != MAXUINT; i++)
    {
        UINT Match;

        if (!InstalledAppListed(m_Apps[i].Key))
            continue;
        if (Product[0])
            Match = lstrcmpiW((PCWSTR)m_Apps[i].Id + 2, Product) ? 0 : MAXUINT;
        else
            Match = Target[0] ? UninstallMatch(m_Apps[i].Key, Target, NULL) : 0;
        if (Match > Best)
        {
            Best = Match;
            Found = i;
        }
    }
    return Found >= 0 ? m_Apps[Found].Id : CStringW();
}

static BOOL
ReadStartLink(PCWSTR Path, START_LINK &Link)
{
    WCHAR Text[INFOTIPSIZE] = L"", Expanded[MAX_PATH * 2], Product[39] = L"", Feature[MAX_FEATURE_CHARS + 1], Component[39];
    CComPtr<IShellLinkW> Shell;
    CComPtr<IPersistFile> File;

    if (FAILED(CoCreateInstance(CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, IID_PPV_ARG(IShellLinkW, &Shell))) ||
        FAILED(Shell->QueryInterface(IID_PPV_ARG(IPersistFile, &File))) || FAILED(File->Load(Path, STGM_READ)))
        return FALSE;
    Link.Path = Path;
    if (Shell->GetPath(Text, MAX_PATH, NULL, SLGP_RAWPATH) == S_OK && Text[0] &&
        ExpandEnvironmentStringsW(Text, Expanded, _countof(Expanded)) <= _countof(Expanded))
        Link.Target = Expanded;
    if (SUCCEEDED(Shell->GetArguments(Text, _countof(Text))))
        Link.Arguments = Text;
    if (MsiGetShortcutTargetW(Path, Product, Feature, Component) == ERROR_SUCCESS)
        Link.Product = Product;
    return TRUE;
}

static BOOL
StartLinkIsProgram(const START_LINK &Link)
{
    static const PCWSTR Programs[] = { L".exe", L".com", L".bat", L".cmd", L".msc", L".cpl", L".ps1" };
    PCWSTR Extension = PathFindExtensionW(Link.Target);

    if (!Link.Product.IsEmpty() || Link.Target.IsEmpty())
        return TRUE;
    if (!lstrcmpiW(PathFindFileNameW(Link.Target), L"msiexec.exe"))
        return FALSE;
    for (UINT i = 0; i < _countof(Programs); i++)
    {
        if (!lstrcmpiW(Extension, Programs[i]))
            return TRUE;
    }
    return FALSE;
}

static void
CollectStartLinks(PCWSTR Folder, PCWSTR Startup, UINT Depth, CSimpleArray<START_LINK> &Links)
{
    WCHAR Path[MAX_PATH];
    WIN32_FIND_DATAW Data;
    HANDLE Find;

    if (!lstrcmpiW(Folder, Startup) || !PathCombineW(Path, Folder, L"*"))
        return;
    Find = FindFirstFileW(Path, &Data);
    if (Find == INVALID_HANDLE_VALUE)
        return;
    do
    {
        START_LINK Link;
        BOOL Known = FALSE;

        if (!wcscmp(Data.cFileName, L".") || !wcscmp(Data.cFileName, L"..") || !PathCombineW(Path, Folder, Data.cFileName))
            continue;
        if (Data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        {
            if (Depth && !(Data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
                CollectStartLinks(Path, Startup, Depth - 1, Links);
            continue;
        }
        if ((Data.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN) || lstrcmpiW(PathFindExtensionW(Path), L".lnk") ||
            !ReadStartLink(Path, Link) || !StartLinkIsProgram(Link))
            continue;
        for (int i = 0; i < Links.GetSize() && !Known; i++)
        {
            Known = !Link.Target.IsEmpty() && !Links[i].Target.CompareNoCase(Link.Target) &&
                    Links[i].Arguments == Link.Arguments &&
                    !lstrcmpiW(PathFindFileNameW(Links[i].Path), PathFindFileNameW(Path));
        }
        if (!Known)
            Links.Add(Link);
    } while (FindNextFileW(Find, &Data));
    FindClose(Find);
}

void
StartLinksLoad(CSimpleArray<START_LINK> &Links)
{
    static const struct { int Programs, Startup; } Menus[] =
    {
        { CSIDL_PROGRAMS, CSIDL_STARTUP }, { CSIDL_COMMON_PROGRAMS, CSIDL_COMMON_STARTUP }
    };

    for (UINT i = 0; i < _countof(Menus); i++)
    {
        WCHAR Programs[MAX_PATH], Startup[MAX_PATH];

        if (FAILED(SHGetFolderPathW(NULL, Menus[i].Programs, NULL, SHGFP_TYPE_CURRENT, Programs)))
            continue;
        if (FAILED(SHGetFolderPathW(NULL, Menus[i].Startup, NULL, SHGFP_TYPE_CURRENT, Startup)))
            Startup[0] = UNICODE_NULL;
        CollectStartLinks(Programs, Startup, START_MENU_DEPTH, Links);
    }
}

void
AppsFolderNotify()
{
    PIDLIST_ABSOLUTE Folder = NULL;

    if (SUCCEEDED(SHParseDisplayName(L"shell:::{4234d49b-0245-4df3-b780-3893943456e1}", NULL, &Folder, 0, NULL)))
    {
        SHChangeNotify(SHCNE_UPDATEDIR, SHCNF_IDLIST, Folder, NULL);
        ILFree(Folder);
    }
}

static BOOL
AddFolder(CSimpleArray<CStringW> &Folders, int Csidl, PCWSTR Child = NULL)
{
    WCHAR Path[MAX_PATH] = L"";

    return SUCCEEDED(SHGetFolderPathW(NULL, Csidl | CSIDL_FLAG_DONT_VERIFY, NULL, SHGFP_TYPE_CURRENT, Path)) && Path[0] &&
           (!Child || PathAppendW(Path, Child)) && Folders.Add(CStringW(Path));
}

static void
AddKnownFolder(CSimpleArray<CStringW> &Folders, REFKNOWNFOLDERID Id)
{
    PWSTR Path = NULL;

    if (SUCCEEDED(SHGetKnownFolderPath(Id, KF_FLAG_DONT_VERIFY, NULL, &Path)) && Path)
        Folders.Add(CStringW(Path));
    CoTaskMemFree(Path);
}

/* Links and short names could lead the rules to another folder than the one they read */
static BOOL
IsPlainFolder(PCWSTR Path)
{
    WCHAR Final[MAX_PATH + 8], Drive[4] = { Path[0], L':', L'\\', UNICODE_NULL };
    DWORD Attributes = GetFileAttributesW(Path), Length;
    HANDLE Folder;

    if (Attributes == INVALID_FILE_ATTRIBUTES || !(Attributes & FILE_ATTRIBUTE_DIRECTORY) ||
        (Attributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_SYSTEM)) || GetDriveTypeW(Drive) != DRIVE_FIXED)
        return FALSE;
    Folder = CreateFileW(Path, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                         OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (Folder == INVALID_HANDLE_VALUE)
        return FALSE;
    Length = GetFinalPathNameByHandleW(Folder, Final, _countof(Final), VOLUME_NAME_DOS);
    CloseHandle(Folder);
    return Length && Length < _countof(Final) && !wcsncmp(Final, L"\\\\?\\", 4) && LeftoverSame(Final + 4, Path);
}

class CLeftovers
{
private:
    CSimpleArray<CStringW> m_Shared;
    CSimpleArray<CStringW> m_Closed;
    CSimpleArray<CStringW> m_Used;
    CSimpleArray<CStringW> m_Programs;
    BOOL m_NameUsed = FALSE;
    BOOL m_Complete = TRUE;

    static BOOL Allowed(PCWSTR Path, CSimpleArray<CStringW> &Shared, CSimpleArray<CStringW> &Closed,
                        CSimpleArray<CStringW> &Used)
    {
        C_ASSERT(sizeof(CStringW) == sizeof(PCWSTR));
        return LeftoverAllowed(Path, (const PCWSTR *)Shared.GetData(), Shared.GetSize(),
                               (const PCWSTR *)Closed.GetData(), Closed.GetSize(), (const PCWSTR *)Used.GetData(),
                               Used.GetSize());
    }

    void AddUsed(PCWSTR Path)
    {
        WCHAR Long[MAX_PATH];
        DWORD Length = GetLongPathNameW(Path, Long, _countof(Long));

        if (!Path[0] || PathIsRelativeW(Path))
            return;
        m_Used.Add(CStringW(Path));
        if (Length && Length < _countof(Long))
            m_Used.Add(CStringW(Long));
    }

    void Consider(PCWSTR Path, BOOL Sure)
    {
        LEFTOVER Leftover = { CStringW(Path), Sure };

        for (int i = 0; i < m_Found.GetSize(); i++)
        {
            if (LeftoverInside(Path, m_Found[i].Path) || LeftoverInside(m_Found[i].Path, Path))
                return;
        }
        if (IsAllowed(Path))
            m_Found.Add(Leftover);
    }

public:
    CSimpleArray<LEFTOVER> m_Found;

    CLeftovers(const APP_REMOVAL &Removal)
    {
        static const int Shared[] =
        {
            CSIDL_PROGRAM_FILES, CSIDL_PROGRAM_FILESX86, CSIDL_LOCAL_APPDATA, CSIDL_APPDATA, CSIDL_COMMON_APPDATA,
            CSIDL_PROFILE, CSIDL_PROGRAMS, CSIDL_COMMON_PROGRAMS
        };
        static const int Closed[] =
        {
            CSIDL_PROGRAM_FILES_COMMON, CSIDL_PROGRAM_FILES_COMMONX86, CSIDL_DESKTOPDIRECTORY,
            CSIDL_PERSONAL, CSIDL_MYPICTURES, CSIDL_MYMUSIC, CSIDL_MYVIDEO, CSIDL_COMMON_DESKTOPDIRECTORY,
            CSIDL_COMMON_DOCUMENTS, CSIDL_COMMON_PICTURES, CSIDL_COMMON_MUSIC, CSIDL_COMMON_VIDEO, CSIDL_FAVORITES,
            CSIDL_RECENT, CSIDL_SENDTO, CSIDL_STARTMENU, CSIDL_COMMON_STARTMENU
        };
        CInstalledApps Apps;
        CSimpleArray<START_LINK> Links;

        for (UINT i = 0; i < _countof(Shared); i++)
            m_Complete = AddFolder(m_Shared, Shared[i]) && m_Complete;
        AddFolder(m_Shared, CSIDL_LOCAL_APPDATA, L"Programs");
        m_Complete = AddFolder(m_Closed, CSIDL_WINDOWS) && m_Complete;
        for (UINT i = 0; i < _countof(Closed); i++)
            AddFolder(m_Closed, Closed[i]);
        AddFolder(m_Closed, CSIDL_LOCAL_APPDATA, L"Microsoft");
        AddFolder(m_Closed, CSIDL_LOCAL_APPDATA, L"Packages");
        AddFolder(m_Closed, CSIDL_APPDATA, L"Microsoft");
        AddFolder(m_Closed, CSIDL_COMMON_APPDATA, L"Microsoft");
        AddFolder(m_Closed, CSIDL_COMMON_APPDATA, L"Package Cache");
        AddKnownFolder(m_Closed, FOLDERID_Downloads);
        AddKnownFolder(m_Closed, FOLDERID_PublicDownloads);
        AddFolder(m_Programs, CSIDL_PROGRAM_FILES);
        AddFolder(m_Programs, CSIDL_PROGRAM_FILESX86);
        AddFolder(m_Programs, CSIDL_LOCAL_APPDATA, L"Programs");

        Apps.Load();
        for (int i = 0; i < Apps.m_Apps.GetSize(); i++)
        {
            PCWSTR Id = Apps.m_Apps[i].Id;
            WCHAR Icon[MAX_PATH * 2];

            AddUsed(InstalledAppFolder(Id));
            AddUsed(InstalledAppUninstaller(Id));
            if (UninstallReadText(Apps.m_Apps[i].Key, L"DisplayIcon", Icon, _countof(Icon)))
            {
                PathParseIconLocationW(Icon);
                PathUnquoteSpacesW(Icon);
                AddUsed(Icon);
            }
            if (!InstalledAppText(Id, L"DisplayName").CompareNoCase(Removal.Name))
                m_NameUsed = TRUE;
        }
        StartLinksLoad(Links);
        for (int i = 0; i < Links.GetSize(); i++)
        {
            if (IsFile(Links[i].Target))
                AddUsed(Links[i].Target);
        }
    }

    BOOL IsAllowed(PCWSTR Path)
    {
        return m_Complete && Allowed(Path, m_Shared, m_Closed, m_Used) && IsPlainFolder(Path);
    }

    void Find(const APP_REMOVAL &Removal)
    {
        static const int Data[] = { CSIDL_APPDATA, CSIDL_LOCAL_APPDATA, CSIDL_COMMON_APPDATA };

        if (!Removal.Folder.IsEmpty())
        {
            BOOL Program = FALSE;

            for (int i = 0; i < m_Programs.GetSize() && !Program; i++)
                Program = LeftoverInside(Removal.Folder, m_Programs[i]);
            Consider(Removal.Folder, Program && (LeftoverNamedAfter(Removal.Folder, Removal.Name) ||
                                                 LeftoverNamedAfter(Removal.Folder, (PCWSTR)Removal.Id + 2)));
        }
        if (m_NameUsed || !LeftoverNameValid(Removal.Name))
            return;
        for (UINT i = 0; i < _countof(Data); i++)
        {
            WCHAR Root[MAX_PATH], Path[MAX_PATH];

            if (FAILED(SHGetFolderPathW(NULL, Data[i], NULL, SHGFP_TYPE_CURRENT, Root)))
                continue;
            if (PathCombineW(Path, Root, Removal.Name))
                Consider(Path, FALSE);
            if (LeftoverNameValid(Removal.Publisher) && PathCombineW(Path, Root, Removal.Publisher) &&
                PathAppendW(Path, Removal.Name))
                Consider(Path, FALSE);
        }
    }
};

struct LEFTOVER_DIALOG
{
    const APP_REMOVAL *Removal;
    CSimpleArray<LEFTOVER> *Found;
};

static CStringW
AppsText(UINT Id, PCWSTR Name)
{
    CStringW Format(MAKEINTRESOURCEW(Id)), Text;

    Text.Format(Format, Name);
    return Text;
}

static INT_PTR CALLBACK
LeftoverDialogProc(HWND Dialog, UINT Message, WPARAM wParam, LPARAM lParam)
{
    LEFTOVER_DIALOG *Data = (LEFTOVER_DIALOG *)GetWindowLongPtrW(Dialog, DWLP_USER);
    HWND List = GetDlgItem(Dialog, IDC_APPS_FOLDERS);

    switch (Message)
    {
        case WM_INITDIALOG:
        {
            LVCOLUMNW Column = { LVCF_WIDTH };
            RECT Client;

            Data = (LEFTOVER_DIALOG *)lParam;
            SetWindowLongPtrW(Dialog, DWLP_USER, lParam);
            SetWindowTextW(Dialog, Data->Removal->Name);
            SetDlgItemTextW(Dialog, IDC_APPS_TEXT, AppsText(IDS_APPS_LEFTOVERS, Data->Removal->Name));
            SetDlgItemTextW(Dialog, IDOK, CStringW(MAKEINTRESOURCEW(IDS_APPS_RECYCLE)));
            SetDlgItemTextW(Dialog, IDCANCEL, CStringW(MAKEINTRESOURCEW(IDS_APPS_KEEP)));
            ListView_SetExtendedListViewStyle(List, LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT | LVS_EX_LABELTIP);
            GetClientRect(List, &Client);
            Column.cx = Client.right;
            ListView_InsertColumn(List, 0, &Column);
            for (int i = 0; i < Data->Found->GetSize(); i++)
            {
                LVITEMW Item = { LVIF_TEXT, i };

                Item.pszText = (PWSTR)(PCWSTR)(*Data->Found)[i].Path;
                ListView_InsertItem(List, &Item);
                ListView_SetCheckState(List, i, (*Data->Found)[i].Sure);
            }
            ListView_SetColumnWidth(List, 0, LVSCW_AUTOSIZE_USEHEADER);
            SetFocus(GetDlgItem(Dialog, IDCANCEL));
            return FALSE;
        }
        case WM_COMMAND:
            if (LOWORD(wParam) == IDOK)
            {
                for (int i = Data->Found->GetSize() - 1; i >= 0; i--)
                {
                    if (!ListView_GetCheckState(List, i))
                        Data->Found->RemoveAt(i);
                }
            }
            if (LOWORD(wParam) == IDOK || LOWORD(wParam) == IDCANCEL)
                EndDialog(Dialog, LOWORD(wParam));
            return TRUE;
    }
    return FALSE;
}

static void
OfferLeftovers(const APP_REMOVAL &Removal)
{
    INITCOMMONCONTROLSEX Controls = { sizeof(Controls), ICC_LISTVIEW_CLASSES };
    CLeftovers Leftovers(Removal);
    LEFTOVER_DIALOG Data = { &Removal, &Leftovers.m_Found };

    Leftovers.Find(Removal);
    if (!Leftovers.m_Found.GetSize() || !InitCommonControlsEx(&Controls) ||
        DialogBoxParamW(shell32_hInstance, MAKEINTRESOURCEW(IDD_APPS_LEFTOVERS), NULL, LeftoverDialogProc,
                        (LPARAM)&Data) != IDOK)
        return;
    CLeftovers Now(Removal);
    for (int i = 0; i < Leftovers.m_Found.GetSize(); i++)
    {
        WCHAR From[MAX_PATH + 1] = L"";
        SHFILEOPSTRUCTW Operation = { NULL, FO_DELETE, From, NULL,
                                      FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_WANTNUKEWARNING };

        if (SUCCEEDED(StringCchCopyW(From, MAX_PATH, Leftovers.m_Found[i].Path)) && Now.IsAllowed(From))
        {
            From[lstrlenW(From) + 1] = UNICODE_NULL;
            SHFileOperationW(&Operation);
        }
    }
}

static BOOL
EntryIsGone(PCWSTR Id)
{
    REGSAM View;
    HKEY Root = PlaceOf(Id[0], &View), Key;
    CStringW Path(UNINSTALL_APPS L"\\");
    LONG Error;

    Path += Id + 2;
    Error = RegOpenKeyExW(Root, Path, 0, KEY_QUERY_VALUE | View, &Key);
    if (Error == ERROR_SUCCESS)
        RegCloseKey(Key);
    return Error == ERROR_FILE_NOT_FOUND || Error == ERROR_PATH_NOT_FOUND;
}

/* Many uninstallers go on in a copy of themselves after the first process ends */
static BOOL
WaitForEntry(const APP_REMOVAL &Removal)
{
    REGSAM View;
    HKEY Root = PlaceOf(((PCWSTR)Removal.Id)[0], &View), Apps;
    HANDLE Handles[2] = { CreateEventW(NULL, FALSE, FALSE, NULL), Removal.Process };
    DWORD Count = Removal.Process ? 2 : 1, Wait;
    BOOL Gone = FALSE;

    if (!Handles[0])
        return FALSE;
    if (RegOpenKeyExW(Root, UNINSTALL_APPS, 0, KEY_NOTIFY | View, &Apps) == ERROR_SUCCESS)
    {
        for (;;)
        {
            BOOL Watched = RegNotifyChangeKeyValue(Apps, FALSE, REG_NOTIFY_CHANGE_NAME, Handles[0], TRUE) == ERROR_SUCCESS;

            Gone = EntryIsGone(Removal.Id);
            if (Gone || !Watched)
                break;
            Wait = WaitForMultipleObjects(Count, Handles, FALSE, Count == 2 ? INFINITE : UNINSTALL_ENTRY_WAIT_MS);
            if (Wait == WAIT_OBJECT_0 + 1)
                Count = 1;
            else if (Wait != WAIT_OBJECT_0)
                break;
        }
        RegCloseKey(Apps);
    }
    CloseHandle(Handles[0]);
    return Gone;
}

static void
WaitForEnd(const APP_REMOVAL &Removal)
{
    OVERLAPPED *Overlapped;
    ULONG_PTR Key;
    DWORD Message;

    if (Removal.Process)
        WaitForSingleObject(Removal.Process, UNINSTALL_END_WAIT_MS);
    while (Removal.Port &&
           GetQueuedCompletionStatus(Removal.Port, &Message, &Key, &Overlapped, UNINSTALL_END_WAIT_MS) &&
           Message != JOB_OBJECT_MSG_ACTIVE_PROCESS_ZERO)
    {
    }
}

static void
FreeRemoval(APP_REMOVAL *Removal)
{
    if (Removal->Process)
        CloseHandle(Removal->Process);
    if (Removal->Port)
        CloseHandle(Removal->Port);
    if (Removal->Job)
        CloseHandle(Removal->Job);
    delete Removal;
}

static DWORD WINAPI
FollowRemoval(PVOID Parameter)
{
    APP_REMOVAL *Removal = (APP_REMOVAL *)Parameter;

    if (WaitForEntry(*Removal))
    {
        WaitForEnd(*Removal);
        AppsFolderNotify();
        OfferLeftovers(*Removal);
    }
    FreeRemoval(Removal);
    return 0;
}

static void
WatchProcesses(APP_REMOVAL &Removal, HANDLE Process)
{
    JOBOBJECT_ASSOCIATE_COMPLETION_PORT Association;

    Removal.Job = CreateJobObjectW(NULL, NULL);
    Removal.Port = Removal.Job ? CreateIoCompletionPort(INVALID_HANDLE_VALUE, NULL, 0, 1) : NULL;
    Association.CompletionKey = Removal.Job;
    Association.CompletionPort = Removal.Port;
    if (Removal.Port && SetInformationJobObject(Removal.Job, JobObjectAssociateCompletionPortInformation, &Association,
                                                sizeof(Association)) &&
        AssignProcessToJobObject(Removal.Job, Process))
        return;
    if (Removal.Port)
        CloseHandle(Removal.Port);
    if (Removal.Job)
        CloseHandle(Removal.Job);
    Removal.Port = NULL;
    Removal.Job = NULL;
}

static DWORD
StartUninstaller(HWND Owner, PCWSTR Command, APP_REMOVAL &Removal)
{
    CStringW Program = CommandProgram(Command), Line(Command);
    WCHAR System[MAX_PATH];
    STARTUPINFOW Startup = { sizeof(Startup) };
    PROCESS_INFORMATION Process;
    SHELLEXECUTEINFOW Execute = { sizeof(Execute), SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC, Owner };
    PCWSTR Arguments;
    DWORD Error;

    if (Program.IsEmpty() || !GetSystemDirectoryW(System, _countof(System)))
        return ERROR_FILE_NOT_FOUND;
    if (CreateProcessW(Program, Line.GetBuffer(), NULL, NULL, FALSE, CREATE_SUSPENDED, NULL, System, &Startup, &Process))
    {
        WatchProcesses(Removal, Process.hProcess);
        ResumeThread(Process.hThread);
        CloseHandle(Process.hThread);
        Removal.Process = Process.hProcess;
        return ERROR_SUCCESS;
    }
    Error = GetLastError();
    if (Error != ERROR_ELEVATION_REQUIRED)
        return Error;
    while (*Command == L' ')
        Command++;
    if (*Command == L'"')
    {
        Arguments = StrChrW(Command + 1, L'"');
        Arguments = Arguments ? Arguments + 1 : L"";
    }
    else if (!StrCmpNIW(Command, Program, Program.GetLength()))
        Arguments = Command + Program.GetLength();
    else
    {
        Arguments = StrChrW(Command, L' ');
        if (!Arguments)
            Arguments = L"";
    }
    Execute.lpFile = Program;
    Execute.lpParameters = Arguments;
    Execute.lpDirectory = System;
    Execute.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&Execute))
        return GetLastError();
    Removal.Process = Execute.hProcess;
    return ERROR_SUCCESS;
}

static void
ShowStartError(HWND Owner, PCWSTR Name, DWORD Error)
{
    WCHAR Text[512];

    if (FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, Error, 0, Text, _countof(Text), NULL))
        MessageBoxW(Owner, Text, Name, MB_OK | MB_ICONERROR);
}

/* Nothing starts before the answer, and only the command that the program registered starts, once */
HRESULT
InstalledAppUninstall(HWND Owner, PCWSTR Id)
{
    CStringW Command = InstalledAppText(Id, L"UninstallString");
    APP_REMOVAL *Removal;
    DWORD Error;

    if (!InstalledAppRemovable(Id) || Command.IsEmpty())
        return HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
    Removal = new APP_REMOVAL();
    if (!Removal)
        return E_OUTOFMEMORY;
    Removal->Id = Id;
    Removal->Name = InstalledAppText(Id, L"DisplayName");
    Removal->Publisher = InstalledAppText(Id, L"Publisher");
    Removal->Folder = InstalledAppFolder(Id);
    if (MessageBoxW(Owner, AppsText(IDS_APPS_QUESTION, Removal->Name), Removal->Name,
                    MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2 | MB_SETFOREGROUND) != IDYES)
        Error = ERROR_CANCELLED;
    else if (!InstalledAppRemovable(Id) || InstalledAppText(Id, L"UninstallString") != Command)
        Error = ERROR_REVISION_MISMATCH;
    else
        Error = StartUninstaller(Owner, Command, *Removal);
    if (Error == ERROR_SUCCESS && SHCreateThread(FollowRemoval, Removal, CTF_COINIT_STA | CTF_PROCESS_REF, NULL))
        return S_OK;
    if (Error != ERROR_SUCCESS && Error != ERROR_CANCELLED)
        ShowStartError(Owner, Removal->Name, Error);
    FreeRemoval(Removal);
    return HRESULT_FROM_WIN32(Error);
}
