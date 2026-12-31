# PROJECT:     LiberNT API tests
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Programs whose manifest names their code page
# COPYRIGHT:   Copyright 2026 LiberNT

foreach(_name utf8 japanese)
    add_executable(kernel32_codepage_${_name} child.c ${_name}.rc)
    set_module_type(kernel32_codepage_${_name} win32cui)
    add_importlibs(kernel32_codepage_${_name} msvcrt kernel32 ntdll)
    add_rostests_file(TARGET kernel32_codepage_${_name})
endforeach()
