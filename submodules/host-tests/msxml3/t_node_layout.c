/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Every kind of XML node begins with the same fields, the declarations in a DTD too
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stddef.h>
#include <libxml/tree.h>
#include <hostcheck.h>

/* The library reads a node of any kind through xmlNode until it knows its type */
#define CHECK_FIELD(Kind, Field) \
    HOST_CHECK_MSG(offsetof(Kind, Field) == offsetof(xmlNode, Field), #Kind "." #Field " is at %zu, not at %zu", \
                   offsetof(Kind, Field), offsetof(xmlNode, Field))
#define CHECK_NODE(Kind) \
    do { \
        CHECK_FIELD(Kind, _private); \
        CHECK_FIELD(Kind, _private2); \
        CHECK_FIELD(Kind, type); \
        CHECK_FIELD(Kind, name); \
        CHECK_FIELD(Kind, children); \
        CHECK_FIELD(Kind, last); \
        CHECK_FIELD(Kind, parent); \
        CHECK_FIELD(Kind, next); \
        CHECK_FIELD(Kind, prev); \
        CHECK_FIELD(Kind, doc); \
    } while (0)

int main(void)
{
    CHECK_NODE(xmlDoc);
    CHECK_NODE(xmlDtd);
    CHECK_NODE(xmlAttr);
    CHECK_NODE(xmlElement);
    CHECK_NODE(xmlAttribute);
    CHECK_NODE(xmlEntity);
    CHECK_FIELD(xmlNs, type);
    return HOST_CHECK_DONE();
}
