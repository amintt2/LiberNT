# PROJECT:     LiberNT API tests
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Application whose manifest asks for long paths
# COPYRIGHT:   Copyright 2027 LiberNT

add_executable(kernel32_longpath child.c child.rc)
set_module_type(kernel32_longpath win32cui UNICODE)
add_importlibs(kernel32_longpath msvcrt kernel32 ntdll)
add_rostests_file(TARGET kernel32_longpath)
