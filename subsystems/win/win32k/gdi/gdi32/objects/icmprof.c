/*
 * PROJECT:     LiberNT GDI32
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Output color profiles of device contexts
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <precomp.h>
#include <winuser.h>
#include <winreg.h>
#include <icm.h>

#define NDEBUG
#include <debug.h>

#define ICM_KEY L"Software\\Microsoft\\Windows NT\\CurrentVersion\\ICM\\"
#define ICC_HEADER_SIZE 128
#define ICC_SPACE_OFFSET 16
#define ICC_SIGNATURE_OFFSET 36
#define COLOR_BLOCK 256

BOOL
FASTCALL
IntGetLogColorSpaceW(HCOLORSPACE hCS, LPLOGCOLORSPACEW lplcpw);

typedef struct _GDI_DC_PROFILE
{
    LIST_ENTRY Entry;
    HDC hdc;
    WCHAR Path[MAX_PATH];
} GDI_DC_PROFILE, *PGDI_DC_PROFILE;

typedef struct _MSCMS_FUNCTIONS
{
    HPROFILE (WINAPI *OpenColorProfileW)(PPROFILE, DWORD, DWORD, DWORD);
    BOOL (WINAPI *CloseColorProfile)(HPROFILE);
    HTRANSFORM (WINAPI *CreateColorTransformW)(LPLOGCOLORSPACEW, HPROFILE, HPROFILE, DWORD);
    BOOL (WINAPI *DeleteColorTransform)(HTRANSFORM);
    BOOL (WINAPI *TranslateColors)(HTRANSFORM, PCOLOR, DWORD, COLORTYPE, PCOLOR, COLORTYPE);
    BOOL (WINAPI *CheckColors)(HTRANSFORM, PCOLOR, DWORD, COLORTYPE, PBYTE);
    BOOL (WINAPI *InstallColorProfileW)(PCWSTR, PCWSTR);
    BOOL (WINAPI *UninstallColorProfileW)(PCWSTR, PCWSTR, BOOL);
    BOOL (WINAPI *AssociateColorProfileWithDeviceW)(PCWSTR, PCWSTR, PCWSTR);
    BOOL (WINAPI *DisassociateColorProfileFromDeviceW)(PCWSTR, PCWSTR, PCWSTR);
    BOOL (WINAPI *RegisterCMMW)(PCWSTR, DWORD, PCWSTR);
    BOOL (WINAPI *UnregisterCMMW)(PCWSTR, DWORD);
} MSCMS_FUNCTIONS;

static LIST_ENTRY g_DcProfileList = { &g_DcProfileList, &g_DcProfileList };

static const MSCMS_FUNCTIONS *
IntGetMscms(VOID)
{
    static MSCMS_FUNCTIONS Functions;
    static volatile LONG Loaded;
    MSCMS_FUNCTIONS Table;
    HMODULE hModule;

    if (Loaded)
        return &Functions;

    hModule = LoadLibraryExW(L"mscms.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!hModule)
        return NULL;

#define GET_MSCMS(Name) \
    if (!(Table.Name = (PVOID)GetProcAddress(hModule, #Name))) \
    { \
        FreeLibrary(hModule); \
        return NULL; \
    }
    GET_MSCMS(OpenColorProfileW);
    GET_MSCMS(CloseColorProfile);
    GET_MSCMS(CreateColorTransformW);
    GET_MSCMS(DeleteColorTransform);
    GET_MSCMS(TranslateColors);
    GET_MSCMS(CheckColors);
    GET_MSCMS(InstallColorProfileW);
    GET_MSCMS(UninstallColorProfileW);
    GET_MSCMS(AssociateColorProfileWithDeviceW);
    GET_MSCMS(DisassociateColorProfileFromDeviceW);
    GET_MSCMS(RegisterCMMW);
    GET_MSCMS(UnregisterCMMW);
#undef GET_MSCMS

    RtlEnterCriticalSection(&semLocal);
    if (!Loaded)
    {
        Functions = Table;
        InterlockedExchange(&Loaded, TRUE);
        hModule = NULL;
    }
    RtlLeaveCriticalSection(&semLocal);
    if (hModule)
        FreeLibrary(hModule);
    return &Functions;
}

static BOOL
IntGetProfilePath(LPCWSTR pszName, WCHAR Path[MAX_PATH])
{
    static const WCHAR szColor[] = L"\\spool\\drivers\\color\\";
    UINT cch;

    if (wcspbrk(pszName, L"\\/:"))
    {
        if (wcslen(pszName) >= MAX_PATH)
        {
            SetLastError(ERROR_FILENAME_EXCED_RANGE);
            return FALSE;
        }
        wcscpy(Path, pszName);
        return TRUE;
    }

    cch = GetSystemDirectoryW(Path, MAX_PATH);
    if (!cch)
        return FALSE;
    if (cch + _countof(szColor) + wcslen(pszName) > MAX_PATH)
    {
        SetLastError(ERROR_FILENAME_EXCED_RANGE);
        return FALSE;
    }
    wcscat(Path, szColor);
    wcscat(Path, pszName);
    return TRUE;
}

static BOOL
IntGetDefaultProfile(WCHAR Path[MAX_PATH])
{
    return IntGetProfilePath(L"sRGB Color Space Profile.icm", Path);
}

static PGDI_DC_PROFILE
IntFindDcProfile(HDC hdc)
{
    PLIST_ENTRY pEntry;

    for (pEntry = g_DcProfileList.Flink; pEntry != &g_DcProfileList; pEntry = pEntry->Flink)
    {
        PGDI_DC_PROFILE pProfile = CONTAINING_RECORD(pEntry, GDI_DC_PROFILE, Entry);
        if (pProfile->hdc == hdc)
            return pProfile;
    }
    return NULL;
}

static BOOL
IntGetDcProfile(HDC hdc, WCHAR Path[MAX_PATH])
{
    PGDI_DC_PROFILE pProfile;

    RtlEnterCriticalSection(&semLocal);
    pProfile = IntFindDcProfile(hdc);
    if (pProfile)
        wcscpy(Path, pProfile->Path);
    RtlLeaveCriticalSection(&semLocal);
    return pProfile || IntGetDefaultProfile(Path);
}

VOID
FASTCALL
IntForgetDcProfile(HDC hdc)
{
    PGDI_DC_PROFILE pProfile;

    if (IsListEmpty(&g_DcProfileList))
        return;

    RtlEnterCriticalSection(&semLocal);
    pProfile = IntFindDcProfile(hdc);
    if (pProfile)
        RemoveEntryList(&pProfile->Entry);
    RtlLeaveCriticalSection(&semLocal);
    if (pProfile)
        HeapFree(GetProcessHeap(), 0, pProfile);
}

VOID
FASTCALL
IntReleaseDcProfile(HDC hdc)
{
    HWND hwnd;

    if (IsListEmpty(&g_DcProfileList))
        return;

    hwnd = WindowFromDC(hdc);
    if (hwnd && (GetClassLongPtrW(hwnd, GCL_STYLE) & (CS_OWNDC | CS_CLASSDC)))
        return;
    IntForgetDcProfile(hdc);
}

static BOOL
IntCheckProfileFile(LPCWSTR pszPath, BOOL bRgbOnly)
{
    BYTE Header[ICC_HEADER_SIZE];
    DWORD cbRead;
    HANDLE hFile;
    BOOL Ret;

    hFile = CreateFileW(pszPath,
                        GENERIC_READ,
                        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                        NULL,
                        OPEN_EXISTING,
                        0,
                        NULL);
    if (hFile == INVALID_HANDLE_VALUE)
        return FALSE;

    Ret = ReadFile(hFile, Header, sizeof(Header), &cbRead, NULL) &&
          cbRead == sizeof(Header) &&
          !memcmp(&Header[ICC_SIGNATURE_OFFSET], "acsp", 4) &&
          (!bRgbOnly || !memcmp(&Header[ICC_SPACE_OFFSET], "RGB ", 4));
    CloseHandle(hFile);
    if (!Ret)
        SetLastError(ERROR_INVALID_PROFILE);
    return Ret;
}

static LPWSTR
IntAnsiToUnicode(LPCSTR psz)
{
    int cch = MultiByteToWideChar(CP_ACP, 0, psz, -1, NULL, 0);
    LPWSTR pszW = HeapAlloc(GetProcessHeap(), 0, cch * sizeof(WCHAR));

    if (pszW)
        MultiByteToWideChar(CP_ACP, 0, psz, -1, pszW, cch);
    else
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    return pszW;
}

/*
 * @implemented
 */
