# PROJECT:     LiberNT pending rename library
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     File operations for the next start, for kernel32 and msi
# COPYRIGHT:   Copyright 2026 LiberNT

add_library(pendingrename STATIC pendingrename.c)
add_dependencies(pendingrename psdk xdk)
