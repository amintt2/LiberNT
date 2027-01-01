/*
 * PROJECT:     LiberNT search library
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Text without case and accents, and how well a name answers what was typed
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <string.h>
#include <libernt/search.h>

#define FOLD_BUFFER 2048
#define TYPO_LETTERS 4
#define USE_STEP 12
#define USE_UNIT 256
#define USE_HALF_LIFE (14ULL * 24 * 60 * 60 * 10000000)

/* U+00C0 to U+017F. A digit stands for two letters */
static const char LatinBase[] =
    "aaaaaa1ceeeeiiiidnooooo*ouuuuy23aaaaaa1ceeeeiiiidnooooo/ouuuuy2y"
    "aaaaaaccccccccddddeeeeeeeeeegggggggghhhhiiiiiiiiii44jjkkkllllllllllnnnnnnnnnoooooo55rrrrrr"
    "ssssssssttttttuuuuuuuuuuuuwwyyyzzzzzzs";
static const char LatinPairs[][3] = { "ae", "th", "ss", "ij", "oe" };
static const uint16_t GreekAccents[][2] =
{
    { 0x386, 0x3B1 }, { 0x388, 0x3B5 }, { 0x389, 0x3B7 }, { 0x38A, 0x3B9 }, { 0x38C, 0x3BF }, { 0x38E, 0x3C5 },
    { 0x38F, 0x3C9 }, { 0x3AA, 0x3B9 }, { 0x3AB, 0x3C5 }, { 0x3AC, 0x3B1 }, { 0x3AD, 0x3B5 }, { 0x3AE, 0x3B7 },
    { 0x3AF, 0x3B9 }, { 0x3C2, 0x3C3 }, { 0x3CA, 0x3B9 }, { 0x3CB, 0x3C5 }, { 0x3CC, 0x3BF }, { 0x3CD, 0x3C5 },
    { 0x3CE, 0x3C9 },
};

static uint32_t
FoldCharacter(uint32_t Character, uint32_t *Second)
{
    size_t i;

    *Second = 0;
    if (Character < 0x80)
        return Character >= 'A' && Character <= 'Z' ? Character + 0x20 : Character;
    if (Character >= 0xC0 && Character < 0x180)
    {
        char Base = LatinBase[Character - 0xC0];

        if (Character == 0xD7 || Character == 0xF7)
            return Character;
        if (Base >= '1' && Base <= '5')
        {
            *Second = LatinPairs[Base - '1'][1];
            return LatinPairs[Base - '1'][0];
        }
        return Base;
    }
    if (Character >= 0x300 && Character < 0x370)
        return 0;
    if (Character >= 0x370 && Character < 0x400)
    {
        for (i = 0; i < sizeof(GreekAccents) / sizeof(GreekAccents[0]); i++)
        {
            if (GreekAccents[i][0] == Character)
                return GreekAccents[i][1];
        }
        return Character >= 0x391 && Character <= 0x3A9 ? Character + 0x20 : Character;
    }
    if (Character >= 0x400 && Character < 0x530)
    {
        if (Character < 0x410)
            Character += 0x50;
        else if (Character < 0x430)
            Character += 0x20;
        else if ((Character >= 0x460 && Character < 0x482) || (Character >= 0x48A && Character < 0x4C0) || Character >= 0x4D0)
            Character |= 1;
        return Character == 0x451 ? 0x435 : Character;
    }
    switch (Character)
    {
        case 0xA0:
        case 0x2009:
        case 0x202F:
        case 0x3000:
            return ' ';
        case 0x2018:
        case 0x2019:
            return '\'';
        case 0x2010:
        case 0x2011:
        case 0x2013:
        case 0x2014:
        case 0x2212:
            return '-';
    }
    if (Character >= 0xFF01 && Character <= 0xFF5E)
        return FoldCharacter(Character - 0xFEE0, Second);
    return Character;
}

static size_t
PutCharacter(char *Buffer, size_t Size, uint32_t Character)
{
    size_t Length = Character < 0x80 ? 1 : Character < 0x800 ? 2 : Character < 0x10000 ? 3 : 4, i;
    static const unsigned char Lead[] = { 0, 0, 0xC0, 0xE0, 0xF0 };

    if (Length >= Size)
        return 0;
    for (i = Length - 1; i > 0; i--)
    {
        Buffer[i] = (char)(0x80 | (Character & 0x3F));
        Character >>= 6;
    }
    Buffer[0] = (char)(Lead[Length] | Character);
    return Length;
}

