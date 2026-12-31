/*
 * PROJECT:     LiberNT Debug Help Library
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     Stepping through symbols by address, lookup of lines by file and bulk type queries
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdlib.h>
#include <string.h>

#include "dbghelp_private.h"
#include "wine/debug.h"

WINE_DEFAULT_DEBUG_CHANNEL(dbghelp);

struct symbol_order
{
    DWORD64 addr;
    DWORD   size;
    DWORD   index;
    DWORD   tag;
};

static WCHAR *str_AtoW(const char *str)
{
    int len = MultiByteToWideChar(CP_ACP, 0, str, -1, NULL, 0);
    WCHAR *strW = HeapAlloc(GetProcessHeap(), 0, len * sizeof(WCHAR));

    if (strW) MultiByteToWideChar(CP_ACP, 0, str, -1, strW, len);
    else SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    return strW;
}

static char *str_WtoA(const WCHAR *str)
{
    int len = WideCharToMultiByte(CP_ACP, 0, str, -1, NULL, 0, NULL, NULL);
    char *strA = HeapAlloc(GetProcessHeap(), 0, len);

    if (strA) WideCharToMultiByte(CP_ACP, 0, str, -1, strA, len, NULL, NULL);
    else SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    return strA;
}

struct collect_symbols
{
    const struct module *module;
    struct symbol_order *order;
    unsigned             count;
    unsigned             allocated;
    BOOL                 failed;
};

static BOOL CALLBACK collect_symbols_cb(PSYMBOL_INFO info, ULONG size, PVOID user)
{
    struct collect_symbols *collect = user;

    if (info->Flags & SYMFLAG_TLSREL) return TRUE;
    if (info->Address < collect->module->module.BaseOfImage ||
        info->Address - collect->module->module.BaseOfImage >= collect->module->module.ImageSize)
        return TRUE;

    if (collect->count == collect->allocated)
    {
        unsigned allocated = collect->allocated ? collect->allocated * 2 : 256;
        struct symbol_order *order;

        if (collect->order)
            order = HeapReAlloc(GetProcessHeap(), 0, collect->order, allocated * sizeof(*order));
        else
            order = HeapAlloc(GetProcessHeap(), 0, allocated * sizeof(*order));
        if (!order)
        {
            collect->failed = TRUE;
            return FALSE;
        }
        collect->order = order;
        collect->allocated = allocated;
    }
    collect->order[collect->count].addr = info->Address;
    collect->order[collect->count].size = info->Size;
    collect->order[collect->count].index = info->Index;
    collect->order[collect->count].tag = info->Tag;
    collect->count++;
    return TRUE;
}

static int __cdecl symbol_order_cmp(const void *p1, const void *p2)
{
    const struct symbol_order *s1 = p1, *s2 = p2;
    BOOL public1 = s1->tag == SymTagPublicSymbol, public2 = s2->tag == SymTagPublicSymbol;

    if (s1->addr != s2->addr) return s1->addr < s2->addr ? -1 : 1;
    if (public1 != public2) return public1 ? 1 : -1;
    if (s1->index != s2->index) return s1->index < s2->index ? -1 : 1;
    return 0;
}

static BOOL get_symbol_order(HANDLE process, struct module_pair *pair, DWORD64 addr)
{
    struct collect_symbols collect = {0};

    if (!module_init_pair(pair, process, addr)) return FALSE;
    if (pair->requested->symbol_order) return TRUE;

    collect.module = pair->requested;
    if (!SymEnumSymbols(process, pair->requested->module.BaseOfImage, "*", collect_symbols_cb, &collect) ||
        collect.failed)
    {
        if (collect.failed) SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        HeapFree(GetProcessHeap(), 0, collect.order);
        return FALSE;
    }
    if (!collect.count)
    {
        SetLastError(ERROR_NOT_FOUND);
        return FALSE;
    }
    qsort(collect.order, collect.count, sizeof(*collect.order), symbol_order_cmp);
    pair->requested->symbol_order = collect.order;
    pair->requested->symbol_order_count = collect.count;
    return TRUE;
}

/* number of symbols that start below addr, or at addr as well when inclusive is set */
static unsigned count_symbols_below(const struct module *module, DWORD64 addr, BOOL inclusive)
{
    unsigned low = 0, high = module->symbol_order_count, mid;

    while (low < high)
    {
        mid = low + (high - low) / 2;
        if (module->symbol_order[mid].addr < addr || (inclusive && module->symbol_order[mid].addr == addr))
            low = mid + 1;
        else
            high = mid;
    }
    return low;
}

