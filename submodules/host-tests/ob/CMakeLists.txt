# PROJECT:     LiberNT host-native tests
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Object manager tests
# COPYRIGHT:   Copyright 2026 LiberNT

host_extract(${CMAKE_CURRENT_BINARY_DIR}/drive_object.h SOURCE ${LIBERNT_HOST_SOURCE_ROOT}/ntos/ob/obnamespace.c
    FUNCTIONS ObpReferenceDriveObject)
host_c_test(NAME ob.device_map_links SOURCE t_device_map_links.c COMPONENT ntoskrnl INCLUDES ${CMAKE_CURRENT_BINARY_DIR}
    SOURCES ${CMAKE_CURRENT_BINARY_DIR}/drive_object.h)
