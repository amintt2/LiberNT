/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     ITaskService::Connect keeps nothing behind and reaches a restarted scheduler
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define COBJMACROS
#include <apitest.h>
#include <windows.h>
#include <initguid.h>
#include <taskschd.h>
#include <leakcheck.h>

static ITaskService *Connect(void)
{
    ITaskService *Service = NULL;
    VARIANT Empty;
    HRESULT hr;

    hr = CoCreateInstance(&CLSID_TaskScheduler, NULL, CLSCTX_INPROC_SERVER, &IID_ITaskService, (void **)&Service);
    ok(hr == S_OK, "CoCreateInstance returned 0x%08lx\n", hr);
    if (FAILED(hr))
        return NULL;
    VariantInit(&Empty);
    hr = ITaskService_Connect(Service, Empty, Empty, Empty, Empty);
    ok(hr == S_OK, "Connect returned 0x%08lx\n", hr);
    return Service;
}

static void CheckRootFolder(ITaskService *Service)
{
    ITaskFolder *Root = NULL;
    BSTR Path = SysAllocString(L"\\");
    HRESULT hr;

    hr = ITaskService_GetFolder(Service, Path, &Root);
    ok(hr == S_OK, "GetFolder returned 0x%08lx\n", hr);
    if (Root)
        ITaskFolder_Release(Root);
    SysFreeString(Path);
}

static void ConnectAndRelease(void *Context)
{
    ITaskService *Service = Connect();

    if (!Service)
        return;
    CheckRootFolder(Service);
    ITaskService_Release(Service);
}

static void ConnectAgain(void *Context)
{
    VARIANT Empty;
    HRESULT hr;

    VariantInit(&Empty);
    hr = ITaskService_Connect((ITaskService *)Context, Empty, Empty, Empty, Empty);
    ok(hr == S_OK, "Connect returned 0x%08lx\n", hr);
}

static DWORD WINAPI ConnectThread(PVOID Context)
{
    ULONG i;

    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    for (i = 0; i < 8; i++)
        ConnectAndRelease(NULL);
    CoUninitialize();
    return 0;
}

static void TestThreads(void)
{
    HANDLE Threads[4];
    DWORD Wait;
    ULONG i;

    for (i = 0; i < ARRAYSIZE(Threads); i++)
    {
        Threads[i] = CreateThread(NULL, 0, ConnectThread, NULL, 0, NULL);
        ok(Threads[i] != NULL, "CreateThread failed with %lu\n", GetLastError());
    }
    for (i = 0; i < ARRAYSIZE(Threads); i++)
    {
        if (!Threads[i])
            continue;
        Wait = WaitForSingleObject(Threads[i], 60000);
        ok(Wait == WAIT_OBJECT_0, "thread %lu: wait returned %lu\n", i, Wait);
        CloseHandle(Threads[i]);
    }
}

static BOOL StopScheduler(void)
{
    SERVICE_STATUS_PROCESS Process;
    SC_HANDLE Manager, Scheduler;
    SERVICE_STATUS Status;
    HANDLE Host = NULL;
    BOOL Stopped = FALSE;
    DWORD Size, Wait, Start = GetTickCount();

    Manager = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);
    Scheduler = Manager ? OpenServiceW(Manager, L"Schedule", SERVICE_STOP | SERVICE_QUERY_STATUS) : NULL;
    if (Scheduler && QueryServiceStatusEx(Scheduler, SC_STATUS_PROCESS_INFO, (BYTE *)&Process, sizeof(Process), &Size))
        Host = OpenProcess(SYNCHRONIZE, FALSE, Process.dwProcessId);
    if (!Host)
    {
        skip("the Task Scheduler process could not be opened: %lu\n", GetLastError());
    }
    else if (!ControlService(Scheduler, SERVICE_CONTROL_STOP, &Status))
    {
        skip("the Task Scheduler could not be stopped: %lu\n", GetLastError());
    }
    else
    {
        Wait = WaitForSingleObject(Host, 10000);
        ok(Wait == WAIT_OBJECT_0, "the Task Scheduler still ran %lu ms after the stop request\n", GetTickCount() - Start);
        Stopped = Wait == WAIT_OBJECT_0;
        trace("the Task Scheduler ended after %lu ms\n", GetTickCount() - Start);
    }
    if (Host)
        CloseHandle(Host);
    if (Scheduler)
        CloseServiceHandle(Scheduler);
    if (Manager)
        CloseServiceHandle(Manager);
    return Stopped;
}

START_TEST(ServiceLeak)
{
    ITaskService *Service;

    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    TestThreads();
    ok_no_leak(ConnectAndRelease, NULL);
    Service = Connect();
    if (Service)
    {
        ok_no_leak(ConnectAgain, Service);
        if (StopScheduler())
        {
            ConnectAgain(Service);
            CheckRootFolder(Service);
            ConnectAndRelease(NULL);
        }
        ITaskService_Release(Service);
    }
    CoUninitialize();
}
