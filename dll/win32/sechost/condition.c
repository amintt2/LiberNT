/*
 * PROJECT:     LiberNT security host
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Conditions of access control entries in text and in binary form
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdarg.h>
#include <wchar.h>
#include <windef.h>
#include <winbase.h>
#include <sddl.h>
#include "condition.h"

#define MAX_NESTING 256
#define MAX_DEPTH   1024

/* The token codes of [MS-DTYP] 2.4.4.17 */
#define TOKEN_PADDING         0x00
#define TOKEN_INT8            0x01
#define TOKEN_INT64           0x04
#define TOKEN_STRING          0x10
#define TOKEN_OCTETS          0x18
#define TOKEN_COMPOSITE       0x50
#define TOKEN_SID             0x51
#define TOKEN_EXISTS          0x87
#define TOKEN_NOT_EXISTS      0x8d
#define TOKEN_AND             0xa0
#define TOKEN_OR              0xa1
#define TOKEN_NOT             0xa2
#define TOKEN_LOCAL           0xf8
#define TOKEN_USER            0xf9
#define TOKEN_RESOURCE        0xfa
#define TOKEN_DEVICE          0xfb

#define SIGN_PLUS             1
#define SIGN_MINUS            2
#define SIGN_NONE             3

#define BASE_OCTAL            1
#define BASE_DECIMAL          2
#define BASE_HEX              3

typedef struct _TOKEN_NAME
{
    PCWSTR Text;
    BYTE Token;
} TOKEN_NAME;

/* A longer name stands before a shorter one it starts with */
static const TOKEN_NAME Comparisons[] =
{
    {L"==", 0x80}, {L"!=", 0x81}, {L"<=", 0x83}, {L"<", 0x82}, {L">=", 0x85}, {L">", 0x84},
};

static const TOKEN_NAME SetComparisons[] =
{
    {L"Contains", 0x86}, {L"Any_of", 0x88}, {L"Not_Contains", 0x8e}, {L"Not_Any_of", 0x8f},
};

static const TOKEN_NAME Memberships[] =
{
    {L"Member_of", 0x89}, {L"Device_Member_of", 0x8a}, {L"Member_of_Any", 0x8b}, {L"Device_Member_of_Any", 0x8c},
    {L"Not_Member_of", 0x90}, {L"Not_Device_Member_of", 0x91}, {L"Not_Member_of_Any", 0x92},
    {L"Not_Device_Member_of_Any", 0x93},
};

static const TOKEN_NAME Existences[] =
{
    {L"Exists", TOKEN_EXISTS}, {L"Not_Exists", TOKEN_NOT_EXISTS},
};

static const TOKEN_NAME Scopes[] =
{
    {L"@User.", TOKEN_USER}, {L"@Resource.", TOKEN_RESOURCE}, {L"@Device.", TOKEN_DEVICE},
};

static const BYTE Signature[] = {'a', 'r', 't', 'x'};

typedef struct _CONDITION_PARSER
{
    struct sddl_domain_context *Context;
    PCWSTR Text;
    PBYTE Buffer;
    DWORD Size;
    DWORD Nesting;
} CONDITION_PARSER, *PCONDITION_PARSER;

static BOOL
ParseEither(PCONDITION_PARSER Parser);

static VOID
Emit(PCONDITION_PARSER Parser, const VOID *Data, DWORD Size)
{
    if (Parser->Buffer != NULL)
        CopyMemory(Parser->Buffer + Parser->Size, Data, Size);
    Parser->Size += Size;
}

static VOID
EmitByte(PCONDITION_PARSER Parser, BYTE Value)
{
    Emit(Parser, &Value, sizeof(Value));
}

static DWORD
BeginData(PCONDITION_PARSER Parser, BYTE Token)
{
    const DWORD Unknown = 0;

    EmitByte(Parser, Token);
    Emit(Parser, &Unknown, sizeof(Unknown));
    return Parser->Size;
}

static VOID
EndData(PCONDITION_PARSER Parser, DWORD Start)
{
    const DWORD Length = Parser->Size - Start;

    if (Parser->Buffer != NULL)
        CopyMemory(Parser->Buffer + Start - sizeof(Length), &Length, sizeof(Length));
}

static VOID
SkipSpaces(PCONDITION_PARSER Parser)
{
    while (*Parser->Text == L' ' || *Parser->Text == L'\t' || *Parser->Text == L'\r' || *Parser->Text == L'\n')
        Parser->Text++;
}