size_t
SearchFold(const wchar_t *Text, size_t Length, char *Folded, size_t Size)
{
    size_t Used = 0, i;

    if (!Size)
        return 0;
    for (i = 0; i < Length && Text[i]; i++)
    {
        uint32_t Character = (uint16_t)Text[i], Second;
        size_t Added;

        if (Character >= 0xD800 && Character < 0xDC00 && i + 1 < Length && ((uint16_t)Text[i + 1] & 0xFC00) == 0xDC00)
            Character = 0x10000 + ((Character & 0x3FF) << 10) + ((uint16_t)Text[++i] & 0x3FF);
        Character = FoldCharacter(Character, &Second);
        if (!Character)
            continue;
        Added = PutCharacter(Folded + Used, Size - Used, Character);
        if (!Added)
            break;
        if (Second)
        {
            size_t More = PutCharacter(Folded + Used + Added, Size - Used - Added, Second);

            if (!More)
                break;
            Added += More;
        }
        Used += Added;
    }
    Folded[Used] = 0;
    return Used;
}

size_t
SearchParse(const wchar_t *Text, SEARCH_QUERY *Query)
{
    char Folded[SEARCH_QUERY_BYTES];
    size_t Length = 0, i;

    memset(Query, 0, sizeof(*Query));
    while (Length < SEARCH_QUERY_CHARS && Text[Length])
        Length++;
    Length = SearchFold(Text, Length, Folded, sizeof(Folded));
    for (i = 0; i < Length; i++)
    {
        int Space = Folded[i] == ' ' || Folded[i] == '\t';

        if (Space && (!Query->Length || Query->Text[Query->Length - 1] == ' '))
            continue;
        if (!Space && (!Query->Length || Query->Text[Query->Length - 1] == ' ') && Query->Count < SEARCH_QUERY_WORDS)
            Query->Words[Query->Count++].Text = &Query->Text[Query->Length];
        Query->Text[Query->Length++] = Space ? ' ' : Folded[i];
    }
    if (Query->Length && Query->Text[Query->Length - 1] == ' ')
        Query->Length--;
    Query->Text[Query->Length] = 0;
    for (i = 0; i < Query->Count; i++)
    {
        const char *End = i + 1 < Query->Count ? Query->Words[i + 1].Text - 1 : Query->Text + Query->Length;

        Query->Words[i].Length = End - Query->Words[i].Text;
    }
    return Query->Count;
}

static int
IsSeparator(char Character)
{
    return (unsigned char)Character < 0x80 && !(Character >= 'a' && Character <= 'z') && !(Character >= '0' && Character <= '9');
}

static int
ScorePart(const char *Part, size_t PartLength, const char *Name, size_t Length)
{
    const char *Found = Name;
    int Best = 0;

    while (PartLength && Length - (Found - Name) >= PartLength &&
           (Found = memchr(Found, Part[0], Length - (Found - Name) - PartLength + 1)))
    {
        if (!memcmp(Found, Part, PartLength))
        {
            if (Found == Name)
                return SEARCH_START;
            if (IsSeparator(Found[-1]))
                return SEARCH_WORD;
            Best = SEARCH_INSIDE;
        }
        Found++;
    }
    return Best;
}

static int
ScoreWhole(const SEARCH_QUERY *Query, const char *Name, size_t Length)
{
    int Score = ScorePart(Query->Text, Query->Length, Name, Length);

    if (Score == SEARCH_START && (Length == Query->Length ||
        (Name[Query->Length] == '.' && !memchr(Name + Query->Length + 1, '.', Length - Query->Length - 1))))
    {
        return SEARCH_EXACT;
    }
    return Score;
}

int
SearchScoreFolded(const SEARCH_QUERY *Query, const char *Name, size_t Length)
{
    int Score = Query->Count ? ScoreWhole(Query, Name, Length) : 0, Total = 0;
    size_t i;

    if (Score || Query->Count < 2)
        return Score;
    for (i = 0; i < Query->Count; i++)
    {
        Score = ScorePart(Query->Words[i].Text, Query->Words[i].Length, Name, Length);
        if (!Score)
            return 0;
        Total += Score;
    }
    return Total / (int)Query->Count;
}

static int
MatchesInitials(const char *Part, size_t PartLength, const char *Name, size_t Length)
{
    size_t Matched = 0, i;

    for (i = 0; i < Length && Matched < PartLength; i++)
    {
        if (IsSeparator(Name[i]) || (i && !IsSeparator(Name[i - 1])))
            continue;
        if (Name[i] != Part[Matched])
            return 0;
        Matched++;
    }
    return PartLength > 1 && Matched == PartLength;
}

static size_t
CharacterLength(const char *Text)
{
    size_t Length = 1;

    while (((unsigned char)Text[Length] & 0xC0) == 0x80)
        Length++;
    return Length;
}

static int
StartsWith(const char *Text, const char *End, const char *Start, const char *StartEnd)
{
    return End - Text >= StartEnd - Start && !memcmp(Text, Start, StartEnd - Start);
}