BOOL
WINAPI
GetICMProfileA(
    HDC hdc,
    LPDWORD pBufSize,
    LPSTR pszFilename)
{
    WCHAR Path[MAX_PATH];
    DWORD cchPath = MAX_PATH;
    DWORD cbNeeded;
    BOOL Ret = FALSE;

    if (!hdc || !pBufSize || !GetICMProfileW(hdc, &cchPath, Path))
        return FALSE;

    cbNeeded = WideCharToMultiByte(CP_ACP, 0, Path, -1, NULL, 0, NULL, NULL);
    if (pszFilename)
    {
        if (*pBufSize >= cbNeeded)
            Ret = WideCharToMultiByte(CP_ACP, 0, Path, -1, pszFilename, *pBufSize, NULL, NULL) != 0;
        else
            SetLastError(ERROR_INSUFFICIENT_BUFFER);
    }
    *pBufSize = cbNeeded;
    return Ret;
}

/*
 * @implemented
 */
BOOL
WINAPI
GetICMProfileW(
    HDC hdc,
    LPDWORD pBufSize,
    LPWSTR pszFilename)
{
    WCHAR Path[MAX_PATH];
    DWORD cchNeeded;
    BOOL Ret = FALSE;

    if (!hdc || !pBufSize || !IntGetDcProfile(hdc, Path))
        return FALSE;

    cchNeeded = wcslen(Path) + 1;
    if (pszFilename)
    {
        if (*pBufSize >= cchNeeded)
        {
            wcscpy(pszFilename, Path);
            Ret = TRUE;
        }
        else
            SetLastError(ERROR_INSUFFICIENT_BUFFER);
    }
    *pBufSize = cchNeeded;
    return Ret;
}