static BOOL
SkipCharacter(PCONDITION_PARSER Parser, WCHAR Character)
{
    SkipSpaces(Parser);
    if (*Parser->Text != Character)
        return FALSE;
    Parser->Text++;
    return TRUE;
}

static BOOL
IsPlainNameCharacter(WCHAR Character)
{
    return Character != UNICODE_NULL && (iswalnum(Character) || wcschr(L":./_", Character) != NULL);
}

static INT
HexDigit(WCHAR Character)
{
    if (Character >= L'0' && Character <= L'9')
        return Character - L'0';
    if (Character >= L'a' && Character <= L'f')
        return Character - L'a' + 10;
    if (Character >= L'A' && Character <= L'F')
        return Character - L'A' + 10;
    return -1;
}

/* Finds a whole word, so that an attribute may start like an operator */
static BYTE
FindWord(PCONDITION_PARSER Parser, const TOKEN_NAME *Words, DWORD Count)
{
    SIZE_T Length = 0;
    DWORD Index;

    while (IsPlainNameCharacter(Parser->Text[Length]))
        Length++;
    for (Index = 0; Index < Count; Index++)
    {
        if (wcslen(Words[Index].Text) == Length && _wcsnicmp(Words[Index].Text, Parser->Text, Length) == 0)
        {
            Parser->Text += Length;
            return Words[Index].Token;
        }
    }
    return 0;
}

static BYTE
FindPrefix(PCONDITION_PARSER Parser, const TOKEN_NAME *Prefixes, DWORD Count)
{
    SIZE_T Length;
    DWORD Index;

    for (Index = 0; Index < Count; Index++)
    {
        Length = wcslen(Prefixes[Index].Text);
        if (_wcsnicmp(Prefixes[Index].Text, Parser->Text, Length) == 0)
        {
            Parser->Text += Length;
            return Prefixes[Index].Token;
        }
    }
    return 0;
}

static BOOL
ParseEncodedCharacter(PCWSTR Text, PWCHAR Character)
{
    ULONG Index;
    INT Digit;

    *Character = 0;
    for (Index = 1; Index <= 4; Index++)
    {
        Digit = HexDigit(Text[Index]);
        if (Digit < 0)
            return FALSE;
        *Character = (WCHAR)(*Character << 4 | Digit);
    }
    return *Character != UNICODE_NULL;
}

static BOOL
ParseName(PCONDITION_PARSER Parser)
{
    BYTE Scope = FindPrefix(Parser, Scopes, ARRAYSIZE(Scopes));
    WCHAR Character;
    DWORD Start;

    Start = BeginData(Parser, Scope != 0 ? Scope : TOKEN_LOCAL);
    for (;;)
    {
        Character = *Parser->Text;
        if (Character == L'%')
        {
            if (!ParseEncodedCharacter(Parser->Text, &Character))
                return FALSE;
            Parser->Text += 4;
        }
        else if (!IsPlainNameCharacter(Character) &&
                 (Scope == 0 || Character == UNICODE_NULL || wcschr(L"#$'*+-;?@[\\]^`{}~", Character) == NULL))
        {
            break;
        }
        Emit(Parser, &Character, sizeof(Character));
        Parser->Text++;
    }
    EndData(Parser, Start);
    return Parser->Size != Start;
}

static BOOL
ParseInteger(PCONDITION_PARSER Parser)
{
    BYTE Sign = SIGN_NONE, Base = BASE_DECIMAL;
    ULONG Radix = 10;
    ULONGLONG Value = 0;
    INT Digit;
    PCWSTR Start;

    if (*Parser->Text == L'+' || *Parser->Text == L'-')
        Sign = *Parser->Text++ == L'+' ? SIGN_PLUS : SIGN_MINUS;
    if (Parser->Text[0] == L'0' && (Parser->Text[1] == L'x' || Parser->Text[1] == L'X'))
    {
        Base = BASE_HEX;
        Radix = 16;
        Parser->Text += 2;
    }
    else if (Parser->Text[0] == L'0' && HexDigit(Parser->Text[1]) >= 0)
    {
        Base = BASE_OCTAL;
        Radix = 8;
        Parser->Text++;
    }
    for (Start = Parser->Text;; Parser->Text++)
    {
        Digit = HexDigit(*Parser->Text);
        if (Digit < 0)
            break;
        if ((ULONG)Digit >= Radix || Value > (MAXULONGLONG - Digit) / Radix)
            return FALSE;
        Value = Value * Radix + Digit;
    }
    if (Parser->Text == Start || (Sign == SIGN_MINUS && Value > (ULONGLONG)MAXLONGLONG + 1))
        return FALSE;
    if (Sign == SIGN_MINUS)
        Value = 0 - Value;
    EmitByte(Parser, TOKEN_INT64);
    Emit(Parser, &Value, sizeof(Value));
    EmitByte(Parser, Sign);
    EmitByte(Parser, Base);
    return TRUE;
}

