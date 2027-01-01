#define STANDALONE
#include <apitest.h>

extern void func_Rights(void);

const struct test winetest_testlist[] =
{
    { "Rights", func_Rights },
    { 0, 0 }
};
