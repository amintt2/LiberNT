# PROJECT:     LiberNT Directory Service Name Parsing
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Build dsparse.dll
# COPYRIGHT:   Copyright 2026 LiberNT

spec2def(dsparse.dll dsparse.spec ADD_IMPORTLIB)

list(APPEND SOURCE
    version.rc
    ${CMAKE_CURRENT_BINARY_DIR}/dsparse.def)

add_library(dsparse MODULE ${SOURCE})
set_module_type(dsparse win32dll ENTRYPOINT 0)
add_importlibs(dsparse ntdsapi kernel32 ntdll)
add_dependencies(dsparse psdk)
add_cd_file(TARGET dsparse DESTINATION libernt/system32 FOR all)
