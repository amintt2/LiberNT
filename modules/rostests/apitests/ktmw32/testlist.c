#define STANDALONE
#include <apitest.h>

extern void func_Transactions(void);

const struct test winetest_testlist[] =
{
    { "Transactions", func_Transactions },
    { 0, 0 }
};
