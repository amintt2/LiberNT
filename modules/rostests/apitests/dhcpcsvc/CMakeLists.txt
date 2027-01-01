
include_directories(${LIBERNT_SOURCE_DIR}/sdk/include/libernt/idl)
add_rpc_files(client ${LIBERNT_SOURCE_DIR}/sdk/include/libernt/idl/dhcpcsvc.idl)

list(APPEND SOURCE
    CallerAccess.c
    ClientIdentifier.c
    DhcpAcquireParameters.c
    testlist.c)

add_executable(dhcpcsvc_apitest ${SOURCE} ${CMAKE_CURRENT_BINARY_DIR}/dhcpcsvc_c.c)
target_link_libraries(dhcpcsvc_apitest wine)
set_module_type(dhcpcsvc_apitest win32cui)
add_importlibs(dhcpcsvc_apitest iphlpapi ws2_32 rpcrt4 advapi32 msvcrt kernel32 ntdll)
add_rostests_file(TARGET dhcpcsvc_apitest)
