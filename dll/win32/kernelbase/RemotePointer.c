/*
 * PROJECT:     LiberNT KernelBase
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Pointers encoded with the cookie of another process
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <windows.h>
#include <winternl.h>

static
ULONG_PTR
RotateRight(
    _In_ ULONG_PTR Value,
    _In_ ULONG Count,
    _In_ BOOL Narrow)
{
    if (Narrow)
        return _rotr((ULONG)Value, Count % 32);
#ifdef _WIN64
    return _rotr64(Value, Count % 64);
#else
    return _rotr(Value, Count % 32);
#endif
}

static
HRESULT
QueryCookie(
    _In_ HANDLE Process,
    _Out_ PULONG Cookie,
    _Out_ PBOOL Narrow)
{
    ULONG_PTR Wow64 = 0;
    NTSTATUS Status;

    Status = NtQueryInformationProcess(Process, ProcessCookie, Cookie, sizeof(*Cookie), NULL);
    if (NT_SUCCESS(Status))
        Status = NtQueryInformationProcess(Process, ProcessWow64Information, &Wow64, sizeof(Wow64), NULL);
    *Narrow = Wow64 != 0;
    return NT_SUCCESS(Status) ? S_OK : HRESULT_FROM_WIN32(RtlNtStatusToDosError(Status));
}

HRESULT
WINAPI
EncodeRemotePointer(
    _In_ HANDLE ProcessHandle,
    _In_opt_ PVOID Ptr,
    _Out_ PVOID *EncodedPtr)
{
    ULONG Cookie;
    BOOL Narrow;
    HRESULT Result;

    if (EncodedPtr == NULL)
        return E_INVALIDARG;
    Result = QueryCookie(ProcessHandle, &Cookie, &Narrow);
    if (SUCCEEDED(Result))
        *EncodedPtr = (PVOID)RotateRight((ULONG_PTR)Ptr ^ Cookie, Cookie, Narrow);
    return Result;
}

HRESULT
WINAPI
DecodeRemotePointer(
    _In_ HANDLE ProcessHandle,
    _In_opt_ PVOID Ptr,
    _Out_ PVOID *DecodedPtr)
{
    ULONG Cookie;
    BOOL Narrow;
    HRESULT Result;

    if (DecodedPtr == NULL)
        return E_INVALIDARG;
    Result = QueryCookie(ProcessHandle, &Cookie, &Narrow);
    if (SUCCEEDED(Result))
        *DecodedPtr = (PVOID)(RotateRight((ULONG_PTR)Ptr, 0 - Cookie, Narrow) ^ Cookie);
    return Result;
}
