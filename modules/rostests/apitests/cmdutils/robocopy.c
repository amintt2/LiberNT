/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the robocopy command
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "run.h"

#include <ctype.h>
#include <aclapi.h>
#include <sddl.h>

#define QUIET L" /NP /NJH /NJS /NFL /NDL"
#define LIST L" /NP /NJH /NJS"

/*
 * A tree is a list of names: "name=year:text:attributes" is a file and "name\=year::attributes" a folder.
 * The year is the one of the last write time. A '~' after it gives the file another change time.
 */
typedef struct _COPY_TEST
{
    PCSTR Source;
    PCSTR Dest;
    PCWSTR Arguments;
    DWORD Result;
    PCSTR SourceAfter;
    PCSTR DestAfter;
    PCSTR Output;
} COPY_TEST, *PCOPY_TEST;

static WCHAR Root[MAX_PATH];
static CHAR RootText[MAX_PATH];
static CHAR Tree[8192];

#define SMALL "a.txt=2020:aaaaa; b.log=2021:bb; empty\\=2018; sub\\=2018; sub\\c.txt=2019:ccc; sub\\deep\\=2018; sub\\deep\\d e.txt=2017:d"
#define MIXED "changed=2020:12345; modified=2020~:same; newer=2020:old; older=2020:new; same=2020:same; xdir\\=2020; xdir\\in=2020:y; xtra=2020:x"
#define MIXED_SOURCE "changed=2020:123; lonely=2020:l; modified=2020:same; newer=2022:old; older=2018:new; same=2020:same"
#define ATTRIBUTES "arch=2020:a:a; hid=2020:h:h; norm=2020:n; ro=2020:r:r; subh\\=2018::h; sys=2020:s:s"

