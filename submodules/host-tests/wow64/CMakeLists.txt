# PROJECT:     LiberNT host-native tests
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     WoW64 call conversion host-test build configuration
# COPYRIGHT:   Copyright 2026 LiberNT

host_c_test(NAME wow64.rename_length SOURCE t_rename_length.c COMPONENT wow64
    OPTIONS -fsanitize=address -fno-omit-frame-pointer LIBS -fsanitize=address)
host_c_test(NAME wow64.working_set_list SOURCE t_working_set_list.c COMPONENT wow64
    OPTIONS -fsanitize=address -fno-omit-frame-pointer LIBS -fsanitize=address)
