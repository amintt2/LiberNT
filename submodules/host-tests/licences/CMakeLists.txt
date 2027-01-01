# PROJECT:     LiberNT host-native tests
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Inventory of third-party parts host tests
# COPYRIGHT:   Copyright 2026 LiberNT

find_program(LICENCES_PYTHON NAMES python3 python REQUIRED)
add_test(NAME licences.inventory
    COMMAND "${LICENCES_PYTHON}" -B "${LIBERNT_HOST_SOURCE_ROOT}/sdk/tools/third_party.py" check)
add_test(NAME licences.checker
    COMMAND "${LICENCES_PYTHON}" -B "${CMAKE_CURRENT_SOURCE_DIR}/t_third_party.py"
            "${LIBERNT_HOST_SOURCE_ROOT}/sdk/tools/third_party.py")
add_test(NAME licences.source_archive
    COMMAND "${LICENCES_PYTHON}" -B "${CMAKE_CURRENT_SOURCE_DIR}/t_source_archive.py"
            "${LIBERNT_HOST_SOURCE_ROOT}/sdk/tools/source_archive.py")
