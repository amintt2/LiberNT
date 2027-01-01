#define STANDALONE
#include <apitest.h>

extern void func_AllocationFailures(void);
extern void func_EscapeFilter(void);
extern void func_LdapRequests(void);
extern void func_LdapResults(void);
extern void func_PortNumber(void);
extern void func_SecurePort(void);

const struct test winetest_testlist[] =
{
    { "AllocationFailures", func_AllocationFailures },
    { "EscapeFilter", func_EscapeFilter },
    { "LdapRequests", func_LdapRequests },
    { "LdapResults", func_LdapResults },
    { "PortNumber", func_PortNumber },
    { "SecurePort", func_SecurePort },
    { 0, 0 }
};
