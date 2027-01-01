/*
 * PROJECT:     LiberNT KernelBase
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     User-mode CPU-set information query
 * COPYRIGHT:   Copyright 2026 Ahmed Arif <arif.ing@outlook.com>
 */

#include <windows.h>
#include <winternl.h>

BOOL
WINAPI
GetSystemCpuSetInformation(
    _Out_writes_bytes_to_opt_(BufferLength, *ReturnedLength) PSYSTEM_CPU_SET_INFORMATION Information,
    _In_ ULONG BufferLength,
    _Out_ PULONG ReturnedLength,
    _In_opt_ HANDLE Process,
    _Reserved_ ULONG Flags)
{
    NTSTATUS Status;

    *ReturnedLength = 0;
    if (Flags)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    Status = NtQuerySystemInformationEx(SystemCpuSetInformation, &Process, sizeof(Process), Information, BufferLength, ReturnedLength);
    if (!NT_SUCCESS(Status))
    {
        RtlSetLastWin32Error(RtlNtStatusToDosError(Status));
        return FALSE;
    }

    return TRUE;
}

static
BOOL
BasepCpuSetIdsLength(
    _In_opt_ const ULONG *CpuSetIds,
    _In_ ULONG CpuSetIdCount,
    _Out_ PULONG Length)
{
    *Length = 0;

    if ((CpuSetIds == NULL && CpuSetIdCount != 0) ||
        CpuSetIdCount > MAXDWORD / sizeof(ULONG))
    {
        RtlSetLastWin32Error(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    *Length = CpuSetIdCount * sizeof(ULONG);
    return TRUE;
}

static
BOOL
BasepFinishCpuSetQuery(
    _In_ NTSTATUS Status,
    _In_ ULONG ReturnLength,
    _Out_ PULONG RequiredIdCount)
{
    *RequiredIdCount = ReturnLength / sizeof(ULONG);

    if (!NT_SUCCESS(Status))
    {
        RtlSetLastWin32Error(RtlNtStatusToDosError(Status));
        return FALSE;
    }

    return TRUE;
}

static
BOOL
BasepFinishCpuSetChange(
    _In_ NTSTATUS Status)
{
    if (!NT_SUCCESS(Status))
    {
        RtlSetLastWin32Error(RtlNtStatusToDosError(Status));
        return FALSE;
    }

    return TRUE;
}

BOOL
WINAPI
GetProcessDefaultCpuSets(
    _In_ HANDLE Process,
    _Out_writes_to_opt_(CpuSetIdCount, *RequiredIdCount) PULONG CpuSetIds,
    _In_ ULONG CpuSetIdCount,
    _Always_(_Out_) PULONG RequiredIdCount)
{
    ULONG Length, ReturnLength = 0;
    NTSTATUS Status;

    *RequiredIdCount = 0;
    if (!BasepCpuSetIdsLength(CpuSetIds, CpuSetIdCount, &Length))
        return FALSE;

    Status = NtQueryInformationProcess(Process, ProcessDefaultCpuSetsInformation, CpuSetIds, Length, &ReturnLength);
    return BasepFinishCpuSetQuery(Status, ReturnLength, RequiredIdCount);
}

BOOL
WINAPI
SetProcessDefaultCpuSets(
    _In_ HANDLE Process,
    _In_reads_opt_(CpuSetIdCount) const ULONG *CpuSetIds,
    _In_ ULONG CpuSetIdCount)
{
    ULONG Length;

    if (!BasepCpuSetIdsLength(CpuSetIds, CpuSetIdCount, &Length))
        return FALSE;

    return BasepFinishCpuSetChange(NtSetInformationProcess(Process, ProcessDefaultCpuSetsInformation, (PVOID)CpuSetIds, Length));
}

BOOL
WINAPI
GetThreadSelectedCpuSets(
    _In_ HANDLE Thread,
    _Out_writes_to_opt_(CpuSetIdCount, *RequiredIdCount) PULONG CpuSetIds,
    _In_ ULONG CpuSetIdCount,
    _Always_(_Out_) PULONG RequiredIdCount)
{
    ULONG Length, ReturnLength = 0;
    NTSTATUS Status;

    *RequiredIdCount = 0;
    if (!BasepCpuSetIdsLength(CpuSetIds, CpuSetIdCount, &Length))
        return FALSE;

    Status = NtQueryInformationThread(Thread, ThreadSelectedCpuSets, CpuSetIds, Length, &ReturnLength);
    return BasepFinishCpuSetQuery(Status, ReturnLength, RequiredIdCount);
}

BOOL
WINAPI
SetThreadSelectedCpuSets(
    _In_ HANDLE Thread,
    _In_reads_(CpuSetIdCount) const ULONG *CpuSetIds,
    _In_ ULONG CpuSetIdCount)
{
    ULONG Length;

    if (!BasepCpuSetIdsLength(CpuSetIds, CpuSetIdCount, &Length))
        return FALSE;

    return BasepFinishCpuSetChange(NtSetInformationThread(Thread, ThreadSelectedCpuSets, (PVOID)CpuSetIds, Length));
}

static
PSYSTEM_CPU_SET_INFORMATION
BasepQueryCpuSets(
    _Out_ PULONG Length)
{
    PSYSTEM_CPU_SET_INFORMATION Sets = NULL;

    *Length = 0;
    while (!GetSystemCpuSetInformation(Sets, *Length, Length, NULL, 0))
    {
        if (Sets != NULL)
            HeapFree(GetProcessHeap(), 0, Sets);
        if (GetLastError() != ERROR_INSUFFICIENT_BUFFER)
            return NULL;
        Sets = HeapAlloc(GetProcessHeap(), 0, *Length);
        if (Sets == NULL)
        {
            RtlSetLastWin32Error(ERROR_NOT_ENOUGH_MEMORY);
            return NULL;
        }
    }

    return Sets;
}

#define NEXT_CPU_SET(Set) ((PSYSTEM_CPU_SET_INFORMATION)((PUCHAR)(Set) + (Set)->Size))

static
BOOL
BasepGetCpuSetMasks(
    _In_ HANDLE Object,
    _In_ BOOL (WINAPI *Query)(HANDLE, PULONG, ULONG, PULONG),
    _Out_writes_to_opt_(MaskCount, *RequiredMaskCount) PGROUP_AFFINITY Masks,
    _In_ USHORT MaskCount,
    _Out_ PUSHORT RequiredMaskCount)
{
    PSYSTEM_CPU_SET_INFORMATION Sets, Set, End;
    ULONG Index, Length, IdCount = 0;
    PULONG Ids = NULL;
    USHORT Group, Groups, Used = 0;
    KAFFINITY Mask;
    DWORD Error;

    *RequiredMaskCount = 0;
    if (Masks == NULL && MaskCount != 0)
    {
        RtlSetLastWin32Error(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    while (!Query(Object, Ids, IdCount, &IdCount))
    {
        Error = GetLastError();
        if (Ids != NULL)
            HeapFree(GetProcessHeap(), 0, Ids);
        if (Error != ERROR_INSUFFICIENT_BUFFER)
        {
            RtlSetLastWin32Error(Error);
            return FALSE;
        }
        Ids = HeapAlloc(GetProcessHeap(), 0, IdCount * sizeof(ULONG));
        if (Ids == NULL)
        {
            RtlSetLastWin32Error(ERROR_NOT_ENOUGH_MEMORY);
            return FALSE;
        }
    }
    if (IdCount == 0)
    {
        if (Ids != NULL)
            HeapFree(GetProcessHeap(), 0, Ids);
        return TRUE;
    }

    Sets = BasepQueryCpuSets(&Length);
    if (Sets == NULL)
    {
        Error = GetLastError();
        HeapFree(GetProcessHeap(), 0, Ids);
        RtlSetLastWin32Error(Error);
        return FALSE;
    }
    End = (PSYSTEM_CPU_SET_INFORMATION)((PUCHAR)Sets + Length);

    Groups = GetMaximumProcessorGroupCount();
    for (Group = 0; Group < Groups; Group++)
    {
        Mask = 0;
        for (Set = Sets; Set < End; Set = NEXT_CPU_SET(Set))
        {
            if (Set->Type != CpuSetInformation || Set->CpuSet.Group != Group)
                continue;
            for (Index = 0; Index < IdCount && Ids[Index] != Set->CpuSet.Id; Index++)
                ;
            if (Index < IdCount)
                Mask |= (KAFFINITY)1 << Set->CpuSet.LogicalProcessorIndex;
        }
        if (Mask == 0)
            continue;
        if (Used < MaskCount)
        {
            RtlZeroMemory(&Masks[Used], sizeof(Masks[Used]));
            Masks[Used].Mask = Mask;
            Masks[Used].Group = Group;
        }
        Used++;
    }

    HeapFree(GetProcessHeap(), 0, Sets);
    HeapFree(GetProcessHeap(), 0, Ids);
    *RequiredMaskCount = Used;
    if (Used > MaskCount)
    {
        RtlSetLastWin32Error(ERROR_INSUFFICIENT_BUFFER);
        return FALSE;
    }
    return TRUE;
}

static
BOOL
BasepSetCpuSetMasks(
    _In_ HANDLE Object,
    _In_ BOOL (WINAPI *Change)(HANDLE, const ULONG *, ULONG),
    _In_reads_opt_(MaskCount) const GROUP_AFFINITY *Masks,
    _In_ USHORT MaskCount)
{
    PSYSTEM_CPU_SET_INFORMATION Sets, Set, End;
    ULONG Length, IdCount = 0;
    PULONG Ids;
    USHORT Index;
    DWORD Error;
    BOOL Result;

    if (Masks == NULL && MaskCount != 0)
    {
        RtlSetLastWin32Error(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (MaskCount == 0)
        return Change(Object, NULL, 0);

    Sets = BasepQueryCpuSets(&Length);
    if (Sets == NULL)
        return FALSE;
    End = (PSYSTEM_CPU_SET_INFORMATION)((PUCHAR)Sets + Length);
    Ids = HeapAlloc(GetProcessHeap(), 0, Length);
    if (Ids == NULL)
    {
        HeapFree(GetProcessHeap(), 0, Sets);
        RtlSetLastWin32Error(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }

    for (Set = Sets; Set < End; Set = NEXT_CPU_SET(Set))
    {
        if (Set->Type != CpuSetInformation)
            continue;
        for (Index = 0; Index < MaskCount; Index++)
        {
            if (Masks[Index].Group == Set->CpuSet.Group &&
                (Masks[Index].Mask & ((KAFFINITY)1 << Set->CpuSet.LogicalProcessorIndex)))
            {
                Ids[IdCount++] = Set->CpuSet.Id;
                break;
            }
        }
    }

    /* An empty list would clear the assignment instead of failing */
    Result = IdCount != 0 && Change(Object, Ids, IdCount);
    Error = IdCount != 0 ? GetLastError() : ERROR_INVALID_PARAMETER;
    HeapFree(GetProcessHeap(), 0, Ids);
    HeapFree(GetProcessHeap(), 0, Sets);
    if (!Result)
        RtlSetLastWin32Error(Error);
    return Result;
}

BOOL
WINAPI
GetProcessDefaultCpuSetMasks(
    _In_ HANDLE Process,
    _Out_writes_to_opt_(CpuSetMaskCount, *RequiredMaskCount) PGROUP_AFFINITY CpuSetMasks,
    _In_ USHORT CpuSetMaskCount,
    _Out_ PUSHORT RequiredMaskCount)
{
    return BasepGetCpuSetMasks(Process, GetProcessDefaultCpuSets, CpuSetMasks, CpuSetMaskCount, RequiredMaskCount);
}

BOOL
WINAPI
SetProcessDefaultCpuSetMasks(
    _In_ HANDLE Process,
    _In_reads_opt_(CpuSetMaskCount) PGROUP_AFFINITY CpuSetMasks,
    _In_ USHORT CpuSetMaskCount)
{
    return BasepSetCpuSetMasks(Process, SetProcessDefaultCpuSets, CpuSetMasks, CpuSetMaskCount);
}

BOOL
WINAPI
GetThreadSelectedCpuSetMasks(
    _In_ HANDLE Thread,
    _Out_writes_to_opt_(CpuSetMaskCount, *RequiredMaskCount) PGROUP_AFFINITY CpuSetMasks,
    _In_ USHORT CpuSetMaskCount,
    _Out_ PUSHORT RequiredMaskCount)
{
    return BasepGetCpuSetMasks(Thread, GetThreadSelectedCpuSets, CpuSetMasks, CpuSetMaskCount, RequiredMaskCount);
}

BOOL
WINAPI
SetThreadSelectedCpuSetMasks(
    _In_ HANDLE Thread,
    _In_reads_opt_(CpuSetMaskCount) PGROUP_AFFINITY CpuSetMasks,
    _In_ USHORT CpuSetMaskCount)
{
    return BasepSetCpuSetMasks(Thread, SetThreadSelectedCpuSets, CpuSetMasks, CpuSetMaskCount);
}
