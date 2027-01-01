/*
 * PROJECT:         ReactOS api tests
 * LICENSE:         See COPYING in the top level directory
 * PURPOSE:         Test for NtCreateFile
 * PROGRAMMER:      Aleksandar Andrejevic <theflash AT sdf DOT lonestar DOT org>
 */

#include "precomp.h"

#ifndef FILE_CONTAINS_EXTENDED_CREATE_INFORMATION
#define FILE_CONTAINS_EXTENDED_CREATE_INFORMATION 0x10000000
#endif

typedef struct
{
    LONGLONG Flags;
    PVOID EaBuffer;
    ULONG EaLength;
    PVOID DualOplockKeys;
} TEST_EXTENDED_CREATE;

static NTSTATUS OpenExtended(PVOID Buffer, ULONG Length)
{
    UNICODE_STRING Name = RTL_CONSTANT_STRING(L"\\SystemRoot");
    OBJECT_ATTRIBUTES Attributes;
    IO_STATUS_BLOCK StatusBlock;
    HANDLE FileHandle;
    NTSTATUS Status;

    InitializeObjectAttributes(&Attributes, &Name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    Status = NtCreateFile(&FileHandle, FILE_READ_ATTRIBUTES | SYNCHRONIZE, &Attributes, &StatusBlock, NULL, 0,
                          FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, FILE_OPEN,
                          FILE_CONTAINS_EXTENDED_CREATE_INFORMATION | FILE_SYNCHRONOUS_IO_NONALERT, Buffer, Length);
    if (NT_SUCCESS(Status))
        NtClose(FileHandle);
    return Status;
}

static void Test_ExtendedCreate(void)
{
    TEST_EXTENDED_CREATE Information = { 0 };
    GUID Keys[2] = { { 1 }, { 2 } };

    ok_hex(OpenExtended(&Information, sizeof(Information)), STATUS_SUCCESS);
    Information.Flags = 1;
    ok_hex(OpenExtended(&Information, sizeof(Information)), STATUS_SUCCESS);
    Information.Flags = 2;
    Information.DualOplockKeys = Keys;
    ok_hex(OpenExtended(&Information, sizeof(Information)), STATUS_SUCCESS);
    ok_hex(OpenExtended(&Information, FIELD_OFFSET(TEST_EXTENDED_CREATE, DualOplockKeys)), STATUS_SUCCESS);

    ok_hex(OpenExtended(NULL, 0), STATUS_INVALID_PARAMETER);
    ok_hex(OpenExtended(&Information, 4), STATUS_INVALID_PARAMETER);
    Information.DualOplockKeys = (PVOID)(ULONG_PTR)8;
    ok_hex(OpenExtended(&Information, sizeof(Information)), STATUS_ACCESS_VIOLATION);
    Information.DualOplockKeys = NULL;
    Information.EaBuffer = (PVOID)(ULONG_PTR)8;
    Information.EaLength = 16;
    ok_hex(OpenExtended(&Information, sizeof(Information)), STATUS_ACCESS_VIOLATION);
}

START_TEST(NtCreateFile)
{
    NTSTATUS Status;
    HANDLE FileHandle;
    IO_STATUS_BLOCK StatusBlock;

    Status = NtCreateFile(&FileHandle,
                          FILE_READ_DATA,
                          (POBJECT_ATTRIBUTES)(ULONG_PTR)0xCCCCCCCCCCCCCCC8ULL,
                          &StatusBlock,
                          NULL,
                          FILE_ATTRIBUTE_NORMAL,
                          FILE_SHARE_READ,
                          FILE_OPEN_IF,
                          FILE_NON_DIRECTORY_FILE,
                          NULL,
                          0);

    ok_hex(Status, STATUS_ACCESS_VIOLATION);

    Status = NtCreateFile(&FileHandle,
                          FILE_READ_DATA,
                          (POBJECT_ATTRIBUTES)(ULONG_PTR)0xCCCCCCCCCCCCCCCFULL,
                          &StatusBlock,
                          NULL,
                          FILE_ATTRIBUTE_NORMAL,
                          FILE_SHARE_READ,
                          FILE_OPEN_IF,
                          FILE_NON_DIRECTORY_FILE,
                          NULL,
                          0);

    ok_hex(Status, STATUS_DATATYPE_MISALIGNMENT);

    Test_ExtendedCreate();
}
