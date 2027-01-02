# PROJECT:     LiberNT host-native tests
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     I/O manager host-test build configuration
# COPYRIGHT:   Copyright 2026 Michael Burch <me@michaelburch.net>

host_c_test(NAME iomgr.irp_lookaside SOURCE t_irp_lookaside.c COMPONENT ntoskrnl)
host_c_test(NAME iomgr.create_information SOURCE t_create_information.c COMPONENT ntoskrnl)
host_c_test(NAME iomgr.csq SOURCE t_csq.c COMPONENT ntoskrnl)
host_c_test(NAME iomgr.mount_removal SOURCE t_mount_removal.c COMPONENT ntoskrnl)
host_c_test(NAME iomgr.local_request SOURCE t_local_request.c COMPONENT ntoskrnl)
