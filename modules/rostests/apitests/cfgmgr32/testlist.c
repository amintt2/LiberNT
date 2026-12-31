#define STANDALONE
#include <apitest.h>

extern void func_ObjectQuery(void);
extern void func_RangeList(void);

const struct test winetest_testlist[] =
{
    { "ObjectQuery", func_ObjectQuery },
    { "RangeList", func_RangeList },
    { 0, 0 }
};
