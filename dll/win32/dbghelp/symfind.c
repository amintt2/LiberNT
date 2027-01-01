/*
 * PROJECT:     LiberNT Debug Help Library
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     Home directory and search for image and .dbg files
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <string.h>

#include "dbghelp_private.h"
#include "wine/debug.h"

WINE_DEFAULT_DEBUG_CHANNEL(dbghelp);

static WCHAR home_directory[MAX_PATH];
static char  home_directoryA[MAX_PATH];

static BOOL is_writable_directory(const WCHAR *dir)
{
    WCHAR file[MAX_PATH];
    DWORD attributes = GetFileAttributesW(dir);

    if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY)) return FALSE;
    if (!GetTempFileNameW(dir, L"dbg", 0, file)) return FALSE;
    DeleteFileW(file);
    return TRUE;
}

static BOOL set_home_directory(const WCHAR *dir)
{
    WCHAR path[MAX_PATH], *end;
    HMODULE module;
    DWORD len;

    if (dir)
    {
        len = GetFullPathNameW(dir, ARRAY_SIZE(path), path, NULL);
        if (!len) return FALSE;
        if (len >= ARRAY_SIZE(path))
        {
            SetLastError(ERROR_FILENAME_EXCED_RANGE);
            return FALSE;
        }
    }
    else
    {
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                (const WCHAR *)&home_directory, &module))
            return FALSE;
        len = GetModuleFileNameW(module, path, ARRAY_SIZE(path));
        if (!len || len >= ARRAY_SIZE(path) || !(end = wcsrchr(path, '\\'))) return FALSE;
        *end = 0;
    }
    if (!is_writable_directory(path))
    {
        len = GetEnvironmentVariableW(L"ProgramData", path, ARRAY_SIZE(path));
        if (!len || len + wcslen(L"\\Dbg") >= ARRAY_SIZE(path))
        {
            SetLastError(ERROR_PATH_NOT_FOUND);
            return FALSE;
        }
        wcscat(path, L"\\Dbg");
    }
    if (!SetEnvironmentVariableW(L"DBGHELP_HOMEDIR", path)) return FALSE;
    wcscpy(home_directory, path);
    return TRUE;
}

static BOOL get_home_directory(void)
{
    DWORD len;

    if (home_directory[0]) return TRUE;
    len = GetEnvironmentVariableW(L"DBGHELP_HOMEDIR", home_directory, ARRAY_SIZE(home_directory));
    if (len && len < ARRAY_SIZE(home_directory)) return TRUE;
    home_directory[0] = 0;
    return set_home_directory(NULL);
}

/******************************************************************
 *		SymSetHomeDirectoryW (DBGHELP.@)
 */
PWSTR WINAPI SymSetHomeDirectoryW(HANDLE hProcess, PCWSTR dir)
{
    TRACE("(%p %s)\n", hProcess, debugstr_w(dir));

    if (!set_home_directory(dir && *dir ? dir : NULL)) return NULL;
    return dir ? (WCHAR *)dir : home_directory;
}

/******************************************************************
 *		SymSetHomeDirectory (DBGHELP.@)
 */
PCHAR WINAPI SymSetHomeDirectory(HANDLE hProcess, PCSTR dir)
{
    WCHAR dirW[MAX_PATH];

    TRACE("(%p %s)\n", hProcess, debugstr_a(dir));

    if (dir && !MultiByteToWideChar(CP_ACP, 0, dir, -1, dirW, ARRAY_SIZE(dirW)))
    {
        SetLastError(ERROR_FILENAME_EXCED_RANGE);
        return NULL;
    }
    if (!SymSetHomeDirectoryW(hProcess, dir ? dirW : NULL)) return NULL;
    if (dir) return (char *)dir;
    if (!WideCharToMultiByte(CP_ACP, 0, home_directory, -1, home_directoryA, ARRAY_SIZE(home_directoryA), NULL, NULL))
        return NULL;
    return home_directoryA;
}

/******************************************************************
 *		SymGetHomeDirectoryW (DBGHELP.@)
 */
