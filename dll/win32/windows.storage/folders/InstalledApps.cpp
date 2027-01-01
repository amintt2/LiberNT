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
#define LINK_TEXT 4096
#define UNINSTALL_ENTRY_WAIT_MS (10 * 60 * 1000)
#define UNINSTALL_END_WAIT_MS (5 * 60 * 1000)

struct APP_REMOVAL
{
    CStringW Id;
    CStringW Name;
    CStringW Publisher;
    CStringW Folder;
    BOOL Portable;
    HANDLE Process;
    HANDLE Job;
    HANDLE Port;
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

BOOL
CInstalledApps::Load()
{
    static const WCHAR Places[] = { L'M', L'W', L'U' };
    BOOL Complete = TRUE;

    for (UINT Place = 0; Place < _countof(Places); Place++)
    {
        WCHAR Name[256];
        REGSAM View;
        HKEY Root = PlaceOf(Places[Place], &View), Apps;
        LONG Error = RegOpenKeyExW(Root, UNINSTALL_APPS, 0, KEY_READ | View, &Apps);

        if (Error != ERROR_SUCCESS)
        {
            Complete = Complete && Error == ERROR_FILE_NOT_FOUND;
            continue;
        }
        for (DWORD Index = 0; ; Index++)
        {
            DWORD Length = _countof(Name);
            INSTALLED_APP App;

            Error = RegEnumKeyExW(Apps, Index, Name, &Length, NULL, NULL, NULL, NULL);
            if (Error != ERROR_SUCCESS)
                break;
            Error = RegOpenKeyExW(Apps, Name, 0, KEY_READ | View, &App.Key);
            if (Error != ERROR_SUCCESS)
            {
                Complete = Complete && Error == ERROR_FILE_NOT_FOUND;
                continue;
            }
            App.Id.Format(L"%c\\%s", Places[Place], Name);
            if (!m_Apps.Add(App))
            {
                Complete = FALSE;
                RegCloseKey(App.Key);
            }
        }
        Complete = Complete && Error == ERROR_NO_MORE_ITEMS;
        RegCloseKey(Apps);
    }
    return Complete;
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

/* FALSE: a variable has no value, or the text is too long */
static BOOL
ExpandLinkText(CStringW &Text)
{
    WCHAR Expanded[LINK_TEXT];
    DWORD Length = ExpandEnvironmentStringsW(Text, Expanded, _countof(Expanded));

    if (!Length || Length > _countof(Expanded))
        return FALSE;
    Text = Expanded;
    return TRUE;
}

/* All that the link tells about the files that it uses. The command decides itself about what is no path. */
static BOOL
ReadLinkUse(START_LINK &Link)
{
    WCHAR Text[LINK_TEXT] = L"";
    CComPtr<IShellLinkW> Shell;
    CComPtr<IPersistFile> File;

    if (FAILED(CoCreateInstance(CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, IID_PPV_ARG(IShellLinkW, &Shell))) ||
        FAILED(Shell->QueryInterface(IID_PPV_ARG(IPersistFile, &File))) || FAILED(File->Load(Link.Path, STGM_READ)) ||
        FAILED(Shell->GetArguments(Text, _countof(Text))) || lstrlenW(Text) >= _countof(Text) - 1)
        return FALSE;
    Link.Arguments = Text;
    Text[0] = UNICODE_NULL;
    if (FAILED(Shell->GetWorkingDirectory(Text, _countof(Text))) || lstrlenW(Text) >= _countof(Text) - 1)
        return FALSE;
    Link.Folder = Text;
    return ExpandLinkText(Link.Arguments) && ExpandLinkText(Link.Folder) && !LeftoverHasVariable(Link.Folder) &&
           !LeftoverHasVariable(Link.Target);
}

/* FALSE: nobody knows what the link opens. A link to something that is no file, such as Control Panel, has no target. */
static BOOL
ResolveStartLink(START_LINK &Link)
{
    WCHAR Target[MAX_PATH], Product[39], Feature[MAX_FEATURE_CHARS + 1], Component[39];
    DWORD Length = _countof(Target);
    CComPtr<IShellLinkW> Shell;
    CComPtr<IPersistFile> File;
    CComPtr<IShellFolder> Parent;
    CComHeapPtr<ITEMIDLIST> Item;
    PCUITEMID_CHILD Child;
    SFGAOF Attributes = SFGAO_FILESYSTEM;

    if (!Link.Product.IsEmpty())
    {
        INSTALLSTATE State = INSTALLSTATE_UNKNOWN;

        if (MsiGetShortcutTargetW(Link.Path, Product, Feature, Component) == ERROR_SUCCESS)
            State = MsiGetComponentPathW(Product, Component, Target, &Length);
        if (State != INSTALLSTATE_LOCAL && State != INSTALLSTATE_SOURCE)
            return FALSE;
        Link.Target = Target;
        return TRUE;
    }
    if (!Link.Target.IsEmpty())
        return TRUE;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, IID_PPV_ARG(IShellLinkW, &Shell))) ||
        FAILED(Shell->QueryInterface(IID_PPV_ARG(IPersistFile, &File))) || FAILED(File->Load(Link.Path, STGM_READ)) ||
        Shell->GetIDList(&Item) != S_OK || !Item || FAILED(SHBindToParent(Item, IID_PPV_ARG(IShellFolder, &Parent), &Child)) ||
        FAILED(Parent->GetAttributesOf(1, &Child, &Attributes)))
        return FALSE;
    if (!(Attributes & SFGAO_FILESYSTEM))
        return TRUE;
    if (!SHGetPathFromIDListW(Item, Target) || !Target[0])
        return FALSE;
    Link.Target = Target;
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

