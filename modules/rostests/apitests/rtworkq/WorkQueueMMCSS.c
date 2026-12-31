/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the registration of work queues with the Multimedia Class Scheduler
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define COBJMACROS
#include <apitest.h>
#include <initguid.h>
#include <rtworkq.h>
#include <avrt.h>

#define SIGNAL_TIMEOUT 20000

typedef struct _CALLBACK
{
    IRtwqAsyncCallback Interface;
    HANDLE Event;
    IRtwqAsyncResult *Result;
    BOOL ProbeThread;
    DWORD ProbeError;
} CALLBACK_OBJECT;

static HRESULT WINAPI
Callback_QueryInterface(IRtwqAsyncCallback *This, REFIID Riid, void **Object)
{
    if (IsEqualIID(Riid, &IID_IUnknown) || IsEqualIID(Riid, &IID_IRtwqAsyncCallback))
    {
        *Object = This;
        return S_OK;
    }
    *Object = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI
Callback_AddRef(IRtwqAsyncCallback *This)
{
    return 2;
}

static ULONG WINAPI
Callback_Release(IRtwqAsyncCallback *This)
{
    return 1;
}

static HRESULT WINAPI
Callback_GetParameters(IRtwqAsyncCallback *This, DWORD *Flags, DWORD *Queue)
{
    return E_NOTIMPL;
}

static HRESULT WINAPI
Callback_Invoke(IRtwqAsyncCallback *This, IRtwqAsyncResult *Result)
{
    CALLBACK_OBJECT *Callback = CONTAINING_RECORD(This, CALLBACK_OBJECT, Interface);
    DWORD Index = 0;
    HANDLE Task;

    if (Callback->ProbeThread)
    {
        Task = AvSetMmThreadCharacteristicsW(L"Playback", &Index);
        Callback->ProbeError = Task ? ERROR_SUCCESS : GetLastError();
        if (Task)
            AvRevertMmThreadCharacteristics(Task);
    }
    Callback->Result = Result;
    IRtwqAsyncResult_AddRef(Result);
    SetEvent(Callback->Event);
    return S_OK;
}

static IRtwqAsyncCallbackVtbl CallbackVtbl =
{
    Callback_QueryInterface,
    Callback_AddRef,
    Callback_Release,
    Callback_GetParameters,
    Callback_Invoke
};

static void
InitCallback(CALLBACK_OBJECT *Callback)
{
    ZeroMemory(Callback, sizeof(*Callback));
    Callback->Interface.lpVtbl = &CallbackVtbl;
    Callback->Event = CreateEventW(NULL, FALSE, FALSE, NULL);
}

static BOOL
WaitForCallback(CALLBACK_OBJECT *Callback)
{
    DWORD Wait = WaitForSingleObject(Callback->Event, SIGNAL_TIMEOUT);

    ok(Wait == WAIT_OBJECT_0, "the callback was not called: %lu\n", Wait);
    return Wait == WAIT_OBJECT_0;
}

/* Whether the thread that runs the items of the queue is in a task: a thread can join only one. */
static DWORD
ProbeQueue(DWORD Queue)
{
    IRtwqAsyncResult *Result;
    CALLBACK_OBJECT Callback;
    HRESULT hr;

    InitCallback(&Callback);
    Callback.ProbeThread = TRUE;
    Callback.ProbeError = 0xdeadbeef;
    hr = RtwqCreateAsyncResult(NULL, &Callback.Interface, NULL, &Result);
    ok(hr == S_OK, "RtwqCreateAsyncResult: 0x%lx\n", hr);
    hr = RtwqPutWorkItem(Queue, 0, Result);
    ok(hr == S_OK, "RtwqPutWorkItem: 0x%lx\n", hr);
    if (SUCCEEDED(hr) && WaitForCallback(&Callback))
        IRtwqAsyncResult_Release(Callback.Result);
    IRtwqAsyncResult_Release(Result);
    CloseHandle(Callback.Event);
    return Callback.ProbeError;
}

static HRESULT
RegisterQueue(DWORD Queue, PCWSTR Class, DWORD TaskId, LONG Priority, DWORD *NewTaskId)
{
    CALLBACK_OBJECT Callback;
    HRESULT hr;

    InitCallback(&Callback);
    hr = RtwqBeginRegisterWorkQueueWithMMCSS(Queue, Class, TaskId, Priority, &Callback.Interface, NULL);
    if (SUCCEEDED(hr))
    {
        hr = E_UNEXPECTED;
        if (WaitForCallback(&Callback))
        {
            hr = RtwqEndRegisterWorkQueueWithMMCSS(Callback.Result, NewTaskId);
            IRtwqAsyncResult_Release(Callback.Result);
        }
    }
    CloseHandle(Callback.Event);
    return hr;
}

static HRESULT
UnregisterQueue(DWORD Queue)
{
    CALLBACK_OBJECT Callback;
    HRESULT hr;

    InitCallback(&Callback);
    hr = RtwqBeginUnregisterWorkQueueWithMMCSS(Queue, &Callback.Interface, NULL);
    if (SUCCEEDED(hr))
    {
        hr = E_UNEXPECTED;
        if (WaitForCallback(&Callback))
        {
            hr = RtwqEndUnregisterWorkQueueWithMMCSS(Callback.Result);
            IRtwqAsyncResult_Release(Callback.Result);
        }
    }
    CloseHandle(Callback.Event);
    return hr;
}

static void
CheckClass_(int Line, DWORD Queue, PCWSTR Expected)
{
    DWORD Length = 64;
    WCHAR Class[64] = L"unset";
    HRESULT hr;

    hr = RtwqGetWorkQueueMMCSSClass(Queue, Class, &Length);
    ok_(__FILE__, Line)(hr == S_OK, "RtwqGetWorkQueueMMCSSClass: 0x%lx\n", hr);
    ok_(__FILE__, Line)(!lstrcmpiW(Class, Expected), "class %S, expected %S\n", Class, Expected);
    ok_(__FILE__, Line)(Length == lstrlenW(Expected) + 1, "length %lu\n", Length);
}
#define CheckClass(Queue, Expected) CheckClass_(__LINE__, Queue, Expected)

static void
CheckPriority_(int Line, DWORD Queue, LONG Expected)
{
    LONG Priority = 0xdead;
    HRESULT hr;

    hr = RtwqGetWorkQueueMMCSSPriority(Queue, &Priority);
    ok_(__FILE__, Line)(hr == S_OK && Priority == Expected, "priority 0x%lx, %ld, expected %ld\n", hr, Priority, Expected);
}
#define CheckPriority(Queue, Expected) CheckPriority_(__LINE__, Queue, Expected)

/* The scheduler has priorities from -2 to 2. A refused one leaves the queue as it was. */
static void
TestRefusedPriority(void)
{
    DWORD Queue, TaskId = 0, NewTaskId;
    HRESULT hr;

    hr = RtwqAllocateWorkQueue(RTWQ_STANDARD_WORKQUEUE, &Queue);
    ok(hr == S_OK, "RtwqAllocateWorkQueue: 0x%lx\n", hr);

    hr = RegisterQueue(Queue, L"Audio", 0, 100, &TaskId);
    ok(FAILED(hr), "a new task with priority 100: 0x%lx\n", hr);
    CheckClass(Queue, L"");
    CheckPriority(Queue, 0);
    ok(ProbeQueue(Queue) == ERROR_SUCCESS, "the thread stayed in the refused task\n");

    TaskId = 0;
    hr = RegisterQueue(Queue, L"Audio", 0, 1, &TaskId);
    ok(hr == S_OK && TaskId != 0, "register: 0x%lx, %lu\n", hr, TaskId);
    hr = RegisterQueue(Queue, L"Audio", TaskId, 100, &NewTaskId);
    ok(FAILED(hr), "priority 100 in the same task: 0x%lx\n", hr);
    CheckClass(Queue, L"Audio");
    CheckPriority(Queue, 1);
    hr = RegisterQueue(Queue, L"Playback", 0, -100, &NewTaskId);
    ok(FAILED(hr), "priority -100 in another task: 0x%lx\n", hr);
    CheckClass(Queue, L"Audio");
    CheckPriority(Queue, 1);
    ok(ProbeQueue(Queue) == ERROR_THREAD_ALREADY_IN_TASK, "the thread has left its task\n");

    hr = RegisterQueue(Queue, L"Audio", 0, 2, &NewTaskId);
    ok(hr == S_OK, "register again: 0x%lx\n", hr);
    CheckPriority(Queue, 2);
    hr = UnregisterQueue(Queue);
    ok(hr == S_OK, "unregister: 0x%lx\n", hr);
    ok(RtwqUnlockWorkQueue(Queue) == S_OK, "RtwqUnlockWorkQueue failed\n");
}

static void
TestPrivateQueue(void)
{
    DWORD Queue, SecondQueue, TaskId, SecondTaskId, Length;
    WCHAR Class[8];
    LONG Priority;
    HRESULT hr;

    hr = RtwqAllocateWorkQueue(RTWQ_STANDARD_WORKQUEUE, &Queue);
    ok(hr == S_OK, "RtwqAllocateWorkQueue: 0x%lx\n", hr);
    hr = RtwqAllocateWorkQueue(RTWQ_STANDARD_WORKQUEUE, &SecondQueue);
    ok(hr == S_OK, "RtwqAllocateWorkQueue: 0x%lx\n", hr);

    CheckClass(Queue, L"");
    TaskId = 0xdeadbeef;
    hr = RtwqGetWorkQueueMMCSSTaskId(Queue, &TaskId);
    ok(hr == S_OK && TaskId == 0, "task of a new queue: 0x%lx, %lu\n", hr, TaskId);
    ok(ProbeQueue(Queue) == ERROR_SUCCESS, "the thread of a new queue is in a task\n");

    TaskId = 0;
    hr = RegisterQueue(Queue, L"Audio", 0, 1, &TaskId);
    ok(hr == S_OK, "register: 0x%lx\n", hr);
    ok(TaskId != 0, "no task identifier\n");
    CheckClass(Queue, L"Audio");
    SecondTaskId = 0;
    hr = RtwqGetWorkQueueMMCSSTaskId(Queue, &SecondTaskId);
    ok(hr == S_OK && SecondTaskId == TaskId, "task 0x%lx, %lu, expected %lu\n", hr, SecondTaskId, TaskId);
    Priority = 0xdead;
    hr = RtwqGetWorkQueueMMCSSPriority(Queue, &Priority);
    ok(hr == S_OK && Priority == 1, "priority 0x%lx, %ld\n", hr, Priority);
    ok(ProbeQueue(Queue) == ERROR_THREAD_ALREADY_IN_TASK, "the thread of the queue is not in the task\n");

    Length = 5;
    hr = RtwqGetWorkQueueMMCSSClass(Queue, Class, &Length);
    ok(hr == RTWQ_E_BUFFERTOOSMALL && Length == 6, "short buffer: 0x%lx, %lu\n", hr, Length);
    Length = 0;
    hr = RtwqGetWorkQueueMMCSSClass(Queue, NULL, &Length);
    ok(Length == 6, "no buffer: 0x%lx, %lu\n", hr, Length);

    CheckClass(SecondQueue, L"");
    SecondTaskId = 0;
    hr = RegisterQueue(SecondQueue, L"Audio", TaskId, 0, &SecondTaskId);
    ok(hr == S_OK && SecondTaskId == TaskId, "join a task: 0x%lx, %lu, expected %lu\n", hr, SecondTaskId, TaskId);

    hr = UnregisterQueue(Queue);
    ok(hr == S_OK, "unregister: 0x%lx\n", hr);
    CheckClass(Queue, L"");
    ok(ProbeQueue(Queue) == ERROR_SUCCESS, "the thread is still in the task\n");
    CheckClass(SecondQueue, L"Audio");
    ok(ProbeQueue(SecondQueue) == ERROR_THREAD_ALREADY_IN_TASK, "the other queue has left the task\n");

    hr = RegisterQueue(Queue, L"No such task", 0, 0, &TaskId);
    ok(FAILED(hr), "unknown class: 0x%lx\n", hr);
    CheckClass(Queue, L"");

    ok(RtwqUnlockWorkQueue(SecondQueue) == S_OK, "RtwqUnlockWorkQueue failed\n");
    ok(RtwqUnlockWorkQueue(Queue) == S_OK, "RtwqUnlockWorkQueue failed\n");
    Length = 0;
    hr = RtwqGetWorkQueueMMCSSClass(Queue, NULL, &Length);
    ok(hr == RTWQ_E_INVALID_WORKQUEUE, "released queue: 0x%lx\n", hr);
}

static void
TestPlatform(void)
{
    const DWORD StandardQueue = 1;
    DWORD TaskId = 0, QueueTaskId = 0;
    HRESULT hr;

    CheckClass(StandardQueue, L"");
    hr = RtwqRegisterPlatformWithMMCSS(L"Audio", &TaskId, 0);
    ok(hr == S_OK, "RtwqRegisterPlatformWithMMCSS: 0x%lx\n", hr);
    ok(TaskId != 0, "no task identifier\n");
    CheckClass(StandardQueue, L"Audio");
    hr = RtwqGetWorkQueueMMCSSTaskId(StandardQueue, &QueueTaskId);
    ok(hr == S_OK && QueueTaskId == TaskId, "0x%lx, task %lu, expected %lu\n", hr, QueueTaskId, TaskId);
    ok(ProbeQueue(StandardQueue) == ERROR_THREAD_ALREADY_IN_TASK, "the standard queue is not in the task\n");

    hr = RtwqUnregisterPlatformFromMMCSS();
    ok(hr == S_OK, "RtwqUnregisterPlatformFromMMCSS: 0x%lx\n", hr);
    CheckClass(StandardQueue, L"");
    ok(ProbeQueue(StandardQueue) == ERROR_SUCCESS, "the standard queue is still in the task\n");

    TaskId = 0;
    hr = RtwqRegisterPlatformWithMMCSS(L"No such task", &TaskId, 0);
    ok(FAILED(hr), "unknown class: 0x%lx\n", hr);
    CheckClass(StandardQueue, L"");
    TaskId = 0;
    hr = RtwqRegisterPlatformWithMMCSS(L"Audio", &TaskId, 100);
    ok(FAILED(hr), "priority 100: 0x%lx\n", hr);
    CheckClass(StandardQueue, L"");
    CheckPriority(StandardQueue, 0);
}

START_TEST(WorkQueueMMCSS)
{
    HRESULT hr;

    hr = RtwqStartup();
    ok(hr == S_OK, "RtwqStartup: 0x%lx\n", hr);

    TestPrivateQueue();
    TestRefusedPriority();
    TestPlatform();

    hr = RtwqShutdown();
    ok(hr == S_OK, "RtwqShutdown: 0x%lx\n", hr);
}