static BOOL
ParseText(PCONDITION_PARSER Parser)
{
    PCWSTR End = wcschr(++Parser->Text, L'"');
    DWORD Start;

    if (End == NULL)
        return FALSE;
    Start = BeginData(Parser, TOKEN_STRING);
    Emit(Parser, Parser->Text, (DWORD)((End - Parser->Text) * sizeof(WCHAR)));
    EndData(Parser, Start);
    Parser->Text = End + 1;
    return TRUE;
}

/* Every number sign is a zero, but the first one only counts to make the number of digits even */
static BOOL
ParseOctets(PCONDITION_PARSER Parser)
{
    PCWSTR Digits = Parser->Text + 1;
    SIZE_T Count = 0, Index;
    DWORD Start;
    INT High, Low;

    while (Digits[Count] == L'#' || HexDigit(Digits[Count]) >= 0)
        Count++;
    if (Count == 0)
        return FALSE;
    Parser->Text = Digits + Count;
    if (Count % 2 != 0)
    {
        Digits--;
        Count++;
    }
    Start = BeginData(Parser, TOKEN_OCTETS);
    for (Index = 0; Index < Count; Index += 2)
    {
        High = Digits[Index] == L'#' ? 0 : HexDigit(Digits[Index]);
        Low = Digits[Index + 1] == L'#' ? 0 : HexDigit(Digits[Index + 1]);
        EmitByte(Parser, (BYTE)(High << 4 | Low));
    }
    EndData(Parser, Start);
    return TRUE;
}

static BOOL
ParseSidLiteral(PCONDITION_PARSER Parser)
{
    union
    {
        SID Sid;
        BYTE Space[SECURITY_MAX_SID_SIZE];
    } Buffer;
    PCWSTR End;
    DWORD Size, Start;

    if (_wcsnicmp(Parser->Text, L"SID", 3) != 0)
        return FALSE;
    Parser->Text += 3;
    if (!SkipCharacter(Parser, L'('))
        return FALSE;
    SkipSpaces(Parser);
    if (!parse_sid(Parser->Context, Parser->Text, &End, NULL, &Size) || Size > sizeof(Buffer) ||
        !parse_sid(Parser->Context, Parser->Text, &End, &Buffer.Sid, &Size))
    {
        return FALSE;
    }
    Parser->Text = End;
    Start = BeginData(Parser, TOKEN_SID);
    Emit(Parser, &Buffer, Size);
    EndData(Parser, Start);
    return SkipCharacter(Parser, L')');
}

static BOOL
ParseLiteral(PCONDITION_PARSER Parser)
{
    if (*Parser->Text == L'"')
        return ParseText(Parser);
    if (*Parser->Text == L'#')
        return ParseOctets(Parser);
    return ParseInteger(Parser);
}

static BOOL
ParseValue(PCONDITION_PARSER Parser, BOOL (*ParseElement)(PCONDITION_PARSER))
{
    DWORD Start;

    SkipSpaces(Parser);
    if (*Parser->Text != L'{')
        return ParseElement(Parser);
    Start = BeginData(Parser, TOKEN_COMPOSITE);
    do
    {
        Parser->Text++;
        SkipSpaces(Parser);
        if (!ParseElement(Parser))
            return FALSE;
        SkipSpaces(Parser);
    } while (*Parser->Text == L',');
    EndData(Parser, Start);
    return SkipCharacter(Parser, L'}');
}

static BOOL
ParseComparison(PCONDITION_PARSER Parser)
{
    BYTE Token;

    if (!ParseName(Parser))
        return FALSE;
    SkipSpaces(Parser);
    Token = FindPrefix(Parser, Comparisons, ARRAYSIZE(Comparisons));
    if (Token == 0)
        Token = FindWord(Parser, SetComparisons, ARRAYSIZE(SetComparisons));
    /* An attribute alone asks for a value that is not zero */
    if (Token == 0)
        return TRUE;
    SkipSpaces(Parser);
    if (!(*Parser->Text == L'@' ? ParseName(Parser) : ParseValue(Parser, ParseLiteral)))
        return FALSE;
    EmitByte(Parser, Token);
    return TRUE;
}

