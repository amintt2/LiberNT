/*
 * PROJECT:     LiberNT Windows Storage
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Applications folder: every program once, with its own uninstaller
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <precomp.h>
#include "CAppsFolder.h"
#include "AppsDrop.h"
#include "InstalledApps.h"

#define APPS_ITEM_TAG 0x41504C50
#define APPS_HEADER   8

enum { APPS_COLUMN_NAME, APPS_COLUMN_PUBLISHER, APPS_COLUMN_VERSION, APPS_COLUMNS };
enum { APPS_CMD_OPEN, APPS_CMD_RUNAS, APPS_CMD_LOCATION, APPS_CMD_UNINSTALL, APPS_CMDS };
enum { APPS_PART_LINK, APPS_PART_TARGET, APPS_PART_APP, APPS_PART_NAME, APPS_PARTS };

static const GUID FMTID_AppsColumns = { 0x0cef7d53, 0xfa64, 0x11d1, { 0xa2, 0x03, 0x00, 0x00, 0xf8, 0x1f, 0xed, 0xee } };
static const UINT AppsColumnIds[APPS_COLUMNS] = { 0, 33, 39 };
static const PCWSTR AppsVerbs[APPS_CMDS] = { L"open", L"runas", L"openfilelocation", L"uninstall" };

struct APPS_ITEM
{
    CStringW Part[APPS_PARTS];
};

static BOOL
ReadItem(PCUIDLIST_RELATIVE Pidl, APPS_ITEM &Item)
{
    const BYTE *Data = (const BYTE *)Pidl;
    CHeapPtr<WCHAR> Text;
    UINT Length, Start = 0, Part = 0;
    DWORD Tag;

    if (!Pidl || Pidl->mkid.cb < APPS_HEADER + APPS_PARTS * sizeof(WCHAR) || (Pidl->mkid.cb - APPS_HEADER) % sizeof(WCHAR))
        return FALSE;
    CopyMemory(&Tag, Data + 4, sizeof(Tag));
    Length = (Pidl->mkid.cb - APPS_HEADER) / sizeof(WCHAR);
    if (Tag != APPS_ITEM_TAG || !Text.Allocate(Length))
        return FALSE;
    CopyMemory(Text.m_pData, Data + APPS_HEADER, Length * sizeof(WCHAR));
    for (UINT i = 0; i < Length && Part < APPS_PARTS; i++)
    {
        if (Text[i])
            continue;
        Item.Part[Part++] = Text.m_pData + Start;
        Start = i + 1;
    }
    return Part == APPS_PARTS && Start == Length;
}

static PITEMID_CHILD
CreateItem(PCWSTR Link, PCWSTR Target, PCWSTR App, PCWSTR Name)
{
    const PCWSTR Parts[APPS_PARTS] = { Link, Target, App, Name };
    DWORD Tag = APPS_ITEM_TAG;
    SIZE_T Size = APPS_HEADER;
    BYTE *Item, *Next;

    for (UINT i = 0; i < APPS_PARTS; i++)
        Size += (wcslen(Parts[i]) + 1) * sizeof(WCHAR);
    if (Size + sizeof(USHORT) > MAXUSHORT)
        return NULL;
    Item = (BYTE *)SHAlloc(Size + sizeof(USHORT));
    if (!Item)
        return NULL;
    ZeroMemory(Item, Size + sizeof(USHORT));
    *(USHORT *)Item = (USHORT)Size;
    CopyMemory(Item + 4, &Tag, sizeof(Tag));
    Next = Item + APPS_HEADER;
    for (UINT i = 0; i < APPS_PARTS; i++)
    {
        SIZE_T Bytes = (wcslen(Parts[i]) + 1) * sizeof(WCHAR);

        CopyMemory(Next, Parts[i], Bytes);
        Next += Bytes;
    }
    return (PITEMID_CHILD)Item;
}

static CStringW
ItemParseName(const APPS_ITEM &Item)
{
    if (!Item.Part[APPS_PART_TARGET].IsEmpty())
        return Item.Part[APPS_PART_TARGET];
    return Item.Part[APPS_PART_LINK].IsEmpty() ? Item.Part[APPS_PART_APP].Mid(2) : Item.Part[APPS_PART_LINK];
}

static CStringW
ItemColumn(const APPS_ITEM &Item, UINT Column)
{
    if (Column == APPS_COLUMN_NAME)
        return Item.Part[APPS_PART_NAME];
    if (Item.Part[APPS_PART_APP].IsEmpty())
        return CStringW();
    return InstalledAppText(Item.Part[APPS_PART_APP], Column == APPS_COLUMN_PUBLISHER ? L"Publisher" : L"DisplayVersion");
}

class CAppsEnum :
    public CEnumIDListBase
{
private:
    HRESULT Add(PCWSTR Link, PCWSTR Target, PCWSTR App, PCWSTR Name)
    {
        PITEMID_CHILD Item = CreateItem(Link, Target, App, Name);

        if (!Item)
            return S_FALSE;
        if (AddToEnumList(Item))
            return S_OK;
        ILFree(Item);
        return E_OUTOFMEMORY;
    }

public:
    HRESULT WINAPI Initialize(DWORD dwFlags)
    {
        CSimpleArray<START_LINK> Links;
        CSimpleArray<CStringW> Owned;
        CInstalledApps Apps;
        HRESULT hr;

        if (!(dwFlags & SHCONTF_NONFOLDERS))
            return S_OK;
        Apps.Load();
        StartLinksLoad(Links);
        for (int i = 0; i < Links.GetSize(); i++)
        {
            CStringW App = Apps.Match(Links[i].Target, Links[i].Product);
            SHFILEINFOW Info;

            if (!App.IsEmpty() && !Links[i].Target.IsEmpty() && Links[i].Product.IsEmpty() &&
                !InstalledAppUninstaller(App).CompareNoCase(Links[i].Target))
                continue;
            if (!SHGetFileInfoW(Links[i].Path, 0, &Info, sizeof(Info), SHGFI_DISPLAYNAME) || !Info.szDisplayName[0])
                continue;
            hr = Add(Links[i].Path, Links[i].Target, App, Info.szDisplayName);
            if (FAILED(hr))
                return hr;
            if (!App.IsEmpty() && Owned.Find(App) < 0)
                Owned.Add(App);
        }
        for (int i = 0; i < Apps.m_Apps.GetSize(); i++)
        {
            const CStringW &App = Apps.m_Apps[i].Id;

            if (!InstalledAppListed(Apps.m_Apps[i].Key) || Owned.Find(App) >= 0)
                continue;
            hr = Add(L"", L"", App, InstalledAppText(App, L"DisplayName"));
            if (FAILED(hr))
                return hr;
        }
        return S_OK;
    }

    BEGIN_COM_MAP(CAppsEnum)
        COM_INTERFACE_ENTRY_IID(IID_IEnumIDList, IEnumIDList)
    END_COM_MAP()
};

/* The default menu would hand a deletion to the Recycle Bin, so the folder has its own */
class CAppsMenu :
    public CComObjectRootEx<CComMultiThreadModelNoCS>,
    public IContextMenu
{
private:
    CSimpleArray<APPS_ITEM> m_Items;

    CStringW Location() const
    {
        const APPS_ITEM &Item = m_Items[0];
        WCHAR Path[MAX_PATH * 2];

        if (!Item.Part[APPS_PART_TARGET].IsEmpty())
            return Item.Part[APPS_PART_TARGET];
        if (!Item.Part[APPS_PART_APP].IsEmpty())
        {
            CStringW Folder = InstalledAppFolder(Item.Part[APPS_PART_APP]);

            if (SUCCEEDED(StringCchCopyW(Path, _countof(Path), Folder)) && !PathIsRelativeW(Path) && PathIsDirectoryW(Path))
                return Folder;
        }
        return CStringW();
    }

    BOOL Offers(UINT Command) const
    {
        switch (Command)
        {
            case APPS_CMD_OPEN:
                for (int i = 0; i < m_Items.GetSize(); i++)
                {
                    if (m_Items[i].Part[APPS_PART_LINK].IsEmpty())
                        return FALSE;
                }
                return TRUE;
            case APPS_CMD_RUNAS:
                return m_Items.GetSize() == 1 && !m_Items[0].Part[APPS_PART_LINK].IsEmpty() &&
                       !lstrcmpiW(PathFindExtensionW(m_Items[0].Part[APPS_PART_TARGET]), L".exe");
            case APPS_CMD_LOCATION:
                return m_Items.GetSize() == 1 && !Location().IsEmpty();
            case APPS_CMD_UNINSTALL:
                return m_Items.GetSize() == 1 && !m_Items[0].Part[APPS_PART_APP].IsEmpty() &&
                       InstalledAppRemovable(m_Items[0].Part[APPS_PART_APP]);
        }
        return FALSE;
    }

    HRESULT Launch(const CMINVOKECOMMANDINFO *Info, PCWSTR Verb)
    {
        HRESULT hr = S_OK;

        for (int i = 0; i < m_Items.GetSize() && SUCCEEDED(hr); i++)
        {
            SHELLEXECUTEINFOW Execute = { sizeof(Execute), Info->fMask & SEE_MASK_FLAG_NO_UI, Info->hwnd, Verb };

            Execute.lpFile = m_Items[i].Part[APPS_PART_LINK];
            Execute.nShow = Info->nShow;
            if (!ShellExecuteExW(&Execute))
                hr = HRESULT_FROM_WIN32(GetLastError());
        }
        return hr;
    }

    HRESULT ShowLocation(const CMINVOKECOMMANDINFO *Info)
    {
        CStringW Path = Location();
        CComHeapPtr<ITEMIDLIST> Pidl;
        HRESULT hr;

        if (PathIsDirectoryW(Path))
        {
            SHELLEXECUTEINFOW Execute = { sizeof(Execute), Info->fMask & SEE_MASK_FLAG_NO_UI, Info->hwnd, L"open", Path };

            Execute.nShow = SW_SHOWNORMAL;
            return ShellExecuteExW(&Execute) ? S_OK : HRESULT_FROM_WIN32(GetLastError());
        }
        hr = SHParseDisplayName(Path, NULL, &Pidl, 0, NULL);
        return SUCCEEDED(hr) ? SHOpenFolderAndSelectItems(Pidl, 0, NULL, 0) : hr;
    }

    static UINT FindVerb(PCWSTR Verb)
    {
        for (UINT i = 0; i < APPS_CMDS; i++)
        {
            if (!lstrcmpiW(Verb, AppsVerbs[i]))
                return i;
        }
        return lstrcmpiW(Verb, L"delete") ? APPS_CMDS : (UINT)APPS_CMD_UNINSTALL;
    }

public:
    HRESULT WINAPI Initialize(UINT Count, PCUITEMID_CHILD_ARRAY Pidls)
    {
        for (UINT i = 0; i < Count; i++)
        {
            APPS_ITEM Item;

            if (!ReadItem(Pidls[i], Item))
                return E_INVALIDARG;
            if (!m_Items.Add(Item))
                return E_OUTOFMEMORY;
        }
        return Count ? S_OK : E_INVALIDARG;
    }

    STDMETHOD(QueryContextMenu)(HMENU hmenu, UINT indexMenu, UINT idCmdFirst, UINT idCmdLast, UINT uFlags) override
    {
        static const UINT Texts[APPS_CMDS] = { IDS_OPEN_VERB, IDS_RUNAS_VERB, IDS_OPENFILELOCATION, IDS_APPS_UNINSTALL };

        if (idCmdLast < idCmdFirst || idCmdLast - idCmdFirst < APPS_CMDS - 1)
            return E_INVALIDARG;
        for (UINT i = 0; i < APPS_CMDS; i++)
        {
            CStringW Text;

            if (((uFlags & CMF_DEFAULTONLY) && i != APPS_CMD_OPEN) || !Offers(i) || !Text.LoadStringW(Texts[i]))
                continue;
            if (i == APPS_CMD_UNINSTALL)
                InsertMenuW(hmenu, indexMenu++, MF_BYPOSITION | MF_SEPARATOR, 0, NULL);
            if (InsertMenuW(hmenu, indexMenu, MF_BYPOSITION | MF_STRING, idCmdFirst + i, Text))
                indexMenu++;
            if (i == APPS_CMD_OPEN)
                SetMenuDefaultItem(hmenu, idCmdFirst + i, FALSE);
        }
        return MAKE_HRESULT(SEVERITY_SUCCESS, 0, APPS_CMDS);
    }

    STDMETHOD(InvokeCommand)(CMINVOKECOMMANDINFO *pici) override
    {
        const CMINVOKECOMMANDINFOEX *Extended = (const CMINVOKECOMMANDINFOEX *)pici;
        WCHAR Verb[32];
        UINT Command;

        if (!pici || pici->cbSize < sizeof(*pici))
            return E_INVALIDARG;
        if (pici->cbSize >= sizeof(*Extended) && (pici->fMask & CMIC_MASK_UNICODE) && !IS_INTRESOURCE(Extended->lpVerbW))
            Command = FindVerb(Extended->lpVerbW);
        else if (!IS_INTRESOURCE(pici->lpVerb))
            Command = SHAnsiToUnicode(pici->lpVerb, Verb, _countof(Verb)) ? FindVerb(Verb) : (UINT)APPS_CMDS;
        else
        {
            Command = LOWORD(pici->lpVerb);
            if (Command == FCIDM_SHVIEW_DELETE)
                Command = APPS_CMD_UNINSTALL;
        }
        if (Command >= APPS_CMDS || !Offers(Command))
            return HRESULT_FROM_WIN32(ERROR_NO_ASSOCIATION);
        switch (Command)
        {
            case APPS_CMD_OPEN:
                return Launch(pici, NULL);
            case APPS_CMD_RUNAS:
                return Launch(pici, L"runas");
            case APPS_CMD_LOCATION:
                return ShowLocation(pici);
        }
        if (pici->fMask & CMIC_MASK_FLAG_NO_UI)
            return E_ACCESSDENIED;
        return InstalledAppUninstall(pici->hwnd, m_Items[0].Part[APPS_PART_APP]);
    }

    STDMETHOD(GetCommandString)(UINT_PTR idCmd, UINT uType, UINT *pReserved, CHAR *pszName, UINT cchMax) override
    {
        if (idCmd >= APPS_CMDS || !Offers((UINT)idCmd))
            return uType == GCS_VALIDATEA || uType == GCS_VALIDATEW ? S_FALSE : E_INVALIDARG;
        switch (uType)
        {
            case GCS_VALIDATEA:
            case GCS_VALIDATEW:
                return S_OK;
            case GCS_VERBA:
                return SHUnicodeToAnsi(AppsVerbs[idCmd], pszName, cchMax) ? S_OK : E_FAIL;
            case GCS_VERBW:
                return StringCchCopyW((PWSTR)pszName, cchMax, AppsVerbs[idCmd]);
        }
        return E_NOTIMPL;
    }

    BEGIN_COM_MAP(CAppsMenu)
        COM_INTERFACE_ENTRY_IID(IID_IContextMenu, IContextMenu)
    END_COM_MAP()
};

