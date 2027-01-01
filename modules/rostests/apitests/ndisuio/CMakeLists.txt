
include_directories(${LIBERNT_SOURCE_DIR}/sdk/include/libernt/drivers/ndisuio)

list(APPEND SOURCE
    DeviceAccess.c
    testlist.c)

add_executable(ndisuio_apitest ${SOURCE})
target_link_libraries(ndisuio_apitest wine)
set_module_type(ndisuio_apitest win32cui)
add_importlibs(ndisuio_apitest advapi32 msvcrt kernel32 ntdll)
add_rostests_file(TARGET ndisuio_apitest)
