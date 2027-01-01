/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Read and write the conditions of access control entries
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
static int IsAlnum(unsigned int Character)
{
    return (Character >= 'a' && Character <= 'z') || (Character >= 'A' && Character <= 'Z') ||
           (Character >= '0' && Character <= '9');
}

#define iswalnum IsAlnum
#include "dll/win32/sechost/condition.c"
#include <hostcheck.h>

static DWORD LastError;

VOID WINAPI SetLastError(DWORD Error) { LastError = Error; }
HANDLE WINAPI GetProcessHeap(VOID) { return NULL; }
LPVOID WINAPI HeapAlloc(HANDLE Heap, DWORD Flags, SIZE_T Size) { return malloc(Size); }
BOOL WINAPI HeapFree(HANDLE Heap, DWORD Flags, LPVOID Memory) { free(Memory); return TRUE; }

VOID print_string(const WCHAR *Text, int Count, WCHAR **Out, ULONG *Length)
{
    if (Count == -1)
        Count = wcslen(Text);
    if (Length != NULL)
        *Length += Count;
    if (Out != NULL)
    {
        memcpy(*Out, Text, Count * sizeof(WCHAR));
        *Out += Count;
    }
}

BOOL parse_sid(struct sddl_domain_context *Context, const WCHAR *Text, const WCHAR **End, SID *Sid, DWORD *Size)
{
    *Size = 12;
    if (wcsncmp(Text, L"WD", 2) != 0 && wcsncmp(Text, L"BG", 2) != 0)
        return FALSE;
    if (Sid != NULL)
    {
        memset(Sid, 0, *Size);
        Sid->Revision = 1;
        Sid->SubAuthorityCount = 1;
        Sid->SubAuthority[0] = Text[0];
    }
    *End = Text + 2;
    return TRUE;
}

BOOL print_sid(PSID Sid, WCHAR **Out, ULONG *Length)
{
    print_string(((SID *)Sid)->SubAuthority[0] == L'W' ? L"WD" : L"BG", -1, Out, Length);
    return TRUE;
}

static DWORD Parse(PCWSTR Text, BYTE *Buffer, DWORD Space, PCWSTR *End)
{
    DWORD Size, Written;

    *End = Text;
    if (!ParseCondition(NULL, End, NULL, &Size))
        return 0;
    HOST_CHECK(Size <= Space && Size % 4 == 0);
    *End = Text;
    HOST_CHECK(ParseCondition(NULL, End, Buffer, &Written));
    HOST_CHECK(Written == Size);
    return Size;
}

static BOOL Show(const BYTE *Data, DWORD Size, WCHAR *Text)
{
    BYTE *Copy = malloc(Size + 1);
    ULONG Length = 0;
    WCHAR *Out = Text;
    BOOL Result;

    /* A block of its own lets the sanitizer see a read behind the condition */
    Copy = realloc(Copy, Size ? Size : 1);
    memcpy(Copy, Data, Size);
    Result = PrintCondition(Copy, Size, NULL, &Length);
    HOST_CHECK(PrintCondition(Copy, Size, &Out, NULL) == Result);
    if (Result)
        HOST_CHECK(Out == Text + Length);
    *Out = 0;
    free(Copy);
    return Result;
}

static void PrintWide(PCWSTR Text)
{
    while (*Text)
        putchar(*Text < 128 ? *Text : '?'), Text++;
    putchar('\n');
}

