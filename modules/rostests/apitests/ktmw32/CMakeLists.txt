
list(APPEND SOURCE
    Transactions.c)

list(APPEND PCH_SKIP_SOURCE
    testlist.c)

add_executable(ktmw32_apitest
    ${SOURCE}
    ${PCH_SKIP_SOURCE})

target_link_libraries(ktmw32_apitest wine ${PSEH_LIB})
set_module_type(ktmw32_apitest win32cui)
add_importlibs(ktmw32_apitest ktmw32 msvcrt kernel32 ntdll)
add_rostests_file(TARGET ktmw32_apitest)
