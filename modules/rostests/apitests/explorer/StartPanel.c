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
#include <shlobj.h>
#include <shlwapi.h>
#include <psapi.h>
#include <tlhelp32.h>
#include <winioctl.h>
#include <tempfile.h>
#include <libernt/dwmframe.h>
#include <libernt/lnttheme.h>
#include <libernt/startpins.h>
#include <libernt/startusage.h>
#include "../../../../base/shell/explorer/resource.h"

#define TWM_OPENSTARTMENU (WM_USER + 260)
#define ADVANCED_KEY L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced"
#define PANEL_CLASS L"StartMenuPanel"
#define POLICY_KEY L"Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer"
#define CLASSES_KEY L"Software\\Classes\\"
#define FOLDERS_KEY L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\User Shell Folders"
#define START_KEY L"Software\\ReactOS\\StartMenu2"
#define TEST_KEY L"Software\\LiberNT Start test"
#define TEST_NAME L"LiberNT start test"
#define TEST_EXTENSION L".lntstart"
#define STAGE_TIMEOUT 20000
#define CYCLES 500

#ifndef FSCTL_REQUEST_BATCH_OPLOCK
#define FSCTL_REQUEST_BATCH_OPLOCK CTL_CODE(FILE_DEVICE_FILE_SYSTEM, 2, METHOD_BUFFERED, FILE_ANY_ACCESS)
#endif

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
static HWND Popup;
static UINT PopupsClosed;
static HKEY StartedKey;
static HANDLE StartedEvent;
static WCHAR StartedFile[MAX_PATH], RegistryEditor[MAX_PATH];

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


static BOOL
HasClass(HWND Window, PCWSTR Class)
{
    WCHAR Name[64];

    return GetClassNameW(Window, Name, _countof(Name)) && !lstrcmpW(Name, Class);
}

static void CALLBACK
OnMenu(HWINEVENTHOOK Hook, DWORD Event, HWND Window, LONG Object, LONG Child, DWORD Thread, DWORD Time)
{
    if (Event == EVENT_SYSTEM_MENUPOPUPSTART && Window && HasClass(Window, L"#32768"))
        Popup = Window;
    if (Event == EVENT_SYSTEM_MENUPOPUPEND)
        PopupsClosed++;
}

static BOOL
WaitForMenu(BOOL Closed)
{
    ULONGLONG End = GetTickCount64() + STAGE_TIMEOUT, Now;
    MSG Message;

    while (!(Closed ? PopupsClosed != 0 : Popup != NULL) && (Now = GetTickCount64()) < End)
    {
        MsgWaitForMultipleObjectsEx(0, NULL, (DWORD)(End - Now), QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        while (PeekMessageW(&Message, NULL, 0, 0, PM_REMOVE))
            DispatchMessageW(&Message);
    }
    return Closed ? PopupsClosed != 0 : Popup != NULL;
}

/* Opens the menu of an item and carries out the command that Key goes to first */
static BOOL
RunFromMenu(LONG Item, UINT Key)
{
    HWINEVENTHOOK Hook = SetWinEventHook(EVENT_SYSTEM_MENUPOPUPSTART, EVENT_SYSTEM_MENUPOPUPEND, NULL, OnMenu, 0, 0, WINEVENT_OUTOFCONTEXT);
    POINT Point = { (Items[Item].Rect.left + Items[Item].Rect.right) / 2, (Items[Item].Rect.top + Items[Item].Rect.bottom) / 2 };
    BOOL Done;

    Popup = NULL;
    PopupsClosed = 0;
    PostMessageW(Panel, WM_CONTEXTMENU, (WPARAM)Panel, MAKELPARAM(Point.x, Point.y));
    Done = WaitForMenu(FALSE);
    if (Done)
    {
        PostMessageW(Popup, WM_KEYDOWN, Key, 1);
        PostMessageW(Popup, WM_KEYDOWN, VK_RETURN, 1);
        Done = WaitForMenu(TRUE);
    }
    UnhookWinEvent(Hook);
    if (Done)
        SendMessageW(Panel, WM_NULL, 0, 0);
    return Done;
}

static BOOL
SaveShortcut(PCWSTR File, PCWSTR Target, PCWSTR Arguments)
{
    IShellLinkW *Link;
    IPersistFile *Persist;
    HRESULT hr = CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **)&Link);

    if (FAILED(hr))
        return FALSE;
    hr = IShellLinkW_SetPath(Link, Target);
    if (SUCCEEDED(hr) && Arguments)
        hr = IShellLinkW_SetArguments(Link, Arguments);
    if (SUCCEEDED(hr))
        hr = IShellLinkW_QueryInterface(Link, &IID_IPersistFile, (void **)&Persist);
    if (SUCCEEDED(hr))
    {
        hr = IPersistFile_Save(Persist, File, TRUE);
        IPersistFile_Release(Persist);
    }
    IShellLinkW_Release(Link);
    return SUCCEEDED(hr);
}

static BOOL
IsRecorded(PCWSTR Path)
{
    return RegGetValueW(HKEY_CURRENT_USER, START_USAGE_LINKS_KEY, Path, RRF_RT_ANY, NULL, NULL, NULL) == ERROR_SUCCESS;
}

static void
Record(PCWSTR Path)
{
    FILETIME Now;

    GetSystemTimeAsFileTime(&Now);
    ok(RegSetKeyValueW(HKEY_CURRENT_USER, START_USAGE_LINKS_KEY, Path, REG_QWORD, &Now, sizeof(Now)) == ERROR_SUCCESS,
       "%ls was not recorded\n", Path);
}

typedef struct _SAVED_VALUE
{
    LONG Error;
    DWORD Type, Size;
    BYTE Data[1024];
} SAVED_VALUE;

static void
SaveValue(PCWSTR Key, PCWSTR Name, SAVED_VALUE *Value)
{
    Value->Size = sizeof(Value->Data);
    Value->Error = RegGetValueW(HKEY_CURRENT_USER, Key, Name, RRF_RT_ANY | RRF_NOEXPAND, &Value->Type, Value->Data, &Value->Size);
    ok(Value->Error == ERROR_SUCCESS || Value->Error == ERROR_FILE_NOT_FOUND, "%ls cannot be saved, error %ld\n", Name, Value->Error);
}

static void
RestoreValue(PCWSTR Key, PCWSTR Name, const SAVED_VALUE *Value)
{
    if (Value->Error == ERROR_SUCCESS)
        RegSetKeyValueW(HKEY_CURRENT_USER, Key, Name, Value->Type, Value->Data, Value->Size);
    else if (Value->Error == ERROR_FILE_NOT_FOUND)
        RegDeleteKeyValueW(HKEY_CURRENT_USER, Key, Name);
}

static void
SetText(PCWSTR Key, PCWSTR Text)
{
    ok(RegSetKeyValueW(HKEY_CURRENT_USER, Key, NULL, REG_SZ, Text, (lstrlenW(Text) + 1) * sizeof(WCHAR)) == ERROR_SUCCESS,
       "%ls was not stored\n", Key);
}

/* The registry editor shows no window for a file it is told to import, so it leaves the focus alone, and the value it writes
   tells the test that it ran */
