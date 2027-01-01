/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests service classes and WSAProviderConfigChange with a name space provider in this program
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "ws2_32.h"

#include <winreg.h>
#include <ws2spi.h>
#include <rpc.h>
#include <disposable.h>

#define WAIT_TIME 20000

/* New for every run, so that the provider of someone else is never removed */
static GUID TestProvider;
static GUID TestClass = {0x6d1a0a6e, 0x2b0f, 0x4c0e, {0x9a, 0x11, 0x5e, 0x21, 0x7c, 0x3d, 0x80, 0x04}};
static GUID OtherClass = {0x6d1a0a6e, 0x2b0f, 0x4c0e, {0x9a, 0x11, 0x5e, 0x21, 0x7c, 0x3d, 0x80, 0x05}};

static BOOL Stored;
static WCHAR StoredName[32], StoredEntryName[32];
static DWORD StoredValue, StoredNameSpace;
static LONG Notified;

static INT WSAAPI ProviderCleanup(LPGUID Provider)
{
    return NO_ERROR;
}

static INT WSAAPI ProviderInstallClass(LPGUID Provider, LPWSASERVICECLASSINFOW Info)
{
    ok(IsEqualGUID(Provider, &TestProvider), "Wrong provider\n");
    if (Stored)
    {
        SetLastError(WSAEALREADY);
        return SOCKET_ERROR;
    }
    ok(IsEqualGUID(Info->lpServiceClassId, &TestClass), "Wrong class\n");
    ok_dec(Info->dwCount, 1);
    lstrcpynW(StoredName, Info->lpszServiceClassName, ARRAYSIZE(StoredName));
    lstrcpynW(StoredEntryName, Info->lpClassInfos[0].lpszName, ARRAYSIZE(StoredEntryName));
    StoredNameSpace = Info->lpClassInfos[0].dwNameSpace;
    StoredValue = *(DWORD *)Info->lpClassInfos[0].lpValue;
    Stored = TRUE;
    return NO_ERROR;
}

static INT WSAAPI ProviderRemoveClass(LPGUID Provider, LPGUID Class)
{
    if (!Stored || !IsEqualGUID(Class, &TestClass))
    {
        SetLastError(WSATYPE_NOT_FOUND);
        return SOCKET_ERROR;
    }
    Stored = FALSE;
    return NO_ERROR;
}

static INT WSAAPI ProviderGetClass(LPGUID Provider, LPDWORD Size, LPWSASERVICECLASSINFOW Info)
{
    struct
    {
        WSASERVICECLASSINFOW Info;
        WSANSCLASSINFOW Entry;
        DWORD Value;
        WCHAR Name[32];
        WCHAR EntryName[32];
        BYTE Unused[3000];
    } *Buffer = (PVOID)Info;

    if (!Stored || !IsEqualGUID(Info->lpServiceClassId, &TestClass))
    {
        SetLastError(WSATYPE_NOT_FOUND);
        return SOCKET_ERROR;
    }
    if (*Size < sizeof(*Buffer))
    {
        *Size = sizeof(*Buffer);
        SetLastError(WSAEFAULT);
        return SOCKET_ERROR;
    }
    wcscpy(Buffer->Name, StoredName);
    wcscpy(Buffer->EntryName, StoredEntryName);
    Buffer->Value = StoredValue;
    Buffer->Entry.lpszName = Buffer->EntryName;
    Buffer->Entry.dwNameSpace = StoredNameSpace;
    Buffer->Entry.dwValueType = REG_DWORD;
    Buffer->Entry.dwValueSize = sizeof(Buffer->Value);
    Buffer->Entry.lpValue = &Buffer->Value;
    Buffer->Info.lpszServiceClassName = Buffer->Name;
    Buffer->Info.dwCount = 1;
    Buffer->Info.lpClassInfos = &Buffer->Entry;
    return NO_ERROR;
}

