add_executable(mstsc_apitest
    CertificateCheck.c
    ${LIBERNT_SOURCE_DIR}/base/applications/mstsc/certificate.c
    testlist.c)

set_module_type(mstsc_apitest win32cui)
add_importlibs(mstsc_apitest crypt32 advapi32 msvcrt kernel32)
add_rostests_file(TARGET mstsc_apitest)
