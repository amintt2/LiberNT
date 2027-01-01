/*
 * PROJECT:     LiberNT kernel-mode tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Names shared by the parts of the changed final status test
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#define IOCTL_FLTSTATUS_START   1

/* The filter changes the result of requests on files whose names end like this */
#define FLTSTATUS_ERROR_SUFFIX      L"fltstatus.error"
#define FLTSTATUS_WARNING_SUFFIX    L"fltstatus.warning"
