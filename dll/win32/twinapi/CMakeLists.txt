
spec2def(twinapi.dll twinapi.spec ADD_IMPORTLIB)

list(APPEND SOURCE
    inputpane.c
    virtualdesktop.c
    twinapi_main.c
    ${CMAKE_CURRENT_BINARY_DIR}/twinapi.def)

add_library(twinapi MODULE ${SOURCE})
add_idl_reg_scripts(twinapi registry twinapi_classes.idl)
set_module_type(twinapi win32dll)
target_link_libraries(twinapi uuid wine wine_dll_register)
add_importlibs(twinapi user32 msvcrt kernel32 ntdll)
add_cd_file(TARGET twinapi DESTINATION libernt/system32 FOR all)
