
include_directories(../../include)

list(APPEND FLTMGRSTATUS_DRV_SOURCE
    ../../kmtest_drv/kmtest_standalone.c
    fltmgr_status.c)

add_library(fltmgrstatus_drv MODULE ${FLTMGRSTATUS_DRV_SOURCE})
set_module_type(fltmgrstatus_drv kernelmodedriver)
target_link_libraries(fltmgrstatus_drv kmtest_printf ${PSEH_LIB})
add_importlibs(fltmgrstatus_drv fltmgr ntoskrnl hal)
target_compile_definitions(fltmgrstatus_drv PRIVATE KMT_STANDALONE_DRIVER)
add_rostests_file(TARGET fltmgrstatus_drv)
