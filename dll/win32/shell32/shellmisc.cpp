/*
 * PROJECT:     LiberNT Shell
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Small documented shell functions for folders, networks, processes and dragging
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"

#include <userenv.h>
#include <winnetwk.h>

WINE_DEFAULT_DEBUG_CHANNEL(shell);

#define DESKTOP_INI_CLASS L".ShellClassInfo"
#define DESKTOP_INI_VIEW  L"ViewState"

EXTERN_C HRESULT WINAPI
IsProcessInIsolatedContainer(BOOL *isProcessInIsolatedContainer)
{
    if (!isProcessInIsolatedContainer)
        return E_INVALIDARG;
    *isProcessInIsolatedContainer = FALSE;
    return S_OK;
}

EXTERN_C HRESULT WINAPI
IsProcessInWDAGContainer(PVOID Reserved, BOOL *isProcessInWDAGContainer)
{
    if (!isProcessInWDAGContainer)
        return E_INVALIDARG;
    *isProcessInWDAGContainer = FALSE;
    return S_OK;
}

EXTERN_C HRESULT WINAPI
SHIsFileAvailableOffline(PCWSTR pwszPath, DWORD *pdwStatus)
{
    TRACE("(%s, %p)\n", debugstr_w(pwszPath), pdwStatus);

    if (!pwszPath || !PathIsNetworkPathW(pwszPath))
        return E_INVALIDARG;
    /* LiberNT has no cache for offline files */
    return E_FAIL;
}

EXTERN_C HRESULT WINAPI
SHStartNetConnectionDialogW(HWND hwnd, LPCWSTR pszRemoteName, DWORD dwType)
{
    TRACE("(%p, %s, %lu)\n", hwnd, debugstr_w(pszRemoteName), dwType);

    if (pszRemoteName)
    {
        NETRESOURCEW Resource = {};
        CONNECTDLGSTRUCTW Dialog = { sizeof(Dialog), hwnd, &Resource, 0 };

        Resource.dwType = dwType == RESOURCETYPE_ANY ? RESOURCETYPE_DISK : dwType;
        Resource.lpRemoteName = const_cast<LPWSTR>(pszRemoteName);
        WNetConnectionDialog1W(&Dialog);
    }
    else
    {
        WNetConnectionDialog(hwnd, dwType == RESOURCETYPE_ANY ? RESOURCETYPE_DISK : dwType);
    }
    return S_OK;
}

EXTERN_C BOOL WINAPI
SHValidateUNC(HWND hwndOwner, PWSTR pszFile, UINT fConnect)
{
    WCHAR Share[MAX_PATH], Local[MAX_PATH];
    DWORD Length = _countof(Local), Result, Flags, Error;
    NETRESOURCEW Resource = {};

    TRACE("(%p, %s, 0x%08x)\n", hwndOwner, debugstr_w(pszFile), fConnect);

    if (!pszFile || !PathIsUNCW(pszFile) || (fConnect & ~VALIDATEUNC_VALID))
        return FALSE;
    if (!(fConnect & (VALIDATEUNC_CONNECT | VALIDATEUNC_PRINT)) && GetFileAttributesW(pszFile) != INVALID_FILE_ATTRIBUTES)
        return TRUE;

    if (FAILED(StringCchCopyW(Share, _countof(Share), pszFile)) || !PathStripToRootW(Share))
        return FALSE;
    Resource.dwType = (fConnect & VALIDATEUNC_PRINT) ? RESOURCETYPE_PRINT : RESOURCETYPE_DISK;
    Resource.lpRemoteName = Share;
    Flags = (fConnect & VALIDATEUNC_NOUI) ? 0 : CONNECT_INTERACTIVE;
    if (fConnect & VALIDATEUNC_CONNECT)
        Flags |= CONNECT_REDIRECT;
    if (fConnect & VALIDATEUNC_PERSIST)
        Flags |= CONNECT_UPDATE_PROFILE;
    Error = WNetUseConnectionW(hwndOwner, &Resource, NULL, NULL, Flags, Local, &Length, &Result);
    if (Error != NO_ERROR)
    {
        SetLastError(Error);
        return FALSE;
    }
    if (fConnect & VALIDATEUNC_CONNECT)
    {
        /* The caller only promises room for the name that it passed */
        if (lstrlenW(Local) > lstrlenW(pszFile))
            return FALSE;
        lstrcpyW(pszFile, Local);
        return TRUE;
    }
    return (fConnect & VALIDATEUNC_PRINT) || GetFileAttributesW(pszFile) != INVALID_FILE_ATTRIBUTES;
}

