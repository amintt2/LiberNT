/*
 * PROJECT:     LiberNT search library
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The names of all files of a volume in one block of text that is read from end to end for every search
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdlib.h>
#include <string.h>
#if defined(__SSE2__) || defined(_M_X64)
#include <emmintrin.h>
#define NAMES_SSE2
#endif
#include <libernt/search.h>

/* A name is a line feed, its record in five bytes above 0x7F, the name in UTF-8 and, unless it is all ASCII, NAME_FOLDED
   and the name without case and accents. Names with control characters are not kept */
#define NAME_HEADER 6
#define NAME_FOLDED '\x01'
#define NAME_DEAD '\x02'
#define NAME_CHARS 255
#define NAME_BYTES (NAME_HEADER + NAME_CHARS * 6 + 2)

#define ENTRY_USED 0x8000
#define ENTRY_BURIED 0x4000
#define ENTRY_BURIED_KNOWN 0x2000

#define DEPTH_LIMIT 256
#define RECORD_LIMIT 0x10000000
#define TEXT_LIMIT 0xF0000000
#define BURIED_PENALTY 40
#define HIDDEN_PENALTY 60
#define FOLDER_BONUS 3

typedef struct _NAME_ENTRY
{
    uint32_t Parent;
    uint32_t Offset;
    uint16_t Sequence;
    uint16_t ParentSequence;
    uint16_t Flags;
    uint16_t Reserved;
} NAME_ENTRY;

struct _SEARCH_NAMES
{
    NAME_ENTRY *Entries;
    size_t EntryCount;
    char *Text;
    size_t TextLength;
    size_t TextSize;
    size_t DeadLength;
    size_t Count;
    uint64_t Root;
    int BuriedStale;
};

typedef struct _NAME_SEARCH
{
    SEARCH_NAMES *Names;
    const SEARCH_QUERY *Query;
    const SEARCH_HIT *After;
    SEARCH_HIT *Hits;
    size_t Limit;
    size_t Count;
} NAME_SEARCH;

/* Folders full of files nobody looks for by name. Their files come last */
static const char *const BuriedFolders[] =
{
    "windows", "program files", "program files (x86)", "programdata", "appdata", "$recycle.bin", "system volume information",
    "node_modules", ".git", ".svn", "__pycache__", ".cache", "cache",
};

SEARCH_NAMES *
SearchNamesCreate(uint64_t RootReference)
{
    SEARCH_NAMES *Names = calloc(1, sizeof(*Names));

    if (Names)
        Names->Root = RootReference;
    return Names;
}

void
SearchNamesDelete(SEARCH_NAMES *Names)
{
    if (!Names)
        return;
    free(Names->Entries);
    free(Names->Text);
    free(Names);
}

size_t
SearchNamesCount(const SEARCH_NAMES *Names)
{
    return Names->Count;
}

static uint32_t
ReferenceRecord(uint64_t Reference)
{
    return (Reference & 0xFFFFFFFFFFFFULL) < RECORD_LIMIT ? (uint32_t)Reference : RECORD_LIMIT;
}

static NAME_ENTRY *
FindEntry(const SEARCH_NAMES *Names, uint32_t Record)
{
    return Record < Names->EntryCount && (Names->Entries[Record].Flags & ENTRY_USED) ? &Names->Entries[Record] : NULL;
}

static size_t
NameEnd(const SEARCH_NAMES *Names, size_t Offset)
{
    const char *Next = memchr(Names->Text + Offset + 1, '\n', Names->TextLength - Offset - 1);

    return Next ? (size_t)(Next - Names->Text) : Names->TextLength;
}

static uint32_t
NameRecord(const char *Name)
{
    uint32_t Record = 0;
    size_t i;

    for (i = 1; i < NAME_HEADER; i++)
        Record = (Record << 7) | (Name[i] & 0x7F);
    return Record;
}

static void
DropName(SEARCH_NAMES *Names, NAME_ENTRY *Entry)
{
    size_t End = NameEnd(Names, Entry->Offset);

    memset(Names->Text + Entry->Offset + 1, NAME_DEAD, End - Entry->Offset - 1);
    Names->DeadLength += End - Entry->Offset;
}

