/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Place, sections, pins, search and keyboard of the default Start menu, read as a screen reader does
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define COBJMACROS
#include <apitest.h>
#include <windows.h>
#include <oleacc.h>
#include <shlwapi.h>
#include <libernt/dwmframe.h>
#include <libernt/lnttheme.h>
#include <libernt/startpins.h>
#include "../../../../base/shell/explorer/resource.h"

#define TWM_OPENSTARTMENU (WM_USER + 260)
#define ADVANCED_KEY L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced"
#define PANEL_CLASS L"StartMenuPanel"

typedef struct _ITEM
{
    WCHAR Name[128];
    RECT Rect;
    LONG Role;
    LONG State;
    UINT Heading;
} ITEM;

static const UINT Headings[] = { IDS_SP_PINNED, IDS_SP_RECENT, IDS_SP_ALL, IDS_SP_BEST, IDS_SM2_APPS };
static HWND Tray, Panel, Edit;
static IAccessible *Root;
static ITEM *Items;
static LONG ItemCount;
static HMODULE Explorer;

static PCWSTR
Text(UINT Id)
{
    static WCHAR Buffers[4][128];
    static UINT Next;
    PWSTR Buffer = Buffers[Next++ % _countof(Buffers)];

    if (!LoadStringW(Explorer, Id, Buffer, 128))
        Buffer[0] = UNICODE_NULL;
    return Buffer;
}

static void
SetAdvanced(PCWSTR Name, DWORD Value)
{
    ok(RegSetKeyValueW(HKEY_CURRENT_USER, ADVANCED_KEY, Name, REG_DWORD, &Value, sizeof(Value)) == ERROR_SUCCESS,
       "%ls was not stored\n", Name);
}

static void
ReadItems(void)
{
    UINT Heading = 0, i;
    LONG Child;
    VARIANT Id, Value;
    BSTR Name;

    free(Items);
    Items = NULL;
    if (IAccessible_get_accChildCount(Root, &ItemCount) != S_OK)
        ItemCount = 0;
    Items = calloc(ItemCount + 1, sizeof(*Items));
    V_VT(&Id) = VT_I4;
    for (Child = 0; Items && Child < ItemCount; Child++)
    {
        ITEM *Item = &Items[Child];

        V_I4(&Id) = Child + 1;
        Name = NULL;
        if (IAccessible_get_accName(Root, Id, &Name) == S_OK && Name)
            lstrcpynW(Item->Name, Name, _countof(Item->Name));
        SysFreeString(Name);
        VariantInit(&Value);
        if (IAccessible_get_accRole(Root, Id, &Value) == S_OK)
            Item->Role = V_I4(&Value);
        VariantInit(&Value);
        if (IAccessible_get_accState(Root, Id, &Value) == S_OK)
            Item->State = V_I4(&Value);
        IAccessible_accLocation(Root, &Item->Rect.left, &Item->Rect.top, &Item->Rect.right, &Item->Rect.bottom, Id);
        Item->Rect.right += Item->Rect.left;
        Item->Rect.bottom += Item->Rect.top;
        for (i = 0; Item->Role == ROLE_SYSTEM_STATICTEXT && i < _countof(Headings); i++)
        {
            if (!lstrcmpW(Item->Name, Text(Headings[i])))
                Heading = Headings[i];
        }
        Item->Heading = Heading;
    }
}

static LONG
FindItem(UINT Heading, LONG Role, PCWSTR Name, UINT Skip)
{
    LONG i;

    for (i = 0; i < ItemCount; i++)
    {
        if ((!Heading || Items[i].Heading == Heading) && Items[i].Role == Role && (!Name || !lstrcmpW(Items[i].Name, Name)) && !Skip--)
            return i;
    }
    return -1;
}

static LONG
FocusedItem(void)
{
    VARIANT Value;
    LONG Focus = -1;

    VariantInit(&Value);
    if (IAccessible_get_accFocus(Root, &Value) == S_OK && V_VT(&Value) == VT_I4)
        Focus = V_I4(&Value) - 1;
    VariantClear(&Value);
    return Focus;
}