static BOOL
IsExecutableFile(LPCWSTR Path)
{
    static const LPCWSTR Extensions[] = { L".exe", L".com", L".bat", L".cmd" };
    LPCWSTR Extension = PathFindExtensionW(Path);

    for (UINT i = 0; i < _countof(Extensions); i++)
    {
        if (!lstrcmpiW(Extension, Extensions[i]))
            return TRUE;
    }
    return FALSE;
}

static HRESULT
ExpandString(LPCWSTR Source, BOOL Expand, CStringW &Text)
{
    DWORD Length;
    LPWSTR Buffer;

    Text = Source ? Source : L"";
    if (!Expand || Text.IsEmpty())
        return S_OK;
    Length = ExpandEnvironmentStringsW(Source, NULL, 0);
    if (!Length)
        return HRESULT_FROM_WIN32(GetLastError());
    Buffer = Text.GetBuffer(Length);
    Length = ExpandEnvironmentStringsW(Source, Buffer, Length);
    Text.ReleaseBuffer();
    return Length ? S_OK : HRESULT_FROM_WIN32(GetLastError());
}

EXTERN_C BOOL WINAPI
SHCreateProcessAsUserW(PSHCREATEPROCESSINFOW pscpi)
{
    STARTUPINFOW DefaultStartup = { sizeof(DefaultStartup) }, *Startup;
    PROCESS_INFORMATION Process = {};
    CStringW File, Parameters, Command;
    WCHAR Path[MAX_PATH];
    LPVOID Environment = NULL;
    DWORD Flags, Length, Error = ERROR_SUCCESS;
    BOOL Expand, Created;

    TRACE("(%p)\n", pscpi);

    if (!pscpi || pscpi->cbSize < sizeof(*pscpi) || !pscpi->pszFile || !*pscpi->pszFile)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    Expand = (pscpi->fMask & SEE_MASK_DOENVSUBST) != 0;
    if (FAILED(ExpandString(pscpi->pszFile, Expand, File)) || FAILED(ExpandString(pscpi->pszParameters, Expand, Parameters)))
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    Length = GetFullPathNameW(File, _countof(Path), Path, NULL);
    if (!Length || Length >= _countof(Path))
    {
        SetLastError(Length ? ERROR_FILENAME_EXCED_RANGE : GetLastError());
        return FALSE;
    }
    if (GetFileAttributesW(Path) == INVALID_FILE_ATTRIBUTES)
        return FALSE;
    if (!IsExecutableFile(Path))
    {
        SetLastError(ERROR_NO_ASSOCIATION);
        return FALSE;
    }

    Command.Format(L"\"%s\"", Path);
    if (!Parameters.IsEmpty())
        Command += L" " + Parameters;
    Flags = pscpi->dwCreationFlags;
    if (pscpi->fMask & SEE_MASK_NO_CONSOLE)
        Flags |= CREATE_NEW_CONSOLE;
    Startup = pscpi->lpStartupInfo ? pscpi->lpStartupInfo : &DefaultStartup;

    if (pscpi->hUserToken)
    {
        if (CreateEnvironmentBlock(&Environment, pscpi->hUserToken, FALSE))
            Flags |= CREATE_UNICODE_ENVIRONMENT;
        else
            Environment = NULL;
        Created = CreateProcessAsUserW(pscpi->hUserToken, Path, Command.GetBuffer(), pscpi->lpProcessAttributes,
                                       pscpi->lpThreadAttributes, pscpi->bInheritHandles, Flags, Environment,
                                       pscpi->pszCurrentDirectory, Startup, &Process);
        Error = Created ? ERROR_SUCCESS : GetLastError();
        if (Environment)
            DestroyEnvironmentBlock(Environment);
    }
    else
    {
        Created = CreateProcessW(Path, Command.GetBuffer(), pscpi->lpProcessAttributes, pscpi->lpThreadAttributes,
                                 pscpi->bInheritHandles, Flags, NULL, pscpi->pszCurrentDirectory, Startup, &Process);
        Error = Created ? ERROR_SUCCESS : GetLastError();
    }
    if (!Created)
    {
        SetLastError(Error);
        return FALSE;
    }
    if (pscpi->lpProcessInformation && (pscpi->fMask & SEE_MASK_NOCLOSEPROCESS))
    {
        *pscpi->lpProcessInformation = Process;
        return TRUE;
    }
    CloseHandle(Process.hThread);
    CloseHandle(Process.hProcess);
    if (pscpi->lpProcessInformation)
    {
        Process.hThread = Process.hProcess = NULL;
        *pscpi->lpProcessInformation = Process;
    }
    return TRUE;
}

