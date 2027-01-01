
spec2def(avrt.dll avrt.spec ADD_IMPORTLIB)

list(APPEND SOURCE
    main.c
    ordering.c
    ${CMAKE_CURRENT_BINARY_DIR}/avrt_stubs.c
    ${CMAKE_CURRENT_BINARY_DIR}/avrt.def)

add_library(avrt MODULE ${SOURCE})
set_module_type(avrt win32dll)
target_link_libraries(avrt uuid)
add_delay_importlibs(avrt rpcrt4)
add_importlibs(avrt msvcrt kernel32 ntdll)
add_cd_file(TARGET avrt DESTINATION libernt/system32 FOR all)
