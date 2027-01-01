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
#include <ndk/rtlfuncs.h>
#include <apitest_iathook.h>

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

/* The task ends with its last thread, so a queue that leaves it and comes back gets another identifier. */
static void
CheckTaskId_(int Line, DWORD Queue, DWORD Expected)
{
    DWORD TaskId = 0xdeadbeef;
    HRESULT hr;

    hr = RtwqGetWorkQueueMMCSSTaskId(Queue, &TaskId);
    ok_(__FILE__, Line)(hr == S_OK && TaskId == Expected, "task 0x%lx, %lu, expected %lu\n", hr, TaskId, Expected);
}
#define CheckTaskId(Queue, Expected) CheckTaskId_(__LINE__, Queue, Expected)

/* The scheduler has priorities from -2 to 2. A refused request leaves the queue as it was. */
static void
TestRefusedRequests(void)
{
    static const struct
    {
        PCWSTR Class;
        BOOL SameTask;
        LONG Priority;
    } Refused[] =
    {
        { L"Audio", TRUE, 100 },
        { L"Audio", TRUE, -3 },
        { L"Audio", FALSE, 100 },
        { L"Playback", FALSE, -100 },
        { L"Playback", TRUE, 0 },
        { L"No such task", FALSE, 0 },
    };
    DWORD Queue, TaskId = 0, NewTaskId, i;
    HRESULT hr;

    hr = RtwqAllocateWorkQueue(RTWQ_STANDARD_WORKQUEUE, &Queue);
    ok(hr == S_OK, "RtwqAllocateWorkQueue: 0x%lx\n", hr);

    hr = RegisterQueue(Queue, L"Audio", 0, 100, &TaskId);
    ok(FAILED(hr), "a new task with priority 100: 0x%lx\n", hr);
    CheckClass(Queue, L"");
    CheckTaskId(Queue, 0);
    CheckPriority(Queue, 0);
    ok(ProbeQueue(Queue) == ERROR_SUCCESS, "the thread stayed in the refused task\n");

    TaskId = 0;
    hr = RegisterQueue(Queue, L"Audio", 0, 1, &TaskId);
    ok(hr == S_OK && TaskId != 0, "register: 0x%lx, %lu\n", hr, TaskId);
    CheckTaskId(Queue, TaskId);
    for (i = 0; i < ARRAYSIZE(Refused); i++)
    {
        hr = RegisterQueue(Queue, Refused[i].Class, Refused[i].SameTask ? TaskId : 0, Refused[i].Priority, &NewTaskId);
        ok(FAILED(hr), "request %lu: 0x%lx\n", i, hr);
        CheckClass(Queue, L"Audio");
        CheckTaskId(Queue, TaskId);
        CheckPriority(Queue, 1);
        ok(ProbeQueue(Queue) == ERROR_THREAD_ALREADY_IN_TASK, "the thread has left its task after request %lu\n", i);
        CheckTaskId(Queue, TaskId);
    }

    /* The identifier still belongs to a task. */
    NewTaskId = 0;
    hr = RegisterQueue(Queue, L"Audio", TaskId, 2, &NewTaskId);
    ok(hr == S_OK && NewTaskId == TaskId, "another priority: 0x%lx, %lu, expected %lu\n", hr, NewTaskId, TaskId);
    CheckTaskId(Queue, TaskId);
    CheckPriority(Queue, 2);
    NewTaskId = 0;
    hr = RegisterQueue(Queue, L"Playback", 0, 0, &NewTaskId);
    ok(hr == S_OK && NewTaskId != 0 && NewTaskId != TaskId, "another task: 0x%lx, %lu\n", hr, NewTaskId);
    CheckClass(Queue, L"Playback");
    CheckTaskId(Queue, NewTaskId);
    ok(ProbeQueue(Queue) == ERROR_THREAD_ALREADY_IN_TASK, "the thread is not in the new task\n");
    hr = UnregisterQueue(Queue);
    ok(hr == S_OK, "unregister: 0x%lx\n", hr);
    ok(RtwqUnlockWorkQueue(Queue) == S_OK, "RtwqUnlockWorkQueue failed\n");
}

/* Calls from rtworkq.dll fail when their bit is set, the first call has bit 0. */
static HANDLE (WINAPI *OriginalJoin)(PCWSTR, DWORD *);
static BOOL (WINAPI *OriginalPriority)(HANDLE, AVRT_PRIORITY);
static LONG JoinCalls, JoinFailures, PriorityCalls, PriorityFailures;

