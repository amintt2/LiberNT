
list(APPEND SOURCE
    RangeList.c
    ObjectQuery.c
    testlist.c)

add_executable(cfgmgr32_apitest ${SOURCE})
set_module_type(cfgmgr32_apitest win32cui)
add_importlibs(cfgmgr32_apitest cfgmgr32 msvcrt kernel32 ntdll)
add_rostests_file(TARGET cfgmgr32_apitest)