static HWND
FocusWindow(void)
{
    GUITHREADINFO Info = { sizeof(Info) };

    return GetGUIThreadInfo(GetWindowThreadProcessId(Panel, NULL), &Info) ? Info.hwndFocus : NULL;
}

static BOOL
Open(void)
{
    AllowSetForegroundWindow(ASFW_ANY);
    SendMessageW(Tray, TWM_OPENSTARTMENU, 0, 0);
    Panel = FindWindowW(PANEL_CLASS, NULL);
    ok(Panel && IsWindowVisible(Panel), "The default Start menu did not open\n");
    if (!Panel || !IsWindowVisible(Panel))
        return FALSE;
    Edit = FindWindowExW(Panel, NULL, L"EDIT", NULL);
    ok(Edit != NULL, "The Start menu has no search field\n");
    if (!Root)
        ok(AccessibleObjectFromWindow(Panel, OBJID_CLIENT, &IID_IAccessible, (void **)&Root) == S_OK && Root,
           "The Start menu has no accessible object\n");
    if (!Edit || !Root)
        return FALSE;
    ReadItems();
    return TRUE;
}

static void
Close(void)
{
    SendMessageW(Panel, WM_CLOSE, 0, 0);
    ok(!IsWindowVisible(Panel), "The Start menu did not close\n");
}

static void
Press(UINT Key)
{
    HWND Focus = FocusWindow();

    SendMessageW(Focus ? Focus : Panel, WM_KEYDOWN, Key, 1);
}

static void
Activate(LONG Item)
{
    VARIANT Id;

    V_VT(&Id) = VT_I4;
    V_I4(&Id) = Item + 1;
    ok(IAccessible_accDoDefaultAction(Root, Id) == S_OK, "Item %ld cannot be activated\n", Item);
    SendMessageW(Panel, WM_NULL, 0, 0);
    ReadItems();
}

static void
WritePins(const PCWSTR *Programs, UINT Count)
{
    WCHAR Path[MAX_PATH];
    PWSTR List = StartPinsAdd(L"", L""), Next;
    UINT i;

    for (i = 0; i < Count && List; i++)
    {
        GetSystemDirectoryW(Path, _countof(Path));
        PathAppendW(Path, Programs[i]);
        Next = StartPinsAdd(List, Path);
        LocalFree(List);
        List = Next;
    }
    ok(List && StartPinsWrite(List), "The pins were not stored\n");
    LocalFree(List);
}

static void
TestPlace(void)
{
    MONITORINFO Monitor = { sizeof(Monitor) };
    RECT Window, Bar;
    HDC Screen = GetDC(NULL);
    INT Dpi = GetDeviceCaps(Screen, LOGPIXELSY), Gap = MulDiv(12, Dpi, 96), Align;

    ReleaseDC(NULL, Screen);
    GetMonitorInfoW(MonitorFromWindow(Tray, MONITOR_DEFAULTTOPRIMARY), &Monitor);
    GetWindowRect(Tray, &Bar);
    for (Align = 1; Align >= 0; Align--)
    {
        SetAdvanced(L"TaskbarAl", Align);
        if (!Open())
            return;
        GetWindowRect(Panel, &Window);
        ok(Window.bottom == Bar.top - Gap, "TaskbarAl %d: the panel ends at %ld and the taskbar starts at %ld\n", Align,
           Window.bottom, Bar.top);
        if (Align)
            ok(abs((Window.left + Window.right) - (Monitor.rcMonitor.left + Monitor.rcMonitor.right)) <= 1,
               "The panel %s is not centered on %s\n", wine_dbgstr_rect(&Window), wine_dbgstr_rect(&Monitor.rcMonitor));
        else
            ok(Window.left == Monitor.rcWork.left + Gap, "The left panel is at %s\n", wine_dbgstr_rect(&Window));
        ok(Window.top >= Monitor.rcWork.top && Window.left >= Monitor.rcWork.left && Window.right <= Monitor.rcWork.right,
           "The panel %s leaves the work area %s\n", wine_dbgstr_rect(&Window), wine_dbgstr_rect(&Monitor.rcWork));
        ok(FocusWindow() == Edit, "The search field has no keyboard focus at opening\n");
        Close();
    }
    SetAdvanced(L"TaskbarAl", 1);
}