static BOOL
IsMissing(DWORD Error)
{
    return Error == ERROR_FILE_NOT_FOUND || Error == ERROR_PATH_NOT_FOUND;
}

static BOOL
CollectStartLinks(PCWSTR Folder, PCWSTR Startup, UINT Depth, BOOL Owners, CSimpleArray<START_LINK> &Links)
{
    WCHAR Path[MAX_PATH];
    WIN32_FIND_DATAW Data;
    BOOL Complete = TRUE;
    HANDLE Find;

    if (!lstrcmpiW(Folder, Startup))
        return TRUE;
    if (!PathCombineW(Path, Folder, L"*"))
        return FALSE;
    Find = FindFirstFileW(Path, &Data);
    if (Find == INVALID_HANDLE_VALUE)
        return IsMissing(GetLastError());
    do
    {
        START_LINK Link;
        BOOL Known = FALSE;

        if (!wcscmp(Data.cFileName, L".") || !wcscmp(Data.cFileName, L".."))
            continue;
        if (!PathCombineW(Path, Folder, Data.cFileName))
        {
            Complete = FALSE;
            continue;
        }
        if (Data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        {
            if (!Depth || (Data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
                !CollectStartLinks(Path, Startup, Depth - 1, Owners, Links))
                Complete = FALSE;
            continue;
        }
        if ((!Owners && (Data.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN)) || lstrcmpiW(PathFindExtensionW(Path), L".lnk"))
            continue;
        if (!ReadStartLink(Path, Link))
        {
            Complete = FALSE;
            continue;
        }
        if (Owners)
        {
            if (!ResolveStartLink(Link) || !ReadLinkUse(Link) || !Links.Add(Link))
                Complete = FALSE;
            continue;
        }
        if (!StartLinkIsProgram(Link))
            continue;
        for (int i = 0; i < Links.GetSize() && !Known; i++)
        {
            Known = !Link.Target.IsEmpty() && !Links[i].Target.CompareNoCase(Link.Target) &&
                    Links[i].Arguments == Link.Arguments &&
                    !lstrcmpiW(PathFindFileNameW(Links[i].Path), PathFindFileNameW(Path));
        }
        if (!Known && !Links.Add(Link))
            Complete = FALSE;
    } while (FindNextFileW(Find, &Data));
    if (GetLastError() != ERROR_NO_MORE_FILES)
        Complete = FALSE;
    FindClose(Find);
    return Complete;
}

BOOL
StartLinksLoad(CSimpleArray<START_LINK> &Links, BOOL Owners)
{
    static const struct { int Programs, Startup; } Menus[] =
    {
        { CSIDL_PROGRAMS, CSIDL_STARTUP }, { CSIDL_COMMON_PROGRAMS, CSIDL_COMMON_STARTUP }
    };
    BOOL Complete = TRUE;

    for (UINT i = 0; i < _countof(Menus); i++)
    {
        WCHAR Programs[MAX_PATH], Excluded[MAX_PATH] = L"";

        if (FAILED(SHGetFolderPathW(NULL, Menus[i].Programs | CSIDL_FLAG_DONT_VERIFY, NULL, SHGFP_TYPE_CURRENT, Programs)))
        {
            Complete = FALSE;
            continue;
        }
        if (!Owners && FAILED(SHGetFolderPathW(NULL, Menus[i].Startup, NULL, SHGFP_TYPE_CURRENT, Excluded)))
            Excluded[0] = UNICODE_NULL;
        if (!CollectStartLinks(Programs, Excluded, START_MENU_DEPTH, Owners, Links))
            Complete = FALSE;
    }
    return Complete;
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

/* FALSE: the value is there but cannot be read */
static BOOL
ReadPlace(HKEY Key, PCWSTR Value, CStringW &Text)
{
    WCHAR Data[MAX_PATH * 4], Expanded[MAX_PATH * 4];
    DWORD Size = sizeof(Data), Length;
    LONG Error = RegGetValueW(Key, NULL, Value, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, NULL, Data, &Size);

    Text.Empty();
    if (Error != ERROR_SUCCESS)
        return Error == ERROR_FILE_NOT_FOUND;
    Length = ExpandEnvironmentStringsW(Data, Expanded, _countof(Expanded));
    if (!Length || Length > _countof(Expanded))
        return FALSE;
    Text = Expanded;
    return TRUE;
}

/* The path behind links, short names and substituted drives. ERROR_SUCCESS with an empty path: nothing is there. */
static DWORD
FinalPath(PCWSTR Path, CStringW &Final)
{
    WCHAR Text[MAX_PATH * 4];
    HANDLE File = CreateFileW(Path, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                              OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    DWORD Length, Error;

    Final.Empty();
    if (File == INVALID_HANDLE_VALUE)
    {
        Error = GetLastError();
        return IsMissing(Error) || Error == ERROR_NOT_READY ? ERROR_SUCCESS : Error;
    }
    Length = GetFinalPathNameByHandleW(File, Text, _countof(Text), VOLUME_NAME_DOS);
    Error = Length ? ERROR_SUCCESS : GetLastError();
    CloseHandle(File);
    if (Error != ERROR_SUCCESS)
        return Error;
    if (Length >= _countof(Text) || wcsncmp(Text, L"\\\\?\\", 4) || Text[4] == UNICODE_NULL || Text[5] != L':')
        return ERROR_BAD_PATHNAME;
    Final = Text + 4;
    return ERROR_SUCCESS;
}

/* Links and short names could lead the rules to another folder than the one they read */
static BOOL
IsPlainFolder(PCWSTR Path)
{
    WCHAR Drive[4] = { Path[0], L':', L'\\', UNICODE_NULL };
    DWORD Attributes = GetFileAttributesW(Path);
    CStringW Final;

    return Attributes != INVALID_FILE_ATTRIBUTES && (Attributes & FILE_ATTRIBUTE_DIRECTORY) &&
           !(Attributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_SYSTEM)) && GetDriveTypeW(Drive) == DRIVE_FIXED &&
           FinalPath(Path, Final) == ERROR_SUCCESS && !Final.IsEmpty() && LeftoverSame(Final, Path);
}

/* The registrations of other accounts are out of reach: their programs may use any folder outside this profile */
static BOOL
IsOnlyAccount(PCWSTR Profile)
{
    static const WCHAR Profiles[] = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\ProfileList";
    BOOL Only = TRUE;
    LONG Error;
    HKEY List;

    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, Profiles, 0, KEY_READ | KEY_WOW64_64KEY, &List) != ERROR_SUCCESS)
        return FALSE;
    for (DWORD Index = 0; ; Index++)
    {
        WCHAR Sid[256];
        DWORD Length = _countof(Sid);
        CStringW Path;
        HKEY Key;

        Error = RegEnumKeyExW(List, Index, Sid, &Length, NULL, NULL, NULL, NULL);
        if (Error != ERROR_SUCCESS)
            break;
        if (wcsncmp(Sid, L"S-1-5-21-", 9) && wcsncmp(Sid, L"S-1-12-1-", 9))
            continue;
        if (RegOpenKeyExW(List, Sid, 0, KEY_READ, &Key) != ERROR_SUCCESS)
        {
            Only = FALSE;
            continue;
        }
        Only = ReadPlace(Key, L"ProfileImagePath", Path) && LeftoverSame(Path, Profile) && Only;
        RegCloseKey(Key);
    }
    RegCloseKey(List);
    return Only && Error == ERROR_NO_MORE_ITEMS;
}

/* Offers nothing unless every other program could be read and none of them can own the folder */
class CLeftovers
{
private:
    CSimpleArray<CStringW> m_Shared;
    CSimpleArray<CStringW> m_Closed;
    CSimpleArray<CStringW> m_Used;
    CStringW m_Windows, m_Cache, m_Profile;
    BOOL m_NameUsed = FALSE;
    BOOL m_OnlyAccount = FALSE;
    BOOL m_Complete = TRUE;

    void Add(CSimpleArray<CStringW> &List, PCWSTR Path)
    {
        CStringW Final;

        if (!List.Add(CStringW(Path)) || FinalPath(Path, Final) != ERROR_SUCCESS || (!Final.IsEmpty() && !List.Add(Final)))
            m_Complete = FALSE;
    }

    CStringW AddFolder(CSimpleArray<CStringW> &List, int Csidl, PCWSTR Child = NULL)
    {
        WCHAR Path[MAX_PATH] = L"";

        if (FAILED(SHGetFolderPathW(NULL, Csidl | CSIDL_FLAG_DONT_VERIFY, NULL, SHGFP_TYPE_CURRENT, Path)) || !Path[0] ||
            (Child && !PathAppendW(Path, Child)))
        {
            m_Complete = FALSE;
            return CStringW();
        }
        if (PathIsUNCW(Path))
            m_Complete = List.Add(CStringW(Path)) && m_Complete;
        else
            Add(List, Path);
        return CStringW(Path);
    }

    void AddKnownFolder(CSimpleArray<CStringW> &List, REFKNOWNFOLDERID Id)
    {
        PWSTR Path = NULL;

        if (SUCCEEDED(SHGetKnownFolderPath(Id, KF_FLAG_DONT_VERIFY, NULL, &Path)) && Path && !PathIsUNCW(Path))
            Add(List, Path);
        else if (!Path)
            m_Complete = FALSE;
        CoTaskMemFree(Path);
    }

    /* TRUE: this place tells where the program is */
    BOOL AddUsed(PCWSTR Text)
    {
        WCHAR Path[MAX_PATH * 4], Drive[4] = { Text[0], L':', L'\\', UNICODE_NULL };
        DWORD Length;

        if (!Text[0])
            return FALSE;
        if (PathIsUNCW(Text) || Text[0] == L'\\')
        {
            m_Complete = FALSE;
            return FALSE;
        }
        if (Text[1] != L':' || (Text[2] != L'\\' && Text[2] != L'/'))
            return FALSE;
        Length = GetFullPathNameW(Text, _countof(Path), Path, NULL);
        if (!Length || Length >= _countof(Path))
        {
            m_Complete = FALSE;
            return FALSE;
        }
        if (GetDriveTypeW(Drive) == DRIVE_REMOTE)
            m_Complete = m_Used.Add(CStringW(Path)) && m_Complete;
        else
            Add(m_Used, Path);
        return !LeftoverInside(Path, m_Windows) && !LeftoverInside(Path, m_Cache);
    }

    /* A place that a command names. The shared folders are named by many and owned by none. */
    void AddNamed(PCWSTR Path)
    {
        WCHAR Full[MAX_PATH * 4];
        DWORD Length = GetFullPathNameW(Path, _countof(Full), Full, NULL);

        if (!Length || Length >= _countof(Full))
        {
            m_Complete = FALSE;
            return;
        }
        for (int i = 0; i < m_Shared.GetSize(); i++)
        {
            if (LeftoverInside(m_Shared[i], Full))
                return;
        }
        AddUsed(Full);
    }

    void AddCommand(const START_LINK &Link)
    {
        PCWSTR Text = Link.Arguments;
        WCHAR Part[LINK_TEXT], Path[LINK_TEXT + MAX_PATH];

        if (!Link.Folder.IsEmpty())
        {
            if (PathIsRelativeW(Link.Folder) || PathIsUNCW(Link.Folder))
                m_Complete = FALSE;
            else
                AddNamed(Link.Folder);
        }
        while (m_Complete)
        {
            switch (LeftoverNextPart(&Text, Part, _countof(Part)))
            {
                case LeftoverEnd:
                    return;
                case LeftoverFull:
                    do
                        AddNamed(Part);
                    while (LeftoverShorten(Part));
                    break;
                case LeftoverRelative:
                    do
                    {
                        if (!Link.Folder.IsEmpty() && SUCCEEDED(StringCchPrintfW(Path, _countof(Path), L"%s\\%s", (PCWSTR)Link.Folder, Part)))
                            AddNamed(Path);
                        else if (!Link.Folder.IsEmpty() || StrPBrkW(Part, L"\\/"))
                            m_Complete = FALSE;
                    } while (m_Complete && LeftoverShorten(Part));
                    break;
                default:
                    m_Complete = FALSE;
                    break;
            }
        }
    }

    void AddProgram(const INSTALLED_APP &App, const APP_REMOVAL &Removal)
    {
        CStringW Folder, Icon, Command, Name, Publisher, Parent;
        WCHAR Path[MAX_PATH * 4];
        BOOL Located;

        if (!ReadPlace(App.Key, L"InstallLocation", Folder) || !ReadPlace(App.Key, L"DisplayIcon", Icon) ||
            !ReadPlace(App.Key, L"UninstallString", Command) || !ReadPlace(App.Key, L"DisplayName", Name) ||
            !ReadPlace(App.Key, L"Publisher", Publisher) || !ReadPlace(App.Key, L"ParentKeyName", Parent))
        {
            m_Complete = FALSE;
            return;
        }
        StringCchCopyW(Path, _countof(Path), Folder);
        PathUnquoteSpacesW(Path);
        Located = AddUsed(Path);
        StringCchCopyW(Path, _countof(Path), Icon);
        PathParseIconLocationW(Path);
        PathUnquoteSpacesW(Path);
        Located = AddUsed(Path) || Located;
        Located = AddUsed(CommandProgram(Command)) || Located;
        if (!Name.CompareNoCase(Removal.Name))
            m_NameUsed = TRUE;
        /* It is somewhere, and programs of one publisher often share a folder */
        if (!Located && !Name.IsEmpty() && Parent.IsEmpty() &&
            (Publisher.IsEmpty() || Removal.Publisher.IsEmpty() || !Publisher.CompareNoCase(Removal.Publisher)))
            m_Complete = FALSE;
    }

    void Consider(PCWSTR Path)
    {
        for (int i = 0; i < m_Found.GetSize(); i++)
        {
            if (LeftoverInside(Path, m_Found[i]) || LeftoverInside(m_Found[i], Path))
                return;
        }
        if (IsAllowed(Path))
            m_Found.Add(CStringW(Path));
    }

public:
    CSimpleArray<CStringW> m_Found;

    CLeftovers(const APP_REMOVAL &Removal)
    {
        static const int Shared[] =
        {
            CSIDL_PROGRAM_FILES, CSIDL_PROGRAM_FILESX86, CSIDL_LOCAL_APPDATA, CSIDL_APPDATA, CSIDL_COMMON_APPDATA,
            CSIDL_PROGRAMS, CSIDL_COMMON_PROGRAMS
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
            AddFolder(m_Shared, Shared[i]);
        m_Profile = AddFolder(m_Shared, CSIDL_PROFILE);
        AddFolder(m_Shared, CSIDL_LOCAL_APPDATA, L"Programs");
        m_Windows = AddFolder(m_Closed, CSIDL_WINDOWS);
        m_Cache = AddFolder(m_Closed, CSIDL_COMMON_APPDATA, L"Package Cache");
        for (UINT i = 0; i < _countof(Closed); i++)
            AddFolder(m_Closed, Closed[i]);
        AddFolder(m_Closed, CSIDL_PROGRAM_FILES, L"WindowsApps");
        AddFolder(m_Closed, CSIDL_LOCAL_APPDATA, L"Microsoft");
        AddFolder(m_Closed, CSIDL_LOCAL_APPDATA, L"Packages");
        AddFolder(m_Closed, CSIDL_LOCAL_APPDATA, L"Temp");
        AddFolder(m_Closed, CSIDL_APPDATA, L"Microsoft");
        AddFolder(m_Closed, CSIDL_COMMON_APPDATA, L"Microsoft");
        AddKnownFolder(m_Closed, FOLDERID_Downloads);
        AddKnownFolder(m_Closed, FOLDERID_PublicDownloads);

        m_OnlyAccount = IsOnlyAccount(m_Profile);
        m_Complete = Apps.Load() && m_Complete;
        for (int i = 0; i < Apps.m_Apps.GetSize(); i++)
            AddProgram(Apps.m_Apps[i], Removal);
        m_Complete = StartLinksLoad(Links, TRUE) && m_Complete;
        for (int i = 0; i < Links.GetSize(); i++)
        {
            const CStringW &Target = Links[i].Target;

            if (Target.IsEmpty())
                continue;
            /* A share may be a folder of this machine, and a name without a folder can be anywhere */
            if (PathIsUNCW(Target) || PathIsRelativeW(Target))
                m_Complete = FALSE;
            else if (GetFileAttributesW(Target) != INVALID_FILE_ATTRIBUTES || !IsMissing(GetLastError()))
            {
                AddUsed(Target);
                AddCommand(Links[i]);
            }
        }
    }

    BOOL IsAllowed(PCWSTR Path)
    {
        C_ASSERT(sizeof(CStringW) == sizeof(PCWSTR));
        return m_Complete && (m_OnlyAccount || LeftoverInside(Path, m_Profile)) &&
               LeftoverAllowed(Path, (const PCWSTR *)m_Shared.GetData(), m_Shared.GetSize(),
                               (const PCWSTR *)m_Closed.GetData(), m_Closed.GetSize(), (const PCWSTR *)m_Used.GetData(),
                               m_Used.GetSize()) && IsPlainFolder(Path);
    }

    void Find(const APP_REMOVAL &Removal)
    {
        static const int Data[] = { CSIDL_APPDATA, CSIDL_LOCAL_APPDATA, CSIDL_COMMON_APPDATA };

        if (!Removal.Folder.IsEmpty())
            Consider(Removal.Folder);
        if (m_NameUsed || !LeftoverNameValid(Removal.Name))
            return;
        for (UINT i = 0; i < _countof(Data); i++)
        {
            WCHAR Root[MAX_PATH], Path[MAX_PATH];

            if (FAILED(SHGetFolderPathW(NULL, Data[i], NULL, SHGFP_TYPE_CURRENT, Root)))
                continue;
            if (PathCombineW(Path, Root, Removal.Name))
                Consider(Path);
            if (LeftoverNameValid(Removal.Publisher) && PathCombineW(Path, Root, Removal.Publisher) &&
                PathAppendW(Path, Removal.Name))
                Consider(Path);
        }
    }
};

struct LEFTOVER_DIALOG
{
    const APP_REMOVAL *Removal;
    CSimpleArray<CStringW> *Found;
};

CStringW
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

                Item.pszText = (PWSTR)(PCWSTR)(*Data->Found)[i];
                ListView_InsertItem(List, &Item);
            }
            ListView_SetColumnWidth(List, 0, LVSCW_AUTOSIZE_USEHEADER);
            EnableWindow(GetDlgItem(Dialog, IDOK), FALSE);
            SetFocus(GetDlgItem(Dialog, IDCANCEL));
            return FALSE;
        }
        case WM_NOTIFY:
            if (((NMHDR *)lParam)->idFrom == IDC_APPS_FOLDERS && ((NMHDR *)lParam)->code == LVN_ITEMCHANGED)
            {
                BOOL Any = FALSE;

                for (int i = 0; i < ListView_GetItemCount(List) && !Any; i++)
                    Any = ListView_GetCheckState(List, i);
                EnableWindow(GetDlgItem(Dialog, IDOK), Any);
            }
            return FALSE;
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

