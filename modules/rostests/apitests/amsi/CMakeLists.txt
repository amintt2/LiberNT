spec2def(amsi_provider.dll amsi_provider.spec)
add_library(amsi_provider MODULE
    provider.c
    ${CMAKE_CURRENT_BINARY_DIR}/amsi_provider.def)
set_module_type(amsi_provider win32dll ENTRYPOINT 0)
target_link_libraries(amsi_provider uuid)
add_importlibs(amsi_provider kernel32 ntdll)
add_dependencies(amsi_provider psdk)
add_rostests_file(TARGET amsi_provider)

list(APPEND SOURCE
    amsi.c
    testlist.c)

add_executable(amsi_apitest ${SOURCE})
set_module_type(amsi_apitest win32cui)
target_link_libraries(amsi_apitest uuid)
add_importlibs(amsi_apitest ole32 advapi32 msvcrt kernel32)
add_dependencies(amsi_apitest psdk)
add_rostests_file(TARGET amsi_apitest)
