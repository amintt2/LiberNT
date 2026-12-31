#define STANDALONE
#include <apitest.h>

extern void func_RevocationAnswers(void);
extern void func_UrlRetrieval(void);

const struct test winetest_testlist[] =
{
    { "RevocationAnswers", func_RevocationAnswers },
    { "UrlRetrieval", func_UrlRetrieval },
    { 0, 0 }
};
