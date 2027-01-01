# PROJECT:     LiberNT host-native tests
# LICENSE:     GPL-3.0-only (https://spdx.org/licenses/GPL-3.0-only)
# PURPOSE:     Settings UI host regression tests
# COPYRIGHT:   Copyright 2026 LiberNT

enable_language(CXX)

add_executable(systemsettings_refresh_gate test.c)
target_include_directories(systemsettings_refresh_gate PRIVATE ${LIBERNT_HOST_SOURCE_ROOT})
target_compile_options(systemsettings_refresh_gate PRIVATE -Wall -Wextra -Werror)
add_test(NAME systemsettings.refresh_gate COMMAND systemsettings_refresh_gate)

set(wallpapermode "${CMAKE_CURRENT_BINARY_DIR}/wallpapermode.h")
host_extract("${wallpapermode}" SOURCE "${LIBERNT_HOST_SOURCE_ROOT}/base/applications/systemsettings/page_personal.cpp"
    FUNCTIONS MatchWallpaperToMode)
add_executable(systemsettings_wallpaper_mode t_wallpapermode.cpp "${wallpapermode}")
target_include_directories(systemsettings_wallpaper_mode PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_compile_options(systemsettings_wallpaper_mode PRIVATE -Wall -Wextra -Werror)
add_test(NAME systemsettings.wallpaper_mode COMMAND systemsettings_wallpaper_mode)
