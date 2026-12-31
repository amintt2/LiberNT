#define STANDALONE
#include <apitest.h>

extern void func_Compression(void);
extern void func_DamagedCabinets(void);
extern void func_FDITruncateCabinet(void);

const struct test winetest_testlist[] =
{
    { "Compression", func_Compression },
    { "DamagedCabinets", func_DamagedCabinets },
    { "FDITruncateCabinet", func_FDITruncateCabinet },
    { 0, 0 }
};
