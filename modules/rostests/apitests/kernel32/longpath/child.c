/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Report whether long paths work in a process that asks for them
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include <windef.h>
#include <winbase.h>
#include <strsafe.h>

#include "longpath.h"

int
wmain(
    int argc,
    WCHAR **argv)
{
    if (argc != 2)
        return LONG_PATH_SETUP;
    return UseLongPaths(argv[1]);
}
