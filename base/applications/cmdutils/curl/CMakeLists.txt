# PROJECT:     LiberNT curl
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build curl.exe with Schannel from the curl feed
# COPYRIGHT:   Copyright 2026 LiberNT

set(CURL_SOURCE_DIR "${LIBERNT_SOURCE_DIR}/submodules/curl")
if(NOT EXISTS "${CURL_SOURCE_DIR}/lib/Makefile.inc")
    message(WARNING "curl: the curl feed is not checked out; the image gets no curl.exe. "
        "Run scripts/feeds update curl, or use -DENABLE_CURL=OFF.")
    return()
endif()

function(curl_sources _result _directory)
    file(STRINGS "${CURL_SOURCE_DIR}/${_directory}/Makefile.inc" _lines)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CURL_SOURCE_DIR}/${_directory}/Makefile.inc")
    set(_sources)
    set(_wanted FALSE)
    foreach(_line IN LISTS _lines)
        if(_line MATCHES "^([A-Z_0-9]+) *=")
            if(CMAKE_MATCH_1 MATCHES "^(LIB_.*|CURL_|TOOLX_)CFILES$")
                set(_wanted TRUE)
            else()
                set(_wanted FALSE)
            endif()
        endif()
        if(_wanted)
            string(REGEX MATCHALL "[A-Za-z0-9_./-]+\\.c" _files "${_line}")
            list(APPEND _sources ${_files})
        endif()
    endforeach()
    if(NOT _sources)
        message(FATAL_ERROR "curl: ${_directory}/Makefile.inc names no sources")
    endif()
    list(TRANSFORM _sources PREPEND "${CURL_SOURCE_DIR}/${_directory}/")
    set(${_result} ${_sources} PARENT_SCOPE)
endfunction()

curl_sources(_libcurl_sources lib)
curl_sources(_tool_sources src)

add_library(libcurl_static STATIC ${_libcurl_sources})
target_compile_definitions(libcurl_static PRIVATE BUILDING_LIBCURL)
add_dependencies(libcurl_static psdk)

add_executable(curl ${_tool_sources} ${CURL_SOURCE_DIR}/src/curl.rc)

foreach(_target libcurl_static curl)
    target_compile_definitions(${_target} PRIVATE HAVE_CONFIG_H CURL_STATICLIB UNICODE _UNICODE WIN32_LEAN_AND_MEAN NDEBUG _UCRT _CRT_DECLARE_NONSTDC_NAMES=1 _CRT_NONSTDC_NO_DEPRECATE)
    target_include_directories(${_target} BEFORE PRIVATE
        ${LIBERNT_SOURCE_DIR}/sdk/include/ucrt)
    target_include_directories(${_target} PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CURL_SOURCE_DIR}/include
        ${CURL_SOURCE_DIR}/lib
        ${CURL_SOURCE_DIR}/src
        ${LIBERNT_SOURCE_DIR}/sdk/include/libernt/libs/zlib)
    target_compile_options(${_target} PRIVATE
        "$<$<COMPILE_LANGUAGE:C>:SHELL:-O2 -w -include ${CMAKE_CURRENT_SOURCE_DIR}/curl_libernt.h>")
endforeach()

set_module_type(curl win32cui UNICODE)
target_link_libraries(curl libcurl_static zlib ucrtoldnames)
add_importlibs(curl ws2_32 iphlpapi bcrypt crypt32 secur32 advapi32 normaliz ucrtbase msvcrt kernel32 ntdll)
add_cd_file(TARGET curl DESTINATION libernt/system32 FOR all)

include("${LIBERNT_SOURCE_DIR}/sdk/cmake/notices.cmake")
write_notices("${CMAKE_CURRENT_BINARY_DIR}/curl.txt"
    TITLE "curl.exe contains curl and zlib. These are their copyright and permission notices."
    LICENSES "${CURL_SOURCE_DIR}/COPYING" "${LIBERNT_SOURCE_DIR}/sdk/lib/3rdparty/zlib/LICENSE"
    COMMENTS "${CURL_SOURCE_DIR}/lib/curlx/inet_ntop.c" "${CURL_SOURCE_DIR}/lib/curlx/inet_pton.c"
    HOLDERS ${_libcurl_sources} ${_tool_sources})
add_cd_file(FILE "${CMAKE_CURRENT_BINARY_DIR}/curl.txt" DESTINATION libernt/system32/licenses FOR all)
