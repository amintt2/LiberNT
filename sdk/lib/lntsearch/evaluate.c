/*
 * PROJECT:     LiberNT search library
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Sums and conversions of units typed into the search bar
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <string.h>
#include <calcnum.h>
#include <libernt/search.h>

#define RESULT_DIGITS 15
#define CONVERTED_DIGITS 10
#define NESTING_LIMIT 32
#define EXPONENT_MAX 9999

typedef struct _SUM
{
    const char *Next;
    char Decimal;
    int Nesting;
    int Operations;
    int Percent;
} SUM;

typedef struct _UNIT
{
    const char *Names;
    const char *Symbol;
    char Kind;
    const char *Factor;
    const char *Offset;
} UNIT;

/* Factor and Offset give the base unit of the kind: value * Factor + Offset. Exact by definition of the units */
static const UNIT Units[] =
{
    { " mm millimetre millimetres millimeter millimeters ", "mm", 'l', "0.001", NULL },
    { " cm centimetre centimetres centimeter centimeters ", "cm", 'l', "0.01", NULL },
    { " m metre metres meter meters ", "m", 'l', "1", NULL },
    { " km kilometre kilometres kilometer kilometers ", "km", 'l', "1000", NULL },
    { " in inch inches pouce pouces \" ", "in", 'l', "0.0254", NULL },
    { " ft foot feet pied pieds ", "ft", 'l', "0.3048", NULL },
    { " yd yard yards ", "yd", 'l', "0.9144", NULL },
    { " mi mile miles ", "mi", 'l', "1609.344", NULL },
    { " nmi ", "nmi", 'l', "1852", NULL },
    { " mg milligramme milligrammes milligram milligrams ", "mg", 'm', "0.001", NULL },
    { " g gramme grammes gram grams ", "g", 'm', "1", NULL },
    { " kg kilo kilos kilogramme kilogrammes kilogram kilograms ", "kg", 'm', "1000", NULL },
    { " t tonne tonnes ", "t", 'm', "1000000", NULL },
    { " oz once onces ounce ounces ", "oz", 'm', "28.349523125", NULL },
    { " lb lbs livre livres pound pounds ", "lb", 'm', "453.59237", NULL },
    { " ml millilitre millilitres milliliter milliliters ", "ml", 'v', "0.001", NULL },
    { " cl centilitre centilitres centiliter centiliters ", "cl", 'v', "0.01", NULL },
    { " l litre litres liter liters ", "l", 'v', "1", NULL },
    { " gal gallon gallons ", "gal (US)", 'v', "3.785411784", NULL },
    { " c celsius ", "\xC2\xB0""C", 't', "1", NULL },
    { " f fahrenheit ", "\xC2\xB0""F", 't', NULL, NULL },
    { " k kelvin ", "K", 't', "1", "-273.15" },
    { " ms milliseconde millisecondes millisecond milliseconds ", "ms", 's', "0.001", NULL },
    { " s sec seconde secondes second seconds ", "s", 's', "1", NULL },
    { " min mins minute minutes ", "min", 's', "60", NULL },
    { " h heure heures hour hours ", "h", 's', "3600", NULL },
    { " d j day days jour jours ", "d", 's', "86400", NULL },
    { " week weeks semaine semaines ", "wk", 's', "604800", NULL },
    { " km/h kmh kph ", "km/h", 'p', "1000", NULL },
    { " mph ", "mph", 'p', "1609.344", NULL },
    { " m/s ", "m/s", 'p', "3600", NULL },
    { " kn noeud noeuds knot knots ", "kn", 'p', "1852", NULL },
    { " bit bits ", "bit", 'b', "0.125", NULL },
    { " b o octet octets byte bytes ", "B", 'b', "1", NULL },
    { " kb ko ", "kB", 'b', "1000", NULL },
    { " mb mo ", "MB", 'b', "1000000", NULL },
    { " gb go ", "GB", 'b', "1000000000", NULL },
    { " tb to ", "TB", 'b', "1000000000000", NULL },
    { " kib kio ", "KiB", 'b', "1024", NULL },
    { " mib mio ", "MiB", 'b', "1048576", NULL },
    { " gib gio ", "GiB", 'b', "1073741824", NULL },
    { " tib tio ", "TiB", 'b', "1099511627776", NULL },
};

static int ReadSum(SUM *Sum, CALC_NUMBER *Value);

static void
SkipSpaces(SUM *Sum)
{
    while (*Sum->Next == ' ')
        Sum->Next++;
}

static int
IsDigit(char Character)
{
    return Character >= '0' && Character <= '9';
}

