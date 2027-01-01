# PROJECT:     LiberNT host-native tests
# LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
# PURPOSE:     Shell taskbar host regression tests
# COPYRIGHT:   Copyright 2026 Ahmed ARIF <arif.ing@outlook.com>

enable_language(CXX)

set(atl INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/include ${LIBERNT_HOST_SOURCE_ROOT}/sdk/lib/atl
    DEFINES _ATL_NO_EXCEPTIONS)

foreach(Name traywnd_nccalcsize display_work_area plasma_shadow_teardown trayclock_minute plasma_date taskbar_shared_edge)
    host_c_test(NAME explorer.${Name} SOURCE t_${Name}.cpp COMPONENT explorer ${atl} OPTIONS -fno-access-control)
endforeach()
host_c_test(NAME explorer.hidden_taskbar_monitor SOURCE t_hidden_taskbar_monitor.cpp COMPONENT explorer
            INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/include ${LIBERNT_HOST_SOURCE_ROOT}/sdk/lib/atl
            DEFINES _ATL_NO_EXCEPTIONS
            OPTIONS -fno-access-control)
host_c_test(NAME explorer.full_screen_taskbars SOURCE t_full_screen_taskbars.cpp SOURCES fullscreendesktop.cpp
    COMPONENT explorer DEFINES _ATL_NO_EXCEPTIONS OPTIONS -fno-access-control
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/include ${LIBERNT_HOST_SOURCE_ROOT}/sdk/lib/atl
             ${LIBERNT_HOST_SOURCE_ROOT}/dll/win32/shell32)

set(shell COMPONENT shell32 ${atl} UNICODE _UNICODE)
host_c_test(NAME windows_storage.association SOURCE t_association.cpp ${shell} OPTIONS -fno-access-control
    CASES lifetime progid command)
host_c_test(NAME windows_storage.link_error_mode SOURCE t_link_error_mode.cpp ${shell} LIBS pthread
    CASES overlap extension exits)
host_c_test(NAME windows_storage.link_lengths SOURCE t_link_lengths.cpp
    SOURCES ../shelllink/guids.c ${LIBERNT_HOST_SOURCE_ROOT}/dll/win32/shlwapi/clist.c ${LIBERNT_HOST_SOURCE_ROOT}/sdk/lib/uuid/undoc.c
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/include ${LIBERNT_HOST_SOURCE_ROOT}/sdk/lib/atl ${LIBERNT_HOST_SOURCE_ROOT}/dll/win32/shell32
    DEFINES _ATL_NO_EXCEPTIONS UNICODE _UNICODE _WINSOCKAPI_ _WINSOCK2API_
    OPTIONS -fno-access-control -fsanitize=address -fno-omit-frame-pointer LIBS -fsanitize=address
    CASES relative folder string label volume blocks valid load)
host_c_test(NAME windows_storage.drive_enum SOURCE t_drive_enum.cpp ${shell} OPTIONS -fno-access-control)
host_c_test(NAME windows_storage.pidl_oom SOURCE t_pidl_oom.c COMPONENT shell32
    INCLUDES ${LIBERNT_HOST_SOURCE_ROOT}/dll/win32/shell32/wine ${LIBERNT_HOST_SOURCE_ROOT}/dll/win32/shell32)
host_c_test(NAME shell32.format_enum SOURCE t_format_enum.cpp ${shell})
host_c_test(NAME shell32.findcomputer_activation SOURCE t_shellfind.cpp ${shell})

host_c_test(NAME explorer.volume_capture SOURCE t_volume_capture.cpp COMPONENT explorer ${atl})

add_executable(systemsettings_network_rows t_network_rows.cpp)
add_test(NAME systemsettings.network_rows COMMAND systemsettings_network_rows)

host_c_test(NAME explorer.refresh_tick SOURCE t_refresh_tick.cpp COMPONENT explorer)
host_c_test(NAME explorer.tray_icon_alpha SOURCE t_tray_icon_alpha.c)
add_executable(explorer_task_layout t_task_layout.c)
target_include_directories(explorer_task_layout PRIVATE ${LIBERNT_HOST_SOURCE_ROOT})
target_compile_options(explorer_task_layout PRIVATE -Wall -Wextra -Werror)
add_test(NAME explorer.task_layout COMMAND explorer_task_layout)
add_executable(explorer_quick_sound t_quick_sound.c)
target_include_directories(explorer_quick_sound PRIVATE ${LIBERNT_HOST_SOURCE_ROOT})
target_compile_options(explorer_quick_sound PRIVATE -Wall -Wextra -Werror)
add_test(NAME explorer.quick_sound COMMAND explorer_quick_sound)
add_executable(explorer_start_layout t_start_layout.c)
target_include_directories(explorer_start_layout PRIVATE ${LIBERNT_HOST_SOURCE_ROOT})
target_compile_options(explorer_start_layout PRIVATE -Wall -Wextra -Werror)
add_test(NAME explorer.start_layout COMMAND explorer_start_layout)
add_executable(explorer_motion t_motion.c)
target_include_directories(explorer_motion PRIVATE ${LIBERNT_HOST_SOURCE_ROOT})
target_compile_options(explorer_motion PRIVATE -Wall -Wextra -Werror)
add_test(NAME explorer.motion COMMAND explorer_motion)

add_executable(explorer_start_url t_start_url.c)
target_include_directories(explorer_start_url PRIVATE ${LIBERNT_HOST_SOURCE_ROOT})
target_compile_options(explorer_start_url PRIVATE -Wall -Wextra -Werror)
add_test(NAME explorer.start_url COMMAND explorer_start_url)



set(atlcoll "${LIBERNT_HOST_SOURCE_ROOT}/sdk/lib/atl/atlcoll.h")
host_extract(atl_traits.inc SOURCE "${atlcoll}" BLOCKS "template<typename T>" "}")
host_extract(atl_array.inc SOURCE "${atlcoll}" BLOCKS "class CAtlArray" "}")
host_extract(atl_array_methods.inc SOURCE "${atlcoll}"
    FUNCTIONS "CAtlArray< E, ETraits >::CAtlArray" "CAtlArray< E, ETraits >::~CAtlArray" "CAtlArray<E, ETraits>::Add"
              "CAtlArray<E, ETraits>::SetCount" "CAtlArray<E, ETraits>::GetCount" "CAtlArray<E, ETraits>::GetData")
add_executable(atl_array t_atl_array.cpp atl_traits.inc atl_array.inc atl_array_methods.inc)
target_include_directories(atl_array PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_compile_options(atl_array PRIVATE -Wall -Wextra -Werror)
add_test(NAME atl.array COMMAND atl_array)

host_extract(version_string.inc SOURCE "${LIBERNT_HOST_SOURCE_ROOT}/base/shell/explorer/util.cpp" FUNCTIONS GetVersionInfoString)
add_executable(explorer_version_string t_version_string.cpp version_string.inc)
target_include_directories(explorer_version_string PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_compile_options(explorer_version_string PRIVATE -Wall -Wextra -Werror -fshort-wchar)
add_test(NAME explorer.version_string COMMAND explorer_version_string)

host_c_test(NAME explorer.zone_mark SOURCE t_zone_mark.c)

host_c_test(NAME explorer.pinned_program SOURCE t_pinned_program.cpp COMPONENT explorer
            SOURCES ../shelllink/guids.c
            INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/include ${LIBERNT_HOST_SOURCE_ROOT}/sdk/lib/atl
            DEFINES _ATL_NO_EXCEPTIONS _WINSOCKAPI_ _WINSOCK2API_
            OPTIONS -fsanitize=address -fno-omit-frame-pointer LIBS -fsanitize=address)
