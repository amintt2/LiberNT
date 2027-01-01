/*
 * PROJECT:     LiberNT Explorer
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The Start panel of the default design
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include <commctrl.h>
#include <windowsx.h>
#include <sddl.h>
#include <menuglyphs.h>
#include <shellframe.h>
#include <libernt/dwmframe.h>
#include <libernt/startpins.h>
#include <libernt/startusage.h>
#include "starticons.h"
#include "startitemmenu.h"
#include "startlinks.h"
#include "uninstlink.h"
#include "startpanel.h"
#include "searchbar.h"

enum
{
    SP_TIMER_CLOSE = 1,
    SP_TIMER_SCROLL = 2,
    SP_IDC_SEARCH = 1000,
    SP_RECENT_ITEMS = 6,
    SP_SCROLL_MS = 1200,
    SP_GLASS_OPACITY = 230,
    SP_KEPT_ICONS = 48,
    SPM_INVOKE = WM_APP + 60,
    SPM_ICONS
};

enum START_VIEW
{
    StartViewHome,
    StartViewLetters,
    StartViewResults
};

enum START_ACTION
{
    StartActionOpen,
    StartActionRunAs,
    StartActionLocation,
    StartActionPin,
    StartActionUnpin,
    StartActionUninstall
};

static const struct
{
    UINT Label;
    PCWSTR Glyph;
} g_Actions[] =
{
    { IDS_SP_OPEN, L"open_16_regular" },
    { IDS_SP_RUNAS, L"shield_16_regular" },
    { IDS_SP_LOCATION, L"folder_open_16_regular" },
    { IDS_SM2_PIN, L"pin_16_regular" },
    { IDS_SM2_UNPIN, L"pin_off_16_regular" },
    { IDS_SM2_UNINSTALL, L"delete_16_regular" },
};

static const UINT g_uSettingsPoint = RegisterWindowMessageW(L"LiberNT.Launcher.SettingsPoint");

struct START_COLORS
{
    COLORREF Back;
    COLORREF Text;
    COLORREF Secondary;
    COLORREF Disabled;
    COLORREF Hover;
    COLORREF Pressed;
    COLORREF HoverText;
    COLORREF Border;
    COLORREF Divider;
    COLORREF Card;
    COLORREF Field;
    COLORREF FieldBorder;
    COLORREF Accent;
    COLORREF Scroll;
};

struct START_RECENT
{
    SM2ITEM *pItem;
    BOOL bFile;
};

struct START_APP
{
    SM2ITEM *pItem;
    WCHAR Letter;
};

static COLORREF
StartBlend(COLORREF Ink, COLORREF Base, INT Alpha)
{
    return RGB((GetRValue(Ink) * Alpha + GetRValue(Base) * (255 - Alpha) + 127) / 255,
               (GetGValue(Ink) * Alpha + GetGValue(Base) * (255 - Alpha) + 127) / 255,
               (GetBValue(Ink) * Alpha + GetBValue(Base) * (255 - Alpha) + 127) / 255);
}

/* The heading an app is listed under: its first letter without accents, # for anything that is not a letter */
static WCHAR
StartLetter(PCWSTR pszName)
{
    WCHAR First[2] = { *pszName, UNICODE_NULL }, Parts[8];
    WORD Type = 0;

    if (FoldStringW(MAP_COMPOSITE, First, 1, Parts, _countof(Parts)) > 0)
        First[0] = Parts[0];
    CharUpperW(First);
    return GetStringTypeW(CT_CTYPE1, First, 1, &Type) && (Type & C1_ALPHA) ? First[0] : L'#';
}

static int __cdecl
StartCompareApps(const void *a, const void *b)
{
    const START_APP *First = (const START_APP *)a, *Second = (const START_APP *)b;

    if ((First->Letter == L'#') != (Second->Letter == L'#'))
        return First->Letter == L'#' ? -1 : 1;
    if (First->Letter != Second->Letter)
    {
        INT Order = CompareStringW(LOCALE_USER_DEFAULT, 0, &First->Letter, 1, &Second->Letter, 1);

        return Order && Order != CSTR_EQUAL ? Order - CSTR_EQUAL : First->Letter - Second->Letter;
    }
    return lstrcmpiW(First->pItem->szName, Second->pItem->szName);
}

/* The lower, the better the name answers the query */
static UINT
StartMatchRank(PCWSTR pszName, PCWSTR pszQuery)
{
    INT Length = lstrlenW(pszQuery);
    PCWSTR pszFound;

    if (!lstrcmpiW(pszName, pszQuery))
        return 0;
    if (!StrCmpNIW(pszName, pszQuery, Length))
        return 1;
    for (pszFound = StrStrIW(pszName, pszQuery); pszFound; pszFound = StrStrIW(pszFound + 1, pszQuery))
    {
        if (pszFound > pszName && pszFound[-1] == L' ')
            return 2;
    }
    return 3;
}

/* The compositor gives its shadow to windows with an edge, which the panel then keeps out of its client area */
typedef CWinTraits<WS_POPUP | WS_CLIPCHILDREN, WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_DLGMODALFRAME>
    CStartPanelTraits;

