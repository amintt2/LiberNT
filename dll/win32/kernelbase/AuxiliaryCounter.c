/*
 * PROJECT:     LiberNT KernelBase
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Conversion between the performance counter and the auxiliary counter
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <ntstatus.h>
#define WIN32_NO_STATUS
#include <windows.h>
#include <winternl.h>

static
HRESULT
ConvertCounter(
    _In_ BOOL FromAuxiliary,
    _In_ ULONGLONG Value,
    _Out_ PULONGLONG Converted,
    _Out_opt_ PULONGLONG ConversionError)
{
    NTSTATUS Status;

    Status = NtConvertBetweenAuxiliaryCounterAndPerformanceCounter(FromAuxiliary, &Value, Converted, ConversionError);
    if (NT_SUCCESS(Status))
        return S_OK;
    if (Status == STATUS_NOT_SUPPORTED || Status == STATUS_NOT_IMPLEMENTED)
        return E_NOTIMPL;
    if (Status == STATUS_INVALID_PARAMETER)
        return E_BOUNDS;
    return HRESULT_FROM_WIN32(RtlNtStatusToDosError(Status));
}

HRESULT
WINAPI
ConvertAuxiliaryCounterToPerformanceCounter(
    _In_ ULONGLONG AuxiliaryCounterValue,
    _Out_ PULONGLONG PerformanceCounterValue,
    _Out_opt_ PULONGLONG ConversionError)
{
    return ConvertCounter(TRUE, AuxiliaryCounterValue, PerformanceCounterValue, ConversionError);
}

HRESULT
WINAPI
ConvertPerformanceCounterToAuxiliaryCounter(
    _In_ ULONGLONG PerformanceCounterValue,
    _Out_ PULONGLONG AuxiliaryCounterValue,
    _Out_opt_ PULONGLONG ConversionError)
{
    return ConvertCounter(FALSE, PerformanceCounterValue, AuxiliaryCounterValue, ConversionError);
}

/* No system call gives the frequency, so it is the distance of two conversions one second apart */
HRESULT
WINAPI
QueryAuxiliaryCounterFrequency(
    _Out_ PULONGLONG AuxiliaryCounterFrequency)
{
    LARGE_INTEGER Now, Second;
    ULONGLONG First, Last;
    HRESULT Result;

    QueryPerformanceFrequency(&Second);
    QueryPerformanceCounter(&Now);
    Result = ConvertCounter(FALSE, Now.QuadPart, &First, NULL);
    if (SUCCEEDED(Result))
        Result = ConvertCounter(FALSE, Now.QuadPart + Second.QuadPart, &Last, NULL);
    if (SUCCEEDED(Result))
        *AuxiliaryCounterFrequency = Last - First;
    return Result;
}