static BOOL
ParseTerm(PCONDITION_PARSER Parser)
{
    const PCWSTR Start = Parser->Text;
    BYTE Token;

    Token = FindWord(Parser, Memberships, ARRAYSIZE(Memberships));
    if (Token != 0)
    {
        SkipSpaces(Parser);
        if (*Parser->Text == L'{' || _wcsnicmp(Parser->Text, L"SID", 3) == 0)
        {
            if (!ParseValue(Parser, ParseSidLiteral))
                return FALSE;
            EmitByte(Parser, Token);
            return TRUE;
        }
        Parser->Text = Start;
        return ParseComparison(Parser);
    }

    Token = FindWord(Parser, Existences, ARRAYSIZE(Existences));
    if (Token != 0)
    {
        SkipSpaces(Parser);
        if (*Parser->Text == L'@' || *Parser->Text == L'%' || IsPlainNameCharacter(*Parser->Text))
        {
            if (!ParseName(Parser))
                return FALSE;
            EmitByte(Parser, Token);
            return TRUE;
        }
        Parser->Text = Start;
    }
    return ParseComparison(Parser);
}

static BOOL
ParseFactor(PCONDITION_PARSER Parser)
{
    BOOL Result;

    SkipSpaces(Parser);
    if (*Parser->Text != L'!' && *Parser->Text != L'(')
        return ParseTerm(Parser);
    if (Parser->Nesting == MAX_NESTING)
        return FALSE;
    Parser->Nesting++;
    if (*Parser->Text++ == L'!')
    {
        Result = ParseFactor(Parser);
        EmitByte(Parser, TOKEN_NOT);
    }
    else
    {
        Result = ParseEither(Parser) && SkipCharacter(Parser, L')');
    }
    Parser->Nesting--;
    return Result;
}

static BOOL
SkipOperator(PCONDITION_PARSER Parser, PCWSTR Operator)
{
    SkipSpaces(Parser);
    if (wcsncmp(Parser->Text, Operator, 2) != 0)
        return FALSE;
    Parser->Text += 2;
    return TRUE;
}

static BOOL
ParseBoth(PCONDITION_PARSER Parser)
{
    if (!ParseFactor(Parser))
        return FALSE;
    while (SkipOperator(Parser, L"&&"))
    {
        if (!ParseFactor(Parser))
            return FALSE;
        EmitByte(Parser, TOKEN_AND);
    }
    return TRUE;
}

static BOOL
ParseEither(PCONDITION_PARSER Parser)
{
    if (!ParseBoth(Parser))
        return FALSE;
    while (SkipOperator(Parser, L"||"))
    {
        if (!ParseBoth(Parser))
            return FALSE;
        EmitByte(Parser, TOKEN_OR);
    }
    return TRUE;
}

BOOL
ParseCondition(
    _Inout_ struct sddl_domain_context *Context,
    _Inout_ PCWSTR *String,
    _Out_opt_ PBYTE Buffer,
    _Out_ PDWORD Size)
{
    CONDITION_PARSER Parser = {Context, *String, Buffer, 0, 0};

    *Size = 0;
    Emit(&Parser, Signature, sizeof(Signature));
    if (!SkipCharacter(&Parser, L'(') || !ParseEither(&Parser) || !SkipCharacter(&Parser, L')'))
        return FALSE;
    while (Parser.Size % sizeof(DWORD) != 0)
        EmitByte(&Parser, TOKEN_PADDING);
    *String = Parser.Text;
    *Size = Parser.Size;
    return TRUE;
}

typedef struct _CONDITION_NODE
{
    BYTE Token;
    WORD Depth;
    DWORD Length;
    const BYTE *Data;
    struct _CONDITION_NODE *Left;
    struct _CONDITION_NODE *Right;
} CONDITION_NODE, *PCONDITION_NODE;

typedef struct _CONDITION_PRINTER
{
    PWSTR *Text;
    PULONG Length;
} CONDITION_PRINTER, *PCONDITION_PRINTER;

static VOID
Print(PCONDITION_PRINTER Printer, PCWSTR Text)
{
    print_string(Text, -1, Printer->Text, Printer->Length);
}

