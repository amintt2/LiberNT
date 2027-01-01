/*
 * Copyright 2019 Zebediah Figura
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301, USA
 */

#ifndef __WINE_WINE_HTTP_H
#define __WINE_WINE_HTTP_H

#include <windef.h>
#include <http.h>
#ifndef CTL_CODE
#include <winioctl.h>
#endif

#define IOCTL_HTTP_ADD_URL          CTL_CODE(FILE_DEVICE_UNKNOWN, 0x800, METHOD_BUFFERED, 0)
#define IOCTL_HTTP_REMOVE_URL       CTL_CODE(FILE_DEVICE_UNKNOWN, 0x801, METHOD_BUFFERED, 0)
/* These two return the size a request needs and the number of bytes sent, which can be more than the output buffer holds.
   With METHOD_BUFFERED the I/O manager would copy that many bytes */
#define IOCTL_HTTP_RECEIVE_REQUEST  CTL_CODE(FILE_DEVICE_UNKNOWN, 0x802, METHOD_OUT_DIRECT, 0)
#define IOCTL_HTTP_SEND_RESPONSE    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x803, METHOD_IN_DIRECT, 0)
#define IOCTL_HTTP_RECEIVE_BODY     CTL_CODE(FILE_DEVICE_UNKNOWN, 0x804, METHOD_BUFFERED, 0)
#define IOCTL_HTTP_SET_QUEUE_PROPERTY   CTL_CODE(FILE_DEVICE_UNKNOWN, 0x805, METHOD_BUFFERED, 0)
#define IOCTL_HTTP_QUERY_QUEUE_PROPERTY CTL_CODE(FILE_DEVICE_UNKNOWN, 0x806, METHOD_BUFFERED, 0)
#define IOCTL_HTTP_SET_URL_CONFIG   CTL_CODE(FILE_DEVICE_UNKNOWN, 0x807, METHOD_BUFFERED, 0)
#define IOCTL_HTTP_SHUTDOWN_QUEUE   CTL_CODE(FILE_DEVICE_UNKNOWN, 0x808, METHOD_BUFFERED, 0)
#define IOCTL_HTTP_CANCEL_REQUEST   CTL_CODE(FILE_DEVICE_UNKNOWN, 0x809, METHOD_BUFFERED, 0)
#define IOCTL_HTTP_WAIT_DISCONNECT  CTL_CODE(FILE_DEVICE_UNKNOWN, 0x80a, METHOD_BUFFERED, 0)

#define IOCTL_HTTP_ADD_FRAGMENT     CTL_CODE(FILE_DEVICE_UNKNOWN, 0x80b, METHOD_IN_DIRECT, 0)
#define IOCTL_HTTP_READ_FRAGMENT    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x80c, METHOD_OUT_DIRECT, 0)
#define IOCTL_HTTP_FLUSH_FRAGMENTS  CTL_CODE(FILE_DEVICE_UNKNOWN, 0x80d, METHOD_BUFFERED, 0)

#define IOCTL_HTTP_WAIT_DEMAND_START CTL_CODE(FILE_DEVICE_UNKNOWN, 0x80e, METHOD_BUFFERED, 0)

#define IOCTL_HTTP_FIND_URL_GROUP    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x80f, METHOD_BUFFERED, 0)
#define IOCTL_HTTP_CHECK_REQUEST     CTL_CODE(FILE_DEVICE_UNKNOWN, 0x810, METHOD_BUFFERED, 0)
#define IOCTL_HTTP_RECEIVE_CERTIFICATE CTL_CODE(FILE_DEVICE_UNKNOWN, 0x811, METHOD_BUFFERED, 0)

#define HTTP_VERSION_EA_NAME "HttpApiVersion"

struct http_version_ea_value
{
    HTTPAPI_VERSION version;
    ULONG flags;
};

struct http_version_ea
{
    ULONG next_entry_offset;
    UCHAR flags;
    UCHAR name_length;
    USHORT value_length;
    char name[sizeof(HTTP_VERSION_EA_NAME)];
    char value[sizeof(struct http_version_ea_value)];
};

struct http_url_config
{
    BOOL inactive;
    USHORT idle_connection;
    USHORT header_wait;
    USHORT entity_body;
    ULONG max_connections;
};

struct http_url_config_params
{
    HTTP_URL_GROUP_ID group;
    struct http_url_config config;
};

struct http_add_url_params
{
    HTTP_URL_CONTEXT context;
    HTTP_URL_GROUP_ID group;
    struct http_url_config config;
    char url[1];
};

struct http_receive_request_params
{
    ULONGLONG addr; /* user-mode buffer address */
    HTTP_REQUEST_ID id;
    ULONG flags;
    ULONG bits;
};

struct http_response
{
    HTTP_REQUEST_ID id;
    ULONG response_flags;
    int len;
    ULONG sent;
    BOOL reset;
    char buffer[1];
};

struct http_queue_property
{
    ULONG property;
    ULONG value;
};

struct http_add_fragment_params
{
    ULONG policy;
    ULONG seconds;
    char name[1];
};

struct http_read_fragment_params
{
    ULONGLONG offset;
    ULONGLONG length;
    char name[1];
};

struct http_flush_fragments_params
{
    ULONG flags;
    char name[1];
};

struct http_receive_body_params
{
    HTTP_REQUEST_ID id;
    ULONG bits;
    ULONG flags;
};

/* 32-bit and 64-bit programs send the same structures to the driver */
C_ASSERT(sizeof(struct http_version_ea_value) == 8);
C_ASSERT(sizeof(struct http_url_config_params) == 24);
C_ASSERT(FIELD_OFFSET(struct http_url_config_params, config) == 8);
C_ASSERT(FIELD_OFFSET(struct http_add_url_params, url) == 32);
C_ASSERT(sizeof(struct http_receive_request_params) == 24);
C_ASSERT(FIELD_OFFSET(struct http_response, buffer) == 24);
C_ASSERT(sizeof(struct http_queue_property) == 8);
C_ASSERT(FIELD_OFFSET(struct http_add_fragment_params, name) == 8);
C_ASSERT(FIELD_OFFSET(struct http_read_fragment_params, name) == 16);
C_ASSERT(FIELD_OFFSET(struct http_flush_fragments_params, name) == 4);
C_ASSERT(sizeof(struct http_receive_body_params) == 16);

#endif
