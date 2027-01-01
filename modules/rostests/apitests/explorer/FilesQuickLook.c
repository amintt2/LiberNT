/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the quick look window of a folder window and which files reach a registered preview handler
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#define COBJMACROS
#include <windows.h>
#include <commctrl.h>
#include <shlobj.h>
#include <strsafe.h>
#include "../include/shellfixture.h"

#define QUICK_CLASS L"CabinetQuickLook"

static CLSID HandlerClass;
static WCHAR Directory[MAX_PATH];
static HWND Browser, List, Quick;
static BOOL ListFound, FolderGone, QuickShown, QuickGone, Asked;
static ULONG Shown, Requests;

static HRESULT STDMETHODCALLTYPE
Factory_QueryInterface(IClassFactory *This, REFIID Iid, void **Object)
{
    if (IsEqualIID(Iid, &IID_IUnknown) || IsEqualIID(Iid, &IID_IClassFactory))
    {
        *Object = This;
        return S_OK;
    }
    *Object = NULL;
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE
Factory_AddRef(IClassFactory *This)
{
    return 2;
}

static ULONG STDMETHODCALLTYPE
Factory_Release(IClassFactory *This)
{
    return 1;
}

static HRESULT STDMETHODCALLTYPE
Factory_CreateInstance(IClassFactory *This, IUnknown *Outer, REFIID Iid, void **Object)
{
    Requests++;
    Asked = TRUE;
    *Object = NULL;
    PostThreadMessageW(GetCurrentThreadId(), WM_NULL, 0, 0);
    return CLASS_E_CLASSNOTAVAILABLE;
}

static HRESULT STDMETHODCALLTYPE
Factory_LockServer(IClassFactory *This, BOOL Lock)
{
    return S_OK;
}

static IClassFactoryVtbl FactoryVtbl = { Factory_QueryInterface, Factory_AddRef, Factory_Release, Factory_CreateInstance,
                                         Factory_LockServer };
static IClassFactory Factory = { &FactoryVtbl };

static BOOL CALLBACK
FindList(HWND Window, LPARAM Param)
{
    WCHAR Class[32];

    if (!GetClassNameW(Window, Class, _countof(Class)) || lstrcmpiW(Class, WC_LISTVIEWW) ||
        !GetClassNameW(GetParent(Window), Class, _countof(Class)) || lstrcmpiW(Class, L"SHELLDLL_DefView"))
        return TRUE;
    List = Window;
    return FALSE;
}

/* Only the window that shows the folder of this test, and only the quick look window that belongs to it */
static VOID CALLBACK
WindowEvent(HWINEVENTHOOK Hook, DWORD Event, HWND Window, LONG Object, LONG Child, DWORD Thread, DWORD Time)
{
    WCHAR Class[32], Title[2 * MAX_PATH];

    if (Object != OBJID_WINDOW || Child != CHILDID_SELF)
        return;
    if (Event == EVENT_OBJECT_DESTROY)
    {
        if (Window == Quick)
        {
            Quick = NULL;
            QuickGone = TRUE;
        }
        else if (Window == Browser)
        {
            Browser = NULL;
            FolderGone = TRUE;
        }
    }
    else if (GetClassNameW(Window, Class, _countof(Class)))
    {
        if (Event == EVENT_OBJECT_SHOW && Browser && !lstrcmpW(Class, QUICK_CLASS) && GetWindow(Window, GW_OWNER) == Browser)
        {
            Quick = Window;
            Shown++;
            QuickShown = TRUE;
        }
        else if (!Browser && !FolderGone && !lstrcmpW(Class, L"CabinetWClass") &&
                 GetWindowTextW(Window, Title, _countof(Title)) && wcsstr(Title, wcsrchr(Directory, L'\\') + 1))
            Browser = Window;
        if (Browser && !List && IsWindowVisible(Browser))
        {
            EnumChildWindows(Browser, FindList, 0);
            ListFound = List != NULL;
        }
    }
    PostThreadMessageW(GetCurrentThreadId(), WM_NULL, 0, 0);
}

static BOOL
Press(HWND Window, WPARAM Key, BOOL *Event, PCSTR What)
{
    BOOL Good;

    *Event = FALSE;
    Good = PostMessageW(Window, WM_KEYDOWN, Key, 1) && FixtureWait(Event, NULL);
    ok(Good, "%s\n", What);
    return Good;
}

static HWND
FocusOf(HWND Window)
{
    GUITHREADINFO Info = { sizeof(Info) };

    return GetGUIThreadInfo(GetWindowThreadProcessId(Window, NULL), &Info) ? Info.hwndFocus : NULL;
}

static WCHAR
QuickTitle(VOID)
{
    WCHAR Title[MAX_PATH];

    return Quick && GetWindowTextW(Quick, Title, _countof(Title)) ? Title[0] : 0;
}

static BOOL
Post(HWND Window, UINT Message, WPARAM Param, LPARAM Data)
{
    BOOL Good = PostMessageW(Window, Message, Param, Data);

    ok(Good, "Message %#x %#Ix could not be posted: %lu\n", Message, Param, GetLastError());
    return Good;
}

/* FALSE: the sequence did not reach its end, and the reason is reported */
static BOOL
CheckQuickLook(VOID)
{
    HWND Focus = FocusOf(List);
    ULONG Before = Requests, Opened;

    if (!Press(List, VK_SPACE, &QuickShown, "The space key opened nothing"))
        return FALSE;
    ok(QuickTitle() == L'a', "The space key opened '%lc'\n", QuickTitle());
    ok(FocusOf(List) == Focus, "The focus moved from %p to %p\n", Focus, FocusOf(List));
    ok(Requests == Before, "A file from the Internet reached a preview handler\n");

    if (!Press(List, VK_END, &Asked, "The next file did not reach its preview handler"))
        return FALSE;
    ok(QuickTitle() == L'b', "The next file is shown as '%lc'\n", QuickTitle());
    ok(Shown == 1, "The window was shown %lu times\n", Shown);

    if (!Press(List, VK_ESCAPE, &QuickGone, "Escape did not close the window"))
        return FALSE;
    ok(IsWindow(Browser), "Escape closed the folder\n");

    if (!Press(List, VK_SPACE, &QuickShown, "The window did not open again") ||
        !Press(List, VK_SPACE, &QuickGone, "The space key did not close the window") ||
        !Press(List, VK_SPACE, &QuickShown, "The window did not open a third time") ||
        !Press(Quick, VK_ESCAPE, &QuickGone, "Escape in the window did not close it"))
        return FALSE;

    Opened = Shown;
    if (!Post(List, WM_KEYDOWN, 'B', 1) || !Post(List, WM_KEYDOWN, VK_SPACE, 1) || !Post(Browser, WM_CLOSE, 0, 0))
        return FALSE;
    if (!FixtureWait(&FolderGone, NULL))
    {
        ok(FALSE, "The folder window did not close within %u ms\n", FIXTURE_DEADLINE_MS);
        return FALSE;
    }
    ok(Shown == Opened, "A space typed in a name opened the window\n");
    return TRUE;
}

static VOID
TestFolder(PCWSTR First)
{
    PIDLIST_ABSOLUTE Parent = ILCreateFromPathW(Directory), Item = ILCreateFromPathW(First);
    PCUITEMID_CHILD Child;
    HRESULT Result;

    ok(Parent && Item, "The folder of the test has no item list\n");
    if (Parent && Item)
    {
        Child = ILFindLastID(Item);
        Result = SHOpenFolderAndSelectItems(Parent, 1, &Child, 0);
        ok(Result == S_OK, "SHOpenFolderAndSelectItems returned %#lx\n", Result);
        if (Result == S_OK)
            ok(FixtureWait(&ListFound, NULL), "No window lists %ls\n", Directory);
        if (List)
            ok(CheckQuickLook(), "The sequence of keys stopped before its end\n");
        if (Browser && Post(Browser, WM_CLOSE, 0, 0))
            ok(FixtureWait(&FolderGone, NULL), "Cleanup: the folder window is still open after %u ms\n", FIXTURE_DEADLINE_MS);
    }
    ILFree(Item);
    ILFree(Parent);
}

START_TEST(FilesQuickLook)
{
    static const CHAR Mark[] = "[ZoneTransfer]\r\nZoneId=3\r\n";
    WCHAR First[MAX_PATH], Second[MAX_PATH], Stream[MAX_PATH], Token[FIXTURE_TOKEN], Class[64], Preview[MAX_PATH], Handler[40];
    BOOL Registered;
    HWINEVENTHOOK Hook;
    DWORD Cookie = 0;
    HRESULT Result;

    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (!FixtureToken(&Token) || !FixtureFolder(NULL, L"FilesQuickLook", &Directory))
    {
        ok(FALSE, "No folder for the test: %lu\n", GetLastError());
        CoUninitialize();
        return;
    }
    StringCchPrintfW(First, _countof(First), L"%s\\a.q%s", Directory, Token);
    StringCchPrintfW(Second, _countof(Second), L"%s\\b.q%s", Directory, Token);
    StringCchPrintfW(Stream, _countof(Stream), L"%s:Zone.Identifier", First);
    StringCchPrintfW(Class, _countof(Class), L"Software\\Classes\\.q%s", Token);
    StringCchPrintfW(Preview, _countof(Preview), L"%s\\ShellEx\\{8895b1c6-b41f-4c1c-a562-0d564250836f}", Class);
    if (!FixtureFile(First, "a", 1, 0) || !FixtureFile(Second, "b", 1, 0))
        ok(FALSE, "The files could not be written: %lu\n", GetLastError());
    else if (!FixtureFile(Stream, Mark, sizeof(Mark) - 1, 0))
        skip("The volume keeps no mark on files: %lu\n", GetLastError());
    else
    {
        Registered = SUCCEEDED(CoCreateGuid(&HandlerClass)) && StringFromGUID2(&HandlerClass, Handler, _countof(Handler)) &&
                     FixtureKey(HKEY_CURRENT_USER, 0, Class, NULL);
        ok(Registered, "The type of the test could not be registered\n");
        if (Registered)
        {
            ok(RegSetKeyValueW(HKEY_CURRENT_USER, Preview, NULL, REG_SZ, Handler, (lstrlenW(Handler) + 1) * sizeof(WCHAR)) ==
               ERROR_SUCCESS, "The preview handler could not be registered\n");
            SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST | SHCNF_FLUSH, NULL, NULL);
            Result = CoRegisterClassObject(&HandlerClass, (IUnknown *)&Factory, CLSCTX_LOCAL_SERVER, REGCLS_MULTIPLEUSE, &Cookie);
            ok(Result == S_OK, "CoRegisterClassObject returned %#lx\n", Result);
            Hook = SetWinEventHook(EVENT_OBJECT_DESTROY, EVENT_OBJECT_NAMECHANGE, NULL, WindowEvent, 0, 0, WINEVENT_OUTOFCONTEXT);
            ok(Hook != NULL, "No event hook: %lu\n", GetLastError());
            if (Result == S_OK && Hook)
                TestFolder(First);
            if (Hook)
                UnhookWinEvent(Hook);
            if (Cookie)
                CoRevokeClassObject(Cookie);
            RegDeleteTreeW(HKEY_CURRENT_USER, Class);
            SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST | SHCNF_FLUSH, NULL, NULL);
        }
    }
    FixtureRemoveFolder(Directory);
    CoUninitialize();
}
