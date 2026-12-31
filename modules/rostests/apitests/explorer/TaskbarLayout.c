/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test where the taskbar puts the Start button, the search box and the task buttons
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define COBJMACROS
#include <apitest.h>
#include <windows.h>
#include <commctrl.h>
#include <propsys.h>
#include <shellapi.h>
#include <shlobj.h>
#include <uxtheme.h>

#define TASKBAR_TIMEOUT 5000
#define TASK_WINDOWS 64
#define TSWM_GETIDEALWIDTH (WM_USER + 9)
#define TSWM_UPDATELABELS (WM_USER + 12)
#define SEARCH_KEY L"Software\\Microsoft\\Windows\\CurrentVersion\\Search"
#define PLACEMENT_KEY L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StuckRects2"
#define ADVANCED_KEY L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced"

static const GUID AppIdFormat = { 0x9f4c2855, 0x9f79, 0x4b39, { 0xa8, 0xd0, 0xe1, 0xd4, 0x2d, 0xe1, 0xd5, 0xf3 } };
static const GUID StoreId = { 0x886d8eeb, 0x8cf2, 0x4446, { 0x8d, 0x02, 0xcd, 0xba, 0x1d, 0xbd, 0xcf, 0x99 } };

typedef struct _TASKBAR
{
    HWND Tray;
    HWND Start;
    HWND Notify;
    HWND Tasks;
    HWND Toolbar;
} TASKBAR;

static BOOL CALLBACK
FindTasks(HWND Window, LPARAM Param)
{
    TASKBAR *Bar = (TASKBAR *)Param;
    WCHAR Class[32];

    if (!GetClassNameW(Window, Class, ARRAYSIZE(Class)) || wcscmp(Class, L"MSTaskSwWClass"))
        return TRUE;
    Bar->Tasks = Window;
    Bar->Toolbar = FindWindowExW(Window, NULL, TOOLBARCLASSNAMEW, NULL);
    return FALSE;
}

static BOOL
FindTaskbar(TASKBAR *Bar)
{
    ZeroMemory(Bar, sizeof(*Bar));
    Bar->Tray = FindWindowW(L"Shell_TrayWnd", NULL);
    if (!Bar->Tray)
        return FALSE;
    Bar->Start = FindWindowExW(Bar->Tray, NULL, L"Button", NULL);
    Bar->Notify = FindWindowExW(Bar->Tray, NULL, L"TrayNotifyWnd", NULL);
    EnumChildWindows(Bar->Tray, FindTasks, (LPARAM)Bar);
    return Bar->Start && Bar->Notify && Bar->Toolbar;
}

static VOID
SetPreference(const TASKBAR *Bar, PCWSTR Key, PCWSTR Name, const DWORD *Value)
{
    LSTATUS Status;

    if (Value)
        Status = RegSetKeyValueW(HKEY_CURRENT_USER, Key, Name, REG_DWORD, Value, sizeof(*Value));
    else
        Status = RegDeleteKeyValueW(HKEY_CURRENT_USER, Key, Name);
    ok(Status == ERROR_SUCCESS || (!Value && Status == ERROR_FILE_NOT_FOUND), "%ls was not changed: %ld\n", Name, Status);
    SendMessageW(Bar->Tray, WM_SETTINGCHANGE, 0, (LPARAM)L"TraySettings");
    SendMessageW(Bar->Tasks, TSWM_UPDATELABELS, 0, 0);
}

static BOOL
SavePreference(PCWSTR Key, PCWSTR Name, DWORD *Value)
{
    DWORD Size = sizeof(*Value);

    return RegGetValueW(HKEY_CURRENT_USER, Key, Name, RRF_RT_REG_DWORD, NULL, Value, &Size) == ERROR_SUCCESS;
}

static VOID
SetAlignment(const TASKBAR *Bar, const DWORD *Value)
{
    SetPreference(Bar, ADVANCED_KEY, L"TaskbarAl", Value);
}

static VOID
GetGroup(const TASKBAR *Bar, RECT *Tray, RECT *Group, RECT *Notify)
{
    RECT Tasks;

    GetWindowRect(Bar->Tray, Tray);
    GetWindowRect(Bar->Start, Group);
    GetWindowRect(Bar->Tasks, &Tasks);
    GetWindowRect(Bar->Notify, Notify);
    if (Tasks.right > Tasks.left)
        Group->right = Tasks.right;
}

static VOID
CheckCentered(const TASKBAR *Bar, const char *Name)
{
    RECT Tray, Group, Notify;
    LONG Off;

    GetGroup(Bar, &Tray, &Group, &Notify);
    Off = (Group.left - Tray.left) - (Tray.right - Group.right);
    ok(abs(Off) <= 2, "%s: the group %s is not in the middle of the taskbar %s\n", Name, wine_dbgstr_rect(&Group),
       wine_dbgstr_rect(&Tray));
}

/* The taskbar puts messages about windows off while it waits for an icon, so only the result tells that it is done */
static BOOL
WaitForTaskbar(ULONGLONG End)
{
    MSG Message;

    while (PeekMessageW(&Message, NULL, 0, 0, PM_REMOVE))
        DispatchMessageW(&Message);
    Sleep(10);
    return GetTickCount64() < End;
}

static LONG
TasksWidth(const TASKBAR *Bar)
{
    RECT Tasks;

    GetWindowRect(Bar->Tasks, &Tasks);
    return Tasks.right - Tasks.left;
}

static LONG
StartHeight(const TASKBAR *Bar)
{
    RECT Start;

    GetWindowRect(Bar->Start, &Start);
    return Start.bottom - Start.top;
}

static HWND
CreateTask(const TASKBAR *Bar, INT Index)
{
    PROPERTYKEY Key = { AppIdFormat, 5 };
    const LRESULT Count = SendMessageW(Bar->Toolbar, TB_BUTTONCOUNT, 0, 0);
    const ULONGLONG End = GetTickCount64() + TASKBAR_TIMEOUT;
    IPropertyStore *Store;
    PROPVARIANT Value;
    WCHAR Name[40];
    HWND Window;

    wsprintfW(Name, L"LiberNT.Test.Layout.%d", Index);
    Window = CreateWindowExW(WS_EX_APPWINDOW, L"TaskbarLayout", Name, WS_OVERLAPPEDWINDOW, 40, 40, 240, 120, NULL, NULL,
                             GetModuleHandleW(NULL), NULL);
    if (!Window)
        return NULL;
    if (SUCCEEDED(SHGetPropertyStoreForWindow(Window, &StoreId, (void **)&Store)))
    {
        Value.vt = VT_LPWSTR;
        Value.pwszVal = Name;
        IPropertyStore_SetValue(Store, &Key, &Value);
        IPropertyStore_Release(Store);
    }
    ShowWindow(Window, SW_SHOWNOACTIVATE);
    while (SendMessageW(Bar->Toolbar, TB_BUTTONCOUNT, 0, 0) <= Count && WaitForTaskbar(End));
    return Window;
}

