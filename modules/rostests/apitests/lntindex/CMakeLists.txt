add_executable(lntindex_apitest
    Rights.c
    testlist.c)

target_include_directories(lntindex_apitest PRIVATE ${LIBERNT_SOURCE_DIR}/modules/rostests/apitests/include)
target_link_libraries(lntindex_apitest lntsearch)
set_module_type(lntindex_apitest win32cui)
add_importlibs(lntindex_apitest netapi32 advapi32 msvcrt kernel32)
add_rostests_file(TARGET lntindex_apitest)