static void
TestSections(void)
{
    static const PCWSTR Pins[] = { L"notepad.exe", L"cmd.exe" };
    LONG Pinned, All, Pin, App, User, Power, i, Unnamed = 0;
    RECT Window;

    WritePins(Pins, _countof(Pins));
    if (!Open())
        return;
    GetWindowRect(Panel, &Window);
    Pinned = FindItem(IDS_SP_PINNED, ROLE_SYSTEM_STATICTEXT, NULL, 0);
    Pin = FindItem(IDS_SP_PINNED, ROLE_SYSTEM_LISTITEM, NULL, 0);
    All = FindItem(IDS_SP_ALL, ROLE_SYSTEM_STATICTEXT, NULL, 0);
    App = FindItem(IDS_SP_ALL, ROLE_SYSTEM_LISTITEM, NULL, 0);
    Power = FindItem(0, ROLE_SYSTEM_PUSHBUTTON, Text(IDS_SP_POWER), 0);
    User = Power - 1;
    ok(Pinned >= 0 && Pin > Pinned && All > Pin && App > All && Power > App,
       "The sections are pinned %ld, pin %ld, all %ld, app %ld, power %ld\n", Pinned, Pin, All, App, Power);
    ok(FindItem(IDS_SP_RECENT, ROLE_SYSTEM_STATICTEXT, NULL, 0) < 0, "An empty Recent section is shown\n");
    ok(FindItem(IDS_SP_PINNED, ROLE_SYSTEM_LISTITEM, NULL, 1) >= 0 && FindItem(IDS_SP_PINNED, ROLE_SYSTEM_LISTITEM, NULL, 2) < 0,
       "Two pins are not shown as two items\n");
    if (Pinned >= 0 && Pin >= 0 && All >= 0 && App >= 0 && Power > 0)
    {
        ok(Items[Pinned].Rect.bottom <= Items[Pin].Rect.top && Items[Pin].Rect.bottom <= Items[All].Rect.top &&
               Items[All].Rect.bottom <= Items[App].Rect.top, "The sections are not one below the other\n");
        ok(Items[Power].Rect.bottom <= Window.bottom && Items[Power].Rect.left > Items[User].Rect.right &&
               Items[Power].Rect.top < Items[User].Rect.bottom && Items[User].Rect.top < Items[Power].Rect.bottom,
           "The user %s and the power button %s do not share the footer\n", wine_dbgstr_rect(&Items[User].Rect),
           wine_dbgstr_rect(&Items[Power].Rect));
        ok((Items[User].State & STATE_SYSTEM_HASPOPUP) && (Items[Power].State & STATE_SYSTEM_HASPOPUP),
           "The footer buttons do not announce their menus\n");
    }
    for (i = 0; i < ItemCount; i++)
        Unnamed += !Items[i].Name[0];
    ok(!Unnamed, "%ld of %ld items have no name\n", Unnamed, ItemCount);
    Close();

    WritePins(NULL, 0);
    if (!Open())
        return;
    ok(FindItem(IDS_SP_PINNED, ROLE_SYSTEM_STATICTEXT, NULL, 0) < 0, "Pinned is shown without a pin\n");
    Close();
}