static void
MakeStartedFile(void)
{
    static const char Text[] = "REGEDIT4\r\n\r\n[HKEY_CURRENT_USER\\Software\\LiberNT Start test]\r\n\"Started\"=dword:00000001\r\n";
    HANDLE File;
    DWORD Size;

    GetWindowsDirectoryW(RegistryEditor, _countof(RegistryEditor));
    PathAppendW(RegistryEditor, L"regedit.exe");
    GetTempPathW(_countof(StartedFile), StartedFile);
    PathAppendW(StartedFile, TEST_NAME TEST_EXTENSION);
    File = CreateFileW(StartedFile, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    ok(File != INVALID_HANDLE_VALUE && WriteFile(File, Text, sizeof(Text) - 1, &Size, NULL), "The document could not be made, error %lu\n", GetLastError());
    CloseHandle(File);
    StartedEvent = CreateEventW(NULL, FALSE, FALSE, NULL);
    ok(RegCreateKeyExW(HKEY_CURRENT_USER, TEST_KEY, 0, NULL, 0, KEY_NOTIFY, NULL, &StartedKey, NULL) == ERROR_SUCCESS, "The key could not be made\n");
}

static void
RemoveStartedFile(void)
{
    RegCloseKey(StartedKey);
    CloseHandle(StartedEvent);
    SHDeleteKeyW(HKEY_CURRENT_USER, TEST_KEY);
    DeleteFileW(StartedFile);
}

static void
ExpectStart(void)
{
    RegDeleteKeyValueW(HKEY_CURRENT_USER, TEST_KEY, L"Started");
    RegNotifyChangeKeyValue(StartedKey, FALSE, REG_NOTIFY_CHANGE_LAST_SET, StartedEvent, TRUE);
}

static BOOL
WaitForStart(void)
{
    BOOL Started = WaitForSingleObject(StartedEvent, STAGE_TIMEOUT) == WAIT_OBJECT_0;

    SendMessageW(Panel, WM_NULL, 0, 0);
    return Started;
}

static void
AddDocumentType(void)
{
    WCHAR Command[MAX_PATH + 16];

    wsprintfW(Command, L"\"%s\" /s \"%%1\"", RegistryEditor);
    SetText(CLASSES_KEY TEST_EXTENSION, TEST_NAME);
    SetText(CLASSES_KEY TEST_NAME L"\\shell\\open\\command", Command);
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST | SHCNF_FLUSH, NULL, NULL);
}

static void
RemoveDocumentType(void)
{
    SHDeleteKeyW(HKEY_CURRENT_USER, CLASSES_KEY TEST_EXTENSION);
    SHDeleteKeyW(HKEY_CURRENT_USER, CLASSES_KEY TEST_NAME);
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, NULL, NULL);
}

static void
TestDocuments(PCWSTR Recent)
{
    WCHAR Link[MAX_PATH];
    UINT Pass;
    LONG Item;

    PathCombineW(Link, Recent, TEST_NAME L".lnk");
    ok(SaveShortcut(Link, StartedFile, NULL), "The recent document could not be made\n");
    for (Pass = 0; Pass < 2; Pass++)
    {
        if (!Open())
            break;
        Item = FindItem(IDS_SP_RECENT, ROLE_SYSTEM_LISTITEM, TEST_NAME, 0);
        ok(Item >= 0, "The recent document is not in Recent\n");
        if (Item < 0)
        {
            Close();
            break;
        }
        ExpectStart();
        if (Pass)
            ok(RunFromMenu(Item, VK_DOWN), "The menu of the document did not open and close\n");
        else
            Activate(Item);
        ok(WaitForStart(), "Pass %u: the document was not opened\n", Pass);
        ok(!IsWindowVisible(Panel), "Pass %u: opening a document left Start open\n", Pass);
        if (IsWindowVisible(Panel))
            Close();
        ok(!IsRecorded(Link), "Pass %u: the document was recorded as a program\n", Pass);
    }

    Record(Link);
    if (Open())
    {
        Item = FindItem(IDS_SP_RECENT, ROLE_SYSTEM_LISTITEM, TEST_NAME, 0);
        ok(Item >= 0 && RunFromMenu(Item, VK_UP), "The document could not be removed\n");
        ReadItems();
        ok(FindItem(IDS_SP_RECENT, ROLE_SYSTEM_LISTITEM, TEST_NAME, 0) < 0 && !PathFileExistsW(Link), "The removed document is still in Recent\n");
        ok(!IsRecorded(Link), "Removing the document left its record\n");
        Close();
    }

    DeleteFileW(Link);
}