static BOOL
OpenLayoutTest(TASKBAR *Bar)
{
    if (!FindTaskbar(Bar))
    {
        skip("There is no taskbar\n");
        return FALSE;
    }
    if (!IsThemeActive() || SendMessageW(Bar->Tray, WM_APP + 0x103, 0, 0))
    {
        skip("The taskbar has a layout of its own\n");
        return FALSE;
    }
    return TRUE;
}

START_TEST(TaskbarAlignment)
{
    static const DWORD Left = 0, Center = 1;
    RECT Tray, Group, Notify;
    DWORD Saved;
    BOOL HadValue;
    TASKBAR Bar;

    if (!OpenLayoutTest(&Bar))
        return;
    HadValue = SavePreference(ADVANCED_KEY, L"TaskbarAl", &Saved);

    SetAlignment(&Bar, NULL);
    CheckCentered(&Bar, "TaskbarAl absent");
    GetGroup(&Bar, &Tray, &Group, &Notify);
    ok(Tray.bottom - Tray.top == MulDiv(48, GetDpiForSystem(), 96), "The taskbar is %ld pixels high\n",
       Tray.bottom - Tray.top);
    SetAlignment(&Bar, &Left);
    GetGroup(&Bar, &Tray, &Group, &Notify);
    ok(Group.left == Tray.left, "TaskbarAl 0: the Start button is at %ld on a taskbar from %ld\n", Group.left, Tray.left);
    SetAlignment(&Bar, &Center);
    CheckCentered(&Bar, "TaskbarAl 1");

    SetAlignment(&Bar, HadValue ? &Saved : NULL);
}

START_TEST(TaskbarClassic)
{
    typedef HRESULT(WINAPI *PFN_SETSTYLE)(PCWSTR, PCWSTR, PCWSTR, UINT);
    PFN_SETSTYLE SetStyle = (PFN_SETSTYLE)GetProcAddress(GetModuleHandleW(L"uxtheme.dll"), MAKEINTRESOURCEA(65));
    WCHAR Style[MAX_PATH], Color[64], Size[64];
    LONG Modern, Small;
    ULONGLONG End;
    TASKBAR Bar;
    HRESULT Result;

    if (!OpenLayoutTest(&Bar))
        return;
    if (!SetStyle || FAILED(GetCurrentThemeName(Style, ARRAYSIZE(Style), Color, ARRAYSIZE(Color), Size, ARRAYSIZE(Size))))
    {
        skip("The visual style cannot be changed\n");
        return;
    }
    Modern = StartHeight(&Bar);
    Small = GetSystemMetrics(SM_CYSMICON);

    Result = SetStyle(NULL, NULL, NULL, 0);
    ok(Result == S_OK, "The visual style was not turned off: 0x%lx\n", Result);
    End = GetTickCount64() + TASKBAR_TIMEOUT;
    while ((StartHeight(&Bar) < Small || StartHeight(&Bar) >= Modern) && WaitForTaskbar(End));
    ok(StartHeight(&Bar) >= Small && StartHeight(&Bar) < Modern, "The classic Start button is %ld pixels high\n",
       StartHeight(&Bar));

    Result = SetStyle(Style, Color, Size, 0);
    ok(Result == S_OK, "The visual style was not turned on: 0x%lx\n", Result);
    End = GetTickCount64() + TASKBAR_TIMEOUT;
    while (StartHeight(&Bar) != Modern && WaitForTaskbar(End));
    ok(StartHeight(&Bar) == Modern, "The Start button is %ld pixels high after the change back, not %ld\n",
       StartHeight(&Bar), Modern);
}

START_TEST(TaskbarOverflow)
{
    static const DWORD Center = 1;
    HWND Windows[TASK_WINDOWS] = { NULL }, More;
    RECT Tray, Group, Notify, Before, Start;
    INT Index, Overlaps = 0, Centered = 0, Shifted = 0;
    WNDCLASSW Class = { 0 };
    ULONGLONG End;
    DWORD Saved;
    BOOL HadValue;
    TASKBAR Bar;

    if (!OpenLayoutTest(&Bar))
        return;
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    HadValue = SavePreference(ADVANCED_KEY, L"TaskbarAl", &Saved);
    SetAlignment(&Bar, &Center);
    GetGroup(&Bar, &Tray, &Before, &Notify);
    Class.lpfnWndProc = DefWindowProcW;
    Class.hInstance = GetModuleHandleW(NULL);
    Class.lpszClassName = L"TaskbarLayout";
    RegisterClassW(&Class);

    for (Index = 0; Index < TASK_WINDOWS; Index++)
    {
        Windows[Index] = CreateTask(&Bar, Index);
        GetGroup(&Bar, &Tray, &Group, &Notify);
        GetWindowRect(Bar.Start, &Start);
        if (Group.right > Notify.left || Start.left < Tray.left)
            Overlaps++;
        if (abs((Group.left - Tray.left) - (Tray.right - Group.right)) <= 2)
            Centered++;
        else if (Group.right <= Notify.left)
            Shifted++;
    }
    GetGroup(&Bar, &Tray, &Group, &Notify);
    trace("%d positions in the middle, %d shifted, last %s before %s\n", Centered, Shifted, wine_dbgstr_rect(&Group),
          wine_dbgstr_rect(&Notify));
    ok(Overlaps == 0, "The group overlaps the notification area or leaves the taskbar %d times\n", Overlaps);
    ok(Centered > 1, "The group did not stay in the middle while it grew\n");
    ok(Shifted > 1, "The group did not move aside for the notification area\n");
    ok(SendMessageW(Bar.Toolbar, TB_BUTTONCOUNT, 0, 0) >= TASK_WINDOWS, "The taskbar lost buttons\n");
    More = FindWindowExW(Bar.Tasks, NULL, L"Button", NULL);
    ok(More && IsWindowVisible(More), "Nothing leads to the buttons that do not fit\n");
    if (More)
    {
        GetWindowRect(More, &Start);
        ok(Start.right <= Notify.left, "The button for the others at %s overlaps %s\n", wine_dbgstr_rect(&Start),
           wine_dbgstr_rect(&Notify));
    }

    for (Index = 0; Index < TASK_WINDOWS; Index++)
        DestroyWindow(Windows[Index]);
    End = GetTickCount64() + TASKBAR_TIMEOUT;
    do
        GetGroup(&Bar, &Tray, &Group, &Notify);
    while (!EqualRect(&Group, &Before) && WaitForTaskbar(End));
    ok(!More || !IsWindowVisible(More), "The button for the others stays without them\n");
    ok(EqualRect(&Group, &Before), "The group is at %s and was at %s\n", wine_dbgstr_rect(&Group), wine_dbgstr_rect(&Before));
    SetAlignment(&Bar, HadValue ? &Saved : NULL);
    UnregisterClassW(L"TaskbarLayout", GetModuleHandleW(NULL));
    CoUninitialize();
}