PWSTR WINAPI SymGetHomeDirectoryW(DWORD type, PWSTR dir, size_t size)
{
    const WCHAR *sub;

    TRACE("(%lu %p %Iu)\n", type, dir, size);

    switch (type)
    {
    case hdBase: sub = L""; break;
    case hdSym:  sub = L"\\sym"; break;
    case hdSrc:  sub = L"\\src"; break;
    default:     sub = NULL; break;
    }
    if (!sub || !dir)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    if (!get_home_directory()) return NULL;
    if (wcslen(home_directory) + wcslen(sub) >= size)
    {
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return NULL;
    }
    wcscpy(dir, home_directory);
    if (*sub && dir[wcslen(dir) - 1] == '\\') sub++;
    wcscat(dir, sub);
    return dir;
}

/******************************************************************
 *		SymGetHomeDirectory (DBGHELP.@)
 */
PCHAR WINAPI SymGetHomeDirectory(DWORD type, PSTR dir, size_t size)
{
    WCHAR dirW[MAX_PATH + 4];
    int len;

    if (!dir)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    if (!SymGetHomeDirectoryW(type, dirW, ARRAY_SIZE(dirW))) return NULL;
    len = WideCharToMultiByte(CP_ACP, 0, dirW, -1, NULL, 0, NULL, NULL);
    if (!len || len > size)
    {
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return NULL;
    }
    WideCharToMultiByte(CP_ACP, 0, dirW, -1, dir, len, NULL, NULL);
    return dir;
}

struct find_file
{
    PFIND_DEBUG_FILE_CALLBACKW cb;
    void                      *user;
    HANDLE                     handle;
    WCHAR                      path[MAX_PATH];
};

/* path is dir[0..dir_len), sub1, sub2 and name put together */
static BOOL try_file(struct find_file *find, const WCHAR *dir, size_t dir_len, const WCHAR *sub1,
                     const WCHAR *sub2, const WCHAR *name)
{
    WCHAR path[MAX_PATH], *out;
    DWORD len;

    if (dir_len + wcslen(sub1) + wcslen(sub2) + wcslen(name) + 2 >= ARRAY_SIZE(path)) return FALSE;
    memcpy(path, dir, dir_len * sizeof(WCHAR));
    out = path + dir_len;
    if (dir_len && out[-1] != '\\' && out[-1] != '/') *out++ = '\\';
    wcscpy(out, sub1);
    wcscat(out, sub2);
    if (*sub2) wcscat(out, L"\\");
    wcscat(out, name);

    len = GetFullPathNameW(path, ARRAY_SIZE(find->path), find->path, NULL);
    if (!len || len >= ARRAY_SIZE(find->path)) return FALSE;
    find->handle = CreateFileW(find->path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                               FILE_ATTRIBUTE_NORMAL, NULL);
    if (find->handle == INVALID_HANDLE_VALUE) return FALSE;
    if (!find->cb || find->cb(find->handle, find->path, find->user)) return TRUE;
    CloseHandle(find->handle);
    return FALSE;
}

static BOOL is_full_path(const WCHAR *name)
{
    return name[0] == '\\' || name[0] == '/' || (name[0] && name[1] == ':');
}

static const WCHAR *next_directory(const WCHAR *dir, size_t *len)
{
    while (*dir == ';') dir++;
    *len = wcscspn(dir, L";");
    return *len ? dir : NULL;
}

static BOOL finish_search(const struct find_file *find, BOOL found, WCHAR *out)
{
    if (!found)
    {
        SetLastError(ERROR_FILE_NOT_FOUND);
        return FALSE;
    }
    if (out) wcscpy(out, find->path);
    return TRUE;
}

/******************************************************************
 *		FindDebugInfoFileExW (DBGHELP.@)
 */