/*
 * @implemented
 */
BOOL
WINAPI
SetICMProfileA(
    HDC hdc,
    LPSTR pszFileName)
{
    LPWSTR pszFileNameW;
    BOOL Ret;

    if (!pszFileName)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    pszFileNameW = IntAnsiToUnicode(pszFileName);
    if (!pszFileNameW)
        return FALSE;
    Ret = SetICMProfileW(hdc, pszFileNameW);
    HeapFree(GetProcessHeap(), 0, pszFileNameW);
    return Ret;
}

/*
 * @implemented
 */
BOOL
WINAPI
SetICMProfileW(
    HDC hdc,
    LPWSTR pszFileName)
{
    PGDI_DC_PROFILE pProfile, pNew;
    WCHAR Default[MAX_PATH];

    if (!pszFileName)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!GdiGetDcAttr(hdc))
    {
        SetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    }

    pNew = HeapAlloc(GetProcessHeap(), 0, sizeof(*pNew));
    if (!pNew)
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    pNew->hdc = hdc;
    if (!IntGetProfilePath(pszFileName, pNew->Path) || !IntGetDefaultProfile(Default))
    {
        HeapFree(GetProcessHeap(), 0, pNew);
        return FALSE;
    }
    if (_wcsicmp(pNew->Path, Default) == 0)
    {
        HeapFree(GetProcessHeap(), 0, pNew);
        IntForgetDcProfile(hdc);
        return TRUE;
    }
    if (!IntCheckProfileFile(pNew->Path, GetObjectType(hdc) == OBJ_MEMDC))
    {
        DWORD dwError = GetLastError();
        HeapFree(GetProcessHeap(), 0, pNew);
        SetLastError(dwError);
        return FALSE;
    }

    RtlEnterCriticalSection(&semLocal);
    pProfile = IntFindDcProfile(hdc);
    if (pProfile)
        RemoveEntryList(&pProfile->Entry);
    InsertHeadList(&g_DcProfileList, &pNew->Entry);
    RtlLeaveCriticalSection(&semLocal);
    if (pProfile)
        HeapFree(GetProcessHeap(), 0, pProfile);
    return TRUE;
}

