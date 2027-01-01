list(APPEND SOURCE
    offreg.c
    testlist.c)

add_executable(offreg_apitest ${SOURCE})
set_module_type(offreg_apitest win32cui)
add_importlibs(offreg_apitest offreg advapi32 user32 msvcrt kernel32)
add_rostests_file(TARGET offreg_apitest)
