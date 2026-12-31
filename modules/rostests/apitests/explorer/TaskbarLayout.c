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
#include <uxtheme.h>

#define TASKBAR_TIMEOUT 5000
#define TASK_WINDOWS 64
#define TSWM_GETIDEALWIDTH (WM_USER + 9)
#define TSWM_UPDATELABELS (WM_USER + 12)
#define SEARCH_KEY L"Software\\Microsoft\\Windows\\CurrentVersion\\Search"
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

START_TEST(TaskbarHotkeys)
{
    static const WCHAR Keys[] = L"0123456789TB";
    TASKBAR Bar;
    UINT Index;

    if (!FindTaskbar(&Bar))
    {
        skip("There is no taskbar\n");
        return;
    }
    for (Index = 0; Keys[Index]; Index++)
    {
        BOOL Free;

        SetLastError(ERROR_SUCCESS);
        Free = RegisterHotKey(NULL, 1, MOD_WIN, Keys[Index]);
        ok(!Free && GetLastError() == ERROR_HOTKEY_ALREADY_REGISTERED, "The taskbar does not own Win+%c, error %lu\n",
           (char)Keys[Index], GetLastError());
        if (Free)
            UnregisterHotKey(NULL, 1);
    }
}