static void
TestPins(void)
{
    static const PCWSTR Pins[] = { L"notepad.exe", L"cmd.exe", L"taskmgr.exe" };
    WCHAR First[128], Last[128];
    LONG Pin, Target;
    POINT From, To;
    PWSTR List;

    WritePins(Pins, _countof(Pins));
    if (!Open())
        return;
    Pin = FindItem(IDS_SP_PINNED, ROLE_SYSTEM_LISTITEM, NULL, 2);
    Target = FindItem(IDS_SP_PINNED, ROLE_SYSTEM_LISTITEM, NULL, 0);
    ok(Pin >= 0 && Target >= 0, "The pins are missing\n");
    if (Pin >= 0 && Target >= 0)
    {
        lstrcpyW(First, Items[Target].Name);
        lstrcpyW(Last, Items[Pin].Name);
        From.x = (Items[Pin].Rect.left + Items[Pin].Rect.right) / 2;
        From.y = To.y = (Items[Pin].Rect.top + Items[Pin].Rect.bottom) / 2;
        To.x = Items[Target].Rect.left + 4;
        ScreenToClient(Panel, &From);
        ScreenToClient(Panel, &To);
        SendMessageW(Panel, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(From.x, From.y));
        SendMessageW(Panel, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(To.x, To.y));
        SendMessageW(Panel, WM_LBUTTONUP, 0, MAKELPARAM(To.x, To.y));
        ok(IsWindowVisible(Panel), "Dragging a pin closed the Start menu\n");
        List = StartPinsRead();
        ok(List && StartPinsCount(List) == 3 && StrStrIW(StartPinsGet(List, 0), Pins[2]) && StrStrIW(StartPinsGet(List, 1), Pins[0]),
           "The dragged pin was not stored first\n");
        LocalFree(List);
        Close();
        if (!Open())
            return;
        Pin = FindItem(IDS_SP_PINNED, ROLE_SYSTEM_LISTITEM, NULL, 0);
        Target = FindItem(IDS_SP_PINNED, ROLE_SYSTEM_LISTITEM, NULL, 1);
        ok(Pin >= 0 && !lstrcmpW(Items[Pin].Name, Last) && Target >= 0 && !lstrcmpW(Items[Target].Name, First),
           "The order of the pins was lost when the Start menu closed\n");
    }
    Close();
}

/* Typing while a pin is dragged replaces the items under the pointer */
static void
TestDragAndType(void)
{
    static const PCWSTR Pins[] = { L"notepad.exe", L"cmd.exe", L"taskmgr.exe" };
    GUITHREADINFO Info = { sizeof(Info) };
    LONG Pin, Target;
    POINT From, To;
    PWSTR List;
    UINT Pass;

    WritePins(Pins, _countof(Pins));
    for (Pass = 0; Pass < 2; Pass++)
    {
        if (!Open())
            return;
        Pin = FindItem(IDS_SP_PINNED, ROLE_SYSTEM_LISTITEM, NULL, 2);
        Target = FindItem(IDS_SP_PINNED, ROLE_SYSTEM_LISTITEM, NULL, 0);
        ok(Pin >= 0 && Target >= 0, "The pins are missing\n");
        if (Pin < 0 || Target < 0)
            break;
        From.x = (Items[Pin].Rect.left + Items[Pin].Rect.right) / 2;
        From.y = To.y = (Items[Pin].Rect.top + Items[Pin].Rect.bottom) / 2;
        To.x = Items[Target].Rect.left + 4;
        ScreenToClient(Panel, &From);
        ScreenToClient(Panel, &To);
        SendMessageW(Panel, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(From.x, From.y));
        SendMessageW(Panel, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(To.x, To.y));
        ok(GetGUIThreadInfo(GetWindowThreadProcessId(Panel, NULL), &Info) && Info.hwndCapture == Panel, "The drag did not start\n");
        SendMessageW(Edit, WM_CHAR, L'n', 1);
        if (Pass)
            SendMessageW(Edit, WM_SETTEXT, 0, (LPARAM)L"");
        ok(GetGUIThreadInfo(GetWindowThreadProcessId(Panel, NULL), &Info) && !Info.hwndCapture, "Pass %u: typing left the drag on\n", Pass);
        SendMessageW(Panel, WM_LBUTTONUP, 0, MAKELPARAM(To.x, To.y));
        ok(IsWindow(Panel) && IsWindowVisible(Panel), "Pass %u: the Start menu is gone after the drop\n", Pass);
        if (!IsWindow(Panel))
            return;
        List = StartPinsRead();
        ok(List && StartPinsCount(List) == 3 && StrStrIW(StartPinsGet(List, 0), Pins[0]) && StrStrIW(StartPinsGet(List, 2), Pins[2]),
           "Pass %u: a drag that typing ended moved a pin\n", Pass);
        LocalFree(List);
        Close();
    }
}