static const COPY_TEST CopyTests[] =
{
    { SMALL, NULL, L"s d /L /QUIT", 0, NULL,
      "gone",
      "\r\n"
      "-------------------------------------------------------------------------------\r\n"
      "   ROBOCOPY     ::     Robust File Copy for Windows                              \r\n"
      "-------------------------------------------------------------------------------\r\n"
      "\r\n"
      "  Started : T\r\n"
      "   Source - R:\\s\\\r\n"
      "     Dest - R:\\d\\\r\n"
      "\r\n"
      "    Files : *.*\r\n"
      "\t    \r\n"
      "  Options : *.* /L /DCOPY:DA /COPY:DAT /R:1000000 /W:30 \r\n"
      "\r\n"
      "------------------------------------------------------------------------------\r\n"
      "\r\n"
      " Quitting : /QUIT Specified on Command Line.\r\n" },
    { SMALL, NULL, L"s d /S", 1, NULL,
      "a.txt=2020:aaaaa; b.log=2021:bb; sub\\=2018; sub\\c.txt=2019:ccc; sub\\deep\\=2018; sub\\deep\\d e.txt=2017:d",
      "\r\n"
      "-------------------------------------------------------------------------------\r\n"
      "   ROBOCOPY     ::     Robust File Copy for Windows                              \r\n"
      "-------------------------------------------------------------------------------\r\n"
      "\r\n"
      "  Started : T\r\n"
      "   Source : R:\\s\\\r\n"
      "     Dest : R:\\d\\\r\n"
      "\r\n"
      "    Files : *.*\r\n"
      "\t    \r\n"
      "  Options : *.* /S /DCOPY:DA /COPY:DAT /R:1000000 /W:30 \r\n"
      "\r\n"
      "------------------------------------------------------------------------------\r\n"
      "\r\n"
      "\t  New Dir          2\tR:\\s\\\r\n"
      "\t    New File  \t\t       5\ta.txt\r100%  \r\n"
      "\t    New File  \t\t       2\tb.log\r100%  \r\n"
      "\t  New Dir          0\tR:\\s\\empty\\\r\n"
      "\t  New Dir          1\tR:\\s\\sub\\\r\n"
      "\t    New File  \t\t       3\tc.txt\r100%  \r\n"
      "\t  New Dir          1\tR:\\s\\sub\\deep\\\r\n"
      "\t    New File  \t\t       1\td e.txt\r100%  \r\n"
      "\r\n"
      "------------------------------------------------------------------------------\r\n"
      "\r\n"
      "               Total    Copied   Skipped  Mismatch    FAILED    Extras\r\n"
      "    Dirs :         4         4         0         0         0         0\r\n"
      "   Files :         4         4         0         0         0         0\r\n"
      "   Bytes :        11        11         0         0         0         0\r\n" },
    { SMALL, NULL, L"s d" LIST, 1, NULL,
      "a.txt=2020:aaaaa; b.log=2021:bb",
      "\r\n"
      "\t  New Dir          2\tR:\\s\\\r\n"
      "\t    New File  \t\t       5\ta.txt\r\n"
      "\t    New File  \t\t       2\tb.log\r\n" },
    { SMALL, NULL, L"s d /S" LIST, 1, NULL,
      "a.txt=2020:aaaaa; b.log=2021:bb; sub\\=2018; sub\\c.txt=2019:ccc; sub\\deep\\=2018; sub\\deep\\d e.txt=2017:d",
      "\r\n"
      "\t  New Dir          2\tR:\\s\\\r\n"
      "\t    New File  \t\t       5\ta.txt\r\n"
      "\t    New File  \t\t       2\tb.log\r\n"
      "\t  New Dir          0\tR:\\s\\empty\\\r\n"
      "\t  New Dir          1\tR:\\s\\sub\\\r\n"
      "\t    New File  \t\t       3\tc.txt\r\n"
      "\t  New Dir          1\tR:\\s\\sub\\deep\\\r\n"
      "\t    New File  \t\t       1\td e.txt\r\n" },
    { SMALL, NULL, L"s d /E" LIST, 1, NULL,
      "a.txt=2020:aaaaa; b.log=2021:bb; empty\\=2018; sub\\=2018; sub\\c.txt=2019:ccc; sub\\deep\\=2018; sub\\deep\\d e.txt=2017:d",
      "\r\n"
      "\t  New Dir          2\tR:\\s\\\r\n"
      "\t    New File  \t\t       5\ta.txt\r\n"
      "\t    New File  \t\t       2\tb.log\r\n"
      "\t  New Dir          0\tR:\\s\\empty\\\r\n"
      "\t  New Dir          1\tR:\\s\\sub\\\r\n"
      "\t    New File  \t\t       3\tc.txt\r\n"
      "\t  New Dir          1\tR:\\s\\sub\\deep\\\r\n"
      "\t    New File  \t\t       1\td e.txt\r\n" },
    { SMALL, NULL, L"s d *.txt /E" LIST, 1, NULL,
      "a.txt=2020:aaaaa; empty\\=2018; sub\\=2018; sub\\c.txt=2019:ccc; sub\\deep\\=2018; sub\\deep\\d e.txt=2017:d",
      "\r\n"
      "\t  New Dir          1\tR:\\s\\\r\n"
      "\t    New File  \t\t       5\ta.txt\r\n"
      "\t  New Dir          0\tR:\\s\\empty\\\r\n"
      "\t  New Dir          1\tR:\\s\\sub\\\r\n"
      "\t    New File  \t\t       3\tc.txt\r\n"
      "\t  New Dir          1\tR:\\s\\sub\\deep\\\r\n"
      "\t    New File  \t\t       1\td e.txt\r\n" },
    { SMALL, NULL, L"s d a.txt b.* /V" LIST, 1, NULL,
      "a.txt=2020:aaaaa; b.log=2021:bb",
      "\r\n"
      "\t  New Dir          2\tR:\\s\\\r\n"
      "\t    New File  \t\t       5\ta.txt\r\n"
      "\t    New File  \t\t       2\tb.log\r\n" },
    { SMALL, NULL, L"s d /E /LEV:2" LIST, 1, NULL,
      "a.txt=2020:aaaaa; b.log=2021:bb; empty\\=2018; sub\\=2018; sub\\c.txt=2019:ccc",
      "\r\n"
      "\t  New Dir          2\tR:\\s\\\r\n"
      "\t    New File  \t\t       5\ta.txt\r\n"
      "\t    New File  \t\t       2\tb.log\r\n"
      "\t  New Dir          0\tR:\\s\\empty\\\r\n"
      "\t  New Dir          1\tR:\\s\\sub\\\r\n"
      "\t    New File  \t\t       3\tc.txt\r\n" },
    { SMALL, NULL, L"s d /E /XF *.txt /V" LIST, 1, NULL,
      "b.log=2021:bb; empty\\=2018; sub\\=2018; sub\\deep\\=2018",
      "\r\n"
      "\t  New Dir          2\tR:\\s\\\r\n"
      "\t         named\t\t       5\ta.txt\r\n"
      "\t    New File  \t\t       2\tb.log\r\n"
      "\t  New Dir          0\tR:\\s\\empty\\\r\n"
      "\t  New Dir          1\tR:\\s\\sub\\\r\n"
      "\t         named\t\t       3\tc.txt\r\n"
      "\t  New Dir          1\tR:\\s\\sub\\deep\\\r\n"
      "\t         named\t\t       1\td e.txt\r\n" },
    { SMALL, NULL, L"s d /E /XD deep /V" LIST, 1, NULL,
      "a.txt=2020:aaaaa; b.log=2021:bb; empty\\=2018; sub\\=2018; sub\\c.txt=2019:ccc",
      "\r\n"
      "\t  New Dir          2\tR:\\s\\\r\n"
      "\t    New File  \t\t       5\ta.txt\r\n"
      "\t    New File  \t\t       2\tb.log\r\n"
      "\t  New Dir          0\tR:\\s\\empty\\\r\n"
      "\t  New Dir          1\tR:\\s\\sub\\\r\n"
      "\t    New File  \t\t       3\tc.txt\r\n"
      "\t       named      -1\tR:\\s\\sub\\deep\\\r\n" },
    { SMALL, NULL, L"s d /E /MAX:2" LIST, 1, NULL,
      "b.log=2021:bb; empty\\=2018; sub\\=2018; sub\\deep\\=2018; sub\\deep\\d e.txt=2017:d",
      "\r\n"
      "\t  New Dir          2\tR:\\s\\\r\n"
      "\t    New File  \t\t       2\tb.log\r\n"
      "\t  New Dir          0\tR:\\s\\empty\\\r\n"
      "\t  New Dir          1\tR:\\s\\sub\\\r\n"
      "\t  New Dir          1\tR:\\s\\sub\\deep\\\r\n"
      "\t    New File  \t\t       1\td e.txt\r\n" },
    { SMALL, NULL, L"s d /E /MIN:2 /V" LIST, 1, NULL,
      "a.txt=2020:aaaaa; b.log=2021:bb; empty\\=2018; sub\\=2018; sub\\c.txt=2019:ccc; sub\\deep\\=2018",
      "\r\n"
      "\t  New Dir          2\tR:\\s\\\r\n"
      "\t    New File  \t\t       5\ta.txt\r\n"
      "\t    New File  \t\t       2\tb.log\r\n"
      "\t  New Dir          0\tR:\\s\\empty\\\r\n"
      "\t  New Dir          1\tR:\\s\\sub\\\r\n"
      "\t    New File  \t\t       3\tc.txt\r\n"
      "\t  New Dir          1\tR:\\s\\sub\\deep\\\r\n"
      "\t         small\t\t       1\td e.txt\r\n" },
    { SMALL, NULL, L"s d /E /MAXAGE:20200101" LIST, 1, NULL,
      "a.txt=2020:aaaaa; b.log=2021:bb; empty\\=2018; sub\\=2018; sub\\deep\\=2018",
      "\r\n"
      "\t  New Dir          2\tR:\\s\\\r\n"
      "\t    New File  \t\t       5\ta.txt\r\n"
      "\t    New File  \t\t       2\tb.log\r\n"
      "\t  New Dir          0\tR:\\s\\empty\\\r\n"
      "\t  New Dir          1\tR:\\s\\sub\\\r\n"
      "\t  New Dir          1\tR:\\s\\sub\\deep\\\r\n" },
    { SMALL, NULL, L"s d /E /MINAGE:20200101" LIST, 1, NULL,
      "empty\\=2018; sub\\=2018; sub\\c.txt=2019:ccc; sub\\deep\\=2018; sub\\deep\\d e.txt=2017:d",
      "\r\n"
      "\t  New Dir          2\tR:\\s\\\r\n"
      "\t  New Dir          0\tR:\\s\\empty\\\r\n"
      "\t  New Dir          1\tR:\\s\\sub\\\r\n"
      "\t    New File  \t\t       3\tc.txt\r\n"
      "\t  New Dir          1\tR:\\s\\sub\\deep\\\r\n"
      "\t    New File  \t\t       1\td e.txt\r\n" },
    { SMALL, NULL, L"s d /E /L" LIST, 1, NULL,
      "gone",
      "\r\n"
      "\t  New Dir          2\tR:\\s\\\r\n"
      "\t    New File  \t\t       5\ta.txt\r\n"
      "\t    New File  \t\t       2\tb.log\r\n"
      "\t  New Dir          0\tR:\\s\\empty\\\r\n"
      "\t  New Dir          1\tR:\\s\\sub\\\r\n"
      "\t    New File  \t\t       3\tc.txt\r\n"
      "\t  New Dir          1\tR:\\s\\sub\\deep\\\r\n"
      "\t    New File  \t\t       1\td e.txt\r\n" },
    { SMALL, NULL, L"s d /E /NP /NJH", 1, NULL,
      "a.txt=2020:aaaaa; b.log=2021:bb; empty\\=2018; sub\\=2018; sub\\c.txt=2019:ccc; sub\\deep\\=2018; sub\\deep\\d e.txt=2017:d",
      "\r\n"
      "\t  New Dir          2\tR:\\s\\\r\n"
      "\t    New File  \t\t       5\ta.txt\r\n"
      "\t    New File  \t\t       2\tb.log\r\n"
      "\t  New Dir          0\tR:\\s\\empty\\\r\n"
      "\t  New Dir          1\tR:\\s\\sub\\\r\n"
      "\t    New File  \t\t       3\tc.txt\r\n"
      "\t  New Dir          1\tR:\\s\\sub\\deep\\\r\n"
      "\t    New File  \t\t       1\td e.txt\r\n"
      "\r\n"
      "------------------------------------------------------------------------------\r\n"
      "\r\n"
      "               Total    Copied   Skipped  Mismatch    FAILED    Extras\r\n"
      "    Dirs :         4         4         0         0         0         0\r\n"
      "   Files :         4         4         0         0         0         0\r\n"
      "   Bytes :        11        11         0         0         0         0\r\n" },
    { SMALL, NULL, L"s d /E /NS /NC" LIST, 1, NULL,
      "a.txt=2020:aaaaa; b.log=2021:bb; empty\\=2018; sub\\=2018; sub\\c.txt=2019:ccc; sub\\deep\\=2018; sub\\deep\\d e.txt=2017:d",
      "\r\n"
      "\t\tR:\\s\\\r\n"
      "\t  \t\t\ta.txt\r\n"
      "\t  \t\t\tb.log\r\n"
      "\t\tR:\\s\\empty\\\r\n"
      "\t\tR:\\s\\sub\\\r\n"
      "\t  \t\t\tc.txt\r\n"
      "\t\tR:\\s\\sub\\deep\\\r\n"
      "\t  \t\t\td e.txt\r\n" },
    { SMALL, NULL, L"s d /E /FP /BYTES" LIST, 1, NULL,
      "a.txt=2020:aaaaa; b.log=2021:bb; empty\\=2018; sub\\=2018; sub\\c.txt=2019:ccc; sub\\deep\\=2018; sub\\deep\\d e.txt=2017:d",
      "\r\n"
      "\t  New Dir          2\tR:\\s\\\r\n"
      "\t    New File  \t\t       5\tR:\\s\\a.txt\r\n"
      "\t    New File  \t\t       2\tR:\\s\\b.log\r\n"
      "\t  New Dir          0\tR:\\s\\empty\\\r\n"
      "\t  New Dir          1\tR:\\s\\sub\\\r\n"
      "\t    New File  \t\t       3\tR:\\s\\sub\\c.txt\r\n"
      "\t  New Dir          1\tR:\\s\\sub\\deep\\\r\n"
      "\t    New File  \t\t       1\tR:\\s\\sub\\deep\\d e.txt\r\n" },
    { SMALL, NULL, L"s d /E /NDL" L" /NP /NJH /NJS", 1, NULL,
      "a.txt=2020:aaaaa; b.log=2021:bb; empty\\=2018; sub\\=2018; sub\\c.txt=2019:ccc; sub\\deep\\=2018; sub\\deep\\d e.txt=2017:d",
      "\r\n"
      "\t    New File  \t\t       5\tR:\\s\\a.txt\r\n"
      "\t    New File  \t\t       2\tR:\\s\\b.log\r\n"
      "\t    New File  \t\t       3\tR:\\s\\sub\\c.txt\r\n"
      "\t    New File  \t\t       1\tR:\\s\\sub\\deep\\d e.txt\r\n" },
    { SMALL, NULL, L"s d /NJH /NJS", 1, NULL,
      "a.txt=2020:aaaaa; b.log=2021:bb",
      "\r\n"
      "\t  New Dir          2\tR:\\s\\\r\n"
      "\t    New File  \t\t       5\ta.txt\r100%  \r\n"
      "\t    New File  \t\t       2\tb.log\r100%  \r\n" },
    { SMALL, NULL, L"s d /MOV" LIST, 1, "empty\\=2018; sub\\=2018; sub\\c.txt=2019:ccc; sub\\deep\\=2018; sub\\deep\\d e.txt=2017:d",
      "a.txt=2020:aaaaa; b.log=2021:bb",
      "\r\n"
      "\t  New Dir          2\tR:\\s\\\r\n"
      "\t    New File  \t\t       5\ta.txt\r\n"
      "\t    New File  \t\t       2\tb.log\r\n" },
    { SMALL, NULL, L"s d /E /MOVE" LIST, 1, "gone",
      "a.txt=2020:aaaaa; b.log=2021:bb; empty\\=2018; sub\\=2018; sub\\c.txt=2019:ccc; sub\\deep\\=2018; sub\\deep\\d e.txt=2017:d",
      "\r\n"
      "\t  New Dir          2\tR:\\s\\\r\n"
      "\t    New File  \t\t       5\ta.txt\r\n"
      "\t    New File  \t\t       2\tb.log\r\n"
      "\t  New Dir          0\tR:\\s\\empty\\\r\n"
      "\t  New Dir          1\tR:\\s\\sub\\\r\n"
      "\t    New File  \t\t       3\tc.txt\r\n"
      "\t  New Dir          1\tR:\\s\\sub\\deep\\\r\n"
      "\t    New File  \t\t       1\td e.txt\r\n" },
    { SMALL, NULL, L"s d /S /MOVE" LIST, 1, "gone",
      "a.txt=2020:aaaaa; b.log=2021:bb; sub\\=2018; sub\\c.txt=2019:ccc; sub\\deep\\=2018; sub\\deep\\d e.txt=2017:d",
      "\r\n"
      "\t  New Dir          2\tR:\\s\\\r\n"
      "\t    New File  \t\t       5\ta.txt\r\n"
      "\t    New File  \t\t       2\tb.log\r\n"
      "\t  New Dir          0\tR:\\s\\empty\\\r\n"
      "\t  New Dir          1\tR:\\s\\sub\\\r\n"
      "\t    New File  \t\t       3\tc.txt\r\n"
      "\t  New Dir          1\tR:\\s\\sub\\deep\\\r\n"
      "\t    New File  \t\t       1\td e.txt\r\n" },
    { SMALL, NULL, L"s d /E /CREATE" LIST, 1, NULL,
      "a.txt=2020; b.log=2021; empty\\=2018; sub\\=2018; sub\\c.txt=2019; sub\\deep\\=2018; sub\\deep\\d e.txt=2017",
      "\r\n"
      "\t  New Dir          2\tR:\\s\\\r\n"
      "\t    New File  \t\t       5\ta.txt\r\n"
      "\t    New File  \t\t       2\tb.log\r\n"
      "\t  New Dir          0\tR:\\s\\empty\\\r\n"
      "\t  New Dir          1\tR:\\s\\sub\\\r\n"
      "\t    New File  \t\t       3\tc.txt\r\n"
      "\t  New Dir          1\tR:\\s\\sub\\deep\\\r\n"
      "\t    New File  \t\t       1\td e.txt\r\n" },
    { SMALL, NULL, L"s d /E /NODCOPY" LIST, 1, NULL,
      "a.txt=2020:aaaaa; b.log=2021:bb; empty\\=2018; sub\\=2018; sub\\c.txt=2019:ccc; sub\\deep\\=2018; sub\\deep\\d e.txt=2017:d",
      "\r\n"
      "\t  New Dir          2\tR:\\s\\\r\n"
      "\t    New File  \t\t       5\ta.txt\r\n"
      "\t    New File  \t\t       2\tb.log\r\n"
      "\t  New Dir          0\tR:\\s\\empty\\\r\n"
      "\t  New Dir          1\tR:\\s\\sub\\\r\n"
      "\t    New File  \t\t       3\tc.txt\r\n"
      "\t  New Dir          1\tR:\\s\\sub\\deep\\\r\n"
      "\t    New File  \t\t       1\td e.txt\r\n" },
    { SMALL, NULL, L"s d /E /DCOPY:DAT" LIST, 1, NULL,
      "a.txt=2020:aaaaa; b.log=2021:bb; empty\\=2018; sub\\=2018; sub\\c.txt=2019:ccc; sub\\deep\\=2018; sub\\deep\\d e.txt=2017:d",
      "\r\n"
      "\t  New Dir          2\tR:\\s\\\r\n"
      "\t    New File  \t\t       5\ta.txt\r\n"
      "\t    New File  \t\t       2\tb.log\r\n"
      "\t  New Dir          0\tR:\\s\\empty\\\r\n"
      "\t  New Dir          1\tR:\\s\\sub\\\r\n"
      "\t    New File  \t\t       3\tc.txt\r\n"
      "\t  New Dir          1\tR:\\s\\sub\\deep\\\r\n"
      "\t    New File  \t\t       1\td e.txt\r\n" },
    { SMALL, NULL, L"s d /NOCOPY /E" LIST, 0, NULL,
      "empty\\=2018; sub\\=2018; sub\\deep\\=2018",
      "\r\n"
      "\t  New Dir          2\tR:\\s\\\r\n"
      "\t  New Dir          0\tR:\\s\\empty\\\r\n"
      "\t  New Dir          1\tR:\\s\\sub\\\r\n"
      "\t  New Dir          1\tR:\\s\\sub\\deep\\\r\n" },
    { SMALL, NULL, L"s d /E /Z" QUIET, 1, NULL,
      "a.txt=2020:aaaaa; b.log=2021:bb; empty\\=2018; sub\\=2018; sub\\c.txt=2019:ccc; sub\\deep\\=2018; sub\\deep\\d e.txt=2017:d",
      "\r\n" },
    { SMALL, NULL, L"s d /E /J" QUIET, 1, NULL,
      "a.txt=2020:aaaaa; b.log=2021:bb; empty\\=2018; sub\\=2018; sub\\c.txt=2019:ccc; sub\\deep\\=2018; sub\\deep\\d e.txt=2017:d",
      "\r\n" },
    { SMALL, NULL, L"s d /E /COPY:D" QUIET, 1, NULL,
      "a.txt=2020:aaaaa:a; b.log=2021:bb:a; empty\\=2018; sub\\=2018; sub\\c.txt=2019:ccc:a; sub\\deep\\=2018; sub\\deep\\d e.txt=2017:d:a",
      "\r\n" },
    { SMALL, SMALL, L"s d /E" LIST, 0, NULL,
      "a.txt=2020:aaaaa; b.log=2021:bb; empty\\=2018; sub\\=2018; sub\\c.txt=2019:ccc; sub\\deep\\=2018; sub\\deep\\d e.txt=2017:d",
      "\r\n"
      "\t                   2\tR:\\s\\\r\n"
      "\t                   0\tR:\\s\\empty\\\r\n"
      "\t                   1\tR:\\s\\sub\\\r\n"
      "\t                   1\tR:\\s\\sub\\deep\\\r\n" },
    { SMALL, SMALL, L"s d /E /V" LIST, 0, NULL,
      "a.txt=2020:aaaaa; b.log=2021:bb; empty\\=2018; sub\\=2018; sub\\c.txt=2019:ccc; sub\\deep\\=2018; sub\\deep\\d e.txt=2017:d",
      "\r\n"
      "\t                   2\tR:\\s\\\r\n"
      "\t          same\t\t       5\ta.txt\r\n"
      "\t          same\t\t       2\tb.log\r\n"
      "\t                   0\tR:\\s\\empty\\\r\n"
      "\t                   1\tR:\\s\\sub\\\r\n"
      "\t          same\t\t       3\tc.txt\r\n"
      "\t                   1\tR:\\s\\sub\\deep\\\r\n"
      "\t          same\t\t       1\td e.txt\r\n" },
    { SMALL, SMALL, L"s d /E /IS" LIST, 1, NULL,
      "a.txt=2020:aaaaa; b.log=2021:bb; empty\\=2018; sub\\=2018; sub\\c.txt=2019:ccc; sub\\deep\\=2018; sub\\deep\\d e.txt=2017:d",
      "\r\n"
      "\t                   2\tR:\\s\\\r\n"
      "\t    Same      \t\t       5\ta.txt\r\n"
      "\t    Same      \t\t       2\tb.log\r\n"
      "\t                   0\tR:\\s\\empty\\\r\n"
      "\t                   1\tR:\\s\\sub\\\r\n"
      "\t    Same      \t\t       3\tc.txt\r\n"
      "\t                   1\tR:\\s\\sub\\deep\\\r\n"
      "\t    Same      \t\t       1\td e.txt\r\n" },
    { MIXED_SOURCE, MIXED, L"s d" LIST, 3, NULL,
      "changed=2020:123; lonely=2020:l; modified=2020:same; newer=2022:old; older=2018:new; same=2020:same; xdir\\=2020; xdir\\in=2020:y; xtra=2020:x",
      "\r\n"
      "\t                   6\tR:\\s\\\r\n"
      "\t*EXTRA Dir        -1\tR:\\d\\xdir\\\r\n"
      "\t  *EXTRA File \t\t       1\txtra\r\n"
      "\t    Changed   \t\t       3\tchanged\r\n"
      "\t    New File  \t\t       1\tlonely\r\n"
      "\t    Newer     \t\t       3\tnewer\r\n"
      "\t    Older     \t\t       3\tolder\r\n" },
    { MIXED_SOURCE, MIXED, L"s d /V" LIST, 3, NULL,
      "changed=2020:123; lonely=2020:l; modified=2020:same; newer=2022:old; older=2018:new; same=2020:same; xdir\\=2020; xdir\\in=2020:y; xtra=2020:x",
      "\r\n"
      "\t                   6\tR:\\s\\\r\n"
      "\t*EXTRA Dir        -1\tR:\\d\\xdir\\\r\n"
      "\t  *EXTRA File \t\t       1\txtra\r\n"
      "\t      modified\t\t       4\tmodified\r\n"
      "\t          same\t\t       4\tsame\r\n"
      "\t    Changed   \t\t       3\tchanged\r\n"
      "\t    New File  \t\t       1\tlonely\r\n"
      "\t    Newer     \t\t       3\tnewer\r\n"
      "\t    Older     \t\t       3\tolder\r\n" },
    { MIXED_SOURCE, MIXED, L"s d /V /X" LIST, 3, NULL,
      "changed=2020:123; lonely=2020:l; modified=2020:same; newer=2022:old; older=2018:new; same=2020:same; xdir\\=2020; xdir\\in=2020:y; xtra=2020:x",
      "\r\n"
      "\t                   6\tR:\\s\\\r\n"
      "\t*EXTRA Dir        -1\tR:\\d\\xdir\\\r\n"
      "\t  *EXTRA File \t\t       1\txtra\r\n"
      "\t      modified\t\t       4\tmodified\r\n"
      "\t          same\t\t       4\tsame\r\n"
      "\t    Changed   \t\t       3\tchanged\r\n"
      "\t    New File  \t\t       1\tlonely\r\n"
      "\t    Newer     \t\t       3\tnewer\r\n"
      "\t    Older     \t\t       3\tolder\r\n" },
    { MIXED_SOURCE, MIXED, L"s d /XO" LIST, 3, NULL,
      "changed=2020:123; lonely=2020:l; modified=2020:same; newer=2022:old; older=2020:new; same=2020:same; xdir\\=2020; xdir\\in=2020:y; xtra=2020:x",
      "\r\n"
      "\t                   6\tR:\\s\\\r\n"
      "\t*EXTRA Dir        -1\tR:\\d\\xdir\\\r\n"
      "\t  *EXTRA File \t\t       1\txtra\r\n"
      "\t    Changed   \t\t       3\tchanged\r\n"
      "\t    New File  \t\t       1\tlonely\r\n"
      "\t    Newer     \t\t       3\tnewer\r\n" },
    { MIXED_SOURCE, MIXED, L"s d /XN" LIST, 3, NULL,
      "changed=2020:123; lonely=2020:l; modified=2020:same; newer=2020:old; older=2018:new; same=2020:same; xdir\\=2020; xdir\\in=2020:y; xtra=2020:x",
      "\r\n"
      "\t                   6\tR:\\s\\\r\n"
      "\t*EXTRA Dir        -1\tR:\\d\\xdir\\\r\n"
      "\t  *EXTRA File \t\t       1\txtra\r\n"
      "\t    Changed   \t\t       3\tchanged\r\n"
      "\t    New File  \t\t       1\tlonely\r\n"
      "\t    Older     \t\t       3\tolder\r\n" },
    { MIXED_SOURCE, MIXED, L"s d /XC /V" LIST, 3, NULL,
      "changed=2020:12345; lonely=2020:l; modified=2020:same; newer=2022:old; older=2018:new; same=2020:same; xdir\\=2020; xdir\\in=2020:y; xtra=2020:x",
      "\r\n"
      "\t                   6\tR:\\s\\\r\n"
      "\t*EXTRA Dir        -1\tR:\\d\\xdir\\\r\n"
      "\t  *EXTRA File \t\t       1\txtra\r\n"
      "\t       changed\t\t       3\tchanged\r\n"
      "\t      modified\t\t       4\tmodified\r\n"
      "\t          same\t\t       4\tsame\r\n"
      "\t    New File  \t\t       1\tlonely\r\n"
      "\t    Newer     \t\t       3\tnewer\r\n"
      "\t    Older     \t\t       3\tolder\r\n" },
    { MIXED_SOURCE, MIXED, L"s d /XL /V" LIST, 3, NULL,
      "changed=2020:123; modified=2020:same; newer=2022:old; older=2018:new; same=2020:same; xdir\\=2020; xdir\\in=2020:y; xtra=2020:x",
      "\r\n"
      "\t                   6\tR:\\s\\\r\n"
      "\t*EXTRA Dir        -1\tR:\\d\\xdir\\\r\n"
      "\t  *EXTRA File \t\t       1\txtra\r\n"
      "\t        lonely\t\t       1\tlonely\r\n"
      "\t      modified\t\t       4\tmodified\r\n"
      "\t          same\t\t       4\tsame\r\n"
      "\t    Changed   \t\t       3\tchanged\r\n"
      "\t    Newer     \t\t       3\tnewer\r\n"
      "\t    Older     \t\t       3\tolder\r\n" },
    { MIXED_SOURCE, MIXED, L"s d /XX" LIST, 3, NULL,
      "changed=2020:123; lonely=2020:l; modified=2020:same; newer=2022:old; older=2018:new; same=2020:same; xdir\\=2020; xdir\\in=2020:y; xtra=2020:x",
      "\r\n"
      "\t                   6\tR:\\s\\\r\n"
      "\t    Changed   \t\t       3\tchanged\r\n"
      "\t    New File  \t\t       1\tlonely\r\n"
      "\t    Newer     \t\t       3\tnewer\r\n"
      "\t    Older     \t\t       3\tolder\r\n" },
    { MIXED_SOURCE, MIXED, L"s d /IS /IT" LIST, 3, NULL,
      "changed=2020:123; lonely=2020:l; modified=2020:same; newer=2022:old; older=2018:new; same=2020:same; xdir\\=2020; xdir\\in=2020:y; xtra=2020:x",
      "\r\n"
      "\t                   6\tR:\\s\\\r\n"
      "\t*EXTRA Dir        -1\tR:\\d\\xdir\\\r\n"
      "\t  *EXTRA File \t\t       1\txtra\r\n"
      "\t    Changed   \t\t       3\tchanged\r\n"
      "\t    New File  \t\t       1\tlonely\r\n"
      "\t    Newer     \t\t       3\tnewer\r\n"
      "\t    Older     \t\t       3\tolder\r\n"
      "\t    Same      \t\t       4\tsame\r\n" },
    { MIXED_SOURCE, MIXED, L"s d /XO /XN /XC /IM" LIST, 3, NULL,
      "changed=2020:12345; lonely=2020:l; modified=2020:same; newer=2020:old; older=2020:new; same=2020:same; xdir\\=2020; xdir\\in=2020:y; xtra=2020:x",
      "\r\n"
      "\t                   6\tR:\\s\\\r\n"
      "\t*EXTRA Dir        -1\tR:\\d\\xdir\\\r\n"
      "\t  *EXTRA File \t\t       1\txtra\r\n"
      "\t    New File  \t\t       1\tlonely\r\n"
      "\t    Modified  \t\t       4\tmodified\r\n" },
    { MIXED_SOURCE, MIXED, L"s d /MIR" LIST, 3, NULL,
      "changed=2020:123; lonely=2020:l; modified=2020:same; newer=2022:old; older=2018:new; same=2020:same",
      "\r\n"
      "\t                   6\tR:\\s\\\r\n"
      "\t*EXTRA Dir        -1\tR:\\d\\xdir\\\r\n"
      "\t  *EXTRA File \t\t       1\tin\r\n"
      "\t  *EXTRA File \t\t       1\txtra\r\n"
      "\t    Changed   \t\t       3\tchanged\r\n"
      "\t    New File  \t\t       1\tlonely\r\n"
      "\t    Newer     \t\t       3\tnewer\r\n"
      "\t    Older     \t\t       3\tolder\r\n" },
    { MIXED_SOURCE, MIXED, L"s d /PURGE /L" LIST, 3, NULL,
      "changed=2020:12345; modified=2020:same; newer=2020:old; older=2020:new; same=2020:same; xdir\\=2020; xdir\\in=2020:y; xtra=2020:x",
      "\r\n"
      "\t                   6\tR:\\s\\\r\n"
      "\t*EXTRA Dir        -1\tR:\\d\\xdir\\\r\n"
      "\t  *EXTRA File \t\t       1\tin\r\n"
      "\t  *EXTRA File \t\t       1\txtra\r\n"
      "\t    Changed   \t\t       3\tchanged\r\n"
      "\t    New File  \t\t       1\tlonely\r\n"
      "\t    Newer     \t\t       3\tnewer\r\n"
      "\t    Older     \t\t       3\tolder\r\n" },
    { MIXED_SOURCE, MIXED, L"s d x* /PURGE" LIST, 2, NULL,
      "changed=2020:12345; modified=2020:same; newer=2020:old; older=2020:new; same=2020:same",
      "\r\n"
      "\t                   0\tR:\\s\\\r\n"
      "\t*EXTRA Dir        -1\tR:\\d\\xdir\\\r\n"
      "\t  *EXTRA File \t\t       1\tin\r\n"
      "\t  *EXTRA File \t\t       1\txtra\r\n" },
    { MIXED_SOURCE, MIXED, L"s d /MIR /XF xtra /XD xdir" LIST, 3, NULL,
      "changed=2020:123; lonely=2020:l; modified=2020:same; newer=2022:old; older=2018:new; same=2020:same; xdir\\=2020; xdir\\in=2020:y; xtra=2020:x",
      "\r\n"
      "\t                   6\tR:\\s\\\r\n"
      "\t    Changed   \t\t       3\tchanged\r\n"
      "\t    New File  \t\t       1\tlonely\r\n"
      "\t    Newer     \t\t       3\tnewer\r\n"
      "\t    Older     \t\t       3\tolder\r\n" },
    { MIXED_SOURCE, MIXED, L"s d /CREATE" QUIET, 3, NULL,
      "changed=2020:12345; lonely=2020; modified=2020:same; newer=2022:old; older=2018:new; same=2020:same; xdir\\=2020; xdir\\in=2020:y; xtra=2020:x",
      "\r\n" },
    { MIXED_SOURCE, MIXED, L"s d /XO /MIR /NP /NJH", 3, NULL,
      "changed=2020:123; lonely=2020:l; modified=2020:same; newer=2022:old; older=2020:new; same=2020:same",
      "\r\n"
      "\t                   6\tR:\\s\\\r\n"
      "\t*EXTRA Dir        -1\tR:\\d\\xdir\\\r\n"
      "\t  *EXTRA File \t\t       1\tin\r\n"
      "\t  *EXTRA File \t\t       1\txtra\r\n"
      "\t    Changed   \t\t       3\tchanged\r\n"
      "\t    New File  \t\t       1\tlonely\r\n"
      "\t    Newer     \t\t       3\tnewer\r\n"
      "\r\n"
      "------------------------------------------------------------------------------\r\n"
      "\r\n"
      "               Total    Copied   Skipped  Mismatch    FAILED    Extras\r\n"
      "    Dirs :         1         0         1         0         0         1\r\n"
      "   Files :         6         3         3         0         0         2\r\n"
      "   Bytes :        18         7        11         0         0         2\r\n" },
    { MIXED_SOURCE, MIXED, L"s d /XC /XN /XO /TIMFIX /V" LIST, 3, NULL,
      "changed=2020:12345; lonely=2020:l; modified=2020:same; newer=2022:old; older=2018:new; same=2020:same; xdir\\=2020; xdir\\in=2020:y; xtra=2020:x",
      "\r\n"
      "\t                   6\tR:\\s\\\r\n"
      "\t*EXTRA Dir        -1\tR:\\d\\xdir\\\r\n"
      "\t  *EXTRA File \t\t       1\txtra\r\n"
      "\t  fix    newer\t\t       3\tnewer\r\n"
      "\t  fix    older\t\t       3\tolder\r\n"
      "\t  fix  changed\t\t       3\tchanged\r\n"
      "\t  fix modified\t\t       4\tmodified\r\n"
      "\t  fix     same\t\t       4\tsame\r\n"
      "\t    New File  \t\t       1\tlonely\r\n" },
    { ATTRIBUTES, NULL, L"s d /E" LIST, 1, NULL,
      "arch=2020:a:a; hid=2020:h:h; norm=2020:n; ro=2020:r:r; subh\\=2018::h; sys=2020:s:s",
      "\r\n"
      "\t  New Dir          5\tR:\\s\\\r\n"
      "\t    New File  \t\t       1\tarch\r\n"
      "\t    New File  \t\t       1\thid\r\n"
      "\t    New File  \t\t       1\tnorm\r\n"
      "\t    New File  \t\t       1\tro\r\n"
      "\t    New File  \t\t       1\tsys\r\n"
      "\t  New Dir          0\tR:\\s\\subh\\\r\n" },
    { ATTRIBUTES, NULL, L"s d /E /A" LIST, 1, NULL,
      "arch=2020:a:a; subh\\=2018::h",
      "\r\n"
      "\t  New Dir          5\tR:\\s\\\r\n"
      "\t    New File  \t\t       1\tarch\r\n"
      "\t  New Dir          0\tR:\\s\\subh\\\r\n" },
    { ATTRIBUTES, NULL, L"s d /E /M" LIST, 1, "arch=2020:a; hid=2020:h:h; norm=2020:n; ro=2020:r:r; subh\\=2018::h; sys=2020:s:s",
      "arch=2020:a:a; subh\\=2018::h",
      "\r\n"
      "\t  New Dir          5\tR:\\s\\\r\n"
      "\t    New File  \t\t       1\tarch\r\n"
      "\t  New Dir          0\tR:\\s\\subh\\\r\n" },
    { ATTRIBUTES, NULL, L"s d /E /IA:RH" LIST, 1, NULL,
      "hid=2020:h:h; ro=2020:r:r; subh\\=2018::h",
      "\r\n"
      "\t  New Dir          5\tR:\\s\\\r\n"
      "\t    New File  \t\t       1\thid\r\n"
      "\t    New File  \t\t       1\tro\r\n"
      "\t  New Dir          0\tR:\\s\\subh\\\r\n" },
    { ATTRIBUTES, NULL, L"s d /E /XA:SH /V" LIST, 1, NULL,
      "arch=2020:a:a; norm=2020:n; ro=2020:r:r; subh\\=2018::h",
      "\r\n"
      "\t  New Dir          5\tR:\\s\\\r\n"
      "\t        attrib\t\t       1\thid\r\n"
      "\t        attrib\t\t       1\tsys\r\n"
      "\t    New File  \t\t       1\tarch\r\n"
      "\t    New File  \t\t       1\tnorm\r\n"
      "\t    New File  \t\t       1\tro\r\n"
      "\t  New Dir          0\tR:\\s\\subh\\\r\n" },
    { ATTRIBUTES, NULL, L"s d /E /A+:R /A-:H" LIST, 1, NULL,
      "arch=2020:a:ar; hid=2020:h:r; norm=2020:n:r; ro=2020:r:r; subh\\=2018::h; sys=2020:s:rs",
      "\r\n"
      "\t  New Dir          5\tR:\\s\\\r\n"
      "\t    New File  \t\t       1\tarch\r\n"
      "\t    New File  \t\t       1\thid\r\n"
      "\t    New File  \t\t       1\tnorm\r\n"
      "\t    New File  \t\t       1\tro\r\n"
      "\t    New File  \t\t       1\tsys\r\n"
      "\t  New Dir          0\tR:\\s\\subh\\\r\n" },
    { ATTRIBUTES, NULL, L"s d /E /DCOPY:D" QUIET, 1, NULL,
      "arch=2020:a:a; hid=2020:h:h; norm=2020:n; ro=2020:r:r; subh\\=2018::h; sys=2020:s:s",
      "\r\n" },
    { "a=2020:a", "a=2019:b:r; x=2019:x:r", L"s d /MIR" LIST, 3, NULL,
      "a=2020:a",
      "\r\n"
      "\t                   1\tR:\\s\\\r\n"
      "\t  *EXTRA File \t\t       1\tx\r\n"
      "\t    Newer     \t\t       1\ta\r\n" },
    { "a=2020:a; b\\=2018; b\\c=2020:c", "a\\=2019; b=2019:b", L"s d /E /R:0" LIST, 4, NULL,
      "a\\=2019; b=2019:b",
      "\r\n"
      "\t                   1\tR:\\s\\\r\n"
      "\t  *MISMATCH   \t\t       1\ta\r\n"
      "\t*MISMATCH         -1\tR:\\s\\b\\\r\n" },
    { SMALL, NULL, L"none d" LIST, 16, NULL,
      "gone",
      "\r\n"
      "T ERROR 2 (0x00000002) Accessing Source Directory R:\\none\\\r\n"
      "The system cannot find the file specified.\r\n" },
    { SMALL, NULL, L"s d /ZZ", 16, NULL,
      "gone",
      "\r\n"
      "-------------------------------------------------------------------------------\r\n"
      "   ROBOCOPY     ::     Robust File Copy for Windows                              \r\n"
      "-------------------------------------------------------------------------------\r\n"
      "\r\n"
      "  Started : T\r\n"
      "   Source - R:\\s\\\r\n"
      "     Dest - R:\\d\\\r\n"
      "\r\n"
      "    Files : \r\n"
      "  Options : /DCOPY:DA /COPY:DAT /R:1000000 /W:30 \r\n"
      "\r\n"
      "------------------------------------------------------------------------------\r\n"
      "\r\n"
      "ERROR : Invalid Parameter #3 : \"/ZZ\"\r\n"
      "\r\n" },
    { SMALL, NULL, L"s d /COPY:Q" LIST, 16, NULL,
      "gone",
      "\r\n"
      "-------------------------------------------------------------------------------\r\n"
      "   ROBOCOPY     ::     Robust File Copy for Windows                              \r\n"
      "-------------------------------------------------------------------------------\r\n"
      "\r\n"
      "  Started : T\r\n"
      "   Source - R:\\s\\\r\n"
      "     Dest - R:\\d\\\r\n"
      "\r\n"
      "    Files : \r\n"
      "  Options : /DCOPY:D /COPY: /R:1000000 /W:30 \r\n"
      "\r\n"
      "------------------------------------------------------------------------------\r\n"
      "\r\n"
      "ERROR : Invalid Parameter #3 : \"/COPY:Q\"\r\n"
      "\r\n" },
    { SMALL, NULL, L"s d /R:x" LIST, 1, NULL,
      "a.txt=2020:aaaaa; b.log=2021:bb",
      "\r\n"
      "\t  New Dir          2\tR:\\s\\\r\n"
      "\t    New File  \t\t       5\ta.txt\r\n"
      "\t    New File  \t\t       2\tb.log\r\n" },
    { SMALL, NULL, L"s d /LEV:x" LIST, 16, NULL,
      "gone",
      "\r\n"
      "-------------------------------------------------------------------------------\r\n"
      "   ROBOCOPY     ::     Robust File Copy for Windows                              \r\n"
      "-------------------------------------------------------------------------------\r\n"
      "\r\n"
      "  Started : T\r\n"
      "   Source - R:\\s\\\r\n"
      "     Dest - R:\\d\\\r\n"
      "\r\n"
      "    Files : \r\n"
      "  Options : /DCOPY:DA /COPY:DAT /R:1000000 /W:30 \r\n"
      "\r\n"
      "------------------------------------------------------------------------------\r\n"
      "\r\n"
      "ERROR : Invalid Parameter #3 : \"/LEV:x\"\r\n"
      "\r\n" },
    { SMALL, NULL, L"s d /MAX:x" LIST, 16, NULL,
      "gone",
      "\r\n"
      "-------------------------------------------------------------------------------\r\n"
      "   ROBOCOPY     ::     Robust File Copy for Windows                              \r\n"
      "-------------------------------------------------------------------------------\r\n"
      "\r\n"
      "  Started : T\r\n"
      "   Source - R:\\s\\\r\n"
      "     Dest - R:\\d\\\r\n"
      "\r\n"
      "    Files : \r\n"
      "  Options : /DCOPY:DA /COPY:DAT /R:1000000 /W:30 \r\n"
      "\r\n"
      "------------------------------------------------------------------------------\r\n"
      "\r\n"
      "ERROR : Invalid Parameter #3 : \"/MAX:x\"\r\n"
      "\r\n" },
    { SMALL, NULL, L"s d a.txt /MT:200" LIST, 1, NULL,
      "a.txt=2020:aaaaa",
      "\r\n"
      "\t    New File  \t\t       5\tR:\\s\\a.txt\r\n" },
    { MIXED_SOURCE, MIXED, L"s d y* /PURGE" LIST, 0, NULL,
      "changed=2020:12345; modified=2020:same; newer=2020:old; older=2020:new; same=2020:same; xdir\\=2020; xdir\\in=2020:y; xtra=2020:x",
      "\r\n"
      "\t                   0\tR:\\s\\\r\n" },
    { SMALL, NULL, L"s", 16, NULL,
      "gone",
      "\r\n"
      "-------------------------------------------------------------------------------\r\n"
      "   ROBOCOPY     ::     Robust File Copy for Windows                              \r\n"
      "-------------------------------------------------------------------------------\r\n"
      "\r\n"
      "  Started : T\r\n"
      "   Source : R:\\s\\\r\n"
      "     Dest - \r\n"
      "\r\n"
      "    Files : *.*\r\n"
      "\t    \r\n"
      "  Options : *.* /DCOPY:DA /COPY:DAT /R:1000000 /W:30 \r\n"
      "\r\n"
      "------------------------------------------------------------------------------\r\n"
      "\r\n"
      "ERROR : No Destination Directory Specified.\r\n"
      "\r\n" },
    { SMALL, NULL, L"s d a\\b" LIST, 16, NULL,
      "gone",
      "\r\n"
      "-------------------------------------------------------------------------------\r\n"
      "   ROBOCOPY     ::     Robust File Copy for Windows                              \r\n"
      "-------------------------------------------------------------------------------\r\n"
      "\r\n"
      "  Started : T\r\n"
      "   Source - R:\\s\\\r\n"
      "     Dest - R:\\d\\\r\n"
      "\r\n"
      "    Files : \r\n"
      "  Options : /DCOPY:DA /COPY:DAT /R:1000000 /W:30 \r\n"
      "\r\n"
      "------------------------------------------------------------------------------\r\n"
      "\r\n"
      "ERROR : Invalid Parameter #3 : \"a\\b\"\r\n"
      "\r\n" },
    { SMALL, NULL, L"s d /QUIT /XJ /XC /XN /XO /XX /XL /IS /IT /IM /FFT /DST /TS /FP /BYTES /NP /NS /NC /X /V /ETA /Z /B /J", 0, NULL,
      "gone",
      "\r\n"
      "-------------------------------------------------------------------------------\r\n"
      "   ROBOCOPY     ::     Robust File Copy for Windows                              \r\n"
      "-------------------------------------------------------------------------------\r\n"
      "\r\n"
      "  Started : T\r\n"
      "   Source - R:\\s\\\r\n"
      "     Dest - R:\\d\\\r\n"
      "\r\n"
      "    Files : *.*\r\n"
      "\t    \r\n"
      "  Options : *.* /FFT /DST /V /X /TS /FP /BYTES /NS /NC /DCOPY:DA /COPY:DAT /B /J /NP /ETA /IS /IM /IT /XL /XX /XO /XN /XC /XJ /R:1000000 /W:30 \r\n"
      "\r\n"
      "------------------------------------------------------------------------------\r\n"
      "\r\n"
      " Quitting : /QUIT Specified on Command Line.\r\n" },
    { SMALL, NULL, L"s d *.a *.b /QUIT /S /MAX:5 /MIN:1 /MAXAGE:3 /MINAGE:1 /LEV:3 /MT:3 /IA:RA /XA:SH /A+:R /A-:S /R:2 /W:4 /XF q /XD w", 0, NULL,
      "gone",
      "\r\n"
      "-------------------------------------------------------------------------------\r\n"
      "   ROBOCOPY     ::     Robust File Copy for Windows                              \r\n"
      "-------------------------------------------------------------------------------\r\n"
      "\r\n"
      "  Started : T\r\n"
      "   Source - R:\\s\\\r\n"
      "     Dest - R:\\d\\\r\n"
      "\r\n"
      "    Files : *.a\r\n"
      "\t    *.b\r\n"
      "\t    \r\n"
      "Exc Files : q\r\n"
      "\t    \r\n"
      " Exc Dirs : w\r\n"
      "\t    \r\n"
      "  Options : /S /DCOPY:DA /COPY:DAT /IA:RA /XA:SH /A+:R /A-:S /MAX:5 /MIN:1 /MAXAGE:3 /MINAGE:1 /LEV:3 /MT:3 /R:2 /W:4 \r\n"
      "\r\n"
      "------------------------------------------------------------------------------\r\n"
      "\r\n"
      " Quitting : /QUIT Specified on Command Line.\r\n" },
    { SMALL, NULL, L"s d /QUIT /MIR /MOVE /COPYALL /DCOPY:DATEX /ZB /NFL /NDL /TEE", 0, NULL,
      "gone",
      "\r\n"
      "-------------------------------------------------------------------------------\r\n"
      "   ROBOCOPY     ::     Robust File Copy for Windows                              \r\n"
      "-------------------------------------------------------------------------------\r\n"
      "\r\n"
      "  Started : T\r\n"
      "   Source - R:\\s\\\r\n"
      "     Dest - R:\\d\\\r\n"
      "\r\n"
      "    Files : *.*\r\n"
      "\t    \r\n"
      "  Options : *.* /NDL /NFL /TEE /S /E /DCOPY:EDATX /COPY:DATSOU /MOVE /PURGE /MIR /ZB /R:1000000 /W:30 \r\n"
      "\r\n"
      "------------------------------------------------------------------------------\r\n"
      "\r\n"
      " Quitting : /QUIT Specified on Command Line.\r\n" },
};

