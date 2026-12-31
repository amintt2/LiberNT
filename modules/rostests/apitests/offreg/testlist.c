#define STANDALONE
#include <apitest.h>

extern void func_offreg(void);

const struct test winetest_testlist[] =
{
    { "offreg", func_offreg },
    { 0, 0 }
};
