/*
 * PROJECT:         ReactOS DiskPart
 * LICENSE:         GPL - See COPYING in the top level directory
 * FILE:            base/system/diskpart/setid.c
 * PURPOSE:         Manages all the partitions of the OS in an interactive way.
 * PROGRAMMERS:     Lee Schroeder
 */

#include "diskpart.h"

#define NDEBUG
#include <debug.h>


EXIT_CODE
setid_main(
    _In_ INT argc,
    _In_ PWSTR *argv)
{
    INT i, length;
    PWSTR pszSuffix, pszId = NULL;
    NTSTATUS Status;

    DPRINT("SetId()\n");

    if (!IsFocusCertain())
        return FOCUS_FAILURE;

    if (CurrentDisk == NULL)
    {
        ConResPuts(StdOut, IDS_SELECT_NO_DISK);
        return FOCUS_FAILURE;
    }

    if (CurrentPartition == NULL)
    {
        ConResPuts(StdOut, IDS_SELECT_NO_PARTITION);
        return FOCUS_FAILURE;
    }

    for (i = 1; i < argc; i++)
    {
        if (HasPrefix(argv[i], L"id=", &pszSuffix))
        {
            /* id=<Byte>|<GUID> */
            DPRINT("ID : %s\n", pszSuffix);
            pszId = pszSuffix;
        }
        else if (_wcsicmp(argv[i], L"noerr") == 0)
        {
            /* noerr - See InterpretCmd() */
        }
        else if (_wcsicmp(argv[i], L"override") == 0)
        {
            /* override */
            DPRINT("OVERRIDE\n");
            ConPuts(StdOut, L"The OVERRIDE option is not supported yet!\n");
        }
        else
        {
            return RefuseChange(IDS_ERROR_INVALID_ARGS);
        }
    }

    if (pszId == NULL)
        return RefuseChange(IDS_ERROR_INVALID_ARGS);

    if (CurrentDisk->PartitionStyle == PARTITION_STYLE_GPT)
    {
        GUID TypeId;

        if (!StringToGUID(&TypeId, pszId))
            return RefuseChange(IDS_ERROR_INVALID_ARGS);

        CurrentPartition->Gpt.PartitionType = TypeId;
        CurrentDisk->Dirty = TRUE;
        UpdateGptDiskLayout(CurrentDisk, FALSE);
        Status = WriteGptPartitions(CurrentDisk);
        if (!NT_SUCCESS(Status))
        {
            return FailChange(Status, IDS_SETID_FAIL);
        }
    }
    else if (CurrentDisk->PartitionStyle == PARTITION_STYLE_MBR)
    {
        UCHAR PartitionType = 0;

        length = wcslen(pszId);
        if (length == 0)
        {
            return RefuseChange(IDS_ERROR_INVALID_ARGS);
        }

        if (length > 2)
        {
            return RefuseChange(IDS_SETID_INVALID_FORMAT);
        }

        PartitionType = (UCHAR)wcstoul(pszId, NULL, 16);
        if (!IsHexString(pszId))
        {
            return RefuseChange(IDS_SETID_INVALID_FORMAT);
        }

        /* A partition of type 0 is no longer in the table */
        if (PartitionType == PARTITION_ENTRY_UNUSED || PartitionType == 0x42)
        {
            return RefuseChange(IDS_SETID_INVALID_TYPE);
        }

        CurrentPartition->Mbr.PartitionType = PartitionType;
        CurrentDisk->Dirty = TRUE;
        UpdateMbrDiskLayout(CurrentDisk);
        Status = WriteMbrPartitions(CurrentDisk);
        if (!NT_SUCCESS(Status))
        {
            return FailChange(Status, IDS_SETID_FAIL);
        }
    }

    ConResPuts(StdOut, IDS_SETID_SUCCESS);

    return EXIT_SUCCESS;
}
