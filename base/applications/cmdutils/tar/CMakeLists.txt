# PROJECT:     LiberNT tar
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build tar.exe (bsdtar) with zlib, bzip2, liblzma and zstd from the libarchive, bzip2, xz and zstd feeds
# COPYRIGHT:   Copyright 2026 LiberNT

set(ARCHIVE_SOURCE_DIR "${LIBERNT_SOURCE_DIR}/submodules/libarchive")
set(XZ_SOURCE_DIR "${LIBERNT_SOURCE_DIR}/submodules/xz/src")
set(ZSTD_SOURCE_DIR "${LIBERNT_SOURCE_DIR}/submodules/zstd/lib")
if(NOT EXISTS "${ARCHIVE_SOURCE_DIR}/tar/bsdtar.c"
   OR NOT EXISTS "${XZ_SOURCE_DIR}/liblzma/api/lzma.h"
   OR NOT EXISTS "${ZSTD_SOURCE_DIR}/zstd.h"
   OR NOT EXISTS "${LIBERNT_SOURCE_DIR}/submodules/bzip2/bzlib.c")
    message(WARNING "tar: the libarchive, bzip2, xz and zstd feeds are not all checked out; the image gets no tar.exe. "
        "Run scripts/feeds update libarchive bzip2 xz zstd, or use -DENABLE_TAR=OFF.")
    return()
endif()

function(tar_common_options _target)
    target_include_directories(${_target} BEFORE PRIVATE ${LIBERNT_SOURCE_DIR}/sdk/include/ucrt)
    target_compile_definitions(${_target} PRIVATE _UCRT _CRT_DECLARE_NONSTDC_NAMES=1 _CRT_NONSTDC_NO_DEPRECATE NDEBUG)
    target_compile_options(${_target} PRIVATE "$<$<COMPILE_LANGUAGE:C>:SHELL:-O2 -w>")
    add_dependencies(${_target} psdk)
endfunction()

