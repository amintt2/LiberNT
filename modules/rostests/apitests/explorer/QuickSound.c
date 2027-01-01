/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the volume per application, the mute key and the HDR tile of the quick settings
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include <apitest.h>

#define COBJMACROS
#include <windows.h>
#include <objbase.h>
#include <initguid.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <uxtheme.h>
#include <libernt/lnttheme.h>

#define WAIT_LIMIT   5000
#define MAX_ITEMS    64
#define SESSION_NAME L"QuickSound test"
#define LATE_NAME    L"QuickSound late"
#define LIVE_LIMIT   20000

typedef struct _TEST_SESSION
{
    IAudioClient *Client;
    IAudioSessionControl *Control;
    ISimpleAudioVolume *Volume;
    IAudioEndpointVolume *Endpoint;
} TEST_SESSION;

static VOID
Pump(VOID)
{
    MSG Message;

    MsgWaitForMultipleObjects(0, NULL, FALSE, 10, QS_ALLINPUT);
    while (PeekMessageW(&Message, NULL, 0, 0, PM_REMOVE))
        DispatchMessageW(&Message);
}

static HWND
FindButton(VOID)
{
    HWND Tray = FindWindowW(L"Shell_TrayWnd", NULL);
    HWND Notify = Tray ? FindWindowExW(Tray, NULL, L"TrayNotifyWnd", NULL) : NULL;

    return Notify ? FindWindowExW(Notify, NULL, L"TrayQuickSettingsButton", NULL) : NULL;
}

/* The classic look, a dock and a Plasma style have a panel of their own. The settings say so, not the panel. */
static PCSTR
OtherLook(VOID)
{
    HRESULT (WINAPI *GetLayout)(PLNT_PANEL_LAYOUT);
    HRESULT (WINAPI *OpenStyle)(DWORD, HLNTSTYLE *);
    HRESULT (WINAPI *HasFrame)(HLNTSTYLE, PCWSTR, PCWSTR);
    VOID (WINAPI *CloseStyle)(HLNTSTYLE);
    HMODULE Module = LoadLibraryW(L"lnttheme.dll");
    LNT_PANEL_LAYOUT Layout;
    HLNTSTYLE Style = NULL;
    BOOL Plasma;

    if (!IsThemeActive())
        return "the classic look";
    if (!Module)
        return NULL;
    GetLayout = (void *)GetProcAddress(Module, "LntThemeGetActivePanelLayout");
    OpenStyle = (void *)GetProcAddress(Module, "LntThemeOpenActiveStyle");
    HasFrame = (void *)GetProcAddress(Module, "LntThemeHasFrame");
    CloseStyle = (void *)GetProcAddress(Module, "LntThemeCloseStyle");
    if (GetLayout && GetLayout(&Layout) == S_OK && (Layout.Flags & LNT_PANEL_THEME_DOCK))
        return "a dock";
    if (OpenStyle && HasFrame && CloseStyle && OpenStyle(0, &Style) == S_OK && Style)
    {
        Plasma = HasFrame(Style, L"dialogs/background", NULL) == S_OK;
        CloseStyle(Style);
        if (Plasma)
            return "a Plasma style";
    }
    return NULL;
}

static HWND
OpenPanel(HWND Button)
{
    DWORD Start = GetTickCount();
    HWND Panel;

    PostMessageW(Button, WM_KEYDOWN, VK_RETURN, 0);
    do
    {
        Pump();
        Panel = FindWindowW(L"TrayQuickSettingsFlyout", NULL);
        if (Panel && IsWindowVisible(Panel))
            return Panel;
    } while (GetTickCount() - Start < WAIT_LIMIT);
    return NULL;
}

static VOID
PressKey(HWND Panel, WPARAM Key, PWSTR Text, INT Count)
{
    DWORD_PTR Result;

    SendMessageTimeoutW(Panel, WM_KEYDOWN, Key, 0, SMTO_ABORTIFHUNG, WAIT_LIMIT, &Result);
    Text[0] = UNICODE_NULL;
    SendMessageTimeoutW(Panel, WM_GETTEXT, Count, (LPARAM)Text, SMTO_ABORTIFHUNG, WAIT_LIMIT, &Result);
}

static BOOL
MoveTo(HWND Panel, PCWSTR Prefix, PWSTR Text, INT Count)
{
    INT i;

    for (i = 0; i < MAX_ITEMS; i++)
    {
        PressKey(Panel, VK_DOWN, Text, Count);
        if (!wcsncmp(Text, Prefix, wcslen(Prefix)))
            return TRUE;
    }
    return FALSE;
}