typedef struct _PROFILE_LIST
{
    DWORD Count;
    WCHAR (*Paths)[MAX_PATH];
} PROFILE_LIST, *PPROFILE_LIST;

static BOOL
IntAddProfile(PPROFILE_LIST pList, LPCWSTR pszPath)
{
    PVOID Paths;
    DWORD i;

    if (GetFileAttributesW(pszPath) == INVALID_FILE_ATTRIBUTES)
        return TRUE;
    for (i = 0; i < pList->Count; i++)
    {
        if (_wcsicmp(pList->Paths[i], pszPath) == 0)
            return TRUE;
    }
    if (pList->Paths)
        Paths = HeapReAlloc(GetProcessHeap(), 0, pList->Paths, (pList->Count + 1) * sizeof(*pList->Paths));
    else
        Paths = HeapAlloc(GetProcessHeap(), 0, sizeof(*pList->Paths));
    if (!Paths)
        return FALSE;
    pList->Paths = Paths;
    wcscpy(pList->Paths[pList->Count++], pszPath);
    return TRUE;
}

static VOID
IntListProfiles(HDC hdc, PPROFILE_LIST pList)
{
    WCHAR Name[MAX_PATH], Path[MAX_PATH];
    LPCWSTR pszKey = ICM_KEY L"mntr";
    DWORD Index, cchName;
    HKEY hKey;

    switch (GetDeviceCaps(hdc, TECHNOLOGY))
    {
        case DT_RASPRINTER:
        case DT_PLOTTER:
        case DT_CHARSTREAM:
            pszKey = ICM_KEY L"prtr";
            break;
        default:
            if (IntGetDefaultProfile(Path) && !IntAddProfile(pList, Path))
                return;
    }

    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, pszKey, 0, KEY_QUERY_VALUE, &hKey) != ERROR_SUCCESS)
        return;
    for (Index = 0; ; Index++)
    {
        LONG Error;

        cchName = _countof(Name);
        Error = RegEnumValueW(hKey, Index, Name, &cchName, NULL, NULL, NULL, NULL);
        if (Error == ERROR_MORE_DATA)
            continue;
        if (Error != ERROR_SUCCESS)
            break;
        if (IntGetProfilePath(Name, Path) && !IntAddProfile(pList, Path))
            break;
    }
    RegCloseKey(hKey);
}

static int
IntEnumProfiles(HDC hdc, PVOID pfnCallback, LPARAM lParam, BOOL bAnsi)
{
    PROFILE_LIST List = { 0, NULL };
    CHAR PathA[MAX_PATH * 2];
    int Ret = -1;
    DWORD i;

    if (!pfnCallback)
        return -1;
    if (!GdiGetDcAttr(hdc))
    {
        SetLastError(ERROR_INVALID_HANDLE);
        return -1;
    }

    IntListProfiles(hdc, &List);
    for (i = 0; i < List.Count; i++)
    {
        if (bAnsi)
        {
            if (!WideCharToMultiByte(CP_ACP, 0, List.Paths[i], -1, PathA, sizeof(PathA), NULL, NULL))
                continue;
            Ret = ((ICMENUMPROCA)pfnCallback)(PathA, lParam);
        }
        else
            Ret = ((ICMENUMPROCW)pfnCallback)(List.Paths[i], lParam);
        if (Ret == 0)
            break;
    }
    if (List.Paths)
        HeapFree(GetProcessHeap(), 0, List.Paths);
    return Ret;
}

