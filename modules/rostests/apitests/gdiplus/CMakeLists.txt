
list(APPEND SOURCE
    AntialiasPixelOffset.c
    BitmapScale.c
    ClearTypeText.c
    Effects.c
    EncoderParameters.c
    FontFamilyName.c
    MetafileRecordCount.c
    SourceCopyLines.c
    FlatBrush.c
    FlatImage.c
    FlatMetafile.c
    FlatPath.c
    FlatPen.c
    FlatRest.c
    testlist.c)

add_executable(gdiplus_apitest ${SOURCE})
target_link_libraries(gdiplus_apitest uuid ${PSEH_LIB})
set_module_type(gdiplus_apitest win32cui)
add_importlibs(gdiplus_apitest gdiplus ole32 user32 gdi32 msvcrt kernel32)
add_rostests_file(TARGET gdiplus_apitest)
