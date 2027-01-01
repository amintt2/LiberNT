
add_executable(mf_apitest AggregateSource.c DecoderClasses.c DecoderEnum.c DecoderSurfaces.c FileSinks.c PMPSession.c Transcode.c testlist.c)
set_module_type(mf_apitest win32cui)
target_link_libraries(mf_apitest uuid mfuuid)
add_importlibs(mf_apitest d3d11 mf mfreadwrite mfplat ole32 advapi32 msvcrt kernel32 ntdll)
if(TARGET ffmpeg)
    target_compile_definitions(mf_apitest PRIVATE HAVE_DECODERS)
endif()
add_rostests_file(TARGET mf_apitest)