/*
 * @implemented
 */
int
WINAPI
EnumICMProfilesA(
    HDC hdc,
    ICMENUMPROCA pfnCallback,
    LPARAM lParam)
{
    return IntEnumProfiles(hdc, pfnCallback, lParam, TRUE);
}

/*
 * @implemented
 */
int
WINAPI
EnumICMProfilesW(
    HDC hdc,
    ICMENUMPROCW pfnCallback,
    LPARAM lParam)
{
    return IntEnumProfiles(hdc, pfnCallback, lParam, FALSE);
}

static BOOL
IntIsProfileRegistered(LPCWSTR pszFileName)
{
    WCHAR Default[MAX_PATH], Path[MAX_PATH], Class[8];
    LPCWSTR pszName;
    HKEY hRoot, hKey;
    BOOL Ret = FALSE;
    DWORD Index, cch;

    if (!IntGetProfilePath(pszFileName, Path) || !IntGetDefaultProfile(Default))
        return FALSE;
    if (_wcsicmp(Path, Default) == 0)
        return GetFileAttributesW(Path) != INVALID_FILE_ATTRIBUTES;

    for (pszName = Path + wcslen(Path); pszName > Path && !wcschr(L"\\/:", pszName[-1]); pszName--);

    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, ICM_KEY, 0, KEY_ENUMERATE_SUB_KEYS, &hRoot) != ERROR_SUCCESS)
    {
        SetLastError(ERROR_FILE_NOT_FOUND);
        return FALSE;
    }
    for (Index = 0; !Ret; Index++)
    {
        LONG Error;

        cch = _countof(Class);
        Error = RegEnumKeyExW(hRoot, Index, Class, &cch, NULL, NULL, NULL, NULL);
        if (Error == ERROR_MORE_DATA)
            continue;
        if (Error != ERROR_SUCCESS)
            break;
        if (cch != 4 || RegOpenKeyExW(hRoot, Class, 0, KEY_QUERY_VALUE, &hKey) != ERROR_SUCCESS)
            continue;
        Ret = RegQueryValueExW(hKey, pszName, NULL, NULL, NULL, NULL) == ERROR_SUCCESS;
        RegCloseKey(hKey);
    }
    RegCloseKey(hRoot);
    if (!Ret)
        SetLastError(ERROR_FILE_NOT_FOUND);
    return Ret;
}

static BOOL
IntUpdateIcmRegKey(DWORD Reserved, const DWORD *pCmmId, LPWSTR pszFileName, UINT Command)
{
    const MSCMS_FUNCTIONS *Mscms;
    WCHAR Path[MAX_PATH];

    if (Reserved != 0)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    switch (Command)
    {
        case ICM_ADDPROFILE:
        case ICM_DELETEPROFILE:
        case ICM_QUERYPROFILE:
            if (pszFileName)
                break;
            SetLastError(ERROR_INVALID_PARAMETER);
            return FALSE;

        case ICM_REGISTERICMATCHER:
            if (pszFileName && pCmmId)
                break;
            SetLastError(ERROR_INVALID_PARAMETER);
            return FALSE;

        case ICM_UNREGISTERICMATCHER:
            if (pCmmId)
                break;
            SetLastError(ERROR_INVALID_PARAMETER);
            return FALSE;

        case ICM_SETDEFAULTPROFILE:
        case ICM_QUERYMATCH:
            /* FIXME: profiles keep no order and are not matched with device settings */
            SetLastError(ERROR_NOT_SUPPORTED);
            return FALSE;

        default:
            SetLastError(ERROR_INVALID_PARAMETER);
            return FALSE;
    }

    if (Command == ICM_QUERYPROFILE)
        return IntIsProfileRegistered(pszFileName);

    Mscms = IntGetMscms();
    if (!Mscms)
        return FALSE;

    switch (Command)
    {
        case ICM_ADDPROFILE:
            if (!IntCheckProfileFile(pszFileName, FALSE))
                return FALSE;
            if (!Mscms->InstallColorProfileW(NULL, pszFileName) && GetLastError() != ERROR_FILE_EXISTS)
                return FALSE;
            return Mscms->AssociateColorProfileWithDeviceW(NULL, pszFileName, L"");

        case ICM_DELETEPROFILE:
            if (!IntIsProfileRegistered(pszFileName) || !IntGetProfilePath(pszFileName, Path))
                return FALSE;
            return Mscms->DisassociateColorProfileFromDeviceW(NULL, Path, L"") &&
                   Mscms->UninstallColorProfileW(NULL, Path, FALSE);

        case ICM_REGISTERICMATCHER:
            return Mscms->RegisterCMMW(NULL, *pCmmId, pszFileName);

        default:
            return Mscms->UnregisterCMMW(NULL, *pCmmId);
    }
}

