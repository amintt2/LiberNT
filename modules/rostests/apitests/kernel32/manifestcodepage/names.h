/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The file names the code page tests share; code pages 932 and 65001 have all characters of the first one
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#define CODE_PAGE_FILE_NAME L"\x65E5\x672C\x8A9E \x0434\x043E\x043C.txt"
#define CODE_PAGE_PLAIN_NAME L"plain name.txt"
#define CODE_PAGE_NAME_FOR(_codepage) \
    ((_codepage) == 932 || (_codepage) == CP_UTF8 ? CODE_PAGE_FILE_NAME : CODE_PAGE_PLAIN_NAME)