static BOOL
CallFails(LONG *Calls, LONG Failures)
{
    LONG Call = InterlockedIncrement(Calls) - 1;

    return Call < 31 && (Failures & (1 << Call));
}

static HANDLE WINAPI
FailingJoin(PCWSTR Class, DWORD *TaskId)
{
    if (CallFails(&JoinCalls, JoinFailures))
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    return OriginalJoin(Class, TaskId);
}

static BOOL WINAPI
FailingPriority(HANDLE Task, AVRT_PRIORITY Priority)
{
    if (CallFails(&PriorityCalls, PriorityFailures))
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    return OriginalPriority(Task, Priority);
}

/* The only thread of a queue fails to change its task, and in some cases also to come back. The calls are:
   the thread that holds the old task, the change, the way back, and the next item when that failed. */
static void
TestFailedChange(void)
{
    static const struct
    {
        LONG Join, Priority;
    } Failures[] =
    {
        { 1, 0 },   /* the task cannot be held */
        { 2, 0 },   /* the thread cannot join */
        { 0, 2 },   /* it joins, but the priority fails */
        { 6, 0 },   /* it cannot join, and not come back at first */
        { 2, 2 },   /* it cannot join, and the priority fails on the way back */
    };
    HMODULE Module = GetModuleHandleW(L"rtworkq.dll");
    DWORD Queue, TaskId = 0, NewTaskId, Probe, i;
    BOOL JoinHooked, PriorityHooked;
    HRESULT hr;

    hr = RtwqAllocateWorkQueue(RTWQ_STANDARD_WORKQUEUE, &Queue);
    ok(hr == S_OK, "RtwqAllocateWorkQueue: 0x%lx\n", hr);
    /* This also loads the functions, they can be imported with a delay. */
    hr = RegisterQueue(Queue, L"Audio", 0, 1, &TaskId);
    ok(hr == S_OK && TaskId != 0, "register: 0x%lx, %lu\n", hr, TaskId);

    JoinHooked = RedirectIat(Module, "avrt.dll", "AvSetMmThreadCharacteristicsW", (ULONG_PTR)FailingJoin,
                             (ULONG_PTR *)&OriginalJoin);
    PriorityHooked = RedirectIat(Module, "avrt.dll", "AvSetMmThreadPriority", (ULONG_PTR)FailingPriority,
                                 (ULONG_PTR *)&OriginalPriority);
    for (i = 0; SUCCEEDED(hr) && JoinHooked && PriorityHooked && i < ARRAYSIZE(Failures); i++)
    {
        JoinCalls = PriorityCalls = 0;
        JoinFailures = Failures[i].Join;
        PriorityFailures = Failures[i].Priority;
        NewTaskId = 0;
        hr = RegisterQueue(Queue, L"Playback", 0, 2, &NewTaskId);
        ok(hr == HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_MEMORY), "case %lu: 0x%lx\n", i, hr);
        CheckClass(Queue, L"Audio");
        CheckTaskId(Queue, TaskId);
        CheckPriority(Queue, 1);
        Probe = ProbeQueue(Queue);
        ok(Probe == ERROR_THREAD_ALREADY_IN_TASK, "case %lu: the thread is not in a task, %lu\n", i, Probe);
        CheckTaskId(Queue, TaskId);

        /* The identifier still belongs to the task: joining it does not make a new one. */
        JoinFailures = PriorityFailures = 0;
        NewTaskId = 0;
        hr = RegisterQueue(Queue, L"Audio", TaskId, 1, &NewTaskId);
        ok(hr == S_OK && NewTaskId == TaskId, "case %lu: 0x%lx, task %lu, expected %lu\n", i, hr, NewTaskId, TaskId);
    }
    if (JoinHooked)
        RestoreIat(Module, "avrt.dll", "AvSetMmThreadCharacteristicsW", (ULONG_PTR)OriginalJoin);
    if (PriorityHooked)
        RestoreIat(Module, "avrt.dll", "AvSetMmThreadPriority", (ULONG_PTR)OriginalPriority);

    hr = UnregisterQueue(Queue);
    ok(hr == S_OK, "unregister: 0x%lx\n", hr);
    ok(ProbeQueue(Queue) == ERROR_SUCCESS, "the thread is still in a task\n");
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
    TestRefusedRequests();
    TestFailedChange();
    TestPlatform();

    hr = RtwqShutdown();
    ok(hr == S_OK, "RtwqShutdown: 0x%lx\n", hr);
}
