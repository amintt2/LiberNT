/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for the memory, search, locale and environment functions of ucrtbase and their _o_ exports
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define _CRT_RAND_S
#include "o_exports.h"
#include <locale.h>
#include <limits.h>
#include <malloc.h>
#include <new.h>
#include <search.h>
#include <wchar.h>
#include "o_state.h"

/*
 * No public source describes these functions, so their expectations are not verified: ___lc_collate_cp_func, ___lc_locale_name_func, __p__environ,
 * __p__wenviron, _calloc_base, _free_base, _malloc_base, _realloc_base.
 */

typedef void *(__cdecl *ALLOC)(size_t);
typedef void *(__cdecl *CALLOC)(size_t, size_t);
typedef void *(__cdecl *REALLOC)(void *, size_t);
typedef void (__cdecl *FREE)(void *);

static BOOL IsFilled(const void *Memory, size_t Size, unsigned char Value)
{
    size_t i;

    for (i = 0; i < Size; i++)
        if (((const unsigned char *)Memory)[i] != Value)
            return FALSE;
    return TRUE;
}

static int __cdecl CompareInt(const void *Left, const void *Right)
{
    return *(const int *)Left - *(const int *)Right;
}

/* The context is a factor: -1 reverses the order */
static int __cdecl CompareContext(void *Context, const void *Left, const void *Right)
{
    return *(const int *)Context * CompareInt(Left, Right);
}

static int NewCalls;
static int __cdecl NewHandler(size_t Size)
{
    NewCalls++;
    return Size == 5;
}

