/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Report which narrow functions follow the code page of the manifest
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define WIN32_NO_STATUS
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windef.h>
#include <winbase.h>
#include <winnls.h>
#include <ndk/rtlfuncs.h>

#include "names.h"

__declspec(dllimport) extern USHORT NlsAnsiCodePage;

/* Command line: the ANSI and OEM code pages, then a file name in Unicode. The current directory is new and empty. */
int main(int argc, char **argv)
{
    CHAR Expected[64], Variable[64];
    WCHAR Wide[64];
    UINT CodePage, OemCodePage;
    PCWSTR FileName;
    UNICODE_STRING Name, Back;
    STRING Bytes;
    DWORD Failures = 0;
    FILE *File;

    if (argc != 4)
        return 1;
    CodePage = strtoul(argv[1], NULL, 10);
    OemCodePage = strtoul(argv[2], NULL, 10);
    FileName = CODE_PAGE_NAME_FOR(CodePage);
    if (!WideCharToMultiByte(CodePage, 0, FileName, -1, Expected, sizeof(Expected), NULL, NULL))
        return 1;

    if (GetACP() != CodePage || GetOEMCP() != OemCodePage)
        Failures |= 0x002;
    if (NlsAnsiCodePage != CodePage)
        Failures |= 0x004;
    if (strcmp(argv[3], Expected))
        Failures |= 0x008;
    if (!strstr(GetCommandLineA(), Expected))
        Failures |= 0x010;
    if (!GetEnvironmentVariableA("CODE_PAGE_NAME", Variable, sizeof(Variable)) || strcmp(Variable, Expected))
        Failures |= 0x020;
    if (!MultiByteToWideChar(CP_ACP, 0, Expected, -1, Wide, RTL_NUMBER_OF(Wide)) || wcscmp(Wide, FileName))
        Failures |= 0x040;

    File = fopen(Expected, "w");
    if (File)
        fclose(File);
    if (!File || GetFileAttributesW(FileName) == INVALID_FILE_ATTRIBUTES)
        Failures |= 0x080;
    if (!DeleteFileA(Expected))
        Failures |= 0x100;

    RtlInitUnicodeString(&Name, FileName);
    if (RtlUnicodeStringToOemSize(&Name) != strlen(Expected) + 1)
        Failures |= 0x200;
    if (!NT_SUCCESS(RtlUnicodeStringToOemString(&Bytes, &Name, TRUE)))
    {
        Failures |= 0x400;
    }
    else
    {
        if (strcmp(Bytes.Buffer, Expected))
            Failures |= 0x400;
        if (RtlOemStringToUnicodeSize(&Bytes) != Name.Length + sizeof(WCHAR))
            Failures |= 0x800;
        if (!NT_SUCCESS(RtlOemStringToUnicodeString(&Back, &Bytes, TRUE)))
        {
            Failures |= 0x1000;
        }
        else
        {
            if (!RtlEqualUnicodeString(&Back, &Name, FALSE))
                Failures |= 0x1000;
            RtlFreeUnicodeString(&Back);
        }
        RtlFreeOemString(&Bytes);
    }
    return Failures;
}