/* What is in Programs is not always a program. Looks at a new item, one that is started and one with a record of before */
static void
TestDocumentsInPrograms(PCWSTR App)
{
    static const PCWSTR Names[] = { TEST_NAME L" letter.lnk", TEST_NAME L" page.url", TEST_NAME L" folder.lnk",
                                     TEST_NAME L" quoted.url" };
    WCHAR Path[MAX_PATH], Folder[MAX_PATH], Name[MAX_PATH];
    CHAR Text[MAX_PATH + 64];
    FILETIME Later;
    ULARGE_INTEGER Time;
    SAVED_VALUE Since, Added;
    HANDLE File;
    DWORD Size;
    LONG Item;
    UINT i;

    GetTempPathW(_countof(Folder), Folder);
    SaveValue(START_KEY, L"RecentlyAddedSince", &Since);
    SaveValue(START_KEY, L"RecentlyAdded", &Added);
    GetSystemTimeAsFileTime(&Later);
    Time.LowPart = Later.dwLowDateTime;
    Time.HighPart = Later.dwHighDateTime;
    Time.QuadPart -= 600000000;
    ok(RegSetKeyValueW(HKEY_CURRENT_USER, START_KEY, L"RecentlyAddedSince", REG_QWORD, &Time, sizeof(Time)) == ERROR_SUCCESS,
       "The time was not stored\n");
    for (i = 0; i < _countof(Names); i++)
    {
        lstrcpyW(Path, App);
        PathRemoveFileSpecW(Path);
        PathAppendW(Path, Names[i]);
        if (i == 1 || i == 3)
        {
            wsprintfA(Text, i == 1 ? "[InternetShortcut]\r\nURL=file:///%ls\r\n" : "[InternetShortcut]\r\nURL=\"file:///%ls\"\r\n",
                      StartedFile);
            File = CreateFileW(Path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
            ok(File != INVALID_HANDLE_VALUE && WriteFile(File, Text, lstrlenA(Text), &Size, NULL), "%ls could not be made\n", Names[i]);
            CloseHandle(File);
        }
        else
        {
            ok(SaveShortcut(Path, i ? Folder : StartedFile, NULL), "%ls could not be made\n", Names[i]);
        }
        lstrcpyW(Name, Names[i]);
        Name[lstrlenW(Name) + 1] = UNICODE_NULL;
        RegSetKeyValueW(HKEY_CURRENT_USER, START_KEY, L"RecentlyAdded", REG_MULTI_SZ, Name, (lstrlenW(Name) + 2) * sizeof(WCHAR));
        PathRemoveExtensionW(Name);
        RegDeleteKeyValueW(HKEY_CURRENT_USER, START_USAGE_LINKS_KEY, App);
        if (Open())
        {
            ok(!IsRecorded(Path), "%ls was recorded because it is new\n", Names[i]);
            Item = FindItem(IDS_SP_ALL, ROLE_SYSTEM_LISTITEM, Name, 0);
            ok(Item >= 0, "%ls is not in All\n", Names[i]);
            if (!i && Item >= 0)
            {
                ExpectStart();
                Activate(Item);
                ok(WaitForStart(), "The document was not opened\n");
                ok(!IsRecorded(Path), "The document was recorded when it was opened\n");
            }
            if (IsWindowVisible(Panel))
                Close();
        }
        if (!i)
            ok(IsRecorded(App), "The new program was not recorded\n");
        Record(Path);
        if (Open())
        {
            ok(FindItem(IDS_SP_RECENT, ROLE_SYSTEM_LISTITEM, Name, 0) < 0, "%ls is shown as a used program\n", Names[i]);
            Close();
        }
        RegDeleteKeyValueW(HKEY_CURRENT_USER, START_USAGE_LINKS_KEY, Path);
        DeleteFileW(Path);
    }
    RestoreValue(START_KEY, L"RecentlyAdded", &Added);
    RestoreValue(START_KEY, L"RecentlyAddedSince", &Since);
}

/* What Settings calls to clear the recent documents, besides emptying their folder */
static void
TestForget(PCWSTR Recent, PCWSTR App)
{
    static const WCHAR Missing[] = L"C:\\LiberNT start test\\missing";
    WCHAR Link[MAX_PATH], Document[MAX_PATH];
    SAVED_VALUE Folder;
    UINT Pass;

    SaveValue(FOLDERS_KEY, L"Recent", &Folder);
    for (Pass = 0; Pass < 2; Pass++)
    {
        PathCombineW(Link, Pass ? Missing : Recent, L"report.docx.lnk");
        PathCombineW(Document, Recent, L"..\\report.docx");
        Record(Link);
        Record(Document);
        Record(App);
        if (Pass)
            ok(RegSetKeyValueW(HKEY_CURRENT_USER, FOLDERS_KEY, L"Recent", REG_EXPAND_SZ, Missing, sizeof(Missing)) == ERROR_SUCCESS,
               "The folder was not stored\n");
        StartUsageForgetDocuments();
        ok(!IsRecorded(Link), "Pass %u: a record of a recent document is left\n", Pass);
        ok(!IsRecorded(Document), "Pass %u: a record of a pinned document is left\n", Pass);
        ok(IsRecorded(App), "Pass %u: the record of a program is gone\n", Pass);
        RegDeleteKeyValueW(HKEY_CURRENT_USER, START_USAGE_LINKS_KEY, Link);
        RegDeleteKeyValueW(HKEY_CURRENT_USER, START_USAGE_LINKS_KEY, Document);
    }
    RestoreValue(FOLDERS_KEY, L"Recent", &Folder);
}

static void
TestPolicies(PCWSTR Recent, PCWSTR App)
{
    static const struct
    {
        PCWSTR Name;
        BOOL Documents, Programs;
    } Policies[] =
    {
        { NULL, TRUE, TRUE },
        { L"NoRecentDocsHistory", FALSE, TRUE },
        { L"NoRecentDocsMenu", FALSE, TRUE },
        { L"NoStartMenuMFUprogramsList", TRUE, FALSE },
        { L"NoInstrumentation", FALSE, FALSE },
    };
    SAVED_VALUE Before[_countof(Policies)];
    WCHAR Link[MAX_PATH];
    DWORD Value = 1;
    LONG Item;
    UINT i;

    for (i = 1; i < _countof(Policies); i++)
    {
        SaveValue(POLICY_KEY, Policies[i].Name, &Before[i]);
        RegDeleteKeyValueW(HKEY_CURRENT_USER, POLICY_KEY, Policies[i].Name);
    }
    PathCombineW(Link, Recent, TEST_NAME L" document.lnk");
    ok(SaveShortcut(Link, App, NULL), "The recent document could not be made\n");
    for (i = 0; i < _countof(Policies); i++)
    {
        Record(App);
        if (Policies[i].Name)
            ok(RegSetKeyValueW(HKEY_CURRENT_USER, POLICY_KEY, Policies[i].Name, REG_DWORD, &Value, sizeof(Value)) == ERROR_SUCCESS,
               "%ls was not stored\n", Policies[i].Name);
        if (Open())
        {
            Item = FindItem(IDS_SP_RECENT, ROLE_SYSTEM_LISTITEM, TEST_NAME L" document", 0);
            ok((Item >= 0) == Policies[i].Documents, "%ls: the recent document is item %ld\n", Policies[i].Name, Item);
            Item = FindItem(IDS_SP_RECENT, ROLE_SYSTEM_LISTITEM, TEST_NAME, 0);
            ok((Item >= 0) == Policies[i].Programs, "%ls: the used program is item %ld\n", Policies[i].Name, Item);
            Item = FindItem(IDS_SP_ALL, ROLE_SYSTEM_LISTITEM, TEST_NAME, 0);
            ok(Item >= 0, "%ls: the program is not in All\n", Policies[i].Name);
            RegDeleteKeyValueW(HKEY_CURRENT_USER, START_USAGE_LINKS_KEY, App);
            if (Item >= 0)
            {
                ExpectStart();
                Activate(Item);
                ok(WaitForStart(), "%ls: the program was not started\n", Policies[i].Name);
            }
            else
            {
                Close();
            }
            ok(IsRecorded(App) == (!Policies[i].Name || lstrcmpW(Policies[i].Name, L"NoInstrumentation")), "%ls: starting the program was%s recorded\n",
               Policies[i].Name, IsRecorded(App) ? "" : " not");
        }
        if (Policies[i].Name)
            RegDeleteKeyValueW(HKEY_CURRENT_USER, POLICY_KEY, Policies[i].Name);
    }
    for (i = 1; i < _countof(Policies); i++)
        RestoreValue(POLICY_KEY, Policies[i].Name, &Before[i]);
    DeleteFileW(Link);
}

/* The policies of the user are as before, those that were not set included */
static void
TestPoliciesKept(PCWSTR Recent, PCWSTR App)
{
    static const PCWSTR Names[] = { L"NoRecentDocsMenu", L"NoInstrumentation" };
    SAVED_VALUE Before[_countof(Names)], After;
    DWORD Zero = 0;
    UINT i;

    for (i = 0; i < _countof(Names); i++)
        SaveValue(POLICY_KEY, Names[i], &Before[i]);
    RegSetKeyValueW(HKEY_CURRENT_USER, POLICY_KEY, Names[0], REG_BINARY, &Zero, sizeof(Zero));
    RegDeleteKeyValueW(HKEY_CURRENT_USER, POLICY_KEY, Names[1]);
    TestPolicies(Recent, App);
    SaveValue(POLICY_KEY, Names[0], &After);
    ok(After.Error == ERROR_SUCCESS && After.Type == REG_BINARY && After.Size == sizeof(Zero) && !memcmp(After.Data, &Zero, sizeof(Zero)),
       "The test changed a policy of the user\n");
    SaveValue(POLICY_KEY, Names[1], &After);
    ok(After.Error == ERROR_FILE_NOT_FOUND, "The test left a policy behind\n");
    for (i = 0; i < _countof(Names); i++)
        RestoreValue(POLICY_KEY, Names[i], &Before[i]);
}

static void CALLBACK
OnShow(HWINEVENTHOOK Hook, DWORD Event, HWND Window, LONG Object, LONG Child, DWORD Thread, DWORD Time)
{
    if (Object == (Event == EVENT_OBJECT_REORDER ? OBJID_CLIENT : OBJID_WINDOW) && Window && Window == Panel)
        Popup = Window;
}

/* The taskbar takes messages that were posted in their order, so when Start opens it has seen the window made before */
static void
ShowWindowToTaskbar(void)
{
    HWINEVENTHOOK Hook = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_SHOW, NULL, OnShow, 0, 0, WINEVENT_OUTOFCONTEXT);
    HWND Window = CreateWindowExW(WS_EX_APPWINDOW, L"STATIC", TEST_NAME, WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 200, 100, NULL, NULL, NULL, NULL);

    ok(Window != NULL, "The window could not be made\n");
    SetForegroundWindow(Window);
    AllowSetForegroundWindow(ASFW_ANY);
    Popup = NULL;
    PostMessageW(Tray, TWM_OPENSTARTMENU, 0, 0);
    ok(WaitForMenu(FALSE), "Start did not open\n");
    UnhookWinEvent(Hook);
    Close();
    DestroyWindow(Window);
}

static BOOL
IsProgramRecorded(PCWSTR Path)
{
    return RegGetValueW(HKEY_CURRENT_USER, START_USAGE_PROGRAMS_KEY, Path, RRF_RT_ANY, NULL, NULL, NULL) == ERROR_SUCCESS;
}

/* Start_TrackProgs decides whether anything is written, for what Start starts and for the windows of other programs */
static void
TestTracking(PCWSTR App)
{
    WCHAR Program[MAX_PATH];
    SAVED_VALUE Before;
    DWORD Tracks;
    LONG Item;

    GetModuleFileNameW(NULL, Program, _countof(Program));
    SaveValue(START_USAGE_PROGRAMS_KEY, Program, &Before);
    for (Tracks = 2; Tracks-- > 0;)
    {
        SetAdvanced(L"Start_TrackProgs", Tracks);
        RegDeleteKeyValueW(HKEY_CURRENT_USER, START_USAGE_LINKS_KEY, App);
        RegDeleteKeyValueW(HKEY_CURRENT_USER, START_USAGE_PROGRAMS_KEY, Program);
        if (!Open())
            break;
        Item = FindItem(IDS_SP_ALL, ROLE_SYSTEM_LISTITEM, TEST_NAME, 0);
        ok(Item >= 0, "The program is not in All\n");
        RegDeleteKeyValueW(HKEY_CURRENT_USER, START_USAGE_LINKS_KEY, App);
        if (Item >= 0)
        {
            ExpectStart();
            Activate(Item);
            ok(WaitForStart(), "The program was not started\n");
        }
        ok(IsRecorded(App) == (BOOL)Tracks, "Start_TrackProgs %lu: the started program was%s recorded\n", Tracks, IsRecorded(App) ? "" : " not");
        ShowWindowToTaskbar();
        ok(IsProgramRecorded(Program) == (BOOL)Tracks, "Start_TrackProgs %lu: the program of a new window was%s recorded\n", Tracks,
           IsProgramRecorded(Program) ? "" : " not");
    }
    SetAdvanced(L"Start_TrackProgs", 1);
    RestoreValue(START_USAGE_PROGRAMS_KEY, Program, &Before);
}