static VOID
RootPath(PWSTR Path, PCSTR Name)
{
    _snwprintf(Path, MAX_PATH, L"%ls\\%hs", Root, Name);
}

static VOID
YearTime(ULONG Year, PLARGE_INTEGER Time)
{
    SYSTEMTIME System = { (WORD)Year, 6, 0, 15, 12 };
    FILETIME File;

    SystemTimeToFileTime(&System, &File);
    Time->LowPart = File.dwLowDateTime;
    Time->HighPart = File.dwHighDateTime;
}

static VOID
SetBasic(PCWSTR Path, ULONG Year, BOOL OtherChange, DWORD Attributes)
{
    FILE_BASIC_INFO Basic;
    HANDLE Handle;

    YearTime(Year, &Basic.LastWriteTime);
    Basic.CreationTime = Basic.LastAccessTime = Basic.ChangeTime = Basic.LastWriteTime;
    if (OtherChange)
        YearTime(Year + 1, &Basic.ChangeTime);
    Basic.FileAttributes = Attributes ? Attributes : FILE_ATTRIBUTE_NORMAL;
    Handle = CreateFileW(Path, FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
                         FILE_FLAG_BACKUP_SEMANTICS, NULL);
    ok(SetFileInformationByHandle(Handle, FileBasicInfo, &Basic, sizeof(Basic)), "'%ls': got %lu\n", Path, GetLastError());
    CloseHandle(Handle);
}

