# PROJECT:     LiberNT Unix tools
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build busybox from the busybox-w32 feed and install it with one small launcher for each Unix name
# COPYRIGHT:   Copyright 2026 LiberNT

set(BUSYBOX_FEED "${LIBERNT_SOURCE_DIR}/submodules/busybox-w32")
if(NOT EXISTS "${BUSYBOX_FEED}/configs/mingw64u_defconfig")
    message(WARNING "unixtools: the busybox-w32 feed is not checked out; the image gets no Unix shell and tools. "
        "Run scripts/feeds update busybox-w32, or use -DENABLE_UNIXTOOLS=OFF.")
    return()
endif()

if(ARCH STREQUAL "arm64")
    set(_cpu aarch64)
    set(_sdk_arch aarch64)
    set(_arch_flags "")
elseif(ARCH STREQUAL "amd64")
    set(_cpu x86_64)
    set(_sdk_arch x86_64)
    set(_arch_flags "-mlong-double-64")
else()
    set(_cpu i686)
    set(_sdk_arch i386)
    set(_arch_flags "-mlong-double-64")
endif()

find_program(BUSYBOX_MAKE NAMES gmake make NO_CACHE)
find_program(BUSYBOX_HOST_CC NAMES cc gcc clang NO_CACHE)
if(NOT BUSYBOX_MAKE OR NOT BUSYBOX_HOST_CC)
    message(FATAL_ERROR "unixtools: busybox needs make and a host C compiler. Use -DENABLE_UNIXTOOLS=OFF to leave it out.")
endif()

set(_llvm "${LIBERNT_CLANG_LLVM_MINGW_ROOT}/bin")
set(_sdk_libdir "${CMAKE_CURRENT_BINARY_DIR}/sdk-lib")
set(_sdk_libraries msvcrtex libucrtbase libmsvcrt libkernel32 libntdll ucrtoldnames
    libadvapi32 libbcrypt libsecur32 libshell32 libuser32 libuserenv libws2_32)
export_sdk_libraries(unixtools_sdk_libs "${_sdk_libdir}"
    LIBRARIES ${_sdk_libraries}
    DEPENDS ${_sdk_libraries} ucrtoldnames_target)
include("${LIBERNT_SOURCE_DIR}/submodules/reactos-sdk-flags.cmake")
reactos_sdk_flags(_busybox
    COMPILER "${_llvm}/clang"
    ARCH ${_sdk_arch}
    ARCH_FLAGS "${_arch_flags}"
    SOURCE_DIR "${LIBERNT_SOURCE_DIR}"
    BUILD_DIR "${LIBERNT_BINARY_DIR}"
    LIBDIR "${_sdk_libdir}"
    CXX_RUNTIME "${LIBERNT_LIBCXX_ROOT}"
    CRT full)

set(_tools "${CMAKE_CURRENT_BINARY_DIR}/tools")
set(_header "${CMAKE_CURRENT_SOURCE_DIR}/busybox_libernt.h")
set(_target_flag "--target=${_cpu}-w64-mingw32")
file(CONFIGURE OUTPUT "${_tools}/clang" CONTENT [[#!/bin/sh
case " $* " in
    *" -S "*|*" -E "*|*" -print"*|*" -dump"*|*".S "*) exec @_llvm@/clang @_target_flag@ @_busybox_C_FLAGS@ "$@" ;;
    *" -c "*) exec @_llvm@/clang @_target_flag@ @_busybox_C_FLAGS@ -include @_header@ "$@" ;;
    *) exec @_llvm@/clang @_target_flag@ @_busybox_C_FLAGS@ @_busybox_LINK_FLAGS@ -Wl,-entry,mainCRTStartup "$@" @LIBERNT_SOURCE_DIR@/sdk/lib/crt/startup/narrow_environment.c @CMAKE_CURRENT_SOURCE_DIR@/getopt.c -lws2_32 -lbcrypt -lsecur32 -lshell32 -luser32 -luserenv -ladvapi32 @_busybox_C_LIBRARIES@ ;;
esac
]] @ONLY)
file(CONFIGURE OUTPUT "${_tools}/windres" CONTENT [[#!/bin/sh
exec @_llvm@/llvm-windres @_target_flag@ @_busybox_RC_FLAGS@ "$@"
]] @ONLY)
file(CHMOD "${_tools}/clang" "${_tools}/windres"
    PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)

set(_source "${CMAKE_CURRENT_BINARY_DIR}/busybox-src")
set(_busybox "${CMAKE_CURRENT_BINARY_DIR}/busybox.exe")
set(_busybox_source "${CMAKE_CURRENT_BINARY_DIR}/busybox-w32-source.tar.xz")
cmake_host_system_information(RESULT _jobs QUERY NUMBER_OF_LOGICAL_CORES)

