/*
 * PROJECT:         ReactOS DiskPart
 * LICENSE:         GPL - See COPYING in the top level directory
 * FILE:            base/system/diskpart/remove.c
 * PURPOSE:         Manages all the partitions of the OS in an interactive way.
 * PROGRAMMERS:     Lee Schroeder
 */

#include "diskpart.h"

#define NDEBUG
#include <debug.h>

EXIT_CODE
remove_main(
    _In_ INT argc,
    _In_ PWSTR *argv)
{
    PWSTR pszSuffix = NULL;
    WCHAR DriveLetter = UNICODE_NULL;
    INT i, nExclusive = 0;
    BOOL bResult;
    NTSTATUS Status;

    DPRINT("remove_main()\n");

    if (!IsFocusCertain())
        return FOCUS_FAILURE;

    if (CurrentVolume == NULL)
    {
        ConResPuts(StdOut, IDS_SELECT_NO_VOLUME);
        return FOCUS_FAILURE;
    }

    if (CurrentVolume->DriveLetter == UNICODE_NULL)
    {
        return RefuseChange(IDS_REMOVE_NO_LETTER);
    }

    for (i = 1; i < argc; i++)
    {
        if (HasPrefix(argv[i], L"letter=", &pszSuffix))
        {
            if (wcslen(pszSuffix) == 1)
            {
                DriveLetter = towupper(*pszSuffix);
                nExclusive++;
            }
            else
            {
                return RefuseChange(IDS_ERROR_INVALID_ARGS);
            }
        }
        else if (HasPrefix(argv[i], L"mount=", &pszSuffix))
        {
            DPRINT("Mount\n", pszSuffix);
            ConPuts(StdOut, L"The MOUNT option is not supported yet!\n");

            /* Without it the command would change the drive letter, which nobody asked for */
            return RefuseChange(IDS_ERROR_INVALID_ARGS);
        }
        else if (_wcsicmp(argv[i], L"all") == 0)
        {
            ConPuts(StdOut, L"The ALL option is not supported yet!\n");
            nExclusive++;
        }
        else if (_wcsicmp(argv[i], L"dismount") == 0)
        {
            ConPuts(StdOut, L"The DISMOUNT option is not supported yet!\n");
        }
        else if (_wcsicmp(argv[i], L"noerr") == 0)
        {
            /* noerr - See InterpretCmd() */
        }
        else
        {
            return RefuseChange(IDS_ERROR_INVALID_ARGS);
        }
    }

    if (IsChangeRefused(NULL, NULL, CurrentVolume, IDS_ASSIGN_SYSTEM_VOLUME))
        return FOCUS_FAILURE;

    if (nExclusive > 1)
    {
        return RefuseChange(IDS_ERROR_INVALID_ARGS);
    }

    DPRINT("VolumeName: %S\n", CurrentVolume->VolumeName);
    DPRINT("DeviceName: %S\n", CurrentVolume->DeviceName);
    DPRINT("DriveLetter: %C\n", CurrentVolume->DriveLetter);

    if (DriveLetter != UNICODE_NULL)
    {
        DPRINT1("DriveLetter: %C\n", DriveLetter);

        if ((DriveLetter < L'C') || (DriveLetter > L'Z'))
        {
            return RefuseChange(IDS_ASSIGN_INVALID_LETTER);
        }

        if (DriveLetter != CurrentVolume->DriveLetter)
        {
            return RefuseChange(IDS_REMOVE_WRONG_LETTER);
        }
    }
    else
    {
        DriveLetter = CurrentVolume->DriveLetter;
    }

    if (DriveLetter == UNICODE_NULL)
        return RefuseChange(IDS_REMOVE_FAIL);

    /* The letter can belong to another volume by now */
    Status = VerifyDriveLetter(CurrentVolume, DriveLetter);
    if (!NT_SUCCESS(Status))
        return FailVolumeChange(Status, IDS_REMOVE_FAIL);

    bResult = DeleteDriveLetter(DriveLetter);
    if (bResult == FALSE)
    {
        return FailVolumeChange(STATUS_UNSUCCESSFUL, IDS_REMOVE_FAIL);
    }

    CurrentVolume->DriveLetter = UNICODE_NULL;
    ConResPuts(StdOut, IDS_REMOVE_SUCCESS);

    return EXIT_SUCCESS;
}
