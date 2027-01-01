/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test list for the NDISUIO driver tests
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define STANDALONE
#include <apitest.h>

extern void func_DeviceAccess(void);

const struct test winetest_testlist[] =
{
    { "DeviceAccess", func_DeviceAccess },
    { 0, 0 }
};
