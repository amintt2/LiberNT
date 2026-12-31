/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the network compartment functions
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <winsock2.h>
#include <ws2ipdef.h>
#include <iphlpapi.h>
#include <netioapi.h>

#define DECLARE(ret, name, args) static ret (WINAPI *p##name) args
DECLARE(DWORD, ConvertCompartmentGuidToId, (const GUID *, UINT32 *));
DECLARE(DWORD, ConvertCompartmentIdToGuid, (UINT32, GUID *));
DECLARE(void, GetCurrentThreadCompartmentScope, (UINT32 *, UINT32 *));
DECLARE(UINT32, GetDefaultCompartmentId, (void));
DECLARE(UINT32, GetJobCompartmentId, (HANDLE));
DECLARE(UINT32, GetSessionCompartmentId, (ULONG));
DECLARE(DWORD, SetCurrentThreadCompartmentScope, (UINT32));
DECLARE(DWORD, SetJobCompartmentId, (HANDLE, UINT32));
DECLARE(DWORD, SetSessionCompartmentId, (ULONG, UINT32));

static DWORD WINAPI
ScopeThread(PVOID Context)
{
    UINT32 Scope = 0xdeadbeef, Id = 0xdeadbeef;

    UNREFERENCED_PARAMETER(Context);
    pGetCurrentThreadCompartmentScope(&Scope, &Id);
    ok(Scope != NET_IF_COMPARTMENT_SCOPE_ALL, "The scope of another thread leaked into this one\n");
    ok(Id == NET_IF_COMPARTMENT_ID_PRIMARY, "Id %u\n", Id);
    return 0;
}

START_TEST(Compartments)
{
    DWORD SessionId = 0;
    static const GUID Primary = {0xb1062982, 0x2b18, 0x4b4f, {0xb3, 0xd5, 0xa7, 0x8d, 0xdb, 0x9c, 0xdd, 0x49}};
    static const GUID Unknown = {0x11111111, 0x2222, 0x3333, {1, 2, 3, 4, 5, 6, 7, 8}};
    HMODULE Module = GetModuleHandleA("iphlpapi.dll");
    UINT32 Id, Scope, Before;
    HANDLE Job, Thread, Event;
    ULONG Missing = 0;
    DWORD Error;
    GUID Guid;

#define LOAD(name) \
    p##name = (PVOID)GetProcAddress(Module, #name); \
    ok(p##name != NULL, #name " is not exported\n"); \
    Missing += !p##name
    LOAD(ConvertCompartmentGuidToId);
    LOAD(ConvertCompartmentIdToGuid);
    LOAD(GetCurrentThreadCompartmentScope);
    LOAD(GetDefaultCompartmentId);
    LOAD(GetJobCompartmentId);
    LOAD(GetSessionCompartmentId);
    LOAD(SetCurrentThreadCompartmentScope);
    LOAD(SetJobCompartmentId);
    LOAD(SetSessionCompartmentId);
    if (Missing)
        return;

    ok(pGetDefaultCompartmentId() == NET_IF_COMPARTMENT_ID_PRIMARY, "Default %u\n", pGetDefaultCompartmentId());
    ok(GetCurrentThreadCompartmentId() == NET_IF_COMPARTMENT_ID_PRIMARY, "Thread %u\n", GetCurrentThreadCompartmentId());

    memset(&Guid, 0, sizeof(Guid));
    Error = pConvertCompartmentIdToGuid(NET_IF_COMPARTMENT_ID_PRIMARY, &Guid);
    ok(Error == NO_ERROR, "Error %lu\n", Error);
    ok(IsEqualGUID(&Guid, &Primary), "Wrong GUID %s\n", wine_dbgstr_guid(&Guid));
    Id = 0xdeadbeef;
    Error = pConvertCompartmentGuidToId(&Primary, &Id);
    ok(Error == NO_ERROR, "Error %lu\n", Error);
    ok(Id == NET_IF_COMPARTMENT_ID_PRIMARY, "Id %u\n", Id);

    Error = pConvertCompartmentIdToGuid(0x12345, &Guid);
    ok(Error != NO_ERROR, "An unknown compartment has a GUID\n");
    Error = pConvertCompartmentGuidToId(&Unknown, &Id);
    ok(Error != NO_ERROR, "An unknown GUID has a compartment\n");

    Error = SetCurrentThreadCompartmentId(NET_IF_COMPARTMENT_ID_PRIMARY);
    ok(Error == NO_ERROR, "Error %lu\n", Error);
    Error = SetCurrentThreadCompartmentId(0x12345);
    ok(Error != NO_ERROR, "The thread entered an unknown compartment\n");
    ok(GetCurrentThreadCompartmentId() == NET_IF_COMPARTMENT_ID_PRIMARY, "Thread %u\n", GetCurrentThreadCompartmentId());

    Scope = Id = 0xdeadbeef;
    pGetCurrentThreadCompartmentScope(&Scope, &Id);
    ok(Scope != 0xdeadbeef, "The scope was not written\n");
    ok(Id == NET_IF_COMPARTMENT_ID_PRIMARY, "Id %u\n", Id);
    Before = Scope;
    Error = pSetCurrentThreadCompartmentScope(NET_IF_COMPARTMENT_SCOPE_ALL);
    if (Error == ERROR_ACCESS_DENIED)
    {
        skip("Changing the scope needs an administrator\n");
    }
    else
    {
        ok(Error == NO_ERROR, "Error %lu\n", Error);
        pGetCurrentThreadCompartmentScope(&Scope, &Id);
        ok(Scope == NET_IF_COMPARTMENT_SCOPE_ALL, "Scope %#x\n", Scope);
        Thread = CreateThread(NULL, 0, ScopeThread, NULL, 0, NULL);
        ok(Thread != NULL, "Error %lu\n", GetLastError());
        if (Thread)
        {
            WaitForSingleObject(Thread, INFINITE);
            CloseHandle(Thread);
        }
        Error = pSetCurrentThreadCompartmentScope(Before);
        ok(Error == NO_ERROR, "Error %lu\n", Error);
        pGetCurrentThreadCompartmentScope(&Scope, &Id);
        ok(Scope == Before, "Scope %#x, expected %#x\n", Scope, Before);
    }

    Job = CreateJobObjectW(NULL, NULL);
    Event = CreateEventW(NULL, TRUE, FALSE, NULL);
    ok(pGetJobCompartmentId(Job) == NET_IF_COMPARTMENT_ID_PRIMARY, "Job %u\n", pGetJobCompartmentId(Job));
    ok(pGetJobCompartmentId(Event) == NET_IF_COMPARTMENT_ID_UNSPECIFIED, "Event %u\n", pGetJobCompartmentId(Event));
    Error = pSetJobCompartmentId(Job, NET_IF_COMPARTMENT_ID_PRIMARY);
    ok(Error == NO_ERROR || Error == ERROR_ACCESS_DENIED, "Error %lu\n", Error);
    Error = pSetJobCompartmentId(Job, 0x12345);
    ok(Error != NO_ERROR, "The job entered an unknown compartment\n");
    CloseHandle(Event);
    CloseHandle(Job);

    ok(ProcessIdToSessionId(GetCurrentProcessId(), &SessionId), "ProcessIdToSessionId failed %lu\n", GetLastError());
    ok(pGetSessionCompartmentId(SessionId) == NET_IF_COMPARTMENT_ID_PRIMARY, "Wrong session compartment\n");
    Error = pSetSessionCompartmentId(SessionId, 0x12345);
    ok(Error != NO_ERROR, "The session entered an unknown compartment\n");
}
