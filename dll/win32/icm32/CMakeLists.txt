
spec2def(icm32.dll icm32.spec)

add_library(icm32 MODULE
    icm32.c
    icm32.rc
    ${CMAKE_CURRENT_BINARY_DIR}/icm32.def)

set_module_type(icm32 win32dll)
add_importlibs(icm32 mscms msvcrt kernel32 ntdll)
add_cd_file(TARGET icm32 DESTINATION libernt/system32 FOR all)
