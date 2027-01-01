# PROJECT:     LiberNT host-native tests
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Search library host test
# COPYRIGHT:   Copyright 2026 LiberNT

add_executable(lntsearch
    test.c
    ${LIBERNT_HOST_SOURCE_ROOT}/sdk/lib/lntsearch/evaluate.c
    ${LIBERNT_HOST_SOURCE_ROOT}/sdk/lib/lntsearch/journal.c
    ${LIBERNT_HOST_SOURCE_ROOT}/sdk/lib/lntsearch/match.c
    ${LIBERNT_HOST_SOURCE_ROOT}/sdk/lib/lntsearch/names.c
    ${LIBERNT_HOST_SOURCE_ROOT}/sdk/lib/lntsearch/rights.c
    ${LIBERNT_HOST_SOURCE_ROOT}/base/applications/calc/number.c)
target_include_directories(lntsearch PRIVATE ${LIBERNT_HOST_SOURCE_ROOT}/sdk/include ${LIBERNT_HOST_SOURCE_ROOT}/base/applications/calc)
target_compile_options(lntsearch PRIVATE -fshort-wchar -Wall -Wextra -Werror)
target_link_libraries(lntsearch PRIVATE m)
add_test(NAME lntsearch.core COMMAND lntsearch)
