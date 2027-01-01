#define STANDALONE
#include <apitest.h>

extern void func_GetDistanceOfClosestLanguageInList(void);
extern void func_IsWellFormedTag(void);

const struct test winetest_testlist[] =
{
    { "GetDistanceOfClosestLanguageInList", func_GetDistanceOfClosestLanguageInList },
    { "IsWellFormedTag", func_IsWellFormedTag },
    { 0, 0 }
};