static LONG
SettledTasksWidth(const TASKBAR *Bar)
{
    const ULONGLONG End = GetTickCount64() + TASKBAR_TIMEOUT;
    LONG Width = TasksWidth(Bar), Last;
    INT Same = 0;

    while (Same < 10 && WaitForTaskbar(End))
    {
        Last = Width;
        Width = TasksWidth(Bar);
        Same = Width == Last && Width == SendMessageW(Bar->Tasks, TSWM_GETIDEALWIDTH, 0, 0) ? Same + 1 : 0;
    }
    return Width;
}

static LONG
ButtonWidth(const TASKBAR *Bar)
{
    LONG Before = SettledTasksWidth(Bar), Width, After;
    HWND Window = CreateTask(Bar, 0);
    ULONGLONG End = GetTickCount64() + TASKBAR_TIMEOUT;

    while (TasksWidth(Bar) == Before && WaitForTaskbar(End));
    Width = SettledTasksWidth(Bar) - Before;
    DestroyWindow(Window);
    End = GetTickCount64() + TASKBAR_TIMEOUT;
    while ((After = TasksWidth(Bar)) != Before && WaitForTaskbar(End));
    ok(After == Before, "The tasks are %ld wide and were %ld before the window\n", After, Before);
    return Width;
}

START_TEST(TaskbarLabels)
{
    WNDCLASSW Class = { 0 };
    LONG Icon, Label;
    DWORD Saved, Level;
    BOOL HadValue;
    TASKBAR Bar;

    if (!OpenLayoutTest(&Bar))
        return;
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    HadValue = SavePreference(ADVANCED_KEY, L"TaskbarGlomLevel", &Saved);
    Class.lpfnWndProc = DefWindowProcW;
    Class.hInstance = GetModuleHandleW(NULL);
    Class.lpszClassName = L"TaskbarLayout";
    RegisterClassW(&Class);

    SetPreference(&Bar, ADVANCED_KEY, L"TaskbarGlomLevel", NULL);
    Icon = ButtonWidth(&Bar);
    ok(Icon > 0, "A window has no button\n");
    for (Level = 0; Level <= 2; Level++)
    {
        SetPreference(&Bar, ADVANCED_KEY, L"TaskbarGlomLevel", &Level);
        Label = ButtonWidth(&Bar);
        if (Level)
            ok(Label >= 2 * Icon, "TaskbarGlomLevel %lu: a button is %ld wide, %ld without a label\n", Level, Label, Icon);
        else
            ok(Label == Icon, "TaskbarGlomLevel 0: a button is %ld wide and was %ld\n", Label, Icon);
    }

    SetPreference(&Bar, ADVANCED_KEY, L"TaskbarGlomLevel", HadValue ? &Saved : NULL);
    UnregisterClassW(L"TaskbarLayout", GetModuleHandleW(NULL));
    CoUninitialize();
}

static BOOL
WaitForMark(const TASKBAR *Bar, INT Button, BOOL Marked)
{
    const ULONGLONG End = GetTickCount64() + TASKBAR_TIMEOUT;

    while (!!(SendMessageW(Bar->Toolbar, TB_GETSTATE, Button, 0) & TBSTATE_MARKED) != Marked)
    {
        if (!WaitForTaskbar(End))
            return FALSE;
    }
    return TRUE;
}

START_TEST(TaskbarAttention)
{
    const UINT ShellHook = RegisterWindowMessageW(L"SHELLHOOK");
    WNDCLASSW Class = { 0 };
    TASKBAR Bar;
    HWND Window;
    INT Button;

    if (!OpenLayoutTest(&Bar))
        return;
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    Class.lpfnWndProc = DefWindowProcW;
    Class.hInstance = GetModuleHandleW(NULL);
    Class.lpszClassName = L"TaskbarLayout";
    RegisterClassW(&Class);

    Window = CreateTask(&Bar, 0);
    Button = (INT)SendMessageW(Bar.Toolbar, TB_BUTTONCOUNT, 0, 0) - 1;
    ok(WaitForMark(&Bar, Button, FALSE), "The button of a new window asks for attention\n");
    PostMessageW(Bar.Tasks, ShellHook, HSHELL_FLASH, (LPARAM)Window);
    ok(WaitForMark(&Bar, Button, TRUE), "The button of a flashing window does not ask for attention\n");
    PostMessageW(Bar.Tasks, ShellHook, HSHELL_WINDOWACTIVATED, (LPARAM)Window);
    ok(WaitForMark(&Bar, Button, FALSE), "The button still asks for attention after its window was activated\n");

    DestroyWindow(Window);
    UnregisterClassW(L"TaskbarLayout", GetModuleHandleW(NULL));
    CoUninitialize();
}

START_TEST(TaskbarSearch)
{
    static const DWORD Hidden = 0, Icon = 1;
    RECT Start, Search = { 0 }, Tasks;
    BOOL HadValue;
    DWORD Saved;
    TASKBAR Bar;
    HWND Button;

    if (!OpenLayoutTest(&Bar))
        return;
    HadValue = SavePreference(SEARCH_KEY, L"SearchboxTaskbarMode", &Saved);

    SetPreference(&Bar, SEARCH_KEY, L"SearchboxTaskbarMode", NULL);
    Button = FindWindowExW(Bar.Tray, Bar.Start, L"Button", NULL);
    ok(Button && IsWindowVisible(Button), "The taskbar has no search box\n");
    if (Button)
    {
        GetWindowRect(Bar.Start, &Start);
        GetWindowRect(Button, &Search);
        GetWindowRect(Bar.Tasks, &Tasks);
        ok(Start.right <= Search.left && (Tasks.left == Tasks.right || Search.right <= Tasks.left),
           "The search box %s is not between %s and %s\n", wine_dbgstr_rect(&Search), wine_dbgstr_rect(&Start),
           wine_dbgstr_rect(&Tasks));
        ok(Search.right - Search.left > 2 * (Start.right - Start.left), "The search box %s is no box\n",
           wine_dbgstr_rect(&Search));
        CheckCentered(&Bar, "With the search box");
        SetPreference(&Bar, SEARCH_KEY, L"SearchboxTaskbarMode", &Icon);
        GetWindowRect(Button, &Search);
        ok(IsWindowVisible(Button) && Search.right - Search.left < 2 * (Start.right - Start.left),
           "SearchboxTaskbarMode 1 shows %s\n", wine_dbgstr_rect(&Search));
        SetPreference(&Bar, SEARCH_KEY, L"SearchboxTaskbarMode", &Hidden);
        ok(!IsWindowVisible(Button), "SearchboxTaskbarMode 0 keeps the search box\n");
    }
    SetPreference(&Bar, SEARCH_KEY, L"SearchboxTaskbarMode", HadValue ? &Saved : NULL);
}

