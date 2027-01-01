#define STANDALONE
#include <apitest.h>

extern void func_ExecXmlEmpty(void);
extern void func_RunTask(void);
extern void func_ServiceLeak(void);

const struct test winetest_testlist[] =
{
    { "ExecXmlEmpty", func_ExecXmlEmpty },
    { "RunTask", func_RunTask },
    { "ServiceLeak", func_ServiceLeak },
    { 0, 0 }
};