static const struct symbol_order *find_neighbour(HANDLE process, DWORD64 addr, BOOL next, DWORD64 *base)
{
    struct module_pair pair;
    unsigned pos;

    if (!get_symbol_order(process, &pair, addr)) return NULL;
    *base = pair.requested->module.BaseOfImage;
    pos = count_symbols_below(pair.requested, addr, next);
    if (next ? pos == pair.requested->symbol_order_count : !pos)
    {
        SetLastError(ERROR_NO_MORE_ITEMS);
        return NULL;
    }
    if (!next)
        pos = count_symbols_below(pair.requested, pair.requested->symbol_order[pos - 1].addr, FALSE);
    return &pair.requested->symbol_order[pos];
}

static BOOL step_symbol(HANDLE process, SYMBOL_INFO *info, BOOL next)
{
    const struct symbol_order *symbol;
    DWORD64 base;

    TRACE("(%p %p %d)\n", process, info, next);

    if (!info || info->SizeOfStruct < sizeof(*info))
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!(symbol = find_neighbour(process, info->Address, next, &base))) return FALSE;
    return SymFromIndex(process, base, symbol->index, info);
}

static BOOL step_symbolW(HANDLE process, SYMBOL_INFOW *info, BOOL next)
{
    const struct symbol_order *symbol;
    DWORD64 base;

    TRACE("(%p %p %d)\n", process, info, next);

    if (!info || info->SizeOfStruct < sizeof(*info))
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!(symbol = find_neighbour(process, info->Address, next, &base))) return FALSE;
    return SymFromIndexW(process, base, symbol->index, info);
}

/******************************************************************
 *		SymNext (DBGHELP.@)
 */
BOOL WINAPI SymNext(HANDLE hProcess, PSYMBOL_INFO si)
{
    return step_symbol(hProcess, si, TRUE);
}

/******************************************************************
 *		SymNextW (DBGHELP.@)
 */
BOOL WINAPI SymNextW(HANDLE hProcess, PSYMBOL_INFOW siw)
{
    return step_symbolW(hProcess, siw, TRUE);
}

/******************************************************************
 *		SymPrev (DBGHELP.@)
 */
BOOL WINAPI SymPrev(HANDLE hProcess, PSYMBOL_INFO si)
{
    return step_symbol(hProcess, si, FALSE);
}

/******************************************************************
 *		SymPrevW (DBGHELP.@)
 */
BOOL WINAPI SymPrevW(HANDLE hProcess, PSYMBOL_INFOW siw)
{
    return step_symbolW(hProcess, siw, FALSE);
}

static BOOL step_legacy_symbol(HANDLE process, IMAGEHLP_SYMBOL64 *symbol, BOOL next)
{
    char buffer[sizeof(SYMBOL_INFO) + MAX_SYM_NAME];
    SYMBOL_INFO *info = (SYMBOL_INFO *)buffer;

    if (!symbol || symbol->SizeOfStruct < sizeof(*symbol))
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    info->SizeOfStruct = sizeof(*info);
    info->MaxNameLen = MAX_SYM_NAME;
    info->Address = symbol->Address;
    if (!step_symbol(process, info, next)) return FALSE;

    symbol->Address = info->Address;
    symbol->Size = info->Size;
    symbol->Flags = info->Flags;
    if (symbol->MaxNameLength) lstrcpynA(symbol->Name, info->Name, symbol->MaxNameLength);
    return TRUE;
}

/***********************************************************************
 *		SymGetSymNext64 (DBGHELP.@)
 */
BOOL WINAPI SymGetSymNext64(HANDLE hProcess, PIMAGEHLP_SYMBOL64 Symbol)
{
    return step_legacy_symbol(hProcess, Symbol, TRUE);
}

/***********************************************************************
 *		SymGetSymPrev64 (DBGHELP.@)
 */
BOOL WINAPI SymGetSymPrev64(HANDLE hProcess, PIMAGEHLP_SYMBOL64 Symbol)
{
    return step_legacy_symbol(hProcess, Symbol, FALSE);
}

#ifndef _WIN64
static BOOL step_legacy_symbol32(HANDLE process, IMAGEHLP_SYMBOL *symbol, BOOL next)
{
    char buffer[sizeof(IMAGEHLP_SYMBOL64) + MAX_SYM_NAME];
    IMAGEHLP_SYMBOL64 *symbol64 = (IMAGEHLP_SYMBOL64 *)buffer;

    if (!symbol || symbol->SizeOfStruct < sizeof(*symbol))
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    symbol64->SizeOfStruct = sizeof(*symbol64);
    symbol64->MaxNameLength = MAX_SYM_NAME;
    symbol64->Address = symbol->Address;
    if (!step_legacy_symbol(process, symbol64, next)) return FALSE;

    symbol->Address = symbol64->Address;
    symbol->Size = symbol64->Size;
    symbol->Flags = symbol64->Flags;
    if (symbol->MaxNameLength) lstrcpynA(symbol->Name, symbol64->Name, symbol->MaxNameLength);
    return TRUE;
}

