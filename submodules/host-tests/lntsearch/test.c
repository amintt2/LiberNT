/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Matching, sums and the index of file names behind the search bar
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <libernt/search.h>

#define DAY (24ULL * 60 * 60 * 10000000)
#define ROOT SEARCH_REFERENCE(5, 5)
#define FOLDER SEARCH_NAME_FOLDER

static int Failures;

#define CHECK(Condition, ...) \
    do { if (!(Condition)) { Failures++; fprintf(stderr, "FAIL %d: ", __LINE__); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)

static size_t
Length(const wchar_t *Text)
{
    size_t Count = 0;

    while (Text[Count])
        Count++;
    return Count;
}

static const char *
Narrow(const wchar_t *Text)
{
    static char Buffers[4][512];
    static int Next;
    char *Buffer = Buffers[Next++ % 4];
    size_t i;

    for (i = 0; Text[i] && i < sizeof(Buffers[0]) - 1; i++)
        Buffer[i] = Text[i] == 0xA0 ? '_' : Text[i] < 0x80 ? (char)Text[i] : '?';
    Buffer[i] = 0;
    return Buffer;
}

static int
Same(const wchar_t *Left, const wchar_t *Right)
{
    size_t Count = Length(Left);

    return Count == Length(Right) && !memcmp(Left, Right, Count * sizeof(*Left));
}

static void
TestFold(void)
{
    static const struct { const wchar_t *Text; const char *Folded; } Cases[] =
    {
        { L"\u00C9t\u00E9 \u00C7a", "ete ca" }, { L"E\u0301te\u0301", "ete" }, { L"\u0152uvre stra\u00DFe", "oeuvre strasse" },
        { L"\u0141\u00F3d\u017A", "lodz" }, { L"l\u2019\u00E9t\u00E9", "l'ete" }, { L"\u041F\u0420\u0418\u0412\u0415\u0422", "\xD0\xBF\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82" },
        { L"\u0391\u03AF\u03C2", "\xCE\xB1\xCE\xB9\xCF\x83" }, { L"3\u00D74", "3\xC3\x97""4" }, { L"\uFF21\uFF22", "ab" },
        { L"\xD83D\xDE00", "\xF0\x9F\x98\x80" }, { L"\u6771\u4EAC", "\xE6\x9D\xB1\xE4\xBA\xAC" },
    };
    char Folded[64];
    size_t i;

    for (i = 0; i < sizeof(Cases) / sizeof(Cases[0]); i++)
    {
        SearchFold(Cases[i].Text, (size_t)-1, Folded, sizeof(Folded));
        CHECK(!strcmp(Folded, Cases[i].Folded), "fold %u gave %s, not %s", (unsigned)i, Folded, Cases[i].Folded);
    }
    CHECK(SearchFold(L"ab\u6771", 3, Folded, 5) == 2 && !strcmp(Folded, "ab"), "a character was cut in two");
}

static int
Score(const wchar_t *Query, const wchar_t *Name, const wchar_t *Keywords)
{
    SEARCH_QUERY Parsed;

    SearchParse(Query, &Parsed);
    return SearchScore(&Parsed, Name, Keywords);
}

static void
TestScore(void)
{
    static const struct { const wchar_t *Query, *Name, *Keywords; int Score; } Cases[] =
    {
        { L"firefox", L"Firefox", NULL, SEARCH_EXACT }, { L"fire", L"Firefox", NULL, SEARCH_START },
        { L"code", L"Visual Studio Code", NULL, SEARCH_WORD }, { L"vsc", L"Visual Studio Code", NULL, SEARCH_INITIALS },
        { L"fox", L"Firefox", NULL, SEARCH_INSIDE }, { L"moniteur", L"Affichage", L"\u00E9cran moniteur", SEARCH_KEYWORD },
        { L"ecran", L"Affichage", L"\u00E9cran moniteur", SEARCH_KEYWORD }, { L"niteur", L"Affichage", L"\u00E9cran moniteur", 0 },
        { L"firfox", L"Firefox", NULL, SEARCH_TYPO }, { L"fierfox", L"Firefox", NULL, SEARCH_TYPO },
        { L"firrefox", L"Firefox", NULL, SEARCH_TYPO }, { L"firegox", L"Firefox", NULL, SEARCH_TYPO },
        { L"ifrefox", L"Firefox", NULL, SEARCH_TYPO }, { L"calculatrixe", L"Calculatrice", NULL, SEARCH_TYPO },
        { L"xirefox", L"Firefox", NULL, 0 }, { L"firgox", L"Firefox", NULL, 0 }, { L"frx", L"Firefox", NULL, 0 },
        { L"\u043F\u0440\u0438\u0432\u0438\u0442", L"\u041F\u0440\u0438\u0432\u0435\u0442", NULL, SEARCH_TYPO },
        { L"studio visual", L"Visual Studio Code", NULL, (SEARCH_WORD + SEARCH_START) / 2 },
        { L"studio word", L"Visual Studio Code", NULL, 0 }, { L"  FIRE   fox ", L"Fire Fox", NULL, SEARCH_EXACT },
        { L"", L"Firefox", NULL, 0 }, { L"   ", L"Firefox", NULL, 0 }, { L"a", L"", NULL, 0 },
    };
    size_t i;

    for (i = 0; i < sizeof(Cases) / sizeof(Cases[0]); i++)
    {
        int Got = Score(Cases[i].Query, Cases[i].Name, Cases[i].Keywords);

        CHECK(Got == Cases[i].Score, "score %u: %s in %s gave %d, not %d", (unsigned)i, Narrow(Cases[i].Query), Narrow(Cases[i].Name),
              Got, Cases[i].Score);
    }
}

static void
TestUse(void)
{
    SEARCH_USE Use = { 0 };
    uint64_t Now = 150000 * DAY;
    int i, Once;

    CHECK(SearchUseBonus(&Use, Now) == 0, "what was never used has a bonus");
    SearchAddUse(&Use, Now);
    Once = SearchUseBonus(&Use, Now);
    CHECK(Once > 0, "one use counts for nothing");
    for (i = 0; i < 50; i++)
        SearchAddUse(&Use, Now);
    CHECK(SearchUseBonus(&Use, Now) == 42, "the bonus grew to %d", SearchUseBonus(&Use, Now));
    CHECK(SearchUseBonus(&Use, Now + 14 * DAY) == 21, "14 days left %d", SearchUseBonus(&Use, Now + 14 * DAY));
    CHECK(SearchUseBonus(&Use, Now + 7 * DAY) == 31, "7 days left %d", SearchUseBonus(&Use, Now + 7 * DAY));
    CHECK(SearchUseBonus(&Use, Now + 4000 * DAY) == 0, "old use never ends");
    CHECK(SearchUseBonus(&Use, Now - DAY) == 42, "a clock set back changes the bonus");
    Use.Weight = 0xFFFFFFFF;
    CHECK(SearchUseBonus(&Use, Now) == 42, "a damaged weight is not limited");
}

static void
TestEvaluate(void)
{
    static const struct { const wchar_t *Text; wchar_t Decimal; const wchar_t *Result; } Cases[] =
    {
        { L"2+2", ',', L"4" }, { L"12,5*4", ',', L"50" }, { L"12.5 * 4", ',', L"50" }, { L"1/4", ',', L"0,25" }, { L"1/4 =", '.', L"0.25" },
        { L"200 + 10%", ',', L"220" }, { L"200 - 10 %", ',', L"180" }, { L"15 % de 80", ',', L"12" }, { L"15% of 80", '.', L"12" },
        { L"50%", ',', NULL }, { L"2^10", ',', L"1024" }, { L"-2^2", ',', L"-4" }, { L"2^3^2", ',', L"512" }, { L"2^-1", ',', L"0,5" },
        { L"(1+2)*3", ',', L"9" }, { L"(1+2", ',', L"3" }, { L"3 x 4", ',', L"12" }, { L"3\u00D74", ',', L"12" }, { L"8\u00F72", ',', L"4" },
        { L"0,1+0,2", ',', L"0,3" }, { L"1 000 + 1", ',', L"1001" }, { L"1\u202F000,5 + 1", ',', L"1001,5" }, { L"1,000.5+1", '.', L"1001.5" },
        { L"1,000+1", '.', L"1001" }, { L"1,000+1", ',', L"2" }, { L"1.234.567+1", ',', L"1234568" }, { L"sqrt(16)", ',', L"4" },
        { L"racine 9", ',', L"3" }, { L"10 mod 3", ',', NULL }, { L"5/0", ',', NULL }, { L"sqrt(-1)", ',', NULL }, { L"2024", ',', NULL },
        { L"-5", ',', NULL }, { L"2026-12-31", ',', NULL }, { L"31/12/2026", ',', NULL }, { L"192.168.1.1", ',', NULL }, { L"7-zip", ',', NULL },
        { L"01 02 03", ',', NULL }, { L"2+", ',', NULL }, { L"c++", ',', NULL }, { L"", ',', NULL }, { L"9^9^9", ',', NULL },
        { L"10 km en mi", '.', L"6.213711922\u00A0mi" }, { L"10km in m", '.', L"10000\u00A0m" }, { L"5 in in cm", '.', L"12.7\u00A0cm" },
        { L"100 \u00B0F en \u00B0C", ',', L"37,77777778\u00A0\u00B0C" }, { L"37 c to f", '.', L"98.6\u00A0\u00B0F" }, { L"0 k en c", ',', L"-273,15\u00A0\u00B0C" },
        { L"-40 c en f", ',', L"-40\u00A0\u00B0F" }, { L"1 gio en go", ',', L"1,073741824\u00A0GB" }, { L"2 h en min", ',', L"120\u00A0min" },
        { L"3 to en go", ',', L"3000\u00A0GB" }, { L"90 km/h en m/s", ',', L"25\u00A0m/s" }, { L"2+3 kg en g", ',', L"5000\u00A0g" },
        { L"10 km en kg", ',', NULL }, { L"10 km", ',', NULL }, { L"10 km en km", ',', NULL }, { L"10 km en mi x", ',', NULL },
    };
    wchar_t Result[64], Deep[SEARCH_QUERY_CHARS + 1];
    size_t i;

    for (i = 0; i < sizeof(Cases) / sizeof(Cases[0]); i++)
    {
        int Got = SearchEvaluate(Cases[i].Text, Cases[i].Decimal, Result, 64);

        CHECK(Got == (Cases[i].Result != NULL) && (!Got || Same(Result, Cases[i].Result)), "%s gave %s, not %s",
              Narrow(Cases[i].Text), Got ? Narrow(Result) : "nothing", Cases[i].Result ? Narrow(Cases[i].Result) : "nothing");
    }
    for (i = 0; i < SEARCH_QUERY_CHARS; i++)
        Deep[i] = '(';
    Deep[SEARCH_QUERY_CHARS] = 0;
    CHECK(!SearchEvaluate(Deep, ',', Result, 64), "brackets without end gave a sum");
    CHECK(!SearchEvaluate(L"1/3", ',', Result, 4), "a result was cut");
}

static void
Set(SEARCH_NAMES *Names, unsigned Record, unsigned Sequence, uint64_t Parent, unsigned Flags, const wchar_t *Name)
{
    CHECK(SearchNamesSet(Names, SEARCH_REFERENCE(Record, Sequence), Parent, Flags, Name, Length(Name)), "%s was refused", Narrow(Name));
}

static size_t
Find(SEARCH_NAMES *Names, const wchar_t *Text, const SEARCH_HIT *After, SEARCH_HIT *Hits, size_t Count)
{
    SEARCH_QUERY Query;

    SearchParse(Text, &Query);
    return SearchNamesFind(Names, &Query, After, Hits, Count);
}

static void
TestNames(void)
{
    SEARCH_NAMES *Names = SearchNamesCreate(ROOT);
    uint64_t Folders[8];
    SEARCH_HIT Hits[8];
    wchar_t Path[260];
    unsigned Flags;
    size_t Count, i;

    Set(Names, 40, 1, ROOT, FOLDER, L"Users");
    Set(Names, 41, 2, SEARCH_REFERENCE(40, 1), FOLDER, L"\u00C9lodie");
    Set(Names, 42, 3, SEARCH_REFERENCE(41, 2), 0, L"Facture \u00E9t\u00E9.PDF");
    Set(Names, 43, 1, SEARCH_REFERENCE(41, 2), 0, L"facture.txt");
    Set(Names, 44, 1, ROOT, FOLDER, L"Windows");
    Set(Names, 45, 1, SEARCH_REFERENCE(44, 1), 0, L"facture");
    Set(Names, 46, 1, SEARCH_REFERENCE(41, 2), SEARCH_NAME_HIDDEN, L"facture.tmp");
    CHECK(SearchNamesCount(Names) == 7, "%u names", (unsigned)SearchNamesCount(Names));

    Count = Find(Names, L"facture", NULL, Hits, 8);
    CHECK(Count == 4 && Hits[0].Record == 43 && Hits[1].Record == 42 && Hits[2].Record == 45 && Hits[3].Record == 46,
          "facture: %u hits, first %u", (unsigned)Count, Hits[0].Record);
    Count = Find(Names, L"FACTURE ete", NULL, Hits, 8);
    CHECK(Count == 1 && Hits[0].Record == 42, "accents: %u hits", (unsigned)Count);
    Count = Find(Names, L"pdf \u00C9t\u00C9", NULL, Hits, 8);
    CHECK(Count == 1 && Hits[0].Record == 42, "words in any order: %u hits", (unsigned)Count);
    CHECK(Find(Names, L"e", NULL, Hits, 8) == 1 && Hits[0].Record == 41, "one letter does not find a start with an accent");
    CHECK(Find(Names, L"d", NULL, Hits, 8) == 0, "one letter finds more than starts");

    Find(Names, L"facture", NULL, Hits, 2);
    Count = Find(Names, L"facture", &Hits[1], Hits + 2, 6);
    CHECK(Count == 2 && Hits[2].Record == 45 && Hits[3].Record == 46, "the second page has %u hits", (unsigned)Count);

    Count = SearchNamesPath(Names, 42, Path, 260, Folders, 8, &Flags);
    CHECK(Count == 3 && Same(Path, L"\\Users\\\u00C9lodie\\Facture \u00E9t\u00E9.PDF"), "path %s", Narrow(Path));
    CHECK(Folders[0] == ROOT && Folders[1] == SEARCH_REFERENCE(40, 1) && Folders[2] == SEARCH_REFERENCE(41, 2), "wrong folders on the path");
    CHECK(!SearchNamesPath(Names, 42, Path, 20, Folders, 8, &Flags), "a path was cut");
    CHECK(!SearchNamesPath(Names, 42, Path, 260, Folders, 2, &Flags), "folders were left out");
    CHECK(SearchNamesPath(Names, 40, Path, 260, Folders, 8, &Flags) == 1 && Same(Path, L"\\Users") && Flags == FOLDER, "a folder in the root");

    /* A folder that was replaced by another with the same record must never lend its rights to the old names */
    Set(Names, 41, 3, SEARCH_REFERENCE(40, 1), FOLDER, L"Public");
    CHECK(!SearchNamesPath(Names, 42, Path, 260, Folders, 8, &Flags), "a name is in a folder that was replaced");
    SearchNamesRemove(Names, SEARCH_REFERENCE(41, 2));
    CHECK(SearchNamesCount(Names) == 7, "the removal of an old file took a new one away");
    SearchNamesRemove(Names, SEARCH_REFERENCE(41, 3));
    CHECK(SearchNamesCount(Names) == 6 && !SearchNamesPath(Names, 43, Path, 260, Folders, 8, &Flags), "a name without its folder has a path");
    CHECK(Find(Names, L"public", NULL, Hits, 8) == 0, "a removed name was found");

    Set(Names, 41, 4, SEARCH_REFERENCE(42, 3), FOLDER, L"a");
    Set(Names, 42, 3, SEARCH_REFERENCE(41, 4), FOLDER, L"b");
    CHECK(!SearchNamesPath(Names, 42, Path, 260, Folders, 8, &Flags), "a circle has a path");
    CHECK(Find(Names, L"b", NULL, Hits, 8) == 1, "a circle is searched for ever");
    CHECK(!SearchNamesSet(Names, SEARCH_REFERENCE(50, 1), ROOT, 0, L"a\nb", 3) && !SearchNamesSet(Names, 1ULL << 40, ROOT, 0, L"a", 1) &&
          !SearchNamesSet(Names, SEARCH_REFERENCE(50, 1), ROOT, 0, L"", 0), "a wrong name was taken");

    Set(Names, 45, 1, ROOT, 0, L"facture");
    Set(Names, 44, 1, ROOT, FOLDER, L"Archives");
    Set(Names, 47, 1, SEARCH_REFERENCE(44, 1), 0, L"zebra");
    Count = Find(Names, L"zebra", NULL, Hits, 8);
    CHECK(Count == 1 && Hits[0].Score == SEARCH_EXACT, "a renamed folder still hides its files");

    for (i = 0; i < 40000; i++)
    {
        wchar_t Name[32];
        size_t Digits = 0, Value = i;

        for (; Digits < 8; Digits++, Value /= 10)
            Name[Digits] = (wchar_t)('0' + Value % 10);
        Name[Digits] = i % 2 ? L'\u00E9' : L'e';
        CHECK(SearchNamesSet(Names, SEARCH_REFERENCE(100 + i % 500, i / 500 + 1), ROOT, 0, Name, 9), "name %u was refused", (unsigned)i);
    }
    CHECK(SearchNamesCount(Names) == 508, "%u names after many changes", (unsigned)SearchNamesCount(Names));
    CHECK(Find(Names, L"99993000e", NULL, Hits, 8) == 1 && Hits[0].Record == 599, "the last name is lost");
    CHECK(Find(Names, L"00000000e", NULL, Hits, 8) == 0, "an old name came back");
    CHECK(Find(Names, L"zebra", NULL, Hits, 8) == 1, "a name was lost while the text was compacted");
    SearchNamesDelete(Names);
}

/* Random names against a plain comparison of every name */
static void
TestRandomNames(void)
{
    static const wchar_t Letters[] = L"abAB\u00E9\u00DF .\u0416";
    SEARCH_NAMES *Names = SearchNamesCreate(ROOT);
    static wchar_t Texts[3000][24];
    static SEARCH_HIT Hits[3000];
    size_t i, j, Expected, Count;

    srand(1);
    for (i = 0; i < 3000; i++)
    {
        size_t Size = 1 + rand() % 20;

        for (j = 0; j < Size; j++)
            Texts[i][j] = Letters[rand() % 9];
        Set(Names, 100 + i, 1, ROOT, 0, Texts[i]);
    }
    for (i = 0; i < 300; i++)
    {
        wchar_t Text[8] = { 0 };
        SEARCH_QUERY Query;

        for (j = 0; j < 2 + i % 5; j++)
            Text[j] = Letters[rand() % 9];
        if (SearchParse(Text, &Query) == 0 || Query.Length < 2)
            continue;
        for (j = Expected = 0; j < 3000; j++)
        {
            char Folded[128];
            size_t Size = SearchFold(Texts[j], (size_t)-1, Folded, sizeof(Folded));

            Expected += SearchScoreFolded(&Query, Folded, Size) != 0;
        }
        Count = SearchNamesFind(Names, &Query, NULL, Hits, 3000);
        CHECK(Count == Expected, "random %u: %u hits, not %u", (unsigned)i, (unsigned)Count, (unsigned)Expected);
        for (j = 1; j < Count; j++)
        {
            CHECK(Hits[j - 1].Score > Hits[j].Score || (Hits[j - 1].Score == Hits[j].Score && Hits[j - 1].Length <= Hits[j].Length),
                  "random %u is not in order", (unsigned)i);
        }
        /* Page after page gives the same names, also when nothing of the first pages may be used */
        for (j = 0; j < Count;)
        {
            SEARCH_HIT Page[37];
            size_t Size = SearchNamesFind(Names, &Query, j ? &Hits[j - 1] : NULL, Page, 37);

            CHECK(Size == (Count - j < 37 ? Count - j : 37) && !memcmp(Page, Hits + j, Size * sizeof(*Page)), "random %u: the page at %u differs",
                  (unsigned)i, (unsigned)j);
            if (!Size)
                break;
            j += Size;
        }
    }
    SearchNamesDelete(Names);
}

static void
Measure(unsigned Count)
{
    static const wchar_t *const Words[] = { L"rapport", L"Photo", L"config", L"module", L"Facture", L"index", L"driver", L"notes", L"vacances", L"test" };
    static const wchar_t *const Queries[] = { L"r", L"fa", L"fact", L"photo 12", L"zzz", L"config.txt", L"e.t" };
    SEARCH_NAMES *Names = SearchNamesCreate(ROOT);
    struct timespec Start, End;
    SEARCH_HIT Hits[32];
    wchar_t Name[64];
    unsigned i, j;

    srand(2);
    for (i = 0; i < Count; i++)
    {
        const wchar_t *Word = Words[rand() % 9];
        unsigned Number = rand() % 100000;
        size_t Size = Length(Word);

        memcpy(Name, Word, Size * sizeof(*Name));
        Name[Size++] = i % 5 ? '-' : 0xE9;
        for (; Number; Number /= 10)
            Name[Size++] = '0' + Number % 10;
        memcpy(Name + Size, L".txt", 4 * sizeof(*Name));
        SearchNamesSet(Names, SEARCH_REFERENCE(100 + i, 1), i < 1000 ? ROOT : SEARCH_REFERENCE(100 + rand() % 1000, 1),
                       i < 1000 ? FOLDER : 0, Name, Size + 4);
    }
    for (i = 0; i < sizeof(Queries) / sizeof(Queries[0]); i++)
    {
        double Best = 1e9;

        for (j = 0; j < 10; j++)
        {
            double Time;

            clock_gettime(CLOCK_MONOTONIC, &Start);
            Find(Names, Queries[i], NULL, Hits, 32);
            clock_gettime(CLOCK_MONOTONIC, &End);
            Time = (End.tv_sec - Start.tv_sec) * 1e3 + (End.tv_nsec - Start.tv_nsec) / 1e6;
            Best = Time < Best ? Time : Best;
        }
        printf("%u names, %s: %.2f ms\n", Count, Narrow(Queries[i]), Best);
    }
    SearchNamesDelete(Names);
}

static size_t
AddRecord(unsigned char *Buffer, size_t Used, uint64_t Reference, uint64_t Parent, uint32_t Reason, uint32_t Attributes, const wchar_t *Name)
{
    uint16_t Size = (uint16_t)(Length(Name) * sizeof(*Name)), Offset = 60, Version = 2;
    uint32_t Total = (Offset + Size + 7) & ~7U;

    memset(Buffer + Used, 0, Total);
    memcpy(Buffer + Used, &Total, 4);
    memcpy(Buffer + Used + 4, &Version, 2);
    memcpy(Buffer + Used + 8, &Reference, 8);
    memcpy(Buffer + Used + 16, &Parent, 8);
    memcpy(Buffer + Used + 40, &Reason, 4);
    memcpy(Buffer + Used + 52, &Attributes, 4);
    memcpy(Buffer + Used + 56, &Size, 2);
    memcpy(Buffer + Used + 58, &Offset, 2);
    memcpy(Buffer + Used + Offset, Name, Size);
    return Used + Total;
}

static void
CountLinks(void *Context, SEARCH_NAMES *Names, uint64_t Reference)
{
    SearchNamesRemove(Names, Reference);
    ++*(unsigned *)Context;
}

static void
TestJournal(void)
{
    SEARCH_NAMES *Names = SearchNamesCreate(ROOT);
    _Alignas(8) unsigned char Buffer[1024];
    uint64_t Folders[8];
    SEARCH_HIT Hits[8];
    wchar_t Path[260];
    unsigned Flags, Links = 0;
    size_t Used, Cut, i;

    Used = AddRecord(Buffer, 0, SEARCH_REFERENCE(5, 5), ROOT, 0, 0x16, L".");
    Used = AddRecord(Buffer, Used, SEARCH_REFERENCE(30, 1), SEARCH_REFERENCE(11, 11), 0, 0x26, L"$Reparse");
    Used = AddRecord(Buffer, Used, SEARCH_REFERENCE(40, 1), ROOT, 0, 0x10, L"Folder");
    Used = AddRecord(Buffer, Used, SEARCH_REFERENCE(41, 1), SEARCH_REFERENCE(40, 1), 0x100, 0x20, L"first.txt");
    Used = AddRecord(Buffer, Used, SEARCH_REFERENCE(42, 1), SEARCH_REFERENCE(40, 1), 0x100, 0x22, L"second.txt");
    CHECK(SearchNamesApply(Names, Buffer, Used, CountLinks, &Links) && SearchNamesCount(Names) == 3, "%u names", (unsigned)SearchNamesCount(Names));
    CHECK(SearchNamesPath(Names, 42, Path, 260, Folders, 8, &Flags) == 2 && Same(Path, L"\\Folder\\second.txt") && Flags == SEARCH_NAME_HIDDEN,
          "path %s", Narrow(Path));

    Used = AddRecord(Buffer, 0, SEARCH_REFERENCE(41, 1), SEARCH_REFERENCE(40, 1), 0x1000, 0x20, L"first.txt");
    CHECK(SearchNamesApply(Names, Buffer, Used, CountLinks, &Links) && Find(Names, L"first", NULL, Hits, 8) == 1, "the old name alone changed something");
    Used = AddRecord(Buffer, 0, SEARCH_REFERENCE(41, 1), ROOT, 0x2000, 0x20, L"third.txt");
    Used = AddRecord(Buffer, Used, SEARCH_REFERENCE(41, 1), ROOT, 0x80003000, 0x20, L"third.txt");
    CHECK(SearchNamesApply(Names, Buffer, Used, CountLinks, &Links) && !Find(Names, L"first", NULL, Hits, 8) &&
          SearchNamesPath(Names, 41, Path, 260, Folders, 8, &Flags) == 1 && Same(Path, L"\\third.txt"), "a file was not moved");

    Used = AddRecord(Buffer, 0, SEARCH_REFERENCE(42, 1), ROOT, 0x10000, 0x20, L"other.txt");
    CHECK(SearchNamesApply(Names, Buffer, Used, CountLinks, &Links) && Links == 1 && !Find(Names, L"other", NULL, Hits, 8), "a link was not looked up");
    Used = AddRecord(Buffer, 0, SEARCH_REFERENCE(41, 1), ROOT, 0x80000300, 0x20, L"third.txt");
    CHECK(SearchNamesApply(Names, Buffer, Used, CountLinks, &Links) && SearchNamesCount(Names) == 1, "a deleted file stayed");
    Used = AddRecord(Buffer, 0, SEARCH_REFERENCE(41, 2), ROOT, 0x100, 0x20, L"fourth.txt");
    Used = AddRecord(Buffer, Used, SEARCH_REFERENCE(41, 1), ROOT, 0x200, 0x20, L"third.txt");
    CHECK(SearchNamesApply(Names, Buffer, Used, CountLinks, &Links) && Find(Names, L"fourth", NULL, Hits, 8) == 1, "the end of an old file took a new one away");

    Used = AddRecord(Buffer, 0, SEARCH_REFERENCE(50, 1), ROOT, 0, 0x20, L"damaged.txt");
    for (Cut = 60; Cut < Used; Cut++)
        CHECK(!SearchNamesApply(Names, Buffer, Cut, CountLinks, &Links), "%u of %u bytes were taken", (unsigned)Cut, (unsigned)Used);
    CHECK(SearchNamesApply(Names, Buffer, 0, CountLinks, &Links), "no records are an error");
    for (i = 0; i < 20000; i++)
    {
        Used = AddRecord(Buffer, 0, SEARCH_REFERENCE(50, 1), ROOT, 0, 0x20, L"damaged.txt");
        Used = AddRecord(Buffer, Used, SEARCH_REFERENCE(51, 1), ROOT, 0, 0x20, L"damaged too.txt");
        Buffer[rand() % Used] = (unsigned char)rand();
        Buffer[rand() % 8] = (unsigned char)rand();
        SearchNamesApply(Names, Buffer, Used, CountLinks, &Links);
    }
    SearchNamesDelete(Names);
}

/* Folder n holds the names n + 'a'. A bit of Refused closes a folder */
typedef struct _FAKE_VOLUME
{
    unsigned Refused;
    unsigned Asked;
} FAKE_VOLUME;

static int
FakeIsListed(void *Context, uint64_t Folder, const wchar_t *Name, size_t Length)
{
    FAKE_VOLUME *Volume = Context;

    Volume->Asked |= 1U << (Folder & 31);
    return Length == 1 && Name[0] == 'a' + Folder && !(Volume->Refused & (1U << (Folder & 31)));
}

static void
TestRights(void)
{
    static const uint64_t Folders[] = { 0, 1, 2, 3, 4, 5 };
    static const wchar_t *const Paths[] = { L"\\a", L"\\a\\b", L"\\a\\b\\c", L"\\a\\b\\c\\d", L"\\a\\b\\c\\d\\e", L"\\a\\b\\c\\d\\e\\f" };
    static const wchar_t *const Wrong[] = { L"", L"\\", L"a\\b\\c", L"\\a\\b", L"\\a\\b\\c\\d", L"\\a\\\\c", L"\\a\\b\\", L"\\a\\x\\c", L"\\a\\b\\x" };
    static SEARCH_SEEN Seen;
    FAKE_VOLUME Volume;
    uint64_t Pair[2] = { 0 };
    size_t Depth, i;
    unsigned Refused;

    for (Refused = 0; Refused < 64; Refused++)
    {
        Volume.Refused = Refused;
        memset(&Seen, 0, sizeof(Seen));
        /* The second round answers from what the first one found out */
        for (i = 0; i < 12; i++)
        {
            Depth = i % 6 + 1;
            CHECK(SearchMaySee(Paths[Depth - 1], Folders, Depth, &Seen, FakeIsListed, &Volume) == !(Refused & ((1U << Depth) - 1)),
                  "depth %u with the closed folders %x", (unsigned)Depth, Refused);
        }
    }
    Volume.Refused = Volume.Asked = 0;
    memset(&Seen, 0, sizeof(Seen));
    CHECK(SearchMaySee(Paths[5], Folders, 6, &Seen, FakeIsListed, &Volume) && Volume.Asked == 63, "only the folders %x were asked", Volume.Asked);
    for (i = 0; i < sizeof(Wrong) / sizeof(Wrong[0]); i++)
    {
        memset(&Seen, 0, sizeof(Seen));
        CHECK(!SearchMaySee(Wrong[i], Folders, 3, &Seen, FakeIsListed, &Volume), "the path %s does not belong to the folders", Narrow(Wrong[i]));
    }
    CHECK(!SearchMaySee(L"\\a", Folders, 0, &Seen, FakeIsListed, &Volume), "a path without folders");

    /* More folders than are remembered, and a folder that is reached through another parent */
    memset(&Seen, 0, sizeof(Seen));
    for (i = 0; i < 2000; i++)
    {
        Pair[1] = i % 2 ? 1 : 1000 + i;
        Volume.Refused = 0;
        CHECK(SearchMaySee(L"\\a\\b", Pair, 2, &Seen, FakeIsListed, &Volume) == (Pair[1] == 1), "folder %u", (unsigned)Pair[1]);
    }
    Pair[0] = 2;
    Pair[1] = 1;
    Volume.Refused = 4;
    CHECK(!SearchMaySee(L"\\c\\b", Pair, 2, &Seen, FakeIsListed, &Volume), "an answer for one parent was used for another");
}

int
main(int argc, char **argv)
{
    if (argc > 1)
    {
        Measure(strtoul(argv[1], NULL, 0));
        return 0;
    }
    TestFold();
    TestScore();
    TestUse();
    TestEvaluate();
    TestNames();
    TestRandomNames();
    TestJournal();
    TestRights();
    return Failures != 0;
}