static HRESULT
CreateProgramIcon(PCWSTR App, REFIID riid, LPVOID *ppvOut)
{
    CComPtr<IDefaultExtractIconInit> Init;
    WCHAR Path[MAX_PATH * 2];
    CStringW Icon = App[0] ? InstalledAppText(App, L"DisplayIcon") : CStringW();
    int Index = 0;
    HRESULT hr = SHCreateDefaultExtractIcon(IID_PPV_ARG(IDefaultExtractIconInit, &Init));

    if (FAILED(hr))
        return hr;
    if (!Icon.IsEmpty() && SUCCEEDED(StringCchCopyW(Path, _countof(Path), Icon)))
    {
        Index = PathParseIconLocationW(Path);
        PathUnquoteSpacesW(Path);
    }
    else
        Path[0] = UNICODE_NULL;
    if (Path[0] && PathFileExistsW(Path))
        hr = Init->SetNormalIcon(Path, Index);
    else
        hr = Init->SetNormalIcon(swShell32Name, -IDI_SHELL_EXE);
    return SUCCEEDED(hr) ? Init->QueryInterface(riid, ppvOut) : hr;
}

STDMETHODIMP CAppsFolder::ParseDisplayName(HWND hwndOwner, LPBC pbc, LPOLESTR lpszDisplayName, DWORD *pchEaten,
                                           PIDLIST_RELATIVE *ppidl, DWORD *pdwAttributes)
{
    CComPtr<IEnumIDList> Enum;
    PITEMID_CHILD Item;
    HRESULT hr;

    if (!ppidl)
        return E_POINTER;
    *ppidl = NULL;
    if (!lpszDisplayName || !lpszDisplayName[0])
        return E_INVALIDARG;
    hr = EnumObjects(hwndOwner, SHCONTF_NONFOLDERS, &Enum);
    if (FAILED(hr))
        return hr;
    while (Enum->Next(1, &Item, NULL) == S_OK)
    {
        APPS_ITEM Data;

        if (ReadItem(Item, Data) && !ItemParseName(Data).CompareNoCase(lpszDisplayName))
        {
            if (pdwAttributes)
                GetAttributesOf(1, (PCUITEMID_CHILD_ARRAY)&Item, pdwAttributes);
            if (pchEaten)
                *pchEaten = (DWORD)wcslen(lpszDisplayName);
            *ppidl = Item;
            return S_OK;
        }
        ILFree(Item);
    }
    return HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
}

