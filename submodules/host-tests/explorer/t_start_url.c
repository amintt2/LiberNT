/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Verify which internet shortcuts Start may remember as programs
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdio.h>
#include <string.h>

typedef int BOOL;
typedef unsigned int UINT;
typedef char CHAR;
typedef unsigned char UCHAR;
#define TRUE 1
#define FALSE 0

#include "base/shell/explorer/starturl.h"

#define SECTION "[InternetShortcut]\r\n"

static const struct { const char *Text; BOOL Program; } Files[] = {
    { SECTION "URL=https://libernt.com/\r\n", TRUE },
    { SECTION "URL=steam://rungameid/440", TRUE },
    { "[internetshortcut]\nurl = \"https://libernt.com/\" \n", TRUE },
    { "; note\r\n[Other]\r\nURL=https://a.b/\r\n" SECTION "IconFile=C:\\a.ico\r\nURL='https://a.b/'\r\n", TRUE },
    { SECTION "URL=url:https://a.b/\r\n", TRUE },
    { SECTION "URL=file:///C:/Docs/letter.txt\r\n", FALSE },
    { SECTION "URL=\"file:///C:/Docs/letter.txt\"\r\n", FALSE },
    { SECTION "URL='file:///C:/Docs/letter.txt'\r\n", FALSE },
    { SECTION "URL= \t\"FILE:///C:/Docs/letter.txt\" \r\n", FALSE },
    { SECTION "URL=\" file:///C:/Docs/letter.txt\"\r\n", FALSE },
    { SECTION "URL=\"\"file:///C:/Docs/letter.txt\"\"\r\n", FALSE },
    { SECTION "  URL\t =file:///C:/Docs/letter.txt\r\n", FALSE },
    { SECTION "URL=url:file:///C:/Docs/letter.txt\r\n", FALSE },
    { SECTION "URL=view-source:file:///C:/Docs/letter.txt\r\n", FALSE },
    { SECTION "URL=ms-word:ofe|u|https://a.b/letter.docx\r\n", FALSE },
    { SECTION "URL=C:\\Docs\\letter.txt\r\n", FALSE },
    { SECTION "URL=C:/Docs/letter.txt\r\n", FALSE },
    { SECTION "URL=\\\\server\\share\\letter.txt\r\n", FALSE },
    { SECTION "URL=letter.txt\r\n", FALSE },
    { SECTION "URL=\r\n", FALSE },
    { SECTION "URL=https:", FALSE },
    { SECTION "URL=https://a.b/\r\nURL=file:///C:/Docs/letter.txt\r\n", FALSE },
    { SECTION "URL=file:///C:/Docs/letter.txt\r\nURL=https://a.b/\r\n", FALSE },
    { SECTION "\rURL=file:///C:/Docs/letter.txt\rURL=https://a.b/", FALSE },
    { "[Other]\r\nURL=https://a.b/\r\n" SECTION "URL=\"file:///C:/Docs/letter.txt\"\r\n", FALSE },
    { "[Other]\r\nURL=https://a.b/\r\n", FALSE },
    { "URL=https://a.b/\r\n", FALSE },
    { SECTION "BASEURL=https://a.b/\r\n", FALSE },
    { SECTION ";URL=https://a.b/\r\n", FALSE },
    { "[]", FALSE },
    { "", FALSE },
};

int
main(void)
{
    static char Wide[1024];
    unsigned i, j, Length, Failures = 0;

    for (i = 0; i < sizeof(Files) / sizeof(Files[0]); i++)
    {
        Length = strlen(Files[i].Text);
        if (StartUrlIsProgram(Files[i].Text, Length) != Files[i].Program)
        {
            Failures++;
            fprintf(stderr, "FAIL file %u, expected %d:\n%s\n", i, Files[i].Program, Files[i].Text);
        }
        memset(Wide, 0, sizeof(Wide));
        Wide[0] = (char)0xff;
        Wide[1] = (char)0xfe;
        for (j = 0; j < Length; j++)
            Wide[2 * j + 2] = Files[i].Text[j];
        if (StartUrlIsProgram(Wide, 2 * Length + 2) != Files[i].Program)
        {
            Failures++;
            fprintf(stderr, "FAIL Unicode file %u, expected %d\n", i, Files[i].Program);
        }
    }
    /* What follows a NUL is in doubt */
    Failures += StartUrlIsProgram(SECTION "URL=https://a.b/\0\r\nURL=file:///c", sizeof(SECTION "URL=https://a.b/\0\r\nURL=file:///c") - 1);
    printf("%u files, %u failures\n", i, Failures);
    return Failures != 0;
}