/***********************************************************************
 *		SymGetSymNext (DBGHELP.@)
 */
BOOL WINAPI SymGetSymNext(HANDLE hProcess, PIMAGEHLP_SYMBOL Symbol)
{
    return step_legacy_symbol32(hProcess, Symbol, TRUE);
}

/***********************************************************************
 *		SymGetSymPrev (DBGHELP.@)
 */
BOOL WINAPI SymGetSymPrev(HANDLE hProcess, PIMAGEHLP_SYMBOL Symbol)
{
    return step_legacy_symbol32(hProcess, Symbol, FALSE);
}
#endif

static BOOL enum_symbols_at(HANDLE process, DWORD64 addr, PSYM_ENUMERATESYMBOLS_CALLBACK cb,
                            PSYM_ENUMERATESYMBOLS_CALLBACKW cbW, void *user)
{
    char buffer[sizeof(SYMBOL_INFO) + MAX_SYM_NAME];
    char bufferW[sizeof(SYMBOL_INFOW) + MAX_SYM_NAME * sizeof(WCHAR)];
    SYMBOL_INFO *info = (SYMBOL_INFO *)buffer;
    SYMBOL_INFOW *infoW = (SYMBOL_INFOW *)bufferW;
    struct module_pair pair;
    DWORD *found = NULL;
    unsigned i, end, count = 0;
    DWORD64 base;
    BOOL ret = TRUE;

    if (!cb && !cbW)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!get_symbol_order(process, &pair, addr)) return FALSE;
    base = pair.requested->module.BaseOfImage;

    /* the callback may unload the module, so walk over a copy */
    end = count_symbols_below(pair.requested, addr, TRUE);
    if (end && !(found = HeapAlloc(GetProcessHeap(), 0, end * sizeof(*found))))
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    for (i = 0; i < end; i++)
    {
        const struct symbol_order *symbol = &pair.requested->symbol_order[i];

        if (addr == symbol->addr || addr - symbol->addr < symbol->size)
            found[count++] = symbol->index;
    }

    info->SizeOfStruct = sizeof(*info);
    info->MaxNameLen = MAX_SYM_NAME;
    infoW->SizeOfStruct = sizeof(*infoW);
    infoW->MaxNameLen = MAX_SYM_NAME;
    if (!count)
    {
        /* symbols without a size are only known as the nearest one */
        if (!SymFromAddr(process, addr, NULL, info))
        {
            SetLastError(ERROR_NOT_FOUND);
            ret = FALSE;
        }
        else if (cb)
            cb(info, info->Size, user);
        else
        {
            copy_symbolW(infoW, info);
            cbW(infoW, infoW->Size, user);
        }
    }
    for (i = 0; i < count; i++)
    {
        if (!SymFromIndex(process, base, found[i], info)) break;
        if (cb)
        {
            if (!cb(info, info->Size, user)) break;
        }
        else
        {
            copy_symbolW(infoW, info);
            if (!cbW(infoW, infoW->Size, user)) break;
        }
    }
    HeapFree(GetProcessHeap(), 0, found);
    return ret;
}

/******************************************************************
 *		SymEnumSymbolsForAddr (DBGHELP.@)
 */
BOOL WINAPI SymEnumSymbolsForAddr(HANDLE hProcess, DWORD64 Address,
                                  PSYM_ENUMERATESYMBOLS_CALLBACK EnumSymbolsCallback, PVOID UserContext)
{
    TRACE("(%p %I64x %p %p)\n", hProcess, Address, EnumSymbolsCallback, UserContext);

    return enum_symbols_at(hProcess, Address, EnumSymbolsCallback, NULL, UserContext);
}

/******************************************************************
 *		SymEnumSymbolsForAddrW (DBGHELP.@)
 */
BOOL WINAPI SymEnumSymbolsForAddrW(HANDLE hProcess, DWORD64 Address,
                                   PSYM_ENUMERATESYMBOLS_CALLBACKW EnumSymbolsCallback, PVOID UserContext)
{
    TRACE("(%p %I64x %p %p)\n", hProcess, Address, EnumSymbolsCallback, UserContext);

    return enum_symbols_at(hProcess, Address, NULL, EnumSymbolsCallback, UserContext);
}