STDMETHODIMP CAppsFolder::EnumObjects(HWND hwndOwner, DWORD dwFlags, LPENUMIDLIST *ppEnumIDList)
{
    if (!ppEnumIDList)
        return E_POINTER;
    return ShellObjectCreatorInit<CAppsEnum>(dwFlags, IID_PPV_ARG(IEnumIDList, ppEnumIDList));
}

STDMETHODIMP CAppsFolder::BindToObject(PCUIDLIST_RELATIVE pidl, LPBC pbcReserved, REFIID riid, LPVOID *ppvOut)
{
    if (!ppvOut)
        return E_POINTER;
    *ppvOut = NULL;
    return E_NOTIMPL;
}

STDMETHODIMP CAppsFolder::BindToStorage(PCUIDLIST_RELATIVE pidl, LPBC pbcReserved, REFIID riid, LPVOID *ppvOut)
{
    if (!ppvOut)
        return E_POINTER;
    *ppvOut = NULL;
    return E_NOTIMPL;
}

STDMETHODIMP CAppsFolder::CompareIDs(LPARAM lParam, PCUIDLIST_RELATIVE pidl1, PCUIDLIST_RELATIVE pidl2)
{
    APPS_ITEM Item1, Item2;
    int Result = 0;

    if (!ReadItem(pidl1, Item1) || !ReadItem(pidl2, Item2))
        return E_INVALIDARG;
    if (!(lParam & SHCIDS_CANONICALONLY))
    {
        UINT Column = LOWORD(lParam);

        if (Column >= APPS_COLUMNS)
            return E_INVALIDARG;
        if (Column == APPS_COLUMN_VERSION)
            Result = StrCmpLogicalW(ItemColumn(Item1, Column), ItemColumn(Item2, Column));
        else if (Column == APPS_COLUMN_PUBLISHER)
            Result = StrCmpIW(ItemColumn(Item1, Column), ItemColumn(Item2, Column));
        if (!Result)
            Result = StrCmpLogicalW(Item1.Part[APPS_PART_NAME], Item2.Part[APPS_PART_NAME]);
    }
    if (!Result)
        Result = Item1.Part[APPS_PART_LINK].CompareNoCase(Item2.Part[APPS_PART_LINK]);
    if (!Result && Item1.Part[APPS_PART_LINK].IsEmpty())
        Result = Item1.Part[APPS_PART_APP].CompareNoCase(Item2.Part[APPS_PART_APP]);
    return MAKE_COMPARE_HRESULT(Result);
}

