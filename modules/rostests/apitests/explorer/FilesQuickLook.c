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

#define QUICK_CLASS L"CabinetQuickLook"
#define TEST_CLASSES L"Software\\Classes\\.lntquick"
#define TEST_HANDLER L"{5B0C7C4E-6C0B-4B52-9E0B-6A5C0C9E3D17}"
#define PREVIEW_KEY TEST_CLASSES L"\\ShellEx\\{8895b1c6-b41f-4c1c-a562-0d564250836f}"

static const CLSID HandlerClass = { 0x5B0C7C4E, 0x6C0B, 0x4B52, { 0x9E, 0x0B, 0x6A, 0x5C, 0x0C, 0x9E, 0x3D, 0x17 } };

static HWND Browser, Quick;
static ULONG Shown, Requests;
static BOOL FolderGone;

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

static VOID CALLBACK
WindowEvent(HWINEVENTHOOK Hook, DWORD Event, HWND Window, LONG Object, LONG Child, DWORD Thread, DWORD Time)
{
    WCHAR Class[32];

    if (Object != OBJID_WINDOW || Child != CHILDID_SELF)
        return;
    if (Event == EVENT_OBJECT_DESTROY)
    {
        if (Window == Quick)
            Quick = NULL;
        else if (Window == Browser)
            FolderGone = TRUE;
    }
    else if (Event == EVENT_OBJECT_SHOW && GetClassNameW(Window, Class, _countof(Class)))
    {
        if (!lstrcmpW(Class, QUICK_CLASS))
        {
            Quick = Window;
            Shown++;
        }
        else if (!Browser && !lstrcmpW(Class, L"CabinetWClass"))
            Browser = Window;
    }
    PostThreadMessageW(GetCurrentThreadId(), WM_NULL, 0, 0);
}

static VOID
HandleMessage(VOID)
{
    MSG Message;

    if (GetMessageW(&Message, NULL, 0, 0) > 0)
        DispatchMessageW(&Message);
}