EXTERN_C HRESULT WINAPI
StgMakeUniqueName(IStorage *pstgParent, PCWSTR pszFileSpec, DWORD grfMode, REFIID riid, void **ppv)
{
    const BOOL WantStorage = IsEqualIID(riid, IID_IStorage);
    const DWORD Mode = grfMode & ~STGM_CREATE;
    CComPtr<IUnknown> Element;
    CStringW Base, Name;
    LPCWSTR Extension;
    HRESULT hr;

    TRACE("(%p, %s, 0x%lx, %s, %p)\n", pstgParent, debugstr_w(pszFileSpec), grfMode, debugstr_guid(&riid), ppv);

    if (!ppv)
        return E_POINTER;
    *ppv = NULL;
    if (!pstgParent || !pszFileSpec || !*pszFileSpec)
        return E_INVALIDARG;

    Extension = PathFindExtensionW(pszFileSpec);
    Base.SetString(pszFileSpec, (int)(Extension - pszFileSpec));
    for (UINT Number = 1; Number < 10000; Number++)
    {
        if (Number == 1)
            Name = pszFileSpec;
        else
            Name.Format(L"%s (%u)%s", (LPCWSTR)Base, Number, Extension);
        if (WantStorage)
            hr = pstgParent->CreateStorage(Name, Mode, 0, 0, (IStorage **)&Element);
        else
            hr = pstgParent->CreateStream(Name, Mode, 0, 0, (IStream **)&Element);
        if (SUCCEEDED(hr))
            return Element->QueryInterface(riid, ppv);
        if (hr != STG_E_FILEALREADYEXISTS)
            return hr;
    }
    return STG_E_FILEALREADYEXISTS;
}

static BOOL
ReadIniText(LPCWSTR Ini, LPCWSTR Section, LPCWSTR Key, CStringW &Text)
{
    WCHAR Value[2 * MAX_PATH];

    if (!GetPrivateProfileStringW(Section, Key, NULL, Value, _countof(Value), Ini))
        return FALSE;
    Text = Value;
    return TRUE;
}

static HRESULT
CopyText(LPCWSTR Text, LPWSTR Buffer, DWORD Length)
{
    if (!Buffer || !Length)
        return E_INVALIDARG;
    return StringCchCopyW(Buffer, Length, Text);
}

static BOOL
ReadIniIcon(LPCWSTR Ini, CStringW &File, int *Index)
{
    if (ReadIniText(Ini, DESKTOP_INI_CLASS, L"IconResource", File))
    {
        *Index = PathParseIconLocationW(File.GetBuffer());
        File.ReleaseBuffer();
        return TRUE;
    }
    *Index = GetPrivateProfileIntW(DESKTOP_INI_CLASS, L"IconIndex", 0, Ini);
    return ReadIniText(Ini, DESKTOP_INI_CLASS, L"IconFile", File);
}

