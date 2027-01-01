add_executable(twinapi_apitest
    FrameworkInputPane.c
    VirtualDesktopManager.c
    testlist.c)
set_module_type(twinapi_apitest win32cui)
target_include_directories(twinapi_apitest PRIVATE ${LIBERNT_SOURCE_DIR}/dll/win32)
target_link_libraries(twinapi_apitest uuid)
add_importlibs(twinapi_apitest ole32 advapi32 user32 msvcrt kernel32 ntdll)
add_rostests_file(TARGET twinapi_apitest)
