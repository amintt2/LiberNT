# PROJECT:     LiberNT host-native tests
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     DiskPart command tests
# COPYRIGHT:   Copyright 2027 LiberNT

set(DISKPART ${LIBERNT_HOST_SOURCE_ROOT}/base/system/diskpart)
set(Sources)
foreach(File active assign clean convert create delete extend focus format gpt identity inactive interpreter misc partlist protect remove
             rescan select setid shrink uniqueid)
    list(APPEND Sources ${DISKPART}/${File}.c)
endforeach()
list(APPEND Sources ${LIBERNT_HOST_SOURCE_ROOT}/sdk/lib/fslib/volresize/volresize.c)

# The message compiler makes this header in a real build. Here only the names count.
file(STRINGS ${DISKPART}/diskpart_msg.mc Names REGEX "^SymbolicName=")
set(Header "")
foreach(Name ${Names})
    string(REGEX REPLACE "^SymbolicName= *([A-Za-z0-9_]+).*" "#ifndef \\1\n#define \\1 1\n#endif\n" Name "${Name}")
    string(APPEND Header "${Name}")
endforeach()
file(GENERATE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/generated/diskpart_msg.h CONTENT "${Header}")

host_c_test(NAME diskpart.vdisk_selection SOURCE t_vdisk_selection.c DEFINES UNICODE _UNICODE _WIN32_WINNT=0xA00
    INCLUDES ${CMAKE_CURRENT_BINARY_DIR}/generated ${LIBERNT_HOST_SOURCE_ROOT}/sdk/lib/conutils ${LIBERNT_HOST_SOURCE_ROOT}/sdk/include/libernt/libs/fmifs
             ${LIBERNT_HOST_SOURCE_ROOT}/sdk/lib/storageutils)

host_c_test(NAME diskpart.focus SOURCE t_focus.c SOURCES ${Sources}
    DEFINES UNICODE _UNICODE _WIN32_WINNT=0xA00 _wcstoui64=wcstoul
    INCLUDES ${CMAKE_CURRENT_BINARY_DIR}/generated ${DISKPART} ${LIBERNT_HOST_SOURCE_ROOT}/sdk/lib/conutils ${LIBERNT_HOST_SOURCE_ROOT}/sdk/include/libernt/libs/fmifs
             ${LIBERNT_HOST_SOURCE_ROOT}/sdk/include/libernt/libs)