STDMETHODIMP CAppsFolder::CreateViewObject(HWND hwndOwner, REFIID riid, LPVOID *ppvOut)
{
    if (!ppvOut)
        return E_POINTER;
    *ppvOut = NULL;
    if (IsEqualIID(riid, IID_IShellView))
    {
        SFV_CREATE Create = { sizeof(Create), this, NULL, this };
        return SHCreateShellFolderView(&Create, (IShellView **)ppvOut);
    }
    if (IsEqualIID(riid, IID_IContextMenu))
    {
        DEFCONTEXTMENU Menu = { hwndOwner, NULL, m_pidlRoot, this };
        return SHCreateDefaultContextMenu(&Menu, riid, ppvOut);
    }
    if (IsEqualIID(riid, IID_IDropTarget))
        return AppsDropCreate(m_pidlRoot, riid, ppvOut);
    return E_NOINTERFACE;
}

STDMETHODIMP CAppsFolder::GetAttributesOf(UINT cidl, PCUITEMID_CHILD_ARRAY apidl, DWORD *rgfInOut)
{
    if (!rgfInOut || (cidl && !apidl))
        return E_INVALIDARG;
    if (!cidl)
    {
        *rgfInOut &= SFGAO_FOLDER | SFGAO_NONENUMERATED | SFGAO_DROPTARGET;
        return S_OK;
    }
    for (UINT i = 0; i < cidl; i++)
    {
        APPS_ITEM Item;

        if (!ReadItem(apidl[i], Item))
            return E_INVALIDARG;
        if ((*rgfInOut & SFGAO_CANDELETE) &&
            (cidl != 1 || Item.Part[APPS_PART_APP].IsEmpty() || !InstalledAppRemovable(Item.Part[APPS_PART_APP])))
            *rgfInOut &= ~SFGAO_CANDELETE;
    }
    *rgfInOut &= SFGAO_CANDELETE;
    return S_OK;
}