HANDLE WINAPI FindDebugInfoFileExW(PCWSTR FileName, PCWSTR SymbolPath, PWSTR DebugFilePath,
                                   PFIND_DEBUG_FILE_CALLBACKW Callback, PVOID CallerData)
{
    struct find_file find = { Callback, CallerData };
    WCHAR name[MAX_PATH], ext[MAX_PATH], *dot;
    const WCHAR *dir, *base;
    BOOL found = FALSE;
    size_t len;

    TRACE("(%s %s %p %p %p)\n", debugstr_w(FileName), debugstr_w(SymbolPath), DebugFilePath, Callback, CallerData);

    if (!FileName || !*FileName || !DebugFilePath || wcslen(FileName) + wcslen(L".dbg") >= ARRAY_SIZE(name))
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    wcscpy(name, FileName);
    ext[0] = 0;
    if (!(dot = wcsrchr(file_name(name), '.')))
        wcscat(name, L".dbg");
    else if (wcsicmp(dot, L".dbg"))
    {
        wcscpy(ext, dot + 1);
        wcscpy(dot, L".dbg");
    }
    base = file_name(name);

    for (dir = SymbolPath; !found && dir && (dir = next_directory(dir, &len)); dir += len)
    {
        if (ext[0])
            found = try_file(&find, dir, len, L"Symbols\\", ext, base) || try_file(&find, dir, len, L"", ext, base);
        else if (base != name && !is_full_path(name))
            found = try_file(&find, dir, len, L"", L"", name);
        if (!found) found = try_file(&find, dir, len, L"", L"", base);
    }
    if (!found) found = try_file(&find, L"", 0, L"", L"", name);
    return finish_search(&find, found, DebugFilePath) ? find.handle : NULL;
}

/******************************************************************
 *		FindExecutableImageExW (DBGHELP.@)
 */
HANDLE WINAPI FindExecutableImageExW(PCWSTR FileName, PCWSTR SymbolPath, PWSTR ImageFilePath,
                                     PFIND_EXE_FILE_CALLBACKW Callback, PVOID user)
{
    struct find_file find = { Callback, user };
    const WCHAR *dir;
    BOOL found = FALSE;
    size_t len;

    TRACE("(%s %s %p %p %p)\n", debugstr_w(FileName), debugstr_w(SymbolPath), ImageFilePath, Callback, user);

    if (!FileName || !*FileName || !ImageFilePath)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    if (is_full_path(FileName))
        found = try_file(&find, L"", 0, L"", L"", FileName);
    else if (!SymbolPath)
    {
        WCHAR path[MAX_PATH];

        len = SearchPathW(NULL, FileName, NULL, ARRAY_SIZE(path), path, NULL);
        found = len && len < ARRAY_SIZE(path) && try_file(&find, L"", 0, L"", L"", path);
    }
    else
    {
        for (dir = SymbolPath; !found && (dir = next_directory(dir, &len)); dir += len)
            found = try_file(&find, dir, len, L"", L"", FileName);
    }
    return finish_search(&find, found, ImageFilePath) ? find.handle : NULL;
}

struct find_callbackA
{
    PFIND_DEBUG_FILE_CALLBACK cb;
    void                     *user;
};

static BOOL CALLBACK find_file_WtoA(HANDLE file, PCWSTR path, PVOID user)
{
    struct find_callbackA *callback = user;
    char pathA[MAX_PATH * 2];

    if (!WideCharToMultiByte(CP_ACP, 0, path, -1, pathA, ARRAY_SIZE(pathA), NULL, NULL)) return FALSE;
    return callback->cb(file, pathA, callback->user);
}

typedef HANDLE (WINAPI *find_functionW)(PCWSTR, PCWSTR, PWSTR, PFIND_DEBUG_FILE_CALLBACKW, PVOID);

