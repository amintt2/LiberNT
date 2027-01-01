#define STANDALONE
#include <apitest.h>

extern void func_AggregateSource(void);
extern void func_DecoderClasses(void);
extern void func_DecoderEnum(void);
extern void func_DecoderSurfaces(void);
extern void func_FileSinks(void);
extern void func_PMPSession(void);
extern void func_Transcode(void);

const struct test winetest_testlist[] =
{
    { "AggregateSource", func_AggregateSource },
    { "DecoderClasses", func_DecoderClasses },
    { "DecoderEnum", func_DecoderEnum },
    { "DecoderSurfaces", func_DecoderSurfaces },
    { "FileSinks", func_FileSinks },
    { "PMPSession", func_PMPSession },
    { "Transcode", func_Transcode },
    { 0, 0 }
};
