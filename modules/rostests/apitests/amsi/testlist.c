#define STANDALONE
#include <apitest.h>

extern void func_amsi(void);

const struct test winetest_testlist[] =
{
    { "amsi", func_amsi },
    { 0, 0 }
};