/* Both messages were posted for a panel that has changed since */
static void
TestLateMessages(void)
{
    LONG Letter;

    if (!Open())
        return;
    SendMessageW(Panel, WM_TIMER, 1, 0);
    ok(IsWindowVisible(Panel), "The end of an earlier closing hid the open Start menu\n");
    if (!IsWindowVisible(Panel) && !Open())
        return;
    Letter = FindItem(IDS_SP_ALL, ROLE_SYSTEM_PUSHBUTTON, NULL, 0);
    ok(Letter >= 0, "All has no letter\n");
    SendMessageW(Panel, WM_APP + 60, Letter, 0);
    ReadItems();
    ok(FindItem(IDS_SP_ALL, ROLE_SYSTEM_STATICTEXT, NULL, 0) >= 0, "An action for an earlier layout was carried out\n");
    Close();
}

static void
TestShowAll(void)
{
    static const PCWSTR Pins[] = { L"notepad.exe", L"cmd.exe", L"taskmgr.exe", L"calc.exe", L"mspaint.exe", L"winver.exe",
                                   L"regedt32.exe", L"charmap.exe", L"msconfig.exe", L"dxdiag.exe", L"mstsc.exe", L"eventvwr.exe",
                                   L"control.exe", L"magnify.exe", L"osk.exe", L"cleanmgr.exe", L"rundll32.exe", L"regsvr32.exe",
                                   L"ping.exe", L"net.exe" };
    LONG More;
    UINT Before = 0, After = 0;

    WritePins(Pins, _countof(Pins));
    if (!Open())
        return;
    More = FindItem(IDS_SP_PINNED, ROLE_SYSTEM_PUSHBUTTON, Text(IDS_SP_SHOWALL), 0);
    while (FindItem(IDS_SP_PINNED, ROLE_SYSTEM_LISTITEM, NULL, Before) >= 0)
        Before++;
    ok(More >= 0 && Before && Before <= 16, "%u pins are shown and Show all is item %ld\n", Before, More);
    if (More >= 0)
    {
        Activate(More);
        while (FindItem(IDS_SP_PINNED, ROLE_SYSTEM_LISTITEM, NULL, After) >= 0)
            After++;
        ok(After > Before, "Show all went from %u pins to %u\n", Before, After);
        ok(FindItem(IDS_SP_PINNED, ROLE_SYSTEM_PUSHBUTTON, Text(IDS_SP_SHOWLESS), 0) >= 0, "Show less is missing\n");
    }
    Close();
}

static void
TestKeyboard(void)
{
    static const PCWSTR Pins[] = { L"notepad.exe", L"cmd.exe", L"taskmgr.exe" };
    LONG First, Letter, Power, User;
    WCHAR Typed[16] = L"";

    WritePins(Pins, _countof(Pins));
    if (!Open())
        return;
    First = FindItem(IDS_SP_PINNED, ROLE_SYSTEM_LISTITEM, NULL, 0);
    Letter = FindItem(IDS_SP_ALL, ROLE_SYSTEM_PUSHBUTTON, NULL, 0);
    Power = FindItem(0, ROLE_SYSTEM_PUSHBUTTON, Text(IDS_SP_POWER), 0);
    User = Power - 1;
    Press(VK_TAB);
    ok(FocusWindow() == Panel && FocusedItem() == First, "Tab from the search field went to item %ld instead of %ld\n", FocusedItem(), First);
    Press(VK_RIGHT);
    ok(FocusedItem() == First + 1, "Right went to item %ld\n", FocusedItem());
    Press(VK_END);
    ok(FocusedItem() == First + 2, "End went to item %ld\n", FocusedItem());
    Press(VK_LEFT);
    ok(FocusedItem() == First + 1, "Left went to item %ld\n", FocusedItem());
    Press(VK_TAB);
    ok(FocusedItem() == Letter, "Tab from the pins went to item %ld instead of %ld\n", FocusedItem(), Letter);
    Press(VK_DOWN);
    ok(FocusedItem() == Letter + 1, "Down in All went to item %ld instead of %ld\n", FocusedItem(), Letter + 1);
    Press(VK_TAB);
    ok(FocusedItem() == User, "Tab from All went to item %ld instead of %ld\n", FocusedItem(), User);
    Press(VK_TAB);
    ok(FocusedItem() == Power, "Tab from the user went to item %ld instead of %ld\n", FocusedItem(), Power);
    Press(VK_TAB);
    ok(FocusWindow() == Edit, "Tab from the power button did not return to the search field\n");

    Press(VK_DOWN);
    ok(FocusedItem() == First, "Down from the search field went to item %ld\n", FocusedItem());
    SendMessageW(Panel, WM_CHAR, L'w', 1);
    SendMessageW(Edit, WM_GETTEXT, _countof(Typed), (LPARAM)Typed);
    ok(FocusWindow() == Edit && !lstrcmpW(Typed, L"w"), "Typing over a pin put \"%ls\" in the search field\n", Typed);
    Press(VK_ESCAPE);
    ok(IsWindowVisible(Panel) && !GetWindowTextLengthW(Edit), "The first Escape did not clear the search only\n");
    Press(VK_ESCAPE);
    ok(!IsWindowVisible(Panel), "The second Escape did not close the Start menu\n");
    if (IsWindowVisible(Panel))
        Close();
}

