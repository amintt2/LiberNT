#[=[
PROJECT:     LiberNT host-native tests
LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
PURPOSE:     Color transforms
COPYRIGHT:   Copyright 2026 LiberNT
]=]

set(MSCMS_SOURCE_DIR ${LIBERNT_HOST_SOURCE_ROOT}/dll/win32/mscms)
set(LCMS2_SOURCE_DIR ${LIBERNT_HOST_SOURCE_ROOT}/sdk/lib/3rdparty/lcms2)

file(GLOB LCMS2_SOURCES ${LCMS2_SOURCE_DIR}/src/*.c)
add_library(host_lcms2 STATIC ${LCMS2_SOURCES})
target_include_directories(host_lcms2 PUBLIC ${LCMS2_SOURCE_DIR}/include PRIVATE ${LCMS2_SOURCE_DIR}/src)
target_compile_options(host_lcms2 PRIVATE -w -fsanitize=address,undefined -fno-sanitize-recover=all)

add_executable(host_mscms_transform t_transform.c ${MSCMS_SOURCE_DIR}/convert.c ${MSCMS_SOURCE_DIR}/create.c
    ${MSCMS_SOURCE_DIR}/icc.c ${MSCMS_SOURCE_DIR}/pixels.c ${MSCMS_SOURCE_DIR}/tags.c)
target_include_directories(host_mscms_transform PRIVATE stub ${MSCMS_SOURCE_DIR} ${LIBERNT_HOST_SOURCE_ROOT}/sdk/include/psdk)
target_compile_options(host_mscms_transform PRIVATE -fsanitize=address,undefined -fno-sanitize-recover=all)
target_link_options(host_mscms_transform PRIVATE -fsanitize=address,undefined)
target_link_libraries(host_mscms_transform host_lcms2 m)
add_test(NAME mscms.transform COMMAND host_mscms_transform)
