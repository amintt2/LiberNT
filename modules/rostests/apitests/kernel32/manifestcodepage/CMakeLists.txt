# PROJECT:     LiberNT API tests
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Programs whose manifest names their code page, and one without a manifest
# COPYRIGHT:   Copyright 2026 LiberNT

foreach(_name utf8 japanese legacy invalid longest absent)
    add_executable(kernel32_codepage_${_name} child.c)
    if(NOT _name STREQUAL "absent")
        target_sources(kernel32_codepage_${_name} PRIVATE ${_name}.rc)
    endif()
    set_module_type(kernel32_codepage_${_name} win32cui)
    add_importlibs(kernel32_codepage_${_name} msvcrt kernel32 ntdll)
    add_rostests_file(TARGET kernel32_codepage_${_name})
endforeach()