static BOOL
HasHdrDisplay(VOID)
{
    DISPLAYCONFIG_PATH_INFO Paths[16];
    DISPLAYCONFIG_MODE_INFO Modes[32];
    DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO Info;
    UINT32 PathCount = ARRAYSIZE(Paths), ModeCount = ARRAYSIZE(Modes), i;

    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &PathCount, Paths, &ModeCount, Modes, NULL) != ERROR_SUCCESS)
        return FALSE;
    for (i = 0; i < PathCount; i++)
    {
        ZeroMemory(&Info, sizeof(Info));
        Info.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_ADVANCED_COLOR_INFO;
        Info.header.size = sizeof(Info);
        Info.header.adapterId = Paths[i].targetInfo.adapterId;
        Info.header.id = Paths[i].targetInfo.id;
        if (DisplayConfigGetDeviceInfo(&Info.header) == ERROR_SUCCESS && Info.advancedColorSupported)
            return TRUE;
    }
    return FALSE;
}

static VOID
CloseSession(TEST_SESSION *Session)
{
    if (Session->Endpoint)
        IAudioEndpointVolume_Release(Session->Endpoint);
    if (Session->Volume)
        ISimpleAudioVolume_Release(Session->Volume);
    if (Session->Control)
        IAudioSessionControl_Release(Session->Control);
    if (Session->Client)
        IAudioClient_Release(Session->Client);
}

static BOOL
OpenSession(TEST_SESSION *Session, PCWSTR Name)
{
    IMMDeviceEnumerator *Enumerator = NULL;
    IMMDevice *Device = NULL;
    WAVEFORMATEX *Format = NULL;
    BOOL Opened = FALSE;

    ZeroMemory(Session, sizeof(*Session));
    if (SUCCEEDED(CoCreateInstance(&CLSID_MMDeviceEnumerator, NULL, CLSCTX_INPROC_SERVER, &IID_IMMDeviceEnumerator,
                                   (void **)&Enumerator)) &&
        SUCCEEDED(IMMDeviceEnumerator_GetDefaultAudioEndpoint(Enumerator, eRender, eMultimedia, &Device)) &&
        SUCCEEDED(IMMDevice_Activate(Device, &IID_IAudioEndpointVolume, CLSCTX_INPROC_SERVER, NULL,
                                     (void **)&Session->Endpoint)) &&
        SUCCEEDED(IMMDevice_Activate(Device, &IID_IAudioClient, CLSCTX_INPROC_SERVER, NULL,
                                     (void **)&Session->Client)) &&
        SUCCEEDED(IAudioClient_GetMixFormat(Session->Client, &Format)) &&
        SUCCEEDED(IAudioClient_Initialize(Session->Client, AUDCLNT_SHAREMODE_SHARED, 0, 2000000, 0, Format, NULL)) &&
        SUCCEEDED(IAudioClient_GetService(Session->Client, &IID_IAudioSessionControl, (void **)&Session->Control)) &&
        SUCCEEDED(IAudioClient_GetService(Session->Client, &IID_ISimpleAudioVolume, (void **)&Session->Volume)))
    {
        Opened = SUCCEEDED(IAudioSessionControl_SetDisplayName(Session->Control, Name, NULL)) &&
                 SUCCEEDED(ISimpleAudioVolume_SetMasterVolume(Session->Volume, 0.5f, NULL));
    }
    CoTaskMemFree(Format);
    if (Device)
        IMMDevice_Release(Device);
    if (Enumerator)
        IMMDeviceEnumerator_Release(Enumerator);
    if (!Opened)
    {
        CloseSession(Session);
        ZeroMemory(Session, sizeof(*Session));
    }
    return Opened;
}

static INT
SessionPercent(TEST_SESSION *Session)
{
    float Level = -1.0f;

    ISimpleAudioVolume_GetMasterVolume(Session->Volume, &Level);
    return (INT)(Level * 100.0f + 0.5f);
}

static VOID
TestSession(HWND Panel, TEST_SESSION *Session)
{
    DWORD Start = GetTickCount();
    WCHAR Text[192];
    BOOL Found, Before = FALSE, After = FALSE;

    do
    {
        Pump();
        Found = MoveTo(Panel, SESSION_NAME, Text, ARRAYSIZE(Text));
    } while (!Found && IsWindow(Panel) && GetTickCount() - Start < WAIT_LIMIT);
    ok(Found, "The panel does not show the session, last item %S\n", Text);
    if (!Found)
        return;

    PressKey(Panel, VK_DOWN, Text, ARRAYSIZE(Text));
    ok(!wcscmp(Text, SESSION_NAME L", 50 %"), "Got %S\n", Text);
    PressKey(Panel, VK_LEFT, Text, ARRAYSIZE(Text));
    ok(!wcscmp(Text, SESSION_NAME L", 48 %"), "Got %S\n", Text);
    ok(SessionPercent(Session) == 48, "Got %d\n", SessionPercent(Session));
    PressKey(Panel, VK_RIGHT, Text, ARRAYSIZE(Text));
    ok(SessionPercent(Session) == 50, "Got %d\n", SessionPercent(Session));

    PressKey(Panel, VK_UP, Text, ARRAYSIZE(Text));
    PressKey(Panel, VK_SPACE, Text, ARRAYSIZE(Text));
    ISimpleAudioVolume_GetMute(Session->Volume, &After);
    ok(After, "The session is not muted\n");
    PressKey(Panel, VK_SPACE, Text, ARRAYSIZE(Text));
    ISimpleAudioVolume_GetMute(Session->Volume, &After);
    ok(!After, "The session is still muted\n");

    if (FAILED(IAudioEndpointVolume_GetMute(Session->Endpoint, &Before)))
        return;
    PressKey(Panel, 'M', Text, ARRAYSIZE(Text));
    Start = GetTickCount();
    do
    {
        Pump();
        IAudioEndpointVolume_GetMute(Session->Endpoint, &After);
    } while (!After == !Before && GetTickCount() - Start < WAIT_LIMIT);
    ok(!After != !Before, "The M key did not change the mute state\n");
    IAudioEndpointVolume_SetMute(Session->Endpoint, Before, NULL);
}

