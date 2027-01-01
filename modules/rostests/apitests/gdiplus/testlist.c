#define STANDALONE
#include <apitest.h>

extern void func_AntialiasPixelOffset(void);
extern void func_BitmapScale(void);
extern void func_ClearTypeText(void);
extern void func_Effects(void);
extern void func_EncoderParameters(void);
extern void func_FontFamilyName(void);
extern void func_MetafileRecordCount(void);
extern void func_SourceCopyLines(void);
extern void func_FlatBrush(void);
extern void func_FlatImage(void);
extern void func_FlatMetafile(void);
extern void func_FlatPath(void);
extern void func_FlatPen(void);
extern void func_FlatRest(void);

const struct test winetest_testlist[] =
{
    { "AntialiasPixelOffset", func_AntialiasPixelOffset },
    { "BitmapScale", func_BitmapScale },
    { "ClearTypeText", func_ClearTypeText },
    { "Effects", func_Effects },
    { "EncoderParameters", func_EncoderParameters },
    { "FontFamilyName", func_FontFamilyName },
    { "MetafileRecordCount", func_MetafileRecordCount },
    { "SourceCopyLines", func_SourceCopyLines },
    { "FlatBrush", func_FlatBrush },
    { "FlatImage", func_FlatImage },
    { "FlatMetafile", func_FlatMetafile },
    { "FlatPath", func_FlatPath },
    { "FlatPen", func_FlatPen },
    { "FlatRest", func_FlatRest },
    { 0, 0 }
};
