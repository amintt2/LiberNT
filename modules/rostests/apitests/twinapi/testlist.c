/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test list of twinapi_apitest
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define STANDALONE
#include <apitest.h>

extern void func_FrameworkInputPane(void);

const struct test winetest_testlist[] =
{
    { "FrameworkInputPane", func_FrameworkInputPane },
    { 0, 0 }
};
