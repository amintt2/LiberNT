/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for small functions of kernel32 with a fully documented result
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <winnls.h>
#include <winver.h>

BOOL WINAPI QueryThreadCycleTime(HANDLE Thread, PULONG64 Cycles);

static LONG Continued;

static LONG CALLBACK CountContinue(PEXCEPTION_POINTERS Pointers) { Continued++; return EXCEPTION_CONTINUE_SEARCH; }
static LONG CALLBACK Resume(PEXCEPTION_POINTERS Pointers)
{
    return Pointers->ExceptionRecord->ExceptionCode == 0xe0001234 ? EXCEPTION_CONTINUE_EXECUTION : EXCEPTION_CONTINUE_SEARCH;
}

static void TestPointers(void)
{
    int Value;
    void *Encoded = EncodePointer(&Value), *System = EncodeSystemPointer(&Value);
    PVOID Handler, First;

    ok(Encoded != &Value && System != &Value, "a pointer was not encoded\n");
    ok(DecodePointer(Encoded) == &Value, "another pointer\n");
    ok(DecodeSystemPointer(System) == &Value, "another pointer\n");
    ok(DecodePointer(EncodePointer(NULL)) == NULL, "another null pointer\n");
    ok(EncodePointer(&Value) == Encoded, "two encodings\n");

    /* A continue handler runs after an exception handler resumed the thread */
    First = AddVectoredExceptionHandler(1, Resume);
    Handler = AddVectoredContinueHandler(1, CountContinue);
    ok(Handler != NULL, "no handler\n");
    RaiseException(0xe0001234, 0, 0, NULL);
    ok_int(Continued, 1);
    ok(RemoveVectoredContinueHandler(Handler) != 0, "not removed\n");
    ok(RemoveVectoredContinueHandler(Handler) == 0, "removed twice\n");
    RaiseException(0xe0001234, 0, 0, NULL);
    ok_int(Continued, 1);
    RemoveVectoredExceptionHandler(First);
}

static void TestCharacters(void)
{
    WORD Types[4];
    char Text[4];

    ok(GetStringTypeA(LOCALE_USER_DEFAULT, CT_CTYPE1, "aZ5 ", 4, Types), "error %lu\n", GetLastError());
    ok_hex(Types[0], C1_DEFINED | C1_ALPHA | C1_LOWER | C1_XDIGIT);
    ok_hex(Types[1], C1_DEFINED | C1_ALPHA | C1_UPPER);
    ok_hex(Types[2], C1_DEFINED | C1_DIGIT | C1_XDIGIT);
    ok_hex(Types[3], C1_DEFINED | C1_SPACE | C1_BLANK);
    ok(GetStringTypeExA(LOCALE_USER_DEFAULT, CT_CTYPE2, "a5", 2, Types), "error %lu\n", GetLastError());
    ok_hex(Types[0], C2_LEFTTORIGHT);
    ok_hex(Types[1], C2_EUROPENUMBER);
    ok(GetStringTypeExW(LOCALE_USER_DEFAULT, CT_CTYPE1, L"\x05d0!", 2, Types), "error %lu\n", GetLastError());
    ok_hex(Types[0], C1_DEFINED | C1_ALPHA);
    ok_hex(Types[1], C1_DEFINED | C1_PUNCT);
    SetLastError(0);
    ok(!GetStringTypeExW(LOCALE_USER_DEFAULT, 99, L"a", 1, Types) && GetLastError() == ERROR_INVALID_PARAMETER, "error %lu\n", GetLastError());
    SetLastError(0);
    ok(!GetStringTypeExA(LOCALE_USER_DEFAULT, CT_CTYPE1, NULL, 1, Types) && GetLastError() == ERROR_INVALID_PARAMETER, "error %lu\n", GetLastError());

    ok(lstrcpynA(Text, "abcdef", 4) == Text && !strcmp(Text, "abc"), "\"%s\"\n", Text);
}

static void TestLanguages(void)
{
    WCHAR Name[64], Short[4];
    char NameA[64];

    /* The size leaves out the terminator, a small buffer gets as much as fits */
    ok_int(VerLanguageNameW(MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US), Name, 64), lstrlenW(Name));
    ok(wcsstr(Name, L"English") != NULL, "%s\n", wine_dbgstr_w(Name));
    ok_int(VerLanguageNameW(MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US), Short, 4), 3);
    ok(!wcsncmp(Short, Name, 3) && !Short[3], "%s\n", wine_dbgstr_wn(Short, 4));
    ok_int(VerLanguageNameA(MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US), NameA, 64), lstrlenA(NameA));
    ok(strstr(NameA, "English") != NULL, "%s\n", NameA);

    /* The names of the documentation: only one sort of Spanish has its sort in the name */
    ok_int(VerLanguageNameW(0x040a, Name, 64), 26);
    ok_wstr(Name, L"Spanish (Traditional Sort)");
    ok_int(VerLanguageNameA(0x040a, NameA, 64), 26);
    ok_str(NameA, "Spanish (Traditional Sort)");
    ok_int(VerLanguageNameW(0x040a, Short, 4), 3);
    ok_wstr(Short, L"Spa");

    /* An unknown identifier is no error */
    ok_int(VerLanguageNameW(0xffff, Name, 64), 16);
    ok_wstr(Name, L"Language Neutral");
    ok_int(VerLanguageNameA(0xffff, NameA, 64), 16);
    ok_str(NameA, "Language Neutral");
    ok_int(VerLanguageNameW(0xffff, Short, 4), 3);
    ok_wstr(Short, L"Lan");
}

