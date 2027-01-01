spec2def(amsi.dll amsi.spec ADD_IMPORTLIB)

list(APPEND SOURCE
    amsi.c)

add_library(amsi MODULE
    ${SOURCE}
    amsi.rc
    ${CMAKE_CURRENT_BINARY_DIR}/amsi.def)

set_module_type(amsi win32dll)
target_link_libraries(amsi uuid wine wine_dll_register)
add_importlibs(amsi ole32 advapi32 msvcrt kernel32 ntdll)
add_cd_file(TARGET amsi DESTINATION libernt/system32 FOR all)