STDMETHODIMP CAppsFolder::GetUIObjectOf(HWND hwndOwner, UINT cidl, PCUITEMID_CHILD_ARRAY apidl, REFIID riid,
                                        UINT *prgfInOut, LPVOID *ppvOut)
{
    APPS_ITEM Item;
    HRESULT hr;

    if (!ppvOut)
        return E_POINTER;
    *ppvOut = NULL;
    if (!cidl || !apidl)
        return E_INVALIDARG;
    if (IsEqualIID(riid, IID_IContextMenu))
        return ShellObjectCreatorInit<CAppsMenu>(cidl, apidl, riid, ppvOut);
    if (IsEqualIID(riid, IID_IDropTarget))
        return AppsDropCreate(m_pidlRoot, riid, ppvOut);
    if (IsEqualIID(riid, IID_IDataObject))
    {
        CComPtr<IDataObject> Data;

        hr = IDataObject_Constructor(hwndOwner, m_pidlRoot, apidl, cidl, TRUE, &Data);
        return SUCCEEDED(hr) ? Data->QueryInterface(riid, ppvOut) : hr;
    }
    if (cidl != 1 || !ReadItem(apidl[0], Item))
        return E_NOINTERFACE;
    if (!IsEqualIID(riid, IID_IExtractIconW) && !IsEqualIID(riid, IID_IExtractIconA))
        return E_NOINTERFACE;
    if (!Item.Part[APPS_PART_LINK].IsEmpty())
    {
        CComHeapPtr<ITEMIDLIST> Link;
        CComPtr<IShellFolder> Parent;
        PCUITEMID_CHILD Child;

        if (SUCCEEDED(SHParseDisplayName(Item.Part[APPS_PART_LINK], NULL, &Link, 0, NULL)) &&
            SUCCEEDED(SHBindToParent(Link, IID_PPV_ARG(IShellFolder, &Parent), &Child)) &&
            SUCCEEDED(Parent->GetUIObjectOf(hwndOwner, 1, &Child, riid, prgfInOut, ppvOut)))
            return S_OK;
    }
    return CreateProgramIcon(Item.Part[APPS_PART_APP], riid, ppvOut);
}