INT WSAAPI NSPStartup(LPGUID Provider, LPNSP_ROUTINE Routines)
{
    Routines->cbSize = sizeof(*Routines);
    Routines->dwMajorVersion = 1;
    Routines->dwMinorVersion = 1;
    Routines->NSPCleanup = ProviderCleanup;
    Routines->NSPInstallServiceClass = ProviderInstallClass;
    Routines->NSPRemoveServiceClass = ProviderRemoveClass;
    Routines->NSPGetServiceClassInfo = ProviderGetClass;
    return NO_ERROR;
}

static void TestParameters(void)
{
    WSASERVICECLASSINFOW Info = {NULL};
    GUID Missing = OtherClass;
    DWORD Size = sizeof(Info);

    ok_dec(WSAInstallServiceClassW(NULL), SOCKET_ERROR);
    ok_dec(WSAGetLastError(), WSAEINVAL);
    ok_dec(WSAInstallServiceClassW(&Info), SOCKET_ERROR);
    ok_dec(WSAGetLastError(), WSAEINVAL);
    ok_dec(WSAGetServiceClassInfoW(NULL, &TestClass, &Size, &Info), SOCKET_ERROR);
    ok_dec(WSAGetLastError(), WSAEINVAL);
    ok_dec(WSAGetServiceClassInfoW(&TestProvider, NULL, &Size, &Info), SOCKET_ERROR);
    ok_dec(WSAGetLastError(), WSAEINVAL);
    ok_dec(WSAGetServiceClassInfoW(&Missing, &TestClass, &Size, &Info), SOCKET_ERROR);
    ok_dec(WSAGetLastError(), WSAEINVAL);
}

static void TestClasses(void)
{
    DWORD Value = 4711, Size, Length;
    WSANSCLASSINFOA Entry = {"SapId", NS_SAP, REG_DWORD, sizeof(Value), &Value};
    WSASERVICECLASSINFOA Class = {&TestClass, "LiberNT class", 1, &Entry};
    LPWSASERVICECLASSINFOW InfoW;
    LPWSASERVICECLASSINFOA InfoA;
    WCHAR NameW[32];
    CHAR NameA[32];

    ok_dec(WSAInstallServiceClassA(&Class), 0);
    if (!Stored)
    {
        skip("The class was not installed, error %d\n", WSAGetLastError());
        return;
    }
    ok_wstr(StoredName, L"LiberNT class");
    ok_wstr(StoredEntryName, L"SapId");
    ok_dec(StoredValue, 4711);
    ok_dec(WSAInstallServiceClassA(&Class), SOCKET_ERROR);
    ok_dec(WSAGetLastError(), WSAEALREADY);

    InfoW = HeapAlloc(GetProcessHeap(), 0, 4096);
    Size = sizeof(*InfoW);
    ok_dec(WSAGetServiceClassInfoW(&TestProvider, &TestClass, &Size, InfoW), SOCKET_ERROR);
    ok_dec(WSAGetLastError(), WSAEFAULT);
    ok(Size > sizeof(*InfoW) && Size <= 4096, "Size %lu\n", Size);
    ok_dec(WSAGetServiceClassInfoW(&TestProvider, &TestClass, &Size, InfoW), 0);
    ok(IsEqualGUID(InfoW->lpServiceClassId, &TestClass), "Wrong class\n");
    ok_wstr(InfoW->lpszServiceClassName, L"LiberNT class");
    ok_dec(InfoW->dwCount, 1);
    ok_wstr(InfoW->lpClassInfos[0].lpszName, L"SapId");
    ok_dec(InfoW->lpClassInfos[0].dwNameSpace, NS_SAP);
    ok_dec(InfoW->lpClassInfos[0].dwValueSize, sizeof(Value));
    ok_dec(*(DWORD *)InfoW->lpClassInfos[0].lpValue, 4711);

    InfoA = (PVOID)InfoW;
    Size = 4096;
    ok_dec(WSAGetServiceClassInfoA(&TestProvider, &TestClass, &Size, InfoA), 0);
    ok_str(InfoA->lpszServiceClassName, "LiberNT class");
    ok_str(InfoA->lpClassInfos[0].lpszName, "SapId");
    ok_dec(*(DWORD *)InfoA->lpClassInfos[0].lpValue, 4711);
    Size = 4096;
    ok_dec(WSAGetServiceClassInfoW(&TestProvider, &OtherClass, &Size, InfoW), SOCKET_ERROR);
    ok_dec(WSAGetLastError(), WSATYPE_NOT_FOUND);
    HeapFree(GetProcessHeap(), 0, InfoW);

    Length = ARRAYSIZE(NameW);
    ok_dec(WSAGetServiceClassNameByClassIdW(&TestClass, NameW, &Length), 0);
    ok_wstr(NameW, L"LiberNT class");
    Length = ARRAYSIZE(NameA);
    ok_dec(WSAGetServiceClassNameByClassIdA(&TestClass, NameA, &Length), 0);
    ok_str(NameA, "LiberNT class");
    Length = 3;
    ok_dec(WSAGetServiceClassNameByClassIdW(&TestClass, NameW, &Length), SOCKET_ERROR);
    ok_dec(WSAGetLastError(), WSAEFAULT);
    ok(Length > 3, "Length %lu\n", Length);

    ok_dec(WSARemoveServiceClass(&TestClass), 0);
    ok(!Stored, "The class is still stored\n");
    ok_dec(WSARemoveServiceClass(&TestClass), SOCKET_ERROR);
    ok_dec(WSAGetLastError(), WSATYPE_NOT_FOUND);
}