static void
TestLetters(void)
{
    LONG Letter, i, Enabled = -1, Letters = 0;
    WCHAR Name[128];

    if (!Open())
        return;
    Letter = FindItem(IDS_SP_ALL, ROLE_SYSTEM_PUSHBUTTON, NULL, 0);
    ok(Letter >= 0, "All has no letter\n");
    if (Letter >= 0)
    {
        Activate(Letter);
        for (i = 0; i < ItemCount; i++)
        {
            if (Items[i].Role != ROLE_SYSTEM_PUSHBUTTON || lstrlenW(Items[i].Name) != 1)
                continue;
            Letters++;
            if (!(Items[i].State & STATE_SYSTEM_UNAVAILABLE))
                Enabled = i;
        }
        ok(Letters >= 27 && Enabled >= 0, "The index has %ld letters and the last with apps is item %ld\n", Letters, Enabled);
        if (Enabled >= 0)
        {
            lstrcpyW(Name, Items[Enabled].Name);
            Activate(Enabled);
            i = FocusedItem();
            ok(i >= 0 && !lstrcmpW(Items[i].Name, Name) && Items[i].Heading == IDS_SP_ALL && !(Items[i].State & STATE_SYSTEM_OFFSCREEN),
               "Letter %ls does not lead to its apps\n", Name);
        }
    }
    Close();
}

static void
TestSearch(void)
{
    LONG Best, Action;
    VARIANT Selection;

    if (!Open())
        return;
    SendMessageW(Edit, WM_SETTEXT, 0, (LPARAM)L"winver");
    ReadItems();
    Best = FindItem(IDS_SP_BEST, ROLE_SYSTEM_LISTITEM, NULL, 0);
    Action = FindItem(0, ROLE_SYSTEM_PUSHBUTTON, Text(IDS_SP_OPEN), 0);
    VariantInit(&Selection);
    ok(Best >= 0 && !lstrcmpiW(Items[Best].Name, L"winver"), "winver is not its own best match\n");
    ok(IAccessible_get_accSelection(Root, &Selection) == S_OK && V_VT(&Selection) == VT_I4 && V_I4(&Selection) == Best + 1,
       "The best match is not selected\n");
    ok(FocusWindow() == Edit, "The search field lost the focus to the results\n");
    ok(Action > Best && FindItem(0, ROLE_SYSTEM_PUSHBUTTON, Text(IDS_SP_RUNAS), 0) > Action &&
           FindItem(0, ROLE_SYSTEM_PUSHBUTTON, Text(IDS_SP_LOCATION), 0) > Action, "The best match offers no actions\n");
    ok(FindItem(IDS_SP_PINNED, ROLE_SYSTEM_STATICTEXT, NULL, 0) < 0 && FindItem(IDS_SP_ALL, ROLE_SYSTEM_STATICTEXT, NULL, 0) < 0,
       "The results did not replace the sections\n");
    Press(VK_TAB);
    ok(FocusedItem() == Action, "Tab from the results went to item %ld instead of %ld\n", FocusedItem(), Action);
    SendMessageW(Edit, WM_SETTEXT, 0, (LPARAM)L"qzvq no such app");
    ReadItems();
    ok(FindItem(0, ROLE_SYSTEM_LISTITEM, NULL, 0) < 0, "A search without a match shows results\n");
    SendMessageW(Edit, WM_SETTEXT, 0, (LPARAM)L"");
    ReadItems();
    ok(FindItem(IDS_SP_ALL, ROLE_SYSTEM_STATICTEXT, NULL, 0) >= 0, "Clearing the search did not bring the sections back\n");
    Close();
}

