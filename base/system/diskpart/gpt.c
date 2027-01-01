/*
 * PROJECT:         ReactOS DiskPart
 * LICENSE:         GPL - See COPYING in the top level directory
 * FILE:            base/system/diskpart/gpt.c
 * PURPOSE:         Manages all the partitions of the OS in an interactive way.
 * PROGRAMMERS:     Lee Schroeder
 */

#include "diskpart.h"

#define NDEBUG
#include <debug.h>


EXIT_CODE
gpt_main(
    _In_ INT argc,
    _In_ PWSTR *argv)
{
    ULONGLONG ullAttributes = 0ULL;
    PWSTR pszSuffix = NULL;
    INT i;
    NTSTATUS Status;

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

    if (CurrentDisk->PartitionStyle != PARTITION_STYLE_GPT)
    {
        return RefuseChange(IDS_CREATE_PARTITION_INVALID_STYLE);
    }

    for (i = 1; i < argc; i++)
    {
        if (HasPrefix(argv[i], L"attributes=", &pszSuffix))
        {
            /* attributes=<N> */
            DPRINT("Attributes: %s\n", pszSuffix);

            ullAttributes = _wcstoui64(pszSuffix, NULL, 0);
            if ((ullAttributes == 0) && (errno == ERANGE))
            {
                return RefuseChange(IDS_ERROR_INVALID_ARGS);
            }
        }
        else if (_wcsicmp(argv[i], L"noerr") != 0)
        {
            return RefuseChange(IDS_ERROR_INVALID_ARGS);
        }
    }

    DPRINT("Attributes: 0x%I64x\n", ullAttributes);
    CurrentPartition->Gpt.Attributes = ullAttributes;
    CurrentDisk->Dirty = TRUE;

    UpdateGptDiskLayout(CurrentDisk, FALSE);
    Status = WriteGptPartitions(CurrentDisk);
    if (!NT_SUCCESS(Status))
    {
        return FailChange(Status, IDS_GPT_FAIL);
    }

    ConResPuts(StdOut, IDS_GPT_SUCCESS);

    return EXIT_SUCCESS;
}