static void TestMemory(void)
{
    BOTH_TYPE(ALLOC, "malloc", "_o_malloc",
        char *p = pfn(100);
        ok(p && _msize(p) == 100, "%s: wrong size\n", Name);
        free(p);
        p = pfn(0);
        ok(p != NULL, "%s(0) failed\n", Name);
        free(p);
        errno = 0;
        ok_ptr_eq(pfn((size_t)-1), NULL);
        ok_int(errno, ENOMEM));
    BOTH_TYPE(ALLOC, "_malloc_base", "_o__malloc_base",
        char *p = pfn(100);
        ok(p && _msize(p) == 100, "%s: wrong size\n", Name);
        free(p);
        p = pfn(0);
        ok(p != NULL, "%s(0) failed\n", Name);
        free(p);
        errno = 0;
        ok_ptr_eq(pfn((size_t)-1), NULL);
        ok_int(errno, ENOMEM));
    BOTH_TYPE(CALLOC, "calloc", "_o_calloc",
        char *p = pfn(10, 10);
        ok(p && _msize(p) == 100 && IsFilled(p, 100, 0), "%s: wrong block\n", Name);
        free(p);
        errno = 0;
        ok_ptr_eq(pfn((size_t)-1 / 2, 4), NULL);
        ok_int(errno, ENOMEM));
    BOTH_TYPE(CALLOC, "_calloc_base", "_o__calloc_base",
        char *p = pfn(10, 10);
        ok(p && _msize(p) == 100 && IsFilled(p, 100, 0), "%s: wrong block\n", Name);
        free(p);
        errno = 0;
        ok_ptr_eq(pfn((size_t)-1 / 2, 4), NULL);
        ok_int(errno, ENOMEM));
    BOTH_TYPE(REALLOC, "realloc", "_o_realloc",
        char *p = malloc(10);
        memset(p, 7, 10);
        p = pfn(p, 5000);
        ok(p && _msize(p) == 5000 && IsFilled(p, 10, 7), "%s: wrong block\n", Name);
        ok_ptr_eq(pfn(p, 0), NULL);
        p = pfn(NULL, 8);
        ok(p && _msize(p) == 8, "%s: no new block\n", Name);
        free(p));
    BOTH_TYPE(REALLOC, "_realloc_base", "_o__realloc_base",
        char *p = malloc(10);
        memset(p, 7, 10);
        p = pfn(p, 5000);
        ok(p && _msize(p) == 5000 && IsFilled(p, 10, 7), "%s: wrong block\n", Name);
        ok_ptr_eq(pfn(p, 0), NULL);
        p = pfn(NULL, 8);
        ok(p && _msize(p) == 8, "%s: no new block\n", Name);
        free(p));
    BOTH_TYPE(FREE, "free", "_o_free",
        PROCESS_HEAP_ENTRY Entry = { 0 };
        void *p = malloc(123457);
        BOOL Found = FALSE;
        pfn(NULL);
        pfn(p);
        HeapLock((HANDLE)_get_heap_handle());
        while (HeapWalk((HANDLE)_get_heap_handle(), &Entry)) Found |= (Entry.wFlags & PROCESS_HEAP_ENTRY_BUSY) && Entry.lpData == p && Entry.cbData == 123457;
        HeapUnlock((HANDLE)_get_heap_handle());
        ok(!Found, "%s: the block is still allocated\n", Name));
    BOTH_TYPE(FREE, "_free_base", "_o__free_base",
        PROCESS_HEAP_ENTRY Entry = { 0 };
        void *p = malloc(123457);
        BOOL Found = FALSE;
        pfn(NULL);
        pfn(p);
        HeapLock((HANDLE)_get_heap_handle());
        while (HeapWalk((HANDLE)_get_heap_handle(), &Entry)) Found |= (Entry.wFlags & PROCESS_HEAP_ENTRY_BUSY) && Entry.lpData == p && Entry.cbData == 123457;
        HeapUnlock((HANDLE)_get_heap_handle());
        ok(!Found, "%s: the block is still allocated\n", Name));
    BOTH(_recalloc, "_recalloc", "_o__recalloc",
        char *p = malloc(10);
        memset(p, 7, 10);
        p = pfn(p, 5, 20);
        ok(p && _msize(p) == 100 && IsFilled(p, 10, 7) && IsFilled(p + 10, 90, 0), "%s: wrong block\n", Name);
        errno = 0;
        ok_ptr_eq(pfn(p, (size_t)-1 / 2, 4), NULL);
        ok_int(errno, ENOMEM);
        free(p));
    BOTH(_msize, "_msize", "_o__msize",
        void *p = malloc(33);
        ok_int(pfn(p), 33);
        free(p);
        errno = 0;
        ok_int(pfn(NULL), -1);
        ok_int(errno, EINVAL));
    BOTH(_expand, "_expand", "_o__expand",
        char *p = malloc(100);
        memset(p, 7, 100);
        ok_ptr_eq(pfn(p, 50), p);
        ok(_msize(p) >= 50, "%s: the block is too small\n", Name);
        ok(IsFilled(p, 50, 7), "%s: wrong content\n", Name);
        free(p);
        errno = 0;
        ok_ptr_eq(pfn(NULL, 5), NULL);
        ok_int(errno, EINVAL));
    BOTH(_aligned_malloc, "_aligned_malloc", "_o__aligned_malloc",
        char *p = pfn(100, 256);
        ok(p && ((uintptr_t)p & 255) == 0, "%s: %p\n", Name, p);
        _aligned_free(p);
        errno = 0;
        ok_ptr_eq(pfn(100, 3), NULL);
        ok_int(errno, EINVAL));
    BOTH(_aligned_offset_malloc, "_aligned_offset_malloc", "_o__aligned_offset_malloc",
        char *p = pfn(100, 256, 12);
        ok(p && ((uintptr_t)(p + 12) & 255) == 0, "%s: %p\n", Name, p);
        _aligned_free(p);
        errno = 0;
        ok_ptr_eq(pfn(100, 256, 100), NULL);
        ok_int(errno, EINVAL));
    BOTH(_aligned_realloc, "_aligned_realloc", "_o__aligned_realloc",
        char *p = _aligned_malloc(10, 256);
        memset(p, 7, 10);
        p = pfn(p, 5000, 256);
        ok(p && ((uintptr_t)p & 255) == 0 && IsFilled(p, 10, 7), "%s: %p\n", Name, p);
        ok_int(_aligned_msize(p, 256, 0), 5000);
        ok_ptr_eq(pfn(p, 0, 256), NULL));
    BOTH(_aligned_offset_realloc, "_aligned_offset_realloc", "_o__aligned_offset_realloc",
        char *p = _aligned_offset_malloc(20, 256, 12);
        memset(p, 7, 20);
        p = pfn(p, 5000, 256, 12);
        ok(p && ((uintptr_t)(p + 12) & 255) == 0 && IsFilled(p, 20, 7), "%s: %p\n", Name, p);
        _aligned_free(p));
    BOTH(_aligned_recalloc, "_aligned_recalloc", "_o__aligned_recalloc",
        char *p = _aligned_malloc(10, 256);
        memset(p, 7, 10);
        p = pfn(p, 5, 20, 256);
        ok(p && ((uintptr_t)p & 255) == 0 && IsFilled(p, 10, 7) && IsFilled(p + 10, 90, 0), "%s: %p\n", Name, p);
        _aligned_free(p));
    BOTH(_aligned_offset_recalloc, "_aligned_offset_recalloc", "_o__aligned_offset_recalloc",
        char *p = _aligned_offset_malloc(20, 256, 12);
        memset(p, 7, 20);
        p = pfn(p, 5, 20, 256, 12);
        ok(p && ((uintptr_t)(p + 12) & 255) == 0 && IsFilled(p, 20, 7) && IsFilled(p + 20, 80, 0), "%s: %p\n", Name, p);
        _aligned_free(p));
    BOTH(_aligned_msize, "_aligned_msize", "_o__aligned_msize",
        char *p = _aligned_malloc(100, 64);
        ok_int(pfn(p, 64, 0), 100);
        _aligned_free(p);
        errno = 0;
        ok_int(pfn(NULL, 64, 0), -1);
        ok_int(errno, EINVAL));
    BOTH(_aligned_free, "_aligned_free", "_o__aligned_free",
        MEMORY_BASIC_INFORMATION Memory = { 0 };
        /* So large that the heap gives the pages back */
        char *p = _aligned_malloc(16 * 1024 * 1024, 64);
        ok(p != NULL, "%s: no memory\n", Name);
        VirtualQuery(p, &Memory, sizeof(Memory));
        ok_int(Memory.State, MEM_COMMIT);
        pfn(p);
        VirtualQuery(p, &Memory, sizeof(Memory));
        ok_int(Memory.State, MEM_FREE);
        pfn(NULL));
    BOTH(_get_heap_handle, "_get_heap_handle", "_o__get_heap_handle",
        void *p = malloc(10);
        ok(HeapValidate((HANDLE)pfn(), 0, p), "%s: another heap\n", Name);
        free(p));
    BOTH(_heapchk, "_heapchk", "_o__heapchk",
        ok_int(pfn(), _HEAPOK));
    BOTH(_heapmin, "_heapmin", "_o__heapmin",
        ok_int(pfn(), 0));
    BOTH(_callnewh, "_callnewh", "_o__callnewh",
        NewCalls = 0;
        _set_new_handler(NULL);
        ok_int(pfn(5), 0);
        _set_new_handler(NewHandler);
        ok(pfn(5) != 0, "%s: the handler does not count\n", Name);
        ok_int(pfn(6), 0);
        ok_int(NewCalls, 2);
        _set_new_handler(NULL));
    BOTH(_set_new_handler, "_set_new_handler", "_o__set_new_handler",
        ok_ptr_eq(pfn(NewHandler), NULL);
        ok_ptr_eq(pfn(NULL), NewHandler));
    BOTH(_set_new_mode, "_set_new_mode", "_o__set_new_mode",
        ok_int(pfn(1), 0);
        ok_int(_query_new_mode(), 1);
        ok_int(pfn(0), 1);
        errno = 0;
        ok_int(pfn(2), -1);
        ok_int(errno, EINVAL));
    BOTH(_heapwalk, "_heapwalk", "_heapwalk",
        _HEAPINFO Info = { 0 };
        int Status;
        void *p = malloc(123456);
        BOOL Found = FALSE;
        while ((Status = pfn(&Info)) == _HEAPOK) Found |= Info._pentry == p && Info._useflag == _USEDENTRY && Info._size == 123456;
        ok_int(Status, _HEAPEND);
        ok(Found, "%s: the block is missing\n", Name);
        free(p));
}