static HANDLE find_fileA(find_functionW function, const char *name, const char *dirs, const WCHAR *dirsW, char *out,
                         PFIND_DEBUG_FILE_CALLBACK cb, void *user)
{
    struct find_callbackA callback = { cb, user };
    WCHAR nameW[MAX_PATH], outW[MAX_PATH], *allocated = NULL;
    HANDLE handle;
    int len;

    if (!name || !out || !MultiByteToWideChar(CP_ACP, 0, name, -1, nameW, ARRAY_SIZE(nameW)))
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    if (dirs)
    {
        len = MultiByteToWideChar(CP_ACP, 0, dirs, -1, NULL, 0);
        if (!(allocated = HeapAlloc(GetProcessHeap(), 0, len * sizeof(WCHAR))))
        {
            SetLastError(ERROR_NOT_ENOUGH_MEMORY);
            return NULL;
        }
        MultiByteToWideChar(CP_ACP, 0, dirs, -1, allocated, len);
        dirsW = allocated;
    }
    handle = function(nameW, dirsW, outW, cb ? find_file_WtoA : NULL, &callback);
    HeapFree(GetProcessHeap(), 0, allocated);
    if (handle && !WideCharToMultiByte(CP_ACP, 0, outW, -1, out, MAX_PATH + 1, NULL, NULL))
    {
        CloseHandle(handle);
        SetLastError(ERROR_FILENAME_EXCED_RANGE);
        handle = NULL;
    }
    return handle;
}

/******************************************************************
 *		FindDebugInfoFileEx (DBGHELP.@)
 */
HANDLE WINAPI FindDebugInfoFileEx(PCSTR FileName, PCSTR SymbolPath, PSTR DebugFilePath,
                                  PFIND_DEBUG_FILE_CALLBACK Callback, PVOID CallerData)
{
    return find_fileA(FindDebugInfoFileExW, FileName, SymbolPath, NULL, DebugFilePath, Callback, CallerData);
}

/******************************************************************
 *		FindExecutableImageEx (DBGHELP.@)
 */
HANDLE WINAPI FindExecutableImageEx(PCSTR FileName, PCSTR SymbolPath, PSTR ImageFilePath,
                                    PFIND_EXE_FILE_CALLBACK Callback, PVOID user)
{
    return find_fileA(FindExecutableImageExW, FileName, SymbolPath, NULL, ImageFilePath, Callback, user);
}

/******************************************************************
 *		SymFindDebugInfoFileW (DBGHELP.@)
 */
HANDLE WINAPI SymFindDebugInfoFileW(HANDLE hProcess, PCWSTR FileName, PWSTR DebugFilePath,
                                    PFIND_DEBUG_FILE_CALLBACKW Callback, PVOID CallerData)
{
    struct process *pcs = process_find_by_handle(hProcess);

    if (!pcs) return NULL;
    return FindDebugInfoFileExW(FileName, pcs->search_path, DebugFilePath, Callback, CallerData);
}

/******************************************************************
 *		SymFindDebugInfoFile (DBGHELP.@)
 */
HANDLE WINAPI SymFindDebugInfoFile(HANDLE hProcess, PCSTR FileName, PSTR DebugFilePath,
                                   PFIND_DEBUG_FILE_CALLBACK Callback, PVOID CallerData)
{
    struct process *pcs = process_find_by_handle(hProcess);

    if (!pcs) return NULL;
    return find_fileA(FindDebugInfoFileExW, FileName, NULL, pcs->search_path, DebugFilePath, Callback, CallerData);
}

/******************************************************************
 *		SymFindExecutableImageW (DBGHELP.@)
 */
HANDLE WINAPI SymFindExecutableImageW(HANDLE hProcess, PCWSTR FileName, PWSTR ImageFilePath,
                                      PFIND_EXE_FILE_CALLBACKW Callback, PVOID CallerData)
{
    struct process *pcs = process_find_by_handle(hProcess);

    if (!pcs) return NULL;
    return FindExecutableImageExW(FileName, pcs->search_path, ImageFilePath, Callback, CallerData);
}

/******************************************************************
 *		SymFindExecutableImage (DBGHELP.@)
 */
HANDLE WINAPI SymFindExecutableImage(HANDLE hProcess, PCSTR FileName, PSTR ImageFilePath,
                                     PFIND_EXE_FILE_CALLBACK Callback, PVOID CallerData)
{
    struct process *pcs = process_find_by_handle(hProcess);

    if (!pcs) return NULL;
    return find_fileA(FindExecutableImageExW, FileName, NULL, pcs->search_path, ImageFilePath, Callback, CallerData);
}