/* Folders go to the recycle bin or stay where they are. The first one that cannot go there ends the move. */
/* TRUE if the folder of the program was in the list, so that the user knows about it */
static BOOL
OfferLeftovers(const APP_REMOVAL &Removal)
{
    INITCOMMONCONTROLSEX Controls = { sizeof(Controls), ICC_LISTVIEW_CLASSES };
    CLeftovers Leftovers(Removal);
    LEFTOVER_DIALOG Data = { &Removal, &Leftovers.m_Found };
    CStringW Kept;
    BOOL Told = FALSE;

    Leftovers.Find(Removal);
    for (int i = 0; i < Leftovers.m_Found.GetSize(); i++)
        Told = Told || !Leftovers.m_Found[i].CompareNoCase(Removal.Folder);
    if (!Leftovers.m_Found.GetSize() || !InitCommonControlsEx(&Controls))
        return FALSE;
    if (DialogBoxParamW(shell32_hInstance, MAKEINTRESOURCEW(IDD_APPS_LEFTOVERS), NULL, LeftoverDialogProc,
                        (LPARAM)&Data) != IDOK)
        return Told;
    CLeftovers Now(Removal);
    for (int i = 0; i < Leftovers.m_Found.GetSize(); i++)
    {
        const CStringW &Path = Leftovers.m_Found[i];

        if (Kept.IsEmpty() && EntryIsGone(Removal.Id) && Now.IsAllowed(Path) && SHELL32_RecycleItem(Path) == ERROR_SUCCESS)
            continue;
        Kept += L"\n";
        Kept += Path;
    }
    if (!Kept.IsEmpty())
        MessageBoxW(NULL, AppsText(IDS_APPS_KEPT, Kept), Removal.Name, MB_OK | MB_ICONWARNING | MB_SETFOREGROUND);
    return Told;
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

/* TRUE only if the uninstaller succeeded and every process that it started has ended */
static BOOL
WaitForEnd(const APP_REMOVAL &Removal)
{
    ULONGLONG End = GetTickCount64() + UNINSTALL_END_WAIT_MS;
    DWORD Exit;

    if (!Removal.Process || !Removal.Port)
        return FALSE;
    for (;;)
    {
        JOBOBJECT_BASIC_ACCOUNTING_INFORMATION Processes;
        ULONGLONG Now = GetTickCount64();
        OVERLAPPED *Overlapped;
        ULONG_PTR Key;
        DWORD Message;

        if (!QueryInformationJobObject(Removal.Job, JobObjectBasicAccountingInformation, &Processes, sizeof(Processes), NULL))
            return FALSE;
        if (!Processes.ActiveProcesses)
            break;
        if (Now >= End || !GetQueuedCompletionStatus(Removal.Port, &Message, &Key, &Overlapped, (DWORD)(End - Now)))
            return FALSE;
    }
    return GetExitCodeProcess(Removal.Process, &Exit) && Exit == ERROR_SUCCESS;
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
        BOOL Ended, Told = FALSE;

        AppsFolderNotify();
        Ended = WaitForEnd(*Removal);
        AppsFolderNotify();
        if (Ended && EntryIsGone(Removal->Id))
            Told = OfferLeftovers(*Removal);
        /* lntget keeps what the user added or changed */
        if (!Told && Removal->Portable && PathIsDirectoryW(Removal->Folder))
            MessageBoxW(NULL, AppsText(IDS_APPS_STAYED, Removal->Folder), Removal->Name, MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND);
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
    Removal->Portable = !InstalledAppText(Id, L"WinGetInstallerType").CompareNoCase(L"portable");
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
