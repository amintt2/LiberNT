#define STANDALONE
#include <apitest.h>

extern void func_AutomationMarshal64(void);
extern void func_ClassInvoke(void);
extern void func_OaBuildVersion(void);
extern void func_ReleaseOrder(void);
extern void func_SafeArrayLimits(void);
extern void func_TypeInfoCustData(void);
extern void func_TypeLibIndex(void);
extern void func_TypeLibValues(void);
extern void func_usrmarshal64(void);
extern void func_VarBstrLocale(void);
extern void func_safearray_iid(void);
extern void func_VarConversions(void);

const struct test winetest_testlist[] =
{
    { "AutomationMarshal64", func_AutomationMarshal64 },
    { "ClassInvoke", func_ClassInvoke },
    { "OaBuildVersion", func_OaBuildVersion },
    { "ReleaseOrder", func_ReleaseOrder },
    { "SafeArrayLimits", func_SafeArrayLimits },
    { "TypeInfoCustData", func_TypeInfoCustData },
    { "TypeLibIndex", func_TypeLibIndex },
    { "TypeLibValues", func_TypeLibValues },
    { "usrmarshal64", func_usrmarshal64 },
    { "VarBstrLocale", func_VarBstrLocale },
    { "safearray_iid", func_safearray_iid },
    { "VarConversions", func_VarConversions },
    { 0, 0 }
};