static void TestSearch(void)
{
    static const int Sorted[] = { 1, 1, 2, 3, 4, 5, 6, 9 };

    BOTH(qsort, "qsort", "_o_qsort",
        int Values[] = { 3, 1, 4, 1, 5, 9, 2, 6 };
        pfn(Values, 8, sizeof(int), CompareInt);
        ok(!memcmp(Values, Sorted, sizeof(Sorted)), "%s: wrong order\n", Name);
        errno = 0;
        pfn(NULL, 8, sizeof(int), CompareInt);
        ok_int(errno, EINVAL));
    BOTH(qsort_s, "qsort_s", "_o_qsort_s",
        int Values[] = { 3, 1, 4, 1, 5, 9, 2, 6 };
        int Factor = -1;
        int i;
        pfn(Values, 8, sizeof(int), CompareContext, &Factor);
        for (i = 0; i < 8; i++) ok_int(Values[i], Sorted[7 - i]);
        errno = 0;
        pfn(Values, 8, 0, CompareContext, &Factor);
        ok_int(errno, EINVAL));
    BOTH(bsearch, "bsearch", "_o_bsearch",
        int Values[] = { 1, 3, 5, 7, 9 };
        int Key = 7, Missing = 4;
        ok_ptr_eq(pfn(&Key, Values, 5, sizeof(int), CompareInt), &Values[3]);
        ok_ptr_eq(pfn(&Missing, Values, 5, sizeof(int), CompareInt), NULL);
        errno = 0;
        ok_ptr_eq(pfn(&Key, NULL, 5, sizeof(int), CompareInt), NULL);
        ok_int(errno, EINVAL));
    BOTH(bsearch_s, "bsearch_s", "_o_bsearch_s",
        int Values[] = { 1, 3, 5, 7, 9 };
        int Key = 7, Missing = 4, Factor = 1;
        ok_ptr_eq(pfn(&Key, Values, 5, sizeof(int), CompareContext, &Factor), &Values[3]);
        ok_ptr_eq(pfn(&Missing, Values, 5, sizeof(int), CompareContext, &Factor), NULL);
        errno = 0;
        ok_ptr_eq(pfn(&Key, Values, 5, 0, CompareContext, &Factor), NULL);
        ok_int(errno, EINVAL));
    BOTH(_lfind, "_lfind", "_o__lfind",
        int Values[6] = { 9, 7, 7, 1 };
        int Key = 7, Missing = 4;
        unsigned int Count = 4;
        ok_ptr_eq(pfn(&Key, Values, &Count, sizeof(int), CompareInt), &Values[1]);
        ok_ptr_eq(pfn(&Missing, Values, &Count, sizeof(int), CompareInt), NULL);
        ok_int(Count, 4);
        errno = 0;
        ok_ptr_eq(pfn(NULL, Values, &Count, sizeof(int), CompareInt), NULL);
        ok_int(errno, EINVAL));
    BOTH(_lfind_s, "_lfind_s", "_o__lfind_s",
        int Values[6] = { 9, 7, 7, 1 };
        int Key = 7, Missing = 4, Factor = 1;
        unsigned int Count = 4;
        ok_ptr_eq(pfn(&Key, Values, &Count, sizeof(int), CompareContext, &Factor), &Values[1]);
        ok_ptr_eq(pfn(&Missing, Values, &Count, sizeof(int), CompareContext, &Factor), NULL);
        ok_int(Count, 4);
        errno = 0;
        ok_ptr_eq(pfn(NULL, Values, &Count, sizeof(int), CompareContext, &Factor), NULL);
        ok_int(errno, EINVAL));
    BOTH(_lsearch, "_lsearch", "_o__lsearch",
        int Values[6] = { 9, 7, 7, 1 };
        int Key = 7, Missing = 4;
        unsigned int Count = 4;
        ok_ptr_eq(pfn(&Key, Values, &Count, sizeof(int), CompareInt), &Values[1]);
        ok_ptr_eq(pfn(&Missing, Values, &Count, sizeof(int), CompareInt), &Values[4]);
        ok_int(Count, 5);
        ok_int(Values[4], 4);
        errno = 0;
        ok_ptr_eq(pfn(NULL, Values, &Count, sizeof(int), CompareInt), NULL);
        ok_int(errno, EINVAL));
    BOTH(_lsearch_s, "_lsearch_s", "_o__lsearch_s",
        int Values[6] = { 9, 7, 7, 1 };
        int Key = 7, Missing = 4, Factor = 1;
        unsigned int Count = 4;
        ok_ptr_eq(pfn(&Key, Values, &Count, sizeof(int), CompareContext, &Factor), &Values[1]);
        ok_ptr_eq(pfn(&Missing, Values, &Count, sizeof(int), CompareContext, &Factor), &Values[4]);
        ok_int(Count, 5);
        ok_int(Values[4], 4);
        errno = 0;
        ok_ptr_eq(pfn(NULL, Values, &Count, sizeof(int), CompareContext, &Factor), NULL);
        ok_int(errno, EINVAL));
    /* The well-known sequence of the generator x = x * 214013 + 2531011 */
    BOTH(rand, "rand", "_o_rand",
        srand(1);
        ok_int(pfn(), 41);
        ok_int(pfn(), 18467);
        ok_int(pfn(), 6334));
    BOTH(srand, "srand", "_o_srand",
        pfn(1);
        ok_int(rand(), 41);
        pfn(1);
        ok_int(rand(), 41));
    BOTH(rand_s, "rand_s", "_o_rand_s",
        unsigned int First = 0, Second = 0, Third = 0;
        ok_int(pfn(&First), 0);
        ok_int(pfn(&Second), 0);
        ok_int(pfn(&Third), 0);
        ok(First != Second || Second != Third, "%s: always %u\n", Name, First);
        ok_int(pfn(NULL), EINVAL));
}

