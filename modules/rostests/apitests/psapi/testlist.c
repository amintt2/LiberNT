
#define STANDALONE
#include <wine/test.h>

extern void func_EnumDeviceDrivers(void);
extern void func_GetDeviceDriverFileName(void);
extern void func_GetDeviceDriverBaseName(void);
extern void func_QueryWorkingSetEx(void);
extern void func_SystemCacheSize(void);
extern void func_WorkingSetTypes(void);

const struct test winetest_testlist[] =
{
    { "EnumDeviceDrivers",                          func_EnumDeviceDrivers },
    { "GetDeviceDriverFileName",                    func_GetDeviceDriverFileName },
    { "GetDeviceDriverBaseName",                    func_GetDeviceDriverBaseName },
    { "QueryWorkingSetEx",                          func_QueryWorkingSetEx },
    { "SystemCacheSize",                            func_SystemCacheSize },
    { "WorkingSetTypes",                            func_WorkingSetTypes },

    { 0, 0 }
};

