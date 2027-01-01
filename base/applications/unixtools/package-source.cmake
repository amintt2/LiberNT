# PROJECT:     LiberNT Unix tools
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Pack the complete source of the busybox.exe that is being built, for installation beside it
# COPYRIGHT:   Copyright 2026 LiberNT

function(commit_of _result _directory)
    execute_process(COMMAND git -C "${_directory}" rev-parse HEAD
        OUTPUT_VARIABLE _commit OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET RESULT_VARIABLE _failed)
    if(_failed)
        set(_commit "unknown")
    endif()
    set(${_result} "${_commit}" PARENT_SCOPE)
endfunction()

commit_of(BUSYBOX_COMMIT "${FEED}")
commit_of(LIBERNT_COMMIT "${TREE}")

set(_root "${WORK}/busybox-w32-source")
file(REMOVE_RECURSE "${WORK}")
file(COPY "${FEED}/" DESTINATION "${_root}/busybox-w32" PATTERN ".git" EXCLUDE)
configure_file("${CONFIG}" "${_root}/busybox.config.final" COPYONLY)
foreach(_path
        base/applications/unixtools
        sdk/include/crt
        sdk/include/ucrt
        sdk/include/vcruntime
        sdk/lib/crt)
    file(COPY "${TREE}/${_path}/" DESTINATION "${_root}/LiberNT/${_path}")
endforeach()
file(COPY "${TREE}/submodules/reactos-sdk-flags.cmake" DESTINATION "${_root}/LiberNT/submodules")
configure_file("${TREE}/base/applications/unixtools/SOURCE.txt.in" "${_root}/SOURCE.txt" @ONLY)

execute_process(COMMAND "${CMAKE_COMMAND}" -E tar cJf "${OUTPUT}" --format=gnutar "--mtime=2026-01-01 00:00:00" busybox-w32-source
    WORKING_DIRECTORY "${WORK}" RESULT_VARIABLE _failed)
file(REMOVE_RECURSE "${WORK}")
if(_failed)
    file(REMOVE "${OUTPUT}")
    message(FATAL_ERROR "busybox: could not pack the source")
endif()