static const struct
{
    PCWSTR Input;
    PCWSTR Output;
} Good[] =
{
    {L"(a)", L"(a)"},
    {L"( a == 1 )", L"(a==1)"},
    {L"(a!=-1)", L"(a!=-1)"},
    {L"(a<+0x1F)", L"(a<+0x1f)"},
    {L"(a<=017)", L"(a<=017)"},
    {L"(a>0)", L"(a>0)"},
    {L"(a>=18446744073709551615)", L"(a>=18446744073709551615)"},
    {L"(a==-9223372036854775808)", L"(a==-9223372036854775808)"},
    {L"(@user.Title==\"PM\"&&(@User.Division==\"Finance\"||@User.Division ==\" Sales\"))",
     L"(@User.Title==\"PM\" && (@User.Division==\"Finance\" || @User.Division==\" Sales\"))"},
    {L"(@User.Project Any_of @Resource.Project)", L"(@User.Project Any_of @Resource.Project)"},
    {L"(@User.Project NOT_CONTAINS {1,\"b\" , #0a})", L"(@User.Project Not_Contains {1, \"b\", #0a})"},
    {L"(Member_of{SID(WD),SID( BG )}&&@Device.Bitlocker)", L"(Member_of {SID(WD), SID(BG)} && @Device.Bitlocker)"},
    {L"(Not_Device_Member_of_Any SID(BG))", L"(Not_Device_Member_of_Any SID(BG))"},
    {L"(exists a && Not_Exists @Resource.b)", L"(Exists a && Not_Exists @Resource.b)"},
    {L"(exists == 1)", L"(exists==1)"},
    {L"(Member_of == 1)", L"(Member_of==1)"},
    {L"(ContainsX Contains 1)", L"(ContainsX Contains 1)"},
    {L"(a || b && c)", L"(a || (b && c))"},
    {L"((a || b) && c)", L"((a || b) && c)"},
    {L"(a && b && c)", L"(a && b && c)"},
    {L"(a && (b && c))", L"(a && (b && c))"},
    {L"(!a==1&&b)", L"(!(a==1) && b)"},
    {L"(!(a && !b))", L"(!(a && !(b)))"},
    {L"(((a)))", L"(a)"},
    {L"(a==#1#2#3##)", L"(a==#01020300)"},
    {L"(a==#12)", L"(a==#12)"},
    {L"(@User.a%0020b-c==\"\")", L"(@User.a%0020b%002dc==\"\")"},
};

static const PCWSTR Bad[] =
{
    L"", L"a", L"()", L"(a", L"(a==)", L"(a==1", L"(a=1)", L"(a==b)", L"(a=={})", L"(a=={1,})", L"(a=={1)", L"(a==\"x)",
    L"(a==18446744073709551616)", L"(a==-9223372036854775809)",
    L"(a==0x)", L"(a==08)", L"(a==1f)", L"(a==#)", L"(a==-)",
    L"(a &&)", L"(&& a)", L"(a & b)", L"(a b)", L"(!)", L"(@User.==1)", L"(@Nobody.a==1)", L"(a%00==1)", L"(a%0000==1)",
    L"(Member_of{})", L"(Member_of{1})", L"(Member_of SID(XX))", L"(Member_of SID(WD)", L"(a==SID(WD))", L"(a=={{1}})",
    L"(exists 5==1)", L"(1==1 a)",
};

static void TestText(void)
{
    BYTE First[1024], Second[1024];
    WCHAR Text[512];
    PCWSTR End;
    DWORD Size, Index;

    for (Index = 0; Index < ARRAYSIZE(Good); Index++)
    {
        Size = Parse(Good[Index].Input, First, sizeof(First), &End);
        HOST_CHECK(Size != 0 && *End == 0);
        HOST_CHECK(Size != 0 && Show(First, Size, Text));
        HOST_CHECK(wcscmp(Text, Good[Index].Output) == 0);
        if (Size == 0 || wcscmp(Text, Good[Index].Output) != 0)
            PrintWide(Good[Index].Input), PrintWide(Text);
        HOST_CHECK(Parse(Text, Second, sizeof(Second), &End) == Size && memcmp(First, Second, Size) == 0);
    }
    for (Index = 0; Index < ARRAYSIZE(Bad); Index++)
    {
        Size = Parse(Bad[Index], First, sizeof(First), &End);
        HOST_CHECK(Size == 0);
        if (Size != 0)
            PrintWide(Bad[Index]);
    }
    HOST_CHECK(Parse(L"(a))", First, sizeof(First), &End) != 0 && wcscmp(End, L")") == 0);
}

static void TestBytes(void)
{
    static const BYTE Title[] =
    {
        'a', 'r', 't', 'x', 0xf8, 10, 0, 0, 0, 'T', 0, 'i', 0, 't', 0, 'l', 0, 'e', 0,
        0x10, 4, 0, 0, 0, 'V', 0, 'P', 0, 0x80, 0, 0, 0
    };
    static const BYTE Number[] =
    {
        'a', 'r', 't', 'x', 0xfa, 2, 0, 0, 0, 'n', 0, 0x50, 11, 0, 0, 0,
        4, 0xfe, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 2, 2, 0x86, 0xa2, 0, 0, 0
    };
    BYTE Buffer[128];
    PCWSTR End;

    HOST_CHECK(Parse(L"(Title==\"VP\")", Buffer, sizeof(Buffer), &End) == sizeof(Title));
    HOST_CHECK(memcmp(Buffer, Title, sizeof(Title)) == 0);
    HOST_CHECK(Parse(L"(!(@Resource.n Contains {-2}))", Buffer, sizeof(Buffer), &End) == sizeof(Number));
    HOST_CHECK(memcmp(Buffer, Number, sizeof(Number)) == 0);
}