static void
CompactNames(SEARCH_NAMES *Names)
{
    size_t From = 0, To = 0;
    char *Text;

    while (From < Names->TextLength)
    {
        size_t End = NameEnd(Names, From);

        if (Names->Text[From + 1] != NAME_DEAD)
        {
            Names->Entries[NameRecord(Names->Text + From)].Offset = (uint32_t)To;
            memmove(Names->Text + To, Names->Text + From, End - From);
            To += End - From;
        }
        From = End;
    }
    Names->TextLength = To;
    Names->DeadLength = 0;
    if (To && To < Names->TextSize / 2 && (Text = realloc(Names->Text, To)))
    {
        Names->Text = Text;
        Names->TextSize = To;
    }
}

static size_t
BuildName(uint32_t Record, const wchar_t *Name, size_t Length, char *Text)
{
    size_t Used = NAME_HEADER, i;
    int Ascii = 1;

    if (!Length || Length > NAME_CHARS)
        return 0;
    Text[0] = '\n';
    for (i = NAME_HEADER - 1; i > 0; i--)
    {
        Text[i] = (char)(0x80 | (Record & 0x7F));
        Record >>= 7;
    }
    for (i = 0; i < Length; i++)
    {
        uint32_t Character = (uint16_t)Name[i];

        if (Character < 0x20)
            return 0;
        if (Character < 0x80)
        {
            Text[Used++] = (char)Character;
            continue;
        }
        Ascii = 0;
        if (Character < 0x800)
        {
            Text[Used++] = (char)(0xC0 | (Character >> 6));
        }
        else
        {
            Text[Used++] = (char)(0xE0 | (Character >> 12));
            Text[Used++] = (char)(0x80 | ((Character >> 6) & 0x3F));
        }
        Text[Used++] = (char)(0x80 | (Character & 0x3F));
    }
    if (!Ascii)
    {
        Text[Used++] = NAME_FOLDED;
        Used += SearchFold(Name, Length, Text + Used, NAME_BYTES - Used);
    }
    return Used;
}

static int
GrowEntries(SEARCH_NAMES *Names, uint32_t Record)
{
    size_t Count = Names->EntryCount + Names->EntryCount / 4 + 1024;
    NAME_ENTRY *Entries;

    if (Record < Names->EntryCount)
        return 1;
    if (Count <= Record)
        Count = (size_t)Record + 1024;
    Entries = realloc(Names->Entries, Count * sizeof(*Entries));
    if (!Entries)
        return 0;
    memset(Entries + Names->EntryCount, 0, (Count - Names->EntryCount) * sizeof(*Entries));
    Names->Entries = Entries;
    Names->EntryCount = Count;
    return 1;
}

static int
GrowText(SEARCH_NAMES *Names, size_t Added)
{
    size_t Size = Names->TextSize + Names->TextSize / 4 + 65536;
    char *Text;

    if (Names->TextLength + Added <= Names->TextSize)
        return 1;
    if (Names->TextLength + Added > TEXT_LIMIT)
        return 0;
    Text = realloc(Names->Text, Size);
    if (!Text)
        return 0;
    Names->Text = Text;
    Names->TextSize = Size;
    return 1;
}

int
SearchNamesSet(SEARCH_NAMES *Names, uint64_t Reference, uint64_t ParentReference, unsigned Flags,
               const wchar_t *Name, size_t Length)
{
    uint32_t Record = ReferenceRecord(Reference), Parent = ReferenceRecord(ParentReference);
    char Text[NAME_BYTES];
    size_t Added;
    NAME_ENTRY *Entry;

    if (Record == RECORD_LIMIT || Parent == RECORD_LIMIT)
        return 0;
    Added = BuildName(Record, Name, Length, Text);
    if (!Added || !GrowEntries(Names, Record))
    {
        SearchNamesRemove(Names, Reference);
        return 0;
    }
    Entry = &Names->Entries[Record];
    if (Entry->Flags & ENTRY_USED)
    {
        if ((Entry->Flags | Flags) & SEARCH_NAME_FOLDER)
            Names->BuriedStale = 1;
        if (NameEnd(Names, Entry->Offset) - Entry->Offset == Added && !memcmp(Names->Text + Entry->Offset, Text, Added))
            Added = 0;
        else
            DropName(Names, Entry);
    }
    if (Added)
    {
        if (Names->DeadLength > 65536 && Names->DeadLength > Names->TextLength / 4)
            CompactNames(Names);
        if (!GrowText(Names, Added))
        {
            Names->Count -= (Entry->Flags & ENTRY_USED) != 0;
            memset(Entry, 0, sizeof(*Entry));
            return 0;
        }
        Names->Count += !(Entry->Flags & ENTRY_USED);
        Entry->Offset = (uint32_t)Names->TextLength;
        memcpy(Names->Text + Names->TextLength, Text, Added);
        Names->TextLength += Added;
    }
    Entry->Parent = Parent;
    Entry->Sequence = (uint16_t)(Reference >> 48);
    Entry->ParentSequence = (uint16_t)(ParentReference >> 48);
    Entry->Flags = (uint16_t)(ENTRY_USED | (Flags & (SEARCH_NAME_FOLDER | SEARCH_NAME_HIDDEN)));
    return 1;
}

