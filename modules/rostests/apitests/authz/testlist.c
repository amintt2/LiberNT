#define STANDALONE
#include <apitest.h>

extern void func_AccessCheck(void);
extern void func_ResourceManager(void);

const struct test winetest_testlist[] =
{
    { "AccessCheck", func_AccessCheck },
    { "ResourceManager", func_ResourceManager },
    { 0, 0 }
};