static void TestDamage(void)
{
    BYTE Data[1024], Changed[1024];
    WCHAR Text[8192];
    PCWSTR End;
    DWORD Size, Index, Value, Shown = 0;

    Size = Parse(L"(!(@User.a==1 && Member_of {SID(WD), SID(BG)}) || (b Any_of {\"x\", #12} && exists c))", Data,
                 sizeof(Data), &End);
    HOST_CHECK(Size != 0);
    for (Index = 0; Index < Size; Index++)
    {
        Show(Data, Index, Text);
        for (Value = 0; Value < 256; Value++)
        {
            memcpy(Changed, Data, Size);
            Changed[Index] = Value;
            Shown += Show(Changed, Size, Text);
        }
    }
    HOST_CHECK(Shown >= Size);
    HOST_CHECK(!Show((const BYTE *)"artx", 4, Text));
    HOST_CHECK(LastError == ERROR_INVALID_ACL);
    HOST_CHECK(!Show((const BYTE *)"artx\x80\0\0\0", 8, Text));
    HOST_CHECK(Show((const BYTE *)"artx\xf8\2\0\0\0a\0\xa2", 12, Text));
    HOST_CHECK(!Show((const BYTE *)"artx\x10\2\0\0\0a\0\xa2", 12, Text));
    HOST_CHECK(!Show((const BYTE *)"artx\x10\2\0\0\0a\0\x87", 12, Text));
    HOST_CHECK(!Show((const BYTE *)"artx\xf8\2\0\0\0a\0\x89", 12, Text));
}

static void Fill(WCHAR *Text, WCHAR Character, DWORD Count)
{
    while (Count-- != 0)
        *Text++ = Character;
}

static void TestNesting(void)
{
    static WCHAR Text[70000], Printed[70000];
    static BYTE Data[0x20000];
    PCWSTR End;
    DWORD Index, Size;

    for (Index = 200; Index <= 300; Index += 100)
    {
        Fill(Text, L'(', Index);
        Text[Index] = L'a';
        Fill(Text + Index + 1, L')', Index);
        Text[2 * Index + 1] = 0;
        HOST_CHECK((Parse(Text, Data, sizeof(Data), &End) != 0) == (Index == 200));
    }
    for (Index = 0; Index < 60000; Index++)
        Text[Index] = L'(';
    HOST_CHECK(Parse(Text, Data, sizeof(Data), &End) == 0);
    for (Index = 0; Index < 60000; Index++)
        Text[Index] = Index ? L'!' : L'(';
    HOST_CHECK(Parse(Text, Data, sizeof(Data), &End) == 0);

    wcscpy(Text, L"(a");
    for (Index = 0; Index < 900; Index++)
        wcscpy(Text + 2 + Index * 5, L" && a");
    wcscpy(Text + 2 + Index * 5, L")");
    Size = Parse(Text, Data, sizeof(Data), &End);
    HOST_CHECK(Size != 0 && Show(Data, Size, Printed) && wcscmp(Printed, Text) == 0);
    memset(Data + 4, 0xa2, 60000);
    memcpy(Data + 4, "\xf8\x02\0\0\0a\0", 7);
    HOST_CHECK(!Show(Data, 60000, Printed));
}

static void TestSections(void)
{
    static const struct
    {
        PCWSTR Text;
        ULONG End;
    } Texts[] =
    {
        {L"", 0}, {L"BA", 2}, {L"BAG:BA", 3}, {L":", 0}, {L"(A;;GA;;;WD)S:(AU;;GA;;;WD)", 13},
        {L"(XA;;GA;;;WD;(Title=={\"A:B\"}))S:P", 31}, {L"(XA;;GA;;;WD;(Title==\"):S:(\"))S:", 31},
        {L"(XA;;GA;;;WD;(a==\"(\"))S:", 23}, {L"(XA;;GA;;;WD;(a:b==1))S:", 23}, {L"PAI(A;;GA;;;WD)", 15},
        {L"(A;;GA;;;WD))S:", 14}, {L"((A;;GA;;;WD)S:", 15}, {L"(a\"S:", 5}, {L"\"S:", 2},
    };
    ULONG Index;

    for (Index = 0; Index < _countof(Texts); Index++)
        HOST_CHECK(FindSectionEnd(Texts[Index].Text) == Texts[Index].Text + Texts[Index].End);
}

int main(void)
{
    TestSections();
    TestText();
    TestBytes();
    TestDamage();
    TestNesting();
    return HOST_CHECK_DONE();
}
