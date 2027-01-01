#define STANDALONE
#include <apitest.h>

extern void func_CertificateCheck(void);

const struct test winetest_testlist[] =
{
    { "CertificateCheck", func_CertificateCheck },
    { 0, 0 }
};
