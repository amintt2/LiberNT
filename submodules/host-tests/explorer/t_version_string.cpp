/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Text of a version resource that is longer than the buffer of the caller is cut and terminated
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

typedef int BOOL;
typedef unsigned int UINT;
typedef uint32_t DWORD;
typedef uint16_t WORD, LANGID;
typedef wchar_t WCHAR, *LPWSTR;
typedef const wchar_t *LPCWSTR;
typedef void *LPVOID;
typedef struct { WORD wLanguage, wCodePage; } LANGCODEPAGE, *PLANGCODEPAGE;

#define IN
#define OUT
#define TRUE 1
#define FALSE 0
#define UNICODE_NULL 0
#define _countof(Array) (sizeof(Array) / sizeof((Array)[0]))
#define LOBYTE(Value) ((unsigned char)(Value))

static int Failures;
static WCHAR Description[160];
static bool HasTranslation;
static LANGCODEPAGE Translation = { 0x0409, 1200 };
static void *hProcessHeap;

#define CHECK(Condition, ...) \
    do { if (!(Condition)) { Failures++; fprintf(stderr, "FAIL %d: ", __LINE__); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)

static DWORD GetFileVersionInfoSizeW(LPCWSTR, DWORD *) { return 16; }
static BOOL GetFileVersionInfoW(LPCWSTR, DWORD, DWORD, LPVOID) { return TRUE; }
static LANGID GetUserDefaultLangID(void) { return 0x0409; }
static LPVOID HeapAlloc(void *, DWORD, size_t Size) { return malloc(Size); }
static void HeapFree(void *, DWORD, LPVOID Block) { free(Block); }
static int wnsprintf(LPWSTR Buffer, int, LPCWSTR, ...) { Buffer[0] = L'S'; Buffer[1] = 0; return 1; }

static BOOL
VerQueryValueW(LPVOID, LPCWSTR Block, LPVOID *Value, UINT *Length)
{
    if (Block[0] == L'S')
    {
        *Value = Description;
        *Length = (UINT)_countof(Description);
        return TRUE;
    }
    if (!HasTranslation)
        return FALSE;
    *Value = &Translation;
    *Length = sizeof(Translation);
    return TRUE;
}

static inline LPWSTR
lstrcpynW(LPWSTR Buffer, LPCWSTR Text, int Count)
{
    int i = 0;

    for (; i < Count - 1 && Text[i]; i++)
        Buffer[i] = Text[i];
    if (Count > 0)
        Buffer[i] = 0;
    return Buffer;
}

#include "version_string.inc"

static void
Test(size_t Length, UINT Capacity)
{
    WCHAR Buffer[160];
    size_t Expected = Length < Capacity ? Length : Capacity - 1, i;

    for (i = 0; i < _countof(Buffer); i++)
    {
        Buffer[i] = L'#';
        Description[i] = i < Length ? L'd' : 0;
    }
    CHECK(GetVersionInfoString(L"a.exe", L"FileDescription", Buffer, Capacity * sizeof(WCHAR)), "%zu in %u was not read", Length, Capacity);
    for (i = 0; i < _countof(Buffer) && Buffer[i]; i++)
        ;
    CHECK(i == Expected, "%zu characters in a buffer of %u end after %zu", Length, Capacity, i);
    CHECK(Buffer[Capacity] == L'#', "%zu characters in a buffer of %u were written past its end", Length, Capacity);
}

int main(void)
{
    static const size_t Lengths[] = { 0, 1, 63, 64, 65, 127, 128, 129, 150 };
    WCHAR Buffer[4] = L"abc";

    HasTranslation = true;
    for (size_t i = 0; i < _countof(Lengths); i++)
    {
        Test(Lengths[i], 64);
        Test(Lengths[i], 128);
    }
    HasTranslation = false;
    CHECK(!GetVersionInfoString(L"a.exe", L"FileDescription", Buffer, sizeof(Buffer)) && !Buffer[0], "a file without a translation left text behind");
    printf("%d failures\n", Failures);
    return Failures != 0;
}