/* A drive whose target names a redirector passes for the network. An oplock on its file holds up whoever opens it, as a server
   that does not answer does */
static WCHAR ServerFolder[MAX_PATH], ServerDrive[] = L"?:", ServerTarget[MAX_PATH + 8];

typedef struct _SILENCE
{
    HANDLE File;
    OVERLAPPED Lock;
} SILENCE;

static BOOL
MakeServer(void)
{
    DWORD Drives = GetLogicalDrives(), Letter = 25;

    while (Letter > 3 && (Drives & (1 << Letter)))
        Letter--;
    ServerDrive[0] = (WCHAR)(L'A' + Letter);
    /* A folder of this run alone, so every file in it may be written and deleted */
    if (!CreateTestFolder(L"LntRedirector", 32, ServerFolder))
        return FALSE;
    wsprintfW(ServerTarget, L"\\??\\%s", ServerFolder);
    if (DefineDosDeviceW(DDD_RAW_TARGET_PATH, ServerDrive, ServerTarget))
        return TRUE;
    ok(FALSE, "The drive could not be made, error %lu\n", GetLastError());
    RemoveDirectoryW(ServerFolder);
    return FALSE;
}

static void
RemoveServer(void)
{
    DefineDosDeviceW(DDD_REMOVE_DEFINITION | DDD_RAW_TARGET_PATH | DDD_EXACT_MATCH_ON_REMOVE, ServerDrive, ServerTarget);
    if (!RemoveDirectoryW(ServerFolder))
        MoveFileExW(ServerFolder, NULL, MOVEFILE_DELAY_UNTIL_REBOOT);
}

static void
ServerPaths(PCWSTR Name, PWSTR Local, PWSTR Remote)
{
    PathCombineW(Local, ServerFolder, Name);
    wsprintfW(Remote, L"%s\\%s", ServerDrive, Name);
}

static void
RemoveServerFile(PCWSTR Path)
{
    if (!DeleteFileW(Path))
        MoveFileExW(Path, NULL, MOVEFILE_DELAY_UNTIL_REBOOT);
}

static BOOL
Silence(PCWSTR Path, SILENCE *Silent)
{
    BOOL Locked;

    ZeroMemory(Silent, sizeof(*Silent));
    Silent->Lock.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    Silent->File = CreateFileW(Path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                               FILE_FLAG_OVERLAPPED, NULL);
    Locked = Silent->File != INVALID_HANDLE_VALUE &&
             !DeviceIoControl(Silent->File, FSCTL_REQUEST_BATCH_OPLOCK, NULL, 0, NULL, 0, NULL, &Silent->Lock) &&
             GetLastError() == ERROR_IO_PENDING;
    if (!Locked)
    {
        skip("The file system grants no oplock, error %lu\n", GetLastError());
        CloseHandle(Silent->File);
        CloseHandle(Silent->Lock.hEvent);
    }
    return Locked;
}

static BOOL
IsAskedFor(SILENCE *Silent)
{
    return WaitForSingleObject(Silent->Lock.hEvent, STAGE_TIMEOUT) == WAIT_OBJECT_0;
}

static void
EndSilence(SILENCE *Silent)
{
    CancelIo(Silent->File);
    WaitForSingleObject(Silent->Lock.hEvent, INFINITE);
    CloseHandle(Silent->File);
    CloseHandle(Silent->Lock.hEvent);
    SendMessageW(Tray, WM_NULL, 0, 0);
}

static BOOL
SendInTime(HWND Window, UINT Message, LPARAM Data, PCSTR What)
{
    DWORD_PTR Result;
    BOOL InTime = SendMessageTimeoutW(Window, Message, 0, Data, SMTO_NORMAL, STAGE_TIMEOUT, &Result) != 0;

    ok(InTime, "%s waits for a server that does not answer\n", What);
    return InTime;
}

static BOOL
OpenInTime(PCSTR What)
{
    AllowSetForegroundWindow(ASFW_ANY);
    if (!SendInTime(Tray, TWM_OPENSTARTMENU, 0, What))
        return FALSE;
    Panel = FindWindowW(PANEL_CLASS, NULL);
    Edit = FindWindowExW(Panel, NULL, L"EDIT", NULL);
    ReadItems();
    return TRUE;
}

static void
PinPaths(const PCWSTR *Paths, UINT Count)
{
    PWSTR Pins = StartPinsAdd(L"", L""), Next;
    UINT i;

    for (i = 0; i < Count && Pins; i++)
    {
        Next = StartPinsAdd(Pins, Paths[i]);
        LocalFree(Pins);
        Pins = Next;
    }
    ok(Pins && StartPinsWrite(Pins), "The pins were not stored\n");
    LocalFree(Pins);
}

static void
PinOnly(PCWSTR Path)
{
    PinPaths(&Path, 1);
}

/* An oplock holds up only the first who opens the file. This file keeps the thread of the remote icons busy when it is pinned
   first, so that it is not that thread which opens the others */
static BOOL
SilenceIcons(PWSTR Program, PWSTR Remote, SILENCE *Silent)
{
    static UINT Count;
    WCHAR Name[MAX_PATH];

    wsprintfW(Name, L"LntAbove%u.exe", Count++);
    ServerPaths(Name, Program, Remote);
    ok(CopyFileW(RegistryEditor, Program, FALSE), "The program could not be copied, error %lu\n", GetLastError());
    return Silence(Program, Silent);
}

static void
TestSilentProgram(PCWSTR Recent, PCWSTR Arguments)
{
    WCHAR Program[MAX_PATH], Remote[MAX_PATH], Link[MAX_PATH];
    SILENCE Silent;
    UINT Pass;
    LONG Item;

    ServerPaths(L"LntNetwork.exe", Program, Remote);
    ok(CopyFileW(RegistryEditor, Program, FALSE), "The program could not be copied, error %lu\n", GetLastError());
    PathCombineW(Link, Recent, TEST_NAME L".lnk");
    ok(SaveShortcut(Link, Remote, Arguments), "The recent document could not be made\n");
    PinOnly(Remote);
    if (Silence(Program, &Silent))
    {
        for (Pass = 0; Pass < 2; Pass++)
        {
            if (!OpenInTime("Opening Start"))
                break;
            ok(IsAskedFor(&Silent), "Pass %u: nothing looked for the icon\n", Pass);
            if (!SendInTime(Tray, WM_NULL, 0, "The taskbar"))
                break;
            Item = FindItem(IDS_SP_PINNED, ROLE_SYSTEM_LISTITEM, NULL, 0);
            ok(Item >= 0 && !lstrcmpW(Items[Item].Name, L"LntNetwork"), "Pass %u: the pinned program is not shown under the name of its file\n", Pass);
            if (!Pass && Item >= 0)
            {
                ok(RunFromMenu(Item, VK_ESCAPE), "The menu of the pinned program did not open and close\n");
                if (!SendInTime(Tray, WM_NULL, 0, "The menu of a pin"))
                    break;
            }
            Item = FindItem(IDS_SP_RECENT, ROLE_SYSTEM_LISTITEM, TEST_NAME, 0);
            ok(Item >= 0, "Pass %u: the recent file is not shown\n", Pass);
            if (Pass && Item >= 0)
                Activate(Item);
            else
                SendMessageW(Panel, WM_CLOSE, 0, 0);
            SendInTime(Tray, WM_NULL, 0, "The closed Start");
            ok(!IsWindowVisible(Panel), "Pass %u: Start did not close\n", Pass);
        }
        ExpectStart();
        EndSilence(&Silent);
        ok(WaitForStart(), "The recent file was not started when the server answered\n");
    }
    WritePins(NULL, 0);
    DeleteFileW(Link);
    RemoveServerFile(Program);
}

