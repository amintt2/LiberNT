/*
 * PROJECT:     LiberNT headers
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     LsaManageSidNameMapping, which no SDK header declares
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

typedef enum _LSA_SID_NAME_MAPPING_OPERATION_TYPE
{
    LsaSidNameMappingOperation_Add,
    LsaSidNameMappingOperation_Remove,
    LsaSidNameMappingOperation_AddMultiple
} LSA_SID_NAME_MAPPING_OPERATION_TYPE;

typedef enum _LSA_SID_NAME_MAPPING_OPERATION_ERROR
{
    LsaSidNameMappingOperation_Success,
    LsaSidNameMappingOperation_NonMappingError,
    LsaSidNameMappingOperation_NameCollision,
    LsaSidNameMappingOperation_SidCollision,
    LsaSidNameMappingOperation_DomainNotFound,
    LsaSidNameMappingOperation_DomainSidPrefixMismatch,
    LsaSidNameMappingOperation_MappingNotFound
} LSA_SID_NAME_MAPPING_OPERATION_ERROR;

typedef struct _LSA_SID_NAME_MAPPING_OPERATION_ADD_INPUT
{
    UNICODE_STRING DomainName;
    UNICODE_STRING AccountName;
    PSID Sid;
    ULONG Flags;
} LSA_SID_NAME_MAPPING_OPERATION_ADD_INPUT;

typedef struct _LSA_SID_NAME_MAPPING_OPERATION_REMOVE_INPUT
{
    UNICODE_STRING DomainName;
    UNICODE_STRING AccountName;
} LSA_SID_NAME_MAPPING_OPERATION_REMOVE_INPUT;

typedef union _LSA_SID_NAME_MAPPING_OPERATION_INPUT
{
    LSA_SID_NAME_MAPPING_OPERATION_ADD_INPUT AddInput;
    LSA_SID_NAME_MAPPING_OPERATION_REMOVE_INPUT RemoveInput;
} LSA_SID_NAME_MAPPING_OPERATION_INPUT, *PLSA_SID_NAME_MAPPING_OPERATION_INPUT;

typedef struct _LSA_SID_NAME_MAPPING_OPERATION_GENERIC_OUTPUT
{
    LSA_SID_NAME_MAPPING_OPERATION_ERROR ErrorCode;
} LSA_SID_NAME_MAPPING_OPERATION_GENERIC_OUTPUT;

typedef union _LSA_SID_NAME_MAPPING_OPERATION_OUTPUT
{
    LSA_SID_NAME_MAPPING_OPERATION_GENERIC_OUTPUT AddOutput;
    LSA_SID_NAME_MAPPING_OPERATION_GENERIC_OUTPUT RemoveOutput;
} LSA_SID_NAME_MAPPING_OPERATION_OUTPUT, *PLSA_SID_NAME_MAPPING_OPERATION_OUTPUT;

NTSTATUS
WINAPI
LsaManageSidNameMapping(
    _In_ LSA_SID_NAME_MAPPING_OPERATION_TYPE OpType,
    _In_ PLSA_SID_NAME_MAPPING_OPERATION_INPUT OpInput,
    _Out_ PLSA_SID_NAME_MAPPING_OPERATION_OUTPUT *OpOutput);