static HRESULT
ReadFolderSettings(LPSHFOLDERCUSTOMSETTINGSW Settings, LPCWSTR Ini)
{
    HRESULT hr = S_OK;
    CStringW Text;
    DWORD Found = 0;
    int Index;

    if (Settings->dwMask & FCSM_ICONFILE)
    {
        if (ReadIniIcon(Ini, Text, &Index))
        {
            if (SUCCEEDED(hr = ExpandString(CStringW(Text), TRUE, Text)))
                hr = CopyText(Text, Settings->pszIconFile, Settings->cchIconFile);
            Settings->iIconIndex = Index;
            Found |= FCSM_ICONFILE;
        }
        else if (Settings->pszIconFile && Settings->cchIconFile)
        {
            *Settings->pszIconFile = UNICODE_NULL;
        }
    }
    if (SUCCEEDED(hr) && (Settings->dwMask & FCSM_INFOTIP))
    {
        if (ReadIniText(Ini, DESKTOP_INI_CLASS, L"InfoTip", Text))
        {
            hr = CopyText(Text, Settings->pszInfoTip, Settings->cchInfoTip);
            if (SUCCEEDED(hr) && Text[0] == L'@')
                SHLoadIndirectString(Text, Settings->pszInfoTip, Settings->cchInfoTip, NULL);
            Found |= FCSM_INFOTIP;
        }
        else if (Settings->pszInfoTip && Settings->cchInfoTip)
        {
            *Settings->pszInfoTip = UNICODE_NULL;
        }
    }
    if (SUCCEEDED(hr) && (Settings->dwMask & FCSM_LOGO))
    {
        if (ReadIniText(Ini, DESKTOP_INI_CLASS, L"Logo", Text))
        {
            if (SUCCEEDED(hr = ExpandString(CStringW(Text), TRUE, Text)))
                hr = CopyText(Text, Settings->pszLogo, Settings->cchLogo);
            Found |= FCSM_LOGO;
        }
        else if (Settings->pszLogo && Settings->cchLogo)
        {
            *Settings->pszLogo = UNICODE_NULL;
        }
    }
    if (SUCCEEDED(hr) && (Settings->dwMask & FCSM_CLSID))
    {
        if (!Settings->pclsid)
            return E_INVALIDARG;
        *Settings->pclsid = CLSID_NULL;
        if ((ReadIniText(Ini, DESKTOP_INI_CLASS, L"CLSID2", Text) || ReadIniText(Ini, DESKTOP_INI_CLASS, L"CLSID", Text)) &&
            SUCCEEDED(CLSIDFromString(Text, Settings->pclsid)))
            Found |= FCSM_CLSID;
    }
    if (SUCCEEDED(hr) && (Settings->dwMask & FCSM_VIEWID))
    {
        if (!Settings->pvid)
            return E_INVALIDARG;
        *Settings->pvid = GUID_NULL;
        if (ReadIniText(Ini, DESKTOP_INI_VIEW, L"Vid", Text) && SUCCEEDED(CLSIDFromString(Text, Settings->pvid)))
            Found |= FCSM_VIEWID;
    }
    if (FAILED(hr))
        return hr;
    Settings->dwMask = Found;
    return S_OK;
}

static HRESULT
WriteIniText(LPCWSTR Ini, LPCWSTR Section, LPCWSTR Key, LPCWSTR Text, DWORD Length, BOOL Force)
{
    CStringW Value, Old;

    if (!Force && ReadIniText(Ini, Section, Key, Old))
        return S_OK;
    if (Text && *Text)
    {
        if (Length)
            Value.SetString(Text, (int)min(Length, (DWORD)lstrlenW(Text)));
        else
            Value = Text;
    }
    /* Without a text the key is removed */
    if (WritePrivateProfileStringW(Section, Key, Value.IsEmpty() ? NULL : (LPCWSTR)Value, Ini))
        return S_OK;
    return HRESULT_FROM_WIN32(GetLastError());
}