typedef struct _PLACEMENT
{
    DWORD cbSize;
    LONG Reserved;
    DWORD Flags;
    DWORD Position;
    SIZE Size;
    RECT Rect;
} PLACEMENT;

static BOOL
ReadPlacement(PLACEMENT *Placement)
{
    DWORD Size = sizeof(*Placement);

    if (RegGetValueW(HKEY_CURRENT_USER, PLACEMENT_KEY, L"Settings", RRF_RT_REG_BINARY, NULL, Placement, &Size) == ERROR_SUCCESS &&
        Size == sizeof(*Placement))
        return TRUE;
    ZeroMemory(Placement, sizeof(*Placement));
    Placement->cbSize = sizeof(*Placement);
    Placement->Flags = ABS_ALWAYSONTOP;
    Placement->Position = ABE_BOTTOM;
    return FALSE;
}

static VOID
WritePlacement(const PLACEMENT *Placement, const DWORD *Dpi)
{
    LSTATUS Status;

    Status = RegSetKeyValueW(HKEY_CURRENT_USER, PLACEMENT_KEY, L"Settings", REG_BINARY, Placement, sizeof(*Placement));
    ok(Status == ERROR_SUCCESS, "The placement was not written: %ld\n", Status);
    if (Dpi)
        Status = RegSetKeyValueW(HKEY_CURRENT_USER, PLACEMENT_KEY, L"Dpi", REG_DWORD, Dpi, sizeof(*Dpi));
    else
        Status = RegDeleteKeyValueW(HKEY_CURRENT_USER, PLACEMENT_KEY, L"Dpi");
    ok(Status == ERROR_SUCCESS || (!Dpi && Status == ERROR_FILE_NOT_FOUND), "The scale was not written: %ld\n", Status);
}

static LONG
TrayHeight(HWND Tray)
{
    RECT Rect;

    GetWindowRect(Tray, &Rect);
    return Rect.bottom - Rect.top;
}

/* The taskbar takes its saved place again when the display changes */
static VOID
ApplyPlacement(const TASKBAR *Bar, const PLACEMENT *Placement, const DWORD *Dpi)
{
    WritePlacement(Placement, Dpi);
    SendMessageW(Bar->Tray, WM_SETTINGCHANGE, 0, (LPARAM)L"TraySettings");
    SendMessageW(Bar->Tray, WM_DISPLAYCHANGE, 32, MAKELPARAM(GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)));
}

START_TEST(TaskbarHeight)
{
    static const DWORD Low = 96, High = 144;
    const DWORD Dpi = GetDpiForSystem();
    const LONG Default = MulDiv(48, Dpi, 96), Chosen = MulDiv(80, Dpi, 96);
    const struct
    {
        const char *Name;
        LONG Height;
        const DWORD *Dpi;
        LONG Expected;
    } Cases[] =
    {
        { "a chosen height without a scale", Chosen, NULL, Chosen },
        { "a chosen height", Chosen, &Dpi, Chosen },
        { "a chosen height from 100 %", 80, &Low, Chosen },
        { "a chosen height from 150 %", 120, &High, Chosen },
        { "the default height", Default, &Dpi, Default },
        { "the default height of 100 %", 48, &Low, Default },
        { "the default height of 150 %", 72, &High, Default },
        { "the default height of 150 % without a scale", 72, NULL, Default },
        { "the default height of 100 % without a scale", 48, NULL, Default },
    };
    PLACEMENT Saved, Placement;
    DWORD SavedDpi;
    BOOL HadDpi;
    ULONGLONG End;
    TASKBAR Bar;
    UINT Index;

    if (!OpenLayoutTest(&Bar))
        return;
    ReadPlacement(&Saved);
    HadDpi = SavePreference(PLACEMENT_KEY, L"Dpi", &SavedDpi);
    Placement = Saved;
    Placement.Position = ABE_BOTTOM;
    for (Index = 0; Index < ARRAYSIZE(Cases); Index++)
    {
        Placement.Size.cx = Placement.Size.cy = Cases[Index].Height;
        ApplyPlacement(&Bar, &Placement, Cases[Index].Dpi);
        ok(TrayHeight(Bar.Tray) == Cases[Index].Expected, "%s: the taskbar is %ld pixels high, not %ld\n", Cases[Index].Name,
           TrayHeight(Bar.Tray), Cases[Index].Expected);
    }

    Placement.Size.cx = Placement.Size.cy = Chosen;
    ApplyPlacement(&Bar, &Placement, &Dpi);
    SendMessageW(Bar.Tray, WM_THEMECHANGED, 0, 0);
    /* The taskbar posts the new layout to itself */
    End = GetTickCount64() + 500;
    while (WaitForTaskbar(End));
    ok(TrayHeight(Bar.Tray) == Chosen, "The taskbar is %ld pixels high after a theme change, not %ld\n", TrayHeight(Bar.Tray),
       Chosen);

    if (!Saved.Size.cy)
        Saved.Size.cx = Saved.Size.cy = Default;
    ApplyPlacement(&Bar, &Saved, HadDpi ? &SavedDpi : NULL);
}

static VOID
RegisterTasks(WNDPROC Proc)
{
    WNDCLASSW Class = { 0 };

    Class.lpfnWndProc = Proc;
    Class.hInstance = GetModuleHandleW(NULL);
    Class.lpszClassName = L"TaskbarLayout";
    RegisterClassW(&Class);
}

static BOOL
WaitForButtons(const TASKBAR *Bar, LRESULT Count)
{
    const ULONGLONG End = GetTickCount64() + TASKBAR_TIMEOUT;

    while (SendMessageW(Bar->Toolbar, TB_BUTTONCOUNT, 0, 0) != Count)
    {
        if (!WaitForTaskbar(End))
            return FALSE;
    }
    return TRUE;
}