/* Counts the rows in which the place of the scroll bar differs from the background beside it */
static UINT
ScrollBarRows(void)
{
    RECT Client;
    HDC Screen = GetDC(NULL), Memory = CreateCompatibleDC(Screen);
    INT Dpi = GetDeviceCaps(Screen, LOGPIXELSY), y;
    HBITMAP Bitmap;
    HGDIOBJ Old;
    UINT Rows = 0;

    GetClientRect(Panel, &Client);
    Bitmap = CreateCompatibleBitmap(Screen, Client.right, Client.bottom);
    Old = SelectObject(Memory, Bitmap);
    ok(PrintWindow(Panel, Memory, PW_CLIENTONLY | PW_RENDERFULLCONTENT), "The Start menu could not be printed\n");
    for (y = MulDiv(70, Dpi, 96); y < Client.bottom - MulDiv(70, Dpi, 96); y++)
        Rows += GetPixel(Memory, Client.right - MulDiv(5, Dpi, 96), y) != GetPixel(Memory, Client.right - MulDiv(16, Dpi, 96), y);
    SelectObject(Memory, Old);
    DeleteObject(Bitmap);
    DeleteDC(Memory);
    ReleaseDC(NULL, Screen);
    return Rows;
}

static void
TestGlass(void)
{
    ULONG_PTR Color, Opacity;

    if (!Open())
        return;
    Color = (ULONG_PTR)GetPropW(Panel, DWM_PROP_BACKDROP_COLOR);
    Opacity = (ULONG_PTR)GetPropW(Panel, DWM_PROP_BACKDROP_OPACITY);
    ok(!Color || Opacity > 230, "Opacity %ld of the glass lets the windows behind it take the contrast of the text\n", (LONG)Opacity - 1);
    Close();
}

static void
TestScrollBar(void)
{
    UINT Rows;

    if (!Open())
        return;
    Rows = ScrollBarRows();
    ok(!Rows, "The scroll bar shows in %u rows before anything scrolls\n", Rows);
    SendMessageW(Panel, WM_MOUSEWHEEL, MAKEWPARAM(0, -WHEEL_DELTA), 0);
    Rows = ScrollBarRows();
    ok(Rows, "The scroll bar does not show while the panel scrolls\n");
    SendMessageW(Panel, WM_TIMER, 2, 0);
    Rows = ScrollBarRows();
    ok(!Rows, "The scroll bar still shows in %u rows after scrolling\n", Rows);
    Close();
}

/* A window of another thread becomes active when that thread reads its queue */
static HWND
ActiveWindow(void)
{
    MSG Msg;

    while (PeekMessageW(&Msg, NULL, 0, 0, PM_REMOVE))
        DispatchMessageW(&Msg);
    return GetForegroundWindow();
}

static void
TestFocusReturns(void)
{
    HWND Window = CreateWindowExW(0, L"STATIC", L"StartPanel test", WS_POPUP | WS_VISIBLE, 0, 0, 50, 50, NULL, NULL, NULL, NULL);

    ok(Window && SetForegroundWindow(Window), "The test window could not be activated\n");
    if (Open())
    {
        ok(GetForegroundWindow() == Panel, "The Start menu is not the active window\n");
        Press(VK_ESCAPE);
        ok(ActiveWindow() == Window, "Escape left %p active instead of %p\n", GetForegroundWindow(), Window);
    }
    if (Open())
    {
        SendMessageW(Tray, TWM_OPENSTARTMENU, 0, 0);
        ok(!IsWindowVisible(Panel) && ActiveWindow() == Window, "Closing Start with its key left %p active instead of %p\n",
           GetForegroundWindow(), Window);
    }
    DestroyWindow(Window);
}