static int
IsLetter(char Character)
{
    return (Character >= 'a' && Character <= 'z') || (unsigned char)Character >= 0x80;
}

static int
TakeText(SUM *Sum, const char *Text)
{
    size_t Length = strlen(Text);

    if (strncmp(Sum->Next, Text, Length) || (IsLetter(Text[0]) && (unsigned char)Text[0] < 0x80 && IsLetter(Sum->Next[Length])))
        return 0;
    Sum->Next += Length;
    return 1;
}

static int
IsGroup(const char *Text)
{
    return IsDigit(Text[0]) && IsDigit(Text[1]) && IsDigit(Text[2]) && !IsDigit(Text[3]);
}

static int
ReadNumber(SUM *Sum, CALC_NUMBER *Value)
{
    const char *Next = Sum->Next, *Scan, *Mark = NULL;
    char Text[64], Decimal = 0;
    size_t Length = 0, Digits = 0;
    int Marks = 0, Mixed = 0;

    if (Next[0] == '0' && IsDigit(Next[1]))
        return 0;
    for (Scan = Next; IsDigit(*Scan) || *Scan == '.' || *Scan == ',' || *Scan == '\'' || (*Scan == ' ' && !Mark && IsGroup(Scan + 1)); Scan++)
    {
        if (IsDigit(*Scan) || *Scan == ' ')
            continue;
        Mixed |= Mark && *Mark != *Scan;
        Mark = Scan;
        Marks++;
    }
    /* The last mark is the decimal one, unless it only groups thousands */
    if (Mark && *Mark != '\'' && (Mixed || (Marks == 1 && (*Mark == Sum->Decimal || *Mark == '.' || !IsGroup(Mark + 1)))))
        Decimal = *Mark;
    for (;; Next++)
    {
        if (IsDigit(*Next))
        {
            Digits++;
        }
        else if (*Next == Decimal && Decimal)
        {
            if (Next != Mark)
                return 0;
        }
        else if (*Next == '.' || *Next == ',' || *Next == '\'' || (*Next == ' ' && IsGroup(Next + 1) && (!Mark || Next < Mark)))
        {
            if (!Digits || !IsGroup(Next + 1))
                return 0;
            continue;
        }
        else
        {
            break;
        }
        if (Length == sizeof(Text) - 1)
            return 0;
        Text[Length++] = IsDigit(*Next) ? *Next : '.';
    }
    Text[Length] = 0;
    Sum->Next = Next;
    return Digits && NumFromString(Text, Value) == CALC_OK;
}

static int
ReadValue(SUM *Sum, CALC_NUMBER *Value)
{
    int Root;

    SkipSpaces(Sum);
    if (IsDigit(*Sum->Next) || *Sum->Next == '.' || *Sum->Next == ',')
        return ReadNumber(Sum, Value);
    if (TakeText(Sum, "pi") || TakeText(Sum, "\xCF\x80"))
    {
        NumPi(Value);
        Sum->Operations++;
        return 1;
    }
    Root = TakeText(Sum, "sqrt") || TakeText(Sum, "racine") || TakeText(Sum, "\xE2\x88\x9A");
    SkipSpaces(Sum);
    if (*Sum->Next == '(')
    {
        int Read;

        if (Sum->Nesting == NESTING_LIMIT)
            return 0;
        Sum->Next++;
        Sum->Nesting++;
        Read = ReadSum(Sum, Value);
        Sum->Nesting--;
        Sum->Percent = 0;
        SkipSpaces(Sum);
        if (!Read || (*Sum->Next != ')' && *Sum->Next))
            return 0;
        if (*Sum->Next)
            Sum->Next++;
    }
    else if (!Root || !ReadNumber(Sum, Value))
    {
        return 0;
    }
    if (Root)
    {
        CALC_NUMBER Square = *Value;

        Sum->Operations++;
        return NumSquareRoot(&Square, Value) == CALC_OK;
    }
    return 1;
}