/* The other program: it has a session until the test ends it */
static VOID
HoldSession(DWORD Parent)
{
    HANDLE Process = OpenProcess(SYNCHRONIZE, FALSE, Parent);
    TEST_SESSION Session;

    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    if (Process && OpenSession(&Session, LATE_NAME))
        WaitForSingleObject(Process, INFINITE);
    ExitProcess(0);
}

static BOOL
WaitForItem(HWND Panel, PCWSTR Name, BOOL Present)
{
    DWORD Start = GetTickCount();
    WCHAR Text[192];

    do
    {
        Pump();
        if (MoveTo(Panel, Name, Text, ARRAYSIZE(Text)) == Present)
            return TRUE;
    } while (IsWindow(Panel) && GetTickCount() - Start < LIVE_LIMIT);
    return FALSE;
}

static VOID
TestLiveSession(HWND Panel)
{
    STARTUPINFOW Startup = { sizeof(Startup) };
    PROCESS_INFORMATION Process;
    WCHAR Path[MAX_PATH], Command[MAX_PATH + 64], Text[192];

    ok(!MoveTo(Panel, LATE_NAME, Text, ARRAYSIZE(Text)), "The program is there before it starts\n");
    GetModuleFileNameW(NULL, Path, ARRAYSIZE(Path));
    wsprintfW(Command, L"\"%s\" QuickSound hold %lu", Path, GetCurrentProcessId());
    if (!CreateProcessW(Path, Command, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &Startup, &Process))
    {
        ok(FALSE, "The other program did not start, error %lu\n", GetLastError());
        return;
    }
    ok(WaitForItem(Panel, LATE_NAME, TRUE), "The open panel does not show a program that starts\n");
    ok(WaitForSingleObject(Process.hProcess, 0) == WAIT_TIMEOUT, "The other program ended too early\n");
    TerminateProcess(Process.hProcess, 0);
    WaitForSingleObject(Process.hProcess, WAIT_LIMIT);
    ok(WaitForItem(Panel, LATE_NAME, FALSE), "The open panel still shows a program that ended\n");
    ok(MoveTo(Panel, SESSION_NAME, Text, ARRAYSIZE(Text)), "The program that stays is gone\n");
    CloseHandle(Process.hThread);
    CloseHandle(Process.hProcess);
}

START_TEST(QuickSound)
{
    char **Arguments;
    int Count = winetest_get_mainargs(&Arguments);
    HWND Button = FindButton(), Panel;
    TEST_SESSION Session;
    WCHAR Text[192];
    BOOL HasSession, HasTile;
    PCSTR Look = OtherLook();

    if (Count >= 4 && !strcmp(Arguments[2], "hold"))
        HoldSession(strtoul(Arguments[3], NULL, 10));
    if (Look)
    {
        skip("The panel belongs to %s\n", Look);
        return;
    }
    if (!FindWindowW(L"Shell_TrayWnd", NULL))
    {
        skip("There is no taskbar\n");
        return;
    }
    ok(Button != NULL, "The taskbar has no quick settings button\n");
    if (!Button)
        return;
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    HasSession = OpenSession(&Session, SESSION_NAME);
    Panel = OpenPanel(Button);
    ok(Panel != NULL, "The quick settings did not open\n");
    if (Panel)
    {
        PressKey(Panel, VK_TAB, Text, ARRAYSIZE(Text));
        ok(Text[0] != UNICODE_NULL, "The first item has no name\n");
        HasTile = MoveTo(Panel, L"HDR", Text, ARRAYSIZE(Text));
        ok(HasTile == HasHdrDisplay(), "HDR tile %d, display %d\n", HasTile, HasHdrDisplay());
        if (HasSession)
        {
            TestSession(Panel, &Session);
            TestLiveSession(Panel);
        }
        else
            skip("No sound output\n");
        PressKey(Panel, VK_ESCAPE, Text, ARRAYSIZE(Text));
    }
    if (HasSession)
        CloseSession(&Session);
    CoUninitialize();
}
