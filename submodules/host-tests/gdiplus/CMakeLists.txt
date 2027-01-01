# PROJECT:     LiberNT host tests
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Check HBITMAP header queries, pixel copies and cleanup in GDI+
# COPYRIGHT:   Copyright 2026 LiberNT
host_c_test(NAME gdiplus.bitmap_read SOURCE t_bitmap_read.c COMPONENT gdiplus OPTIONS -ftrivial-auto-var-init=pattern)

add_executable(gdiplus_effectpixels t_effectpixels.c ${LIBERNT_HOST_SOURCE_ROOT}/dll/win32/gdiplus/effectpixels.c)
target_include_directories(gdiplus_effectpixels PRIVATE ${LIBERNT_HOST_SOURCE_ROOT}/dll/win32/gdiplus)
target_link_libraries(gdiplus_effectpixels PRIVATE m)
add_test(NAME gdiplus.effectpixels COMMAND gdiplus_effectpixels)

foreach(Test malformed_metafile malformed_region malformed_image)
    host_c_test(NAME gdiplus.${Test} SOURCE t_${Test}.c COMPONENT gdiplus
        OPTIONS -fsanitize=address -fno-omit-frame-pointer
        LIBS -fsanitize=address)
endforeach()

host_c_test(NAME gdiplus.bitmap_sample SOURCE t_bitmap_sample.c COMPONENT gdiplus LIBS m)

host_c_test(NAME gdiplus.metafile_counts SOURCE t_metafile_counts.c
    INCLUDES ${LIBERNT_HOST_SOURCE_ROOT}/dll/win32/gdiplus ${LIBERNT_HOST_SOURCE_ROOT}/sdk/include/wine
    DEFINES __WINESRC__ _USE_MATH_DEFINES _WINSOCK2API_ _WINSOCKAPI_)

host_c_test(NAME gdiplus.blank_line SOURCE t_blank_line.c
    INCLUDES ${LIBERNT_HOST_SOURCE_ROOT}/dll/win32/gdiplus ${LIBERNT_HOST_SOURCE_ROOT}/sdk/include/wine
    DEFINES __WINESRC__ _USE_MATH_DEFINES _WINSOCK2API_ _WINSOCKAPI_ LIBS m)