/*
 * @implemented
 */
BOOL
WINAPI
UpdateICMRegKeyA(
    DWORD Reserved,
    LPSTR pszCmmId,
    LPSTR pszFileName,
    UINT Command)
{
    LPWSTR pszFileNameW = NULL;
    BOOL Ret;

    if (pszFileName && Command != ICM_QUERYMATCH)
    {
        pszFileNameW = IntAnsiToUnicode(pszFileName);
        if (!pszFileNameW)
            return FALSE;
    }
    Ret = IntUpdateIcmRegKey(Reserved, (const DWORD *)pszCmmId, pszFileNameW, Command);
    if (pszFileNameW)
        HeapFree(GetProcessHeap(), 0, pszFileNameW);
    return Ret;
}

/*
 * @implemented
 */
BOOL
WINAPI
UpdateICMRegKeyW(
    DWORD Reserved,
    LPWSTR pszCmmId,
    LPWSTR pszFileName,
    UINT Command)
{
    return IntUpdateIcmRegKey(Reserved, (const DWORD *)pszCmmId, pszFileName, Command);
}

static HTRANSFORM
IntCreateDcTransform(const MSCMS_FUNCTIONS *Mscms, HDC hdc, DWORD Flags)
{
    LOGCOLORSPACEW lcs;
    WCHAR Path[MAX_PATH];
    HTRANSFORM hTransform;
    HCOLORSPACE hColorSpace;
    HPROFILE hProfile;
    PROFILE Profile;

    if (SetICMMode(hdc, ICM_QUERY) != ICM_ON)
    {
        SetLastError(ERROR_ICM_NOT_ENABLED);
        return NULL;
    }
    hColorSpace = GetColorSpace(hdc);
    if (!hColorSpace)
    {
        RtlZeroMemory(&lcs, sizeof(lcs));
        lcs.lcsSignature = LCS_SIGNATURE;
        lcs.lcsVersion = 0x400;
        lcs.lcsSize = sizeof(lcs);
        lcs.lcsCSType = LCS_sRGB;
        lcs.lcsIntent = LCS_GM_IMAGES;
    }
    else if (!IntGetLogColorSpaceW(hColorSpace, &lcs))
    {
        SetLastError(ERROR_INVALID_COLORSPACE);
        return NULL;
    }
    if (!IntGetDcProfile(hdc, Path))
        return NULL;

    Profile.dwType = PROFILE_FILENAME;
    Profile.pProfileData = Path;
    Profile.cbDataSize = (wcslen(Path) + 1) * sizeof(WCHAR);
    hProfile = Mscms->OpenColorProfileW(&Profile, PROFILE_READ, FILE_SHARE_READ, OPEN_EXISTING);
    if (!hProfile)
        return NULL;
    hTransform = Mscms->CreateColorTransformW(&lcs, hProfile, NULL, BEST_MODE | Flags);
    Mscms->CloseColorProfile(hProfile);
    return hTransform;
}

