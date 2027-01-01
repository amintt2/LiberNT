/*
 * PROJECT:     LiberNT Advanced API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Mark the operations of an application for the prefetcher
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <advapi32.h>

/*
 * TODO: Record the file accesses of the operation, there is no prefetcher yet.
 * The call is only a hint, and its documented result is TRUE for all valid parameters.
 */
BOOL
WINAPI
OperationStart(
    _In_ OPERATION_START_PARAMETERS *OperationStartParams)
{
    if (OperationStartParams == NULL || OperationStartParams->Version != OPERATION_API_VERSION ||
        (OperationStartParams->Flags & ~OPERATION_START_TRACE_CURRENT_THREAD))
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    return TRUE;
}

BOOL
WINAPI
OperationEnd(
    _In_ OPERATION_END_PARAMETERS *OperationEndParams)
{
    if (OperationEndParams == NULL || OperationEndParams->Version != OPERATION_API_VERSION ||
        (OperationEndParams->Flags & ~OPERATION_END_DISCARD))
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    return TRUE;
}
