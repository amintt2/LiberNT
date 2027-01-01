# PROJECT:     LiberNT build system
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Put LIBERNT_BRAND_NAME (sdk/include/libernt/version.cmake) in the texts and pictures people see
# COPYRIGHT:   Copyright 2026 LiberNT

find_program(BRAND_PYTHON_EXECUTABLE NAMES python3 python REQUIRED NO_CMAKE_FIND_ROOT_PATH)
set(BRAND_TEXT_SCRIPT "${LIBERNT_SOURCE_DIR}/sdk/tools/brandtext.py")
set(BRAND_LOGO_SCRIPT "${LIBERNT_SOURCE_DIR}/sdk/tools/brandlogo.py")
set(BRAND_LOGO_FONT "${LIBERNT_SOURCE_DIR}/media/fonts/NotoSans-Bold.ttf")

# windres puts its own arguments first, so its preprocessor is a script that takes them in any order
if(CMAKE_HOST_WIN32)
    set(_brand_wrapper brandrc.cmd)
    file(WRITE ${LIBERNT_BINARY_DIR}/CMakeFiles/brand/${_brand_wrapper}
        "@\"${BRAND_PYTHON_EXECUTABLE}\" \"${BRAND_TEXT_SCRIPT}\" rc \"${CMAKE_C_COMPILER}\" %*\r\n")
else()
    set(_brand_wrapper brandrc)
    file(WRITE ${LIBERNT_BINARY_DIR}/CMakeFiles/brand/${_brand_wrapper}
        "#!/bin/sh\nexec \"${BRAND_PYTHON_EXECUTABLE}\" \"${BRAND_TEXT_SCRIPT}\" rc \"${CMAKE_C_COMPILER}\" \"$@\"\n")
endif()
file(COPY ${LIBERNT_BINARY_DIR}/CMakeFiles/brand/${_brand_wrapper} DESTINATION ${LIBERNT_BINARY_DIR}
     FILE_PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
# TODO: brand the resource scripts of MSVC builds; rc.exe takes no preprocessor of its own
set(BRAND_RC_PREPROCESSOR "--preprocessor=\"${LIBERNT_BINARY_DIR}/${_brand_wrapper}\" --preprocessor-arg=-DBRAND_TEXT=\"${LIBERNT_BRAND_NAME}\"")

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${BRAND_LOGO_SCRIPT} ${BRAND_LOGO_FONT})
execute_process(
    COMMAND ${BRAND_PYTHON_EXECUTABLE} ${BRAND_LOGO_SCRIPT} ${LIBERNT_BRAND_NAME} ${BRAND_LOGO_FONT}
            ${LIBERNT_BINARY_DIR}/sdk/include/libernt/brand
    RESULT_VARIABLE _brand_logo_result)
if(NOT _brand_logo_result EQUAL 0)
    message(FATAL_ERROR "The logos of ${LIBERNT_BRAND_NAME} could not be made")
endif()

# mode: mc for message files, inf for INF files
function(brand_text_file _mode _in _out)
    get_filename_component(_directory "${_out}" DIRECTORY)
    add_custom_command(OUTPUT "${_out}"
                       COMMAND ${CMAKE_COMMAND} -E make_directory "${_directory}"
                       COMMAND ${BRAND_PYTHON_EXECUTABLE} ${BRAND_TEXT_SCRIPT} ${_mode} ${LIBERNT_BRAND_NAME} "${_in}" "${_out}"
                       DEPENDS ${BRAND_TEXT_SCRIPT} "${_in}"
                       VERBATIM)
    set_source_files_properties("${_out}" PROPERTIES GENERATED TRUE)
endfunction()
