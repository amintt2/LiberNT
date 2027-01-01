/*
 * PROJECT:     LiberNT IP Helper API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Network compartments of threads, jobs and sessions
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define IPHLPAPI_DLL_LINKAGE

#include <stdarg.h>
#define WIN32_NO_STATUS
#include <windef.h>
#include <winbase.h>
#include <winsock2.h>
#include <ws2ipdef.h>
#include <iphlpapi.h>
#include <netioapi.h>
#define NTOS_MODE_USER
#include <ndk/psfuncs.h>
#include <ndk/rtlfuncs.h>

/* The network stack has one compartment. Its GUID is the one Microsoft documents for Get-NetCompartment. */
static const GUID PrimaryCompartmentGuid =
    {0xb1062982, 0x2b18, 0x4b4f, {0xb3, 0xd5, 0xa7, 0x8d, 0xdb, 0x9c, 0xdd, 0x49}};

static DWORD CompartmentScopeSlot = TLS_OUT_OF_INDEXES;

BOOL WINAPI
DllMain(HINSTANCE Instance, DWORD Reason, LPVOID Reserved)
{
    if (Reason == DLL_PROCESS_ATTACH)
    {
        DisableThreadLibraryCalls(Instance);
        CompartmentScopeSlot = TlsAlloc();
        return CompartmentScopeSlot != TLS_OUT_OF_INDEXES;
    }
    if (Reason == DLL_PROCESS_DETACH && !Reserved && CompartmentScopeSlot != TLS_OUT_OF_INDEXES)
        TlsFree(CompartmentScopeSlot);
    return TRUE;
}

static DWORD
CheckNetworkAdministrator(VOID)
{
    static const WELL_KNOWN_SID_TYPE Types[] =
    {
        WinBuiltinAdministratorsSid, WinLocalSystemSid, WinNetworkServiceSid, WinLocalServiceSid
    };
    BYTE Sid[SECURITY_MAX_SID_SIZE];
    ULONG Index;

    for (Index = 0; Index < ARRAYSIZE(Types); Index++)
    {
        DWORD Size = sizeof(Sid);
        BOOL Member;

        if (!CreateWellKnownSid(Types[Index], NULL, Sid, &Size) || !CheckTokenMembership(NULL, Sid, &Member))
            return GetLastError();
        if (Member)
            return NO_ERROR;
    }
    return ERROR_ACCESS_DENIED;
}

static DWORD
CheckCompartment(NET_IF_COMPARTMENT_ID CompartmentId)
{
    return CompartmentId == NET_IF_COMPARTMENT_ID_PRIMARY ? NO_ERROR : ERROR_NOT_FOUND;
}

static DWORD
CheckJob(HANDLE Job)
{
    JOBOBJECT_BASIC_ACCOUNTING_INFORMATION Information;
    NTSTATUS Status;

    if (!Job)
        return ERROR_INVALID_HANDLE;
    Status = NtQueryInformationJobObject(Job, JobObjectBasicAccountingInformation, &Information,
                                         sizeof(Information), NULL);
    return NT_SUCCESS(Status) ? NO_ERROR : RtlNtStatusToDosError(Status);
}

NETIOAPI_API
ConvertCompartmentGuidToId(const GUID *CompartmentGuid, PNET_IF_COMPARTMENT_ID CompartmentId)
{
    if (!CompartmentGuid || !CompartmentId)
        return ERROR_INVALID_PARAMETER;
    if (memcmp(CompartmentGuid, &PrimaryCompartmentGuid, sizeof(GUID)))
        return ERROR_NOT_FOUND;
    *CompartmentId = NET_IF_COMPARTMENT_ID_PRIMARY;
    return NO_ERROR;
}

NETIOAPI_API
ConvertCompartmentIdToGuid(NET_IF_COMPARTMENT_ID CompartmentId, GUID *CompartmentGuid)
{
    DWORD Error;

    if (!CompartmentGuid)
        return ERROR_INVALID_PARAMETER;
    Error = CheckCompartment(CompartmentId);
    if (!Error)
        *CompartmentGuid = PrimaryCompartmentGuid;
    return Error;
}

NET_IF_COMPARTMENT_ID NETIOAPI_API_
GetDefaultCompartmentId(VOID)
{
    return NET_IF_COMPARTMENT_ID_PRIMARY;
}

NET_IF_COMPARTMENT_ID NETIOAPI_API_
GetCurrentThreadCompartmentId(VOID)
{
    return NET_IF_COMPARTMENT_ID_PRIMARY;
}

NETIOAPI_API
SetCurrentThreadCompartmentId(NET_IF_COMPARTMENT_ID CompartmentId)
{
    if (CompartmentId == NET_IF_COMPARTMENT_ID_UNSPECIFIED)
        return NO_ERROR;
    return CheckCompartment(CompartmentId);
}

VOID NETIOAPI_API_
GetCurrentThreadCompartmentScope(PNET_IF_COMPARTMENT_SCOPE CompartmentScope, PNET_IF_COMPARTMENT_ID CompartmentId)
{
    DWORD LastError = GetLastError();

    if (CompartmentScope)
        *CompartmentScope = (NET_IF_COMPARTMENT_SCOPE)(ULONG_PTR)TlsGetValue(CompartmentScopeSlot);
    if (CompartmentId)
        *CompartmentId = NET_IF_COMPARTMENT_ID_PRIMARY;
    SetLastError(LastError);
}

NETIOAPI_API
SetCurrentThreadCompartmentScope(NET_IF_COMPARTMENT_SCOPE CompartmentScope)
{
    DWORD Error = CheckNetworkAdministrator();

    if (Error)
        return Error;
    if (CompartmentScope != NET_IF_COMPARTMENT_SCOPE_UNSPECIFIED && CompartmentScope != NET_IF_COMPARTMENT_SCOPE_ALL)
    {
        Error = CheckCompartment(CompartmentScope);
        if (Error)
            return Error;
    }
    return TlsSetValue(CompartmentScopeSlot, (PVOID)(ULONG_PTR)CompartmentScope) ? NO_ERROR : GetLastError();
}

NET_IF_COMPARTMENT_ID NETIOAPI_API_
GetJobCompartmentId(HANDLE JobHandle)
{
    DWORD Error = CheckJob(JobHandle);

    if (Error)
    {
        SetLastError(Error);
        return NET_IF_COMPARTMENT_ID_UNSPECIFIED;
    }
    return NET_IF_COMPARTMENT_ID_PRIMARY;
}

NETIOAPI_API
SetJobCompartmentId(HANDLE JobHandle, NET_IF_COMPARTMENT_ID CompartmentId)
{
    DWORD Error = CheckNetworkAdministrator();

    if (!Error)
        Error = CheckJob(JobHandle);
    if (!Error)
        Error = CheckCompartment(CompartmentId);
    return Error;
}

NET_IF_COMPARTMENT_ID NETIOAPI_API_
GetSessionCompartmentId(ULONG SessionId)
{
    /* FIXME: a session that does not exist gets the primary compartment as well */
    UNREFERENCED_PARAMETER(SessionId);
    return NET_IF_COMPARTMENT_ID_PRIMARY;
}

NETIOAPI_API
SetSessionCompartmentId(ULONG SessionId, NET_IF_COMPARTMENT_ID CompartmentId)
{
    DWORD Error = CheckNetworkAdministrator();

    UNREFERENCED_PARAMETER(SessionId);
    return Error ? Error : CheckCompartment(CompartmentId);
}
