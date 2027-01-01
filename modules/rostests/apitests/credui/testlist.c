#define STANDALONE
#include <apitest.h>

extern void func_AuthBuffer(void);
extern void func_CmdLinePrompt(void);

const struct test winetest_testlist[] =
{
    { "AuthBuffer", func_AuthBuffer },
    { "CmdLinePrompt", func_CmdLinePrompt },
    { 0, 0 }
};
