#define STANDALONE
#include <apitest.h>

extern void func_RangeList(void);

const struct test winetest_testlist[] =
{
    { "RangeList", func_RangeList },
    { 0, 0 }
};
