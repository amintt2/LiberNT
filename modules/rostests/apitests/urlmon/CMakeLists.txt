
add_executable(urlmon_apitest FeatureControls.c MediaTypes.c PullStream.c SchemaParse.c UriMarshal.c ZoneMapping.c testlist.c)
target_link_libraries(urlmon_apitest uuid)
set_module_type(urlmon_apitest win32cui)
add_importlibs(urlmon_apitest urlmon ole32 oleaut32 user32 gdi32 advapi32 msvcrt kernel32 ntdll)
add_rostests_file(TARGET urlmon_apitest)