void
SearchNamesRemove(SEARCH_NAMES *Names, uint64_t Reference)
{
    NAME_ENTRY *Entry = FindEntry(Names, ReferenceRecord(Reference));

    if (!Entry || Entry->Sequence != (uint16_t)(Reference >> 48))
        return;
    DropName(Names, Entry);
    memset(Entry, 0, sizeof(*Entry));
    Names->Count--;
}

/* The text to match in: the name without case and accents */
static size_t
FoldedName(const char *Name, const char *End, char *Buffer, const char **Folded)
{
    const char *Marker = memchr(Name, NAME_FOLDED, End - Name);
    size_t i;

    if (Marker)
    {
        *Folded = Marker + 1;
        return End - *Folded;
    }
    for (i = 0; i < (size_t)(End - Name); i++)
        Buffer[i] = Name[i] >= 'A' && Name[i] <= 'Z' ? Name[i] + 0x20 : Name[i];
    *Folded = Buffer;
    return End - Name;
}

static int
IsBuriedFolder(const SEARCH_NAMES *Names, const NAME_ENTRY *Entry)
{
    const char *Name = Names->Text + Entry->Offset + NAME_HEADER, *Folded;
    char Buffer[NAME_BYTES];
    size_t Length = FoldedName(Name, Names->Text + NameEnd(Names, Entry->Offset), Buffer, &Folded), i;

    for (i = 0; i < sizeof(BuriedFolders) / sizeof(BuriedFolders[0]); i++)
    {
        if (strlen(BuriedFolders[i]) == Length && !memcmp(BuriedFolders[i], Folded, Length))
            return 1;
    }
    return 0;
}

static int
IsBuried(SEARCH_NAMES *Names, uint32_t Record)
{
    uint32_t Root = ReferenceRecord(Names->Root), Current = Record;
    int Buried = 0, Depth;
    NAME_ENTRY *Entry;

    for (Depth = 0; Current != Root; Depth++)
    {
        Entry = FindEntry(Names, Current);
        if (!Entry || Depth == DEPTH_LIMIT)
            return 0;
        if (Entry->Flags & ENTRY_BURIED_KNOWN)
        {
            Buried = (Entry->Flags & ENTRY_BURIED) != 0;
            break;
        }
        if ((Entry->Flags & SEARCH_NAME_HIDDEN) || IsBuriedFolder(Names, Entry))
        {
            Buried = 1;
            Entry->Flags |= ENTRY_BURIED_KNOWN | ENTRY_BURIED;
            break;
        }
        Current = Entry->Parent;
    }
    for (Entry = NULL; Record != Current && (Entry = FindEntry(Names, Record)); Record = Entry->Parent)
        Entry->Flags |= ENTRY_BURIED_KNOWN | (Buried ? ENTRY_BURIED : 0);
    return Buried;
}

static int
IsBetter(const SEARCH_HIT *Left, const SEARCH_HIT *Right)
{
    if (Left->Score != Right->Score)
        return Left->Score > Right->Score;
    if (Left->Length != Right->Length)
        return Left->Length < Right->Length;
    return Left->Record < Right->Record;
}

