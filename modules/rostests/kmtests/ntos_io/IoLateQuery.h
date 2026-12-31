/*
 * PROJECT:     LiberNT kernel-mode tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Control codes of the driver that holds query and set requests
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#define IOCTL_LATE_QUERY_WAIT       1
#define IOCTL_LATE_QUERY_SUCCEED    2
#define IOCTL_LATE_QUERY_FAIL       3

#define LATE_QUERY_FILL             0xA5