/* The target of a pinned shortcut is compared with those of the used programs */
static void
TestSilentShortcut(PCWSTR App)
{
    WCHAR Link[MAX_PATH], Remote[MAX_PATH];
    SILENCE Silent;

    ServerPaths(L"LntLink.lnk", Link, Remote);
    ok(SaveShortcut(Link, RegistryEditor, NULL), "The shortcut could not be made\n");
    PinOnly(Remote);
    Record(App);
    if (Silence(Link, &Silent))
    {
        if (OpenInTime("Opening Start with a pinned shortcut"))
        {
            ok(FindItem(IDS_SP_PINNED, ROLE_SYSTEM_LISTITEM, L"LntLink", 0) >= 0, "The pinned shortcut is not shown\n");
            ok(FindItem(IDS_SP_RECENT, ROLE_SYSTEM_LISTITEM, TEST_NAME, 0) >= 0, "The used program is not shown\n");
            ok(IsAskedFor(&Silent), "Nothing read the shortcut\n");
            SendInTime(Tray, WM_NULL, 0, "The taskbar with a pinned shortcut");
            SendMessageW(Panel, WM_CLOSE, 0, 0);
        }
        EndSilence(&Silent);
        if (IsWindowVisible(Panel))
            Close();
    }
    WritePins(NULL, 0);
    RemoveServerFile(Link);
}

/* A result is looked up among the installed apps, so that it can offer to uninstall it */
static void
TestSilentSearch(void)
{
    WCHAR Above[MAX_PATH], RemoteAbove[MAX_PATH], Program[MAX_PATH], Remote[MAX_PATH];
    SILENCE Icons, Silent;
    FILETIME Now;

    ServerPaths(L"LntSearched.exe", Program, Remote);
    ok(CopyFileW(RegistryEditor, Program, FALSE), "The program could not be copied, error %lu\n", GetLastError());
    GetSystemTimeAsFileTime(&Now);
    ok(RegSetKeyValueW(HKEY_CURRENT_USER, START_USAGE_PROGRAMS_KEY, Remote, REG_QWORD, &Now, sizeof(Now)) == ERROR_SUCCESS,
       "The program was not recorded\n");
    if (SilenceIcons(Above, RemoteAbove, &Icons))
    {
        PinOnly(RemoteAbove);
        if (Silence(Program, &Silent))
        {
            if (OpenInTime("Opening Start with a used program"))
            {
                ok(IsAskedFor(&Icons), "Nothing looked for the icons\n");
                if (SendInTime(Edit, WM_SETTEXT, (LPARAM)L"LntSearched", "Searching a used program"))
                {
                    ReadItems();
                    ok(FindItem(IDS_SP_BEST, ROLE_SYSTEM_LISTITEM, L"LntSearched", 0) >= 0, "The used program was not found\n");
                }
                if (SendInTime(Tray, WM_NULL, 0, "The taskbar after a search"))
                    SendMessageW(Panel, WM_CLOSE, 0, 0);
            }
            EndSilence(&Silent);
        }
        EndSilence(&Icons);
        if (IsWindowVisible(Panel))
            Close();
    }
    WritePins(NULL, 0);
    RegDeleteKeyValueW(HKEY_CURRENT_USER, START_USAGE_PROGRAMS_KEY, Remote);
    RemoveServerFile(Above);
    RemoveServerFile(Program);
}

/* The menu of a program on the server, and that of a local shortcut to it */
static void
TestSilentMenu(PCWSTR Recent)
{
    static const PCWSTR Names[] = { L"LntMenu.exe", L"LntMenuTarget.exe" };
    WCHAR Above[MAX_PATH], RemoteAbove[MAX_PATH], Program[MAX_PATH], Remote[MAX_PATH], Link[MAX_PATH], Name[MAX_PATH];
    PCWSTR Pins[] = { RemoteAbove, Remote };
    SILENCE Icons, Silent;
    LONG Item;
    UINT i;

    PathCombineW(Link, Recent, L"..\\LntMenuLink.lnk");
    for (i = 0; i < _countof(Names); i++)
    {
        ServerPaths(Names[i], Program, Remote);
        ok(CopyFileW(RegistryEditor, Program, FALSE), "The program could not be copied, error %lu\n", GetLastError());
        if (i)
        {
            ok(SaveShortcut(Link, Remote, NULL), "The shortcut could not be made\n");
            Pins[1] = Link;
        }
        lstrcpyW(Name, PathFindFileNameW(Pins[1]));
        PathRemoveExtensionW(Name);
        if (SilenceIcons(Above, RemoteAbove, &Icons))
        {
            PinPaths(Pins, _countof(Pins));
            if (Silence(Program, &Silent))
            {
                if (OpenInTime("Opening Start with a pin"))
                {
                    ok(IsAskedFor(&Icons), "Nothing looked for the icons\n");
                    Item = FindItem(IDS_SP_PINNED, ROLE_SYSTEM_LISTITEM, Name, 0);
                    ok(Item >= 0, "%ls is not shown\n", Name);
                    if (Item >= 0 && SendInTime(Tray, WM_NULL, 0, "The taskbar with a pin"))
                        ok(RunFromMenu(Item, VK_ESCAPE), "The menu of %ls waits for a server that does not answer\n", Name);
                }
                EndSilence(&Silent);
            }
            EndSilence(&Icons);
            /* A late menu is still open */
            PostMessageW(Panel, WM_CANCELMODE, 0, 0);
            if (IsWindowVisible(Panel))
                Close();
        }
        WritePins(NULL, 0);
        RemoveServerFile(Above);
        RemoveServerFile(Program);
    }
    DeleteFileW(Link);
}

/* The program is recorded when it has started, not when it was asked for */
static void
TestSilentLaunch(PCWSTR Arguments)
{
    WCHAR Program[MAX_PATH], Remote[MAX_PATH], App[MAX_PATH];
    HANDLE Changed = CreateEventW(NULL, FALSE, FALSE, NULL);
    SILENCE Silent;
    HKEY Key;
    LONG Item;

    ServerPaths(L"LntStarted.exe", Program, Remote);
    ok(CopyFileW(RegistryEditor, Program, FALSE), "The program could not be copied, error %lu\n", GetLastError());
    SHGetFolderPathW(NULL, CSIDL_PROGRAMS, NULL, SHGFP_TYPE_CURRENT, App);
    PathAppendW(App, TEST_NAME L" remote.lnk");
    ok(SaveShortcut(App, Remote, Arguments), "The app could not be made\n");
    ok(RegCreateKeyExW(HKEY_CURRENT_USER, START_USAGE_LINKS_KEY, 0, NULL, 0, KEY_NOTIFY, NULL, &Key, NULL) == ERROR_SUCCESS,
       "The records cannot be watched\n");
    if (Silence(Program, &Silent))
    {
        if (OpenInTime("Opening Start with a remote program"))
        {
            Item = FindItem(IDS_SP_ALL, ROLE_SYSTEM_LISTITEM, TEST_NAME L" remote", 0);
            ok(Item >= 0, "The remote program is not in All\n");
            RegDeleteKeyValueW(HKEY_CURRENT_USER, START_USAGE_LINKS_KEY, App);
            if (Item >= 0)
                Activate(Item);
            else
                Close();
            SendInTime(Tray, WM_NULL, 0, "The taskbar after a launch");
            ok(!IsRecorded(App), "The program was recorded before it started\n");
        }
        ExpectStart();
        RegNotifyChangeKeyValue(Key, FALSE, REG_NOTIFY_CHANGE_LAST_SET, Changed, TRUE);
        EndSilence(&Silent);
        ok(WaitForStart(), "The program was not started when the server answered\n");
        ok(IsRecorded(App) || WaitForSingleObject(Changed, STAGE_TIMEOUT) == WAIT_OBJECT_0, "Nothing was recorded\n");
        ok(IsRecorded(App), "The started program was not recorded\n");
    }
    RegCloseKey(Key);
    CloseHandle(Changed);
    RegDeleteKeyValueW(HKEY_CURRENT_USER, START_USAGE_LINKS_KEY, App);
    DeleteFileW(App);
    RemoveServerFile(Program);
}

static UINT
CountThreads(DWORD ProcessId)
{
    HANDLE Snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    THREADENTRY32 Thread = { sizeof(Thread) };
    UINT Count = 0;
    BOOL More;

    for (More = Thread32First(Snapshot, &Thread); More; More = Thread32Next(Snapshot, &Thread))
        Count += Thread.th32OwnerProcessID == ProcessId;
    CloseHandle(Snapshot);
    return Count;
}