static void CALLBACK ChangeRoutine(DWORD Error, DWORD Transferred, LPWSAOVERLAPPED Overlapped, DWORD Flags)
{
    ok_dec(Error, 0);
    ok_ptr(Overlapped->hEvent, &Notified);
    InterlockedIncrement(&Notified);
}

/* A write below the Winsock key that changes no provider completes nothing. Only a key made here is written. */
static void TestUnrelatedChange(HANDLE Event)
{
    WCHAR Name[64];
    DWORD Value = 1, Disposition;
    HKEY Parameters, Key;
    LSTATUS Error;

    Error = RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\WinSock2\\Parameters", 0,
                          KEY_CREATE_SUB_KEY, &Parameters);
    if (Error)
    {
        skip("The Winsock key cannot be written, error %ld\n", Error);
        return;
    }
    swprintf(Name, ARRAYSIZE(Name), L"LiberNT test %08lx%04x%04x", TestProvider.Data1, TestProvider.Data2, TestProvider.Data3);
    Error = RegCreateKeyExW(Parameters, Name, 0, NULL, REG_OPTION_VOLATILE, KEY_SET_VALUE, NULL, &Key, &Disposition);
    if (Error || Disposition != REG_CREATED_NEW_KEY)
    {
        skip("No new key for the test, error %ld\n", Error);
        if (!Error)
            RegCloseKey(Key);
        RegCloseKey(Parameters);
        return;
    }
    ok_dec(RegSetValueExW(Key, L"Test", 0, REG_DWORD, (const BYTE *)&Value, sizeof(Value)), 0);
    ok_dec(WaitForSingleObjectEx(Event, 1000, TRUE), WAIT_TIMEOUT);
    RegCloseKey(Key);
    ok_dec(RegDeleteKeyW(Parameters, Name), 0);
    ok_dec(WaitForSingleObjectEx(Event, 1000, TRUE), WAIT_TIMEOUT);
    ok_dec(Notified, 0);
    RegCloseKey(Parameters);
}

