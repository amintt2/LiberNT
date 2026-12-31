
list(APPEND SOURCE
    RevocationAnswers.c
    UrlRetrieval.c
    testlist.c)

add_executable(cryptnet_apitest ${SOURCE})
target_link_libraries(cryptnet_apitest wine uuid)
set_module_type(cryptnet_apitest win32cui)
add_importlibs(cryptnet_apitest crypt32 shell32 ole32 ws2_32 msvcrt kernel32 ntdll)
add_rostests_file(TARGET cryptnet_apitest)
