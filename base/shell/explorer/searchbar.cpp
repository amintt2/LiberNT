/*
 * PROJECT:     LiberNT Explorer
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The search bar that Win+S opens over any window
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include <commctrl.h>
#include <windowsx.h>
#include <menuglyphs.h>
#include <shellframe.h>
#include <libernt/dwmframe.h>
#include "starticons.h"
#include "searchbar.h"

enum
{
    SB_IDC_EDIT = 1000,
    SB_WIDTH = 720,
    SB_FIELD_HEIGHT = 60,
    SB_BEST_HEIGHT = 64,
    SB_ROW_HEIGHT = 44,
    SB_HEADING_HEIGHT = 30,
    SB_FOOTER_HEIGHT = 36,
    SB_MARGIN = 8,
    SB_SCOPE_WIDTH = 112,
    SB_GLASS_OPACITY = 230,
    SB_KEPT_ICONS = 32,
    SB_INDEX_FILES = 8,
    /* FIXME: take the time from the motion values that all of the shell will share */
    SB_OPEN_MS = 100,
    SB_MORE_ITEM = 0x7FFFFFFF,
    SBM_INVOKE = WM_APP + 60,
    SBM_ICONS,
    SBM_REFRESH,
    SBM_FILES
};

enum SEARCH_ACTION
{
    SearchActionOpen = 1,
    SearchActionRunAs,
    SearchActionLocation,
    SearchActionCopy
};

static const UINT g_ScopeLabels[] = { IDS_SB_ALL, IDS_SM2_APPS, IDS_SB_SETTINGS, IDS_SB_FILES };

static const SEARCH_KIND g_Scopes[] = { SearchKindCount, SearchKindApp, SearchKindSetting, SearchKindFile };

static COLORREF
SearchBlend(COLORREF Ink, COLORREF Base, INT Alpha)
{
    return RGB((GetRValue(Ink) * Alpha + GetRValue(Base) * (255 - Alpha) + 127) / 255,
               (GetGValue(Ink) * Alpha + GetGValue(Base) * (255 - Alpha) + 127) / 255,
               (GetBValue(Ink) * Alpha + GetBValue(Base) * (255 - Alpha) + 127) / 255);
}

/* Blur costs the most where the processor draws the screen, so the bar is opaque there */
static BOOL
SearchDrawsOpaque(VOID)
{
    DWORD Software = 0, cb = sizeof(Software);

    return RegGetValueW(HKEY_CURRENT_USER, L"Software\\LiberNT\\DWM\\Composition", L"Software", RRF_RT_REG_DWORD, NULL, &Software, &cb) == ERROR_SUCCESS &&
           Software;
}

typedef CWinTraits<WS_POPUP | WS_CLIPCHILDREN, WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_DLGMODALFRAME> CSearchBarTraits;