/* Each program has a file of its own, since only the first who opens a file is held up. Nothing is left to start when the
   server answers */
static void
TestSilentLaunches(void)
{
    enum { PINS = 32, LIMIT = 16 };
    static WCHAR Programs[PINS][MAX_PATH], Remotes[PINS + 1][MAX_PATH];
    static SILENCE Silent[PINS];
    WCHAR Above[MAX_PATH], Name[MAX_PATH];
    PCWSTR Pins[PINS + 1];
    DWORD ProcessId, Size;
    SILENCE Icons;
    HANDLE File;
    UINT Before = 0, After, Silenced = 0, i;
    LONG Item;

    if (!SilenceIcons(Above, Remotes[PINS], &Icons))
        return;
    Pins[0] = Remotes[PINS];
    for (i = 0; i < PINS; i++)
    {
        wsprintfW(Name, L"LntPinned%u.exe", i);
        ServerPaths(Name, Programs[i], Remotes[i]);
        Pins[i + 1] = Remotes[i];
        File = CreateFileW(Programs[i], GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
        ok(File != INVALID_HANDLE_VALUE && WriteFile(File, "none", 4, &Size, NULL), "Program %u could not be made\n", i);
        CloseHandle(File);
        if (Silenced == i && Silence(Programs[i], &Silent[i]))
            Silenced++;
    }
    PinPaths(Pins, _countof(Pins));
    GetWindowThreadProcessId(Tray, &ProcessId);
    for (i = 0; i < Silenced; i++)
    {
        if (!OpenInTime("Opening Start after launches"))
            break;
        Item = FindItem(IDS_SP_PINNED, ROLE_SYSTEM_PUSHBUTTON, Text(IDS_SP_SHOWALL), 0);
        if (Item >= 0)
            Activate(Item);
        if (!i)
        {
            ok(IsAskedFor(&Icons), "Nothing looked for the icons\n");
            Before = CountThreads(ProcessId);
        }
        wsprintfW(Name, L"LntPinned%u", i);
        Item = FindItem(IDS_SP_PINNED, ROLE_SYSTEM_LISTITEM, Name, 0);
        ok(Item >= 0, "Pin %u is missing\n", i);
        if (Item >= 0)
            Activate(Item);
        else
            Close();
    }
    After = CountThreads(ProcessId);
    ok(i == PINS && After < Before + LIMIT, "%u launches took Explorer from %u to %u threads\n", i, Before, After);
    for (i = 0; i < Silenced; i++)
        EndSilence(&Silent[i]);
    EndSilence(&Icons);
    WritePins(NULL, 0);
    RemoveServerFile(Above);
    for (i = 0; i < PINS; i++)
        RemoveServerFile(Programs[i]);
}

/* A roaming profile has the folder of the programs on a server */
static void
TestSilentPrograms(void)
{
    WCHAR Link[MAX_PATH], Remote[MAX_PATH], Folder[MAX_PATH];
    HWINEVENTHOOK Hook = SetWinEventHook(EVENT_OBJECT_REORDER, EVENT_OBJECT_REORDER, NULL, OnShow, 0, 0, WINEVENT_OUTOFCONTEXT);
    SAVED_VALUE Programs;
    SILENCE Silent;

    ServerPaths(L"LntRemote.lnk", Link, Remote);
    ok(SaveShortcut(Link, RegistryEditor, NULL), "The shortcut could not be made\n");
    SaveValue(FOLDERS_KEY, L"Programs", &Programs);
    wsprintfW(Folder, L"%s\\.", ServerDrive);
    if (Silence(Link, &Silent))
    {
        ok(RegSetKeyValueW(HKEY_CURRENT_USER, FOLDERS_KEY, L"Programs", REG_EXPAND_SZ, Folder, (lstrlenW(Folder) + 1) * sizeof(WCHAR)) ==
               ERROR_SUCCESS, "The folder was not stored\n");
        Popup = NULL;
        if (OpenInTime("Opening Start with remote programs"))
        {
            ok(IsAskedFor(&Silent), "Nothing read the folder\n");
            ok(FindItem(IDS_SP_ALL, ROLE_SYSTEM_STATICTEXT, NULL, 0) >= 0, "The programs of the computer are not shown\n");
            SendInTime(Tray, WM_NULL, 0, "The taskbar with remote programs");
        }
        EndSilence(&Silent);
        if (IsWindowVisible(Panel))
        {
            ReadItems();
            ok(FindItem(IDS_SP_ALL, ROLE_SYSTEM_LISTITEM, L"LntRemote", 0) >= 0 || WaitForMenu(FALSE), "Start did not show the answer\n");
            ReadItems();
            ok(FindItem(IDS_SP_ALL, ROLE_SYSTEM_LISTITEM, L"LntRemote", 0) >= 0, "The remote program is not in All\n");
            Close();
        }
        RestoreValue(FOLDERS_KEY, L"Programs", &Programs);
    }
    UnhookWinEvent(Hook);
    RegDeleteKeyValueW(HKEY_CURRENT_USER, START_USAGE_LINKS_KEY, Remote);
    PathCombineW(Remote, Folder, L"LntRemote.lnk");
    RegDeleteKeyValueW(HKEY_CURRENT_USER, START_USAGE_LINKS_KEY, Remote);
    wsprintfW(Remote, L"%s\\LntRemote.lnk", Folder);
    RegDeleteKeyValueW(HKEY_CURRENT_USER, START_USAGE_LINKS_KEY, Remote);
    RemoveServerFile(Link);
}

/* A local folder of programs with a link to the server in it */
static void
TestSilentSubfolder(void)
{
    WCHAR Link[MAX_PATH], Remote[MAX_PATH], Folder[MAX_PATH], Root[] = L"?:\\";
    HWINEVENTHOOK Hook;
    SILENCE Silent;

    SHGetFolderPathW(NULL, CSIDL_PROGRAMS, NULL, SHGFP_TYPE_CURRENT, Folder);
    PathAppendW(Folder, L"LntSubfolder");
    Root[0] = ServerDrive[0];
    if (!CreateSymbolicLinkW(Folder, Root, SYMBOLIC_LINK_FLAG_DIRECTORY))
    {
        skip("The file system makes no symbolic links, error %lu\n", GetLastError());
        return;
    }
    ServerPaths(L"LntBelow.lnk", Link, Remote);
    ok(SaveShortcut(Link, RegistryEditor, NULL), "The shortcut could not be made\n");
    Hook = SetWinEventHook(EVENT_OBJECT_REORDER, EVENT_OBJECT_REORDER, NULL, OnShow, 0, 0, WINEVENT_OUTOFCONTEXT);
    if (Silence(Link, &Silent))
    {
        Popup = NULL;
        if (OpenInTime("Opening Start with a link to a server"))
        {
            ok(IsAskedFor(&Silent), "Nothing read the folder behind the link\n");
            ok(FindItem(IDS_SP_ALL, ROLE_SYSTEM_LISTITEM, L"LntBelow", 0) < 0, "The taskbar listed the folder of the server itself\n");
            SendInTime(Tray, WM_NULL, 0, "The taskbar with a link to a server");
        }
        EndSilence(&Silent);
        if (IsWindowVisible(Panel))
        {
            ReadItems();
            ok(FindItem(IDS_SP_ALL, ROLE_SYSTEM_LISTITEM, L"LntBelow", 0) >= 0 || WaitForMenu(FALSE), "Start did not show the answer\n");
            ReadItems();
            ok(FindItem(IDS_SP_ALL, ROLE_SYSTEM_LISTITEM, L"LntBelow", 0) >= 0, "The program behind the link is not in All\n");
            Close();
        }
    }
    UnhookWinEvent(Hook);
    PathCombineW(Remote, Folder, L"LntBelow.lnk");
    RegDeleteKeyValueW(HKEY_CURRENT_USER, START_USAGE_LINKS_KEY, Remote);
    ok(RemoveDirectoryW(Folder), "The link could not be removed, error %lu\n", GetLastError());
    RemoveServerFile(Link);
}

/* The last folder of the tree is on the server. Its menu must come without a look at it */
static void
TestSilentFolder(HWND Menu)
{
    HWINEVENTHOOK Hook;
    HDC Screen = GetDC(NULL);
    INT Dpi = GetDeviceCaps(Screen, LOGPIXELSY), y;
    GUITHREADINFO Info = { sizeof(Info) };
    HMENU Commands;
    RECT Client;
    POINT Point;

    ReleaseDC(NULL, Screen);
    GetClientRect(Menu, &Client);
#define SCALE(Value) MulDiv(Value, Dpi, 96)
    /* The button that shows all programs is at the right of the first line */
    Point.x = Client.right - SCALE(56);
    Point.y = SCALE(82);
    SendMessageW(Menu, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(Point.x, Point.y));
    SendMessageW(Menu, WM_LBUTTONUP, 0, MAKELPARAM(Point.x, Point.y));
    SendMessageW(Menu, WM_MOUSEWHEEL, MAKEWPARAM(0, -WHEEL_DELTA * 200), 0);

    Hook = SetWinEventHook(EVENT_SYSTEM_MENUPOPUPSTART, EVENT_SYSTEM_MENUPOPUPEND, NULL, OnMenu, 0, 0, WINEVENT_OUTOFCONTEXT);
    Popup = NULL;
    PopupsClosed = 0;
    for (y = Client.bottom - SCALE(90); y > SCALE(110); y -= SCALE(20))
    {
        Point.x = Client.right / 2;
        Point.y = y;
        ClientToScreen(Menu, &Point);
        SendNotifyMessageW(Menu, WM_CONTEXTMENU, (WPARAM)Menu, MAKELPARAM(Point.x, Point.y));
        if (!SendInTime(Menu, WM_NULL, 0, "The menu of a folder"))
            break;
        GetGUIThreadInfo(GetWindowThreadProcessId(Menu, NULL), &Info);
        if (Info.flags & GUI_INMENUMODE)
            break;
    }
#undef SCALE
    ok((Info.flags & GUI_INMENUMODE) && WaitForMenu(FALSE), "The menu of the folder did not open\n");
    if (Popup)
    {
        Commands = (HMENU)SendMessageW(Popup, MN_GETHMENU, 0, 0);
        ok(GetMenuItemCount(Commands) == 1 && GetMenuItemID(Commands, 0) == 0x7006,
           "The menu of a folder on the server has %d commands, the first is %#x\n", GetMenuItemCount(Commands), GetMenuItemID(Commands, 0));
        PostMessageW(Popup, WM_KEYDOWN, VK_ESCAPE, 1);
        ok(WaitForMenu(TRUE), "The menu of the folder did not close\n");
    }
    UnhookWinEvent(Hook);
}

/* The launcher of the themes that do not have the panel. The first shortcut keeps the thread that reads the remote ones busy,
   so only one who does not leave the second to that thread is held up by it */
static void
TestSilentLauncher(void)
{
    typedef HRESULT(WINAPI * PFN_APPLY)(PCWSTR);
    typedef HRESULT(WINAPI * PFN_CLEAR)(VOID);
    HMODULE Engine = GetModuleHandleW(L"lnttheme.dll");
    PFN_APPLY pApply = (PFN_APPLY)GetProcAddress(Engine, "LntThemeApplyGlobalTheme");
    PFN_CLEAR pClear = (PFN_CLEAR)GetProcAddress(Engine, "LntThemeClearSelection");
    WCHAR Links[2][MAX_PATH], Remotes[2][MAX_PATH], Real[MAX_PATH], Folder[MAX_PATH], Root[MAX_PATH];
    PCWSTR Pins[] = { Remotes[0], Remotes[1] };
    SILENCE Silent[2];
    UINT Silenced = 0, i;
    BOOL Linked;
    HWND Menu;

    if (!pApply || pApply(L"org.libernt.earzu") != S_OK)
    {
        skip("The theme with the other launcher is missing\n");
        return;
    }
    ServerPaths(L"zzz", Real, Root);
    CreateDirectoryW(Real, NULL);
    SHGetFolderPathW(NULL, CSIDL_PROGRAMS, NULL, SHGFP_TYPE_CURRENT, Folder);
    PathAppendW(Folder, L"zzz LntFolder");
    Linked = CreateSymbolicLinkW(Folder, Root, SYMBOLIC_LINK_FLAG_DIRECTORY);
    for (i = 0; i < _countof(Links); i++)
    {
        ServerPaths(i ? L"LntSecond.lnk" : L"LntFirst.lnk", Links[i], Remotes[i]);
        ok(SaveShortcut(Links[i], RegistryEditor, NULL), "Shortcut %u could not be made\n", i);
        if (Silenced == i && Silence(Links[i], &Silent[i]))
            Silenced++;
    }
    PinPaths(Pins, _countof(Pins));
    if (Silenced == _countof(Links) && SendInTime(Tray, TWM_OPENSTARTMENU, 0, "Opening the other launcher"))
    {
        Menu = FindWindowW(L"StartMenu2", NULL);
        ok(Menu && IsWindowVisible(Menu), "The other launcher did not open\n");
        ok(IsAskedFor(&Silent[0]), "Nothing read the shortcut\n");
        if (Menu && SendInTime(Tray, WM_NULL, 0, "The taskbar with the other launcher") && UpdateWindow(Menu) && Linked)
            TestSilentFolder(Menu);
        else if (!Linked)
            skip("The file system makes no symbolic links\n");
        if (Menu && IsWindowVisible(Menu))
            SendInTime(Tray, TWM_OPENSTARTMENU, 0, "Closing the other launcher");
    }
    for (i = 0; i < Silenced; i++)
        EndSilence(&Silent[i]);
    WritePins(NULL, 0);
    if (Linked)
        RemoveDirectoryW(Folder);
    RemoveDirectoryW(Real);
    for (i = 0; i < _countof(Links); i++)
        RemoveServerFile(Links[i]);
    ok(pClear() == S_OK, "The default theme could not be applied\n");
}

typedef struct _USAGE
{
    SIZE_T Private;
    DWORD Handles, Gdi, User;
} USAGE;

static void
ReadUsage(HANDLE Process, USAGE *Usage)
{
    PROCESS_MEMORY_COUNTERS_EX Memory = { sizeof(Memory) };

    Usage->Private = GetProcessMemoryInfo(Process, (PPROCESS_MEMORY_COUNTERS)&Memory, sizeof(Memory)) ? Memory.PrivateUsage : 0;
    if (!GetProcessHandleCount(Process, &Usage->Handles))
        Usage->Handles = 0;
    Usage->Gdi = GetGuiResources(Process, GR_GDIOBJECTS);
    Usage->User = GetGuiResources(Process, GR_USEROBJECTS);
}

static double
Cycle(void)
{
    LARGE_INTEGER Start, End, Frequency;

    QueryPerformanceFrequency(&Frequency);
    QueryPerformanceCounter(&Start);
    SendMessageW(Tray, TWM_OPENSTARTMENU, 0, 0);
    Panel = FindWindowW(PANEL_CLASS, NULL);
    UpdateWindow(Panel);
    QueryPerformanceCounter(&End);
    Edit = FindWindowExW(Panel, NULL, L"EDIT", NULL);
    SendMessageW(Edit, WM_CHAR, L'n', 1);
    UpdateWindow(Panel);
    SendMessageW(Edit, WM_CHAR, L'o', 1);
    UpdateWindow(Panel);
    SendMessageW(Panel, WM_CLOSE, 0, 0);
    return (End.QuadPart - Start.QuadPart) * 1000.0 / Frequency.QuadPart;
}

static void
TestCycles(void)
{
    HANDLE Process;
    USAGE Closed, Before, After;
    DWORD ProcessId;
    double First, Tenth = 0;
    UINT i;

    GetWindowThreadProcessId(Tray, &ProcessId);
    Process = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, ProcessId);
    ok(Process != NULL, "Explorer cannot be read, error %lu\n", GetLastError());
    if (!Process)
        return;
    ReadUsage(Process, &Closed);
    First = Cycle();
    for (i = 2; i <= 10; i++)
        Tenth = Cycle();
    for (; i <= 50; i++)
        Cycle();
    ReadUsage(Process, &Before);
    for (i = 0; i < CYCLES; i++)
        Cycle();
    ReadUsage(Process, &After);
    CloseHandle(Process);
    trace("First opening %d us, tenth %d us\n", (int)(First * 1000), (int)(Tenth * 1000));
    trace("Private memory %lu KB at the start, %lu KB after 50 openings, %lu KB after %u more\n", (ULONG)(Closed.Private / 1024),
          (ULONG)(Before.Private / 1024), (ULONG)(After.Private / 1024), CYCLES);
    trace("Handles %lu, %lu, %lu. GDI objects %lu, %lu, %lu. USER objects %lu, %lu, %lu\n", Closed.Handles, Before.Handles, After.Handles,
          Closed.Gdi, Before.Gdi, After.Gdi, Closed.User, Before.User, After.User);
    /* The heap takes a few hundred KB more before it settles. What an opening kept for good was 6 KB */
    ok(Before.Private && After.Private <= Before.Private + (SIZE_T)CYCLES * 2048, "%u openings took %ld KB\n", CYCLES,
       (LONG)(After.Private / 1024) - (LONG)(Before.Private / 1024));
    ok(Before.Handles && After.Handles < Before.Handles + CYCLES / 10, "%lu handles became %lu\n", Before.Handles, After.Handles);
    ok(Before.Gdi && After.Gdi < Before.Gdi + CYCLES / 10, "%lu GDI objects became %lu\n", Before.Gdi, After.Gdi);
    ok(Before.User && After.User < Before.User + CYCLES / 10, "%lu USER objects became %lu\n", Before.User, After.User);
}

