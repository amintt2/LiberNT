#define STANDALONE
#include <apitest.h>

extern void func_AllocationFailures(void);
extern void func_EscapeFilter(void);
extern void func_LdapRequests(void);
extern void func_LdapResults(void);

const struct test winetest_testlist[] =
{
    { "AllocationFailures", func_AllocationFailures },
    { "EscapeFilter", func_EscapeFilter },
    { "LdapRequests", func_LdapRequests },
    { "LdapResults", func_LdapResults },
    { 0, 0 }
};