class CSearchBarWnd :
    public CWindowImpl<CSearchBarWnd, CWindow, CSearchBarTraits>,
    public CStartPanelView
{
public:
    DECLARE_WND_CLASS_EX(SEARCH_BAR_CLASS, CS_DBLCLKS, COLOR_WINDOW)

    struct COLORS
    {
        COLORREF Back;
        COLORREF Text;
        COLORREF Secondary;
        COLORREF Hover;
        COLORREF Selected;
        COLORREF SelectedText;
        COLORREF SelectedSecondary;
        COLORREF Border;
        COLORREF Divider;
        COLORREF Accent;
    };

    HWND m_hwndTray;
    HWND m_hwndEdit;
    HWND m_hwndLabel;
    HWND m_hwndBefore;
    ShellFrame::Theme m_Theme;
    COLORS m_Colors;
    HTHEME m_hMaterial;
    HLNTSTYLE m_PlasmaStyle;
    HBRUSH m_hbrBack;
    HFONT m_hEditFont;
    UINT m_uFontDpi;
    BOOL m_bFrameStarted;

    CSearchData m_Data;
    CSearchFiles m_Files;
    CAtlArray<SEARCH_ENTRY> m_IndexFiles;
    /* The service may know more files than it gave, or the bar more than it shows */
    BOOL m_bIndexMore;
    BOOL m_bMore;
    CStartIcons m_Icons;
    CStringW m_Query;
    CAtlArray<SEARCH_ENTRY> m_Found;
    CAtlArray<START_ITEM> m_Items;
    RECT m_rcMonitor;
    LONG m_Height;
    UINT m_Scope;
    INT m_Selected;
    INT m_iHot;
    INT m_iPressed;
    POINT m_ptMouse;
    BOOL m_bBest;
    BOOL m_bMoved;
    BOOL m_bTracking;
    BOOL m_bMenu;
    UINT m_Generation;

    CSearchBarWnd() :
        m_hwndTray(NULL), m_hwndEdit(NULL), m_hwndLabel(NULL), m_hwndBefore(NULL), m_Colors(), m_hMaterial(NULL), m_PlasmaStyle(NULL),
        m_hbrBack(NULL), m_hEditFont(NULL), m_uFontDpi(0), m_bFrameStarted(FALSE), m_bIndexMore(FALSE), m_bMore(FALSE), m_rcMonitor(), m_Height(0), m_Scope(0),
        m_Selected(START_NO_ITEM), m_iHot(START_NO_ITEM), m_iPressed(START_NO_ITEM), m_ptMouse(), m_bBest(FALSE), m_bMoved(FALSE),
        m_bTracking(FALSE), m_bMenu(FALSE), m_Generation(0)
    {
        m_Theme.SetFontQuality(ANTIALIASED_QUALITY);
    }

    LONG Sc(LONG Value) const { return StartScale(m_Theme.Dpi(), Value); }
    BOOL IsShown() { return IsWindow() && IsWindowVisible(); }
    LONG Width() const { return min(Sc(SB_WIDTH), m_rcMonitor.right - m_rcMonitor.left - 2 * Sc(SB_MARGIN)); }
    LONG Top() const { return m_rcMonitor.top + (m_rcMonitor.bottom - m_rcMonitor.top) * 18 / 100; }
    HFONT Font(ShellFrame::TextStyle Style) const { return m_Theme.Font(Style); }
    LONG CornerRadius() const { return m_Theme.IsHighContrast() ? 0 : Sc(8); }

    /* Results */

    BOOL InScope(const SEARCH_ENTRY &Entry) const
    {
        return !m_Scope || Entry.Kind == g_Scopes[m_Scope];
    }

    /* The best answer comes first, whatever it is. The others follow by kind, always in the same order */
    VOID Arrange(CAtlArray<SEARCH_ENTRY> &Found)
    {
        INT Best = START_NO_ITEM;

        m_Found.SetCount(0);
        for (SIZE_T i = 0; i < Found.GetCount(); i++)
        {
            if (InScope(Found[i]) && (Best == START_NO_ITEM || Found[i].Score > Found[Best].Score))
                Best = (INT)i;
        }
        m_bBest = Best != START_NO_ITEM && !m_Query.IsEmpty();
        if (m_bBest)
            m_Found.Add(Found[Best]);
        for (UINT Kind = 0; Kind < SearchKindCount; Kind++)
        {
            for (SIZE_T i = 0; i < Found.GetCount(); i++)
            {
                if (Found[i].Kind == Kind && InScope(Found[i]) && !(m_bBest && (INT)i == Best))
                    m_Found.Add(Found[i]);
            }
        }
    }

    /* Files of the index come later than the rest. They go to the end, so that no row moves under the eyes or the mouse */
    VOID AddIndexFiles()
    {
        UINT Added = 0;

        m_bMore = FALSE;
        if (m_Query.IsEmpty() || (m_Scope && g_Scopes[m_Scope] != SearchKindFile))
            return;
        m_bMore = m_bIndexMore;
        for (SIZE_T i = 0; i < m_IndexFiles.GetCount(); i++)
        {
            BOOL bShown = FALSE;

            for (SIZE_T n = 0; n < m_Found.GetCount() && !bShown; n++)
            {
                /* A recent file has no folder yet. A second file of the same name is another file */
                bShown = m_Found[n].Kind == SearchKindFile && m_Found[n].Detail.IsEmpty() && !lstrcmpiW(m_Found[n].Name, m_IndexFiles[i].Name);
                if (bShown)
                    m_Found[n].Detail = m_IndexFiles[i].Detail;
            }
            if (bShown)
                continue;
            if (Added == SB_INDEX_FILES)
            {
                m_bMore = TRUE;
                break;
            }
            m_bBest |= !m_Found.GetCount();
            m_Found.Add(m_IndexFiles[i]);
            Added++;
        }
    }

    /* Until the new answer is there, the files that still match stay */
    VOID AskForFiles()
    {
        SEARCH_QUERY Query;
        SIZE_T Kept = 0;

        SearchParse(m_Query, &Query);
        for (SIZE_T i = 0; i < m_IndexFiles.GetCount(); i++)
        {
            if (SearchScore(&Query, m_IndexFiles[i].Name, NULL))
                m_IndexFiles[Kept++] = m_IndexFiles[i];
        }
        m_IndexFiles.SetCount(Kept);
        m_Files.Ask(m_Query);
    }

    VOID Search()
    {
        CAtlArray<SEARCH_ENTRY> Found;

        m_Data.Find(m_Query, Found);
        Arrange(Found);
        AddIndexFiles();
        m_Selected = m_Query.IsEmpty() ? START_NO_ITEM : 0;
        Layout();
        if (SelectedItem() != START_NO_ITEM)
            NotifyWinEvent(EVENT_OBJECT_SELECTION, m_hWnd, OBJID_CLIENT, SelectedItem() + 1);
    }

    VOID UpdateSearch()
    {
        INT Length = ::GetWindowTextLengthW(m_hwndEdit);

        ::GetWindowTextW(m_hwndEdit, m_Query.GetBuffer(Length + 1), Length + 1);
        m_Query.ReleaseBuffer();
        m_bMoved = FALSE;
        AskForFiles();
        Search();
    }

    static UINT Heading(SEARCH_KIND Kind)
    {
        return Kind == SearchKindApp ? IDS_SM2_APPS : Kind == SearchKindSetting ? IDS_SB_SETTINGS : IDS_SB_FILES;
    }

    /* Layout */

    VOID AddItem(START_KIND Kind, UINT Index, LONG Left, LONG Top, LONG Right, LONG Bottom)
    {
        START_ITEM Item = { { Left, Top, Right, Bottom }, StartSectionResults, Kind, TRUE, FALSE, Index };

        m_Items.Add(Item);
    }

    VOID Layout()
    {
        LONG Side = Sc(SB_MARGIN), Right = Width() - Side, Next = Sc(SB_FIELD_HEIGHT);
        LONG Limit = m_rcMonitor.bottom - Top() - Side - Sc(SB_FOOTER_HEIGHT);

        m_Generation++;
        m_iHot = m_iPressed = START_NO_ITEM;
        m_Items.SetCount(0);
        if (m_bMore)
            Limit -= Sc(SB_HEADING_HEIGHT);
        if (m_Found.GetCount())
            Next += Side;
        for (SIZE_T i = 0; i < m_Found.GetCount(); i++)
        {
            BOOL bBest = m_bBest && !i;
            BOOL bHeading = !bBest && (!i || (m_bBest && i == 1) || m_Found[i].Kind != m_Found[i - 1].Kind);
            LONG Height = Sc(bBest ? SB_BEST_HEIGHT : SB_ROW_HEIGHT);

            if (Next + Height + (bHeading ? Sc(SB_HEADING_HEIGHT) : 0) > Limit)
            {
                m_Found.SetCount(i);
                break;
            }
            if (bHeading)
            {
                AddItem(StartKindHeading, (UINT)i, Side + Sc(12), Next, Right, Next + Sc(SB_HEADING_HEIGHT));
                Next += Sc(SB_HEADING_HEIGHT);
            }
            AddItem(StartKindResult, (UINT)i, Side, Next, Right, Next + Height);
            Next += Height;
        }
        if (!m_Found.GetCount() && !m_Query.IsEmpty())
        {
            AddItem(StartKindHeading, 0, Side + Sc(12), Next + Side, Right, Next + Side + Sc(SB_ROW_HEIGHT));
            Next += Side + Sc(SB_ROW_HEIGHT);
        }
        if (m_bMore)
        {
            AddItem(StartKindHeading, SB_MORE_ITEM, Side + Sc(12), Next, Right, Next + Sc(SB_HEADING_HEIGHT));
            Next += Sc(SB_HEADING_HEIGHT);
        }
        if (m_Found.GetCount())
            Next += Side + Sc(SB_FOOTER_HEIGHT);
        else if (!m_Query.IsEmpty())
            Next += Side;
        AddItem(StartKindToggle, 0, Width() - Sc(16) - Sc(SB_SCOPE_WIDTH), Sc(14), Width() - Sc(16), Sc(46));
        if (m_Selected >= (INT)m_Found.GetCount())
            m_Selected = (INT)m_Found.GetCount() - 1;
        if (Next != m_Height)
        {
            m_Height = Next;
            if (IsWindowVisible())
                Place(SWP_NOZORDER | SWP_NOACTIVATE);
        }
        InvalidateRect(NULL, FALSE);
    }

    VOID Place(UINT uFlags)
    {
        ShellPlasmaShadow(m_hWnd, m_PlasmaStyle, Width(), m_Height, m_Theme.Dpi(), LNT_FRAME_BORDER_ALL);
        SetWindowPos(HWND_TOPMOST, (m_rcMonitor.left + m_rcMonitor.right - Width()) / 2, Top(), Width(), m_Height, uFlags);
    }

    INT SelectedItem() const
    {
        for (SIZE_T i = 0; m_Selected != START_NO_ITEM && i < m_Items.GetCount(); i++)
        {
            if (m_Items[i].Kind == StartKindResult && m_Items[i].Index == (UINT)m_Selected)
                return (INT)i;
        }
        return START_NO_ITEM;
    }

    INT HitTest(POINT pt) const
    {
        for (SIZE_T i = 0; i < m_Items.GetCount(); i++)
        {
            if (PtInRect(&m_Items[i].Rect, pt))
                return (INT)i;
        }
        return START_NO_ITEM;
    }

    VOID Select(INT Index)
    {
        if (Index == m_Selected || Index < 0 || Index >= (INT)m_Found.GetCount())
            return;
        m_Selected = Index;
        m_bMoved = TRUE;
        InvalidateRect(NULL, FALSE);
        NotifyWinEvent(EVENT_OBJECT_SELECTION, m_hWnd, OBJID_CLIENT, SelectedItem() + 1);
    }

    VOID NextScope(BOOL bBack)
    {
        m_Scope = (m_Scope + (bBack ? _countof(g_ScopeLabels) - 1 : 1)) % _countof(g_ScopeLabels);
        Search();
        NotifyWinEvent(EVENT_OBJECT_NAMECHANGE, m_hWnd, OBJID_CLIENT, (LONG)m_Items.GetCount());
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
        if (m_PlasmaStyle || m_Theme.IsHighContrast() || SearchDrawsOpaque())
        {
            ShellClearBackdrop(m_hWnd);
        }
        else
        {
            m_hMaterial = OpenThemeData(m_hWnd, L"StartMenu");
            Material = (ULONG_PTR)GetPropW(m_hWnd, DWM_PROP_BACKDROP_COLOR);
            if (Material && (ULONG_PTR)GetPropW(m_hWnd, DWM_PROP_BACKDROP_OPACITY) <= SB_GLASS_OPACITY)
                SetPropW(m_hWnd, DWM_PROP_BACKDROP_OPACITY, (HANDLE)(ULONG_PTR)(SB_GLASS_OPACITY + 1));
        }

        if (m_Theme.IsHighContrast())
        {
            m_Colors.Back = GetSysColor(COLOR_WINDOW);
            m_Colors.Text = m_Colors.Secondary = m_Colors.Border = m_Colors.Divider = GetSysColor(COLOR_WINDOWTEXT);
            m_Colors.Selected = m_Colors.Accent = GetSysColor(COLOR_HIGHLIGHT);
            m_Colors.SelectedText = m_Colors.SelectedSecondary = GetSysColor(COLOR_HIGHLIGHTTEXT);
            m_Colors.Hover = m_Colors.Back;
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
            m_Colors.Text = m_Colors.SelectedText = SearchBlend(Text, Back, bDark ? 0xFF : 0xE4);
            m_Colors.Secondary = m_Colors.SelectedSecondary = SearchBlend(Text, Back, bDark ? 0xC5 : 0x9E);
            m_Colors.Hover = SearchBlend(Text, Back, 0x0A);
            m_Colors.Selected = SearchBlend(Text, Back, bDark ? 0x17 : 0x12);
            m_Colors.Border = SearchBlend(Text, Back, 0x19);
            m_Colors.Divider = SearchBlend(Text, Back, bDark ? 0x15 : 0x0F);
            m_Colors.Accent = m_Theme.Colors().Accent;
        }
        if (m_hbrBack)
            DeleteObject(m_hbrBack);
        m_hbrBack = CreateSolidBrush(m_Colors.Back);
        InvalidateRect(NULL, FALSE);
        ::InvalidateRect(m_hwndEdit, NULL, TRUE);
    }

    /* Drawing */

    VOID Icon(ShellFrame::Canvas &Canvas, const POINT &Origin, const SEARCH_ENTRY &Entry, LONG x, LONG y, LONG Size, COLORREF Color)
    {
        HICON hIcon = !Entry.Glyph.IsEmpty() || Entry.Kind == SearchKindSum ? NULL : m_Icons.Get(Entry.Path, Entry.Written, Size);
        RECT rc = { x - Origin.x, y - Origin.y, x - Origin.x + Size, y - Origin.y + Size };

        if (!Entry.Glyph.IsEmpty())
        {
            InflateRect(&rc, -Size / 8, -Size / 8);
            Canvas.Icon(Entry.Glyph, rc, Color);
        }
        else if (Entry.Kind == SearchKindSum)
        {
            Canvas.Text(L"=", rc, Font(ShellFrame::TextStyle::Subtitle), m_Colors.Accent, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        }
        else if (hIcon)
        {
            Canvas.Graphics().Flush(Gdiplus::FlushIntentionSync);
            DrawIconEx(Canvas.Dc(), rc.left, rc.top, hIcon, Size, Size, 0, NULL, DI_NORMAL);
        }
    }

    CStringW Detail(const SEARCH_ENTRY &Entry)
    {
        if (!Entry.Detail.IsEmpty())
            return Entry.Detail;
        return (LPCWSTR)SM2Str(Entry.Kind == SearchKindApp       ? IDS_SP_APP
                               : Entry.Kind == SearchKindSetting ? IDS_SB_SETTING
                                                                 : IDS_SB_RECENT_FILE);
    }

    VOID DrawResult(ShellFrame::Canvas &Canvas, const POINT &Origin, INT i)
    {
        const START_ITEM &Item = m_Items[i];
        const SEARCH_ENTRY &Entry = m_Found[Item.Index];
        BOOL bSelected = (INT)Item.Index == m_Selected, bBest = m_bBest && !Item.Index;
        COLORREF Text = bSelected ? m_Colors.SelectedText : m_Colors.Text;
        COLORREF Secondary = bSelected ? m_Colors.SelectedSecondary : m_Colors.Secondary;
        UINT Format = DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS;
        LONG Size = Sc(bBest ? 40 : 24), Middle = (Item.Rect.top + Item.Rect.bottom) / 2;
        RECT rc = Item.Rect;

        OffsetRect(&rc, -Origin.x, -Origin.y);
        if (bSelected || i == m_iHot)
            Canvas.FillRound(rc, m_Theme.IsHighContrast() ? 0.0f : (float)Sc(6), bSelected ? m_Colors.Selected : m_Colors.Hover);
        if (bSelected && !m_Theme.IsHighContrast())
        {
            RECT rcMark = { rc.left, Middle - Sc(8) - Origin.y, rc.left + Sc(3), Middle + Sc(8) - Origin.y };

            Canvas.FillRound(rcMark, Sc(3) / 2.0f, m_Colors.Accent);
        }
        Icon(Canvas, Origin, Entry, Item.Rect.left + Sc(bBest ? 14 : 22), Middle - Size / 2, Size, Text);
        rc.left += Sc(68);
        rc.right -= Sc(12);
        if (bBest)
        {
            RECT rcLine = { rc.left, rc.top + Sc(9), rc.right, rc.top + Sc(35) };

            Canvas.Text(Entry.Name, rcLine, Font(ShellFrame::TextStyle::Subtitle), Text, Format | DT_VCENTER);
            OffsetRect(&rcLine, 0, Sc(24));
            Canvas.Text(Detail(Entry), rcLine, Font(ShellFrame::TextStyle::Caption), Secondary, Format | DT_VCENTER);
        }
        else
        {
            RECT rcDetail = { rc.right - (rc.right - rc.left) * 2 / 5, rc.top, rc.right, rc.bottom };

            Canvas.Text(Detail(Entry), rcDetail, Font(ShellFrame::TextStyle::Caption), Secondary, Format | DT_VCENTER | DT_RIGHT);
            rc.right = rcDetail.left - Sc(12);
            Canvas.Text(Entry.Name, rc, Font(ShellFrame::TextStyle::Body), Text, Format | DT_VCENTER);
        }
    }

    CStringW Label(const START_ITEM &Item)
    {
        CStringW Text;

        if (Item.Kind == StartKindToggle)
            return (LPCWSTR)SM2Str(g_ScopeLabels[m_Scope]);
        if (Item.Kind == StartKindResult)
            return m_Found[Item.Index].Name;
        if (Item.Index == SB_MORE_ITEM)
            return (LPCWSTR)SM2Str(IDS_SB_MORE);
        if (Item.Index < m_Found.GetCount())
            return (LPCWSTR)SM2Str(m_Query.IsEmpty() && m_Found[Item.Index].Kind == SearchKindFile ? IDS_SP_RECENT : Heading(m_Found[Item.Index].Kind));
        Text.Format(SM2Str(IDS_SP_NORESULTS), (PCWSTR)m_Query);
        return Text;
    }

    VOID DrawBar(HDC hdc, const RECT &rcPaint)
    {
        ShellFrame::Canvas Canvas(hdc, rcPaint);
        POINT Origin = { rcPaint.left, rcPaint.top };
        RECT rcClient = { -Origin.x, -Origin.y, Width() - Origin.x, m_Height - Origin.y }, rc;
        UINT Format = DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS;

        Canvas.Fill(rcClient, m_Colors.Back);
        if (m_PlasmaStyle)
        {
            Canvas.Graphics().Flush(Gdiplus::FlushIntentionSync);
            ShellDrawPlasmaDialog(m_PlasmaStyle, m_hWnd, Canvas.Dc(), &rcClient);
        }
        SetRect(&rc, Sc(22), Sc(20), Sc(42), Sc(40));
        OffsetRect(&rc, -Origin.x, -Origin.y);
        Canvas.Icon(L"search_16_regular", rc, m_Colors.Secondary);
        if (m_Items.GetCount() > 1)
        {
            SetRect(&rc, 0, Sc(SB_FIELD_HEIGHT), Width(), Sc(SB_FIELD_HEIGHT) + max(1L, Sc(1)));
            OffsetRect(&rc, -Origin.x, -Origin.y);
            Canvas.Fill(rc, m_Colors.Divider);
        }
        for (SIZE_T i = 0; i < m_Items.GetCount(); i++)
        {
            const START_ITEM &Item = m_Items[i];

            if (!IntersectRect(&rc, &Item.Rect, &rcPaint))
                continue;
            if (Item.Kind == StartKindResult)
            {
                DrawResult(Canvas, Origin, (INT)i);
                continue;
            }
            rc = Item.Rect;
            OffsetRect(&rc, -Origin.x, -Origin.y);
            if (Item.Kind == StartKindToggle)
            {
                Canvas.FillRound(rc, (rc.bottom - rc.top) / 2.0f, (INT)i == m_iHot ? m_Colors.Selected : m_Colors.Hover);
                Canvas.FrameRound(rc, (rc.bottom - rc.top) / 2.0f, m_Colors.Border, (float)max(1L, Sc(1)));
                Canvas.Text(Label(Item), rc, Font(ShellFrame::TextStyle::Body), m_Theme.IsHighContrast() && (INT)i == m_iHot ? m_Colors.SelectedText : m_Colors.Text,
                            Format | DT_CENTER);
            }
            else
            {
                Canvas.Text(Label(Item), rc, Font(m_Found.GetCount() ? ShellFrame::TextStyle::Caption : ShellFrame::TextStyle::Body),
                            m_Colors.Secondary, Format);
            }
        }
        if (m_Found.GetCount())
        {
            SetRect(&rc, 0, m_Height - Sc(SB_FOOTER_HEIGHT), Width(), m_Height);
            OffsetRect(&rc, -Origin.x, -Origin.y);
            rcClient = rc;
            rcClient.bottom = rcClient.top + max(1L, Sc(1));
            Canvas.Fill(rcClient, m_Colors.Divider);
            rc.left += Sc(20);
            rc.right -= Sc(20);
            Canvas.Text(SM2Str(IDS_SB_HINT), rc, Font(ShellFrame::TextStyle::Caption), m_Colors.Secondary, Format | DT_RIGHT);
        }
        SetRect(&rcClient, -Origin.x, -Origin.y, Width() - Origin.x, m_Height - Origin.y);
        if (!m_PlasmaStyle)
            Canvas.FrameRound(rcClient, (float)CornerRadius(), m_Colors.Border, (float)max(1L, Sc(1)));
    }

    LRESULT OnPaint(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(&ps);

        if (hdc && !IsRectEmpty(&ps.rcPaint))
            DrawBar(hdc, ps.rcPaint);
        EndPaint(&ps);
        return 0;
    }

    LRESULT OnPrintClient(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        RECT rc = { 0, 0, Width(), m_Height };

        if (!IsRectEmpty(&rc))
            DrawBar((HDC)wParam, rc);
        return 0;
    }

    LRESULT OnEraseBkgnd(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        return 1;
    }

    /* Actions */

    static BOOL Offers(const SEARCH_ENTRY &Entry, SEARCH_ACTION Action)
    {
        switch (Action)
        {
            case SearchActionOpen:
                return Entry.Kind != SearchKindSum;
            case SearchActionRunAs:
                return Entry.Kind == SearchKindApp && !lstrcmpiW(PathFindExtensionW(Entry.Path), L".lnk");
            case SearchActionLocation:
                return Entry.Kind == SearchKindFile || Offers(Entry, SearchActionRunAs);
            default:
                return Entry.Kind == SearchKindFile || Entry.Kind == SearchKindSum;
        }
    }

    /* Recent files are links. What is shown or copied is the file itself */
    static CStringW RealPath(const SEARCH_ENTRY &Entry)
    {
        WCHAR szTarget[MAX_PATH] = L"";
        CComPtr<IShellLinkW> Link;
        CComPtr<IPersistFile> File;

        if (Entry.Kind == SearchKindFile && !lstrcmpiW(PathFindExtensionW(Entry.Path), L".lnk") &&
            SUCCEEDED(CoCreateInstance(CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, IID_PPV_ARG(IShellLinkW, &Link))) &&
            SUCCEEDED(Link->QueryInterface(IID_PPV_ARG(IPersistFile, &File))) && SUCCEEDED(File->Load(Entry.Path, STGM_READ)) &&
            Link->GetPath(szTarget, _countof(szTarget), NULL, 0) == S_OK && szTarget[0])
        {
            return szTarget;
        }
        return Entry.Path;
    }

    VOID Copy(const CStringW &Text)
    {
        SIZE_T cb = (Text.GetLength() + 1) * sizeof(WCHAR);
        HGLOBAL hText = GlobalAlloc(GMEM_MOVEABLE, cb);
        PVOID pText = hText ? GlobalLock(hText) : NULL;

        if (pText)
        {
            CopyMemory(pText, (PCWSTR)Text, cb);
            GlobalUnlock(hText);
            if (OpenClipboard())
            {
                EmptyClipboard();
                if (SetClipboardData(CF_UNICODETEXT, hText))
                    hText = NULL;
                CloseClipboard();
            }
        }
        GlobalFree(hText);
    }

    VOID Run(INT Index, SEARCH_ACTION Action)
    {
        SEARCH_ENTRY Entry;
        SM2ITEM Item;

        if (Index < 0 || Index >= (INT)m_Found.GetCount())
            return;
        Entry = m_Found[Index];
        if (Entry.Kind == SearchKindSum && Action == SearchActionOpen)
            Action = SearchActionCopy;
        if (!Offers(Entry, Action))
            return;
        if (Action == SearchActionCopy)
        {
            Copy(Entry.Kind == SearchKindSum ? Entry.Name : RealPath(Entry));
            Dismiss();
            return;
        }
        Hide();
        if (Entry.Kind == SearchKindSetting)
        {
            StartMenu2_Execute(NULL, Entry.Path);
        }
        else
        {
            Item.szPath = Action == SearchActionLocation ? RealPath(Entry) : Entry.Path;
            StartMenu2_Launch(&Item, Action == SearchActionRunAs ? StartLaunchRunAs : Action == SearchActionLocation ? StartLaunchLocation : StartLaunchOpen);
        }
        if (Action != SearchActionLocation)
            m_Data.Record(Entry);
    }

    VOID ShowMenu(INT i, const POINT *pptScreen)
    {
        static const struct { SEARCH_ACTION Action; UINT Label; PCWSTR Glyph; } Actions[] =
        {
            { SearchActionOpen, IDS_SP_OPEN, L"open_16_regular" },
            { SearchActionRunAs, IDS_SP_RUNAS, L"shield_16_regular" },
            { SearchActionLocation, IDS_SP_LOCATION, L"folder_open_16_regular" },
            { SearchActionCopy, IDS_SB_COPY_PATH, L"copy_16_regular" },
        };
        UINT Generation = m_Generation, uCommand;
        HMENU hMenu;
        POINT pt;
        INT Index;

        if (i == START_NO_ITEM || m_Items[i].Kind != StartKindResult || !(hMenu = CreatePopupMenu()))
            return;
        Index = m_Items[i].Index;
        Select(Index);
        for (UINT n = 0; n < _countof(Actions); n++)
        {
            if (!Offers(m_Found[Index], Actions[n].Action))
                continue;
            AppendMenuW(hMenu, MF_STRING, Actions[n].Action,
                        SM2Str(m_Found[Index].Kind == SearchKindSum ? IDS_SB_COPY : Actions[n].Label));
            ShellFrame::SetMenuGlyph(hMenu, Actions[n].Action, FALSE, Actions[n].Glyph);
        }
        SetMenuDefaultItem(hMenu, 0, TRUE);
        pt.x = m_Items[i].Rect.left + Sc(68);
        pt.y = m_Items[i].Rect.bottom;
        ClientToScreen(&pt);
        if (pptScreen)
            pt = *pptScreen;
        m_bMenu = TRUE;
        uCommand = TrackPopupMenuEx(hMenu, TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, m_hWnd, NULL);
        m_bMenu = FALSE;
        PostMessageW(SBM_FILES, 0, 0);
        DestroyMenu(hMenu);
        if (GetForegroundWindow() != m_hWnd)
            Hide();
        else if (uCommand && Generation == m_Generation)
            Run(Index, (SEARCH_ACTION)uCommand);
    }

    VOID Invoke(INT i)
    {
        if (i < 0 || (SIZE_T)i >= m_Items.GetCount())
            return;
        if (m_Items[i].Kind == StartKindToggle)
            NextScope(FALSE);
        else if (m_Items[i].Kind == StartKindResult)
            Run(m_Items[i].Index, SearchActionOpen);
    }

    /* Accessibility. The object is the one of the Start panel */

    UINT ViewTitle() override { return IDS_SB_PROMPT; }
    UINT ViewPrompt() override { return IDS_SB_PROMPT; }
    HWND ViewWindow() override { return m_hWnd; }
    HWND ViewSearch() override { return m_hwndEdit; }
    UINT ViewCount() override { return IsShown() ? (UINT)m_Items.GetCount() : 0; }
    const START_ITEM *ViewItem(UINT Index) override { return &m_Items[Index]; }
    CStringW ViewName(UINT Index) override { return Label(m_Items[Index]); }
    CStringW ViewDetail(UINT Index) override { return m_Items[Index].Kind == StartKindResult ? Detail(m_Found[m_Items[Index].Index]) : CStringW(); }
    INT ViewFocus() override { return START_NO_ITEM; }
    INT ViewSelection() override { return SelectedItem(); }
    INT ViewHit(POINT Screen) override { ScreenToClient(&Screen); return HitTest(Screen); }
    VOID ViewInvoke(UINT Index) override { PostMessageW(SBM_INVOKE, Index, m_Generation); }

    BOOL ViewRect(UINT Index, RECT *Screen) override
    {
        *Screen = m_Items[Index].Rect;
        ::MapWindowPoints(m_hWnd, NULL, (LPPOINT)Screen, 2);
        return TRUE;
    }

    LRESULT OnGetObject(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        bHandled = (LONG)lParam == OBJID_CLIENT;
        return bHandled ? StartPanel_Accessible(m_hWnd, wParam) : 0;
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
            InvalidateRect(NULL, FALSE);
        return 0;
    }

    /* The bar is on the screen before the lists are read again, so that it never waits for a disk */
    LRESULT OnRefresh(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        if (!IsShown())
            return 0;
        m_Data.Refresh();
        if (!m_bMoved && !m_bMenu)
            Search();
        return 0;
    }

    LRESULT OnFiles(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        INT Selected = m_Selected;

        /* An open menu belongs to a row, and the answer waits until it is closed */
        if (!IsShown() || m_bMenu || m_Query.IsEmpty() || !m_Files.Take(m_IndexFiles, &m_bIndexMore))
            return 0;
        Search();
        if (m_bMoved)
            Select(Selected);
        return 0;
    }

    /* Mouse */

    LRESULT OnMouseMove(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        TRACKMOUSEEVENT Track = { sizeof(Track), TME_LEAVE, m_hWnd, 0 };
        POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) }, ptScreen = pt;
        INT i = HitTest(pt);

        /* Rows that move under a mouse at rest do not become hot */
        ClientToScreen(&ptScreen);
        if (ptScreen.x == m_ptMouse.x && ptScreen.y == m_ptMouse.y)
            return 0;
        m_ptMouse = ptScreen;
        if (!m_bTracking)
            m_bTracking = TrackMouseEvent(&Track);
        if (i != START_NO_ITEM && m_Items[i].Kind == StartKindHeading)
            i = START_NO_ITEM;
        if (i != m_iHot)
        {
            m_iHot = i;
            InvalidateRect(NULL, FALSE);
        }
        return 0;
    }

    LRESULT OnMouseLeave(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        m_bTracking = FALSE;
        m_iHot = START_NO_ITEM;
        InvalidateRect(NULL, FALSE);
        return 0;
    }

    LRESULT OnLButtonDown(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };

        m_iPressed = HitTest(pt);
        ::SetFocus(m_hwndEdit);
        return 0;
    }

    LRESULT OnLButtonUp(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        INT i = m_iPressed;

        m_iPressed = START_NO_ITEM;
        if (i != START_NO_ITEM && i == HitTest(pt))
            Invoke(i);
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
        ScreenToClient(&pt);
        ShowMenu(HitTest(pt), &ptScreen);
        return 0;
    }

    /* Keyboard. The field keeps the focus, so typing goes on at any time */

    BOOL OnSearchKey(UINT vk)
    {
        BOOL bControl = GetKeyState(VK_CONTROL) < 0, bShift = GetKeyState(VK_SHIFT) < 0;

        switch (vk)
        {
            case VK_ESCAPE:
                if (::GetWindowTextLengthW(m_hwndEdit))
                    ::SetWindowTextW(m_hwndEdit, L"");
                else
                    Dismiss();
                return TRUE;
            case VK_RETURN:
                if (m_Selected == START_NO_ITEM)
                    return TRUE;
                Run(m_Selected, !bControl ? SearchActionOpen : bShift ? SearchActionRunAs : SearchActionLocation);
                return TRUE;
            case VK_TAB:
                NextScope(bShift);
                return TRUE;
            case VK_UP:
                Select(m_Selected - 1);
                return TRUE;
            case VK_DOWN:
                Select(m_Selected + 1);
                return TRUE;
            case VK_APPS:
                ShowMenu(SelectedItem(), NULL);
                return TRUE;
            case 'K':
                if (bControl)
                    ShowMenu(SelectedItem(), NULL);
                return bControl;
            case 'C':
                if (bControl && bShift)
                    Run(m_Selected, SearchActionCopy);
                return bControl && bShift;
        }
        return FALSE;
    }

    static LRESULT CALLBACK SearchProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam, UINT_PTR uId, DWORD_PTR dwRef)
    {
        CSearchBarWnd *pThis = (CSearchBarWnd *)dwRef;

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
                /* Return, Tab, Escape, Ctrl+K and Ctrl+Shift+C were handled as keys */
                if (wParam == L'\r' || wParam == L'\n' || wParam == L'\t' || wParam == 27 || wParam == 11 ||
                    (wParam == 3 && GetKeyState(VK_SHIFT) < 0))
                {
                    return 0;
                }
                break;
            case WM_PAINT:
                pThis->DrawField(hWnd);
                return 0;
        }
        return DefSubclassProc(hWnd, uMsg, wParam, lParam);
    }

    VOID DrawField(HWND hWnd)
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
                DrawTextW(hdcDraw, SM2Str(IDS_SB_PROMPT), -1, &rc, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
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
        if (LOWORD(wParam) == SB_IDC_EDIT && HIWORD(wParam) == EN_CHANGE && IsShown())
            UpdateSearch();
        return 0;
    }

    LRESULT OnCtlColorEdit(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        SetTextColor((HDC)wParam, m_Colors.Text);
        SetBkColor((HDC)wParam, m_Colors.Back);
        return (LRESULT)m_hbrBack;
    }

    LRESULT OnSetFocus(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        ::SetFocus(m_hwndEdit);
        return 0;
    }

    /* Window */

    LRESULT OnCreate(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        m_bFrameStarted = ShellFrame::Startup();
        SetWindowTextW(SM2Str(IDS_SB_PROMPT));
        m_hwndLabel = CreateWindowExW(0, L"STATIC", SM2Str(IDS_SB_PROMPT), WS_CHILD, 0, 0, 0, 0, m_hWnd, NULL, hExplorerInstance, NULL);
        m_hwndEdit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | ES_LEFT, 0, 0, 10, 10, m_hWnd,
                                     (HMENU)(INT_PTR)SB_IDC_EDIT, hExplorerInstance, NULL);
        if (!m_hwndEdit)
            return -1;
        ::SendMessageW(m_hwndEdit, EM_LIMITTEXT, SEARCH_QUERY_CHARS, 0);
        SetWindowSubclass(m_hwndEdit, SearchProc, 1, (DWORD_PTR)this);
        m_Icons.Attach(m_hWnd, SBM_ICONS);
        m_Files.Attach(m_hWnd, SBM_FILES);
        return 0;
    }

    LRESULT OnDestroy(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        m_Icons.Attach(NULL, 0);
        m_Files.Stop();
        if (m_hwndEdit)
            RemoveWindowSubclass(m_hwndEdit, SearchProc, 1);
        m_hwndEdit = NULL;
        if (m_hMaterial)
            CloseThemeData(m_hMaterial);
        m_hMaterial = NULL;
        ShellClosePlasmaStyle(&m_PlasmaStyle);
        if (m_hbrBack)
            DeleteObject(m_hbrBack);
        if (m_hEditFont)
            DeleteObject(m_hEditFont);
        m_hbrBack = NULL;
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
        if (LOWORD(wParam) == WA_INACTIVE && !m_bMenu)
            Hide();
        return 0;
    }

    LRESULT OnClose(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL &bHandled)
    {
        Dismiss();
        return 0;
    }

    VOID PlaceField()
    {
        LONG Height = Sc(28);

        if (m_uFontDpi != m_Theme.Dpi() || !m_hEditFont)
        {
            LOGFONTW lf;
            HFONT hOld = m_hEditFont;

            GetObjectW(Font(ShellFrame::TextStyle::Body), sizeof(lf), &lf);
            lf.lfHeight = -Sc(19);
            m_hEditFont = CreateFontIndirectW(&lf);
            m_uFontDpi = m_Theme.Dpi();
            ::SendMessageW(m_hwndEdit, WM_SETFONT, (WPARAM)m_hEditFont, FALSE);
            if (hOld)
                DeleteObject(hOld);
        }
        ::SetWindowPos(m_hwndEdit, NULL, Sc(56), (Sc(SB_FIELD_HEIGHT) - Height) / 2, Width() - Sc(56 + 28 + SB_SCOPE_WIDTH), Height,
                       SWP_NOZORDER | SWP_NOACTIVATE);
    }

    VOID Popup(HWND hwndTray)
    {
        MONITORINFO Monitor = { sizeof(Monitor) };
        HWND hwndActive = GetForegroundWindow();
        LONG Top;

        m_hwndTray = hwndTray;
        m_hwndBefore = hwndActive;
        GetCursorPos(&m_ptMouse);
        if (hwndActive && hwndActive != GetShellWindow() && hwndActive != GetDesktopWindow())
            GetMonitorInfoW(MonitorFromWindow(hwndActive, MONITOR_DEFAULTTONEAREST), &Monitor);
        else
            GetMonitorInfoW(MonitorFromPoint(m_ptMouse, MONITOR_DEFAULTTONEAREST), &Monitor);
        m_rcMonitor = Monitor.rcWork;
        /* The scale of the theme is the one of the monitor the window is on */
        SetWindowPos(NULL, m_rcMonitor.left, m_rcMonitor.top, 1, 1, SWP_NOZORDER | SWP_NOACTIVATE);
        RefreshColors();
        m_Query.Empty();
        m_Scope = 0;
        m_bMoved = FALSE;
        m_Height = 0;
        PlaceField();
        Search();
        SetPropW(m_hWnd, DWM_PROP_CORNER_RADIUS, (HANDLE)(ULONG_PTR)CornerRadius());
        Place(SWP_NOACTIVATE);
        Top = this->Top();
        if (ShellPlasmaAnimations())
            StartMenu2_OpenTransition(m_hWnd, (m_rcMonitor.left + m_rcMonitor.right - Width()) / 2, Top - Sc(8), Width(), m_Height, SB_OPEN_MS);
        SetLayeredWindowAttributes(m_hWnd, 0, 0, LWA_ALPHA);
        SetWindowPos(HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        ::SetForegroundWindow(m_hWnd);
        ::SetFocus(m_hwndEdit);
        RedrawWindow(NULL, NULL, RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
        SetLayeredWindowAttributes(m_hWnd, 0, 255, LWA_ALPHA);
        PostMessageW(SBM_REFRESH, 0, 0);
        /* The service catches up while the first word is typed */
        m_Files.Ask(L"");
    }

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
        ShowWindow(SW_HIDE);
        ::SetWindowTextW(m_hwndEdit, L"");
        m_Generation++;
        m_Items.SetCount(0);
        m_Found.SetCount(0);
        m_IndexFiles.SetCount(0);
        m_bIndexMore = FALSE;
        m_Icons.Trim(SB_KEPT_ICONS);
    }

    BEGIN_MSG_MAP(CSearchBarWnd)
        MESSAGE_HANDLER(WM_CREATE, OnCreate)
        MESSAGE_HANDLER(WM_DESTROY, OnDestroy)
        MESSAGE_HANDLER(WM_NCCALCSIZE, OnNcNothing)
        MESSAGE_HANDLER(WM_NCPAINT, OnNcNothing)
        MESSAGE_HANDLER(WM_NCACTIVATE, OnNcActivate)
        MESSAGE_HANDLER(WM_THEMECHANGED, OnThemeChanged)
        MESSAGE_HANDLER(WM_SYSCOLORCHANGE, OnThemeChanged)
        MESSAGE_HANDLER(WM_DISPLAYCHANGE, OnDisplayChange)
        MESSAGE_HANDLER(WM_GETOBJECT, OnGetObject)
        MESSAGE_HANDLER(SBM_INVOKE, OnInvoke)
        MESSAGE_HANDLER(SBM_ICONS, OnIcons)
        MESSAGE_HANDLER(SBM_REFRESH, OnRefresh)
        MESSAGE_HANDLER(SBM_FILES, OnFiles)
        MESSAGE_HANDLER(WM_PAINT, OnPaint)
        MESSAGE_HANDLER(WM_PRINTCLIENT, OnPrintClient)
        MESSAGE_HANDLER(WM_ERASEBKGND, OnEraseBkgnd)
        MESSAGE_HANDLER(WM_MOUSEMOVE, OnMouseMove)
        MESSAGE_HANDLER(WM_MOUSELEAVE, OnMouseLeave)
        MESSAGE_HANDLER(WM_LBUTTONDOWN, OnLButtonDown)
        MESSAGE_HANDLER(WM_LBUTTONUP, OnLButtonUp)
        MESSAGE_HANDLER(WM_CONTEXTMENU, OnContextMenu)
        MESSAGE_HANDLER(WM_ACTIVATE, OnActivate)
        MESSAGE_HANDLER(WM_SETFOCUS, OnSetFocus)
        MESSAGE_HANDLER(WM_COMMAND, OnCommand)
        MESSAGE_HANDLER(WM_CTLCOLOREDIT, OnCtlColorEdit)
        MESSAGE_HANDLER(WM_CLOSE, OnClose)
    END_MSG_MAP()
};

static CSearchBarWnd *g_pSearchBar = NULL;

VOID
SearchBar_Toggle(HWND hwndTray)
{
    if (!g_pSearchBar)
        g_pSearchBar = new CSearchBarWnd();
    if (!g_pSearchBar || (!g_pSearchBar->IsWindow() && !g_pSearchBar->Create(hwndTray, CWindow::rcDefault, NULL)))
        return;
    if (g_pSearchBar->IsShown())
        g_pSearchBar->Dismiss();
    else
        g_pSearchBar->Popup(hwndTray);
}

VOID
SearchBar_Hide(VOID)
{
    if (g_pSearchBar)
        g_pSearchBar->Hide();
}

VOID
SearchBar_Destroy(VOID)
{
    if (!g_pSearchBar)
        return;
    if (g_pSearchBar->IsWindow())
        g_pSearchBar->DestroyWindow();
    delete g_pSearchBar;
    g_pSearchBar = NULL;
}

CStartPanelView *
SearchBar_View(HWND hwnd)
{
    return g_pSearchBar && g_pSearchBar->m_hWnd == hwnd ? g_pSearchBar : NULL;
}