static void TestHandles(void)
{
    HANDLE First = CreateEventW(NULL, FALSE, FALSE, NULL), Second = CreateEventW(NULL, FALSE, FALSE, NULL), Copy;
    CRITICAL_SECTION Section;
    SYSTEM_INFO System;
    ULONG64 Before = 0, After = 0;
    volatile int i;

    DuplicateHandle(GetCurrentProcess(), First, GetCurrentProcess(), &Copy, 0, FALSE, DUPLICATE_SAME_ACCESS);
    ok(CompareObjectHandles(First, Copy), "a copy is another object\n");
    ok(!CompareObjectHandles(First, Second), "two events are the same object\n");
    CloseHandle(Copy);
    CloseHandle(First);
    CloseHandle(Second);

    /* The previous spin count is returned. With one processor it is always 0. */
    GetSystemInfo(&System);
    ok(InitializeCriticalSectionAndSpinCount(&Section, 1000), "error %lu\n", GetLastError());
    ok_int(SetCriticalSectionSpinCount(&Section, 2000), System.dwNumberOfProcessors > 1 ? 1000 : 0);
    ok_int(SetCriticalSectionSpinCount(&Section, 0), System.dwNumberOfProcessors > 1 ? 2000 : 0);
    DeleteCriticalSection(&Section);

    ok(QueryThreadCycleTime(GetCurrentThread(), &Before), "error %lu\n", GetLastError());
    for (i = 0; i < 1000000; i++);
    ok(QueryThreadCycleTime(GetCurrentThread(), &After), "error %lu\n", GetLastError());
    ok(After > Before && Before != 0, "%I64u, then %I64u cycles\n", Before, After);
    SetLastError(0);
    ok(!QueryThreadCycleTime((HANDLE)0x1235, &After) && GetLastError() == ERROR_INVALID_HANDLE, "error %lu\n", GetLastError());
}

static void TestMemory(void)
{
    HANDLE Mapping = CreateFileMappingFromApp(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0x20000, NULL);
    MEMORY_BASIC_INFORMATION Info;
    BYTE *First, *Second;

    ok(Mapping != NULL, "error %lu\n", GetLastError());
    First = MapViewOfFileFromApp(Mapping, FILE_MAP_WRITE, 0, 0);
    Second = MapViewOfFileFromApp(Mapping, FILE_MAP_READ, 0x10000, 0x1000);
    ok(First && Second, "error %lu\n", GetLastError());
    if (First && Second)
    {
        First[0x10000] = 0x5a;
        ok_hex(Second[0], 0x5a);
        VirtualQuery(Second, &Info, sizeof(Info));
        ok_hex(Info.Protect, PAGE_READONLY);
        ok(UnmapViewOfFileEx(Second, 0), "error %lu\n", GetLastError());
        VirtualQuery(Second, &Info, sizeof(Info));
        ok_hex(Info.State, MEM_FREE);
        ok(UnmapViewOfFileEx(First, 0), "error %lu\n", GetLastError());
        ok(!UnmapViewOfFileEx(First, 0), "unmapped twice\n");
    }
    CloseHandle(Mapping);
    SetLastError(0);
    ok(!CreateFileMappingFromApp(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, NULL) && GetLastError() == ERROR_INVALID_PARAMETER, "error %lu\n", GetLastError());

    /* The pages stay committed and writable after their content was given up */
    First = VirtualAlloc(NULL, 0x2000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    First[0] = 1;
    ok_int(DiscardVirtualMemory(First, 0x2000), ERROR_SUCCESS);
    First[0] = 2;
    ok_int(First[0], 2);
    ok(DiscardVirtualMemory(First + 1, 0x1000) != ERROR_SUCCESS, "an address inside of a page was accepted\n");
    VirtualFree(First, 0, MEM_RELEASE);
}

static void TestNamespaces(void)
{
    HANDLE Boundary = CreateBoundaryDescriptorA("SmallHelpers boundary", 0), Space, Again, Event;
    SID_IDENTIFIER_AUTHORITY World = { SECURITY_WORLD_SID_AUTHORITY };
    PSID Sid;

    ok(Boundary != NULL, "error %lu\n", GetLastError());
    AllocateAndInitializeSid(&World, 1, SECURITY_WORLD_RID, 0, 0, 0, 0, 0, 0, 0, &Sid);
    ok(AddSIDToBoundaryDescriptor(&Boundary, Sid), "error %lu\n", GetLastError());
    SetLastError(0);
    ok(!OpenPrivateNamespaceA(Boundary, "SmallHelpers") && GetLastError() == ERROR_PATH_NOT_FOUND, "error %lu\n", GetLastError());
    Space = CreatePrivateNamespaceA(NULL, Boundary, "SmallHelpers");
    ok(Space != NULL, "error %lu\n", GetLastError());
    if (Space)
    {
        Again = OpenPrivateNamespaceA(Boundary, "SmallHelpers");
        ok(Again != NULL, "error %lu\n", GetLastError());
        if (Again) ClosePrivateNamespace(Again, 0);
        SetLastError(0);
        ok(!CreatePrivateNamespaceA(NULL, Boundary, "SmallHelpers") && GetLastError() == ERROR_ALREADY_EXISTS, "error %lu\n", GetLastError());
        Event = CreateEventA(NULL, FALSE, FALSE, "SmallHelpers\\event");
        ok(Event != NULL, "error %lu\n", GetLastError());
        CloseHandle(Event);
        ok(ClosePrivateNamespace(Space, PRIVATE_NAMESPACE_FLAG_DESTROY), "error %lu\n", GetLastError());
    }
    DeleteBoundaryDescriptor(Boundary);
    FreeSid(Sid);
}

START_TEST(SmallHelpers)
{
    TestPointers();
    TestCharacters();
    TestLanguages();
    TestHandles();
    TestMemory();
    TestNamespaces();
}