/* Inline sites are not in the tables that are enumerated, so a caller who asks for them has to know that they are missing */
static BOOL check_enum_options(DWORD options)
{
    if (!(options & ~SYMENUM_OPTIONS_DEFAULT)) return TRUE;
    FIXME("Unsupported options %#lx\n", options);
    SetLastError(options & ~(SYMENUM_OPTIONS_DEFAULT | SYMENUM_OPTIONS_INLINE) ? ERROR_INVALID_PARAMETER : ERROR_NOT_SUPPORTED);
    return FALSE;
}

/******************************************************************
 *		SymEnumSymbolsEx (DBGHELP.@)
 */
BOOL WINAPI SymEnumSymbolsEx(HANDLE hProcess, ULONG64 BaseOfDll, PCSTR Mask,
                             PSYM_ENUMERATESYMBOLS_CALLBACK EnumSymbolsCallback, PVOID UserContext, DWORD Options)
{
    if (!check_enum_options(Options)) return FALSE;
    return SymEnumSymbols(hProcess, BaseOfDll, Mask, EnumSymbolsCallback, UserContext);
}

/******************************************************************
 *		SymEnumSymbolsExW (DBGHELP.@)
 */
BOOL WINAPI SymEnumSymbolsExW(HANDLE hProcess, ULONG64 BaseOfDll, PCWSTR Mask,
                              PSYM_ENUMERATESYMBOLS_CALLBACKW EnumSymbolsCallback, PVOID UserContext, DWORD Options)
{
    if (!check_enum_options(Options)) return FALSE;
    return SymEnumSymbolsW(hProcess, BaseOfDll, Mask, EnumSymbolsCallback, UserContext);
}

/******************************************************************
 *		SymDeleteSymbol (DBGHELP.@)
 */
BOOL WINAPI SymDeleteSymbol(HANDLE hProcess, ULONG64 BaseOfDll, PCSTR Name, DWORD64 Address, DWORD Flags)
{
    struct module_pair pair;

    TRACE("(%p %I64x %s %I64x %#lx)\n", hProcess, BaseOfDll, debugstr_a(Name), Address, Flags);

    if (!module_init_pair(&pair, hProcess, BaseOfDll)) return FALSE;
    if (!symt_delete_custom(pair.effective, Name, Address))
    {
        SetLastError(ERROR_NOT_FOUND);
        return FALSE;
    }
    return TRUE;
}

/******************************************************************
 *		SymDeleteSymbolW (DBGHELP.@)
 */
BOOL WINAPI SymDeleteSymbolW(HANDLE hProcess, ULONG64 BaseOfDll, PCWSTR Name, DWORD64 Address, DWORD Flags)
{
    char *nameA = NULL;
    BOOL ret;

    if (Name && !(nameA = str_WtoA(Name))) return FALSE;
    ret = SymDeleteSymbol(hProcess, BaseOfDll, nameA, Address, Flags);
    HeapFree(GetProcessHeap(), 0, nameA);
    return ret;
}

/******************************************************************
 *		SymGetScope (DBGHELP.@)
 */
BOOL WINAPI SymGetScope(HANDLE hProcess, ULONG64 BaseOfDll, DWORD Index, PSYMBOL_INFO Symbol)
{
    DWORD scope;

    TRACE("(%p %I64x %lu %p)\n", hProcess, BaseOfDll, Index, Symbol);

    if (!SymGetTypeInfo(hProcess, BaseOfDll, Index, TI_GET_LEXICALPARENT, &scope) ||
        !SymFromIndex(hProcess, BaseOfDll, Index, Symbol))
        return FALSE;
    Symbol->Scope = scope;
    return TRUE;
}

/******************************************************************
 *		SymGetScopeW (DBGHELP.@)
 */
BOOL WINAPI SymGetScopeW(HANDLE hProcess, ULONG64 BaseOfDll, DWORD Index, PSYMBOL_INFOW Symbol)
{
    DWORD scope;

    TRACE("(%p %I64x %lu %p)\n", hProcess, BaseOfDll, Index, Symbol);

    if (!SymGetTypeInfo(hProcess, BaseOfDll, Index, TI_GET_LEXICALPARENT, &scope) ||
        !SymFromIndexW(hProcess, BaseOfDll, Index, Symbol))
        return FALSE;
    Symbol->Scope = scope;
    return TRUE;
}

static WCHAR fold_path_char(WCHAR ch)
{
    return ch == '/' ? '\\' : towlower(ch);
}