START_TEST(TaskbarLabelsEnd)
{
    static const DWORD Never = 2, Combine = 1;
    typedef HRESULT(WINAPI *PFN_SETSTYLE)(PCWSTR, PCWSTR, PCWSTR, UINT);
    PFN_SETSTYLE SetStyle = (PFN_SETSTYLE)GetProcAddress(GetModuleHandleW(L"uxtheme.dll"), MAKEINTRESOURCEA(65));
    WCHAR Style[MAX_PATH], Color[64], Size[64];
    DWORD SavedLevel, SavedCombine, SavedDpi;
    BOOL HadLevel, HadCombine, HadDpi;
    PLACEMENT Saved, Placement;
    HWND Windows[2];
    LRESULT Count;
    TASKBAR Bar;

    if (!OpenLayoutTest(&Bar))
        return;
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    HadLevel = SavePreference(ADVANCED_KEY, L"TaskbarGlomLevel", &SavedLevel);
    HadCombine = SavePreference(ADVANCED_KEY, L"TaskbarGlomming", &SavedCombine);
    HadDpi = SavePreference(PLACEMENT_KEY, L"Dpi", &SavedDpi);
    ReadPlacement(&Saved);
    RegisterTasks(DefWindowProcW);
    SetPreference(&Bar, ADVANCED_KEY, L"TaskbarGlomming", &Combine);
    SetPreference(&Bar, ADVANCED_KEY, L"TaskbarGlomLevel", &Never);
    Count = SendMessageW(Bar.Toolbar, TB_BUTTONCOUNT, 0, 0);
    Windows[0] = CreateTask(&Bar, 0);
    Windows[1] = CreateTask(&Bar, 0);
    ok(WaitForButtons(&Bar, Count + 2), "Two windows with labels have %d buttons\n",
       (INT)(SendMessageW(Bar.Toolbar, TB_BUTTONCOUNT, 0, 0) - Count));

    Placement = Saved;
    Placement.Position = ABE_LEFT;
    ApplyPlacement(&Bar, &Placement, HadDpi ? &SavedDpi : NULL);
    ok(WaitForButtons(&Bar, Count + 1), "Two windows of a vertical taskbar have %d buttons\n",
       (INT)(SendMessageW(Bar.Toolbar, TB_BUTTONCOUNT, 0, 0) - Count));
    ApplyPlacement(&Bar, &Saved, HadDpi ? &SavedDpi : NULL);
    ok(WaitForButtons(&Bar, Count + 2), "Two windows have %d buttons after the vertical taskbar\n",
       (INT)(SendMessageW(Bar.Toolbar, TB_BUTTONCOUNT, 0, 0) - Count));

    if (!SetStyle || FAILED(GetCurrentThemeName(Style, ARRAYSIZE(Style), Color, ARRAYSIZE(Color), Size, ARRAYSIZE(Size))))
    {
        skip("The visual style cannot be changed\n");
    }
    else
    {
        SetStyle(NULL, NULL, NULL, 0);
        ok(WaitForButtons(&Bar, Count + 1), "Two windows of a classic taskbar have %d buttons\n",
           (INT)(SendMessageW(Bar.Toolbar, TB_BUTTONCOUNT, 0, 0) - Count));
        SetStyle(Style, Color, Size, 0);
        ok(WaitForButtons(&Bar, Count + 2), "Two windows have %d buttons after the classic taskbar\n",
           (INT)(SendMessageW(Bar.Toolbar, TB_BUTTONCOUNT, 0, 0) - Count));
    }

    DestroyWindow(Windows[0]);
    DestroyWindow(Windows[1]);
    SetPreference(&Bar, ADVANCED_KEY, L"TaskbarGlomming", HadCombine ? &SavedCombine : NULL);
    SetPreference(&Bar, ADVANCED_KEY, L"TaskbarGlomLevel", HadLevel ? &SavedLevel : NULL);
    UnregisterClassW(L"TaskbarLayout", GetModuleHandleW(NULL));
    CoUninitialize();
}

static VOID
Press(WORD Modifier, WORD Second, WORD Key)
{
    const WORD Keys[] = { Modifier, Second, Key };
    INPUT Input[6] = { 0 };
    UINT Count = 0;
    INT i;

    for (i = 0; i < 3; i++)
    {
        if (Keys[i])
            Input[Count++].ki.wVk = Keys[i];
    }
    for (i = 2; i >= 0; i--)
    {
        if (!Keys[i])
            continue;
        Input[Count].ki.wVk = Keys[i];
        Input[Count++].ki.dwFlags = KEYEVENTF_KEYUP;
    }
    for (i = 0; i < (INT)Count; i++)
        Input[i].type = INPUT_KEYBOARD;
    ok(SendInput(Count, Input, sizeof(INPUT)) == Count, "The key %#x was not sent, error %lu\n", Key, GetLastError());
}

static HWND
TaskbarFocus(const TASKBAR *Bar)
{
    GUITHREADINFO Info = { sizeof(Info) };

    return GetGUIThreadInfo(GetWindowThreadProcessId(Bar->Tray, NULL), &Info) ? Info.hwndFocus : NULL;
}

/* Button -1 accepts each one */
static BOOL
WaitForFocus(const TASKBAR *Bar, HWND Window, INT Button)
{
    const ULONGLONG End = GetTickCount64() + TASKBAR_TIMEOUT;

    while (GetForegroundWindow() != Bar->Tray || TaskbarFocus(Bar) != Window ||
           (Button >= 0 && SendMessageW(Bar->Toolbar, TB_GETHOTITEM, 0, 0) != Button))
    {
        if (!WaitForTaskbar(End))
            return FALSE;
    }
    return TRUE;
}

static BOOL
WaitForForeground(HWND Window)
{
    const ULONGLONG End = GetTickCount64() + TASKBAR_TIMEOUT;

    while (GetForegroundWindow() != Window)
    {
        if (!WaitForTaskbar(End))
            return FALSE;
    }
    return TRUE;
}

static BOOL
WaitForMenu(const TASKBAR *Bar, BOOL Open)
{
    const DWORD Thread = GetWindowThreadProcessId(Bar->Tray, NULL);
    const ULONGLONG End = GetTickCount64() + TASKBAR_TIMEOUT;
    GUITHREADINFO Info = { sizeof(Info) };

    while (!GetGUIThreadInfo(Thread, &Info) || !(Info.flags & GUI_INMENUMODE) != !Open)
    {
        if (!WaitForTaskbar(End))
            return FALSE;
    }
    return TRUE;
}

#define CHECK_FOCUS(Bar, Window, Button, Name) \
    ok(WaitForFocus(Bar, Window, Button), "%s: the focus is on %p with button %d, expected %p with %d\n", Name, \
       TaskbarFocus(Bar), (INT)SendMessageW((Bar)->Toolbar, TB_GETHOTITEM, 0, 0), Window, Button)

