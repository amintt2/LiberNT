/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     What the block map parser reports and which block maps it refuses
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define COBJMACROS
#define CONST_VTABLE
#define WIN32_LEAN_AND_MEAN
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define wcsicmp _wcsicmp
#define wcsnicmp _wcsnicmp
#include "dll/win32/xmllite/reader.c"
#include "base/services/appxsvc/blockmap.c"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "xmlstream.h"

#define CHECK(e) do { Checks++; if (!(e)) { Failures++; printf("%s:%d: %s (%#x)\n", Case, __LINE__, #e, (unsigned)Result); } } while (0)

typedef struct _SEEN
{
    unsigned Begun, Ended, Blocks;
    BOOL Open;
    WCHAR Name[64];
    ULONGLONG Size;
    BYTE Hash[APPX_HASH_SIZE];
    HRESULT Failure;
} SEEN;

static const char *Case = "";
static unsigned Checks, Failures;
static HRESULT Result;
static SEEN Seen;

static HRESULT OnBegin(PVOID Context, PCWSTR Name, ULONGLONG Size)
{
    SEEN *Calls = Context;

    CHECK(!Calls->Open);
    Calls->Open = TRUE;
    Calls->Begun++;
    Calls->Size = Size;
    StringCchCopyW(Calls->Name, ARRAYSIZE(Calls->Name), Name);
    return S_OK;
}

static HRESULT OnBlock(PVOID Context, const BYTE *Hash)
{
    SEEN *Calls = Context;

    CHECK(Calls->Open);
    Calls->Blocks++;
    memcpy(Calls->Hash, Hash, sizeof(Calls->Hash));
    return Calls->Failure;
}

static HRESULT OnEnd(PVOID Context)
{
    SEEN *Calls = Context;

    CHECK(Calls->Open);
    Calls->Open = FALSE;
    Calls->Ended++;
    return S_OK;
}

static BOOL ParseBytes(const char *Text, size_t Length, HRESULT Failure)
{
    const APPX_BLOCK_MAP_SINK Sink = { &Seen, OnBegin, OnBlock, OnEnd };
    TEXT_STREAM Stream = { { &StreamVtbl }, Text, Length, 0 };

    ReadsAtEnd = 0;
    memset(&Seen, 0, sizeof(Seen));
    Seen.Failure = Failure;
    if (setjmp(Endless))
        return FALSE;
    Result = AppxParseBlockMap(&Stream.Stream, &Sink);
    return TRUE;
}

static void Parse(const char *Name, const char *Text)
{
    Case = Name;
    CHECK(ParseBytes(Text, strlen(Text), S_OK));
}

static void Refused(const char *Name, const char *Text, HRESULT Expected)
{
    Parse(Name, Text);
    CHECK(Result == Expected);
}

#define METHOD " HashMethod=\"http://www.w3.org/2001/04/xmlenc#sha256\""
#define SPACES "<BlockMap xmlns=\"http://schemas.microsoft.com/appx/2010/blockmap\" xmlns:n=\"urn:new\""
#define START SPACES METHOD ">"
#define END "</BlockMap>"
/* The hash of no bytes at all */
#define HASH "47DEQpj8HBSa+/TImW+5JCeuQeRkm5NMpJWZG3hSuFU="
#define BLOCK "<Block Hash=\"" HASH "\" Size=\"12\"/>"
#define FILE_OF(attributes, content) START "<File " attributes ">" content "</File>" END
#define ONE "Name=\"a\" Size=\"1\""

static void TestHashes(void)
{
    static const char *const Bad[] =
    {
        "", "47DEQpj8HBSa+/TImW+5JCeuQeRkm5NMpJWZG3hSuFU", "47DEQpj8HBSa+/TImW+5JCeuQeRkm5NMpJWZG3hSuFUA",
        /* The same bytes, but bits are left over */
        "47DEQpj8HBSa+/TImW+5JCeuQeRkm5NMpJWZG3hSuFV=", "47DEQpj8HBSa-_TImW+5JCeuQeRkm5NMpJWZG3hSuFU=",
        "47DEQpj8HBSa+/TImW+5JCeuQeRkm5NMpJWZG3hSuF==", "47DEQpj8HBSa+/TImW+5JCeuQeRkm5NMpJWZG3hSuFU==",
    };
    static const BYTE Empty[APPX_HASH_SIZE] =
    {
        0xe3, 0xb0, 0xc4, 0x42, 0x98, 0xfc, 0x1c, 0x14, 0x9a, 0xfb, 0xf4, 0xc8, 0x99, 0x6f, 0xb9, 0x24,
        0x27, 0xae, 0x41, 0xe4, 0x64, 0x9b, 0x93, 0x4c, 0xa4, 0x95, 0x99, 0x1b, 0x78, 0x52, 0xb8, 0x55
    };
    char Text[512];
    unsigned i;

    Parse("hash", FILE_OF(ONE, BLOCK));
    CHECK(Result == S_OK);
    CHECK(!memcmp(Seen.Hash, Empty, sizeof(Empty)));
    for (i = 0; i < ARRAYSIZE(Bad); i++)
    {
        sprintf(Text, START "<File " ONE "><Block Hash=\"%s\"/></File>" END, Bad[i]);
        Refused(Bad[i], Text, APPX_E_INVALID_BLOCKMAP);
        CHECK(!Seen.Blocks);
    }
}