static BOOL match_path(const WCHAR *path, const WCHAR *mask)
{
    const WCHAR *star = NULL, *retry = NULL;

    while (*path)
    {
        if (*mask == '*')
        {
            star = ++mask;
            retry = path;
        }
        else if (*mask == '?' || (*mask && fold_path_char(*mask) == fold_path_char(*path)))
        {
            mask++;
            path++;
        }
        else if (star)
        {
            mask = star;
            path = ++retry;
        }
        else return FALSE;
    }
    while (*mask == '*') mask++;
    return !*mask;
}

/* TRUE when name is path itself or its last components */
static BOOL is_path_tail(const WCHAR *path, const WCHAR *name)
{
    size_t path_len = wcslen(path), name_len = wcslen(name), i;

    if (!name_len || name_len > path_len) return FALSE;
    path += path_len - name_len;
    for (i = 0; i < name_len; i++)
        if (fold_path_char(path[i]) != fold_path_char(name[i])) return FALSE;
    return path_len == name_len || fold_path_char(name[0]) == '\\' || fold_path_char(path[-1]) == '\\';
}

struct enum_lines
{
    PSYM_ENUMLINES_CALLBACK  cb;
    PSYM_ENUMLINES_CALLBACKW cbW;
    void                    *user;
    const WCHAR             *file;
    DWORD                    line;
    DWORD                    flags;
    BOOL                     stopped;
    SRCCODEINFOW             sciW;
};

static BOOL CALLBACK enum_lines_cb(PSRCCODEINFO sci, PVOID user)
{
    struct enum_lines *lines = user;
    SRCCODEINFOW *sciW = &lines->sciW;

    if (lines->stopped) return FALSE;
    if (lines->line && sci->LineNumber != lines->line) return TRUE;

    MultiByteToWideChar(CP_ACP, 0, sci->FileName, -1, sciW->FileName, ARRAY_SIZE(sciW->FileName));
    if (lines->file && !match_path(sciW->FileName, lines->file) &&
        ((lines->flags & ESLFLAG_FULLPATH) || !match_path(file_name(sciW->FileName), lines->file)))
        return TRUE;

    if (lines->cb)
        lines->stopped = !lines->cb(sci, lines->user);
    else
    {
        sciW->SizeOfStruct = sizeof(*sciW);
        sciW->Key = sci->Key;
        sciW->ModBase = sci->ModBase;
        MultiByteToWideChar(CP_ACP, 0, sci->Obj, -1, sciW->Obj, ARRAY_SIZE(sciW->Obj));
        sciW->LineNumber = sci->LineNumber;
        sciW->Address = sci->Address;
        lines->stopped = !lines->cbW(sciW, lines->user);
    }
    return !lines->stopped;
}

/******************************************************************
 *		SymEnumLinesW (DBGHELP.@)
 */
BOOL WINAPI SymEnumLinesW(HANDLE hProcess, ULONG64 Base, PCWSTR Obj, PCWSTR File,
                          PSYM_ENUMLINES_CALLBACKW EnumLinesCallback, PVOID UserContext)
{
    struct enum_lines lines = {0};
    char *obj = NULL, *file = NULL;
    BOOL ret = FALSE;

    TRACE("(%p %I64x %s %s %p %p)\n", hProcess, Base, debugstr_w(Obj), debugstr_w(File),
          EnumLinesCallback, UserContext);

    if (!EnumLinesCallback)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    lines.cbW = EnumLinesCallback;
    lines.user = UserContext;
    if ((!Obj || (obj = str_WtoA(Obj))) && (!File || (file = str_WtoA(File))))
        ret = SymEnumLines(hProcess, Base, obj, file, enum_lines_cb, &lines);
    HeapFree(GetProcessHeap(), 0, obj);
    HeapFree(GetProcessHeap(), 0, file);
    return ret;
}