static const PCWSTR Values[] = { L"TaskbarAl", L"Start_TrackDocs", L"Start_TrackProgs" };
static WCHAR PreviousTheme[MAX_PATH];
static DWORD Saved[_countof(Values)];
static BOOL Had[_countof(Values)], Animation;
static HMODULE Engine;
static PWSTR SavedPins;

/* Tracking is 1 for the tests that look at the recent items */
static BOOL
Begin(DWORD Tracking)
{
    typedef HRESULT(WINAPI * PFN_CLEAR)(VOID);
    PFN_CLEAR pClear;
    WCHAR Path[MAX_PATH];
    DWORD Size = sizeof(PreviousTheme);
    UINT i;

    Engine = LoadLibraryW(L"lnttheme.dll");
    pClear = Engine ? (PFN_CLEAR)GetProcAddress(Engine, "LntThemeClearSelection") : NULL;
    SetProcessDPIAware();
    Tray = FindWindowW(L"Shell_TrayWnd", NULL);
    GetWindowsDirectoryW(Path, _countof(Path));
    PathAppendW(Path, L"explorer.exe");
    Explorer = LoadLibraryExW(Path, NULL, LOAD_LIBRARY_AS_DATAFILE);
    if (!Tray || !Explorer || !pClear || !FindWindowW(L"StartMenu2", NULL))
    {
        skip("Requires the LiberNT Start menu and theme engine\n");
        return FALSE;
    }
    CoInitialize(NULL);
    if (RegGetValueW(HKEY_CURRENT_USER, LNT_THEME_KEY, LNT_THEME_VALUE_GLOBAL, RRF_RT_REG_SZ, NULL, PreviousTheme, &Size) != ERROR_SUCCESS)
        PreviousTheme[0] = UNICODE_NULL;
    for (i = 0; i < _countof(Values); i++)
    {
        Size = sizeof(Saved[i]);
        Had[i] = RegGetValueW(HKEY_CURRENT_USER, ADVANCED_KEY, Values[i], RRF_RT_REG_DWORD, NULL, &Saved[i], &Size) == ERROR_SUCCESS;
        SetAdvanced(Values[i], i == 0 || Tracking);
    }
    SavedPins = StartPinsRead();
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &Animation, 0);
    SystemParametersInfoW(SPI_SETCLIENTAREAANIMATION, 0, (PVOID)FALSE, 0);
    SetCursorPos(0, 0);
    ok(pClear() == S_OK, "The default theme could not be applied\n");
    return TRUE;
}

