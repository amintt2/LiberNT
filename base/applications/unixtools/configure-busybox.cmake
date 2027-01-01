# PROJECT:     LiberNT Unix tools
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Write the busybox configuration: the Unicode one of busybox-w32 with the changes of busybox.config
# COPYRIGHT:   Copyright 2026 LiberNT

file(READ "${SOURCE_DIR}/configs/mingw64u_defconfig" _config)
file(STRINGS "${CHANGES}" _changes REGEX "CONFIG_")
foreach(_change IN LISTS _changes)
    string(REGEX MATCH "CONFIG_[A-Z0-9_]+" _name "${_change}")
    string(REGEX REPLACE "\n(${_name}=[^\n]*|# ${_name} is not set)" "" _config "${_config}")
    string(APPEND _config "${_change}\n")
endforeach()
file(WRITE "${SOURCE_DIR}/.config" "${_config}")
execute_process(
    COMMAND sh -c "yes '' | \"$0\" oldconfig KCONFIG_NOTIMESTAMP=1 \"HOSTCC=$1\" \"CC=$2\"" "${MAKE}" "${HOST_CC}" "${CC}"
    WORKING_DIRECTORY "${SOURCE_DIR}" RESULT_VARIABLE _result)
if(NOT _result EQUAL 0)
    message(FATAL_ERROR "busybox: oldconfig failed")
endif()
file(STRINGS "${SOURCE_DIR}/.config" _written)
foreach(_change IN LISTS _changes)
    string(REGEX MATCH "CONFIG_[A-Z0-9_]+" _name "${_change}")
    if(NOT _change IN_LIST _written AND NOT _change MATCHES " is not set$")
        message(FATAL_ERROR "busybox: the configuration did not keep ${_change}")
    endif()
endforeach()