file(GLOB _lzma_sources CONFIGURE_DEPENDS
    ${XZ_SOURCE_DIR}/liblzma/check/*.c
    ${XZ_SOURCE_DIR}/liblzma/common/*.c
    ${XZ_SOURCE_DIR}/liblzma/delta/*.c
    ${XZ_SOURCE_DIR}/liblzma/lz/*.c
    ${XZ_SOURCE_DIR}/liblzma/lzma/*.c
    ${XZ_SOURCE_DIR}/liblzma/rangecoder/*.c
    ${XZ_SOURCE_DIR}/liblzma/simple/*.c)
list(FILTER _lzma_sources EXCLUDE REGEX "(tablegen|_small|consts_gen)\\.c$")

add_library(tar_lzma STATIC
    ${_lzma_sources}
    ${XZ_SOURCE_DIR}/common/tuklib_cpucores.c
    ${XZ_SOURCE_DIR}/common/tuklib_physmem.c)
tar_common_options(tar_lzma)
target_include_directories(tar_lzma PUBLIC ${XZ_SOURCE_DIR}/liblzma/api)
target_include_directories(tar_lzma PRIVATE
    ${XZ_SOURCE_DIR}/common
    ${XZ_SOURCE_DIR}/liblzma/check
    ${XZ_SOURCE_DIR}/liblzma/common
    ${XZ_SOURCE_DIR}/liblzma/delta
    ${XZ_SOURCE_DIR}/liblzma/lz
    ${XZ_SOURCE_DIR}/liblzma/lzma
    ${XZ_SOURCE_DIR}/liblzma/rangecoder
    ${XZ_SOURCE_DIR}/liblzma/simple)
target_compile_definitions(tar_lzma
    PUBLIC LZMA_API_STATIC
    PRIVATE HAVE_STDBOOL_H HAVE__BOOL HAVE_STDINT_H HAVE_INTTYPES_H MYTHREAD_VISTA TUKLIB_SYMBOL_PREFIX=lzma_
        HAVE_CHECK_CRC32 HAVE_CHECK_CRC64 HAVE_CHECK_SHA256 HAVE_LZIP_DECODER)
foreach(_finder BT2 BT3 BT4 HC3 HC4)
    target_compile_definitions(tar_lzma PRIVATE HAVE_MF_${_finder})
endforeach()
foreach(_filter LZMA1 LZMA2 X86 ARM ARMTHUMB ARM64 POWERPC IA64 SPARC RISCV DELTA)
    target_compile_definitions(tar_lzma PRIVATE HAVE_ENCODER_${_filter} HAVE_DECODER_${_filter})
endforeach()

file(GLOB _zstd_sources CONFIGURE_DEPENDS
    ${ZSTD_SOURCE_DIR}/common/*.c
    ${ZSTD_SOURCE_DIR}/compress/*.c
    ${ZSTD_SOURCE_DIR}/decompress/*.c)
add_library(tar_zstd STATIC ${_zstd_sources})
tar_common_options(tar_zstd)
target_include_directories(tar_zstd PUBLIC ${ZSTD_SOURCE_DIR})
target_compile_definitions(tar_zstd PRIVATE ZSTD_MULTITHREAD ZSTD_DISABLE_ASM ZSTD_LEGACY_SUPPORT=0)

file(GLOB _archive_sources CONFIGURE_DEPENDS ${ARCHIVE_SOURCE_DIR}/libarchive/*.c)
list(FILTER _archive_sources EXCLUDE REGEX
    "/(archive_disk_acl_[a-z]+|archive_read_disk_posix|archive_write_disk_posix|filter_fork_posix|archive_entry_copy_stat_posix)\\.c$")
add_library(tar_archive STATIC ${_archive_sources})

add_executable(tar
    ${ARCHIVE_SOURCE_DIR}/tar/bsdtar.c
    ${ARCHIVE_SOURCE_DIR}/tar/bsdtar_windows.c
    ${ARCHIVE_SOURCE_DIR}/tar/cmdline.c
    ${ARCHIVE_SOURCE_DIR}/tar/creation_set.c
    ${ARCHIVE_SOURCE_DIR}/tar/read.c
    ${ARCHIVE_SOURCE_DIR}/tar/subst.c
    ${ARCHIVE_SOURCE_DIR}/tar/util.c
    ${ARCHIVE_SOURCE_DIR}/tar/write.c
    ${ARCHIVE_SOURCE_DIR}/libarchive_fe/lafe_err.c
    ${ARCHIVE_SOURCE_DIR}/libarchive_fe/lafe_explicit_bzero.c
    ${ARCHIVE_SOURCE_DIR}/libarchive_fe/lafe_fnmatch.c
    ${ARCHIVE_SOURCE_DIR}/libarchive_fe/lafe_getline.c
    ${ARCHIVE_SOURCE_DIR}/libarchive_fe/lafe_setmode.c
    ${ARCHIVE_SOURCE_DIR}/libarchive_fe/line_reader.c
    ${ARCHIVE_SOURCE_DIR}/libarchive_fe/passphrase.c
    ${LIBERNT_SOURCE_DIR}/sdk/lib/crt/startup/narrow_environment.c
    bzip2_error.c
    tar.rc)

foreach(_target tar_archive tar)
    tar_common_options(${_target})
    target_compile_definitions(${_target} PRIVATE HAVE_CONFIG_H LIBARCHIVE_STATIC)
    target_include_directories(${_target} PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${ARCHIVE_SOURCE_DIR}/libarchive
        ${ARCHIVE_SOURCE_DIR}/libarchive_fe
        ${ARCHIVE_SOURCE_DIR}/tar
        ${LIBERNT_SOURCE_DIR}/sdk/include/libernt/libs/zlib)
    target_link_libraries(${_target} tar_lzma tar_zstd bzip2)
endforeach()

set_module_type(tar win32cui)
target_link_libraries(tar tar_archive tar_lzma tar_zstd bzip2 zlib ucrtoldnames)
add_importlibs(tar advapi32 bcrypt ucrtbase msvcrt kernel32 ntdll)
add_cd_file(TARGET tar DESTINATION libernt/system32 FOR all)

include("${LIBERNT_SOURCE_DIR}/sdk/cmake/notices.cmake")
get_target_property(_tar_sources tar SOURCES)
list(FILTER _tar_sources INCLUDE REGEX "^${ARCHIVE_SOURCE_DIR}/")
write_notices("${CMAKE_CURRENT_BINARY_DIR}/tar.txt"
    TITLE "tar.exe contains libarchive, bzip2, liblzma, Zstandard and zlib. These are their copyright and permission notices."
    LICENSES
        "${ARCHIVE_SOURCE_DIR}/COPYING"
        "${LIBERNT_SOURCE_DIR}/submodules/bzip2/LICENSE"
        "${LIBERNT_SOURCE_DIR}/submodules/xz/COPYING.0BSD"
        "${LIBERNT_SOURCE_DIR}/submodules/zstd/LICENSE"
        "${LIBERNT_SOURCE_DIR}/sdk/lib/3rdparty/zlib/LICENSE"
    COMMENTS
        "${ARCHIVE_SOURCE_DIR}/libarchive/archive_blake2s_ref.c"
        "${ARCHIVE_SOURCE_DIR}/libarchive/archive_entry.c"
        "${ARCHIVE_SOURCE_DIR}/libarchive/archive_pack_dev.c"
        "${ARCHIVE_SOURCE_DIR}/libarchive/archive_random.c"
        "${ARCHIVE_SOURCE_DIR}/libarchive/archive_rb.c"
        "${ARCHIVE_SOURCE_DIR}/libarchive/archive_read_support_filter_compress.c"
        "${ARCHIVE_SOURCE_DIR}/libarchive/archive_read_support_format_7zip.c"
        "${ARCHIVE_SOURCE_DIR}/libarchive/archive_string_composition.h"
        "${ARCHIVE_SOURCE_DIR}/libarchive/archive_umask.c"
        "${ARCHIVE_SOURCE_DIR}/libarchive/archive_windows.c"
        "${ARCHIVE_SOURCE_DIR}/libarchive/archive_write_add_filter_compress.c"
        "${ARCHIVE_SOURCE_DIR}/libarchive/xxhash.c"
        "${ARCHIVE_SOURCE_DIR}/libarchive_fe/lafe_fnmatch.c"
        "${ARCHIVE_SOURCE_DIR}/libarchive_fe/lafe_setmode.c"
        "${ARCHIVE_SOURCE_DIR}/libarchive_fe/passphrase.c"
    HOLDERS ${_archive_sources} ${_tar_sources} ${_zstd_sources})
add_cd_file(FILE "${CMAKE_CURRENT_BINARY_DIR}/tar.txt" DESTINATION libernt/system32/licenses FOR all)