static void TestLocaleAndEnvironment(void)
{
    BOTH(setlocale, "setlocale", "_o_setlocale",
        ok_a(pfn(LC_ALL, "C"), "C");
        ok_a(pfn(LC_NUMERIC, "German_Germany.1252"), "German_Germany.1252");
        ok_a(pfn(LC_NUMERIC, NULL), "German_Germany.1252");
        ok_a(pfn(LC_CTYPE, NULL), "C");
        ok_ptr_eq(pfn(LC_ALL, "nowhere"), NULL);
        ok_ptr_eq(pfn(99, "C"), NULL);
        pfn(LC_ALL, "C"));
    BOTH(_create_locale, "_create_locale", "_o__create_locale",
        _locale_t Locale = pfn(LC_ALL, "German_Germany.1252");
        ok(Locale != NULL, "%s: failed\n", Name);
        ok(_strtod_l("1,5", NULL, Locale) == 1.5, "%s: not German\n", Name);
        _free_locale(Locale);
        ok_ptr_eq(pfn(LC_ALL, "nowhere"), NULL);
        ok_ptr_eq(pfn(99, "C"), NULL));
    BOTH(getenv, "getenv", "_o_getenv",
        _wputenv(L"O_TEST=value");
        ok_a(pfn("O_TEST"), "value");
        ok_a(pfn("o_test"), "value");
        _wputenv(L"O_TEST=");
        ok_ptr_eq(pfn("O_TEST"), NULL));
    BOTH(getenv_s, "getenv_s", "_o_getenv_s",
        size_t Size = 9;
        char Buffer[10];
        _wputenv(L"O_TEST=value");
        ok_int(pfn(&Size, Buffer, 10, "O_TEST"), 0);
        ok_a(Buffer, "value");
        ok_int(Size, 6);
        ok_int(pfn(&Size, NULL, 0, "O_TEST"), 0);
        ok_int(Size, 6);
        ok_int(pfn(&Size, Buffer, 3, "O_TEST"), ERANGE);
        _wputenv(L"O_TEST=");
        ok_int(pfn(&Size, Buffer, 10, "O_TEST"), 0);
        ok_int(Size, 0));
    BOTH(_dupenv_s, "_dupenv_s", "_o__dupenv_s",
        size_t Size = 9;
        char *Copy = NULL;
        _wputenv(L"O_TEST=value");
        ok_int(pfn(&Copy, &Size, "O_TEST"), 0);
        ok_a(Copy, "value");
        ok_int(Size, 6);
        free(Copy);
        _wputenv(L"O_TEST=");
        ok_int(pfn(&Copy, &Size, "O_TEST"), 0);
        ok_ptr_eq(Copy, NULL);
        ok_int(Size, 0);
        ok_int(pfn(NULL, &Size, "O_TEST"), EINVAL));
    BOTH(_putenv, "_putenv", "_o__putenv",
        wchar_t System[10];
        ok_int(pfn("O_TEST=value"), 0);
        ok_w(_wgetenv(L"O_TEST"), L"value");
        ok_a(getenv("O_TEST"), "value");
        ok_int(GetEnvironmentVariableW(L"O_TEST", System, 10), 5);
        ok_w(System, L"value");
        ok_int(pfn("O_TEST="), 0);
        ok_ptr_eq(getenv("O_TEST"), NULL);
        ok_int(GetEnvironmentVariableW(L"O_TEST", System, 10), 0);
        ok_int(pfn("=x"), -1));
    BOTH(_putenv_s, "_putenv_s", "_o__putenv_s",
        wchar_t System[10];
        ok_int(pfn("O_TEST", "value"), 0);
        ok_a(getenv("O_TEST"), "value");
        ok_int(GetEnvironmentVariableW(L"O_TEST", System, 10), 5);
        ok_int(pfn("O_TEST", ""), 0);
        ok_ptr_eq(getenv("O_TEST"), NULL);
        ok_int(pfn("O_TEST", NULL), EINVAL);
        ok_int(pfn(NULL, "value"), EINVAL));
    BOTH(__p__environ, "__p__environ", "_o___p__environ",
        char **Entry;
        BOOL Found = FALSE;
        _wgetenv(L"PATH");
        _wputenv(L"O_TEST=value");
        for (Entry = *pfn(); Entry && *Entry; Entry++) Found |= !strcmp(*Entry, "O_TEST=value");
        ok(Found, "%s: the variable is missing\n", Name);
        _wputenv(L"O_TEST="));
    BOTH(_wsetlocale, "_wsetlocale", "_o__wsetlocale",
        ok_w(pfn(LC_ALL, L"C"), L"C");
        ok_w(pfn(LC_NUMERIC, L"German_Germany.1252"), L"German_Germany.1252");
        ok_w(pfn(LC_NUMERIC, NULL), L"German_Germany.1252");
        ok_w(pfn(LC_CTYPE, NULL), L"C");
        ok_ptr_eq(pfn(LC_ALL, L"nowhere"), NULL);
        ok_ptr_eq(pfn(99, L"C"), NULL);
        pfn(LC_ALL, L"C"));
    BOTH(_wcreate_locale, "_wcreate_locale", "_o__wcreate_locale",
        _locale_t Locale = pfn(LC_ALL, L"German_Germany.1252");
        ok(Locale != NULL, "%s: failed\n", Name);
        ok(_strtod_l("1,5", NULL, Locale) == 1.5, "%s: not German\n", Name);
        _free_locale(Locale);
        ok_ptr_eq(pfn(LC_ALL, L"nowhere"), NULL);
        ok_ptr_eq(pfn(99, L"C"), NULL));
    BOTH(_wgetenv, "_wgetenv", "_o__wgetenv",
        _wputenv(L"O_TEST=value");
        ok_w(pfn(L"O_TEST"), L"value");
        ok_w(pfn(L"o_test"), L"value");
        _wputenv(L"O_TEST=");
        ok_ptr_eq(pfn(L"O_TEST"), NULL));
    BOTH(_wgetenv_s, "_wgetenv_s", "_o__wgetenv_s",
        size_t Size = 9;
        wchar_t Buffer[10];
        _wputenv(L"O_TEST=value");
        ok_int(pfn(&Size, Buffer, 10, L"O_TEST"), 0);
        ok_w(Buffer, L"value");
        ok_int(Size, 6);
        ok_int(pfn(&Size, NULL, 0, L"O_TEST"), 0);
        ok_int(Size, 6);
        ok_int(pfn(&Size, Buffer, 3, L"O_TEST"), ERANGE);
        _wputenv(L"O_TEST=");
        ok_int(pfn(&Size, Buffer, 10, L"O_TEST"), 0);
        ok_int(Size, 0));
    BOTH(_wdupenv_s, "_wdupenv_s", "_o__wdupenv_s",
        size_t Size = 9;
        wchar_t *Copy = NULL;
        _wputenv(L"O_TEST=value");
        ok_int(pfn(&Copy, &Size, L"O_TEST"), 0);
        ok_w(Copy, L"value");
        ok_int(Size, 6);
        free(Copy);
        _wputenv(L"O_TEST=");
        ok_int(pfn(&Copy, &Size, L"O_TEST"), 0);
        ok_ptr_eq(Copy, NULL);
        ok_int(Size, 0);
        ok_int(pfn(NULL, &Size, L"O_TEST"), EINVAL));
    BOTH(_wputenv, "_wputenv", "_o__wputenv",
        wchar_t System[10];
        ok_int(pfn(L"O_TEST=value"), 0);
        ok_w(_wgetenv(L"O_TEST"), L"value");
        ok_a(getenv("O_TEST"), "value");
        ok_int(GetEnvironmentVariableW(L"O_TEST", System, 10), 5);
        ok_w(System, L"value");
        ok_int(pfn(L"O_TEST="), 0);
        ok_ptr_eq(getenv("O_TEST"), NULL);
        ok_int(GetEnvironmentVariableW(L"O_TEST", System, 10), 0);
        ok_int(pfn(L"=x"), -1));
    BOTH(_wputenv_s, "_wputenv_s", "_o__wputenv_s",
        wchar_t System[10];
        ok_int(pfn(L"O_TEST", L"value"), 0);
        ok_a(getenv("O_TEST"), "value");
        ok_int(GetEnvironmentVariableW(L"O_TEST", System, 10), 5);
        ok_int(pfn(L"O_TEST", L""), 0);
        ok_ptr_eq(getenv("O_TEST"), NULL);
        ok_int(pfn(L"O_TEST", NULL), EINVAL);
        ok_int(pfn(NULL, L"value"), EINVAL));
    BOTH(__p__wenviron, "__p__wenviron", "_o___p__wenviron",
        wchar_t **Entry;
        BOOL Found = FALSE;
        _wgetenv(L"PATH");
        _wputenv(L"O_TEST=value");
        for (Entry = *pfn(); Entry && *Entry; Entry++) Found |= !wcscmp(*Entry, L"O_TEST=value");
        ok(Found, "%s: the variable is missing\n", Name);
        _wputenv(L"O_TEST="));
    BOTH(_free_locale, "_free_locale", "_o__free_locale",
        _locale_t Locale = _create_locale(LC_ALL, "C");
        pfn(Locale);
        pfn(NULL);
        ok_int(_heapchk(), _HEAPOK));
    BOTH(localeconv, "localeconv", "_o_localeconv",
        setlocale(LC_ALL, "German_Germany.1252");
        ok_a(pfn()->decimal_point, ",");
        ok_a(pfn()->thousands_sep, ".");
        ok_a(pfn()->int_curr_symbol, "EUR");
        setlocale(LC_ALL, "C");
        ok_a(pfn()->decimal_point, ".");
        ok_a(pfn()->thousands_sep, "");
        ok_int(pfn()->frac_digits, CHAR_MAX));
    BOTH(___lc_locale_name_func, "___lc_locale_name_func", "_o____lc_locale_name_func",
        setlocale(LC_ALL, "de-DE");
        ok_w(pfn()[LC_CTYPE], L"de-DE");
        setlocale(LC_ALL, "C");
        ok_ptr_eq(pfn()[LC_CTYPE], NULL));
    BOTH(___lc_collate_cp_func, "___lc_collate_cp_func", "_o____lc_collate_cp_func",
        setlocale(LC_ALL, "German_Germany.1252");
        ok_int(pfn(), 1252);
        setlocale(LC_ALL, "C");
        ok_int(pfn(), 0));
    BOTH(_configthreadlocale, "_configthreadlocale", "_o__configthreadlocale",
        ok_int(pfn(0), _DISABLE_PER_THREAD_LOCALE);
        ok_int(pfn(_ENABLE_PER_THREAD_LOCALE), _DISABLE_PER_THREAD_LOCALE);
        ok_int(pfn(0), _ENABLE_PER_THREAD_LOCALE);
        ok_int(pfn(_DISABLE_PER_THREAD_LOCALE), _ENABLE_PER_THREAD_LOCALE);
        errno = 0;
        ok_int(pfn(9), -1);
        ok_int(errno, EINVAL));
}

START_TEST(o_memory)
{
    _invalid_parameter_handler Previous = _set_invalid_parameter_handler(IgnoreInvalidParameter);
    char *Locale = _strdup(setlocale(LC_ALL, NULL));
    wchar_t *Variable = SaveVariable(L"O_TEST");

    TestMemory();
    TestSearch();
    TestLocaleAndEnvironment();
    RestoreVariable(L"O_TEST", Variable);
    setlocale(LC_ALL, Locale);
    free(Locale);
    _set_invalid_parameter_handler(Previous);
}
