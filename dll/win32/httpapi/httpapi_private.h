/*
 * PROJECT:     LiberNT HTTP Server API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Internal declarations
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#ifndef HTTPAPI_LINKAGE
#define HTTPAPI_LINKAGE
#endif
#include "wine/http.h"
#include "winternl.h"

enum config_change
{
    CONFIG_SET,
    CONFIG_UPDATE,
    CONFIG_DELETE,
};

ULONG change_config_record(HTTP_SERVICE_CONFIG_ID type, const void *config, ULONG length, enum config_change change);
ULONG query_config_record(HTTP_SERVICE_CONFIG_ID type, const void *query, ULONG query_length, void *buffer,
        ULONG size, ULONG *ret_length);
