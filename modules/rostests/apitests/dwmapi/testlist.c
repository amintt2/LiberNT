/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test list for dwmapi
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define STANDALONE
#include <apitest.h>

extern void func_Attributes(void);
extern void func_Thumbnail(void);
extern void func_ThumbnailPlace(void);

const struct test winetest_testlist[] =
{
    { "Attributes", func_Attributes },
    { "Thumbnail", func_Thumbnail },
    { "ThumbnailPlace", func_ThumbnailPlace },
    { 0, 0 }
};