START_TEST(ServiceClasses)
{
    HANDLE Change = NULL, Early = NULL, Routine = NULL, Wrong = CreateEventW(NULL, FALSE, FALSE, NULL);
    /* A request that is still pending at the end writes to its structure */
    static WSAOVERLAPPED Overlapped, RoutineOverlapped;
    BOOL Completed = FALSE;
    WCHAR Path[MAX_PATH];
    WSADATA Data;
    HMODULE Module;
    RPC_STATUS Status;

    Status = UuidCreate(&TestProvider);
    if (Status != RPC_S_OK && Status != RPC_S_UUID_LOCAL_ONLY)
    {
        skip("No identifier for the provider, error %ld\n", Status);
        return;
    }
    ok_dec(WSAProviderConfigChange(&Change, NULL, NULL), SOCKET_ERROR);
    ok_dec(WSAGetLastError(), WSANOTINITIALISED);
    ok(WSAStartup(MAKEWORD(2, 2), &Data) == 0, "WSAStartup failed\n");

    ok_dec(WSAProviderConfigChange(&Wrong, NULL, NULL), SOCKET_ERROR);
    ok_dec(WSAGetLastError(), WSA_INVALID_HANDLE);
    ok_dec(WSAProviderConfigChange(&Change, NULL, NULL), 0);
    ok(Change != NULL, "No handle\n");
    ok_dec(WSAProviderConfigChange(&Early, NULL, NULL), 0);
    ok_dec(WSAProviderConfigChange(&Routine, NULL, NULL), 0);
    Overlapped.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    ok_dec(WSAProviderConfigChange(&Change, &Overlapped, NULL), SOCKET_ERROR);
    ok_dec(WSAGetLastError(), WSA_IO_PENDING);
    ok_dec(WaitForSingleObject(Overlapped.hEvent, 0), WAIT_TIMEOUT);
    RoutineOverlapped.hEvent = (HANDLE)&Notified;
    ok_dec(WSAProviderConfigChange(&Routine, &RoutineOverlapped, ChangeRoutine), SOCKET_ERROR);
    ok_dec(WSAGetLastError(), WSA_IO_PENDING);

    TestUnrelatedChange(Overlapped.hEvent);

    GetModuleFileNameW(NULL, Path, ARRAYSIZE(Path));
    Module = GetModuleHandleW(NULL);
    ok(GetProcAddress(Module, "NSPStartup") != NULL, "NSPStartup is not exported\n");
    /* Every program that looks a name up in the meantime loads this program as a provider */
    if (!IsDisposableMachine())
    {
        skip("No provider is installed\n");
    }
    else if (WSCInstallNameSpace(L"LiberNT classes", Path, NS_SAP, 1, &TestProvider) != 0)
    {
        skip("The name space cannot be installed, error %d\n", WSAGetLastError());
    }
    else
    {
        Completed = WaitForSingleObject(Overlapped.hEvent, WAIT_TIME) == WAIT_OBJECT_0;
        ok(Completed, "The provider was not reported\n");
        ok_dec(SleepEx(WAIT_TIME, TRUE), WAIT_IO_COMPLETION);
        ok_dec(Notified, 1);
        ok_dec(WSAProviderConfigChange(&Early, NULL, NULL), 0);

        TestParameters();
        TestClasses();
        ok_dec(WSCUnInstallNameSpace(&TestProvider), 0);
        if (Completed)
        {
            ResetEvent(Overlapped.hEvent);
            ok_dec(WSAProviderConfigChange(&Change, &Overlapped, NULL), 0);
            ok_dec(WaitForSingleObject(Overlapped.hEvent, WAIT_TIME), WAIT_OBJECT_0);
        }
    }

    /* Closing the handle ends a pending request. The first one is still pending when no provider was reported. */
    if (Completed)
    {
        ResetEvent(Overlapped.hEvent);
        ok_dec(WSAProviderConfigChange(&Change, &Overlapped, NULL), SOCKET_ERROR);
        ok_dec(WSAGetLastError(), WSA_IO_PENDING);
    }
    ok(CloseHandle(Change), "CloseHandle failed\n");
    ok_dec(WaitForSingleObject(Overlapped.hEvent, WAIT_TIME), WAIT_OBJECT_0);
    CloseHandle(Early);
    CloseHandle(Routine);
    CloseHandle(Overlapped.hEvent);
    CloseHandle(Wrong);
    WSACleanup();
}