static DWORD
ParseAttributes(PCSTR Text)
{
    DWORD Attributes = 0;

    for (; *Text; ++Text)
    {
        if (*Text == 'a') Attributes |= FILE_ATTRIBUTE_ARCHIVE;
        if (*Text == 'h') Attributes |= FILE_ATTRIBUTE_HIDDEN;
        if (*Text == 'r') Attributes |= FILE_ATTRIBUTE_READONLY;
        if (*Text == 's') Attributes |= FILE_ATTRIBUTE_SYSTEM;
    }
    return Attributes;
}

/* The second pass sets the times, which the files of a folder change */
static VOID
CreateTree(PCSTR Name, PCSTR Text)
{
    CHAR Entry[256], Data[64], Letters[16], Relative[MAX_PATH];
    WCHAR Path[MAX_PATH];
    ULONG Pass, Year;
    PCSTR Next, Start;
    PSTR Value;
    BOOL Directory, OtherChange;

    if (!Text)
        return;
    RootPath(Path, Name);
    ok(CreateDirectoryW(Path, NULL), "got %lu\n", GetLastError());
    for (Pass = 0; Pass < 2; ++Pass)
    {
        for (Start = Text; *Start; Start = Next)
        {
            Next = strchr(Start, ';');
            if (!Next)
                Next = Start + strlen(Start);
            _snprintf(Entry, sizeof(Entry), "%.*s", (int)(Next - Start), Start);
            Next += strspn(Next, "; ");
            Value = strchr(Entry, '=');
            *Value++ = 0;
            Directory = Value[-2] == '\\';
            if (Directory)
                Value[-2] = 0;
            Data[0] = Letters[0] = 0;
            Year = strtoul(Value, &Value, 10);
            OtherChange = *Value == '~';
            Value += OtherChange;
            if (*Value == ':')
            {
                PSTR End = strchr(++Value, ':');

                if (End)
                {
                    *End = 0;
                    strcpy(Letters, End + 1);
                }
                strcpy(Data, Value);
            }
            _snprintf(Relative, sizeof(Relative), "%s\\%s", Name, Entry);
            RootPath(Path, Relative);
            if (!Pass && Directory)
                ok(CreateDirectoryW(Path, NULL), "'%ls': got %lu\n", Path, GetLastError());
            else if (!Pass)
                CreateTestFile(Root, wcschr(Path + wcslen(Root), L'\\') + 1, Data);
            else
                SetBasic(Path, Year, OtherChange, ParseAttributes(Letters));
        }
    }
    RootPath(Path, Name);
    SetBasic(Path, 2016, FALSE, 0);
}