static BOOL enum_source_lines(HANDLE process, ULONG64 base, const char *obj, const WCHAR *file, DWORD line,
                              DWORD flags, PSYM_ENUMLINES_CALLBACK cb, PSYM_ENUMLINES_CALLBACKW cbW, void *user)
{
    struct enum_lines lines = {0};

    if (!cb && !cbW)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (flags & ~ESLFLAG_FULLPATH)
    {
        FIXME("Unsupported flags %#lx\n", flags);
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    lines.cb = cb;
    lines.cbW = cbW;
    lines.user = user;
    lines.file = file && *file ? file : NULL;
    lines.line = line;
    lines.flags = flags;
    return SymEnumLines(process, base, obj, NULL, enum_lines_cb, &lines);
}

/******************************************************************
 *		SymEnumSourceLines (DBGHELP.@)
 */
BOOL WINAPI SymEnumSourceLines(HANDLE hProcess, ULONG64 base, PCSTR obj, PCSTR file, DWORD line, DWORD flags,
                               PSYM_ENUMLINES_CALLBACK EnumLinesCallback, PVOID UserContext)
{
    WCHAR *fileW = NULL;
    BOOL ret;

    TRACE("(%p %I64x %s %s %lu %#lx %p %p)\n", hProcess, base, debugstr_a(obj), debugstr_a(file), line, flags,
          EnumLinesCallback, UserContext);

    if (file && !(fileW = str_AtoW(file))) return FALSE;
    ret = enum_source_lines(hProcess, base, obj, fileW, line, flags, EnumLinesCallback, NULL, UserContext);
    HeapFree(GetProcessHeap(), 0, fileW);
    return ret;
}

/******************************************************************
 *		SymEnumSourceLinesW (DBGHELP.@)
 */
BOOL WINAPI SymEnumSourceLinesW(HANDLE hProcess, ULONG64 base, PCWSTR obj, PCWSTR file, DWORD line, DWORD flags,
                                PSYM_ENUMLINES_CALLBACKW EnumLinesCallback, PVOID UserContext)
{
    char *objA = NULL;
    BOOL ret;

    TRACE("(%p %I64x %s %s %lu %#lx %p %p)\n", hProcess, base, debugstr_w(obj), debugstr_w(file), line, flags,
          EnumLinesCallback, UserContext);

    if (obj && !(objA = str_WtoA(obj))) return FALSE;
    ret = enum_source_lines(hProcess, base, objA, file, line, flags, NULL, EnumLinesCallback, UserContext);
    HeapFree(GetProcessHeap(), 0, objA);
    return ret;
}

struct file_lines
{
    const WCHAR *file;
    DWORD        line;
    BOOL         found;
    DWORD64      addr;
    DWORD64     *offsets;
    BYTE        *known;
    ULONG        count;
    ULONG        highest;
};

static BOOL CALLBACK file_lines_cb(PSRCCODEINFO sci, PVOID user)
{
    struct file_lines *lines = user;
    WCHAR file[MAX_PATH + 1];

    if (!sci->LineNumber || (lines->line && sci->LineNumber != lines->line)) return TRUE;
    MultiByteToWideChar(CP_ACP, 0, sci->FileName, -1, file, ARRAY_SIZE(file));
    if (!is_path_tail(file, lines->file)) return TRUE;

    if (lines->line)
    {
        if (!lines->found || sci->Address < lines->addr) lines->addr = sci->Address;
        lines->found = TRUE;
        return TRUE;
    }
    if (sci->LineNumber > lines->highest) lines->highest = sci->LineNumber;
    if (sci->LineNumber <= lines->count)
    {
        ULONG i = sci->LineNumber - 1;

        if (!lines->known[i] || sci->Address < lines->offsets[i]) lines->offsets[i] = sci->Address;
        lines->known[i] = TRUE;
    }
    return TRUE;
}

static BOOL walk_file_lines(HANDLE process, const WCHAR *module_name, struct file_lines *lines)
{
    struct process *pcs;
    struct module *module;

    if (!(pcs = process_find_by_handle(process))) return FALSE;
    if (module_name)
    {
        if (!(module = module_find_by_nameW(pcs, module_name))) return FALSE;
        return SymEnumLines(process, module->module.BaseOfImage, NULL, NULL, file_lines_cb, lines);
    }
    for (module = pcs->lmodules; module && !lines->found; module = module->next)
        if (module->type == DMT_PE)
            SymEnumLines(process, module->module.BaseOfImage, NULL, NULL, file_lines_cb, lines);
    return TRUE;
}

static BOOL find_line_address(HANDLE process, const WCHAR *module, const WCHAR *file, DWORD line, DWORD64 *addr)
{
    struct file_lines lines = {0};

    if (!file || !line)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    lines.file = file;
    lines.line = line;
    if (!walk_file_lines(process, module, &lines)) return FALSE;
    if (!lines.found)
    {
        SetLastError(ERROR_NOT_FOUND);
        return FALSE;
    }
    *addr = lines.addr;
    return TRUE;
}

/******************************************************************
 *		SymGetLineFromNameW64 (DBGHELP.@)
 */
BOOL WINAPI SymGetLineFromNameW64(HANDLE hProcess, PCWSTR ModuleName, PCWSTR FileName, DWORD dwLineNumber,
                                  PLONG plDisplacement, PIMAGEHLP_LINEW64 Line)
{
    DWORD64 addr;
    DWORD displacement;

    TRACE("(%p %s %s %lu %p %p)\n", hProcess, debugstr_w(ModuleName), debugstr_w(FileName), dwLineNumber,
          plDisplacement, Line);

    if (!Line || Line->SizeOfStruct < sizeof(*Line))
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!find_line_address(hProcess, ModuleName, FileName, dwLineNumber, &addr) ||
        !SymGetLineFromAddrW64(hProcess, addr, &displacement, Line))
        return FALSE;
    if (plDisplacement) *plDisplacement = displacement;
    return TRUE;
}

