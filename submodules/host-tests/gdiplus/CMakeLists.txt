# PROJECT:     LiberNT host tests
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Check HBITMAP header queries, pixel copies and cleanup in GDI+
# COPYRIGHT:   Copyright 2026 LiberNT
host_extract(${CMAKE_CURRENT_BINARY_DIR}/bitmap_read.h
    SOURCE ${LIBERNT_HOST_SOURCE_ROOT}/dll/win32/gdiplus/image.c
    BLOCKS "            hdc = CreateCompatibleDC(NULL)" "            GdipBitmapUnlockBits(*bitmap, &lockeddata)")
add_executable(gdiplus_bitmap_read t_bitmap_read.c ${CMAKE_CURRENT_BINARY_DIR}/bitmap_read.h)
target_include_directories(gdiplus_bitmap_read PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
add_test(NAME gdiplus.bitmap_read COMMAND gdiplus_bitmap_read)

add_executable(gdiplus_effectpixels t_effectpixels.c ${LIBERNT_HOST_SOURCE_ROOT}/dll/win32/gdiplus/effectpixels.c)
target_include_directories(gdiplus_effectpixels PRIVATE ${LIBERNT_HOST_SOURCE_ROOT}/dll/win32/gdiplus)
target_link_libraries(gdiplus_effectpixels PRIVATE m)
add_test(NAME gdiplus.effectpixels COMMAND gdiplus_effectpixels)

foreach(Test malformed_metafile malformed_region malformed_image)
    host_c_test(NAME gdiplus.${Test} SOURCE t_${Test}.c COMPONENT gdiplus
        OPTIONS -fsanitize=address -fno-omit-frame-pointer
        LIBS -fsanitize=address)
endforeach()