START_TEST(TaskbarOverflowKeys)
{
    HWND Windows[TASK_WINDOWS] = { NULL }, More;
    INT Index, Base, Fitting;
    RECT Rect, MoreRect;
    ULONGLONG End;
    TASKBAR Bar;

    if (!OpenLayoutTest(&Bar))
        return;
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    RegisterTasks(DefWindowProcW);
    Base = (INT)SendMessageW(Bar.Toolbar, TB_BUTTONCOUNT, 0, 0);
    for (Index = 0; Index < TASK_WINDOWS; Index++)
        Windows[Index] = CreateTask(&Bar, Index);
    More = FindWindowExW(Bar.Tasks, NULL, L"Button", NULL);
    ok(More && IsWindowVisible(More), "Nothing leads to the buttons that do not fit\n");
    if (!More)
        goto Cleanup;
    GetWindowRect(Bar.Toolbar, &Rect);
    GetWindowRect(More, &MoreRect);
    Fitting = (Rect.right - Rect.left) / (MoreRect.right - MoreRect.left);
    ok(Fitting > Base && Fitting < Base + TASK_WINDOWS, "%d of %d buttons fit\n", Fitting, Base + TASK_WINDOWS);
    SetForegroundWindow(Windows[0]);
    ok(WaitForForeground(Windows[0]), "The first window did not come to the front\n");

    Press(VK_LWIN, VK_SHIFT, 'T');
    CHECK_FOCUS(&Bar, More, -1, "Win+Shift+T");
    Press(0, 0, VK_LEFT);
    CHECK_FOCUS(&Bar, Bar.Toolbar, Fitting - 1, "Left");
    Press(0, 0, VK_RIGHT);
    CHECK_FOCUS(&Bar, More, -1, "Right");
    Press(0, 0, VK_RIGHT);
    CHECK_FOCUS(&Bar, Bar.Toolbar, 0, "Right at the end");
    Press(VK_LWIN, 0, 'T');
    CHECK_FOCUS(&Bar, Bar.Toolbar, 1, "Win+T");
    Press(0, 0, VK_LEFT);
    CHECK_FOCUS(&Bar, Bar.Toolbar, 0, "Left again");
    Press(0, 0, VK_LEFT);
    CHECK_FOCUS(&Bar, More, -1, "Left at the start");
    Press(0, 0, VK_ESCAPE);
    ok(WaitForForeground(Windows[0]), "Escape did not go back to the window\n");

    Press(VK_LWIN, VK_SHIFT, 'T');
    CHECK_FOCUS(&Bar, More, -1, "Win+Shift+T again");
    Press(0, 0, VK_RETURN);
    ok(WaitForMenu(&Bar, TRUE), "Enter did not open the menu\n");
    End = GetTickCount64() + 500;
    while (WaitForTaskbar(End));
    ok(WaitForMenu(&Bar, TRUE), "The menu did not stay after Enter\n");
    Press(0, 0, VK_ESCAPE);
    ok(WaitForMenu(&Bar, FALSE), "Escape did not close the menu\n");
    CHECK_FOCUS(&Bar, More, -1, "After the menu");
    Press(0, 0, VK_SPACE);
    ok(WaitForMenu(&Bar, TRUE), "Space did not open the menu\n");
    Press(0, 0, VK_DOWN);
    Press(0, 0, VK_DOWN);
    Press(0, 0, VK_RETURN);
    Index = Fitting + 1 - Base;
    if (Index < TASK_WINDOWS)
    {
        ok(WaitForForeground(Windows[Index]), "The second entry of the menu brought %p to the front, not %p\n",
           GetForegroundWindow(), Windows[Index]);
    }

Cleanup:
    for (Index = 0; Index < TASK_WINDOWS; Index++)
        DestroyWindow(Windows[Index]);
    WaitForButtons(&Bar, Base);
    UnregisterClassW(L"TaskbarLayout", GetModuleHandleW(NULL));
    CoUninitialize();
}

static LONG
HiddenPart(const TASKBAR *Bar)
{
    RECT Rect;

    GetWindowRect(Bar->Tray, &Rect);
    return Rect.bottom - GetSystemMetrics(SM_CYSCREEN);
}

static BOOL
WaitForBar(const TASKBAR *Bar, BOOL Shown)
{
    const ULONGLONG End = GetTickCount64() + 2 * TASKBAR_TIMEOUT;

    while (Shown ? HiddenPart(Bar) > 0 : HiddenPart(Bar) < TrayHeight(Bar->Tray) / 2)
    {
        if (!WaitForTaskbar(End))
            return FALSE;
    }
    return TRUE;
}

START_TEST(TaskbarAutoHideKeys)
{
    static const WCHAR Keys[] = L"TB";
    APPBARDATA Data = { sizeof(Data) };
    ULONGLONG End;
    LONG Hidden;
    UINT State, Index;
    HWND Window;
    POINT Cursor;
    TASKBAR Bar;

    if (!OpenLayoutTest(&Bar))
        return;
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    RegisterTasks(DefWindowProcW);
    GetCursorPos(&Cursor);
    SetCursorPos(GetSystemMetrics(SM_CXSCREEN) / 2, GetSystemMetrics(SM_CYSCREEN) / 3);
    Window = CreateTask(&Bar, 0);
    SetForegroundWindow(Window);
    ok(WaitForForeground(Window), "The window did not come to the front\n");
    Data.hWnd = Bar.Tray;
    State = (UINT)SHAppBarMessage(ABM_GETSTATE, &Data);
    Data.lParam = ABS_AUTOHIDE | ABS_ALWAYSONTOP;
    SHAppBarMessage(ABM_SETSTATE, &Data);

    for (Index = 0; Keys[Index]; Index++)
    {
        ok(WaitForBar(&Bar, FALSE), "Win+%c: the taskbar does not hide\n", (char)Keys[Index]);
        Press(VK_LWIN, 0, Keys[Index]);
        ok(WaitForBar(&Bar, TRUE), "Win+%c: the taskbar stays hidden\n", (char)Keys[Index]);
        ok(GetForegroundWindow() == Bar.Tray, "Win+%c: the taskbar is not in the foreground\n", (char)Keys[Index]);
        /* The taskbar starts to hide after two seconds without the pointer */
        Hidden = 0;
        End = GetTickCount64() + 3500;
        while (WaitForTaskbar(End))
            Hidden = max(Hidden, HiddenPart(&Bar));
        ok(Hidden <= 0, "Win+%c: %ld pixels of the taskbar went away while it had the focus\n", (char)Keys[Index], Hidden);
        Press(0, 0, VK_ESCAPE);
        ok(WaitForForeground(Window), "Win+%c: Escape did not go back to the window\n", (char)Keys[Index]);
    }
    ok(WaitForBar(&Bar, FALSE), "The taskbar stays after the focus left it\n");

    Data.lParam = State;
    SHAppBarMessage(ABM_SETSTATE, &Data);
    SetCursorPos(Cursor.x, Cursor.y);
    DestroyWindow(Window);
    UnregisterClassW(L"TaskbarLayout", GetModuleHandleW(NULL));
    CoUninitialize();
}

