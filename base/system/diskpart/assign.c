/*
 * PROJECT:         ReactOS DiskPart
 * LICENSE:         GPL - See COPYING in the top level directory
 * FILE:            base/system/diskpart/assign.c
 * PURPOSE:         Manages all the partitions of the OS in an interactive way.
 * PROGRAMMERS:     Lee Schroeder
 */

#include "diskpart.h"

#define NDEBUG
#include <debug.h>

EXIT_CODE
assign_main(
    _In_ INT argc,
    _In_ LPWSTR *argv)
{
    PWSTR pszSuffix = NULL;
    WCHAR DriveLetter = UNICODE_NULL;
    INT i, nExclusive = 0;
    BOOL bResult, bRemoved = FALSE;
    NTSTATUS Status;

    DPRINT1("assign_main()\n");

    if (!IsFocusCertain())
        return FOCUS_FAILURE;

    if (CurrentVolume == NULL)
    {
        ConResPuts(StdOut, IDS_SELECT_NO_VOLUME);
        return FOCUS_FAILURE;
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

    DPRINT1("VolumeName: %S\n", CurrentVolume->VolumeName);
    DPRINT1("DeviceName: %S\n", CurrentVolume->DeviceName);
    DPRINT1("DriveLetter: %C\n", CurrentVolume->DriveLetter);

    if (DriveLetter != UNICODE_NULL)
    {
        DPRINT1("DriveLetter: %C\n", DriveLetter);

        if ((DriveLetter < L'C') || (DriveLetter > L'Z'))
        {
            return RefuseChange(IDS_ASSIGN_INVALID_LETTER);
        }

        if (DriveLetter == CurrentVolume->DriveLetter)
        {
            ConResPuts(StdOut, IDS_ASSIGN_ALREADY_ASSIGNED);
            return EXIT_SUCCESS;
        }
    }

    if (CurrentVolume->DriveLetter != UNICODE_NULL)
    {
        /* Remove the current drive letter, but only if it is still this volume's */
        Status = VerifyDriveLetter(CurrentVolume, CurrentVolume->DriveLetter);
        if (!NT_SUCCESS(Status))
            return FailVolumeChange(Status, IDS_ASSIGN_FAIL);

        bResult = DeleteDriveLetter(CurrentVolume->DriveLetter);
        if (bResult == FALSE)
        {
            return FailVolumeChange(STATUS_UNSUCCESSFUL, IDS_ASSIGN_FAIL);
        }

        CurrentVolume->DriveLetter = UNICODE_NULL;
        bRemoved = TRUE;
    }

    Status = VerifyVolume(CurrentVolume);
    if (!NT_SUCCESS(Status))
        return FailVolumeChange(bRemoved ? STATUS_UNSUCCESSFUL : Status, IDS_ASSIGN_FAIL);

    if (DriveLetter != UNICODE_NULL)
    {
        /* Assign the new drive letter */
        bResult = AssignDriveLetter(CurrentVolume->DeviceName,
                                    DriveLetter);
        if (bResult == FALSE)
        {
            return FailVolumeChange(STATUS_UNSUCCESSFUL, IDS_ASSIGN_FAIL);
        }

        CurrentVolume->DriveLetter = DriveLetter;
    }
    else
    {
        bResult = AssignNextDriveLetter(CurrentVolume->DeviceName,
                                        &CurrentVolume->DriveLetter);
        if (bResult == FALSE)
        {
            return FailVolumeChange(STATUS_UNSUCCESSFUL, IDS_ASSIGN_FAIL);
        }

        if (CurrentVolume->DriveLetter == UNICODE_NULL)
        {
            return FailVolumeChange(STATUS_UNSUCCESSFUL, IDS_ASSIGN_NO_MORE_LETTER);
        }
    }

    ConResPuts(StdOut, IDS_ASSIGN_SUCCESS);

    return EXIT_SUCCESS;
}
