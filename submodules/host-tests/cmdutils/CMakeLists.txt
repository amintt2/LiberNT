# PROJECT:     LiberNT host-native tests
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Exercise the bounded command runner with controlled child outcomes
# COPYRIGHT:   Copyright 2026 LiberNT

enable_language(CXX)

set(apitests "${LIBERNT_HOST_SOURCE_ROOT}/modules/rostests/apitests")
host_c_test(NAME cmdutils.capture SOURCE capture.c INCLUDES "${apitests}/include")
host_c_test(NAME cmdutils.comp_fixture SOURCE comp_fixture.c INCLUDES "${apitests}/include" SOURCES "${apitests}/cmdutils/run.c")

set(tools "${LIBERNT_HOST_SOURCE_ROOT}/base/applications/cmdutils")
host_c_test(NAME cmdutils.fc_output SOURCE fc_output.c)
host_c_test(NAME cmdutils.fc_sets SOURCE fc_sets.c)
host_c_test(NAME cmdutils.choice_pipe SOURCE choice_pipe.c)
host_c_test(NAME cmdutils.replace_time SOURCE replace_time.c DEFINES UNICODE _UNICODE
            INCLUDES "${LIBERNT_HOST_SOURCE_ROOT}/sdk/lib/conutils")
host_c_test(NAME cmdutils.sort_output SOURCE sort_output.c DEFINES _WIN32_WINNT=0xA00)
host_c_test(NAME cmdutils.xcopy_restartable SOURCE xcopy_restartable.c DEFINES __WINESRC__)
if(HOSTWDK_WINDRES AND HOSTWDK_RC_CLANG)
    # reg.c passes the address of a va_list parameter, which has another type where va_list is an array
    host_c_test(NAME cmdutils.prompt SOURCE prompt.c DEFINES __WINESRC__ OPTIONS -Wno-incompatible-pointer-types)
    host_resources(cmdutils.prompt ${tools}/reg/reg.rc LANGUAGE_TR_TR LANGUAGE_EN_US)
endif()

add_executable(cmdutils_archive_rules t_archive_rules.cpp)
target_include_directories(cmdutils_archive_rules PRIVATE "${LIBERNT_HOST_SOURCE_ROOT}")
set_target_properties(cmdutils_archive_rules PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
add_test(NAME cmdutils.archive_rules COMMAND cmdutils_archive_rules)

add_executable(cmdutils_ownership t_ownership.cpp)
target_include_directories(cmdutils_ownership PRIVATE "${LIBERNT_HOST_SOURCE_ROOT}")
set_target_properties(cmdutils_ownership PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
add_test(NAME cmdutils.ownership COMMAND cmdutils_ownership)

add_executable(cmdutils_protected t_protected.cpp)
target_include_directories(cmdutils_protected PRIVATE "${LIBERNT_HOST_SOURCE_ROOT}")
set_target_properties(cmdutils_protected PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
add_test(NAME cmdutils.protected COMMAND cmdutils_protected)

add_executable(cmdutils_source_version t_source_version.cpp)
target_include_directories(cmdutils_source_version PRIVATE "${LIBERNT_HOST_SOURCE_ROOT}")
set_target_properties(cmdutils_source_version PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
add_test(NAME cmdutils.source_version COMMAND cmdutils_source_version)

add_executable(cmdutils_command_line t_command_line.cpp)
target_include_directories(cmdutils_command_line PRIVATE "${LIBERNT_HOST_SOURCE_ROOT}")
set_target_properties(cmdutils_command_line PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
add_test(NAME cmdutils.command_line COMMAND cmdutils_command_line)