static VOID
AddText(PCSTR Format, ...)
{
    SIZE_T Length = strlen(Tree);
    va_list Arguments;

    va_start(Arguments, Format);
    _vsnprintf(Tree + Length, sizeof(Tree) - Length - 1, Format, Arguments);
    va_end(Arguments);
}

static VOID
AddFolder(PCWSTR Path, PCSTR Prefix)
{
    WCHAR Child[MAX_PATH];
    CHAR Name[MAX_PATH], Data[64];
    WIN32_FIND_DATAW Found;
    SYSTEMTIME Time;
    HANDLE Find, File;
    DWORD Size;

    _snwprintf(Child, ARRAYSIZE(Child), L"%ls\\*", Path);
    Find = FindFirstFileW(Child, &Found);
    if (Find == INVALID_HANDLE_VALUE)
        return;
    do
    {
        if (!wcscmp(Found.cFileName, L".") || !wcscmp(Found.cFileName, L".."))
            continue;
        _snwprintf(Child, ARRAYSIZE(Child), L"%ls\\%ls", Path, Found.cFileName);
        _snprintf(Name, sizeof(Name), "%s%ls", Prefix, Found.cFileName);
        FileTimeToSystemTime(&Found.ftLastWriteTime, &Time);
        AddText("%s%s%s=%s", *Tree ? "; " : "", Name, Found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY ? "\\" : "",
                Time.wYear > 2022 ? "now" : "");
        if (Time.wYear <= 2022)
            AddText("%u", Time.wYear);
        Data[0] = 0;
        if (!(Found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
        {
            File = CreateFileW(Child, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
            Size = 0;
            ReadFile(File, Data, sizeof(Data) - 1, &Size, NULL);
            Data[Size] = 0;
            CloseHandle(File);
        }
        Size = Found.dwFileAttributes &
               (FILE_ATTRIBUTE_ARCHIVE | FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_SYSTEM);
        if (Data[0] || Size)
            AddText(":%s", Data);
        if (Size)
        {
            AddText(":%s%s%s%s", Size & FILE_ATTRIBUTE_ARCHIVE ? "a" : "", Size & FILE_ATTRIBUTE_HIDDEN ? "h" : "",
                    Size & FILE_ATTRIBUTE_READONLY ? "r" : "", Size & FILE_ATTRIBUTE_SYSTEM ? "s" : "");
        }
        if (Found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        {
            strcat(Name, "\\");
            AddFolder(Child, Name);
        }
    } while (FindNextFileW(Find, &Found));
    FindClose(Find);
}

static PCSTR
ReadTree(PCSTR Name)
{
    WCHAR Path[MAX_PATH];

    Tree[0] = 0;
    RootPath(Path, Name);
    if (GetFileAttributesW(Path) == INVALID_FILE_ATTRIBUTES)
        return "gone";
    AddFolder(Path, "");
    return Tree;
}

static VOID
ClearRoot(VOID)
{
    WCHAR Path[MAX_PATH];
    WIN32_FIND_DATAW Found;
    HANDLE Find;

    RootPath(Path, "*");
    Find = FindFirstFileW(Path, &Found);
    while (FindNextFileW(Find, &Found))
    {
        if (!wcscmp(Found.cFileName, L".."))
            continue;
        _snwprintf(Path, ARRAYSIZE(Path), L"%ls\\%ls", Root, Found.cFileName);
        if (Found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            DeleteTestFolder(Path);
        else
            DeleteFileW(Path);
    }
    FindClose(Find);
}

static VOID
Remove(PSTR Text, SIZE_T Length)
{
    memmove(Text, Text + Length, strlen(Text + Length) + 1);
}

/* The root becomes "R:", dates become "T", line ends become "\\r\\n", and the times at the end and the help text are cut off */
static VOID
SimplifyOutput(VOID)
{
    PSTR Text;
    ULONG Index;

    for (Text = Output; (Text = strstr(Text, RootText)) != NULL; Text += 2)
    {
        Remove(Text, strlen(RootText) - 2);
        memcpy(Text, "R:", 2);
    }
    while ((Text = strstr(Output, "\r\r\n")) != NULL)
        Remove(Text, 1);
    Text = strstr(Output, "  Started : ");
    if (Text)
    {
        Text += 12;
        Remove(Text + 1, strcspn(Text + 1, "\r"));
        *Text = 'T';
    }
    for (Text = Output; *Text; ++Text)
    {
        static const CHAR Pattern[] = "0000/00/00 00:00:00 ";

        for (Index = 0; Pattern[Index]; ++Index)
        {
            if (Pattern[Index] == '0' ? !isdigit((UCHAR)Text[Index]) : Text[Index] != Pattern[Index])
                break;
        }
        if (!Pattern[Index])
        {
            Remove(Text + 1, sizeof(Pattern) - 3);
            *Text = 'T';
        }
    }
    Text = strstr(Output, "   Times :");
    if (Text)
        *Text = 0;
    Text = strstr(Output, "       Simple Usage ::");
    if (Text)
        *Text = 0;
}

static DWORD
RunCopy(PCWSTR Arguments)
{
    DWORD Result = RunTool(L"robocopy", Arguments, NULL);

    SimplifyOutput();
    ok(!Errors[0], "%ls reported '%s'\n", Arguments, Errors);
    return Result;
}

static VOID
TestCopies(VOID)
{
    const COPY_TEST *Test;
    DWORD Result;
    PCSTR Found;

    for (Test = CopyTests; Test < CopyTests + ARRAYSIZE(CopyTests); ++Test)
    {
        ClearRoot();
        CreateTree("s", Test->Source);
        CreateTree("d", Test->Dest);
        Result = RunCopy(Test->Arguments);
        ok(Result == Test->Result, "%ls returned %ld\n", Test->Arguments, Result);
        Found = ReadTree("s");
        ok(!strcmp(Found, Test->SourceAfter ? Test->SourceAfter : Test->Source), "%ls: the source is '%s'\n", Test->Arguments, Found);
        Found = ReadTree("d");
        ok(!strcmp(Found, Test->DestAfter), "%ls: the destination is '%s'\n", Test->Arguments, Found);
        if (IsEnglish())
            ok(!strcmp(Output, Test->Output), "%ls wrote '%s'\n", Test->Arguments, Output);
    }
}

/* What is behind a junction can be copied, but it does not belong to the moved folder */
static VOID
TestMoveJunction(VOID)
{
    static const PCWSTR Arguments[] = { L"s d /S /MOV" LIST, L"s d /E /MOVE" LIST, L"s d /E /MOVE /MT:2" LIST };
    WCHAR Path[MAX_PATH];
    DWORD Attributes, Result;
    ULONG Index;

    for (Index = 0; Index < ARRAYSIZE(Arguments); ++Index)
    {
        ClearRoot();
        CreateTree("kept", "deep\\=2018; deep\\b=2020:b; a=2020:a");
        CreateTree("s", "own=2020:own");
        Result = RunTool(L"cmd", L"/c mklink /j s\\link kept", NULL);
        RootPath(Path, "s\\link");
        Attributes = GetFileAttributesW(Path);
        if (Result || Attributes == INVALID_FILE_ATTRIBUTES || !(Attributes & FILE_ATTRIBUTE_REPARSE_POINT))
        {
            skip("no junction: %ld\n", Result);
            return;
        }
        Result = RunCopy(Arguments[Index]);
        ok(Result == 1, "%ls returned %ld\n", Arguments[Index], Result);
        RootPath(Path, "s\\own");
        ok(GetFileAttributesW(Path) == INVALID_FILE_ATTRIBUTES, "%ls: the file was not moved\n", Arguments[Index]);
        RootPath(Path, "d\\link\\deep\\b");
        ok(GetFileAttributesW(Path) != INVALID_FILE_ATTRIBUTES, "%ls: the file was not copied\n", Arguments[Index]);
        RootPath(Path, "kept\\a");
        ok(GetFileAttributesW(Path) != INVALID_FILE_ATTRIBUTES, "%ls: the file behind it is gone\n", Arguments[Index]);
        RootPath(Path, "kept\\deep\\b");
        ok(GetFileAttributesW(Path) != INVALID_FILE_ATTRIBUTES, "%ls: the deep file behind it is gone\n", Arguments[Index]);
    }
}

static BOOL
IsThere(PCSTR Name, BOOL Link)
{
    WCHAR Path[MAX_PATH];
    DWORD Attributes;

    RootPath(Path, Name);
    Attributes = GetFileAttributesW(Path);
    return Attributes != INVALID_FILE_ATTRIBUTES && (!Link || (Attributes & FILE_ATTRIBUTE_REPARSE_POINT));
}

static BOOL
MakeLink(PCWSTR Arguments, PCSTR Name)
{
    RunTool(L"cmd", Arguments, NULL);
    if (IsThere(Name, TRUE))
        return TRUE;
    skip("no link %s\n", Name);
    return FALSE;
}

static BOOL
Holds(PCSTR Name, PCSTR Text)
{
    CHAR Data[32] = "";
    WCHAR Path[MAX_PATH];
    HANDLE File;
    DWORD Size;

    RootPath(Path, Name);
    File = CreateFileW(Path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (File == INVALID_HANDLE_VALUE)
        return FALSE;
    ReadFile(File, Data, sizeof(Data) - 1, &Size, NULL);
    CloseHandle(File);
    return !strcmp(Data, Text);
}

/* No part of a replacement may be left */
static BOOL
IsClean(PCSTR Pattern)
{
    WCHAR Path[MAX_PATH];
    WIN32_FIND_DATAW Found;
    HANDLE Find;

    RootPath(Path, Pattern);
    Find = FindFirstFileW(Path, &Found);
    if (Find != INVALID_HANDLE_VALUE)
        FindClose(Find);
    return Find == INVALID_HANDLE_VALUE;
}

/* It can be read, but not be deleted */
static HANDLE
KeepFile(PCSTR Name)
{
    WCHAR Path[MAX_PATH];
    HANDLE Lock;

    RootPath(Path, Name);
    Lock = CreateFileW(Path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                       FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, NULL);
    ok(Lock != INVALID_HANDLE_VALUE, "%s: got %lu\n", Name, GetLastError());
    return Lock;
}

/* The link itself is the source */
static VOID
TestMoveJunctionRoot(VOID)
{
    static const PCWSTR Arguments[] = { L"link d /MOV" LIST, L"link\\ d /E /MOVE" LIST, L"link d /E /MOVE /MT:2" LIST };
    DWORD Result;
    ULONG Index;

    for (Index = 0; Index < ARRAYSIZE(Arguments); ++Index)
    {
        ClearRoot();
        CreateTree("kept", "deep\\=2018; deep\\b=2020:b; a=2020:a");
        if (!MakeLink(L"/c mklink /j link kept", "link"))
            return;
        Result = RunCopy(Arguments[Index]);
        ok(Result == 1, "%ls returned %ld\n", Arguments[Index], Result);
        ok(Holds("d\\a", "a"), "%ls: the file was not copied\n", Arguments[Index]);
        ok(IsThere("d\\deep\\b", FALSE) == (Index != 0), "%ls: the deep file is wrong\n", Arguments[Index]);
        ok(IsThere("link", TRUE) && Holds("link\\a", "a"), "%ls: the link is gone\n", Arguments[Index]);
        ok(!strcmp(ReadTree("kept"), "a=2020:a; deep\\=2018; deep\\b=2020:b"), "%ls: '%s' is left\n", Arguments[Index], Tree);
    }
}

/* A link that is copied as a link, behind one that is followed */
static VOID
TestMoveNestedLink(VOID)
{
    static const struct
    {
        PCWSTR Outer, Inner, Arguments;
    } Tests[] =
    {
        { L"/c mklink /j s\\link kept", L"/c mklink /d kept\\inner ..\\far", L"s d /E /MOVE /SL" LIST },
        { L"/c mklink /j s\\link kept", L"/c mklink /d kept\\inner ..\\far", L"s d /E /MOVE /SL /MT:2" LIST },
        { L"/c mklink /d s\\link ..\\kept", L"/c mklink /j kept\\inner far", L"s d /E /MOVE /SJ" LIST },
        { L"/c mklink /d s\\link ..\\kept", L"/c mklink /j kept\\inner far", L"s d /E /MOVE /SJ /MT:2" LIST },
    };
    DWORD Result;
    ULONG Index;

    for (Index = 0; Index < ARRAYSIZE(Tests); ++Index)
    {
        ClearRoot();
        CreateTree("far", "b=2020:b");
        CreateTree("kept", "a=2020:a");
        CreateTree("s", "own=2020:own");
        if (!MakeLink(Tests[Index].Outer, "s\\link") || !MakeLink(Tests[Index].Inner, "kept\\inner"))
            continue;
        Result = RunCopy(Tests[Index].Arguments);
        ok(Result == 1, "%ls returned %ld\n", Tests[Index].Arguments, Result);
        ok(Holds("d\\own", "own") && Holds("d\\link\\a", "a"), "%ls: a file was not copied\n", Tests[Index].Arguments);
        ok(!IsThere("d\\link", TRUE), "%ls: the followed link was copied as a link\n", Tests[Index].Arguments);
        ok(IsThere("d\\link\\inner", TRUE), "%ls: the inner link was not copied\n", Tests[Index].Arguments);
        ok(!IsThere("s\\own", FALSE), "%ls: the file was not moved\n", Tests[Index].Arguments);
        ok(IsThere("kept\\inner", TRUE), "%ls: the link behind the link is gone\n", Tests[Index].Arguments);
        ok(Holds("kept\\a", "a") && Holds("far\\b", "b"), "%ls: a file is gone\n", Tests[Index].Arguments);
    }
}

/* A link goes only when it has been copied */
static VOID
TestMoveLink(VOID)
{
    static const PCWSTR Arguments[] = { L"s d /E /MOVE /SJ" LIST, L"s d /E /MOVE /SJ /MT:2" LIST };
    DWORD Result;
    ULONG Index, Collision;

    for (Index = 0; Index < ARRAYSIZE(Arguments); ++Index)
    {
        for (Collision = 0; Collision < 2; ++Collision)
        {
            ClearRoot();
            CreateTree("kept", "a=2020:a");
            CreateTree("s", "own=2020:own");
            if (Collision)
                CreateTree("d", "link\\=2018; link\\c=2020:c");
            if (!MakeLink(L"/c mklink /j s\\link kept", "s\\link"))
                return;
            Result = RunCopy(Arguments[Index]);
            ok(!(Result & 8) == !Collision, "%ls, collision %lu: returned %ld\n", Arguments[Index], Collision, Result);
            ok(IsThere(Collision ? "s\\link" : "d\\link", TRUE), "%ls, collision %lu: the link is gone\n", Arguments[Index], Collision);
            ok(Collision || !IsThere("s\\link", FALSE), "%ls: the link was not moved\n", Arguments[Index]);
            ok(!Collision || IsThere("d\\link\\c", FALSE), "%ls: the folder in the way is changed\n", Arguments[Index]);
            ok(Holds(Collision ? "s\\link\\a" : "d\\link\\a", "a"), "%ls, collision %lu: it leads elsewhere\n", Arguments[Index], Collision);
            ok(!Collision || !IsThere("d\\link", TRUE), "%ls: the folder in the way is a link\n", Arguments[Index]);
            ok(Holds("d\\own", "own") && !IsThere("s\\own", FALSE), "%ls, collision %lu: the file was not moved\n", Arguments[Index], Collision);
            ok(Holds("kept\\a", "a"), "%ls, collision %lu: the file behind it is gone\n", Arguments[Index], Collision);
        }
    }
}

/* The destination has a link where the source has a folder */
static VOID
TestPurgeBehindLink(VOID)
{
    static const PCWSTR Arguments[] = { L"s d /MIR" LIST, L"s d /MIR /MT:2" LIST, L"s d /E /PURGE" LIST };
    DWORD Result;
    ULONG Index;

    for (Index = 0; Index < ARRAYSIZE(Arguments); ++Index)
    {
        ClearRoot();
        CreateTree("kept", "deep\\=2018; deep\\b=2020:b; a=2020:a; mixed\\=2018; mixed\\c=2020:c; turned=2020:t");
        CreateTree("s", "sub\\=2018; sub\\new=2020:new; sub\\mixed=2020:m; sub\\turned\\=2018");
        CreateTree("d", "extra=2020:e");
        if (!MakeLink(L"/c mklink /j d\\sub kept", "d\\sub"))
            return;
        Result = RunCopy(Arguments[Index]);
        ok((Result & 11) == 3, "%ls returned %ld\n", Arguments[Index], Result);
        ok(IsThere("d\\sub", TRUE) && Holds("kept\\new", "new"), "%ls: not copied through the link\n", Arguments[Index]);
        ok(!IsThere("d\\extra", FALSE), "%ls: the extra file is still there\n", Arguments[Index]);
        ok(IsThere("kept\\a", FALSE) && IsThere("kept\\deep\\b", FALSE), "%ls: purged behind the link\n", Arguments[Index]);
        ok(IsThere("kept\\mixed\\c", FALSE), "%ls: a folder behind the link made room for a file\n", Arguments[Index]);
        ok(!strncmp(ReadTree("kept"), "a=2020:a; ", 10) && strstr(Tree, "turned=2020:t"), "%ls: '%s' is left\n", Arguments[Index], Tree);
    }
}

/* The user named the link, so what it leads to is the destination */
static VOID
TestPurgeNamedLink(VOID)
{
    DWORD Result;

    ClearRoot();
    CreateTree("kept", "extra=2020:e");
    CreateTree("s", "own=2020:own");
    if (!MakeLink(L"/c mklink /j link kept", "link"))
        return;
    Result = RunCopy(L"s link /E /PURGE" LIST);
    ok(Result == 3, "got %ld\n", Result);
    ok(IsThere("link", TRUE), "the link is gone\n");
    ok(Holds("kept\\own", "own") && !IsThere("kept\\extra", FALSE), "'%s' is left\n", ReadTree("kept"));
}

/* Files without their contents are no copies */
static VOID
TestMoveCreate(VOID)
{
    DWORD Result;

    ClearRoot();
    CreateTree("kept", "b=2020:b");
    CreateTree("s", "a=2020:a; empty\\=2018");
    if (!MakeLink(L"/c mklink /j s\\link kept", "s\\link"))
        return;
    Result = RunCopy(L"s d /E /MOVE /CREATE /SJ" LIST);
    ok(Result == 1, "got %ld\n", Result);
    ok(Holds("d\\a", "") && IsThere("d\\a", FALSE) && IsThere("d\\empty", FALSE), "the files were not created\n");
    ok(Holds("d\\link\\b", "b") && IsThere("d\\link", TRUE), "the link was not copied\n");
    ok(Holds("s\\a", "a") && IsThere("s\\empty", FALSE), "the source is '%s'\n", ReadTree("s"));
    ok(Holds("s\\link\\b", "b") && IsThere("s\\link", TRUE), "the link is gone\n");
}

/* The destination is the source under another name */
static VOID
TestSamePlace(VOID)
{
    static const PCWSTR Arguments[] =
    {
        L"s d /E /MOVE /SJ /R:0" LIST, L"s d /E /MOVE /SJ /MT:2 /R:0" LIST, L"s d /S /MOV /IS /R:0" LIST, L"s d /E /IS /SJ /R:0" LIST,
    };
    static const PCWSTR SameName[] = { L"s s /E /MOVE /IS /SJ" LIST, L"s S /E /MOVE /IS /SJ /MT:2" LIST };
    WCHAR Path[MAX_PATH];
    DWORD Result;
    ULONG Index;

    for (Index = 0; Index < ARRAYSIZE(Arguments); ++Index)
    {
        ClearRoot();
        CreateTree("kept", "a=2020:a");
        CreateTree("s", "own=2020:own");
        if (!MakeLink(L"/c mklink /j s\\link kept", "s\\link") || !MakeLink(L"/c mklink /j d s", "d"))
            return;
        Result = RunCopy(Arguments[Index]);
        ok(Result == 16, "%ls returned %ld\n", Arguments[Index], Result);
        ok(Holds("s\\own", "own"), "%ls: the file is gone\n", Arguments[Index]);
        ok(IsThere("s\\link", TRUE) && Holds("s\\link\\a", "a"), "%ls: the link is gone\n", Arguments[Index]);
        ok(IsThere("d", TRUE) && IsClean("s\\*.new"), "%ls: the destination is changed\n", Arguments[Index]);

        ClearRoot();
        CreateTree("kept", "a=2020:a");
        CreateTree("s", "sub\\=2018; sub\\own=2020:own; top=2020:top");
        CreateTree("d", "");
        if (!MakeLink(L"/c mklink /j s\\sub\\link kept", "s\\sub\\link") || !MakeLink(L"/c mklink /j d\\sub s\\sub", "d\\sub"))
            return;
        Result = RunCopy(Arguments[Index]);
        ok(Result == 9, "below, %ls returned %ld\n", Arguments[Index], Result);
        ok(Holds("d\\top", "top"), "below, %ls: the other file was not copied\n", Arguments[Index]);
        ok(Holds("s\\sub\\own", "own"), "below, %ls: the file is gone\n", Arguments[Index]);
        ok(IsThere("s\\sub\\link", TRUE) && Holds("s\\sub\\link\\a", "a"), "below, %ls: the link is gone\n", Arguments[Index]);
        ok(IsThere("d\\sub", TRUE) && IsClean("s\\sub\\*.new"), "below, %ls: the destination is changed\n", Arguments[Index]);
    }

    ClearRoot();
    CreateTree("s", "a=2020:a");
    CreateTree("d", "");
    if (MakeLink(L"/c mklink d\\a ..\\s\\a", "d\\a"))
    {
        Result = RunCopy(L"s d /MOV /IS" LIST);
        ok(Result == 8, "got %ld\n", Result);
        ok(Holds("s\\a", "a"), "the file was copied onto itself\n");
        ok(IsThere("d\\a", TRUE), "the link is gone\n");
        RootPath(Path, "d\\a");
        ok(DeleteFileW(Path), "got %lu\n", GetLastError());
    }

    /* This is used to remove empty folders */
    ClearRoot();
    CreateTree("s", "a=2020:a; empty\\=2018");
    Result = RunCopy(L"s s /S /MOVE" LIST);
    ok(Result == 0, "got %ld\n", Result);
    ok(!strcmp(ReadTree("s"), "a=2020:a"), "'%s' is left\n", Tree);
    for (Index = 0; Index < ARRAYSIZE(SameName); ++Index)
    {
        ClearRoot();
        CreateTree("kept", "b=2020:b");
        CreateTree("s", "a=2020:a; empty\\=2018");
        if (!MakeLink(L"/c mklink /j s\\link kept", "s\\link"))
            return;
        Result = RunCopy(SameName[Index]);
        ok(Result == 8, "%ls returned %ld\n", SameName[Index], Result);
        ok(Holds("s\\a", "a"), "%ls: the file was copied onto itself\n", SameName[Index]);
        ok(IsThere("s\\link", TRUE) && Holds("s\\link\\b", "b") && Holds("kept\\b", "b"), "%ls: the link is gone\n", SameName[Index]);
        ok(IsClean("s\\*.new") && IsClean("s\\*.old"), "%ls: a part is left\n", SameName[Index]);
    }
    ClearRoot();
    CreateTree("s", "a=2020:a");
    if (MakeLink(L"/c mklink s\\link a", "s\\link"))
    {
        Result = RunCopy(L"s s /MOV /SL /IS" LIST);
        ok(Result == 8, "got %ld\n", Result);
        ok(Holds("s\\a", "a") && IsThere("s\\link", TRUE) && Holds("s\\link", "a"), "the link was replaced with itself\n");
        RootPath(Path, "s\\link");
        ok(DeleteFileW(Path), "got %lu\n", GetLastError());
    }
}

/* A link in the source leads back to the source, or to the folder with the source and the destination */
static VOID
TestBack(VOID)
{
    static const PCWSTR Arguments[] = { L"s d /E /R:0" LIST, L"s d /E /MT:2 /R:0" LIST, L"s d /E /MOVE /R:0" LIST, L"s d /E /MOVE /MT:2 /R:0" LIST };
    DWORD Result;
    ULONG Index, Up;

    for (Index = 0; Index < ARRAYSIZE(Arguments); ++Index)
    {
        for (Up = 0; Up < 2; ++Up)
        {
            ClearRoot();
            CreateTree("s", "own=2020:own");
            if (!MakeLink(Up ? L"/c mklink /j s\\back ." : L"/c mklink /j s\\back s", "s\\back"))
                return;
            Result = RunCopy(Arguments[Index]);
            ok(Result == 9, "%ls, up %lu: returned %ld\n", Arguments[Index], Up, Result);
            ok(Holds("d\\own", "own"), "%ls, up %lu: the file was not copied\n", Arguments[Index], Up);
            ok(IsThere("s\\own", FALSE) == (Index < 2), "%ls, up %lu: the source is wrong\n", Arguments[Index], Up);
            ok(IsThere("s\\back", TRUE), "%ls, up %lu: the link is gone\n", Arguments[Index], Up);
            ok(!IsThere(Up ? "d\\back\\s" : "d\\back", FALSE) && !IsThere("d\\back\\d", FALSE), "%ls, up %lu: it went round\n", Arguments[Index], Up);
        }
    }
}

/* The copy succeeds, but the source cannot be removed: both stay, and the next run ends the move */
static VOID
TestRemovalDenied(VOID)
{
    static const PCWSTR Arguments[] = { L"s d /E /MOVE /SJ /IS /R:0" LIST, L"s d /E /MOVE /SJ /IS /MT:2 /R:0" LIST };
    HANDLE File, Link;
    DWORD Result;
    ULONG Index;

    for (Index = 0; Index < ARRAYSIZE(Arguments); ++Index)
    {
        ClearRoot();
        CreateTree("kept", "a=2020:a");
        CreateTree("s", "own=2020:own");
        if (!MakeLink(L"/c mklink /j s\\link kept", "s\\link"))
            return;
        File = KeepFile("s\\own");
        Link = KeepFile("s\\link");
        Result = RunCopy(Arguments[Index]);
        CloseHandle(File);
        CloseHandle(Link);
        ok((Result & 24) == 8, "%ls returned %ld\n", Arguments[Index], Result);
        ok(Holds("s\\own", "own") && Holds("d\\own", "own"), "%ls: a file is gone\n", Arguments[Index]);
        ok(IsThere("s\\link", TRUE) && Holds("s\\link\\a", "a"), "%ls: the link is gone\n", Arguments[Index]);
        ok(IsThere("d\\link", TRUE) && Holds("d\\link\\a", "a"), "%ls: the copy is gone\n", Arguments[Index]);

        Result = RunCopy(Arguments[Index]);
        ok(Result == 1, "again, %ls returned %ld\n", Arguments[Index], Result);
        ok(!IsThere("s", FALSE), "again, %ls: the source is still there\n", Arguments[Index]);
        ok(Holds("d\\own", "own"), "again, %ls: the file is gone\n", Arguments[Index]);
        ok(IsThere("d\\link", TRUE) && Holds("d\\link\\a", "a") && Holds("kept\\a", "a"), "again, %ls: the link is gone\n", Arguments[Index]);
        ok(IsClean("d\\*.new"), "again, %ls: a part is left\n", Arguments[Index]);
    }
}

static VOID SetDacl(PCSTR Name, PCWSTR Text);

/* With these a folder can be changed in spite of its permissions. They do not come back, so this is for the end */
static BOOL
DropBackupRights(VOID)
{
    static const PCWSTR Names[] = { L"SeBackupPrivilege", L"SeRestorePrivilege" };
    TOKEN_PRIVILEGES Privileges = { 1 };
    HANDLE Token;
    ULONG Index;
    BOOL Result = TRUE;

    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES, &Token))
        return FALSE;
    Privileges.Privileges[0].Attributes = SE_PRIVILEGE_REMOVED;
    for (Index = 0; Index < ARRAYSIZE(Names); ++Index)
    {
        Result = Result && LookupPrivilegeValueW(NULL, Names[Index], &Privileges.Privileges[0].Luid) &&
                 AdjustTokenPrivileges(Token, FALSE, &Privileges, 0, NULL, NULL);
    }
    CloseHandle(Token);
    return Result;
}

/* The shared helper only removes links to folders */
static VOID
DeleteLinks(PCWSTR Folder)
{
    WCHAR Path[MAX_PATH];
    WIN32_FIND_DATAW Found;
    HANDLE Find;

    _snwprintf(Path, ARRAYSIZE(Path), L"%ls\\f*", Folder);
    Find = FindFirstFileW(Path, &Found);
    if (Find == INVALID_HANDLE_VALUE)
        return;
    do
    {
        _snwprintf(Path, ARRAYSIZE(Path), L"%ls\\%ls", Folder, Found.cFileName);
        DeleteFileW(Path);
    } while (FindNextFileW(Find, &Found));
    FindClose(Find);
}

/* The destination has another link of that name. Denied 1: it cannot be renamed. Denied 2: the new one cannot be renamed */
static VOID
TestReplaceLink(ULONG Denied)
{
    static const PCWSTR Arguments[] = { L"s d /E /MOVE /SJ /R:0" LIST, L"s d /E /MOVE /SJ /MT:2 /R:0" LIST };
    HANDLE Link = INVALID_HANDLE_VALUE;
    ULONG Index;
    DWORD Result;

    for (Index = 0; Index < ARRAYSIZE(Arguments); ++Index)
    {
        ClearRoot();
        CreateTree("kept", "a=2020:a");
        CreateTree("far", "b=2020:b");
        CreateTree("s", "");
        CreateTree("d", "");
        if (!MakeLink(L"/c mklink /j s\\link kept", "s\\link") || !MakeLink(L"/c mklink /j d\\link far", "d\\link"))
            return;
        if (Denied == 1)
            Link = KeepFile("d\\link");
        if (Denied == 2)
            SetDacl("d", L"D:P(D;;0x40;;;WD)(D;OICIIO;SD;;;WD)(A;OICI;FA;;;WD)");
        Result = RunCopy(Arguments[Index]);
        if (Denied == 1)
            CloseHandle(Link);
        if (Denied == 2)
            SetDacl("d", L"D:(A;OICI;FA;;;WD)");
        ok(Result == (Denied ? 8 : 0), "%ls, denied %lu: returned %ld\n", Arguments[Index], Denied, Result);
        ok(IsThere("d\\link", TRUE) && Holds(Denied ? "d\\link\\b" : "d\\link\\a", Denied ? "b" : "a"),
           "%ls, denied %lu: the destination is wrong\n", Arguments[Index], Denied);
        ok(IsThere("s\\link", TRUE) == (Denied != 0), "%ls, denied %lu: the source is wrong\n", Arguments[Index], Denied);
        ok(Holds("kept\\a", "a") && Holds("far\\b", "b"), "%ls, denied %lu: a file behind a link is gone\n", Arguments[Index], Denied);
        ok(IsClean("d\\*.old"), "%ls, denied %lu: the old link has another name\n", Arguments[Index], Denied);
        ok(IsClean("d\\*.new") == (Denied != 2), "%ls, denied %lu: the new link is wrong\n", Arguments[Index], Denied);
    }
}

/* A link to a file replaces an ordinary file */
static VOID
TestReplaceFile(ULONG Denied)
{
    HANDLE Lock = INVALID_HANDLE_VALUE;
    WCHAR Path[MAX_PATH];
    DWORD Result;

    ClearRoot();
    CreateTree("kept", "a=2020:a");
    CreateTree("s", "");
    CreateTree("d", "f=2019:old");
    if (!MakeLink(L"/c mklink s\\f ..\\kept\\a", "s\\f"))
        return;
    if (Denied == 1)
        Lock = KeepFile("d\\f");
    if (Denied == 2)
        SetDacl("d", L"D:P(D;;0x40;;;WD)(D;OICIIO;SD;;;WD)(A;OICI;FA;;;WD)");
    Result = RunCopy(L"s d /MOV /SL /IS /R:0" LIST);
    if (Denied == 1)
        CloseHandle(Lock);
    if (Denied == 2)
        SetDacl("d", L"D:(A;OICI;FA;;;WD)");
    ok(Result == (Denied ? 8 : 1), "denied %lu: got %ld\n", Denied, Result);
    ok(IsThere("d\\f", TRUE) == !Denied && Holds("d\\f", Denied ? "old" : "a"), "denied %lu: the destination is wrong\n", Denied);
    ok(IsThere("s\\f", TRUE) == (Denied != 0), "denied %lu: the source is wrong\n", Denied);
    ok(Holds("kept\\a", "a"), "denied %lu: the file behind the link is changed\n", Denied);
    ok(IsClean("d\\*.old"), "denied %lu: the old file has another name\n", Denied);
    RootPath(Path, "s\\f");
    DeleteFileW(Path);
    RootPath(Path, "d");
    DeleteLinks(Path);
}

static BOOL
WriteStream(PCSTR Name, PCSTR Text)
{
    WCHAR Path[MAX_PATH];
    HANDLE File;
    DWORD Size;
    BOOL Result;

    RootPath(Path, Name);
    File = CreateFileW(Path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (File == INVALID_HANDLE_VALUE)
        return FALSE;
    Result = WriteFile(File, Text, (DWORD)strlen(Text), &Size, NULL);
    CloseHandle(File);
    return Result;
}

static VOID
HideIds(PCWSTR Level)
{
    ok(SetEnvironmentVariableW(L"LIBERNT_ROBOCOPY_HIDE_IDS", Level), "got %lu\n", GetLastError());
}

static VOID
CheckNoParts(PCWSTR Arguments, PCWSTR Level)
{
    ok(IsClean("s\\*.new") && IsClean("s\\*.old") && IsClean("d\\*.new") && IsClean("d\\*.old"), "%ls, %ls: a part is left\n", Arguments, Level);
}

/* Without file ids two names of one file look like two files. Level 3 also leaves out the check before the replacement */
static VOID
TestAliasWithoutIds(VOID)
{
    static const PCWSTR Arguments[] =
    {
        L"s d /E /IS /R:0" LIST, L"s d /MOV /IS /R:0" LIST, L"s d /E /MOVE /IS /SJ /R:0" LIST,
        L"s d /E /MOVE /IS /SJ /MT:2 /R:0" LIST, L"s d /MOV /IS /Z /R:0" LIST,
    };
    static const PCWSTR Levels[] = { L"2", L"3" };
    DWORD Result;
    ULONG Index, Level;

    for (Index = 0; Index < ARRAYSIZE(Arguments); ++Index)
    {
        for (Level = 0; Level < ARRAYSIZE(Levels); ++Level)
        {
            BOOL Move = Index != 0, Late = Level == 1, Stream;

            ClearRoot();
            CreateTree("kept", "a=2020:a");
            CreateTree("s", "own=2020:own; ro=2020:ro:r");
            if (!MakeLink(L"/c mklink /j s\\link kept", "s\\link") || !MakeLink(L"/c mklink /j d s", "d"))
                return;
            Stream = WriteStream("s:more", "stream");
            HideIds(Levels[Level]);
            Result = RunCopy(Arguments[Index]);
            HideIds(NULL);
            if (Stream)
                ok(Holds("s:more", "stream"), "%ls, %ls: the stream of the folder is gone\n", Arguments[Index], Levels[Level]);
            if (Move || !Late)
                ok((Result & 24) == 8, "%ls, %ls: returned %ld\n", Arguments[Index], Levels[Level], Result);
            ok(Holds("s\\own", "own") && Holds("s\\ro", "ro"), "%ls, %ls: a file is gone\n", Arguments[Index], Levels[Level]);
            ok(IsThere("s\\link", TRUE) && Holds("s\\link\\a", "a") && Holds("kept\\a", "a"), "%ls, %ls: the link is gone\n", Arguments[Index], Levels[Level]);
            CheckNoParts(Arguments[Index], Levels[Level]);
        }
    }
}

/* Two hard links are one file, but when one name gets a new file the other one can go */
static VOID
TestHardLinkWithoutIds(VOID)
{
    static const PCWSTR Arguments[] = { L"s d /IS /R:0" LIST, L"s d /MOV /IS /R:0" LIST, L"s d /MOV /IS /MT:2 /R:0" LIST };
    static const PCWSTR Levels[] = { L"1", L"2" };
    WCHAR Path[MAX_PATH], Link[MAX_PATH];
    BY_HANDLE_FILE_INFORMATION Info;
    ULONG Index, Level;
    HANDLE File;
    DWORD Result;

    for (Index = 0; Index < ARRAYSIZE(Arguments); ++Index)
    {
        for (Level = 0; Level < ARRAYSIZE(Levels); ++Level)
        {
            ClearRoot();
            CreateTree("s", "a=2020:a:r");
            CreateTree("d", "");
            RootPath(Path, "s\\a");
            RootPath(Link, "d\\a");
            if (!CreateHardLinkW(Link, Path, NULL))
            {
                skip("no hard links: %lu\n", GetLastError());
                return;
            }
            HideIds(Levels[Level]);
            Result = RunCopy(Arguments[Index]);
            HideIds(NULL);
            ok(Result == 1, "%ls, %ls: returned %ld\n", Arguments[Index], Levels[Level], Result);
            ok(Holds("d\\a", "a"), "%ls, %ls: the destination is wrong\n", Arguments[Index], Levels[Level]);
            ok(IsThere("s\\a", FALSE) == !Index && (Index || Holds("s\\a", "a")), "%ls, %ls: the source is wrong\n", Arguments[Index], Levels[Level]);
            if (!Index)
                ok(GetFileAttributesW(Path) & FILE_ATTRIBUTE_READONLY, "%ls: the source is not read-only now\n", Levels[Level]);
            ok(GetFileAttributesW(Link) & FILE_ATTRIBUTE_READONLY, "%ls, %ls: the copy is not read-only\n", Arguments[Index], Levels[Level]);
            File = CreateFileW(Link, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
            ok(GetFileInformationByHandle(File, &Info) && Info.nNumberOfLinks == 1, "%ls, %ls: it is still the same file\n", Arguments[Index], Levels[Level]);
            CloseHandle(File);
            CheckNoParts(Arguments[Index], Levels[Level]);
        }
    }
}

/* Ordinary copies must work, and when the old file cannot be replaced it stays as it was */
static VOID
TestReplaceWithoutIds(BOOL Locked)
{
    static const PCWSTR Arguments[] =
    {
        L"s d /E /R:0" LIST, L"s d /E /MOVE /R:0" LIST, L"s d /E /MOVE /MT:2 /R:0" LIST, L"s d /E /MOVE /Z /R:0" LIST, L"s d /E /MOVE /J /R:0" LIST,
    };
    HANDLE Lock = INVALID_HANDLE_VALUE;
    DWORD Result;
    ULONG Index;
    BOOL Stream;

    for (Index = 0; Index < ARRAYSIZE(Arguments); ++Index)
    {
        ClearRoot();
        CreateTree("s", "a=2021:longer; b=2021:b; empty=2021; new=2021:new");
        CreateTree("d", "a=2019:old; b=2019:older:rh; empty=2019:full");
        Stream = WriteStream("s:more", "new") && WriteStream("d:more", "older");
        if (Locked)
            Lock = KeepFile("d\\a");
        HideIds(L"2");
        Result = RunCopy(Arguments[Index]);
        HideIds(NULL);
        if (Locked)
            CloseHandle(Lock);
        ok(Result == (Locked ? 9 : 1), "%ls, locked %d: returned %ld\n", Arguments[Index], Locked, Result);
        ok(Holds("d\\a", Locked ? "old" : "longer"), "%ls, locked %d: a is wrong\n", Arguments[Index], Locked);
        if (Stream)
            ok(Holds("d:more", "new"), "%ls, locked %d: the stream of the folder is wrong\n", Arguments[Index], Locked);
        ok(Holds("d\\b", "b") && Holds("d\\empty", "") && Holds("d\\new", "new"), "%ls, locked %d: a copy is wrong\n", Arguments[Index], Locked);
        ok(IsThere("s\\a", FALSE) == (!Index || Locked), "%ls, locked %d: the source of a is wrong\n", Arguments[Index], Locked);
        ok(IsThere("s\\b", FALSE) == !Index && IsThere("s\\new", FALSE) == !Index, "%ls, locked %d: a source is wrong\n", Arguments[Index], Locked);
        CheckNoParts(Arguments[Index], Locked ? L"locked" : L"free");
    }
}

/* The copy goes into the file behind a link at the destination, and a link replaces another one */
static VOID
TestLinksWithoutIds(VOID)
{
    WCHAR Path[MAX_PATH];
    DWORD Result;

    ClearRoot();
    CreateTree("far", "x=2019:old");
    CreateTree("s", "f=2021:new");
    CreateTree("d", "");
    if (MakeLink(L"/c mklink d\\f ..\\far\\x", "d\\f"))
    {
        HideIds(L"2");
        Result = RunCopy(L"s d /MOV /R:0" LIST);
        HideIds(NULL);
        ok(Result == 1, "got %ld\n", Result);
        ok(IsThere("d\\f", TRUE) && Holds("far\\x", "new"), "the file behind the link is wrong\n");
        ok(!IsThere("s\\f", FALSE), "the source is still there\n");
        ok(IsClean("far\\*.new"), "a part is left\n");
        CheckNoParts(L"/MOV", L"2");
        RootPath(Path, "d\\f");
        ok(DeleteFileW(Path), "got %lu\n", GetLastError());
    }

    ClearRoot();
    CreateTree("kept", "a=2020:a");
    CreateTree("far", "b=2020:b");
    CreateTree("s", "");
    CreateTree("d", "");
    if (!MakeLink(L"/c mklink /j s\\link kept", "s\\link") || !MakeLink(L"/c mklink /j d\\link far", "d\\link"))
        return;
    HideIds(L"2");
    Result = RunCopy(L"s d /E /MOVE /SJ /R:0" LIST);
    HideIds(NULL);
    ok(Result == 0, "got %ld\n", Result);
    ok(IsThere("d\\link", TRUE) && Holds("d\\link\\a", "a") && Holds("far\\b", "b"), "the link was not replaced\n");
    ok(!IsThere("s\\link", FALSE), "the source is still there\n");
    CheckNoParts(L"/SJ", L"2");
}

static VOID
TestLockedFile(VOID)
{
    WCHAR Path[MAX_PATH];
    HANDLE Lock;
    DWORD Result;

    ClearRoot();
    CreateTree("s", "a=2020:a; b=2020:b");
    RootPath(Path, "s\\a");
    Lock = CreateFileW(Path, GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
    ok(Lock != INVALID_HANDLE_VALUE, "got %lu\n", GetLastError());
    Result = RunCopy(L"s d /R:1 /W:0" LIST);
    CloseHandle(Lock);
    ok(Result == 9, "got %ld\n", Result);
    ok(!strcmp(ReadTree("d"), "b=2020:b"), "the destination is '%s'\n", Tree);
    if (IsEnglish())
    {
        ok(!strcmp(Output,
                   "\r\n\t  New Dir          2\tR:\\s\\\r\n\t    New File  \t\t       1\ta\r\n"
                   "T ERROR 32 (0x00000020) Copying File R:\\s\\a\r\n"
                   "The process cannot access the file because it is being used by another process.\r\n"
                   "Waiting 0 seconds... Retrying...\r\n\t    New File  \t\t       1\ta\r\n"
                   "T ERROR 32 (0x00000020) Copying File R:\\s\\a\r\n"
                   "The process cannot access the file because it is being used by another process.\r\n\r\n"
                   "ERROR: RETRY LIMIT EXCEEDED.\r\n\r\n\t    New File  \t\t       1\tb\r\n"),
           "wrote '%s'\n", Output);
    }
}

static VOID
TestJobFile(VOID)
{
    WCHAR Path[MAX_PATH];
    DWORD Result;

    ClearRoot();
    CreateTree("s", SMALL);
    Result = RunCopy(L"s d *.txt /S /XF c* /XD deep /MAX:100 /R:3 /SAVE:job /QUIT");
    ok(Result == 0, "got %ld\n", Result);
    RootPath(Path, "job.rcj");
    ok(GetFileAttributesW(Path) != INVALID_FILE_ATTRIBUTES, "got %lu\n", GetLastError());
    ok(!strcmp(ReadTree("d"), "gone"), "the destination is '%s'\n", Tree);
    Result = RunCopy(L"/JOB:job" LIST);
    ok(Result == 1, "got %ld\n", Result);
    ok(!strcmp(ReadTree("d"), "a.txt=2020:aaaaa"), "the destination is '%s'\n", Tree);
    Result = RunCopy(L"/JOB:none" LIST);
    ok(Result == 16, "got %ld\n", Result);
    CreateTestFile(Root, L"bad.rcj", "/S\r\n:: a comment\r\n/BOGUS\r\n");
    Result = RunCopy(L"s d /JOB:bad" LIST);
    ok(Result == 16, "got %ld\n", Result);
    if (IsEnglish())
        ok(strstr(Output, "ERROR : Invalid Job File, Line #3 :\"/BOGUS\"") != NULL, "wrote '%s'\n", Output);
}

static VOID
TestLog(VOID)
{
    static CHAR Data[4096];
    WCHAR Path[MAX_PATH];
    DWORD Result, Size = 0;
    HANDLE File;

    ClearRoot();
    CreateTree("s", "a=2020:a");
    CreateTestFile(Root, L"log", "before\r\n");
    Result = RunCopy(L"s d /LOG+:log" LIST);
    ok(Result == 1, "got %ld\n", Result);
    RootPath(Path, "log");
    File = CreateFileW(Path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    ReadFile(File, Data, sizeof(Data) - 1, &Size, NULL);
    CloseHandle(File);
    Data[Size] = 0;
    ok(!strncmp(Data, "before\r\n", 8) && strstr(Data, "\ta\r\n"), "the log is '%s'\n", Data);
    Result = RunCopy(L"s d /IS /UNILOG:log" LIST);
    ok(Result == 1, "got %ld\n", Result);
    File = CreateFileW(Path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    ReadFile(File, Data, sizeof(Data) - 2, &Size, NULL);
    CloseHandle(File);
    Data[Size] = Data[Size + 1] = 0;
    ok(*(PWSTR)Data == 0xFEFF && wcsstr((PWSTR)Data, L"\ta\r\n"), "the log has %lu bytes\n", Size);
}

static VOID
SetDacl(PCSTR Name, PCWSTR Text)
{
    PSECURITY_DESCRIPTOR Descriptor = NULL;
    WCHAR Path[MAX_PATH];

    RootPath(Path, Name);
    ok(ConvertStringSecurityDescriptorToSecurityDescriptorW(Text, SDDL_REVISION_1, &Descriptor, NULL), "got %lu\n", GetLastError());
    ok(SetFileSecurityW(Path, DACL_SECURITY_INFORMATION, Descriptor), "'%ls': got %lu\n", Path, GetLastError());
    LocalFree(Descriptor);
}

static BOOL
HasDacl(PCSTR Name, PCWSTR Expected)
{
    BYTE Descriptor[1024];
    WCHAR Path[MAX_PATH];
    PWSTR Text = NULL;
    BOOL Same;
    DWORD Size;

    RootPath(Path, Name);
    if (!GetFileSecurityW(Path, DACL_SECURITY_INFORMATION, Descriptor, sizeof(Descriptor), &Size) ||
        !ConvertSecurityDescriptorToStringSecurityDescriptorW(Descriptor, SDDL_REVISION_1, DACL_SECURITY_INFORMATION, &Text, NULL))
    {
        return FALSE;
    }
    Same = !wcscmp(Text, Expected);
    LocalFree(Text);
    return Same;
}

static VOID
TestSecurity(VOID)
{
    static const WCHAR Closed[] = L"D:P(A;;FA;;;BA)(A;;FR;;;WD)";
    DWORD Result;

    ClearRoot();
    CreateTree("s", "a=2020:a; sub\\=2018");
    SetDacl("s\\a", Closed);
    SetDacl("s\\sub", Closed);
    Result = RunCopy(L"s d /E" QUIET);
    ok(Result == 1, "got %ld\n", Result);
    ok(!HasDacl("d\\a", Closed), "the permissions of the file were copied\n");
    Result = RunCopy(L"s e /E /SEC" QUIET);
    ok(Result == 1, "got %ld\n", Result);
    ok(HasDacl("e\\a", Closed), "the permissions of the file were not copied\n");
    ok(HasDacl("e\\sub", Closed), "the permissions of the folder were not copied\n");

    SetDacl("s\\a", L"D:P(D;;FR;;;WD)(A;;WDRC;;;WD)");
    Result = RunCopy(L"s f /R:0" QUIET);
    ok(Result == 8, "got %ld\n", Result);
    ok(!strcmp(ReadTree("f"), ""), "the destination is '%s'\n", Tree);
    Result = RunCopy(L"s g /R:0 /B" QUIET);
    ok(Result == 1, "got %ld\n", Result);
    ok(!strcmp(ReadTree("g"), "a=2020:a:a"), "the destination is '%s'\n", Tree);
    SetDacl("s\\a", L"D:(A;;FA;;;WD)");
}

static VOID
TestThreads(VOID)
{
    CHAR Name[32];
    WCHAR Path[MAX_PATH];
    ULONG Index, Missing = 0;
    DWORD Result;

    ClearRoot();
    CreateTree("s", "");
    for (Index = 0; Index < 200; ++Index)
    {
        _snprintf(Name, sizeof(Name), "s\\f%03lu", Index);
        _snwprintf(Path, ARRAYSIZE(Path), L"%hs", Name);
        CreateTestFile(Root, Path, Name);
    }
    Result = RunCopy(L"s d /MT:8" QUIET);
    ok(Result == 1, "got %ld\n", Result);
    for (Index = 0; Index < 200; ++Index)
    {
        _snprintf(Name, sizeof(Name), "d\\f%03lu", Index);
        RootPath(Path, Name);
        Missing += GetFileAttributesW(Path) == INVALID_FILE_ATTRIBUTES;
    }
    ok(!Missing, "%lu files were not copied\n", Missing);
}

static VOID
TestLongPath(VOID)
{
    WCHAR Path[1024];
    ULONG Index, Length;
    HANDLE File;
    DWORD Result;

    ClearRoot();
    for (Index = 0; Index < 2; ++Index)
    {
        Length = _snwprintf(Path, ARRAYSIZE(Path), L"\\\\?\\%ls\\%ls", Root, Index ? L"d" : L"s");
        while (Length < 400)
        {
            if (!Index)
                CreateDirectoryW(Path, NULL);
            Length += _snwprintf(Path + Length, ARRAYSIZE(Path) - Length, L"\\%050u", 0);
        }
        if (!Index)
        {
            ok(CreateDirectoryW(Path, NULL), "got %lu\n", GetLastError());
            Result = RunCopy(L"s d /E" QUIET);
            ok(Result == 0, "got %ld\n", Result);
        }
    }
    File = CreateFileW(Path, FILE_READ_ATTRIBUTES, 0, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    ok(File != INVALID_HANDLE_VALUE, "got %lu\n", GetLastError());
    CloseHandle(File);
    RunCopy(L"none s /MIR" QUIET);
    ok(CreateDirectoryW(L"none", NULL), "got %lu\n", GetLastError());
    Result = RunCopy(L"none s /MIR" QUIET);
    ok(Result == 2, "got %ld\n", Result);
    Result = RunCopy(L"none d /MIR" QUIET);
    ok(Result == 2, "got %ld\n", Result);
    ok(!strcmp(ReadTree("s"), "") && !strcmp(ReadTree("d"), ""), "a long path was left\n");
}

START_TEST(robocopy)
{
    ULONG Denied;

    if (!CreateTestFolder(Root))
    {
        skip("no test folder\n");
        return;
    }
    WideCharToMultiByte(CP_OEMCP, 0, Root, -1, RootText, sizeof(RootText), NULL, NULL);
    EnterTestFolder(Root);
    TestCopies();
    TestMoveJunction();
    TestMoveJunctionRoot();
    TestMoveNestedLink();
    TestMoveLink();
    TestPurgeBehindLink();
    TestPurgeNamedLink();
    TestSamePlace();
    TestAliasWithoutIds();
    TestHardLinkWithoutIds();
    TestReplaceWithoutIds(FALSE);
    TestReplaceWithoutIds(TRUE);
    TestLinksWithoutIds();
    TestBack();
    TestRemovalDenied();
    TestMoveCreate();
    TestLockedFile();
    TestJobFile();
    TestLog();
    TestSecurity();
    TestThreads();
    TestLongPath();
    for (Denied = 0; Denied < 3; ++Denied)
    {
        if (Denied == 2 && !DropBackupRights())
        {
            skip("the backup rights cannot be dropped: %lu\n", GetLastError());
            break;
        }
        TestReplaceLink(Denied);
        TestReplaceFile(Denied);
    }
    LeaveTestFolder();
    DeleteTestFolder(Root);
}