static HRESULT
WriteIniGuid(LPCWSTR Ini, LPCWSTR Section, LPCWSTR Key, const GUID *Guid, BOOL Force)
{
    WCHAR Text[40] = L"";

    if (Guid)
        StringFromGUID2(*Guid, Text, _countof(Text));
    return WriteIniText(Ini, Section, Key, Text, 0, Force);
}

static HRESULT
WriteIniIcon(LPCWSTR Ini, const SHFOLDERCUSTOMSETTINGSW *Settings, BOOL Force)
{
    CStringW File, Old;
    HRESULT hr;
    int Index;

    if (!Force && ReadIniIcon(Ini, Old, &Index))
        return S_OK;
    if (Settings->pszIconFile && *Settings->pszIconFile)
    {
        if (Settings->cchIconFile)
            File.SetString(Settings->pszIconFile, (int)min(Settings->cchIconFile, (DWORD)lstrlenW(Settings->pszIconFile)));
        else
            File = Settings->pszIconFile;
        File.AppendFormat(L",%d", Settings->iIconIndex);
    }
    hr = WriteIniText(Ini, DESKTOP_INI_CLASS, L"IconResource", File, 0, TRUE);
    if (SUCCEEDED(hr))
        hr = WriteIniText(Ini, DESKTOP_INI_CLASS, L"IconFile", NULL, 0, TRUE);
    if (SUCCEEDED(hr))
        hr = WriteIniText(Ini, DESKTOP_INI_CLASS, L"IconIndex", NULL, 0, TRUE);
    return hr;
}

/* A file that starts with this mark keeps every character, otherwise the profile functions write the ANSI code page */
static HRESULT
PrepareIni(LPCWSTR Ini)
{
    static const WCHAR Mark = 0xFEFF;
    HANDLE File;
    DWORD Written;
    BOOL Result;

    File = CreateFileW(Ini, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM, NULL);
    if (File == INVALID_HANDLE_VALUE)
        return GetLastError() == ERROR_FILE_EXISTS ? S_OK : HRESULT_FROM_WIN32(GetLastError());
    Result = WriteFile(File, &Mark, sizeof(Mark), &Written, NULL);
    CloseHandle(File);
    return Result ? S_OK : E_FAIL;
}

static HRESULT
WriteFolderSettings(const SHFOLDERCUSTOMSETTINGSW *Settings, LPCWSTR Ini, BOOL Force)
{
    HRESULT hr = PrepareIni(Ini);

    if (SUCCEEDED(hr) && (Settings->dwMask & FCSM_ICONFILE))
        hr = WriteIniIcon(Ini, Settings, Force);
    if (SUCCEEDED(hr) && (Settings->dwMask & FCSM_INFOTIP))
        hr = WriteIniText(Ini, DESKTOP_INI_CLASS, L"InfoTip", Settings->pszInfoTip, Settings->cchInfoTip, Force);
    if (SUCCEEDED(hr) && (Settings->dwMask & FCSM_LOGO))
        hr = WriteIniText(Ini, DESKTOP_INI_CLASS, L"Logo", Settings->pszLogo, Settings->cchLogo, Force);
    if (SUCCEEDED(hr) && (Settings->dwMask & FCSM_CLSID))
        hr = WriteIniGuid(Ini, DESKTOP_INI_CLASS, L"CLSID", Settings->pclsid, Force);
    if (SUCCEEDED(hr) && (Settings->dwMask & FCSM_VIEWID))
        hr = WriteIniGuid(Ini, DESKTOP_INI_VIEW, L"Vid", Settings->pvid, Force);
    WritePrivateProfileStringW(NULL, NULL, NULL, Ini);
    return hr;
}

