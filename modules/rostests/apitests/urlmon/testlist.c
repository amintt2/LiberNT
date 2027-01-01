#define STANDALONE
#include <apitest.h>

extern void func_FeatureControls(void);
extern void func_MediaTypes(void);
extern void func_PullStream(void);
extern void func_SchemaParse(void);
extern void func_UriMarshal(void);
extern void func_ZoneMapping(void);

const struct test winetest_testlist[] =
{
    { "FeatureControls", func_FeatureControls },
    { "MediaTypes", func_MediaTypes },
    { "PullStream", func_PullStream },
    { "SchemaParse", func_SchemaParse },
    { "UriMarshal", func_UriMarshal },
    { "ZoneMapping", func_ZoneMapping },
    { 0, 0 }
};