static BOOL
IsInteger(BYTE Token)
{
    return Token >= TOKEN_INT8 && Token <= TOKEN_INT64;
}

static BOOL
IsAttribute(BYTE Token)
{
    return Token >= TOKEN_LOCAL && Token <= TOKEN_DEVICE;
}

static BOOL
IsLiteral(BYTE Token)
{
    return IsInteger(Token) || Token == TOKEN_STRING || Token == TOKEN_OCTETS || Token == TOKEN_COMPOSITE ||
           Token == TOKEN_SID;
}

static PCWSTR
FindText(BYTE Token, const TOKEN_NAME *Names, DWORD Count)
{
    DWORD Index;

    for (Index = 0; Index < Count; Index++)
    {
        if (Names[Index].Token == Token)
            return Names[Index].Text;
    }
    return NULL;
}

static BOOL
ReadToken(const BYTE **Data, DWORD *Size, PCONDITION_NODE Node)
{
    DWORD Used = sizeof(BYTE);

    ZeroMemory(Node, sizeof(*Node));
    Node->Token = **Data;
    Node->Depth = 1;
    if (IsInteger(Node->Token))
    {
        Node->Length = sizeof(ULONGLONG) + 2 * sizeof(BYTE);
    }
    else if (IsLiteral(Node->Token) || IsAttribute(Node->Token))
    {
        if (*Size - Used < sizeof(DWORD))
            return FALSE;
        CopyMemory(&Node->Length, *Data + Used, sizeof(DWORD));
        Used += sizeof(DWORD);
    }
    if (*Size - Used < Node->Length)
        return FALSE;
    Node->Data = *Data + Used;
    Used += Node->Length;
    *Data += Used;
    *Size -= Used;
    return TRUE;
}

static BOOL
PrintInteger(PCONDITION_PRINTER Printer, const CONDITION_NODE *Node)
{
    static const PCWSTR Formats[] = {L"0%I64o", L"%I64u", L"0x%I64x"};
    const BYTE Sign = Node->Data[sizeof(ULONGLONG)], Base = Node->Data[sizeof(ULONGLONG) + 1];
    ULONGLONG Value;
    WCHAR Text[32];

    if (Sign < SIGN_PLUS || Sign > SIGN_NONE || Base < BASE_OCTAL || Base > BASE_HEX)
        return FALSE;
    CopyMemory(&Value, Node->Data, sizeof(Value));
    if (Sign == SIGN_MINUS)
        Value = 0 - Value;
    if (Sign != SIGN_NONE)
        Print(Printer, Sign == SIGN_MINUS ? L"-" : L"+");
    _snwprintf(Text, ARRAYSIZE(Text), Formats[Base - BASE_OCTAL], Value);
    Print(Printer, Text);
    return TRUE;
}

static BOOL
PrintText(PCONDITION_PRINTER Printer, const CONDITION_NODE *Node)
{
    WCHAR Character[2] = {0};
    DWORD Offset;

    if (Node->Length % sizeof(WCHAR) != 0)
        return FALSE;
    Print(Printer, L"\"");
    for (Offset = 0; Offset < Node->Length; Offset += sizeof(WCHAR))
    {
        CopyMemory(Character, Node->Data + Offset, sizeof(WCHAR));
        /* There is no way to write a quote inside of a string */
        if (Character[0] == UNICODE_NULL || Character[0] == L'"')
            return FALSE;
        Print(Printer, Character);
    }
    Print(Printer, L"\"");
    return TRUE;
}

static BOOL
PrintSidLiteral(PCONDITION_PRINTER Printer, const CONDITION_NODE *Node)
{
    union
    {
        SID Sid;
        BYTE Space[SECURITY_MAX_SID_SIZE];
    } Buffer;

    if (Node->Length < FIELD_OFFSET(SID, SubAuthority) || Node->Length > sizeof(Buffer))
        return FALSE;
    CopyMemory(&Buffer, Node->Data, Node->Length);
    if (Buffer.Sid.SubAuthorityCount > SID_MAX_SUB_AUTHORITIES ||
        FIELD_OFFSET(SID, SubAuthority) + Buffer.Sid.SubAuthorityCount * sizeof(DWORD) != Node->Length)
    {
        return FALSE;
    }
    Print(Printer, L"SID(");
    if (!print_sid(&Buffer.Sid, Printer->Text, Printer->Length))
        return FALSE;
    Print(Printer, L")");
    return TRUE;
}