static int
ReadSigned(SUM *Sum, CALC_NUMBER *Value)
{
    CALC_NUMBER Base, Exponent, Limit;
    int Negative = 0;

    Sum->Percent = 0;
    for (SkipSpaces(Sum); *Sum->Next == '-' || *Sum->Next == '+'; SkipSpaces(Sum))
        Negative ^= *Sum->Next++ == '-';
    if (!ReadValue(Sum, Value))
        return 0;
    SkipSpaces(Sum);
    if (*Sum->Next == '^' || !strncmp(Sum->Next, "**", 2))
    {
        if (Sum->Nesting == NESTING_LIMIT)
            return 0;
        Sum->Next += *Sum->Next == '^' ? 1 : 2;
        Sum->Operations++;
        Sum->Nesting++;
        Base = *Value;
        if (!ReadSigned(Sum, &Exponent))
            return 0;
        Sum->Nesting--;
        NumFromInt64(&Limit, EXPONENT_MAX);
        if (NumCompare(&Exponent, &Limit) > 0 || NumPower(&Base, &Exponent, Value) != CALC_OK)
            return 0;
        SkipSpaces(Sum);
    }
    if (*Sum->Next == '%')
    {
        CALC_NUMBER Hundred, Whole = *Value;

        Sum->Next++;
        NumFromInt64(&Hundred, 100);
        if (NumDivide(&Whole, &Hundred, Value) != CALC_OK)
            return 0;
        Sum->Percent = 1;
    }
    if (Negative)
        NumNegate(Value);
    return 1;
}

static int
ReadProduct(SUM *Sum, CALC_NUMBER *Value)
{
    CALC_NUMBER Left, Right;
    CALC_STATUS Status;

    if (!ReadSigned(Sum, Value))
        return 0;
    for (;;)
    {
        int Divide = 0;

        SkipSpaces(Sum);
        if (TakeText(Sum, "/") || TakeText(Sum, "\xC3\xB7") || TakeText(Sum, ":"))
            Divide = 1;
        else if (!(Sum->Percent && (TakeText(Sum, "of") || TakeText(Sum, "de"))) && !TakeText(Sum, "*") &&
                 !TakeText(Sum, "\xC3\x97") && !TakeText(Sum, "x"))
            return 1;
        Sum->Operations++;
        Left = *Value;
        if (!ReadSigned(Sum, &Right))
            return 0;
        Status = Divide ? NumDivide(&Left, &Right, Value) : NumMultiply(&Left, &Right, Value);
        if (Status != CALC_OK)
            return 0;
        Sum->Percent = 0;
    }
}

static int
ReadSum(SUM *Sum, CALC_NUMBER *Value)
{
    CALC_NUMBER Left, Right, Part;

    if (!ReadProduct(Sum, Value))
        return 0;
    for (;;)
    {
        int Subtract;

        SkipSpaces(Sum);
        if (*Sum->Next != '+' && *Sum->Next != '-')
            return 1;
        Subtract = *Sum->Next++ == '-';
        Sum->Operations++;
        Left = *Value;
        if (!ReadProduct(Sum, &Right))
            return 0;
        /* 200 + 10 % is 220, as on every pocket calculator */
        if (Sum->Percent)
        {
            Part = Right;
            if (NumMultiply(&Left, &Part, &Right) != CALC_OK)
                return 0;
        }
        if ((Subtract ? NumSubtract(&Left, &Right, Value) : NumAdd(&Left, &Right, Value)) != CALC_OK)
            return 0;
        Sum->Percent = 0;
    }
}

/* 2026-12-31 and 31/12/2026 are dates, not sums */
static int
IsDate(const char *Text)
{
    char Mark = 0;
    int Parts = 0, Year = 0;

    for (;;)
    {
        int Digits = 0;

        while (IsDigit(*Text))
        {
            Text++;
            Digits++;
        }
        if (!Digits || Digits > 4)
            return 0;
        Year |= Digits == 4;
        Parts++;
        if (!*Text)
            return Parts == 3 && Year;
        if ((*Text != '-' && *Text != '/') || (Mark && *Text != Mark))
            return 0;
        Mark = *Text++;
    }
}

static int
PutResult(const CALC_NUMBER *Value, int Digits, const char *Symbol, wchar_t Decimal, wchar_t *Result, size_t Count)
{
    char Text[96];
    const unsigned char *Next;
    size_t Used = 0;

    NumToString(Value, Digits, 0, Text, sizeof(Text));
    for (Next = (const unsigned char *)Text; *Next; Next++)
    {
        if (Used + 1 >= Count)
            return 0;
        Result[Used++] = *Next == '.' ? Decimal : *Next;
    }
    if (Symbol && Used + 1 < Count)
        Result[Used++] = 0xA0;
    for (Next = (const unsigned char *)Symbol; Next && *Next; Next++)
    {
        if (Used + 1 >= Count)
            return 0;
        Result[Used++] = *Next < 0x80 ? *Next : (wchar_t)(((*Next & 0x1F) << 6) | (Next[1] & 0x3F));
        Next += *Next >= 0x80;
    }
    Result[Used] = 0;
    return 1;
}

