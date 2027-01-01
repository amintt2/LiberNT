
add_executable(urlmon_apitest FeatureControls.c MediaTypes.c PullStream.c SchemaParse.c ZoneMapping.c testlist.c)
set_module_type(urlmon_apitest win32cui)
add_importlibs(urlmon_apitest urlmon ole32 oleaut32 user32 gdi32 advapi32 msvcrt kernel32 ntdll)
add_rostests_file(TARGET urlmon_apitest)