static void
ConsiderName(NAME_SEARCH *Search, size_t Offset, size_t End)
{
    SEARCH_NAMES *Names = Search->Names;
    const char *Name = Names->Text + Offset, *Folded;
    char Buffer[NAME_BYTES];
    size_t Length, Position;
    NAME_ENTRY *Entry;
    SEARCH_HIT Hit;
    int Score;

    if (Name[1] == NAME_DEAD)
        return;
    Length = FoldedName(Name + NAME_HEADER, Names->Text + End, Buffer, &Folded);
    Score = SearchScoreFolded(Search->Query, Folded, Length);
    if (!Score)
        return;
    Hit.Record = NameRecord(Name);
    Hit.Length = (uint16_t)Length;
    Entry = &Names->Entries[Hit.Record];
    if (Entry->Flags & SEARCH_NAME_FOLDER)
        Score += FOLDER_BONUS;
    Hit.Score = (int16_t)Score;
    if (Search->Count == Search->Limit && !IsBetter(&Hit, &Search->Hits[Search->Count - 1]))
        return;
    if (Entry->Flags & SEARCH_NAME_HIDDEN)
        Hit.Score -= HIDDEN_PENALTY;
    if (IsBuried(Names, Entry->Parent))
        Hit.Score -= BURIED_PENALTY;
    if (Search->After && !IsBetter(Search->After, &Hit))
        return;
    if (Search->Count < Search->Limit)
        Search->Count++;
    else if (!IsBetter(&Hit, &Search->Hits[Search->Count - 1]))
        return;
    for (Position = Search->Count - 1; Position && IsBetter(&Hit, &Search->Hits[Position - 1]); Position--)
        Search->Hits[Position] = Search->Hits[Position - 1];
    Search->Hits[Position] = Hit;
}

static unsigned char
CaseBit(char Character)
{
    return Character >= 'a' && Character <= 'z' ? 0x20 : 0;
}

/* Where the word can start at or after Offset, tested by its first and last byte only */
static size_t
NextCandidate(const SEARCH_NAMES *Names, size_t Offset, const char *Word, size_t Length)
{
    const unsigned char *Text = (const unsigned char *)Names->Text;
    unsigned char First = Word[0], Last = Word[Length - 1], FirstCase = CaseBit(Word[0]), LastCase = CaseBit(Word[Length - 1]);

#ifdef NAMES_SSE2
    const __m128i Firsts = _mm_set1_epi8(First), Lasts = _mm_set1_epi8(Last);
    const __m128i FirstCases = _mm_set1_epi8(FirstCase), LastCases = _mm_set1_epi8(LastCase);

    for (; Offset + Length + 15 <= Names->TextLength; Offset += 16)
    {
        __m128i Start = _mm_or_si128(_mm_loadu_si128((const __m128i *)(Text + Offset)), FirstCases);
        __m128i End = _mm_or_si128(_mm_loadu_si128((const __m128i *)(Text + Offset + Length - 1)), LastCases);
        int Mask = _mm_movemask_epi8(_mm_and_si128(_mm_cmpeq_epi8(Start, Firsts), _mm_cmpeq_epi8(End, Lasts)));

        if (Mask)
        {
            while (!(Mask & 1))
            {
                Mask >>= 1;
                Offset++;
            }
            return Offset;
        }
    }
#endif
    for (; Offset + Length <= Names->TextLength; Offset++)
    {
        if ((Text[Offset] | FirstCase) == First && (Text[Offset + Length - 1] | LastCase) == Last)
            return Offset;
    }
    return Names->TextLength;
}

static int
MatchesCaseless(const char *Text, const char *Word, size_t Length)
{
    size_t i;

    for (i = 0; i < Length; i++)
    {
        if ((char)(Text[i] | CaseBit(Word[i])) != Word[i])
            return 0;
    }
    return 1;
}