include(ExternalProject)
ExternalProject_Add(busybox
    EXCLUDE_FROM_ALL TRUE
    PREFIX "${CMAKE_CURRENT_BINARY_DIR}/busybox-prefix"
    SOURCE_DIR "${_source}"
    BUILD_IN_SOURCE TRUE
    DOWNLOAD_COMMAND ${CMAKE_COMMAND} -E rm -rf "${_source}"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${BUSYBOX_FEED}" "${_source}"
    UPDATE_COMMAND ""
    PATCH_COMMAND ""
    CONFIGURE_COMMAND ${CMAKE_COMMAND}
        "-DSOURCE_DIR=<SOURCE_DIR>"
        "-DCHANGES=${CMAKE_CURRENT_SOURCE_DIR}/busybox.config"
        "-DMAKE=${BUSYBOX_MAKE}"
        "-DHOST_CC=${BUSYBOX_HOST_CC}"
        "-DCC=${_tools}/clang"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/configure-busybox.cmake"
    BUILD_COMMAND ${BUSYBOX_MAKE} -j${_jobs} KCONFIG_NOTIMESTAMP=1
        "cc-option=$(filter-out -malign-data=abi -fno-guess-branch-probability,$(1))"
        "HOSTCC=${BUSYBOX_HOST_CC}"
        "CC=${_tools}/clang"
        "AR=${_llvm}/llvm-ar"
        "NM=${_llvm}/llvm-nm"
        "STRIP=${_llvm}/llvm-strip"
        "OBJCOPY=${_llvm}/llvm-objcopy"
        "WINDRES=${_tools}/windres"
    INSTALL_COMMAND ""
    LOG_CONFIGURE TRUE
    LOG_BUILD TRUE
    LOG_OUTPUT_ON_FAILURE TRUE)
ExternalProject_Add_Step(busybox program
    DEPENDEES build
    COMMAND ${CMAKE_COMMAND} -E copy "<SOURCE_DIR>/busybox.exe" "${_busybox}"
    BYPRODUCTS "${_busybox}")
ExternalProject_Add_Step(busybox source
    DEPENDEES configure
    COMMAND ${CMAKE_COMMAND}
        "-DFEED=${BUSYBOX_FEED}"
        "-DTREE=${LIBERNT_SOURCE_DIR}"
        "-DCONFIG=<SOURCE_DIR>/.config"
        "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/source-package"
        "-DOUTPUT=${_busybox_source}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/package-source.cmake"
    DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/CMakeLists.txt"
        "${CMAKE_CURRENT_SOURCE_DIR}/package-source.cmake"
        "${CMAKE_CURRENT_SOURCE_DIR}/SOURCE.txt.in"
    BYPRODUCTS "${_busybox_source}")
ExternalProject_Add_StepDependencies(busybox download "${BUSYBOX_FEED}/Makefile")
ExternalProject_Add_StepDependencies(busybox configure
    "${CMAKE_CURRENT_SOURCE_DIR}/busybox.config"
    "${CMAKE_CURRENT_SOURCE_DIR}/configure-busybox.cmake"
    "${_header}"
    "${CMAKE_CURRENT_SOURCE_DIR}/getopt.c"
    "${LIBERNT_SOURCE_DIR}/sdk/lib/crt/misc/getopt.c"
    "${LIBERNT_SOURCE_DIR}/sdk/lib/crt/startup/narrow_environment.c"
    "${_tools}/clang"
    "${_tools}/windres"
    unixtools_sdk_libs
    psdk)

add_executable(unixtool launcher.c launcher.rc)
set_module_type(unixtool win32cui UNICODE ENTRYPOINT LauncherEntry)
add_importlibs(unixtool kernel32 ntdll)

add_cd_file(TARGET busybox FILE "${_busybox}" "${_busybox_source}" DESTINATION libernt/UnixTools FOR all)
add_cd_file(FILE "${BUSYBOX_FEED}/LICENSE" DESTINATION libernt/UnixTools NAME_ON_CD busybox-LICENSE.txt FOR all)

set(_names
    ash awk base32 base64 basename bash bc bunzip2 bzcat bzip2 cal cat chmod cksum clear cmp comm cp cpio cut date dc dd df
    diff dirname dos2unix du echo ed egrep env expand expr factor false fgrep find flock fold free getopt grep groups gunzip gzip hd
    head hexdump iconv id install join kill killall less link ln logname ls lzcat lzma make md5sum mkdir mktemp mv nc nl nproc
    od paste patch pgrep pidof pkill printenv printf ps pwd readlink realpath reset rev rm rmdir sed seq sh sha1sum
    sha256sum sha512sum shred shuf sleep sort split stat strings stty sum sync tac tail tar tee test time timeout touch tr
    true truncate tsort uname uncompress unexpand uniq unix2dos unlink unlzma unxz unzip uptime uudecode uuencode uuidgen vi
    watch wc wget which whoami xargs xxd xz xzcat yes zcat)
foreach(_name IN LISTS _names)
    add_cd_file(TARGET unixtool DESTINATION libernt/UnixTools NAME_ON_CD ${_name}.exe FOR all)
endforeach()