static BOOL CALLBACK
FindList(HWND Window, LPARAM Param)
{
    WCHAR Class[32];

    if (!GetClassNameW(Window, Class, _countof(Class)) || lstrcmpiW(Class, WC_LISTVIEWW) ||
        !GetClassNameW(GetParent(Window), Class, _countof(Class)) || lstrcmpiW(Class, L"SHELLDLL_DefView"))
        return TRUE;
    *(HWND *)Param = Window;
    return FALSE;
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
WriteText(PCWSTR Path, PCSTR Text)
{
    HANDLE File = CreateFileW(Path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    DWORD Written;
    BOOL Result;

    if (File == INVALID_HANDLE_VALUE)
        return FALSE;
    Result = WriteFile(File, Text, strlen(Text), &Written, NULL);
    CloseHandle(File);
    return Result;
}

static VOID
CheckQuickLook(HWND List)
{
    HWND Focus = FocusOf(List);
    ULONG Before = Requests, Opened;

    PostMessageW(List, WM_KEYDOWN, VK_SPACE, 1);
    while (!Quick)
        HandleMessage();
    ok(QuickTitle() == L'a', "The space key opened '%lc'\n", QuickTitle());
    ok(FocusOf(List) == Focus, "The focus moved from %p to %p\n", Focus, FocusOf(List));
    ok(GetWindow(Quick, GW_OWNER) == Browser, "The window belongs to %p\n", GetWindow(Quick, GW_OWNER));
    ok(Requests == Before, "A file from the Internet reached a preview handler\n");

    PostMessageW(List, WM_KEYDOWN, VK_END, 1);
    while (Requests == Before)
        HandleMessage();
    ok(QuickTitle() == L'b', "The next file is shown as '%lc'\n", QuickTitle());
    ok(Shown == 1, "The window was shown %lu times\n", Shown);

    PostMessageW(List, WM_KEYDOWN, VK_ESCAPE, 1);
    while (Quick)
        HandleMessage();
    ok(IsWindow(Browser), "Escape closed the folder\n");

    PostMessageW(List, WM_KEYDOWN, VK_SPACE, 1);
    while (!Quick)
        HandleMessage();
    PostMessageW(List, WM_KEYDOWN, VK_SPACE, 1);
    while (Quick)
        HandleMessage();

    PostMessageW(List, WM_KEYDOWN, VK_SPACE, 1);
    while (!Quick)
        HandleMessage();
    PostMessageW(Quick, WM_KEYDOWN, VK_ESCAPE, 1);
    while (Quick)
        HandleMessage();

    Opened = Shown;
    PostMessageW(List, WM_KEYDOWN, 'B', 1);
    PostMessageW(List, WM_KEYDOWN, VK_SPACE, 1);
    PostMessageW(Browser, WM_CLOSE, 0, 0);
    while (!FolderGone)
        HandleMessage();
    ok(Shown == Opened, "A space typed in a name opened the window\n");
}

START_TEST(FilesQuickLook)
{
    WCHAR Directory[MAX_PATH], Marked[MAX_PATH], Plain[MAX_PATH], Stream[MAX_PATH];
    PIDLIST_ABSOLUTE Parent = NULL, Item = NULL;
    PCUITEMID_CHILD Child;
    HWINEVENTHOOK Hook;
    HWND List = NULL;
    DWORD Cookie = 0;
    HRESULT Result;

    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    GetTempPathW(_countof(Directory), Directory);
    StringCchCatW(Directory, _countof(Directory), L"lntquicklook");
    CreateDirectoryW(Directory, NULL);
    StringCchPrintfW(Marked, _countof(Marked), L"%s\\a.lntquick", Directory);
    StringCchPrintfW(Plain, _countof(Plain), L"%s\\b.lntquick", Directory);
    StringCchPrintfW(Stream, _countof(Stream), L"%s:Zone.Identifier", Marked);
    ok(WriteText(Marked, "a") && WriteText(Plain, "b"), "The files could not be written: %lu\n", GetLastError());
    if (!WriteText(Stream, "[ZoneTransfer]\r\nZoneId=3\r\n"))
    {
        skip("The volume keeps no mark on files: %lu\n", GetLastError());
        goto Files;
    }
    ok(RegSetKeyValueW(HKEY_CURRENT_USER, PREVIEW_KEY, NULL, REG_SZ, TEST_HANDLER, sizeof(TEST_HANDLER)) == ERROR_SUCCESS,
       "The preview handler could not be registered\n");
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST | SHCNF_FLUSH, NULL, NULL);
    Result = CoRegisterClassObject(&HandlerClass, (IUnknown *)&Factory, CLSCTX_LOCAL_SERVER, REGCLS_MULTIPLEUSE, &Cookie);
    ok(Result == S_OK, "CoRegisterClassObject returned %#lx\n", Result);
    Hook = SetWinEventHook(EVENT_OBJECT_DESTROY, EVENT_OBJECT_SHOW, NULL, WindowEvent, 0, 0, WINEVENT_OUTOFCONTEXT);
    ok(Hook != NULL, "No event hook: %lu\n", GetLastError());
    Parent = ILCreateFromPathW(Directory);
    Item = ILCreateFromPathW(Marked);
    if (Result == S_OK && Hook && Parent && Item)
    {
        Child = ILFindLastID(Item);
        Result = SHOpenFolderAndSelectItems(Parent, 1, &Child, 0);
        ok(Result == S_OK, "SHOpenFolderAndSelectItems returned %#lx\n", Result);
        while (Result == S_OK && !Browser)
            HandleMessage();
        if (Browser)
            EnumChildWindows(Browser, FindList, (LPARAM)&List);
        ok(List != NULL, "The folder window has no list\n");
        if (List)
            CheckQuickLook(List);
        else if (Browser)
            PostMessageW(Browser, WM_CLOSE, 0, 0);
    }
    ILFree(Item);
    ILFree(Parent);
    if (Hook)
        UnhookWinEvent(Hook);
    if (Cookie)
        CoRevokeClassObject(Cookie);
    RegDeleteTreeW(HKEY_CURRENT_USER, TEST_CLASSES);
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST | SHCNF_FLUSH, NULL, NULL);
Files:
    DeleteFileW(Marked);
    DeleteFileW(Plain);
    RemoveDirectoryW(Directory);
    CoUninitialize();
}