STDMETHODIMP CAppsFolder::GetDisplayNameOf(PCUITEMID_CHILD pidl, DWORD dwFlags, LPSTRRET strRet)
{
    APPS_ITEM Item;

    if (!strRet || !ReadItem(pidl, Item))
        return E_INVALIDARG;
    if (!(dwFlags & SHGDN_FORPARSING) || (dwFlags & SHGDN_FORADDRESSBAR))
        return SHSetStrRet(strRet, (PCWSTR)Item.Part[APPS_PART_NAME]);
    if (dwFlags & SHGDN_INFOLDER)
        return SHSetStrRet(strRet, (PCWSTR)ItemParseName(Item));
    return SHSetStrRet(strRet, (PCWSTR)(L"::{4234D49B-0245-4DF3-B780-3893943456E1}\\" + ItemParseName(Item)));
}

STDMETHODIMP CAppsFolder::SetNameOf(HWND hwndOwner, PCUITEMID_CHILD pidl, LPCOLESTR lpName, DWORD dwFlags,
                                    PITEMID_CHILD *pPidlOut)
{
    if (pPidlOut)
        *pPidlOut = NULL;
    return E_NOTIMPL;
}

STDMETHODIMP CAppsFolder::GetDefaultSearchGUID(GUID *pguid)
{
    return E_NOTIMPL;
}

STDMETHODIMP CAppsFolder::EnumSearches(IEnumExtraSearch **ppenum)
{
    return E_NOTIMPL;
}