/******************************************************************
 *		SymGetLineFromName64 (DBGHELP.@)
 */
BOOL WINAPI SymGetLineFromName64(HANDLE hProcess, PCSTR ModuleName, PCSTR FileName, DWORD dwLineNumber,
                                 PLONG lpDisplacement, PIMAGEHLP_LINE64 Line)
{
    WCHAR *module = NULL, *file = NULL;
    DWORD64 addr;
    DWORD displacement;
    BOOL ret;

    TRACE("(%p %s %s %lu %p %p)\n", hProcess, debugstr_a(ModuleName), debugstr_a(FileName), dwLineNumber,
          lpDisplacement, Line);

    if (!Line || Line->SizeOfStruct < sizeof(*Line))
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    ret = (!ModuleName || (module = str_AtoW(ModuleName))) && (!FileName || (file = str_AtoW(FileName))) &&
          find_line_address(hProcess, module, file, dwLineNumber, &addr) &&
          SymGetLineFromAddr64(hProcess, addr, &displacement, Line);
    if (ret && lpDisplacement) *lpDisplacement = displacement;
    HeapFree(GetProcessHeap(), 0, module);
    HeapFree(GetProcessHeap(), 0, file);
    return ret;
}

#ifndef _WIN64
/******************************************************************
 *		SymGetLineFromName (DBGHELP.@)
 */
BOOL WINAPI SymGetLineFromName(HANDLE hProcess, PCSTR ModuleName, PCSTR FileName, DWORD dwLineNumber,
                               PLONG plDisplacement, PIMAGEHLP_LINE Line)
{
    IMAGEHLP_LINE64 line64;

    if (!Line || Line->SizeOfStruct < sizeof(*Line))
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    line64.SizeOfStruct = sizeof(line64);
    if (!SymGetLineFromName64(hProcess, ModuleName, FileName, dwLineNumber, plDisplacement, &line64)) return FALSE;
    Line->Key = line64.Key;
    Line->LineNumber = line64.LineNumber;
    Line->FileName = line64.FileName;
    Line->Address = line64.Address;
    return TRUE;
}
#endif

/******************************************************************
 *		SymGetFileLineOffsets64 (DBGHELP.@)
 */
ULONG WINAPI SymGetFileLineOffsets64(HANDLE hProcess, PCSTR ModuleName, PCSTR FileName, PDWORD64 Buffer,
                                     ULONG BufferLines)
{
    struct file_lines lines = {0};
    WCHAR *module = NULL, *file = NULL;

    TRACE("(%p %s %s %p %lu)\n", hProcess, debugstr_a(ModuleName), debugstr_a(FileName), Buffer, BufferLines);

    if (!FileName || (BufferLines && !Buffer))
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    if ((!ModuleName || (module = str_AtoW(ModuleName))) && (file = str_AtoW(FileName)))
    {
        if ((lines.known = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, BufferLines)))
        {
            lines.file = file;
            lines.offsets = Buffer;
            lines.count = BufferLines;
            walk_file_lines(hProcess, module, &lines);
            HeapFree(GetProcessHeap(), 0, lines.known);
        }
        else SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    }
    HeapFree(GetProcessHeap(), 0, module);
    HeapFree(GetProcessHeap(), 0, file);
    return lines.highest;
}

static BOOL get_type_request(HANDLE process, DWORD64 base, ULONG id, IMAGEHLP_SYMBOL_TYPE_INFO kind,
                             void *dest, ULONG size)
{
    union
    {
        BYTE    bytes[64];
        WCHAR  *name;
        VARIANT variant;
        ULONG64 align;
    } value;

    if (kind == TI_FINDCHILDREN)
        return size >= sizeof(TI_FINDCHILDREN_PARAMS) && SymGetTypeInfo(process, base, id, kind, dest);
    if (size > sizeof(value) || (kind == TI_GET_SYMNAME && size < sizeof(value.name)) ||
        (kind == TI_GET_VALUE && size < sizeof(value.variant)))
        return FALSE;

    memset(&value, 0, sizeof(value));
    if (!SymGetTypeInfo(process, base, id, kind, &value)) return FALSE;
    memcpy(dest, &value, size);
    return TRUE;
}

