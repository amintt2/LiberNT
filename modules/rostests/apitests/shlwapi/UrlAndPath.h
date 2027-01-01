/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The checks of UrlAndPath.c, compiled once for each character set
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

static void NAME(TestUrl)(void)
{
    const CH *Url = T("http://server/page.htm#top");

    ok(FN(UrlCompare)(T("http://server/a"), T("http://server/a"), FALSE) == 0, "equal URLs differ\n");
    ok(FN(UrlCompare)(T("http://server/a"), T("http://server/b"), FALSE) < 0, "a is not before b\n");
    ok(FN(UrlCompare)(T("http://server/b"), T("http://server/a"), FALSE) > 0, "b is not after a\n");
    ok(FN(UrlCompare)(T("http://server/a/"), T("http://server/a"), TRUE) == 0, "the slash was not ignored\n");
    ok(FN(UrlCompare)(T("http://server/a/"), T("http://server/a"), FALSE) != 0, "the slash was ignored\n");

    ok(FN(UrlGetLocation)(Url) == Url + 22, "another location\n");
    ok(FN(UrlGetLocation)(T("http://server/page.htm")) == NULL, "a location without an anchor\n");

    ok(FN(UrlIsOpaque)(T("mailto:someone@example.com")), "mailto is not opaque\n");
    ok(!FN(UrlIsOpaque)(T("http://server/a")), "http is opaque\n");
    ok(!FN(UrlIsNoHistory)(T("http://server/a")), "http has no history\n");
}

static void NAME(TestPath)(void)
{
    static const CH Long[] = T("C:\\first folder\\second folder\\third folder\\file.txt");
    CH Path[MAX_PATH], Folder[MAX_PATH], Text[MAX_PATH];
    const CH *Folders[] = { Folder, NULL };
    HDC Dc = CreateCompatibleDC(NULL);
    HWND Dialog, Label;
    SIZE Size;
    RECT Rect;
    HANDLE File;
    DWORD Length;
    int Try;

    FN(lstrcpy)(Path, T("C:\\a.txt"));
    ok(FN(PathCompactPath)(Dc, Path, 1000), "a path that fits: failed\n");
    ok(EQUAL(Path, T("C:\\a.txt")), "a path that fits was changed\n");
    FN(lstrcpy)(Path, Long);
    FN(GetTextExtentPoint32)(Dc, Long, ARRAYSIZE(Long) - 1, &Size);
    ok(FN(PathCompactPath)(Dc, Path, Size.cx * 2 / 3), "failed\n");
    ok(FN(StrStr)(Path, T("...")) != NULL, "no ellipsis\n");
    ok(EQUAL(FN(PathFindFileName)(Path), T("file.txt")), "the file name is gone\n");
    FN(GetTextExtentPoint32)(Dc, Path, FN(lstrlen)(Path), &Size);
    FN(GetTextExtentPoint32)(Dc, Long, ARRAYSIZE(Long) - 1, (SIZE *)&Rect);
    ok(Size.cx <= Rect.left * 2 / 3, "%ld is wider than %ld\n", Size.cx, Rect.left * 2 / 3);
    ok(!FN(PathCompactPath)(Dc, NULL, 100), "no path: succeeded\n");

    /* A dialog item gets the same text as a path compacted to its width */
    Dialog = FN(CreateWindow)(T("#32770"), NULL, WS_POPUP, 0, 0, 300, 100, NULL, NULL, NULL, NULL);
    Label = FN(CreateWindow)(T("static"), NULL, WS_CHILD | WS_VISIBLE, 0, 0, 120, 20, Dialog, (HMENU)77, NULL, NULL);
    FN(PathSetDlgItemPath)(Dialog, 77, T("C:\\a.txt"));
    FN(GetWindowText)(Label, Text, MAX_PATH);
    ok(EQUAL(Text, T("C:\\a.txt")), "a path that fits was changed\n");
    FN(PathSetDlgItemPath)(Dialog, 77, Long);
    FN(GetWindowText)(Label, Text, MAX_PATH);
    ok(FN(StrStr)(Text, T("...")) != NULL, "no ellipsis in the item\n");
    DestroyWindow(Dialog);
    DeleteDC(Dc);

    /* A new folder with a new file */
    Length = FN(GetTempPath)(MAX_PATH, Text);
    /* 64 characters are enough for the name of the folder and the names in it */
    ok(Length && Length < MAX_PATH - 64, "a temporary directory of %lu characters\n", Length);
    if (!Length || Length >= MAX_PATH - 64)
        return;
    for (Try = 0; Try < 100; Try++)
    {
        FN(wsprintf)(Folder, T("%sUrlAndPath_%lx_%x"), Text, GetCurrentProcessId(), Try);
        if (FN(CreateDirectory)(Folder, NULL))
            break;
        if (GetLastError() != ERROR_ALREADY_EXISTS)
            Try = 100;
    }
    ok(Try < 100, "no folder for the test, error %lu\n", GetLastError());
    if (Try >= 100)
        return;
    FN(PathCombine)(Path, Folder, T("only here.txt"));
    File = FN(CreateFile)(Path, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    ok(File != INVALID_HANDLE_VALUE, "no file, error %lu\n", GetLastError());
    if (File == INVALID_HANDLE_VALUE)
    {
        FN(RemoveDirectory)(Folder);
        return;
    }
    CloseHandle(File);

    FN(lstrcpy)(Text, T("only here.txt"));
    ok(!FN(PathFindOnPath)(Text, NULL), "the file is in the standard folders\n");
    FN(lstrcpy)(Text, T("only here.txt"));
    ok(FN(PathFindOnPath)(Text, Folders), "the file was not found\n");
    ok(EQUAL(Text, Path), "another file was found\n");
    FN(lstrcpy)(Text, T("kernel32.dll"));
    ok(FN(PathFindOnPath)(Text, NULL), "kernel32 was not found\n");
    ok(FN(PathFileExists)(Text) && !FN(PathIsRelative)(Text), "no full path\n");

    /* A folder is a system folder by its read-only or its system attribute */
    ok(FN(PathMakeSystemFolder)(Folder), "failed, error %lu\n", GetLastError());
    ok(FN(GetFileAttributes)(Folder) & (FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_READONLY), "no attribute\n");
    ok(FN(PathIsSystemFolder)(Folder, 0), "not a system folder\n");
    ok(FN(PathUnmakeSystemFolder)(Folder), "failed, error %lu\n", GetLastError());
    ok(!(FN(GetFileAttributes)(Folder) & (FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_READONLY)), "the attribute is still there\n");
    ok(!FN(PathIsSystemFolder)(Folder, 0), "still a system folder\n");
    FN(PathCombine)(Text, Folder, T("no such folder"));
    ok(!FN(PathMakeSystemFolder)(Text), "a missing folder: succeeded\n");
    ok(!FN(PathUnmakeSystemFolder)(Text), "a missing folder: succeeded\n");

    FN(DeleteFile)(Path);
    FN(RemoveDirectory)(Folder);
}