static void TestSizes(void)
{
    static const struct { const char *Text; BOOL Valid; ULONGLONG Size; } Sizes[] =
    {
        { "0", TRUE, 0 }, { "65536", TRUE, 65536 }, { "9223372036854775807", TRUE, MAXLONGLONG },
        { "9223372036854775808", FALSE }, { "99999999999999999999", FALSE }, { "", FALSE }, { "-1", FALSE }, { "1 ", FALSE },
        { "0x1", FALSE },
    };
    char Text[512];
    unsigned i;

    for (i = 0; i < ARRAYSIZE(Sizes); i++)
    {
        sprintf(Text, START "<File Name=\"a\" Size=\"%s\"/>" END, Sizes[i].Text);
        Parse(Sizes[i].Text, Text);
        CHECK(SUCCEEDED(Result) == Sizes[i].Valid);
        CHECK(Seen.Begun == (Sizes[i].Valid ? 1 : 0));
        CHECK(!Sizes[i].Valid || Seen.Size == Sizes[i].Size);
    }
}

int main(void)
{
    static const char Full[] = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"no\"?>\r\n"
        SPACES METHOD " IgnorableNamespaces=\"n\"><!-- c --><File Name=\"Assets\\a &amp; b.png\" Size=\"65537\" LfhSize=\"40\">"
        BLOCK BLOCK "<n:FileHash Hash=\"x\"/><n:More><n:Block/><File/></n:More></File><File Name=\"empty\" Size=\"0\" LfhSize=\"30\"/>"
        "<File Name=\"last\" Size=\"2\" LfhSize=\"30\">" BLOCK "</File>" END;
    size_t Cut;

    Parse("full", Full);
    CHECK(Result == S_OK);
    CHECK(Seen.Begun == 3 && Seen.Ended == 3 && Seen.Blocks == 3 && !Seen.Open);
    CHECK(!wcscmp(Seen.Name, L"last") && Seen.Size == 2);
    Parse("name", FILE_OF("Name=\"Assets\\a &amp; b.png\" Size=\"65537\"", ""));
    CHECK(Result == S_OK && !wcscmp(Seen.Name, L"Assets\\a & b.png") && Seen.Size == 65537);

    /* A map that ends early would leave out files */
    Case = "cut";
    for (Cut = 0; Cut < sizeof(Full) - 1; Cut++)
    {
        CHECK(ParseBytes(Full, Cut, S_OK));
        CHECK(FAILED(Result));
    }

    Case = "failure";
    CHECK(ParseBytes(Full, sizeof(Full) - 1, APPX_E_CORRUPT_CONTENT));
    CHECK(Result == APPX_E_CORRUPT_CONTENT);
    CHECK(Seen.Begun == 1 && Seen.Blocks == 1 && !Seen.Ended);

    Parse("no files", START END);
    CHECK(Result == S_OK && !Seen.Begun);
    Refused("no method", SPACES ">" END, APPX_E_INVALID_BLOCKMAP);
    Refused("other method", SPACES " HashMethod=\"http://www.w3.org/2001/04/xmlenc#sha512\">" END, HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED));
    Refused("other root", "<Package/>", APPX_E_INVALID_BLOCKMAP);
    Refused("no namespace", "<BlockMap" METHOD "/>", APPX_E_INVALID_BLOCKMAP);
    Refused("other namespace", "<BlockMap xmlns=\"urn:new\"" METHOD "/>", APPX_E_INVALID_BLOCKMAP);
    Refused("block without a file", START BLOCK END, APPX_E_INVALID_BLOCKMAP);
    Refused("file in a file", FILE_OF(ONE, "<File " ONE "/>"), APPX_E_INVALID_BLOCKMAP);
    Refused("element in a block", FILE_OF(ONE, "<Block Hash=\"" HASH "\"><Block/></Block>"), APPX_E_INVALID_BLOCKMAP);
    Refused("no name", FILE_OF("Size=\"1\"", ""), APPX_E_INVALID_BLOCKMAP);
    Refused("empty name", FILE_OF("Name=\"\" Size=\"1\"", ""), APPX_E_INVALID_BLOCKMAP);
    Refused("no size", FILE_OF("Name=\"a\"", ""), APPX_E_INVALID_BLOCKMAP);
    Refused("no hash", FILE_OF(ONE, "<Block/>"), APPX_E_INVALID_BLOCKMAP);
    Refused("document type", "<!DOCTYPE BlockMap>" START END, WC_E_DTDPROHIBITED);
    TestHashes();
    TestSizes();
    printf("%u checks, %u failures\n", Checks, Failures);
    return Failures != 0;
}
