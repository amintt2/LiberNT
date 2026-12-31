
spec2def(credui.dll credui.spec ADD_IMPORTLIB)

list(APPEND SOURCE
    authbuf.c
    credui_main.c
    cmdline.c
    sso.c
    ${CMAKE_CURRENT_BINARY_DIR}/credui_stubs.c
    ${CMAKE_CURRENT_BINARY_DIR}/credui.def)

add_library(credui MODULE ${SOURCE} credui.rc)
set_module_type(credui win32dll)
target_link_libraries(credui wine wine_dll_canunload wine_dll_register oldnames)
add_importlibs(credui secur32 ole32 advapi32 user32 comctl32 msvcrt kernel32 ntdll)
add_cd_file(TARGET credui DESTINATION libernt/system32 FOR all)
set_wine_module_FIXME(credui) # CORE-5743: No ARRAY_SIZE macro