static const char *
ReadWord(SUM *Sum, char *Word, size_t Size)
{
    size_t Length = 1;

    SkipSpaces(Sum);
    if (!strncmp(Sum->Next, "\xC2\xB0", 2))
        Sum->Next += 2;
    Word[0] = ' ';
    while (*Sum->Next && *Sum->Next != ' ' && Length < Size - 2)
        Word[Length++] = *Sum->Next++;
    Word[Length++] = ' ';
    Word[Length] = 0;
    return Length > 2 ? Word : NULL;
}

static const UNIT *
ReadUnit(SUM *Sum)
{
    char Word[32];
    size_t i;

    if (!ReadWord(Sum, Word, sizeof(Word)))
        return NULL;
    for (i = 0; i < sizeof(Units) / sizeof(Units[0]); i++)
    {
        if (strstr(Units[i].Names, Word))
            return &Units[i];
    }
    return NULL;
}

static int
ConvertFahrenheit(CALC_NUMBER *Value, int ToFahrenheit)
{
    CALC_NUMBER Offset, Five, Nine, Part;

    NumFromInt64(&Offset, 32);
    NumFromInt64(&Five, 5);
    NumFromInt64(&Nine, 9);
    if (ToFahrenheit)
    {
        return NumMultiply(Value, &Nine, &Part) == CALC_OK && NumDivide(&Part, &Five, Value) == CALC_OK &&
               (Part = *Value, NumAdd(&Part, &Offset, Value) == CALC_OK);
    }
    return NumSubtract(Value, &Offset, &Part) == CALC_OK && NumMultiply(&Part, &Five, Value) == CALC_OK &&
           (Part = *Value, NumDivide(&Part, &Nine, Value) == CALC_OK);
}

static int
ConvertUnit(CALC_NUMBER *Value, const UNIT *Unit, int ToUnit)
{
    CALC_NUMBER Factor, Offset, Part;

    if (!Unit->Factor)
        return ConvertFahrenheit(Value, ToUnit);
    if (NumFromString(Unit->Factor, &Factor) != CALC_OK || NumFromString(Unit->Offset ? Unit->Offset : "0", &Offset) != CALC_OK)
        return 0;
    if (ToUnit)
        return NumSubtract(Value, &Offset, &Part) == CALC_OK && NumDivide(&Part, &Factor, Value) == CALC_OK;
    return NumMultiply(Value, &Factor, &Part) == CALC_OK && NumAdd(&Part, &Offset, Value) == CALC_OK;
}

static int
EvaluateUnits(SUM *Sum, CALC_NUMBER *Value, const UNIT **Unit)
{
    static const char Links[] = " in to as en vers a = -> ";
    const UNIT *From = ReadUnit(Sum);
    char Word[32];

    if (!From || !ReadWord(Sum, Word, sizeof(Word)) || !strstr(Links, Word))
        return 0;
    *Unit = ReadUnit(Sum);
    SkipSpaces(Sum);
    if (!*Unit || *Unit == From || *Sum->Next || (*Unit)->Kind != From->Kind)
        return 0;
    return ConvertUnit(Value, From, 0) && ConvertUnit(Value, *Unit, 1);
}

int
SearchEvaluate(const wchar_t *Text, wchar_t Decimal, wchar_t *Result, size_t Count)
{
    char Folded[SEARCH_QUERY_BYTES];
    const UNIT *Unit = NULL;
    CALC_NUMBER Value;
    size_t Length = 0;
    SUM Sum = { 0 };

    while (Text[Length] && Length < SEARCH_QUERY_CHARS)
        Length++;
    if (Text[Length])
        return 0;
    Length = SearchFold(Text, Length, Folded, sizeof(Folded));
    while (Length && Folded[Length - 1] == ' ')
        Folded[--Length] = 0;
    if (Length && Folded[Length - 1] == '=')
        Folded[--Length] = 0;
    Sum.Next = Folded;
    Sum.Decimal = (char)Decimal;
    SkipSpaces(&Sum);
    if (IsDate(Sum.Next) || !ReadSum(&Sum, &Value))
        return 0;
    SkipSpaces(&Sum);
    if (*Sum.Next)
    {
        if (!EvaluateUnits(&Sum, &Value, &Unit))
            return 0;
    }
    else if (!Sum.Operations)
    {
        return 0;
    }
    return PutResult(&Value, Unit ? CONVERTED_DIGITS : RESULT_DIGITS, Unit ? Unit->Symbol : NULL, Decimal, Result, Count);
}