START_TEST(TaskbarHotkeys)
{
    HWND Windows[10] = { NULL }, Front;
    INT Index, Base, Count;
    ULONGLONG End;
    WCHAR Class[32];
    TASKBAR Bar;

    if (!OpenLayoutTest(&Bar))
        return;
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    RegisterTasks(DefWindowProcW);
    Base = (INT)SendMessageW(Bar.Toolbar, TB_BUTTONCOUNT, 0, 0);
    if (Base >= 8)
    {
        skip("%d buttons leave no keys for the test\n", Base);
        goto Cleanup;
    }
    for (Index = Base; Index < 10; Index++)
        Windows[Index] = CreateTask(&Bar, Index);
    Count = (INT)SendMessageW(Bar.Toolbar, TB_BUTTONCOUNT, 0, 0);
    ok(Count == 10, "The taskbar has %d buttons for the keys\n", Count);

    for (Index = Base; Index < 10; Index++)
    {
        Press(VK_LWIN, 0, (WORD)('0' + (Index + 1) % 10));
        ok(WaitForForeground(Windows[Index]), "Win+%d brought %p to the front, not %p\n", (Index + 1) % 10,
           GetForegroundWindow(), Windows[Index]);
    }
    Press(VK_LWIN, 0, 'T');
    CHECK_FOCUS(&Bar, Bar.Toolbar, 0, "Win+T");
    Press(VK_LWIN, 0, 'T');
    CHECK_FOCUS(&Bar, Bar.Toolbar, 1, "Win+T again");
    Press(VK_LWIN, VK_SHIFT, 'T');
    CHECK_FOCUS(&Bar, Bar.Toolbar, 0, "Win+Shift+T");
    Press(VK_LWIN, VK_SHIFT, 'T');
    CHECK_FOCUS(&Bar, Bar.Toolbar, Count - 1, "Win+Shift+T again");
    Press(0, 0, VK_RETURN);
    ok(WaitForForeground(Windows[Count - 1]), "Enter did not activate the window of the last button\n");
    Press(VK_LWIN, 0, 'B');
    End = GetTickCount64() + TASKBAR_TIMEOUT;
    while (!IsChild(Bar.Notify, TaskbarFocus(&Bar)) && WaitForTaskbar(End));
    ok(IsChild(Bar.Notify, TaskbarFocus(&Bar)), "Win+B: the focus is on %p\n", TaskbarFocus(&Bar));
    Press(0, 0, VK_ESCAPE);
    ok(WaitForForeground(Windows[Count - 1]), "Win+B: Escape did not go back to the window\n");

    /* The first buttons belong to pinned programs and to the console of the test */
    for (Index = 0; Index < Base; Index++)
    {
        SetForegroundWindow(Windows[Count - 1]);
        Press(VK_LWIN, 0, (WORD)('1' + Index));
        End = GetTickCount64() + 2 * TASKBAR_TIMEOUT;
        while (((Front = GetForegroundWindow()) == Windows[Count - 1] || !Front || Front == Bar.Tray) && WaitForTaskbar(End));
        ok(Front && Front != Windows[Count - 1] && Front != Bar.Tray, "Win+%d brought no program to the front\n", Index + 1);
        if (GetClassNameW(Front, Class, ARRAYSIZE(Class)) && !lstrcmpW(Class, L"CabinetWClass"))
            PostMessageW(Front, WM_CLOSE, 0, 0);
    }
    for (Index = Base; Index < 10; Index++)
        DestroyWindow(Windows[Index]);
    WaitForButtons(&Bar, Base);

Cleanup:
    UnregisterClassW(L"TaskbarLayout", GetModuleHandleW(NULL));
    CoUninitialize();
}

static BOOL
HasVerb(PCSTR Name, BOOL Invoke)
{
    WCHAR Path[MAX_PATH];
    PIDLIST_ABSOLUTE Pidl = NULL;
    PCUITEMID_CHILD Child;
    IShellFolder *Folder;
    IContextMenu *Menu;
    HMENU Popup = CreatePopupMenu();
    BOOL Found = FALSE;
    CHAR Verb[64];
    HRESULT Result;
    INT Index;

    GetWindowsDirectoryW(Path, ARRAYSIZE(Path));
    lstrcatW(Path, L"\\explorer.exe");
    if (SUCCEEDED(SHParseDisplayName(Path, NULL, &Pidl, 0, NULL)) &&
        SUCCEEDED(SHBindToParent(Pidl, &IID_IShellFolder, (void **)&Folder, &Child)))
    {
        if (SUCCEEDED(IShellFolder_GetUIObjectOf(Folder, NULL, 1, &Child, &IID_IContextMenu, NULL, (void **)&Menu)))
        {
            Result = IContextMenu_QueryContextMenu(Menu, Popup, 0, 1, 0x4000, CMF_NORMAL);
            for (Index = 0; SUCCEEDED(Result) && Index < HRESULT_CODE(Result) && !Found; Index++)
            {
                Verb[0] = 0;
                Found = SUCCEEDED(IContextMenu_GetCommandString(Menu, Index, GCS_VERBA, NULL, Verb, ARRAYSIZE(Verb))) &&
                        !lstrcmpiA(Verb, Name);
            }
            if (Found && Invoke)
            {
                CMINVOKECOMMANDINFO Info = { sizeof(Info) };

                Info.lpVerb = MAKEINTRESOURCEA(Index - 1);
                Info.nShow = SW_SHOWNORMAL;
                Result = IContextMenu_InvokeCommand(Menu, &Info);
                ok(SUCCEEDED(Result), "%s failed: %#lx\n", Name, Result);
            }
            IContextMenu_Release(Menu);
        }
        IShellFolder_Release(Folder);
    }
    CoTaskMemFree(Pidl);
    DestroyMenu(Popup);
    return Found;
}

static UINT TaskbarCreated;
static BOOL ShellReady;

static LRESULT CALLBACK
RestartProc(HWND Window, UINT Message, WPARAM wParam, LPARAM lParam)
{
    if (TaskbarCreated && Message == TaskbarCreated)
        ShellReady = TRUE;
    return DefWindowProcW(Window, Message, wParam, lParam);
}