START_TEST(StartPanel)
{
    typedef HRESULT(WINAPI * PFN_APPLY)(PCWSTR);
    typedef HRESULT(WINAPI * PFN_CLEAR)(VOID);
    static const PCWSTR Values[] = { L"TaskbarAl", L"Start_TrackDocs", L"Start_TrackProgs" };
    HMODULE Engine = LoadLibraryW(L"lnttheme.dll");
    PFN_APPLY pApply = Engine ? (PFN_APPLY)GetProcAddress(Engine, "LntThemeApplyGlobalTheme") : NULL;
    PFN_CLEAR pClear = Engine ? (PFN_CLEAR)GetProcAddress(Engine, "LntThemeClearSelection") : NULL;
    WCHAR Path[MAX_PATH], Previous[MAX_PATH] = L"";
    DWORD Size = sizeof(Previous), Saved[_countof(Values)];
    BOOL Had[_countof(Values)], Animation = TRUE;
    PWSTR Pins;
    UINT i;

    SetProcessDPIAware();
    Tray = FindWindowW(L"Shell_TrayWnd", NULL);
    GetWindowsDirectoryW(Path, _countof(Path));
    PathAppendW(Path, L"explorer.exe");
    Explorer = LoadLibraryExW(Path, NULL, LOAD_LIBRARY_AS_DATAFILE);
    if (!Tray || !Explorer || !pApply || !pClear || !FindWindowW(L"StartMenu2", NULL))
    {
        skip("Requires the LiberNT Start menu and theme engine\n");
        return;
    }
    CoInitialize(NULL);
    if (RegGetValueW(HKEY_CURRENT_USER, LNT_THEME_KEY, LNT_THEME_VALUE_GLOBAL, RRF_RT_REG_SZ, NULL, Previous, &Size) != ERROR_SUCCESS)
        Previous[0] = UNICODE_NULL;
    for (i = 0; i < _countof(Values); i++)
    {
        Size = sizeof(Saved[i]);
        Had[i] = RegGetValueW(HKEY_CURRENT_USER, ADVANCED_KEY, Values[i], RRF_RT_REG_DWORD, NULL, &Saved[i], &Size) == ERROR_SUCCESS;
        SetAdvanced(Values[i], i == 0);
    }
    Pins = StartPinsRead();
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &Animation, 0);
    SystemParametersInfoW(SPI_SETCLIENTAREAANIMATION, 0, (PVOID)FALSE, 0);
    SetCursorPos(0, 0);
    ok(pClear() == S_OK, "The default theme could not be applied\n");

    TestPlace();
    TestSections();
    TestPins();
    TestLateMessages();
    TestShowAll();
    TestKeyboard();
    TestLetters();
    TestSearch();
    TestGlass();
    TestScrollBar();
    TestFocusReturns();
    TestDragAndType();

    if (Root)
        IAccessible_Release(Root);
    free(Items);
    SystemParametersInfoW(SPI_SETCLIENTAREAANIMATION, 0, (PVOID)(ULONG_PTR)Animation, 0);
    if (Pins)
        StartPinsWrite(Pins);
    else
        RegDeleteKeyValueW(HKEY_CURRENT_USER, START_PINS_KEY, START_PINS_VALUE);
    LocalFree(Pins);
    for (i = 0; i < _countof(Values); i++)
    {
        if (Had[i])
            SetAdvanced(Values[i], Saved[i]);
        else
            RegDeleteKeyValueW(HKEY_CURRENT_USER, ADVANCED_KEY, Values[i]);
    }
    if (Previous[0])
        pApply(Previous);
    FreeLibrary(Explorer);
    CoUninitialize();
}