static BOOL add_type_entry(HANDLE process, DWORD64 base, ULONG id, IMAGEHLP_GET_TYPE_INFO_PARAMS *params)
{
    ULONG64 valid = 0;
    BYTE *record;
    DWORD tag;
    ULONG i;

    if (!SymGetTypeInfo(process, base, id, TI_GET_SYMTAG, &tag) || tag >= 64) return FALSE;
    params->TagsFound |= (ULONG64)1 << tag;
    if (!(params->TagFilter & ((ULONG64)1 << tag))) return TRUE;

    params->EntriesMatched++;
    if (params->EntriesFilled >= params->BufferSize / params->ReqStride) return TRUE;

    record = (BYTE *)params->Buffer + params->EntriesFilled * params->ReqStride;
    for (i = 0; i < params->NumReqs; i++)
    {
        if (params->ReqKinds[i] != TI_GTIEX_REQS_VALID &&
            get_type_request(process, base, id, params->ReqKinds[i], record + params->ReqOffsets[i],
                             params->ReqSizes[i]))
            valid |= (ULONG64)1 << i;
    }
    for (i = 0; i < params->NumReqs; i++)
    {
        if (params->ReqKinds[i] != TI_GTIEX_REQS_VALID || params->ReqSizes[i] < sizeof(valid)) continue;
        valid |= (ULONG64)1 << i;
        memcpy(record + params->ReqOffsets[i], &valid, sizeof(valid));
    }
    if (params->ReqsValid && params->EntriesFilled < params->NumReqsValid)
        params->ReqsValid[params->EntriesFilled] = valid;
    params->AllReqsValid &= valid;
    params->EntriesFilled++;
    return TRUE;
}

static BOOL add_type_children(HANDLE process, DWORD64 base, ULONG id, IMAGEHLP_GET_TYPE_INFO_PARAMS *params)
{
    TI_FINDCHILDREN_PARAMS *children;
    DWORD count, i;
    BOOL ret;

    if (!SymGetTypeInfo(process, base, id, TI_GET_CHILDRENCOUNT, &count)) return FALSE;
    if (!count) return TRUE;
    if (count > (MAXDWORD - sizeof(*children)) / sizeof(children->ChildId[0]) ||
        !(children = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY,
                               FIELD_OFFSET(TI_FINDCHILDREN_PARAMS, ChildId) + count * sizeof(children->ChildId[0]))))
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    children->Count = count;
    ret = SymGetTypeInfo(process, base, id, TI_FINDCHILDREN, children);
    for (i = 0; ret && i < count; i++)
        ret = add_type_entry(process, base, children->ChildId[i], params);
    HeapFree(GetProcessHeap(), 0, children);
    return ret;
}

/******************************************************************
 *		SymGetTypeInfoEx (DBGHELP.@)
 */
BOOL WINAPI SymGetTypeInfoEx(HANDLE hProcess, DWORD64 ModBase, PIMAGEHLP_GET_TYPE_INFO_PARAMS Params)
{
    struct module_pair pair;
    BOOL ret = TRUE;
    ULONG i;

    TRACE("(%p %I64x %p)\n", hProcess, ModBase, Params);

    if (!Params || Params->SizeOfStruct < sizeof(*Params) || Params->NumReqs > 64 || !Params->ReqStride ||
        (Params->Flags & ~(IMAGEHLP_GET_TYPE_INFO_UNCACHED | IMAGEHLP_GET_TYPE_INFO_CHILDREN)) ||
        (Params->NumIds && !Params->TypeIds) || (Params->BufferSize && !Params->Buffer) ||
        (Params->NumReqs && (!Params->ReqKinds || !Params->ReqOffsets || !Params->ReqSizes)))
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    for (i = 0; i < Params->NumReqs; i++)
    {
        if (Params->ReqSizes[i] > Params->ReqStride || Params->ReqOffsets[i] > Params->ReqStride - Params->ReqSizes[i])
        {
            SetLastError(ERROR_INVALID_PARAMETER);
            return FALSE;
        }
    }
    if (!module_init_pair(&pair, hProcess, ModBase)) return FALSE;

    Params->EntriesMatched = 0;
    Params->EntriesFilled = 0;
    Params->TagsFound = 0;
    Params->AllReqsValid = ~(ULONG64)0;
    for (i = 0; i < Params->NumIds; i++)
    {
        if (Params->Flags & IMAGEHLP_GET_TYPE_INFO_CHILDREN)
            ret &= add_type_children(hProcess, ModBase, Params->TypeIds[i], Params);
        else
            ret &= add_type_entry(hProcess, ModBase, Params->TypeIds[i], Params);
    }
    if (!Params->EntriesFilled) Params->AllReqsValid = 0;
    if (!ret) SetLastError(ERROR_INVALID_PARAMETER);
    return ret;
}