static BOOL
PrintLiteral(PCONDITION_PRINTER Printer, const CONDITION_NODE *Node)
{
    const BYTE *Data = Node->Data;
    DWORD Size = Node->Length, Index;
    CONDITION_NODE Element;
    WCHAR Text[4];

    if (IsInteger(Node->Token))
        return PrintInteger(Printer, Node);
    if (Node->Token == TOKEN_STRING)
        return PrintText(Printer, Node);
    if (Node->Token == TOKEN_SID)
        return PrintSidLiteral(Printer, Node);
    if (Node->Token == TOKEN_OCTETS)
    {
        Print(Printer, L"#");
        for (Index = 0; Index < Size; Index++)
        {
            _snwprintf(Text, ARRAYSIZE(Text), L"%02x", Data[Index]);
            Print(Printer, Text);
        }
        return Size != 0;
    }

    Print(Printer, L"{");
    while (Size != 0)
    {
        if (Data != Node->Data)
            Print(Printer, L", ");
        if (!ReadToken(&Data, &Size, &Element) || !IsLiteral(Element.Token) || Element.Token == TOKEN_COMPOSITE ||
            !PrintLiteral(Printer, &Element))
        {
            return FALSE;
        }
    }
    Print(Printer, L"}");
    return Node->Length != 0;
}

static BOOL
PrintName(PCONDITION_PRINTER Printer, const CONDITION_NODE *Node)
{
    WCHAR Character, Text[8];
    DWORD Offset;

    if (Node->Length == 0 || Node->Length % sizeof(WCHAR) != 0)
        return FALSE;
    if (Node->Token != TOKEN_LOCAL)
        Print(Printer, FindText(Node->Token, Scopes, ARRAYSIZE(Scopes)));
    for (Offset = 0; Offset < Node->Length; Offset += sizeof(WCHAR))
    {
        CopyMemory(&Character, Node->Data + Offset, sizeof(WCHAR));
        _snwprintf(Text, ARRAYSIZE(Text), IsPlainNameCharacter(Character) ? L"%c" : L"%%%04x", Character);
        Print(Printer, Text);
    }
    return TRUE;
}

static BOOL
PrintNode(PCONDITION_PRINTER Printer, const CONDITION_NODE *Node);

static BOOL
PrintGroup(PCONDITION_PRINTER Printer, const CONDITION_NODE *Node, BOOL Group)
{
    if (Group)
        Print(Printer, L"(");
    if (!PrintNode(Printer, Node))
        return FALSE;
    if (Group)
        Print(Printer, L")");
    return TRUE;
}

static BOOL
PrintNode(PCONDITION_PRINTER Printer, const CONDITION_NODE *Node)
{
    const CONDITION_NODE *Left = Node->Left, *Right = Node->Right;
    PCWSTR Text;

    if (IsAttribute(Node->Token))
        return PrintName(Printer, Node);
    if (IsLiteral(Node->Token))
        return PrintLiteral(Printer, Node);

    if (Node->Token == TOKEN_NOT)
    {
        Print(Printer, L"!");
        return PrintGroup(Printer, Left, TRUE);
    }
    if (Node->Token == TOKEN_AND || Node->Token == TOKEN_OR)
    {
        if (!PrintGroup(Printer, Left, Left->Token == (TOKEN_AND ^ TOKEN_OR ^ Node->Token)))
            return FALSE;
        Print(Printer, Node->Token == TOKEN_AND ? L" && " : L" || ");
        return PrintGroup(Printer, Right, Right->Token == TOKEN_AND || Right->Token == TOKEN_OR);
    }

    Text = FindText(Node->Token, Existences, ARRAYSIZE(Existences));
    if (Text == NULL)
        Text = FindText(Node->Token, Memberships, ARRAYSIZE(Memberships));
    if (Text != NULL)
    {
        Print(Printer, Text);
        Print(Printer, L" ");
        return PrintNode(Printer, Left);
    }

    if (!PrintNode(Printer, Left))
        return FALSE;
    Text = FindText(Node->Token, Comparisons, ARRAYSIZE(Comparisons));
    if (Text != NULL)
    {
        Print(Printer, Text);
        return PrintNode(Printer, Right);
    }
    Print(Printer, L" ");
    Print(Printer, FindText(Node->Token, SetComparisons, ARRAYSIZE(SetComparisons)));
    Print(Printer, L" ");
    return PrintNode(Printer, Right);
}

