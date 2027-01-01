#define STANDALONE
#include <apitest.h>

extern void func_WorkQueueMMCSS(void);

const struct test winetest_testlist[] =
{
    { "WorkQueueMMCSS", func_WorkQueueMMCSS },
    { 0, 0 }
};