class CStartPanelWnd :
    public CWindowImpl<CStartPanelWnd, CWindow, CStartPanelTraits>,
    public CStartMenuHost,
    public CStartPanelView
{
public:
    DECLARE_WND_CLASS_EX(START_PANEL_CLASS, CS_DBLCLKS, COLOR_WINDOW)

    ITrayWindow *m_Tray;
    HWND m_hwndTray;
    HWND m_hwndEdit;
    HWND m_hwndLabel;
    HWND m_hwndBefore;
    ShellFrame::Theme m_Theme;
    START_COLORS m_Colors;
    HTHEME m_hMaterial;
    HLNTSTYLE m_PlasmaStyle;
    HBRUSH m_hbrField;
    HFONT m_hEditFont;
    UINT m_uFontDpi;
    BOOL m_bFrameStarted;
    Gdiplus::Bitmap *m_pPicture;
    CStringW m_PicturePath;

    SM2_DATA m_Data;
    SIZE_T m_cPinned;
    CAtlArray<START_RECENT> m_Recent;
    CAtlArray<START_APP> m_Apps;
    CAtlArray<START_GROUP> m_Groups;
    CAtlArray<START_GROUP> m_Letters;
    CAtlArray<SM2ITEM *> m_Results;
    CAtlArray<START_ACTION> m_Actions;
    CStartIcons m_Icons;

    START_METRICS m_Metrics;
    CAtlArray<START_ITEM> m_Items;
    LONG m_ContentHeight;
    START_VIEW m_View;
    CStringW m_Query;
    BOOL m_bExpanded;
    LONG m_Scroll;
    LONG m_HomeScroll;

    INT m_iFocus;
    INT m_iHot;
    INT m_iPressed;
    UINT m_Result;
    BOOL m_bKeyboard;
    BOOL m_bTracking;
    BOOL m_bScrollShown;
    BOOL m_bScrollHot;
    POINT m_ptMouse;
    BOOL m_bScrollDrag;
    LONG m_ScrollGrab;
    POINT m_ptPress;
    BOOL m_bPinDrag;
    INT m_DropIndex;
    /* Numbers the layouts, so that a posted item number is not taken for one of a later layout */
    UINT m_Generation;

    CStartItemMenu m_ItemMenu;
    BOOL m_bMenu;
    BOOL m_bClosing;
    ULONGLONG m_CloseTime;
    ULONGLONG m_LastDismiss;
    POINT m_ptPlace;

    CStartPanelWnd() :
        m_Tray(NULL), m_hwndTray(NULL), m_hwndEdit(NULL), m_hwndLabel(NULL), m_hwndBefore(NULL), m_Colors(), m_hMaterial(NULL), m_PlasmaStyle(NULL),
        m_hbrField(NULL), m_hEditFont(NULL), m_uFontDpi(0), m_bFrameStarted(FALSE), m_pPicture(NULL), m_Data(), m_cPinned(0),
        m_Metrics(), m_ContentHeight(0), m_View(StartViewHome), m_bExpanded(FALSE),
        m_Scroll(0), m_HomeScroll(0), m_iFocus(START_NO_ITEM), m_iHot(START_NO_ITEM), m_iPressed(START_NO_ITEM),
        m_Result(0), m_bKeyboard(FALSE), m_bTracking(FALSE), m_bScrollShown(FALSE), m_bScrollHot(FALSE), m_ptMouse(), m_bScrollDrag(FALSE), m_ScrollGrab(0),
        m_ptPress(), m_bPinDrag(FALSE), m_DropIndex(START_NO_ITEM), m_Generation(0), m_bMenu(FALSE), m_bClosing(FALSE), m_CloseTime(0),
        m_LastDismiss(0), m_ptPlace()
    {
        m_Theme.SetFontQuality(ANTIALIASED_QUALITY);
    }

    LONG Sc(LONG Value) const { return StartScale(m_Metrics.Dpi, Value); }
    BOOL IsShown() { return IsWindow() && IsWindowVisible() && !m_bClosing; }

    /* Data */

    PWSTR DefaultPins()
    {
        static const PCWSTR Programs[] = { L"explorer.exe", L"lntget.exe", L"notepad.exe", L"calc.exe", L"mspaint.exe",
                                           L"cmd.exe", L"taskmgr.exe" };
        WCHAR szBrowser[MAX_PATH * 2];
        DWORD cchBrowser = _countof(szBrowser);
        CStringW Browser;
        PWSTR pszPins = StartPinsAdd(L"", L"");

        /* Asking for the program would make the shell look for its file, which can be on the network */
        if (SUCCEEDED(AssocQueryStringW(0, ASSOCSTR_COMMAND, L"http", L"open", szBrowser, &cchBrowser)))
        {
            UninstallKeepProgram(szBrowser);
            if (!PathIsFileSpecW(szBrowser))
                StartNormalizePath(szBrowser, Browser);
            AddDefaultPin(pszPins, PathFindFileNameW(szBrowser), Browser.IsEmpty() ? NULL : (PCWSTR)Browser);
        }
        if (m_Data.Settings)
            AddDefaultPin(pszPins, NULL, m_Data.Settings->szPath);
        for (UINT i = 0; i < _countof(Programs); i++)
            AddDefaultPin(pszPins, Programs[i], NULL);
        return pszPins;
    }

    VOID AddDefaultPin(PWSTR &pszPins, PCWSTR pszProgram, PCWSTR pszPath)
    {
        PWSTR pszNew;

        for (SIZE_T i = 0; pszProgram && i < m_Data.Apps->GetCount(); i++)
        {
            PCWSTR pszTarget = StartMenu2_ItemTarget((*m_Data.Apps)[i]);

            if (pszTarget && !lstrcmpiW(PathFindFileNameW(pszTarget), pszProgram))
            {
                pszPath = (*m_Data.Apps)[i]->szPath;
                break;
            }
        }
        pszNew = pszPins && pszPath ? StartPinsAdd(pszPins, pszPath) : NULL;
        if (pszNew)
        {
            LocalFree(pszPins);
            pszPins = pszNew;
        }
    }

    PWSTR MenuPins() override
    {
        PWSTR pszPins = StartPinsRead();

        return pszPins ? pszPins : DefaultPins();
    }

    VOID CollectApps(SM2ITEM *pParent)
    {
        for (SIZE_T i = 0; i < pParent->Children.GetCount(); i++)
        {
            SM2ITEM *pItem = pParent->Children[i];

            if (pItem->bFolder)
                CollectApps(pItem);
            else
                AddApp(pItem);
        }
    }

    VOID AddApp(SM2ITEM *pItem)
    {
        START_APP App = { pItem, StartLetter(pItem->szName) };

        m_Apps.Add(App);
    }

    VOID BuildLetters()
    {
        START_GROUP Empty = { L'#', 0, 0 };
        SIZE_T Next = 0;

        m_Letters.SetCount(0);
        if (Next < m_Groups.GetCount() && m_Groups[Next].Letter == L'#')
            m_Letters.Add(m_Groups[Next++]);
        else
            m_Letters.Add(Empty);
        for (Empty.Letter = L'A'; Empty.Letter <= L'Z'; Empty.Letter++)
        {
            SIZE_T i = Next;

            while (i < m_Groups.GetCount() && m_Groups[i].Letter != Empty.Letter)
                i++;
            m_Letters.Add(i < m_Groups.GetCount() ? m_Groups[i] : Empty);
        }
        for (; Next < m_Groups.GetCount(); Next++)
        {
            if (m_Groups[Next].Letter < L'A' || m_Groups[Next].Letter > L'Z')
                m_Letters.Add(m_Groups[Next]);
        }
    }

    BOOL Reload()
    {
        PWSTR pszPins;

        DropData();
        if (!StartMenu2_RefreshItems(&m_Data))
            return FALSE;
        pszPins = MenuPins();
        m_cPinned = StartMenu2_SetPins(pszPins, SP_RECENT_ITEMS);
        LocalFree(pszPins);
        m_Icons.Collect();
        NamePins();

        for (SIZE_T i = 0; i < m_Data.RecentFiles->GetCount() && m_Recent.GetCount() < SP_RECENT_ITEMS; i++)
        {
            START_RECENT Recent = { (*m_Data.RecentFiles)[i], TRUE };

            m_Recent.Add(Recent);
        }
        for (SIZE_T i = m_cPinned; i < m_Data.Recent->GetCount() && m_Recent.GetCount() < SP_RECENT_ITEMS; i++)
        {
            START_RECENT Recent = { (*m_Data.Recent)[i], FALSE };

            m_Recent.Add(Recent);
        }

        CollectApps(m_Data.Root);
        if (m_Data.Settings)
            AddApp(m_Data.Settings);
        qsort(m_Apps.GetData(), m_Apps.GetCount(), sizeof(START_APP), StartCompareApps);
        for (SIZE_T i = 0; i < m_Apps.GetCount(); i++)
        {
            START_GROUP Group = { m_Apps[i].Letter, (UINT)i, 0 };

            if (!m_Groups.GetCount() || m_Groups[m_Groups.GetCount() - 1].Letter != Group.Letter)
                m_Groups.Add(Group);
            m_Groups[m_Groups.GetCount() - 1].Count++;
        }
        BuildLetters();
        return TRUE;
    }

    HICON ItemIcon(const SM2ITEM *pItem, INT Size)
    {
        return m_Icons.Get(pItem->szPath, pItem->Written, Size);
    }

    /* Pinned programs on the network get their name with their icon */
    VOID NamePins()
    {
        for (SIZE_T i = 0; i < m_cPinned; i++)
        {
            SM2ITEM *pItem = (*m_Data.Recent)[i];
            PCWSTR pszName = pItem->bNamed ? NULL : m_Icons.Name(pItem->szPath, pItem->Written);

            if (!pszName)
                continue;
            pItem->bNamed = TRUE;
            if (*pszName)
                pItem->szName = pszName;
        }
    }

    VOID DropData()
    {
        EndMouse();
        m_Generation++;
        m_Items.SetCount(0);
        m_Recent.SetCount(0);
        m_Apps.SetCount(0);
        m_Groups.SetCount(0);
        m_Letters.SetCount(0);
        m_Results.SetCount(0);
        m_Actions.SetCount(0);
        m_cPinned = 0;
        m_iFocus = m_iHot = START_NO_ITEM;
    }

    VOID Search()
    {
        const CAtlArray<SM2ITEM *> *pFound = StartMenu2_Search(m_Query);

        m_Results.SetCount(0);
        for (UINT Rank = 0; pFound && Rank <= 3; Rank++)
        {
            if (m_Data.Settings && StrStrIW(m_Data.Settings->szName, m_Query) &&
                StartMatchRank(m_Data.Settings->szName, m_Query) == Rank)
            {
                m_Results.Add(m_Data.Settings);
            }
            for (SIZE_T i = 0; i < pFound->GetCount(); i++)
            {
                if ((*pFound)[i] != m_Data.Settings && StartMatchRank((*pFound)[i]->szName, m_Query) == Rank)
                    m_Results.Add((*pFound)[i]);
            }
        }
        m_Result = 0;
    }

    BOOL IsPinned(PCWSTR pszPath)
    {
        for (SIZE_T i = 0; i < m_cPinned; i++)
        {
            if (!(*m_Data.Recent)[i]->szPath.CompareNoCase(pszPath))
                return TRUE;
        }
        return FALSE;
    }

    VOID BuildActions()
    {
        SM2ITEM *pItem = m_Result < m_Results.GetCount() ? m_Results[m_Result] : NULL;
        CStringW Link;

        m_Actions.SetCount(0);
        if (!pItem)
            return;
        m_Actions.Add(StartActionOpen);
        if (pItem != m_Data.Settings)
        {
            m_Actions.Add(StartActionRunAs);
            m_Actions.Add(StartActionLocation);
        }
        m_Actions.Add(IsPinned(pItem->szPath) ? StartActionUnpin : StartActionPin);
        if (pItem != m_Data.Settings && StartMenu2_UninstallLink(pItem, Link))
            m_Actions.Add(StartActionUninstall);
    }

    SM2ITEM *ItemOf(INT i)
    {
        const START_ITEM *pItem = i >= 0 && (SIZE_T)i < m_Items.GetCount() ? &m_Items[i] : NULL;

        if (!pItem)
            return NULL;
        switch (pItem->Kind)
        {
            case StartKindPin:
                return (*m_Data.Recent)[pItem->Index];
            case StartKindRecent:
                return m_Recent[pItem->Index].pItem;
            case StartKindApp:
                return m_Apps[pItem->Index].pItem;
            case StartKindResult:
                return m_Results[pItem->Index];
            default:
                return NULL;
        }
    }

    VOID Warm()
    {
        INT Size = MulDiv(32, GetDpiForSystem(), 96);
        SIZE_T cShown = ShellThemeOption(LntOptionStartRows, START_PIN_ROWS) * ShellThemeOption(LntOptionStartColumns, START_PIN_COLUMNS);

        m_Icons.Attach(m_hWnd, SPM_ICONS);
        if (!Reload())
            return;
        for (SIZE_T i = 0; i < m_cPinned && i < cShown; i++)
            ItemIcon((*m_Data.Recent)[i], Size);
        for (SIZE_T i = 0; i < m_Recent.GetCount(); i++)
            ItemIcon(m_Recent[i].pItem, Size);
        DropData();
    }

    /* Layout */

    RECT Viewport() const
    {
        RECT rc = { 0, Sc(START_HEADER_HEIGHT), m_Metrics.Width, m_Metrics.Height };

        if (m_View != StartViewResults)
            rc.bottom -= Sc(START_FOOTER_HEIGHT);
        return rc;
    }

    LONG PageHeight() const
    {
        RECT rc = Viewport();

        return rc.bottom - rc.top;
    }

    VOID Layout()
    {
        START_LAYOUT Layout = { NULL, 0, 0, 0 };

        EndMouse();
        m_Generation++;
        for (INT Pass = 0; Pass < 2; Pass++)
        {
            Layout.Count = 0;
            if (m_View == StartViewResults)
            {
                StartLayoutResults(&Layout, &m_Metrics, (UINT)m_Results.GetCount(), (UINT)m_Actions.GetCount());
            }
            else
            {
                if (m_View == StartViewLetters)
                    StartLayoutLetters(&Layout, &m_Metrics, m_Letters.GetData(), (UINT)m_Letters.GetCount());
                else
                    StartLayoutHome(&Layout, &m_Metrics, (UINT)m_cPinned, ShellThemeOption(LntOptionStartRows, START_PIN_ROWS),
                                    m_bExpanded, (UINT)m_Recent.GetCount(), m_Groups.GetData(), (UINT)m_Groups.GetCount());
                StartLayoutFooter(&Layout, &m_Metrics);
            }
            if (Pass)
                break;
            Layout.Capacity = m_Items.SetCount(Layout.Count) ? Layout.Count : 0;
            Layout.Items = m_Items.GetData();
        }
        m_ContentHeight = Layout.ContentHeight;
        m_Scroll = StartClamp(m_Scroll, 0, m_ContentHeight - PageHeight());
        m_iHot = START_NO_ITEM;
        if (m_iFocus >= (INT)m_Items.GetCount())
            m_iFocus = START_NO_ITEM;
        InvalidateRect(NULL, FALSE);
    }

    INT FindItem(START_KIND Kind, UINT Index)
    {
        for (SIZE_T i = 0; i < m_Items.GetCount(); i++)
        {
            if (m_Items[i].Kind == Kind && m_Items[i].Index == Index)
                return (INT)i;
        }
        return START_NO_ITEM;
    }

    RECT ItemRect(INT i) const
    {
        RECT rc = m_Items[i].Rect;

        if (!m_Items[i].Fixed)
            OffsetRect(&rc, 0, Sc(START_HEADER_HEIGHT) - m_Scroll);
        return rc;
    }

    VOID InvalidateItem(INT i)
    {
        RECT rc;

        if (i < 0 || (SIZE_T)i >= m_Items.GetCount())
            return;
        rc = ItemRect(i);
        InflateRect(&rc, Sc(2), Sc(2));
        InvalidateRect(&rc, FALSE);
    }

    RECT SearchRect() const
    {
        RECT rc = { Sc(START_PANEL_SIDE), Sc(17), m_Metrics.Width - Sc(START_PANEL_SIDE), Sc(17) + Sc(32) };

        return rc;
    }

    BOOL ScrollRect(RECT *prc) const
    {
        RECT View = Viewport();
        LONG Track = View.bottom - View.top - Sc(16), Length;

        if (m_ContentHeight <= View.bottom - View.top || Track <= 0)
            return FALSE;
        Length = max(Sc(24), MulDiv(Track, View.bottom - View.top, m_ContentHeight));
        prc->right = View.right - Sc(4);
        prc->left = prc->right - (m_bScrollHot || m_bScrollDrag ? Sc(6) : Sc(2));
        prc->top = View.top + Sc(8) + MulDiv(Track - Length, m_Scroll, m_ContentHeight - (View.bottom - View.top));
        prc->bottom = prc->top + Length;
        return TRUE;
    }

    VOID InvalidateScroll()
    {
        RECT rc = Viewport();

        rc.left = rc.right - Sc(14);
        InvalidateRect(&rc, FALSE);
    }

    /* The bar goes away again a moment after the last scroll or move of the mouse */
    VOID ShowScroll()
    {
        if (!m_bScrollShown)
            InvalidateScroll();
        m_bScrollShown = TRUE;
        SetTimer(SP_TIMER_SCROLL, SP_SCROLL_MS, NULL);
    }

    VOID HideScroll()
    {
        if (m_bScrollHot || m_bScrollDrag)
            return;
        KillTimer(SP_TIMER_SCROLL);
        if (m_bScrollShown)
            InvalidateScroll();
        m_bScrollShown = FALSE;
    }

    VOID ScrollTo(LONG Position)
    {
        RECT rc = Viewport();

        Position = StartClamp(Position, 0, m_ContentHeight - PageHeight());
        if (Position == m_Scroll)
            return;
        m_Scroll = Position;
        InvalidateRect(&rc, FALSE);
        ShowScroll();
    }

    /* Colors */

    VOID RefreshColors()
    {
        COLORREF Back, Text;
        ULONG_PTR Material = 0;

        if (m_hMaterial)
            CloseThemeData(m_hMaterial);
        m_hMaterial = NULL;
        ShellClosePlasmaStyle(&m_PlasmaStyle);
        m_Theme.Update(m_hWnd);
        if (!m_Theme.IsHighContrast())
            m_PlasmaStyle = ShellOpenPlasmaDialogStyle(0);
        if (m_PlasmaStyle || m_Theme.IsHighContrast())
        {
            ShellClearBackdrop(m_hWnd);
        }
        else
        {
            m_hMaterial = OpenThemeData(m_hWnd, L"StartMenu");
            Material = (ULONG_PTR)GetPropW(m_hWnd, DWM_PROP_BACKDROP_COLOR);
            /* The glass of the taskbar is too thin to read small text over a window of the opposite color */
            if (Material && (ULONG_PTR)GetPropW(m_hWnd, DWM_PROP_BACKDROP_OPACITY) <= SP_GLASS_OPACITY)
                SetPropW(m_hWnd, DWM_PROP_BACKDROP_OPACITY, (HANDLE)(ULONG_PTR)(SP_GLASS_OPACITY + 1));
        }

        if (m_Theme.IsHighContrast())
        {
            m_Colors.Back = m_Colors.Card = m_Colors.Field = GetSysColor(COLOR_WINDOW);
            m_Colors.Text = m_Colors.Secondary = m_Colors.Border = m_Colors.Divider = m_Colors.FieldBorder = m_Colors.Scroll =
                GetSysColor(COLOR_WINDOWTEXT);
            m_Colors.Disabled = GetSysColor(COLOR_GRAYTEXT);
            m_Colors.Hover = m_Colors.Pressed = m_Colors.Accent = GetSysColor(COLOR_HIGHLIGHT);
            m_Colors.HoverText = GetSysColor(COLOR_HIGHLIGHTTEXT);
        }
        else
        {
            BOOL bDark;

            if (!m_PlasmaStyle || !ShellPlasmaDialogColors(m_PlasmaStyle, &Back, &Text))
            {
                Back = Material ? (COLORREF)(Material - 1) : m_Theme.Colors().Window;
                Text = ShellColorIsLight(Back) ? RGB(0, 0, 0) : RGB(255, 255, 255);
            }
            bDark = !ShellColorIsLight(Back);
            m_Colors.Back = Back;
            m_Colors.Text = m_Colors.HoverText = StartBlend(Text, Back, bDark ? 0xFF : 0xE4);
            m_Colors.Secondary = StartBlend(Text, Back, bDark ? 0xC5 : 0x9E);
            m_Colors.Disabled = StartBlend(Text, Back, 0x5D);
            m_Colors.Hover = StartBlend(Text, Back, bDark ? 0x14 : 0x0F);
            m_Colors.Pressed = StartBlend(Text, Back, 0x0A);
            m_Colors.Border = StartBlend(Text, Back, 0x19);
            m_Colors.Divider = StartBlend(Text, Back, bDark ? 0x15 : 0x0F);
            m_Colors.Card = StartBlend(RGB(255, 255, 255), Back, bDark ? 0x0D : 0xB3);
            m_Colors.Field = bDark ? StartBlend(RGB(0, 0, 0), Back, 0x4D) : RGB(255, 255, 255);
            m_Colors.FieldBorder = StartBlend(Text, Back, 0x19);
            m_Colors.Accent = m_Theme.Colors().Accent;
            m_Colors.Scroll = StartBlend(Text, Back, 0x8B);
        }
        if (m_hbrField)
            DeleteObject(m_hbrField);
        m_hbrField = CreateSolidBrush(m_Colors.Field);
        InvalidateRect(NULL, FALSE);
        if (m_hwndEdit)
            ::InvalidateRect(m_hwndEdit, NULL, TRUE);
    }

    HFONT Font(ShellFrame::TextStyle Style) const { return m_Theme.Font(Style); }

    VOID LoadPicture()
    {
        WCHAR szKey[256], szPath[MAX_PATH] = L"";
        DWORD cbPath = sizeof(szPath), cbUser = 0;
        HANDLE hToken;
        PTOKEN_USER pUser = NULL;
        PWSTR pszSid = NULL;

        if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &hToken))
        {
            GetTokenInformation(hToken, TokenUser, NULL, 0, &cbUser);
            pUser = (PTOKEN_USER)LocalAlloc(LPTR, cbUser);
            if (pUser && GetTokenInformation(hToken, TokenUser, pUser, cbUser, &cbUser) &&
                ConvertSidToStringSidW(pUser->User.Sid, &pszSid) &&
                SUCCEEDED(StringCchPrintfW(szKey, _countof(szKey),
                                           L"Software\\Microsoft\\Windows\\CurrentVersion\\AccountPicture\\Users\\%s", pszSid)))
            {
                RegGetValueW(HKEY_LOCAL_MACHINE, szKey, L"Image96", RRF_RT_REG_SZ, NULL, szPath, &cbPath);
            }
            LocalFree(pszSid);
            LocalFree(pUser);
            CloseHandle(hToken);
        }
        if (m_PicturePath == szPath)
            return;
        m_PicturePath = szPath;
        delete m_pPicture;
        m_pPicture = szPath[0] && !StartMenu2_IsNetworkPath(szPath) ? new Gdiplus::Bitmap(szPath, FALSE) : NULL;
        if (m_pPicture && (m_pPicture->GetLastStatus() != Gdiplus::Ok || !m_pPicture->GetWidth()))
        {
            delete m_pPicture;
            m_pPicture = NULL;
        }
    }

    /* Text */

    CStringW Label(const START_ITEM &Item)
    {
        CStringW Text;

        switch (Item.Kind)
        {
            case StartKindHeading:
                return (LPCWSTR)SM2Str(Item.Section == StartSectionPinned   ? IDS_SP_PINNED
                                       : Item.Section == StartSectionRecent ? IDS_SP_RECENT
                                       : Item.Section == StartSectionAll    ? IDS_SP_ALL
                                       : Item.Index                         ? IDS_SM2_APPS
                                                                            : IDS_SP_BEST);
            case StartKindToggle:
                return (LPCWSTR)SM2Str(Item.Index ? IDS_SP_SHOWLESS : IDS_SP_SHOWALL);
            case StartKindPin:
                return (*m_Data.Recent)[Item.Index]->szName;
            case StartKindRecent:
                return m_Recent[Item.Index].pItem->szName;
            case StartKindApp:
                return m_Apps[Item.Index].pItem->szName;
            case StartKindResult:
                return m_Results[Item.Index]->szName;
            case StartKindLetter:
                return CStringW(&m_Groups[Item.Index].Letter, 1);
            case StartKindIndex:
                return CStringW(&m_Letters[Item.Index].Letter, 1);
            case StartKindAction:
                return (LPCWSTR)SM2Str(g_Actions[m_Actions[Item.Index]].Label);
            case StartKindUser:
                return m_Data.UserName;
            case StartKindPower:
                return (LPCWSTR)SM2Str(IDS_SP_POWER);
        }
        return Text;
    }

    CStringW FileAge(ULONGLONG Written)
    {
        FILETIME Now, Then = { (DWORD)Written, (DWORD)(Written >> 32) }, LocalNow, LocalThen;
        ULARGE_INTEGER First, Second;
        SYSTEMTIME st;
        WCHAR szDate[64];
        CStringW Text;
        UINT Count;

        GetSystemTimeAsFileTime(&Now);
        if (!Written || !FileTimeToLocalFileTime(&Now, &LocalNow) || !FileTimeToLocalFileTime(&Then, &LocalThen))
            return Text;
        First.LowPart = LocalNow.dwLowDateTime;
        First.HighPart = LocalNow.dwHighDateTime;
        Second.LowPart = LocalThen.dwLowDateTime;
        Second.HighPart = LocalThen.dwHighDateTime;
        switch (StartAge(First.QuadPart, Second.QuadPart, &Count))
        {
            case StartAgeNow:
                return (LPCWSTR)SM2Str(IDS_SP_NOW);
            case StartAgeMinutes:
                Text.Format(SM2Str(IDS_SP_MINUTES), Count);
                break;
            case StartAgeHours:
                Text.Format(SM2Str(IDS_SP_HOURS), Count);
                break;
            case StartAgeYesterday:
                return (LPCWSTR)SM2Str(IDS_SP_YESTERDAY);
            case StartAgeDate:
                if (FileTimeToSystemTime(&LocalThen, &st) &&
                    GetDateFormatW(LOCALE_USER_DEFAULT, DATE_SHORTDATE, &st, NULL, szDate, _countof(szDate)))
                {
                    Text = szDate;
                }
                break;
        }
        return Text;
    }

    CStringW Detail(const START_ITEM &Item)
    {
        if (Item.Kind == StartKindRecent)
            return m_Recent[Item.Index].bFile ? FileAge(m_Recent[Item.Index].pItem->Written)
                                              : CStringW((LPCWSTR)SM2Str(IDS_SP_USED));
        if (Item.Kind == StartKindResult)
            return ResultType(m_Results[Item.Index]);
        if (Item.Kind == StartKindLetter)
            return (LPCWSTR)SM2Str(IDS_SP_LETTERS);
        return CStringW();
    }

    CStringW ResultType(SM2ITEM *pItem)
    {
        for (SIZE_T i = 0; i < m_Apps.GetCount(); i++)
        {
            if (m_Apps[i].pItem == pItem)
                return (LPCWSTR)SM2Str(IDS_SP_APP);
        }
        return (LPCWSTR)SM2Str(IDS_SP_COMMAND);
    }

    /* Drawing. Origin is what the canvas shows at its top left corner */

    struct PAINT
    {
        ShellFrame::Canvas &Canvas;
        POINT Origin;

        RECT Local(const RECT &rc) const
        {
            RECT Moved = rc;

            OffsetRect(&Moved, -Origin.x, -Origin.y);
            return Moved;
        }
    };

    VOID Text(PAINT &Paint, PCWSTR pszText, const RECT &rc, ShellFrame::TextStyle Style, COLORREF Color, UINT Format)
    {
        Paint.Canvas.Text(pszText, Paint.Local(rc), Font(Style), Color, Format | DT_NOPREFIX | DT_END_ELLIPSIS);
    }

    VOID Line(PAINT &Paint, PCWSTR pszText, const RECT &rc, ShellFrame::TextStyle Style, COLORREF Color, UINT Format = DT_LEFT)
    {
        Text(Paint, pszText, rc, Style, Color, Format | DT_SINGLELINE | DT_VCENTER);
    }

    VOID Glyph(PAINT &Paint, PCWSTR pszName, LONG x, LONG y, LONG Size, COLORREF Color)
    {
        RECT rc = { x, y, x + Size, y + Size };

        Paint.Canvas.Icon(pszName, Paint.Local(rc), Color);
    }

    VOID Icon(PAINT &Paint, HICON hIcon, LONG x, LONG y, LONG Size)
    {
        if (!hIcon)
            return;
        Paint.Canvas.Graphics().Flush(Gdiplus::FlushIntentionSync);
        DrawIconEx(Paint.Canvas.Dc(), x - Paint.Origin.x, y - Paint.Origin.y, hIcon, Size, Size, 0, NULL, DI_NORMAL);
    }

    VOID DrawAvatar(PAINT &Paint, const RECT &rc)
    {
        RECT Local = Paint.Local(rc);
        Gdiplus::Graphics &Graphics = Paint.Canvas.Graphics();

        if (m_pPicture)
        {
            Gdiplus::TextureBrush Brush(m_pPicture, Gdiplus::WrapModeClamp);

            Brush.TranslateTransform((Gdiplus::REAL)Local.left, (Gdiplus::REAL)Local.top, Gdiplus::MatrixOrderPrepend);
            Brush.ScaleTransform((Gdiplus::REAL)(Local.right - Local.left) / m_pPicture->GetWidth(),
                                 (Gdiplus::REAL)(Local.bottom - Local.top) / m_pPicture->GetHeight(), Gdiplus::MatrixOrderPrepend);
            Graphics.FillEllipse(&Brush, (INT)Local.left, (INT)Local.top, (INT)(Local.right - Local.left),
                                 (INT)(Local.bottom - Local.top));
            return;
        }
        Paint.Canvas.FillEllipse(Local, m_Colors.Hover);
        Glyph(Paint, L"person_20_regular", rc.left + (rc.right - rc.left - Sc(20)) / 2, rc.top + (rc.bottom - rc.top - Sc(20)) / 2,
              Sc(20), m_Colors.HoverText);
    }

    VOID DrawItem(PAINT &Paint, INT i)
    {
        const START_ITEM &Item = m_Items[i];
        SM2ITEM *pApp = ItemOf(i);
        RECT rc = ItemRect(i), rcText = rc;
        BOOL bSelected = Item.Kind == StartKindResult && Item.Index == m_Result;
        BOOL bHot = i == m_iHot || bSelected, bHighContrast = m_Theme.IsHighContrast();
        COLORREF Ink = bHot && StartCanFocus(&Item) ? m_Colors.HoverText : Item.Disabled ? m_Colors.Disabled : m_Colors.Text;
        COLORREF Dim = bHot && bHighContrast ? m_Colors.HoverText : m_Colors.Secondary;
        LONG Middle = (rc.top + rc.bottom) / 2, IconSize = Sc(32);
        CStringW Name = Label(Item);

        if (bHot && StartCanFocus(&Item))
        {
            RECT rcFill = rc;

            InflateRect(&rcFill, -Sc(2), -Sc(1));
            Paint.Canvas.FillRound(Paint.Local(rcFill), (float)Sc(4), i == m_iPressed ? m_Colors.Pressed : m_Colors.Hover);
        }
        if (bSelected && !bHighContrast)
        {
            RECT rcMark = { rc.left + Sc(2), Middle - Sc(8), rc.left + Sc(5), Middle + Sc(8) };

            Paint.Canvas.FillRound(Paint.Local(rcMark), Sc(3) / 2.0f, m_Colors.Accent);
        }
        switch (Item.Kind)
        {
            case StartKindHeading:
                Line(Paint, Name, rc, ShellFrame::TextStyle::BodyStrong, m_Colors.Text);
                break;
            case StartKindToggle:
                rcText.right -= Sc(24);
                Line(Paint, Name, rcText, ShellFrame::TextStyle::Caption, Ink, DT_RIGHT);
                Glyph(Paint, Item.Index ? L"chevron_up_12_regular" : L"chevron_down_12_regular", rc.right - Sc(18), Middle - Sc(6), Sc(12),
                      Ink);
                break;
            case StartKindPin:
                Icon(Paint, ItemIcon(pApp, IconSize), (rc.left + rc.right - IconSize) / 2, rc.top + Sc(10), IconSize);
                rcText.top += Sc(47);
                rcText.bottom = rcText.top + Sc(33);
                InflateRect(&rcText, -Sc(5), 0);
                Text(Paint, Name, rcText, ShellFrame::TextStyle::Caption, Ink, DT_CENTER | DT_WORDBREAK | DT_EDITCONTROL);
                break;
            case StartKindRecent:
                Icon(Paint, ItemIcon(pApp, IconSize), rc.left + Sc(START_PANEL_INDENT - START_PANEL_SIDE), Middle - IconSize / 2,
                     IconSize);
                rcText.left += Sc(START_PANEL_INDENT - START_PANEL_SIDE) + IconSize + Sc(12);
                rcText.right -= Sc(12);
                rcText.top = Middle - Sc(18);
                rcText.bottom = Middle;
                Line(Paint, Name, rcText, ShellFrame::TextStyle::Caption, Ink);
                OffsetRect(&rcText, 0, Sc(17));
                Line(Paint, Detail(Item), rcText, ShellFrame::TextStyle::Caption, Dim);
                break;
            case StartKindLetter:
            case StartKindIndex:
                Line(Paint, Name, rc, ShellFrame::TextStyle::BodyStrong, Ink, DT_CENTER);
                break;
            case StartKindApp:
            case StartKindResult:
            {
                BOOL bBest = Item.Kind == StartKindResult && !Item.Index;

                Icon(Paint, ItemIcon(pApp, IconSize),
                     rc.left + (Item.Kind == StartKindApp ? Sc(START_PANEL_INDENT - START_PANEL_SIDE) : Sc(16)), Middle - IconSize / 2,
                     IconSize);
                rcText.left += (Item.Kind == StartKindApp ? Sc(START_PANEL_INDENT - START_PANEL_SIDE) : Sc(16)) + IconSize + Sc(12);
                rcText.right -= Sc(12);
                if (bBest)
                {
                    rcText.top = Middle - Sc(20);
                    rcText.bottom = Middle;
                }
                Line(Paint, Name, rcText, bBest ? ShellFrame::TextStyle::BodyStrong : ShellFrame::TextStyle::Body, Ink);
                if (bBest)
                {
                    OffsetRect(&rcText, 0, Sc(19));
                    Line(Paint, Detail(Item), rcText, ShellFrame::TextStyle::Caption, Dim);
                }
                break;
            }
            case StartKindAction:
                Glyph(Paint, g_Actions[m_Actions[Item.Index]].Glyph, rc.left + Sc(12), Middle - Sc(8), Sc(16), Ink);
                rcText.left += Sc(40);
                Line(Paint, Name, rcText, ShellFrame::TextStyle::Body, Ink);
                break;
            case StartKindUser:
            {
                RECT rcPicture = { rc.left + Sc(8), Middle - Sc(16), rc.left + Sc(40), Middle + Sc(16) };

                DrawAvatar(Paint, rcPicture);
                rcText.left = rcPicture.right + Sc(12);
                rcText.right -= Sc(8);
                Line(Paint, Name, rcText, ShellFrame::TextStyle::Caption, Ink);
                break;
            }
            case StartKindPower:
                Glyph(Paint, L"power_20_regular", (rc.left + rc.right - Sc(20)) / 2, Middle - Sc(10), Sc(20), Ink);
                break;
        }
        if (i == m_iFocus && m_bKeyboard && ::GetFocus() == m_hWnd)
        {
            InflateRect(&rc, -Sc(1), 0);
            Paint.Canvas.FrameRound(Paint.Local(rc), (float)Sc(5), m_Colors.Text, (float)Sc(2));
        }
    }

    VOID DrawDrop(PAINT &Paint)
    {
        INT i = FindItem(StartKindPin, m_DropIndex);
        BOOL bAfter = i == START_NO_ITEM;
        RECT rc;

        if (bAfter)
            i = FindItem(StartKindPin, m_DropIndex - 1);
        if (i == START_NO_ITEM)
            return;
        rc = ItemRect(i);
        rc.left = bAfter ? rc.right : rc.left;
        rc.left -= Sc(1);
        rc.right = rc.left + Sc(3);
        InflateRect(&rc, 0, -Sc(8));
        Paint.Canvas.FillRound(Paint.Local(rc), Sc(3) / 2.0f, m_Colors.Accent);
    }

    VOID DrawPane(PAINT &Paint)
    {
        SM2ITEM *pItem = m_Result < m_Results.GetCount() ? m_Results[m_Result] : NULL;
        LONG Side = Sc(START_PANEL_SIDE), Size, Step;
        START_PANE Pane;
        RECT rc, rcText;
        HICON hIcon;
        UINT Format;

        if (!pItem)
        {
            CStringW Message;

            Message.Format(SM2Str(IDS_SP_NORESULTS), (LPCWSTR)m_Query);
            SetRect(&rcText, Side, Sc(START_HEADER_HEIGHT), m_Metrics.Width - Side, Sc(START_HEADER_HEIGHT + 160));
            Line(Paint, Message, rcText, ShellFrame::TextStyle::Body, m_Colors.Secondary, DT_CENTER);
            return;
        }
        StartLayoutPane(&m_Metrics, &Pane);
        rc = Pane.Card;
        Paint.Canvas.FillRound(Paint.Local(rc), (float)Sc(8), m_Colors.Card);
        Paint.Canvas.FrameRound(Paint.Local(rc), (float)Sc(8), m_Colors.Divider);
        Size = Sc(Pane.Compact ? 32 : 64);
        hIcon = ItemIcon(pItem, Size);
        if (!hIcon)
            hIcon = ItemIcon(pItem, Sc(32));
        SetRect(&rcText, rc.left + Sc(16), rc.top + Sc(104), rc.right - Sc(16), rc.top + Sc(134));
        Step = Sc(28);
        Format = DT_CENTER;
        if (Pane.Compact)
        {
            Icon(Paint, hIcon, rc.left + Sc(16), rc.top + Sc(8), Size);
            SetRect(&rcText, rc.left + Sc(16) + Size + Sc(12), rc.top + Sc(6), rc.right - Sc(16), rc.top + Sc(24));
            Step = Sc(18);
            Format = DT_LEFT;
        }
        else
        {
            Icon(Paint, hIcon, (rc.left + rc.right - Size) / 2, rc.top + Sc(28), Size);
        }
        Line(Paint, pItem->szName, rcText, Pane.Compact ? ShellFrame::TextStyle::BodyStrong : ShellFrame::TextStyle::Subtitle, m_Colors.Text, Format);
        OffsetRect(&rcText, 0, Step);
        Line(Paint, ResultType(pItem), rcText, ShellFrame::TextStyle::Caption, m_Colors.Secondary, Format);
        rcText.top = Pane.Actions - Sc(Pane.Compact ? 3 : 8);
        SetRect(&rcText, rc.left + Sc(1), rcText.top, rc.right - Sc(1), rcText.top + max(1L, Sc(1)));
        Paint.Canvas.Fill(Paint.Local(rcText), m_Colors.Divider);
    }

    VOID DrawBack(PAINT &Paint, const RECT &rc)
    {
        Paint.Canvas.Fill(Paint.Local(rc), m_Colors.Back);
        if (m_PlasmaStyle)
        {
            RECT rcClient = { 0, 0, m_Metrics.Width, m_Metrics.Height }, rcLocal = Paint.Local(rc);
            HDC hdc = Paint.Canvas.Dc();
            INT Saved = SaveDC(hdc);

            Paint.Canvas.Graphics().Flush(Gdiplus::FlushIntentionSync);
            IntersectClipRect(hdc, rcLocal.left, rcLocal.top, rcLocal.right, rcLocal.bottom);
            rcClient = Paint.Local(rcClient);
            ShellDrawPlasmaDialog(m_PlasmaStyle, m_hWnd, hdc, &rcClient);
            RestoreDC(hdc, Saved);
        }
    }

    VOID DrawPanel(HDC hdc, const RECT &rcPaint)
    {
        ShellFrame::Canvas Canvas(hdc, rcPaint);
        PAINT Paint = { Canvas, { rcPaint.left, rcPaint.top } };
        RECT View = Viewport(), rc, rcShown, rcClient = { 0, 0, m_Metrics.Width, m_Metrics.Height };

        DrawBack(Paint, rcPaint);
        if (m_View == StartViewResults)
            DrawPane(Paint);
        for (INT Pass = 0; Pass < 2; Pass++)
        {
            if (Pass)
            {
                SetRect(&rc, 0, 0, m_Metrics.Width, View.top);
                if (IntersectRect(&rcShown, &rc, &rcPaint))
                {
                    DrawBack(Paint, rcShown);
                    rc = SearchRect();
                    Canvas.FillRound(Paint.Local(rc), (rc.bottom - rc.top) / 2.0f, m_Colors.Field);
                    Canvas.FrameRound(Paint.Local(rc), (rc.bottom - rc.top) / 2.0f, m_Colors.FieldBorder, (float)max(1L, Sc(1)));
                    Glyph(Paint, L"search_16_regular", rc.left + Sc(16), rc.top + Sc(8), Sc(16), m_Colors.Secondary);
                }
                SetRect(&rc, 0, View.bottom, m_Metrics.Width, m_Metrics.Height);
                if (m_View != StartViewResults && IntersectRect(&rcShown, &rc, &rcPaint))
                {
                    DrawBack(Paint, rcShown);
                    rc.bottom = rc.top + max(1L, Sc(1));
                    Canvas.Fill(Paint.Local(rc), m_Colors.Divider);
                }
            }
            for (SIZE_T i = 0; i < m_Items.GetCount(); i++)
            {
                rc = ItemRect((INT)i);
                if ((m_Items[i].Fixed != FALSE) == (Pass != 0) && IntersectRect(&rcShown, &rc, &rcPaint) &&
                    (Pass || IntersectRect(&rcShown, &rc, &View)))
                {
                    DrawItem(Paint, (INT)i);
                }
            }
            if (!Pass && m_bPinDrag && m_DropIndex != START_NO_ITEM)
                DrawDrop(Paint);
        }
        if (m_bScrollShown && ScrollRect(&rc) && IntersectRect(&rcShown, &rc, &rcPaint))
            Canvas.FillRound(Paint.Local(rc), (rc.right - rc.left) / 2.0f, m_Colors.Scroll);
        if (!m_PlasmaStyle)
            Canvas.FrameRound(Paint.Local(rcClient), (float)CornerRadius(), m_Colors.Border, (float)max(1L, Sc(1)));
    }

    LONG CornerRadius() const { return m_Theme.IsHighContrast() ? 0 : Sc(8); }

    LRESULT OnPaint(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(&ps);

        if (hdc && !IsRectEmpty(&ps.rcPaint))
            DrawPanel(hdc, ps.rcPaint);
        EndPaint(&ps);
        return 0;
    }

    LRESULT OnPrintClient(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        RECT rc = { 0, 0, m_Metrics.Width, m_Metrics.Height };

        if (!IsRectEmpty(&rc))
            DrawPanel((HDC)wParam, rc);
        return 0;
    }

    LRESULT OnEraseBkgnd(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        return 1;
    }

    /* Focus */

    INT ResultItem()
    {
        return m_View == StartViewResults ? FindItem(StartKindResult, m_Result) : START_NO_ITEM;
    }

    VOID FocusSearch()
    {
        InvalidateItem(m_iFocus);
        m_iFocus = START_NO_ITEM;
        ::SetFocus(m_hwndEdit);
    }

    VOID FocusItem(INT i)
    {
        if (i == START_NO_ITEM)
        {
            FocusSearch();
            return;
        }
        InvalidateItem(m_iFocus);
        m_iFocus = i;
        m_bKeyboard = TRUE;
        ScrollTo(StartReveal(&m_Items[i], m_Scroll, PageHeight(), m_ContentHeight, m_Items[i].Section == StartSectionPinned ? Sc(64) : Sc(8)));
        InvalidateItem(i);
        if (::GetFocus() != m_hWnd)
            ::SetFocus(m_hWnd);
        else
            NotifyWinEvent(EVENT_OBJECT_FOCUS, m_hWnd, OBJID_CLIENT, i + 1);
    }

    VOID SelectResult(UINT Index)
    {
        INT i;

        if (Index >= m_Results.GetCount())
            return;
        m_Result = Index;
        BuildActions();
        Layout();
        i = ResultItem();
        ScrollTo(StartReveal(&m_Items[i], m_Scroll, PageHeight(), m_ContentHeight, Sc(40)));
        NotifyWinEvent(EVENT_OBJECT_SELECTION, m_hWnd, OBJID_CLIENT, i + 1);
    }

    VOID ShowHome(LONG Scroll)
    {
        m_View = StartViewHome;
        m_Scroll = Scroll;
        m_iFocus = START_NO_ITEM;
        Layout();
    }

    VOID UpdateSearch()
    {
        INT Length = ::GetWindowTextLengthW(m_hwndEdit);

        ::GetWindowTextW(m_hwndEdit, m_Query.GetBuffer(Length + 1), Length + 1);
        m_Query.ReleaseBuffer();
        m_iFocus = START_NO_ITEM;
        if (m_Query.IsEmpty())
        {
            if (m_View == StartViewResults)
                ShowHome(m_HomeScroll);
            return;
        }
        if (m_View == StartViewHome)
            m_HomeScroll = m_Scroll;
        m_View = StartViewResults;
        m_Scroll = 0;
        Search();
        BuildActions();
        Layout();
        if (m_Results.GetCount())
            NotifyWinEvent(EVENT_OBJECT_SELECTION, m_hWnd, OBJID_CLIENT, ResultItem() + 1);
    }

    static BOOL MoveOfKey(UINT vk, START_MOVE *pMove)
    {
        static const struct { UINT Key; START_MOVE Move; } Moves[] =
        {
            { VK_LEFT, StartMoveLeft }, { VK_RIGHT, StartMoveRight }, { VK_UP, StartMoveUp }, { VK_DOWN, StartMoveDown },
            { VK_HOME, StartMoveFirst }, { VK_END, StartMoveLast }, { VK_PRIOR, StartMovePageUp }, { VK_NEXT, StartMovePageDown },
        };

        for (UINT i = 0; i < _countof(Moves); i++)
        {
            if (Moves[i].Key == vk)
            {
                *pMove = Moves[i].Move;
                return TRUE;
            }
        }
        return FALSE;
    }

    /* TRUE when the search field must not see the key */
    BOOL OnSearchKey(UINT vk)
    {
        INT Current = ResultItem(), Next;
        START_MOVE Move;
        DWORD End = 0;

        switch (vk)
        {
            case VK_ESCAPE:
                if (::GetWindowTextLengthW(m_hwndEdit))
                    ::SetWindowTextW(m_hwndEdit, L"");
                else
                    Dismiss();
                return TRUE;
            case VK_RETURN:
                if (Current != START_NO_ITEM)
                    Invoke(Current);
                return TRUE;
            case VK_TAB:
                FocusItem(StartTab(m_Items.GetData(), (UINT)m_Items.GetCount(), Current, GetKeyState(VK_SHIFT) < 0));
                return TRUE;
            case VK_APPS:
                if (Current != START_NO_ITEM)
                    ShowItemMenu(Current, NULL);
                return Current != START_NO_ITEM;
            case VK_RIGHT:
                ::SendMessageW(m_hwndEdit, EM_GETSEL, 0, (LPARAM)&End);
                if (Current == START_NO_ITEM || GetKeyState(VK_SHIFT) < 0 || (INT)End < ::GetWindowTextLengthW(m_hwndEdit))
                    return FALSE;
                break;
            case VK_UP:
            case VK_DOWN:
            case VK_PRIOR:
            case VK_NEXT:
                break;
            default:
                return FALSE;
        }
        if (!MoveOfKey(vk, &Move))
            return FALSE;
        Next = StartMove(m_Items.GetData(), (UINT)m_Items.GetCount(), Current, Move, PageHeight());
        if (Next == START_NO_ITEM)
            return TRUE;
        if (m_Items[Next].Kind == StartKindResult)
            SelectResult(m_Items[Next].Index);
        else
            FocusItem(Next);
        return TRUE;
    }

    BOOL OnItemKey(UINT vk)
    {
        START_MOVE Move;
        INT Next;

        switch (vk)
        {
            case VK_ESCAPE:
                if (m_View == StartViewLetters)
                {
                    ShowHome(m_HomeScroll);
                    FocusItem(StartEdgeItem(m_Items.GetData(), (UINT)m_Items.GetCount(), StartSectionAll, FALSE));
                }
                else if (m_View == StartViewResults)
                {
                    FocusSearch();
                }
                else
                {
                    Dismiss();
                }
                return TRUE;
            case VK_RETURN:
            case VK_SPACE:
                if (m_iFocus != START_NO_ITEM)
                    Invoke(m_iFocus);
                return TRUE;
            case VK_TAB:
                Next = StartTab(m_Items.GetData(), (UINT)m_Items.GetCount(), m_iFocus, GetKeyState(VK_SHIFT) < 0);
                FocusItem(Next != START_NO_ITEM && m_Items[Next].Kind == StartKindResult ? START_NO_ITEM : Next);
                return TRUE;
            case VK_APPS:
                ShowItemMenu(m_iFocus, NULL);
                return TRUE;
            case VK_F10:
                if (GetKeyState(VK_SHIFT) >= 0)
                    return FALSE;
                ShowItemMenu(m_iFocus, NULL);
                return TRUE;
        }
        if (!MoveOfKey(vk, &Move))
            return FALSE;
        if (m_iFocus != START_NO_ITEM && m_Items[m_iFocus].Section == StartSectionActions && Move == StartMoveLeft)
            FocusSearch();
        else
            FocusItem(StartMove(m_Items.GetData(), (UINT)m_Items.GetCount(), m_iFocus, Move, PageHeight()));
        return TRUE;
    }

    BOOL MoveFocusedPin(UINT vk)
    {
        PWSTR pszPins;
        CStringW Path;

        if ((vk != VK_LEFT && vk != VK_RIGHT) || GetKeyState(VK_SHIFT) >= 0 || m_iFocus == START_NO_ITEM ||
            m_Items[m_iFocus].Kind != StartKindPin)
        {
            return FALSE;
        }
        Path = ItemOf(m_iFocus)->szPath;
        pszPins = MenuPins();
        StartMenu_ChangePin(pszPins, Path, vk == VK_LEFT ? SM2_CONTEXT_MOVE_LEFT : SM2_CONTEXT_MOVE_RIGHT);
        RefreshPins(Path);
        return TRUE;
    }

    VOID RefreshPins(PCWSTR pszFocus)
    {
        Reload();
        Layout();
        for (UINT i = 0; pszFocus && i < m_cPinned; i++)
        {
            INT Item = FindItem(StartKindPin, i);

            if (Item != START_NO_ITEM && !(*m_Data.Recent)[i]->szPath.CompareNoCase(pszFocus))
            {
                FocusItem(Item);
                return;
            }
        }
        FocusSearch();
    }

    /* Commands */

    VOID RunItem(SM2ITEM *pItem, START_ACTION Action)
    {
        CStringW Path = pItem->szPath, Link;

        switch (Action)
        {
            case StartActionOpen:
            case StartActionRunAs:
            case StartActionLocation:
                Hide();
                StartMenu2_Launch(pItem, Action == StartActionOpen    ? StartLaunchOpen
                                         : Action == StartActionRunAs ? StartLaunchRunAs
                                                                      : StartLaunchLocation);
                break;
            case StartActionPin:
            case StartActionUnpin:
                StartMenu_ChangePin(MenuPins(), Path, Action == StartActionPin ? SM2_CONTEXT_PIN : SM2_CONTEXT_UNPIN);
                MenuRefresh();
                FocusItem(FindItem(StartKindAction, Action == StartActionPin ? ActionIndex(StartActionUnpin) : ActionIndex(StartActionPin)));
                break;
            case StartActionUninstall:
                if (StartMenu2_UninstallLink(pItem, Link))
                {
                    Hide();
                    StartMenu2_Execute(NULL, Link);
                }
                break;
        }
    }

    UINT ActionIndex(START_ACTION Action)
    {
        for (SIZE_T i = 0; i < m_Actions.GetCount(); i++)
        {
            if (m_Actions[i] == Action)
                return (UINT)i;
        }
        return MAXDWORD;
    }

    VOID Invoke(INT i)
    {
        START_ITEM Item;
        LONG Top;

        if (i < 0 || (SIZE_T)i >= m_Items.GetCount() || !StartCanFocus(&m_Items[i]))
            return;
        Item = m_Items[i];
        switch (Item.Kind)
        {
            case StartKindPin:
            case StartKindRecent:
            case StartKindApp:
            case StartKindResult:
                RunItem(ItemOf(i), StartActionOpen);
                break;
            case StartKindAction:
                RunItem(m_Results[m_Result], m_Actions[Item.Index]);
                break;
            case StartKindToggle:
                m_bExpanded = !m_bExpanded;
                Layout();
                FocusItem(FindItem(StartKindToggle, m_bExpanded != FALSE));
                break;
            case StartKindLetter:
                m_HomeScroll = m_Scroll;
                m_View = StartViewLetters;
                m_Scroll = 0;
                Layout();
                FocusItem(StartTab(m_Items.GetData(), (UINT)m_Items.GetCount(), START_NO_ITEM, FALSE));
                break;
            case StartKindIndex:
                ShowHome(0);
                for (UINT n = 0; n < m_Groups.GetCount(); n++)
                {
                    if (m_Groups[n].Letter != m_Letters[Item.Index].Letter)
                        continue;
                    i = FindItem(StartKindLetter, n);
                    Top = m_Items[i].Rect.top;
                    ScrollTo(Top);
                    FocusItem(i);
                }
                break;
            case StartKindUser:
            case StartKindPower:
                ShowCommandMenu(i);
                break;
            default:
                break;
        }
    }

    static VOID AddCommand(HMENU hMenu, UINT uCommand, UINT Label, PCWSTR pszGlyph)
    {
        AppendMenuW(hMenu, MF_STRING, uCommand, SM2Str(Label));
        ShellFrame::SetMenuGlyph(hMenu, uCommand, FALSE, pszGlyph);
    }

    VOID ShowCommandMenu(INT i)
    {
        enum { CommandAccount = 0x100 };
        HMENU hMenu = CreatePopupMenu();
        BOOL bPower = m_Items[i].Kind == StartKindPower;
        TPMPARAMS Params = { sizeof(Params) };
        UINT uCommand;

        if (!hMenu)
            return;
        if (bPower)
        {
            AddCommand(hMenu, SM2F_LOCK, IDS_SM2_LOCK, L"lock_closed_16_regular");
            if (StartMenu2_IsPowerCommandAllowed(SM2F_SLEEP))
                AddCommand(hMenu, SM2F_SLEEP, IDS_SM2_SLEEP, L"weather_moon_16_regular");
            if (StartMenu2_IsPowerCommandAllowed(SM2F_HIBERNATE))
                AddCommand(hMenu, SM2F_HIBERNATE, IDS_SM2_HIBERNATE, L"sleep_20_regular");
            AddCommand(hMenu, SM2F_SHUTDOWN, IDS_SM2_SHUTDOWN, L"power_20_regular");
            AddCommand(hMenu, SM2F_RESTART, IDS_SM2_RESTART, L"arrow_counterclockwise_16_regular");
        }
        else
        {
            AddCommand(hMenu, CommandAccount, IDS_SP_ACCOUNT, L"person_16_regular");
            AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
            AddCommand(hMenu, SM2F_LOCK, IDS_SM2_LOCK, L"lock_closed_16_regular");
            AddCommand(hMenu, SM2F_LOGOFF, IDS_SP_SIGNOUT, L"sign_out_20_regular");
        }
        Params.rcExclude = ItemRect(i);
        ::MapWindowPoints(m_hWnd, NULL, (LPPOINT)&Params.rcExclude, 2);
        m_bMenu = TRUE;
        SetForegroundWindow(m_hWnd);
        uCommand = TrackPopupMenuEx(hMenu,
                                    TPM_RETURNCMD | TPM_NONOTIFY | TPM_VERTICAL | TPM_BOTTOMALIGN | (bPower ? TPM_RIGHTALIGN : TPM_LEFTALIGN),
                                    bPower ? Params.rcExclude.right : Params.rcExclude.left, Params.rcExclude.top - Sc(4), m_hWnd,
                                    &Params);
        PostMessageW(WM_NULL, 0, 0);
        m_bMenu = FALSE;
        DestroyMenu(hMenu);
        if (!uCommand)
            return;
        Hide();
        FinishHide();
        if (uCommand == CommandAccount)
            StartMenu2_Execute(NULL, L"ms-settings:yourinfo");
        else
            StartMenu2_DoPowerCommand(m_hwndTray, (INT)uCommand);
    }

    VOID ShowItemMenu(INT i, const POINT *pptScreen)
    {
        SM2ITEM *pItem = ItemOf(i);
        POINT pt;
        RECT rc;

        if (!pItem)
            return;
        if (pptScreen)
        {
            pt = *pptScreen;
        }
        else
        {
            rc = ItemRect(i);
            pt.x = rc.left + Sc(24);
            pt.y = min(rc.bottom, Viewport().bottom);
            ClientToScreen(&pt);
        }
        m_ItemMenu.Show(this, pItem,
                        m_Items[i].Kind != StartKindRecent     ? StartMenuApp
                        : m_Recent[m_Items[i].Index].bFile ? StartMenuFile
                                                           : StartMenuUsedApp,
                        pt);
    }

    HWND MenuWindow() override
    {
        return m_hWnd;
    }

    VOID MenuHide() override
    {
        Hide();
    }

    VOID MenuFocus() override
    {
        if (m_iFocus == START_NO_ITEM)
            FocusSearch();
        else
            ::SetFocus(m_hWnd);
    }

    VOID MenuRefresh() override
    {
        LONG Scroll = m_Scroll;
        UINT Result = m_Result;

        Reload();
        if (m_View == StartViewResults)
        {
            Search();
            m_Result = Result < m_Results.GetCount() ? Result : 0;
            BuildActions();
        }
        m_Scroll = Scroll;
        Layout();
    }

    /* The items changed without the user doing anything */
    VOID Refresh()
    {
        if (m_bMenu || m_ItemMenu.IsOpen())
            return;
        MenuRefresh();
        if (::GetFocus() == m_hWnd)
            FocusSearch();
        NotifyWinEvent(EVENT_OBJECT_REORDER, m_hWnd, OBJID_CLIENT, 0);
    }

    VOID MenuRemove(SM2ITEM *pItem) override
    {
        BOOL bFile = FALSE;

        for (SIZE_T i = 0; i < m_Recent.GetCount(); i++)
            bFile |= m_Recent[i].pItem == pItem && m_Recent[i].bFile;
        if (bFile)
        {
            StartMenu2_DeleteRecent(pItem);
            StartUsageForgetDocuments();
        }
        else
            StartMenu2_ForgetUsage(pItem);
        MenuRefresh();
    }

    /* Accessibility */

    HWND ViewWindow() override { return m_hWnd; }
    HWND ViewSearch() override { return m_hwndEdit; }
    UINT ViewCount() override { return IsShown() ? (UINT)m_Items.GetCount() : 0; }
    const START_ITEM *ViewItem(UINT Index) override { return &m_Items[Index]; }
    CStringW ViewName(UINT Index) override { return Label(m_Items[Index]); }
    CStringW ViewDetail(UINT Index) override { return Detail(m_Items[Index]); }
    INT ViewFocus() override { return ::GetFocus() == m_hWnd ? m_iFocus : START_NO_ITEM; }
    INT ViewSelection() override { return ResultItem(); }
    VOID ViewInvoke(UINT Index) override { PostMessageW(SPM_INVOKE, Index, m_Generation); }

    BOOL ViewRect(UINT Index, RECT *Screen) override
    {
        RECT View = Viewport(), Shown;
        BOOL bVisible;

        *Screen = ItemRect(Index);
        bVisible = m_Items[Index].Fixed || IntersectRect(&Shown, Screen, &View);
        ::MapWindowPoints(m_hWnd, NULL, (LPPOINT)Screen, 2);
        return bVisible;
    }

    INT ViewHit(POINT Screen) override
    {
        ScreenToClient(&Screen);
        return HitTest(Screen);
    }

    LRESULT OnGetObject(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        if ((LONG)lParam != OBJID_CLIENT)
        {
            bHandled = FALSE;
            return 0;
        }
        return StartPanel_Accessible(m_hWnd, wParam);
    }

    LRESULT OnInvoke(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        if (IsShown() && (UINT)lParam == m_Generation)
            Invoke((INT)wParam);
        return 0;
    }

    LRESULT OnIcons(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        if (m_Icons.Collect() && IsShown())
        {
            NamePins();
            InvalidateRect(NULL, FALSE);
        }
        return 0;
    }

    /* Mouse */

    INT HitTest(POINT pt)
    {
        RECT View = Viewport();

        return StartHitTest(m_Items.GetData(), (UINT)m_Items.GetCount(), &View, m_Scroll, pt);
    }

    BOOL OnScrollBar(POINT pt)
    {
        RECT rc, View = Viewport();

        return ScrollRect(&rc) && pt.x >= View.right - Sc(14) && pt.y >= View.top && pt.y < View.bottom;
    }

    VOID SetHot(INT i, BOOL bScroll)
    {
        if (i != m_iHot)
        {
            InvalidateItem(m_iHot);
            m_iHot = i;
            InvalidateItem(m_iHot);
        }
        if (bScroll != m_bScrollHot)
        {
            m_bScrollHot = bScroll;
            InvalidateScroll();
        }
    }

    LRESULT OnMouseMove(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        RECT View = Viewport(), Thumb;

        if (!m_bTracking)
        {
            TRACKMOUSEEVENT Track = { sizeof(Track), TME_LEAVE, m_hWnd, 0 };

            m_bTracking = TrackMouseEvent(&Track);
        }
        if (m_bScrollDrag)
        {
            LONG Travel = ScrollRect(&Thumb) ? View.bottom - View.top - Sc(16) - (Thumb.bottom - Thumb.top) : 0;

            if (Travel > 0)
                ScrollTo(MulDiv(pt.y - m_ScrollGrab - View.top - Sc(8), m_ContentHeight - PageHeight(), Travel));
            return 0;
        }
        if (m_iPressed != START_NO_ITEM && m_Items[m_iPressed].Kind == StartKindPin && (wParam & MK_LBUTTON) && !m_bPinDrag &&
            (abs(pt.x - m_ptPress.x) > GetSystemMetrics(SM_CXDRAG) || abs(pt.y - m_ptPress.y) > GetSystemMetrics(SM_CYDRAG)))
        {
            m_bPinDrag = TRUE;
        }
        if (m_bPinDrag)
        {
            INT Drop = PtInRect(&View, pt) ? StartDropIndex(m_Items.GetData(), (UINT)m_Items.GetCount(), pt.x,
                                                            pt.y - View.top + m_Scroll)
                                           : START_NO_ITEM;

            if (Drop != m_DropIndex)
            {
                m_DropIndex = Drop;
                InvalidateRect(&View, FALSE);
            }
            return 0;
        }
        if ((pt.x != m_ptMouse.x || pt.y != m_ptMouse.y) && PtInRect(&View, pt))
            ShowScroll();
        m_ptMouse = pt;
        SetHot(HitTest(pt), OnScrollBar(pt));
        return 0;
    }

    LRESULT OnMouseLeave(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        m_bTracking = FALSE;
        SetHot(START_NO_ITEM, FALSE);
        return 0;
    }

    LRESULT OnLButtonDown(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        RECT rcSearch = SearchRect(), Thumb;

        m_bKeyboard = FALSE;
        InvalidateItem(m_iFocus);
        if (PtInRect(&rcSearch, pt))
        {
            FocusSearch();
            return 0;
        }
        if (OnScrollBar(pt) && ScrollRect(&Thumb))
        {
            if (pt.y < Thumb.top || pt.y >= Thumb.bottom)
            {
                ScrollTo(m_Scroll + (pt.y < Thumb.top ? -PageHeight() : PageHeight()));
                return 0;
            }
            m_bScrollDrag = TRUE;
            m_ScrollGrab = pt.y - Thumb.top;
            SetCapture();
            return 0;
        }
        m_iPressed = HitTest(pt);
        m_ptPress = pt;
        if (m_iPressed != START_NO_ITEM)
        {
            SetHot(m_iPressed, FALSE);
            InvalidateItem(m_iPressed);
            SetCapture();
        }
        return 0;
    }

    VOID EndMouse()
    {
        RECT View = Viewport();

        InvalidateItem(m_iPressed);
        if (m_bPinDrag || m_bScrollDrag)
            InvalidateRect(&View, FALSE);
        m_iPressed = START_NO_ITEM;
        m_bPinDrag = m_bScrollDrag = FALSE;
        m_DropIndex = START_NO_ITEM;
        if (m_hWnd && GetCapture() == m_hWnd)
            ReleaseCapture();
    }

    VOID DropPin(INT From, INT To)
    {
        SM2ITEM *pItem = ItemOf(From), *pBefore;
        PWSTR pszPins;
        CStringW Path;

        if (!pItem || m_Items[From].Kind != StartKindPin || To < 0 || (SIZE_T)To > m_cPinned)
            return;
        pBefore = (SIZE_T)To < m_cPinned ? (*m_Data.Recent)[To] : NULL;
        Path = pItem->szPath;
        pszPins = MenuPins();
        if (pszPins && StartPinsPlace(pszPins, Path, pBefore ? (PCWSTR)pBefore->szPath : NULL))
            StartPinsWrite(pszPins);
        LocalFree(pszPins);
        MenuRefresh();
    }

    LRESULT OnLButtonUp(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        INT Pressed = m_iPressed, Drop = m_DropIndex;
        BOOL bDrag = m_bPinDrag;

        EndMouse();
        if (bDrag)
        {
            if (Drop != START_NO_ITEM)
                DropPin(Pressed, Drop);
        }
        else if (Pressed != START_NO_ITEM && Pressed == HitTest(pt))
        {
            if (m_Items[Pressed].Kind == StartKindResult && m_Items[Pressed].Index != m_Result)
                m_Result = m_Items[Pressed].Index;
            Invoke(Pressed);
            m_bKeyboard = FALSE;
        }
        return 0;
    }

    LRESULT OnCaptureChanged(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        if ((HWND)lParam != m_hWnd && (m_iPressed != START_NO_ITEM || m_bScrollDrag))
            EndMouse();
        return 0;
    }

    LRESULT OnMouseWheel(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        UINT Lines = 3;
        INT Delta = GET_WHEEL_DELTA_WPARAM(wParam), Step;

        SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &Lines, 0);
        Step = Lines == WHEEL_PAGESCROLL ? PageHeight() : (INT)Lines * Sc(START_ROW_HEIGHT) / 2;
        ScrollTo(m_Scroll - MulDiv(Delta, Step, WHEEL_DELTA));
        return 0;
    }

    LRESULT OnContextMenu(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        POINT ptScreen = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) }, pt = ptScreen;

        if ((HWND)wParam != m_hWnd)
        {
            bHandled = FALSE;
            return 0;
        }
        if (lParam == -1)
        {
            ShowItemMenu(m_iFocus, NULL);
            return 0;
        }
        ScreenToClient(&pt);
        ShowItemMenu(HitTest(pt), &ptScreen);
        return 0;
    }

    LRESULT OnMenuMessage(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        LRESULT lResult;

        bHandled = m_ItemMenu.HandleMessage(uMsg, wParam, lParam, &lResult);
        return lResult;
    }

    /* Keyboard */

    LRESULT OnKeyDown(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        bHandled = OnItemKey((UINT)wParam);
        return 0;
    }

    LRESULT OnSysKeyDown(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        bHandled = MoveFocusedPin((UINT)wParam) || (wParam == VK_F10 && OnItemKey(VK_F10));
        return 0;
    }

    LRESULT OnChar(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        if (wParam > L' ')
        {
            FocusSearch();
            ::SendMessageW(m_hwndEdit, WM_CHAR, wParam, lParam);
        }
        return 0;
    }

    static LRESULT CALLBACK SearchProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam, UINT_PTR uId, DWORD_PTR dwRef)
    {
        CStartPanelWnd *pThis = (CStartPanelWnd *)dwRef;

        switch (uMsg)
        {
            case WM_GETDLGCODE:
                return DefSubclassProc(hWnd, uMsg, wParam, lParam) | DLGC_WANTALLKEYS;
            case WM_KEYDOWN:
                if (pThis->OnSearchKey((UINT)wParam))
                    return 0;
                break;
            case WM_SYSKEYDOWN:
                if (wParam == VK_F10 && GetKeyState(VK_SHIFT) < 0 && pThis->OnSearchKey(VK_APPS))
                    return 0;
                break;
            case WM_CHAR:
                if (wParam == L'\r' || wParam == L'\t' || wParam == 27)
                    return 0;
                break;
            case WM_MOUSEWHEEL:
                return ::SendMessageW(pThis->m_hWnd, uMsg, wParam, lParam);
            case WM_PAINT:
                pThis->DrawSearch(hWnd);
                return 0;
        }
        return DefSubclassProc(hWnd, uMsg, wParam, lParam);
    }

    VOID DrawSearch(HWND hWnd)
    {
        PAINTSTRUCT ps;
        HDC hdc = ::BeginPaint(hWnd, &ps), hdcBuffer = NULL;
        HPAINTBUFFER hBuffer = hdc ? BeginBufferedPaint(hdc, &ps.rcPaint, BPBF_TOPDOWNDIB, NULL, &hdcBuffer) : NULL;
        HDC hdcDraw = hBuffer ? hdcBuffer : hdc;

        if (hdcDraw)
        {
            DefSubclassProc(hWnd, WM_PRINTCLIENT, (WPARAM)hdcDraw, PRF_CLIENT | PRF_ERASEBKGND);
            if (!::GetWindowTextLengthW(hWnd))
            {
                HGDIOBJ hOld = SelectObject(hdcDraw, m_hEditFont);
                RECT rc;

                ::GetClientRect(hWnd, &rc);
                SetBkMode(hdcDraw, TRANSPARENT);
                SetTextColor(hdcDraw, m_Colors.Secondary);
                DrawTextW(hdcDraw, SM2Str(IDS_SP_SEARCH), -1, &rc, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
                SelectObject(hdcDraw, hOld);
            }
        }
        if (hBuffer)
        {
            BufferedPaintSetAlpha(hBuffer, NULL, 255);
            EndBufferedPaint(hBuffer, TRUE);
        }
        ::EndPaint(hWnd, &ps);
    }

    LRESULT OnCommand(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        if (LOWORD(wParam) == SP_IDC_SEARCH && HIWORD(wParam) == EN_CHANGE && IsShown())
            UpdateSearch();
        return 0;
    }

    LRESULT OnCtlColorEdit(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        SetTextColor((HDC)wParam, m_Colors.Text);
        SetBkColor((HDC)wParam, m_Colors.Field);
        return (LRESULT)m_hbrField;
    }

    LRESULT OnSetFocus(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        if (m_iFocus == START_NO_ITEM)
        {
            ::SetFocus(m_hwndEdit);
            return 0;
        }
        InvalidateItem(m_iFocus);
        NotifyWinEvent(EVENT_OBJECT_FOCUS, m_hWnd, OBJID_CLIENT, m_iFocus + 1);
        return 0;
    }

    LRESULT OnKillFocus(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        InvalidateItem(m_iFocus);
        return 0;
    }

    /* Window */

    LRESULT OnCreate(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        m_bFrameStarted = ShellFrame::Startup();
        m_hwndLabel = CreateWindowExW(0, L"STATIC", SM2Str(IDS_SP_SEARCH), WS_CHILD, 0, 0, 0, 0, m_hWnd, NULL, hExplorerInstance, NULL);
        m_hwndEdit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | ES_LEFT, 0, 0, 10, 10, m_hWnd,
                                     (HMENU)(INT_PTR)SP_IDC_SEARCH, hExplorerInstance, NULL);
        if (!m_hwndEdit)
            return -1;
        SetWindowSubclass(m_hwndEdit, SearchProc, 1, (DWORD_PTR)this);
        m_Icons.Attach(m_hWnd, SPM_ICONS);
        return 0;
    }

    LRESULT OnDestroy(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        KillTimer(SP_TIMER_CLOSE);
        m_Icons.Attach(NULL, 0);
        if (m_hwndEdit)
            RemoveWindowSubclass(m_hwndEdit, SearchProc, 1);
        m_hwndEdit = NULL;
        DropData();
        delete m_pPicture;
        m_pPicture = NULL;
        if (m_hMaterial)
            CloseThemeData(m_hMaterial);
        m_hMaterial = NULL;
        ShellClosePlasmaStyle(&m_PlasmaStyle);
        if (m_hbrField)
            DeleteObject(m_hbrField);
        if (m_hEditFont)
            DeleteObject(m_hEditFont);
        m_hbrField = NULL;
        m_hEditFont = NULL;
        if (m_bFrameStarted)
            ShellFrame::Shutdown();
        m_bFrameStarted = FALSE;
        return 0;
    }

    LRESULT OnNcNothing(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        return 0;
    }

    LRESULT OnNcActivate(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        return TRUE;
    }

    LRESULT OnThemeChanged(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        if (IsShown())
            RefreshColors();
        return 0;
    }

    LRESULT OnDisplayChange(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        Hide();
        return 0;
    }

    LRESULT OnActivate(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        if (LOWORD(wParam) == WA_INACTIVE && !m_ItemMenu.IsOpen() && !m_bMenu && IsShown())
        {
            m_LastDismiss = GetTickCount64();
            Hide();
        }
        return 0;
    }

    LRESULT OnClose(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        Dismiss();
        return 0;
    }

    LRESULT OnSettingsPoint(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        RECT View = Viewport(), rc, rcShown;

        for (SIZE_T i = 0; m_Data.Settings && i < m_Items.GetCount(); i++)
        {
            if (ItemOf((INT)i) != m_Data.Settings)
                continue;
            rc = ItemRect((INT)i);
            if (IntersectRect(&rcShown, &rc, &View))
                return MAKELRESULT((rcShown.left + rcShown.right) / 2, (rcShown.top + rcShown.bottom) / 2);
        }
        return 0;
    }

    VOID PlaceSearch()
    {
        RECT rc = SearchRect();
        LONG Height = Sc(20);

        if (m_uFontDpi != m_Theme.Dpi() || !m_hEditFont)
        {
            LOGFONTW lf;
            HFONT hOld = m_hEditFont;

            GetObjectW(Font(ShellFrame::TextStyle::Body), sizeof(lf), &lf);
            m_hEditFont = CreateFontIndirectW(&lf);
            m_uFontDpi = m_Theme.Dpi();
            ::SendMessageW(m_hwndEdit, WM_SETFONT, (WPARAM)m_hEditFont, FALSE);
            if (hOld)
                DeleteObject(hOld);
        }
        ::SetWindowPos(m_hwndEdit, NULL, rc.left + Sc(44), rc.top + (rc.bottom - rc.top - Height) / 2,
                       rc.right - rc.left - Sc(60), Height, SWP_NOZORDER | SWP_NOACTIVATE);
    }

    HRESULT Popup(ITrayWindow *Tray, HWND hwndTray, HWND hwndTaskbar, const RECT *prcButton, UINT uPosition, BOOL bFromClick)
    {
        MONITORINFO Monitor = { sizeof(Monitor) };
        POINT ptButton = { prcButton->left, prcButton->top };
        START_ALIGNMENT Align = GetAdvancedBool(L"TaskbarAl", TRUE) ? StartAlignCenter : StartAlignLeft;
        RECT rcTaskbar = *prcButton, rcPanel;
        LNT_PANEL_LAYOUT Dock;

        if (IsShown() || (bFromClick && GetTickCount64() - m_LastDismiss < 300))
            return S_FALSE;
        FinishHide();
        m_hwndBefore = GetForegroundWindow();
        m_Tray = Tray;
        m_hwndTray = hwndTray;
        if (!Reload())
            return E_FAIL;
        RefreshColors();
        LoadPicture();

        GetMonitorInfoW(MonitorFromPoint(ptButton, MONITOR_DEFAULTTONEAREST), &Monitor);
        ::GetWindowRect(hwndTaskbar, &rcTaskbar);
        if (ShellActiveDock(&Dock))
            Align = Dock.Alignment == LntPanelAlignCenter  ? StartAlignCenter
                    : Dock.Alignment == LntPanelAlignRight ? StartAlignRight
                                                           : StartAlignLeft;
        StartMeasure(&Monitor.rcWork, m_Theme.Dpi(), ShellThemeOption(LntOptionStartColumns, START_PIN_COLUMNS), &m_Metrics);
        StartPlace(&m_Metrics, &Monitor.rcMonitor, &Monitor.rcWork, &rcTaskbar, prcButton, uPosition, Align, &rcPanel);
        m_ptPlace.x = rcPanel.left;
        m_ptPlace.y = rcPanel.top;

        m_View = StartViewHome;
        m_bExpanded = m_bKeyboard = FALSE;
        GetCursorPos(&m_ptMouse);
        m_ptMouse.x -= m_ptPlace.x;
        m_ptMouse.y -= m_ptPlace.y;
        m_Scroll = m_HomeScroll = 0;
        m_Query.Empty();
        PlaceSearch();
        Layout();
        SetPropW(m_hWnd, DWM_PROP_CORNER_RADIUS, (HANDLE)(ULONG_PTR)CornerRadius());
        ShellPlasmaShadow(m_hWnd, m_PlasmaStyle, m_Metrics.Width, m_Metrics.Height, m_Metrics.Dpi, LNT_FRAME_BORDER_ALL);
        SetWindowPos(HWND_TOPMOST, m_ptPlace.x, m_ptPlace.y, m_Metrics.Width, m_Metrics.Height, SWP_NOACTIVATE);
        if (ShellPlasmaAnimations())
            StartMenu2_OpenTransition(m_hWnd, m_ptPlace.x, m_ptPlace.y + (uPosition == ABE_TOP ? -1 : 1) * Sc(MotionPanelOpenDistance), m_Metrics.Width,
                                      m_Metrics.Height, MotionPanelOpenLength);
        SetLayeredWindowAttributes(m_hWnd, 0, 0, LWA_ALPHA);
        SetWindowPos(HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        ::SetForegroundWindow(m_hWnd);
        ::SetFocus(m_hwndEdit);
        RedrawWindow(NULL, NULL, RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
        SetLayeredWindowAttributes(m_hWnd, 0, 255, LWA_ALPHA);
        return S_OK;
    }

    /* Closes without starting anything, so the keyboard goes back to the window that had it */
    VOID Dismiss()
    {
        if (IsShown() && GetForegroundWindow() == m_hWnd && m_hwndBefore != m_hWnd && ::IsWindowVisible(m_hwndBefore))
            ::SetForegroundWindow(m_hwndBefore);
        Hide();
    }

    VOID Hide()
    {
        if (!IsShown())
            return;
        EndMouse();
        m_bClosing = TRUE;
        Tray_OnStartMenuDismissed(m_Tray);
        if (!ShellPlasmaAnimations())
        {
            FinishHide();
            return;
        }
        m_CloseTime = GetTickCount64();
        if (!SetTimer(SP_TIMER_CLOSE, USER_TIMER_MINIMUM, NULL))
            FinishHide();
    }

    VOID FinishHide()
    {
        if (!IsWindowVisible())
            return;
        KillTimer(SP_TIMER_CLOSE);
        ShowWindow(SW_HIDE);
        m_bScrollHot = FALSE;
        HideScroll();
        m_bClosing = FALSE;
        ::SetWindowTextW(m_hwndEdit, L"");
        DropData();
        m_Icons.Trim(SP_KEPT_ICONS);
    }

    LRESULT OnTimer(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        ULONGLONG Elapsed = GetTickCount64() - m_CloseTime;
        UINT Length = ShellMotion(MotionPanelClose).Length;

        if (wParam == SP_TIMER_SCROLL)
            HideScroll();
        /* A message of the timer can wait behind the opening that ended its closing */
        if (wParam != SP_TIMER_CLOSE || !m_bClosing)
            return 0;
        if (Elapsed >= Length)
        {
            FinishHide();
            return 0;
        }
        SetLayeredWindowAttributes(m_hWnd, 0, (BYTE)MotionBetween(255, 0, Elapsed, Length), LWA_ALPHA);
        SetWindowPos(NULL, m_ptPlace.x, m_ptPlace.y + MotionBetween(0, Sc(MotionPanelCloseDistance), Elapsed, Length), 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }

    BEGIN_MSG_MAP(CStartPanelWnd)
        MESSAGE_HANDLER(g_uSettingsPoint, OnSettingsPoint)
        MESSAGE_HANDLER(WM_CREATE, OnCreate)
        MESSAGE_HANDLER(WM_DESTROY, OnDestroy)
        MESSAGE_HANDLER(WM_NCCALCSIZE, OnNcNothing)
        MESSAGE_HANDLER(WM_NCPAINT, OnNcNothing)
        MESSAGE_HANDLER(WM_NCACTIVATE, OnNcActivate)
        MESSAGE_HANDLER(WM_THEMECHANGED, OnThemeChanged)
        MESSAGE_HANDLER(WM_SYSCOLORCHANGE, OnThemeChanged)
        MESSAGE_HANDLER(WM_DISPLAYCHANGE, OnDisplayChange)
        MESSAGE_HANDLER(WM_GETOBJECT, OnGetObject)
        MESSAGE_HANDLER(SPM_INVOKE, OnInvoke)
        MESSAGE_HANDLER(SPM_ICONS, OnIcons)
        MESSAGE_HANDLER(WM_PAINT, OnPaint)
        MESSAGE_HANDLER(WM_PRINTCLIENT, OnPrintClient)
        MESSAGE_HANDLER(WM_ERASEBKGND, OnEraseBkgnd)
        MESSAGE_HANDLER(WM_TIMER, OnTimer)
        MESSAGE_HANDLER(WM_MOUSEMOVE, OnMouseMove)
        MESSAGE_HANDLER(WM_MOUSELEAVE, OnMouseLeave)
        MESSAGE_HANDLER(WM_LBUTTONDOWN, OnLButtonDown)
        MESSAGE_HANDLER(WM_LBUTTONDBLCLK, OnLButtonDown)
        MESSAGE_HANDLER(WM_LBUTTONUP, OnLButtonUp)
        MESSAGE_HANDLER(WM_CAPTURECHANGED, OnCaptureChanged)
        MESSAGE_HANDLER(WM_MOUSEWHEEL, OnMouseWheel)
        MESSAGE_HANDLER(WM_CONTEXTMENU, OnContextMenu)
        MESSAGE_HANDLER(WM_INITMENUPOPUP, OnMenuMessage)
        MESSAGE_HANDLER(WM_DRAWITEM, OnMenuMessage)
        MESSAGE_HANDLER(WM_MEASUREITEM, OnMenuMessage)
        MESSAGE_HANDLER(WM_MENUCHAR, OnMenuMessage)
        MESSAGE_HANDLER(WM_KEYDOWN, OnKeyDown)
        MESSAGE_HANDLER(WM_SYSKEYDOWN, OnSysKeyDown)
        MESSAGE_HANDLER(WM_CHAR, OnChar)
        MESSAGE_HANDLER(WM_ACTIVATE, OnActivate)
        MESSAGE_HANDLER(WM_SETFOCUS, OnSetFocus)
        MESSAGE_HANDLER(WM_KILLFOCUS, OnKillFocus)
        MESSAGE_HANDLER(WM_COMMAND, OnCommand)
        MESSAGE_HANDLER(WM_CTLCOLOREDIT, OnCtlColorEdit)
        MESSAGE_HANDLER(WM_CLOSE, OnClose)
    END_MSG_MAP()
};

static CStartPanelWnd *g_pStartPanel = NULL;

HRESULT
StartPanel_Popup(ITrayWindow *Tray, HWND hwndTray, HWND hwndTaskbar, const RECT *prcStartBtn, UINT uPosition, BOOL bFromClick)
{
    if (!g_pStartPanel)
        g_pStartPanel = new CStartPanelWnd();
    if (!g_pStartPanel)
        return E_OUTOFMEMORY;
    if (!g_pStartPanel->IsWindow() && !g_pStartPanel->Create(hwndTray, CWindow::rcDefault, NULL))
        return E_FAIL;
    return g_pStartPanel->Popup(Tray, hwndTray, hwndTaskbar, prcStartBtn, uPosition, bFromClick);
}

BOOL
StartPanel_IsVisible(VOID)
{
    return g_pStartPanel && g_pStartPanel->IsShown();
}

VOID
StartPanel_Warm(VOID)
{
    if (!g_pStartPanel)
        g_pStartPanel = new CStartPanelWnd();
    if (g_pStartPanel)
        g_pStartPanel->Warm();
}

VOID
StartPanel_Refresh(VOID)
{
    if (g_pStartPanel)
        g_pStartPanel->Refresh();
}

VOID
StartPanel_Hide(VOID)
{
    if (g_pStartPanel)
        g_pStartPanel->Hide();
}

VOID
StartPanel_Dismiss(VOID)
{
    if (g_pStartPanel)
        g_pStartPanel->Dismiss();
}

VOID
StartPanel_Destroy(VOID)
{
    if (!g_pStartPanel)
        return;
    if (g_pStartPanel->IsWindow())
        g_pStartPanel->DestroyWindow();
    delete g_pStartPanel;
    g_pStartPanel = NULL;
}

CStartPanelView *
StartPanel_View(HWND hwnd)
{
    return g_pStartPanel && g_pStartPanel->m_hWnd == hwnd ? g_pStartPanel : SearchBar_View(hwnd);
}