EXTERN_C HRESULT WINAPI
SHGetSetFolderCustomSettings(LPSHFOLDERCUSTOMSETTINGSW pfcs, PCWSTR pszPath, DWORD dwReadWrite)
{
    WCHAR Ini[MAX_PATH];
    DWORD Attributes;
    HRESULT hr;

    TRACE("(%p, %s, 0x%lx)\n", pfcs, debugstr_w(pszPath), dwReadWrite);

    if (!pfcs || pfcs->dwSize < sizeof(*pfcs) || !pszPath || !(dwReadWrite & FCS_WRITE) || (dwReadWrite & ~FCS_WRITE))
        return E_INVALIDARG;
    Attributes = GetFileAttributesW(pszPath);
    if (Attributes == INVALID_FILE_ATTRIBUTES)
        return HRESULT_FROM_WIN32(GetLastError());
    if (!(Attributes & FILE_ATTRIBUTE_DIRECTORY))
        return HRESULT_FROM_WIN32(ERROR_DIRECTORY);
    if (!PathCombineW(Ini, pszPath, L"desktop.ini"))
        return HRESULT_FROM_WIN32(ERROR_FILENAME_EXCED_RANGE);

    if (dwReadWrite == FCS_READ)
        return ReadFolderSettings(pfcs, Ini);
    hr = WriteFolderSettings(pfcs, Ini, dwReadWrite == FCS_FORCEWRITE);
    if (FAILED(hr))
        return hr;
    /* The shell reads desktop.ini only in folders with this mark */
    if (!PathIsSystemFolderW(pszPath, Attributes))
        PathMakeSystemFolderW(pszPath);
    SHChangeNotify(SHCNE_UPDATEITEM, SHCNF_PATHW, pszPath, NULL);
    return S_OK;
}

EXTERN_C BOOL WINAPI
DAD_DragEnterEx2(HWND hwndTarget, POINT ptStart, IDataObject *pdtObject)
{
    return DAD_DragEnterEx(hwndTarget, ptStart);
}

EXTERN_C BOOL WINAPI
DAD_AutoScroll(HWND hwnd, AUTO_SCROLL_DATA *pad, const POINT *pptNow)
{
    const DWORD Now = GetTickCount();
    LONG Style, EdgeX, EdgeY;
    RECT Client;

    TRACE("(%p, %p, %p)\n", hwnd, pad, pptNow);

    if (!pad || !pptNow || (UINT)pad->iNextSample >= NUM_POINTS || !GetClientRect(hwnd, &Client))
        return FALSE;
    pad->pts[pad->iNextSample] = *pptNow;
    pad->dwTimes[pad->iNextSample] = Now;
    if (++pad->iNextSample == NUM_POINTS)
    {
        pad->iNextSample = 0;
        pad->bFull = TRUE;
    }
    if (!pad->bFull)
        return FALSE;
    if (pad->dwLastScroll && Now - pad->dwLastScroll < GetDoubleClickTime() / 5)
        return TRUE;

    Style = GetWindowLongW(hwnd, GWL_STYLE);
    EdgeX = min(GetSystemMetrics(SM_CXVSCROLL) * 2, Client.right / 4);
    EdgeY = min(GetSystemMetrics(SM_CYHSCROLL) * 2, Client.bottom / 4);
    if (Style & WS_VSCROLL)
    {
        if (pptNow->y < EdgeY)
            SendMessageW(hwnd, WM_VSCROLL, SB_LINEUP, 0);
        else if (pptNow->y >= Client.bottom - EdgeY)
            SendMessageW(hwnd, WM_VSCROLL, SB_LINEDOWN, 0);
    }
    if (Style & WS_HSCROLL)
    {
        if (pptNow->x < EdgeX)
            SendMessageW(hwnd, WM_HSCROLL, SB_LINELEFT, 0);
        else if (pptNow->x >= Client.right - EdgeX)
            SendMessageW(hwnd, WM_HSCROLL, SB_LINERIGHT, 0);
    }
    pad->dwLastScroll = Now;
    return TRUE;
}
