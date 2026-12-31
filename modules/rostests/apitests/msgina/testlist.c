#define STANDALONE
#include <apitest.h>

extern void func_PowerDialogKeys(void);
extern void func_SecurityScreenKeys(void);
extern void func_ShellDimScreen(void);
extern void func_SignInAccess(void);
extern void func_SignInPage(void);

const struct test winetest_testlist[] =
{
    { "PowerDialogKeys", func_PowerDialogKeys },
    { "SecurityScreenKeys", func_SecurityScreenKeys },
    { "ShellDimScreen", func_ShellDimScreen },
    { "SignInAccess", func_SignInAccess },
    { "SignInPage", func_SignInPage },
    { 0, 0 }
};