STDMETHODIMP CAppsFolder::GetDefaultColumn(DWORD dwRes, ULONG *pSort, ULONG *pDisplay)
{
    if (pSort)
        *pSort = APPS_COLUMN_NAME;
    if (pDisplay)
        *pDisplay = APPS_COLUMN_NAME;
    return S_OK;
}

STDMETHODIMP CAppsFolder::GetDefaultColumnState(UINT iColumn, DWORD *pcsFlags)
{
    if (!pcsFlags || iColumn >= APPS_COLUMNS)
        return E_INVALIDARG;
    *pcsFlags = SHCOLSTATE_TYPE_STR | SHCOLSTATE_ONBYDEFAULT;
    return S_OK;
}

STDMETHODIMP CAppsFolder::GetDetailsEx(PCUITEMID_CHILD pidl, const SHCOLUMNID *pscid, VARIANT *pv)
{
    APPS_ITEM Item;

    if (!pscid || !pv || !ReadItem(pidl, Item))
        return E_INVALIDARG;
    for (UINT i = 0; i < APPS_COLUMNS; i++)
    {
        SHCOLUMNID Column;

        if (FAILED(MapColumnToSCID(i, &Column)) || !IsEqualGUID(Column.fmtid, pscid->fmtid) || Column.pid != pscid->pid)
            continue;
        V_VT(pv) = VT_BSTR;
        V_BSTR(pv) = SysAllocString(ItemColumn(Item, i));
        return V_BSTR(pv) ? S_OK : E_OUTOFMEMORY;
    }
    return E_FAIL;
}

STDMETHODIMP CAppsFolder::GetDetailsOf(PCUITEMID_CHILD pidl, UINT iColumn, SHELLDETAILS *psd)
{
    static const UINT Titles[APPS_COLUMNS] = { IDS_SHV_COLUMN_NAME, IDS_APPS_PUBLISHER, IDS_APPS_VERSION };
    APPS_ITEM Item;

    if (!psd || iColumn >= APPS_COLUMNS)
        return E_INVALIDARG;
    psd->fmt = LVCFMT_LEFT;
    psd->cxChar = iColumn == APPS_COLUMN_VERSION ? 15 : 30;
    if (!pidl)
        return SHSetStrRet(&psd->str, Titles[iColumn]);
    if (!ReadItem(pidl, Item))
        return E_INVALIDARG;
    return SHSetStrRet(&psd->str, (PCWSTR)ItemColumn(Item, iColumn));
}

STDMETHODIMP CAppsFolder::MapColumnToSCID(UINT column, SHCOLUMNID *pscid)
{
    if (!pscid || column >= APPS_COLUMNS)
        return E_INVALIDARG;
    if (column == APPS_COLUMN_NAME)
    {
        pscid->fmtid = FMTID_Storage;
        pscid->pid = PID_STG_NAME;
        return S_OK;
    }
    pscid->fmtid = FMTID_AppsColumns;
    pscid->pid = AppsColumnIds[column];
    return S_OK;
}

STDMETHODIMP CAppsFolder::MessageSFVCB(UINT uMsg, WPARAM wParam, LPARAM lParam)
{
    if (uMsg != SFVM_DEFVIEWMODE)
        return E_NOTIMPL;
    *(FOLDERVIEWMODE *)lParam = FVM_ICON;
    return S_OK;
}

STDMETHODIMP CAppsFolder::GetClassID(CLSID *lpClassId)
{
    if (!lpClassId)
        return E_POINTER;
    *lpClassId = CLSID_AppsFolder;
    return S_OK;
}

STDMETHODIMP CAppsFolder::Initialize(PCIDLIST_ABSOLUTE pidl)
{
    LPITEMIDLIST pidlRoot = ILClone(pidl);

    if (!pidlRoot)
        return E_OUTOFMEMORY;
    m_pidlRoot.Free();
    m_pidlRoot.Attach(pidlRoot);
    return S_OK;
}

STDMETHODIMP CAppsFolder::GetCurFolder(PIDLIST_ABSOLUTE *pidl)
{
    if (!pidl)
        return E_POINTER;
    *pidl = NULL;
    if (!m_pidlRoot)
        return E_UNEXPECTED;
    *pidl = ILClone(m_pidlRoot);
    return *pidl ? S_OK : E_OUTOFMEMORY;
}
