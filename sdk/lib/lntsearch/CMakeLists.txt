
list(APPEND SOURCE
    client.c
    evaluate.c
    journal.c
    match.c
    names.c
    rights.c
    ${LIBERNT_SOURCE_DIR}/base/applications/calc/number.c)

add_library(lntsearch ${SOURCE})
target_include_directories(lntsearch PRIVATE ${LIBERNT_SOURCE_DIR}/base/applications/calc)
add_dependencies(lntsearch psdk)