static void
End(void)
{
    typedef HRESULT(WINAPI * PFN_APPLY)(PCWSTR);
    PFN_APPLY pApply = (PFN_APPLY)GetProcAddress(Engine, "LntThemeApplyGlobalTheme");
    UINT i;

    if (Root)
        IAccessible_Release(Root);
    Root = NULL;
    free(Items);
    Items = NULL;
    SystemParametersInfoW(SPI_SETCLIENTAREAANIMATION, 0, (PVOID)(ULONG_PTR)Animation, 0);
    if (SavedPins)
        StartPinsWrite(SavedPins);
    else
        RegDeleteKeyValueW(HKEY_CURRENT_USER, START_PINS_KEY, START_PINS_VALUE);
    LocalFree(SavedPins);
    for (i = 0; i < _countof(Values); i++)
    {
        if (Had[i])
            SetAdvanced(Values[i], Saved[i]);
        else
            RegDeleteKeyValueW(HKEY_CURRENT_USER, ADVANCED_KEY, Values[i]);
    }
    if (PreviousTheme[0] && pApply)
        pApply(PreviousTheme);
    FreeLibrary(Explorer);
    CoUninitialize();
}

START_TEST(StartPanel)
{
    if (!Begin(0))
        return;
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
    End();
}

START_TEST(StartPanelUsage)
{
    WCHAR Recent[MAX_PATH], App[MAX_PATH], Arguments[MAX_PATH + 8];

    if (!Begin(1))
        return;
    WritePins(NULL, 0);
    SHGetFolderPathW(NULL, CSIDL_RECENT, NULL, SHGFP_TYPE_CURRENT, Recent);
    SHGetFolderPathW(NULL, CSIDL_PROGRAMS, NULL, SHGFP_TYPE_CURRENT, App);
    PathAppendW(App, TEST_NAME L".lnk");
    MakeStartedFile();
    wsprintfW(Arguments, L"/s \"%s\"", StartedFile);
    ok(SaveShortcut(App, RegistryEditor, Arguments), "The app could not be made\n");
    TestForget(Recent, App);
    TestPoliciesKept(Recent, App);
    TestTracking(App);
    AddDocumentType();
    TestDocumentsInPrograms(App);
    RegDeleteKeyValueW(HKEY_CURRENT_USER, START_USAGE_LINKS_KEY, App);
    ok(DeleteFileW(App), "The app could not be removed, error %lu\n", GetLastError());
    TestDocuments(Recent);
    RemoveDocumentType();
    RemoveStartedFile();
    End();
}

START_TEST(StartPanelNetwork)
{
    WCHAR Recent[MAX_PATH], App[MAX_PATH], Arguments[MAX_PATH + 8];
    BOOL Served;

    if (!Begin(1))
        return;
    SHGetFolderPathW(NULL, CSIDL_RECENT, NULL, SHGFP_TYPE_CURRENT, Recent);
    SHGetFolderPathW(NULL, CSIDL_PROGRAMS, NULL, SHGFP_TYPE_CURRENT, App);
    PathAppendW(App, TEST_NAME L".lnk");
    MakeStartedFile();
    wsprintfW(Arguments, L"/s \"%s\"", StartedFile);
    ok(SaveShortcut(App, RegistryEditor, Arguments), "The app could not be made\n");
    WritePins(NULL, 0);
    Served = MakeServer();
    if (Served && Open())
    {
        Close();
        TestSilentProgram(Recent, Arguments);
        TestSilentShortcut(App);
        TestSilentSearch();
        TestSilentLaunch(Arguments);
        TestSilentLaunches();
        TestSilentPrograms();
        TestSilentMenu(Recent);
        TestSilentSubfolder();
        TestSilentLauncher();
    }
    if (Served)
        RemoveServer();
    RegDeleteKeyValueW(HKEY_CURRENT_USER, START_USAGE_LINKS_KEY, App);
    DeleteFileW(App);
    RemoveStartedFile();
    End();
}

START_TEST(StartPanelCycles)
{
    static const PCWSTR Pins[] = { L"notepad.exe", L"cmd.exe", L"taskmgr.exe", L"calc.exe" };

    if (!Begin(1))
        return;
    WritePins(Pins, _countof(Pins));
    TestCycles();
    End();
}