static BOOL
RestartShell(TASKBAR *Bar)
{
    const ULONGLONG End = GetTickCount64() + 6 * TASKBAR_TIMEOUT;
    STARTUPINFOW Startup = { sizeof(Startup) };
    PROCESS_INFORMATION Info;
    WCHAR Path[MAX_PATH];
    HANDLE Shell;
    DWORD Pid;

    GetWindowThreadProcessId(Bar->Tray, &Pid);
    Shell = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, Pid);
    ShellReady = FALSE;
    if (!Shell || !TerminateProcess(Shell, 1))
        return FALSE;
    WaitForSingleObject(Shell, INFINITE);
    CloseHandle(Shell);
    GetWindowsDirectoryW(Path, ARRAYSIZE(Path));
    lstrcatW(Path, L"\\explorer.exe");
    if (!CreateProcessW(Path, NULL, NULL, NULL, FALSE, 0, NULL, NULL, &Startup, &Info))
        return FALSE;
    CloseHandle(Info.hThread);
    CloseHandle(Info.hProcess);
    while (!ShellReady)
    {
        if (!WaitForTaskbar(End))
            return FALSE;
    }
    return FindTaskbar(Bar);
}

START_TEST(TaskbarRestart)
{
    const LONG Chosen = MulDiv(80, GetDpiForSystem(), 96);
    PLACEMENT Saved, Placement;
    DWORD SavedDpi;
    BOOL HadDpi, Pinned;
    LRESULT Count;
    ULONGLONG End;
    HWND Window;
    TASKBAR Bar;

    if (!OpenLayoutTest(&Bar))
        return;
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    RegisterTasks(RestartProc);
    TaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    Window = CreateWindowExW(WS_EX_TOOLWINDOW, L"TaskbarLayout", NULL, WS_POPUP, 0, 0, 1, 1, NULL, NULL,
                             GetModuleHandleW(NULL), NULL);
    ReadPlacement(&Saved);
    HadDpi = SavePreference(PLACEMENT_KEY, L"Dpi", &SavedDpi);
    Count = SendMessageW(Bar.Toolbar, TB_BUTTONCOUNT, 0, 0);
    Pinned = HasVerb("taskbarunpin", TRUE);
    ok(Pinned, "File Explorer is not on the taskbar by default\n");
    ok(!Pinned || WaitForButtons(&Bar, Count - 1), "The button of File Explorer stays without the pin\n");

    Placement = Saved;
    Placement.Position = ABE_BOTTOM;
    Placement.Size.cx = Placement.Size.cy = Chosen;
    WritePlacement(&Placement, NULL);
    ok(RestartShell(&Bar), "The shell did not start again\n");
    End = GetTickCount64() + TASKBAR_TIMEOUT;
    while (TrayHeight(Bar.Tray) != Chosen && WaitForTaskbar(End));
    ok(TrayHeight(Bar.Tray) == Chosen, "The taskbar is %ld pixels high after a restart, not %ld\n", TrayHeight(Bar.Tray), Chosen);
    ok(!HasVerb("taskbarunpin", FALSE), "File Explorer is on the taskbar again after a restart\n");
    ok(!Pinned || WaitForButtons(&Bar, Count - 1), "The taskbar has %d buttons after a restart, not %d\n",
       (INT)SendMessageW(Bar.Toolbar, TB_BUTTONCOUNT, 0, 0), (INT)Count - 1);

    if (Pinned)
        ok(HasVerb("taskbarpin", TRUE), "File Explorer cannot go back on the taskbar\n");
    if (!Saved.Size.cy)
        Saved.Size.cx = Saved.Size.cy = MulDiv(48, GetDpiForSystem(), 96);
    ApplyPlacement(&Bar, &Saved, HadDpi ? &SavedDpi : NULL);
    DestroyWindow(Window);
    UnregisterClassW(L"TaskbarLayout", GetModuleHandleW(NULL));
    CoUninitialize();
}

static BOOL CALLBACK
CountIcons(HWND Window, LPARAM Param)
{
    WCHAR Class[32];
    LRESULT State;
    INT Id;

    if (!GetClassNameW(Window, Class, ARRAYSIZE(Class)) || lstrcmpW(Class, TOOLBARCLASSNAMEW))
        return TRUE;
    for (Id = 0; Id < 256; Id++)
    {
        State = SendMessageW(Window, TB_GETSTATE, Id, 0);
        if (State != -1 && !(State & TBSTATE_HIDDEN))
            ++*(INT *)Param;
    }
    return TRUE;
}

/* The taskbar knows the icons of the system by the class of their window and their number */
START_TEST(TaskbarSystemIcons)
{
    static const struct
    {
        const char *Name;
        UINT Id;
        INT Buttons;
    } Icons[] = { { "volume", WM_APP + 0x4CB, 0 }, { "power", WM_APP + 0x4CD, 0 }, { "Bluetooth", WM_APP + 0x4CF, 1 } };
    NOTIFYICONDATAW Data = { sizeof(Data) };
    INT Index, Before, Added;
    WNDCLASSW Class = { 0 };
    TASKBAR Bar;

    if (!OpenLayoutTest(&Bar))
        return;
    Class.lpfnWndProc = DefWindowProcW;
    Class.hInstance = GetModuleHandleW(NULL);
    Class.lpszClassName = L"SystemTray_Main";
    RegisterClassW(&Class);
    Data.hWnd = CreateWindowExW(WS_EX_TOOLWINDOW, L"SystemTray_Main", NULL, WS_POPUP, 0, 0, 1, 1, NULL, NULL,
                                Class.hInstance, NULL);
    Data.uFlags = NIF_ICON | NIF_TIP;
    Data.hIcon = LoadIconW(NULL, (PCWSTR)IDI_APPLICATION);
    lstrcpyW(Data.szTip, L"Test icon");
    for (Index = 0; Index < ARRAYSIZE(Icons); Index++)
    {
        Before = Added = 0;
        EnumChildWindows(Bar.Notify, CountIcons, (LPARAM)&Before);
        Data.uID = Icons[Index].Id;
        ok(Shell_NotifyIconW(NIM_ADD, &Data), "%s: the icon was not added\n", Icons[Index].Name);
        EnumChildWindows(Bar.Notify, CountIcons, (LPARAM)&Added);
        ok(Added - Before == Icons[Index].Buttons, "%s: the icon has %d buttons of its own, not %d\n", Icons[Index].Name,
           Added - Before, Icons[Index].Buttons);
        Shell_NotifyIconW(NIM_DELETE, &Data);
    }
    DestroyWindow(Data.hWnd);
    UnregisterClassW(L"SystemTray_Main", Class.hInstance);
}
