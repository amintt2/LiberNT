# PROJECT:     LiberNT Build System
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Install the notices of the third-party parts of the image
# COPYRIGHT:   Copyright 2026 LiberNT

find_program(LICENCES_PYTHON_EXECUTABLE NAMES python3 python REQUIRED NO_CMAKE_FIND_ROOT_PATH)
set(_notices ${CMAKE_CURRENT_BINARY_DIR}/third-party.txt)
file(RELATIVE_PATH _notices_output ${CMAKE_BINARY_DIR} ${_notices})

add_custom_command(
    OUTPUT ${_notices}
    COMMAND ${LICENCES_PYTHON_EXECUTABLE} -B ${LIBERNT_SOURCE_DIR}/sdk/tools/third_party.py notices
        --arch ${ARCH} --output ${_notices_output} --depfile ${_notices_output}.d
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/third-party.json ${LIBERNT_SOURCE_DIR}/sdk/tools/third_party.py
    DEPFILE ${_notices}.d
    WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
    COMMENT "Gathering the notices of third-party parts"
    VERBATIM)
add_custom_target(third_party_notices DEPENDS ${_notices})
add_cd_file(FILE ${_notices} TARGET third_party_notices DESTINATION libernt/system32/licenses FOR all)
