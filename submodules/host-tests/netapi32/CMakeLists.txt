#[=[
PROJECT:     LiberNT host tests
LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
PURPOSE:     NETAPI32 host tests
COPYRIGHT:   Copyright 2026 Eitan Hadar <eitanhadar4@gmail.com>
]=]

host_c_test(NAME netapi32.dclist SOURCE t_dclist.c COMPONENT netapi32
            DEFINES _POSIX_C_SOURCE=200809L) # without the BSD types of the host, which winsock2.h declares too
host_c_test(NAME netapi32.dfs SOURCE t_dfs.c COMPONENT netapi32)
host_c_test(NAME netapi32.dfsinfo SOURCE t_dfsinfo.c COMPONENT netapi32)
host_c_test(NAME netapi32.local_group_page SOURCE t_local_group_page.c COMPONENT netapi32)
host_c_test(NAME netapi32.local_group_size SOURCE t_local_group_size.c COMPONENT netapi32)
