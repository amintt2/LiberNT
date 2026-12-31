/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the URL cache groups and the filtered cache enumeration
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <windows.h>
#include <wininet.h>

static const char UrlA[] = "http://libernt-groups.test/a";
static const char UrlB[] = "http://libernt-groups.test/A";
static const char UrlC[] = "http://libernt-groups.test/c";

static union
{
    INTERNET_CACHE_ENTRY_INFOA Info;
    char Bytes[8192];
} Entry;

static BOOL
AddEntry(const char *Url)
{
    static const char Data[1500] = "data";
    char Path[MAX_PATH];
    FILETIME Zero = { 0 };
    DWORD Written;
    HANDLE File;
    BOOL Ret;

    Ret = CreateUrlCacheEntryA(Url, 0, "txt", Path, 0);
    ok(Ret, "%s: error %lu\n", Url, GetLastError());
    if (!Ret)
        return FALSE;
    File = CreateFileA(Path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    ok(File != INVALID_HANDLE_VALUE, "error %lu\n", GetLastError());
    if (File == INVALID_HANDLE_VALUE)
        return FALSE;
    WriteFile(File, Data, sizeof(Data), &Written, NULL);
    CloseHandle(File);
    Ret = CommitUrlCacheEntryA(Url, Path, Zero, Zero, NORMAL_CACHE_ENTRY, NULL, 0, "txt", NULL);
    ok(Ret, "%s: error %lu\n", Url, GetLastError());
    return Ret;
}

static BOOL
IsCached(const char *Url)
{
    DWORD Size = sizeof(Entry);

    return GetUrlCacheEntryInfoA(Url, &Entry.Info, &Size);
}

static DWORD
Enumerate(DWORD Filter, GROUPID Group)
{
    DWORD Size = sizeof(Entry), Found = 0;
    HANDLE Find;

    SetLastError(0xdead);
    Find = FindFirstUrlCacheEntryExA(NULL, 0, Filter, Group, &Entry.Info, &Size, NULL, NULL, NULL);
    if (!Find)
    {
        ok_dec(GetLastError(), ERROR_NO_MORE_FILES);
        return 0;
    }
    do
    {
        if (!strcmp(Entry.Info.lpszSourceUrlName, UrlA)) Found |= 1;
        else if (!strcmp(Entry.Info.lpszSourceUrlName, UrlB)) Found |= 2;
        else if (!strcmp(Entry.Info.lpszSourceUrlName, UrlC)) Found |= 4;
        else if (Group) Found |= 8;
        Size = sizeof(Entry);
    } while (FindNextUrlCacheEntryExA(Find, &Entry.Info, &Size, NULL, NULL, NULL));
    ok(FindCloseUrlCache(Find), "error %lu\n", GetLastError());
    return Found;
}

static DWORD
CountGroup(GROUPID Wanted)
{
    DWORD Count = 0;
    HANDLE Find;
    GROUPID Id;

    Find = FindFirstUrlCacheGroup(0, CACHEGROUP_SEARCH_ALL, NULL, 0, &Id, NULL);
    if (!Find)
        return 0;
    do
    {
        if (Id == Wanted)
            Count++;
    } while (FindNextUrlCacheGroup(Find, &Id, NULL));
    ok(FindCloseUrlCache(Find), "error %lu\n", GetLastError());
    return Count;
}

static void
TestAttributes(GROUPID Group)
{
    INTERNET_CACHE_GROUP_INFOW Info = { 0 };
    INTERNET_CACHE_GROUP_INFOA InfoA;
    DWORD Size;

    Info.dwGroupSize = sizeof(Info);
    Info.dwDiskQuota = 77;
    Info.dwOwnerStorage[0] = 0x11223344;
    Info.dwOwnerStorage[3] = 0x55667788;
    lstrcpyW(Info.szGroupName, L"libernt group");
    ok(SetUrlCacheGroupAttributeW(Group, 0, CACHEGROUP_READWRITE_MASK, &Info, NULL), "error %lu\n", GetLastError());

    Size = 0;
    SetLastError(0xdead);
    ok(!GetUrlCacheGroupAttributeW(Group, 0, CACHEGROUP_ATTRIBUTE_GET_ALL, NULL, &Size, NULL), "No buffer is accepted\n");
    ok_dec(GetLastError(), ERROR_INSUFFICIENT_BUFFER);
    ok_dec(Size, sizeof(Info));

    memset(&Info, 0xcc, sizeof(Info));
    ok(GetUrlCacheGroupAttributeW(Group, 0, CACHEGROUP_ATTRIBUTE_GET_ALL, &Info, &Size, NULL),
       "error %lu\n", GetLastError());
    ok_dec(Info.dwDiskQuota, 77);
    ok_hex(Info.dwOwnerStorage[0], 0x11223344);
    ok_hex(Info.dwOwnerStorage[3], 0x55667788);
    ok_wstr(Info.szGroupName, L"libernt group");
    ok_dec(Info.dwDiskUsage, 3);

    Size = sizeof(InfoA);
    memset(&InfoA, 0xcc, sizeof(InfoA));
    ok(GetUrlCacheGroupAttributeA(Group, 0, CACHEGROUP_ATTRIBUTE_GROUPNAME, &InfoA, &Size, NULL),
       "error %lu\n", GetLastError());
    ok_str(InfoA.szGroupName, "libernt group");
}

START_TEST(CacheGroups)
{
    GROUPID First, Second, IdOnly;

    if (!AddEntry(UrlA) || !AddEntry(UrlB) || !AddEntry(UrlC))
        return;

    First = CreateUrlCacheGroup(0, NULL);
    Second = CreateUrlCacheGroup(0, NULL);
    IdOnly = CreateUrlCacheGroup(CACHEGROUP_FLAG_GIDONLY, NULL);
    ok(First && Second && IdOnly, "No group identifier, error %lu\n", GetLastError());
    ok(First != Second && First != IdOnly && Second != IdOnly, "An identifier is used twice\n");
    ok_dec(CountGroup(First), 1);
    ok_dec(CountGroup(Second), 1);
    ok_dec(CountGroup(IdOnly), 0);

    ok(SetUrlCacheEntryGroupA(UrlA, INTERNET_CACHE_GROUP_ADD, First, NULL, 0, NULL), "error %lu\n", GetLastError());
    ok(SetUrlCacheEntryGroupW(L"http://libernt-groups.test/A", INTERNET_CACHE_GROUP_ADD, First, NULL, 0, NULL),
       "error %lu\n", GetLastError());
    ok(SetUrlCacheEntryGroupA(UrlB, INTERNET_CACHE_GROUP_ADD, Second, NULL, 0, NULL), "error %lu\n", GetLastError());
    SetLastError(0xdead);
    ok(!SetUrlCacheEntryGroupA("http://libernt-groups.test/none", INTERNET_CACHE_GROUP_ADD, First, NULL, 0, NULL),
       "An uncached URL is accepted\n");
    ok_dec(GetLastError(), ERROR_FILE_NOT_FOUND);

    ok_hex(Enumerate(0, First), 3);
    ok_hex(Enumerate(NORMAL_CACHE_ENTRY, First), 3);
    ok_hex(Enumerate(COOKIE_CACHE_ENTRY, First), 0);
    ok_hex(Enumerate(0, Second), 2);
    ok_hex(Enumerate(0, 0), 4);

    TestAttributes(First);

    ok(SetUrlCacheEntryGroupA(UrlA, INTERNET_CACHE_GROUP_REMOVE, First, NULL, 0, NULL), "error %lu\n", GetLastError());
    ok_hex(Enumerate(0, First), 2);
    ok_hex(Enumerate(0, 0), 5);
    ok(SetUrlCacheEntryGroupA(UrlA, INTERNET_CACHE_GROUP_ADD, First, NULL, 0, NULL), "error %lu\n", GetLastError());

    ok(DeleteUrlCacheGroup(First, CACHEGROUP_FLAG_FLUSHURL_ONDELETE, NULL), "error %lu\n", GetLastError());
    ok_dec(CountGroup(First), 0);
    ok(!IsCached(UrlA), "The entry of the deleted group is still cached\n");
    ok(IsCached(UrlB), "An entry of another group was deleted\n");
    ok(!DeleteUrlCacheGroup(First, 0, NULL), "A group was deleted twice\n");

    ok(DeleteUrlCacheGroup(Second, 0, NULL), "error %lu\n", GetLastError());
    ok(IsCached(UrlB), "The entry was deleted without the flush flag\n");
    ok_hex(Enumerate(0, 0) & 6, 6);

    DeleteUrlCacheEntryA(UrlB);
    DeleteUrlCacheEntryA(UrlC);
}