static DWORD
GetOperandCount(BYTE Token)
{
    if (Token == TOKEN_AND || Token == TOKEN_OR || FindText(Token, Comparisons, ARRAYSIZE(Comparisons)) != NULL ||
        FindText(Token, SetComparisons, ARRAYSIZE(SetComparisons)) != NULL)
    {
        return 2;
    }
    if (Token == TOKEN_NOT || FindText(Token, Existences, ARRAYSIZE(Existences)) != NULL ||
        FindText(Token, Memberships, ARRAYSIZE(Memberships)) != NULL)
    {
        return 1;
    }
    return 0;
}

static BOOL
HasValidOperands(const CONDITION_NODE *Node)
{
    const BYTE Left = Node->Left->Token;

    if (Node->Token == TOKEN_AND || Node->Token == TOKEN_OR)
        return !IsLiteral(Left) && !IsLiteral(Node->Right->Token);
    if (Node->Token == TOKEN_NOT)
        return !IsLiteral(Left);
    if (FindText(Node->Token, Memberships, ARRAYSIZE(Memberships)) != NULL)
        return Left == TOKEN_SID || Left == TOKEN_COMPOSITE;
    return IsAttribute(Left) &&
           (Node->Right == NULL || IsAttribute(Node->Right->Token) || IsLiteral(Node->Right->Token));
}

static PCONDITION_NODE
BuildTree(const BYTE *Data, DWORD Size, PCONDITION_NODE Nodes, PCONDITION_NODE *Stack)
{
    PCONDITION_NODE Node = Nodes;
    DWORD Count = 0, Operands;

    while (Size != 0 && *Data != TOKEN_PADDING)
    {
        if (!ReadToken(&Data, &Size, Node))
            return NULL;
        Operands = GetOperandCount(Node->Token);
        if (Operands == 0 && !IsLiteral(Node->Token) && !IsAttribute(Node->Token))
            return NULL;
        if (Count < Operands)
            return NULL;
        Count -= Operands;
        if (Operands != 0)
        {
            Node->Left = Stack[Count];
            Node->Right = Operands == 2 ? Stack[Count + 1] : NULL;
            Node->Depth = Node->Left->Depth + 1;
            if (Node->Right != NULL && Node->Right->Depth >= Node->Depth)
                Node->Depth = Node->Right->Depth + 1;
            if (Node->Depth > MAX_DEPTH || !HasValidOperands(Node))
                return NULL;
        }
        Stack[Count++] = Node++;
    }
    return Count == 1 && !IsLiteral(Stack[0]->Token) ? Stack[0] : NULL;
}

BOOL
PrintCondition(
    _In_reads_bytes_(Size) const BYTE *Data,
    _In_ DWORD Size,
    _Inout_opt_ PWSTR *Text,
    _Inout_opt_ PULONG Length)
{
    CONDITION_PRINTER Printer = {Text, Length};
    PCONDITION_NODE Nodes, Root, *Stack;
    BOOL Result = FALSE;

    if (Size <= sizeof(Signature) || memcmp(Data, Signature, sizeof(Signature)) != 0)
    {
        SetLastError(ERROR_INVALID_ACL);
        return FALSE;
    }
    Data += sizeof(Signature);
    Size -= sizeof(Signature);

    Nodes = HeapAlloc(GetProcessHeap(), 0, Size * (sizeof(*Nodes) + sizeof(*Stack)));
    if (Nodes == NULL)
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    Stack = (PCONDITION_NODE *)(Nodes + Size);
    Root = BuildTree(Data, Size, Nodes, Stack);
    if (Root != NULL)
        Result = PrintGroup(&Printer, Root, TRUE);
    HeapFree(GetProcessHeap(), 0, Nodes);
    if (!Result)
        SetLastError(ERROR_INVALID_ACL);
    return Result;
}

PCWSTR
FindSectionEnd(
    _In_ PCWSTR Text)
{
    BOOL Quoted = FALSE;
    ULONG Depth = 0;

    for (; *Text != UNICODE_NULL; Text++)
    {
        if (*Text == L'"')
            Quoted = !Quoted && Depth != 0;
        else if (Quoted)
            continue;
        else if (*Text == L'(')
            Depth++;
        else if (*Text == L')' && Depth != 0)
            Depth--;
        else if (*Text == L':' && Depth == 0)
            break;
    }
    return Text;
}
