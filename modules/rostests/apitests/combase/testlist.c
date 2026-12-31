#define STANDALONE
#include <apitest.h>

extern void func_ActivationFilter(void);
extern void func_ActivationLeak(void);
extern void func_RestrictedErrorInfo(void);

const struct test winetest_testlist[] =
{
    { "ActivationFilter", func_ActivationFilter },
    { "ActivationLeak", func_ActivationLeak },
    { "RestrictedErrorInfo", func_RestrictedErrorInfo },
    { 0, 0 }
};