size_t
SearchNamesFind(SEARCH_NAMES *Names, const SEARCH_QUERY *Query, const SEARCH_HIT *After, SEARCH_HIT *Hits, size_t Count)
{
    NAME_SEARCH Search = { Names, Query, After, Hits, Count, 0 };
    size_t Offset = 0, Longest = 0, Length, i;
    const char *Word;

    if (!Query->Count || !Count || !Names->TextLength)
        return 0;
    if (Names->BuriedStale)
    {
        for (i = 0; i < Names->EntryCount; i++)
            Names->Entries[i].Flags &= ~(ENTRY_BURIED | ENTRY_BURIED_KNOWN);
        Names->BuriedStale = 0;
    }
    for (i = 1; i < Query->Count; i++)
    {
        if (Query->Words[i].Length > Query->Words[Longest].Length)
            Longest = i;
    }
    Word = Query->Words[Longest].Text;
    Length = Query->Words[Longest].Length;
    if (Query->Length == 1)
    {
        /* A single letter is in nearly every name. Only names that start with it are wanted */
        while (Offset < Names->TextLength)
        {
            size_t End = NameEnd(Names, Offset);
            const char *Folded = memchr(Names->Text + Offset, NAME_FOLDED, End - Offset);

            if (!Folded)
                Folded = Names->Text + Offset + NAME_HEADER - 1;
            if ((char)(Folded[1] | CaseBit(Word[0])) == Word[0])
                ConsiderName(&Search, Offset, End);
            Offset = End;
        }
        return Search.Count;
    }
    while ((Offset = NextCandidate(Names, Offset, Word, Length)) < Names->TextLength)
    {
        size_t Start = Offset;

        if (!MatchesCaseless(Names->Text + Offset, Word, Length))
        {
            Offset++;
            continue;
        }
        while (Names->Text[Start] != '\n')
            Start--;
        Offset = NameEnd(Names, Start);
        ConsiderName(&Search, Start, Offset);
    }
    return Search.Count;
}

static size_t
UnpackName(const SEARCH_NAMES *Names, const NAME_ENTRY *Entry, wchar_t *Name)
{
    const unsigned char *Text = (const unsigned char *)Names->Text + Entry->Offset + NAME_HEADER;
    const unsigned char *End = (const unsigned char *)Names->Text + NameEnd(Names, Entry->Offset);
    size_t Length = 0;

    while (Text < End && *Text != NAME_FOLDED)
    {
        if (*Text < 0x80)
        {
            Name[Length++] = *Text++;
        }
        else if (*Text < 0xE0)
        {
            Name[Length++] = (wchar_t)(((Text[0] & 0x1F) << 6) | (Text[1] & 0x3F));
            Text += 2;
        }
        else
        {
            Name[Length++] = (wchar_t)(((Text[0] & 0x0F) << 12) | ((Text[1] & 0x3F) << 6) | (Text[2] & 0x3F));
            Text += 3;
        }
    }
    return Length;
}

size_t
SearchNamesPath(const SEARCH_NAMES *Names, uint32_t Record, wchar_t *Path, size_t PathCount,
                uint64_t *Folders, size_t FolderCount, unsigned *Flags)
{
    uint32_t Root = ReferenceRecord(Names->Root), Chain[DEPTH_LIMIT];
    const NAME_ENTRY *Entry = FindEntry(Names, Record);
    size_t Depth = 0, Used = 0, i;
    wchar_t Name[NAME_CHARS];

    if (!Entry || Record == Root)
        return 0;
    *Flags = Entry->Flags & (SEARCH_NAME_FOLDER | SEARCH_NAME_HIDDEN);
    for (;;)
    {
        const NAME_ENTRY *Parent;

        if (Depth == DEPTH_LIMIT || Depth == FolderCount)
            return 0;
        Chain[Depth++] = Record;
        if (Entry->Parent == Root)
        {
            if (Entry->ParentSequence != (uint16_t)(Names->Root >> 48))
                return 0;
            break;
        }
        Parent = FindEntry(Names, Entry->Parent);
        if (!Parent || !(Parent->Flags & SEARCH_NAME_FOLDER) || Parent->Sequence != Entry->ParentSequence)
            return 0;
        Record = Entry->Parent;
        Entry = Parent;
    }
    Folders[0] = Names->Root;
    for (i = 1; i < Depth; i++)
        Folders[i] = SEARCH_REFERENCE(Chain[Depth - i], Names->Entries[Chain[Depth - i]].Sequence);
    for (i = Depth; i > 0; i--)
    {
        size_t Length = UnpackName(Names, &Names->Entries[Chain[i - 1]], Name);

        if (Used + Length + 2 > PathCount)
            return 0;
        Path[Used++] = L'\\';
        memcpy(Path + Used, Name, Length * sizeof(*Name));
        Used += Length;
    }
    Path[Used] = 0;
    return Depth;
}
