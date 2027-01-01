# PROJECT:     LiberNT host-native tests
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     DiskPart command tests
# COPYRIGHT:   Copyright 2027 LiberNT

host_c_test(NAME diskpart.vdisk_selection SOURCE t_vdisk_selection.c DEFINES UNICODE _UNICODE _WIN32_WINNT=0xA00
    INCLUDES ${LIBERNT_HOST_SOURCE_ROOT}/sdk/lib/conutils ${LIBERNT_HOST_SOURCE_ROOT}/sdk/include/libernt/libs/fmifs
             ${LIBERNT_HOST_SOURCE_ROOT}/sdk/lib/storageutils)
