/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Check that a call through a generic binding handle gives the binding back
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include <leakcheck.h>

static void OpenManager(void *Context)
{
    SC_HANDLE Manager = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);

    ok(Manager != NULL, "error %lu\n", GetLastError());
    if (Manager)
        CloseServiceHandle(Manager);
}

static void OpenMissingDatabase(void *Context)
{
    SC_HANDLE Manager = OpenSCManagerW(NULL, L"NoSuchDatabase", SC_MANAGER_CONNECT);

    ok(Manager == NULL, "opened a database that does not exist\n");
    ok(GetLastError() == ERROR_INVALID_NAME, "error %lu\n", GetLastError());
}

static void QueryService(void *Context)
{
    SC_HANDLE Manager, Service;
    SERVICE_STATUS Status;

    Manager = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);
    ok(Manager != NULL, "error %lu\n", GetLastError());
    if (!Manager)
        return;
    Service = OpenServiceW(Manager, L"RpcSs", SERVICE_QUERY_STATUS);
    /* The handle keeps the binding it came from after the manager is closed */
    CloseServiceHandle(Manager);
    ok(Service != NULL, "error %lu\n", GetLastError());
    if (Service)
    {
        ok(QueryServiceStatus(Service, &Status), "error %lu\n", GetLastError());
        ok(Status.dwCurrentState == SERVICE_RUNNING, "state %lu\n", Status.dwCurrentState);
        CloseServiceHandle(Service);
    }
}

static void OpenLog(void *Context)
{
    HANDLE Log = OpenEventLogW(NULL, L"System");
    DWORD Count;

    ok(Log != NULL, "error %lu\n", GetLastError());
    if (Log)
    {
        ok(GetNumberOfEventLogRecords(Log, &Count), "error %lu\n", GetLastError());
        CloseEventLog(Log);
    }
}

START_TEST(RpcBindingLeak)
{
    ok_no_leak(OpenManager, NULL);
    ok_no_leak(OpenMissingDatabase, NULL);
    ok_no_leak(QueryService, NULL);
    ok_no_leak(OpenLog, NULL);
}