/* One letter wrong, missing, too many or swapped with the next. The first letter has to be right, unless it is swapped */
static int
IsTypoOf(const char *Part, const char *PartEnd, const char *Word, const char *WordEnd)
{
    const char *First = Part;
    size_t PartNext, WordNext;

    while (Part < PartEnd && Word < WordEnd && *Part == *Word)
    {
        Part++;
        Word++;
    }
    while (Part > First && ((unsigned char)*Part & 0xC0) == 0x80)
    {
        Part--;
        Word--;
    }
    if (Part == PartEnd)
        return 1;
    PartNext = CharacterLength(Part);
    if (Word == WordEnd)
        return Part + PartNext == PartEnd;
    WordNext = CharacterLength(Word);
    if (Part + PartNext < PartEnd && Word + WordNext < WordEnd)
    {
        size_t Second = CharacterLength(Part + PartNext);

        if (Second == WordNext && !memcmp(Part + PartNext, Word, Second) &&
            CharacterLength(Word + WordNext) == PartNext && !memcmp(Part, Word + WordNext, PartNext) &&
            StartsWith(Word + WordNext + PartNext, WordEnd, Part + PartNext + Second, PartEnd))
        {
            return 1;
        }
    }
    if (Part == First)
        return 0;
    return StartsWith(Word + WordNext, WordEnd, Part + PartNext, PartEnd) ||
           StartsWith(Word, WordEnd, Part + PartNext, PartEnd) ||
           StartsWith(Word + WordNext, WordEnd, Part, PartEnd);
}

static int
MatchesTypo(const char *Part, size_t PartLength, const char *Name, size_t Length)
{
    size_t Letters = 0, Start, End, i;

    for (i = 0; i < PartLength; i++)
    {
        if (IsSeparator(Part[i]) || (Part[i] >= '0' && Part[i] <= '9'))
            return 0;
        Letters += ((unsigned char)Part[i] & 0xC0) != 0x80;
    }
    if (Letters < TYPO_LETTERS)
        return 0;
    for (Start = 0; Start < Length; Start = End + 1)
    {
        for (End = Start; End < Length && !IsSeparator(Name[End]); End++)
            ;
        if (End > Start && IsTypoOf(Part, Part + PartLength, Name + Start, Name + End))
            return 1;
    }
    return 0;
}

int
SearchScore(const SEARCH_QUERY *Query, const wchar_t *Name, const wchar_t *Keywords)
{
    char FoldedName[FOLD_BUFFER], FoldedKeywords[FOLD_BUFFER];
    size_t Length = SearchFold(Name, (size_t)-1, FoldedName, sizeof(FoldedName)), KeywordsLength = 0, i;
    int Score = Query->Count ? ScoreWhole(Query, FoldedName, Length) : 0, Total = 0;

    if (Score || !Query->Count)
        return Score;
    if (Keywords)
        KeywordsLength = SearchFold(Keywords, (size_t)-1, FoldedKeywords, sizeof(FoldedKeywords));
    for (i = 0; i < Query->Count; i++)
    {
        const char *Part = Query->Words[i].Text;
        size_t PartLength = Query->Words[i].Length;

        Score = ScorePart(Part, PartLength, FoldedName, Length);
        if (Score < SEARCH_INITIALS && MatchesInitials(Part, PartLength, FoldedName, Length))
            Score = SEARCH_INITIALS;
        if (!Score && KeywordsLength && ScorePart(Part, PartLength, FoldedKeywords, KeywordsLength) >= SEARCH_WORD)
            Score = SEARCH_KEYWORD;
        if (!Score && MatchesTypo(Part, PartLength, FoldedName, Length))
            Score = SEARCH_TYPO;
        if (!Score)
            return 0;
        Total += Score;
    }
    return Total / (int)Query->Count;
}

static uint32_t
CurrentWeight(const SEARCH_USE *Use, uint64_t FileTime)
{
    uint64_t Age = FileTime > Use->Time ? FileTime - Use->Time : 0, Halves = Age / USE_HALF_LIFE;
    uint32_t Weight = Use->Weight > SEARCH_USE_MAX * USE_UNIT ? SEARCH_USE_MAX * USE_UNIT : Use->Weight;

    if (Halves > 16)
        return 0;
    Weight >>= Halves;
    return Weight - (uint32_t)(Weight * ((Age % USE_HALF_LIFE) >> 20) / (USE_HALF_LIFE >> 20) / 2);
}

void
SearchAddUse(SEARCH_USE *Use, uint64_t FileTime)
{
    uint32_t Weight = CurrentWeight(Use, FileTime) + USE_STEP * USE_UNIT;

    Use->Weight = Weight > SEARCH_USE_MAX * USE_UNIT ? SEARCH_USE_MAX * USE_UNIT : Weight;
    Use->Time = FileTime;
}

int
SearchUseBonus(const SEARCH_USE *Use, uint64_t FileTime)
{
    return (int)(CurrentWeight(Use, FileTime) * 42 / (100 * USE_UNIT));
}
