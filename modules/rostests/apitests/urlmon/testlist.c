#define STANDALONE
#include <apitest.h>

extern void func_MediaTypes(void);
extern void func_SchemaParse(void);
extern void func_ZoneMapping(void);

const struct test winetest_testlist[] =
{
    { "MediaTypes", func_MediaTypes },
    { "SchemaParse", func_SchemaParse },
    { "ZoneMapping", func_ZoneMapping },
    { 0, 0 }
};
