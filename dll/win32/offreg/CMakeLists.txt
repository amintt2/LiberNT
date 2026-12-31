spec2def(offreg.dll offreg.spec ADD_IMPORTLIB)

list(APPEND SOURCE
    hivefile.c
    offreg.c
    tree.c)

add_library(offreg MODULE
    ${SOURCE}
    offreg.rc
    ${CMAKE_CURRENT_BINARY_DIR}/offreg.def)

set_module_type(offreg win32dll)
add_importlibs(offreg advapi32 msvcrt kernel32 ntdll)
add_cd_file(TARGET offreg DESTINATION libernt/system32 FOR all)