/*
 * @implemented
 */
BOOL
WINAPI
CheckColorsInGamut(
    HDC hdc,
    LPVOID lpRGBTriple,
    LPVOID lpBuffer,
    DWORD nCount)
{
    const MSCMS_FUNCTIONS *Mscms;
    const RGBTRIPLE *pTriple = lpRGBTriple;
    PBYTE pResult = lpBuffer;
    COLOR Colors[COLOR_BLOCK];
    HTRANSFORM hTransform;
    BOOL Ret = TRUE;
    DWORD i, Block;

    if (!lpRGBTriple || !lpBuffer || !nCount)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!GdiGetDcAttr(hdc))
    {
        SetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    }
    Mscms = IntGetMscms();
    if (!Mscms)
        return FALSE;
    hTransform = IntCreateDcTransform(Mscms, hdc, ENABLE_GAMUT_CHECKING);
    if (!hTransform)
        return FALSE;

    for (; Ret && nCount; nCount -= Block, pTriple += Block, pResult += Block)
    {
        Block = min(nCount, COLOR_BLOCK);
        for (i = 0; i < Block; i++)
        {
            Colors[i].rgb.red = pTriple[i].rgbtRed * 0x101;
            Colors[i].rgb.green = pTriple[i].rgbtGreen * 0x101;
            Colors[i].rgb.blue = pTriple[i].rgbtBlue * 0x101;
        }
        Ret = Mscms->CheckColors(hTransform, Colors, Block, COLOR_RGB, pResult);
    }
    Mscms->DeleteColorTransform(hTransform);
    return Ret;
}

/*
 * @implemented
 */
BOOL
WINAPI
ColorCorrectPalette(
    HDC hdc,
    HPALETTE hPalette,
    DWORD dwFirstEntry,
    DWORD dwNumOfEntries)
{
    const MSCMS_FUNCTIONS *Mscms;
    PALETTEENTRY Entries[COLOR_BLOCK];
    COLOR Colors[COLOR_BLOCK];
    HTRANSFORM hTransform;
    DWORD i, Block, Total;
    BOOL Ret = TRUE;

    if (GetObjectType(hPalette) != OBJ_PAL || !GdiGetDcAttr(hdc))
    {
        SetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    }
    Total = GetPaletteEntries(hPalette, 0, 0, NULL);
    if (!dwNumOfEntries || dwFirstEntry >= Total || dwNumOfEntries > Total - dwFirstEntry)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    Mscms = IntGetMscms();
    if (!Mscms)
        return FALSE;
    hTransform = IntCreateDcTransform(Mscms, hdc, 0);
    if (!hTransform)
        return FALSE;

    for (; Ret && dwNumOfEntries; dwNumOfEntries -= Block, dwFirstEntry += Block)
    {
        Block = min(dwNumOfEntries, COLOR_BLOCK);
        if (GetPaletteEntries(hPalette, dwFirstEntry, Block, Entries) != Block)
        {
            Ret = FALSE;
            break;
        }
        for (i = 0; i < Block; i++)
        {
            Colors[i].rgb.red = Entries[i].peRed * 0x101;
            Colors[i].rgb.green = Entries[i].peGreen * 0x101;
            Colors[i].rgb.blue = Entries[i].peBlue * 0x101;
        }
        Ret = Mscms->TranslateColors(hTransform, Colors, Block, COLOR_RGB, Colors, COLOR_RGB);
        if (!Ret)
            break;
        for (i = 0; i < Block; i++)
        {
            Entries[i].peRed = (Colors[i].rgb.red + 0x80) / 0x101;
            Entries[i].peGreen = (Colors[i].rgb.green + 0x80) / 0x101;
            Entries[i].peBlue = (Colors[i].rgb.blue + 0x80) / 0x101;
        }
        Ret = SetPaletteEntries(hPalette, dwFirstEntry, Block, Entries) == Block;
    }
    Mscms->DeleteColorTransform(hTransform);
    return Ret;
}
