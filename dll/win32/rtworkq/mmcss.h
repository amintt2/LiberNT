/*
 * PROJECT:     LiberNT Real-Time Work Queue
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Registration of work queue threads with the Multimedia Class Scheduler
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

struct mmcss_thread
{
    HANDLE handle;
    DWORD taskid;
    LONG generation;
    /* Holds the task of the queue while this thread is not in it. */
    HANDLE keeper, keeper_stop;
};

struct mmcss_request
{
    IRtwqAsyncCallback IRtwqAsyncCallback_iface;
    LONG refcount;
    DWORD queue_id;
    BOOL enable;
    WCHAR class_name[MMCSS_CLASS_LENGTH];
    DWORD taskid;
    LONG priority;
};

struct mmcss_keeper
{
    const WCHAR *class_name;
    DWORD taskid;
    LONG priority;
    HRESULT hr;
    HANDLE ready;
    HANDLE stop;
};

static DWORD mmcss_fls = FLS_OUT_OF_INDEXES;
static INIT_ONCE mmcss_fls_once = INIT_ONCE_STATIC_INIT;

/* Taken before queues_section. */
static CRITICAL_SECTION platform_mmcss_section;
static CRITICAL_SECTION_DEBUG platform_mmcss_critsect_debug =
{
    0, 0, &platform_mmcss_section,
    { &platform_mmcss_critsect_debug.ProcessLocksList, &platform_mmcss_critsect_debug.ProcessLocksList },
      0, 0, { (DWORD_PTR)(__FILE__ ": platform_mmcss_section") }
};
static CRITICAL_SECTION platform_mmcss_section = { &platform_mmcss_critsect_debug, -1, 0, 0, 0, 0 };
static HANDLE platform_keeper, platform_keeper_stop;

static HRESULT mmcss_set_thread_priority(HANDLE handle, LONG priority)
{
    return AvSetMmThreadPriority(handle, priority) ? S_OK : HRESULT_FROM_WIN32(GetLastError());
}

/* A task identifier is valid only while a thread of the task exists. This thread keeps one alive and gives it to the
   caller at once, the threads of the queues join later. It closes the stop event itself, because a thread that ends
   cannot wait for it, and holds a reference to this module for the same reason. */
static DWORD CALLBACK mmcss_keeper_proc(void *param)
{
    struct mmcss_keeper *keeper = param;
    HANDLE stop = keeper->stop, handle;
    HMODULE module = NULL;

    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (const WCHAR *)mmcss_keeper_proc, &module);
    if ((handle = AvSetMmThreadCharacteristicsW(keeper->class_name, &keeper->taskid)))
    {
        /* The threads of the queues cannot report a priority that is refused. */
        if (FAILED(keeper->hr = mmcss_set_thread_priority(handle, keeper->priority)))
        {
            AvRevertMmThreadCharacteristics(handle);
            handle = NULL;
        }
    }
    else
        keeper->hr = HRESULT_FROM_WIN32(GetLastError());
    SetEvent(keeper->ready);

    if (handle)
    {
        WaitForSingleObject(stop, INFINITE);
        AvRevertMmThreadCharacteristics(handle);
    }
    CloseHandle(stop);
    if (module)
        FreeLibraryAndExitThread(module, 0);
    return 0;
}

static void mmcss_stop_keeper(HANDLE thread, HANDLE stop)
{
    if (!thread)
        return;

    SetEvent(stop);
    WaitForSingleObject(thread, INFINITE);
    CloseHandle(thread);
}

static HRESULT mmcss_start_keeper(const WCHAR *class_name, DWORD *taskid, LONG priority, HANDLE *thread, HANDLE *stop)
{
    struct mmcss_keeper keeper = { class_name, *taskid, priority, E_FAIL };

    *thread = NULL;
    keeper.ready = CreateEventW(NULL, TRUE, FALSE, NULL);
    *stop = keeper.stop = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (keeper.ready && keeper.stop && (*thread = CreateThread(NULL, 0, mmcss_keeper_proc, &keeper, 0, NULL)))
        WaitForSingleObject(keeper.ready, INFINITE);
    else
        keeper.hr = E_OUTOFMEMORY;
    if (keeper.ready)
        CloseHandle(keeper.ready);

    if (FAILED(keeper.hr))
    {
        if (*thread)
        {
            WaitForSingleObject(*thread, INFINITE);
            CloseHandle(*thread);
            *thread = NULL;
        }
        else if (keeper.stop)
            CloseHandle(keeper.stop);
        return keeper.hr;
    }

    *taskid = keeper.taskid;
    return S_OK;
}

static void mmcss_leave(struct mmcss_thread *thread)
{
    if (thread->handle)
        AvRevertMmThreadCharacteristics(thread->handle);
    thread->handle = NULL;
}

static void mmcss_release_keeper(struct mmcss_thread *thread)
{
    mmcss_stop_keeper(thread->keeper, thread->keeper_stop);
    thread->keeper = thread->keeper_stop = NULL;
}

static void CALLBACK mmcss_free_thread(void *data)
{
    struct mmcss_thread *thread = data;

    mmcss_leave(thread);
    /* The thread ends and can hold the loader lock, which the other one needs to end: do not wait. */
    if (thread->keeper)
    {
        SetEvent(thread->keeper_stop);
        CloseHandle(thread->keeper);
    }
    free(thread);
}

static BOOL CALLBACK mmcss_init_fls(INIT_ONCE *once, void *param, void **context)
{
    return (mmcss_fls = FlsAlloc(mmcss_free_thread)) != FLS_OUT_OF_INDEXES;
}

static struct mmcss_thread *mmcss_get_thread(void)
{
    struct mmcss_thread *thread;

    if (!InitOnceExecuteOnce(&mmcss_fls_once, mmcss_init_fls, NULL, NULL))
        return NULL;
    if ((thread = FlsGetValue(mmcss_fls)))
        return thread;
    if (!(thread = calloc(1, sizeof(*thread))))
        return NULL;
    if (!FlsSetValue(mmcss_fls, thread))
    {
        free(thread);
        return NULL;
    }
    return thread;
}

static HRESULT mmcss_join(struct mmcss_thread *thread, const WCHAR *class_name, DWORD *taskid, LONG priority)
{
    HRESULT hr;

    mmcss_leave(thread);
    if (!(thread->handle = AvSetMmThreadCharacteristicsW(class_name, taskid)))
        return HRESULT_FROM_WIN32(GetLastError());
    if (FAILED(hr = mmcss_set_thread_priority(thread->handle, priority)))
        mmcss_leave(thread);
    thread->taskid = *taskid;
    return hr;
}

static LONG mmcss_set_config(struct queue *queue, const WCHAR *class_name, DWORD taskid, LONG priority)
{
    LONG generation;

    EnterCriticalSection(&queue->cs);
    lstrcpynW(queue->mmcss.class_name, class_name, ARRAY_SIZE(queue->mmcss.class_name));
    queue->mmcss.taskid = taskid;
    queue->mmcss.priority = priority;
    if (!(generation = queue->mmcss.generation + 1))
        generation = 1;
    WriteRelease(&queue->mmcss.generation, generation);
    LeaveCriticalSection(&queue->cs);

    return generation;
}

static void mmcss_get_config(struct queue *queue, struct mmcss_config *config)
{
    EnterCriticalSection(&queue->cs);
    *config = queue->mmcss;
    LeaveCriticalSection(&queue->cs);
}

/* Bring the calling thread of a pool in line with what is registered for its queue. */
static void mmcss_sync_thread(struct queue *queue)
{
    LONG generation = ReadAcquire(&queue->mmcss.generation);
    struct mmcss_config config;
    struct mmcss_thread *thread;
    HRESULT hr = S_OK;

    if (!generation || !(thread = mmcss_get_thread()) || thread->generation == generation)
        return;

    mmcss_get_config(queue, &config);
    if (!config.class_name[0])
        mmcss_leave(thread);
    else if (thread->handle && thread->taskid == config.taskid)
    {
        /* The task ends with its last thread, do not leave it for a new priority. */
        if (FAILED(hr = mmcss_set_thread_priority(thread->handle, config.priority)))
            WARN("Failed to set priority %ld, hr %#lx.\n", config.priority, hr);
    }
    else
    {
        hr = mmcss_join(thread, config.class_name, &config.taskid, config.priority);
        if (hr == HRESULT_FROM_WIN32(ERROR_INVALID_TASK_INDEX))
        {
            /* The last thread of the task has ended, start the task again. */
            config.taskid = 0;
            if (SUCCEEDED(hr = mmcss_join(thread, config.class_name, &config.taskid, config.priority)))
            {
                EnterCriticalSection(&queue->cs);
                if (queue->mmcss.generation == config.generation)
                    queue->mmcss.taskid = config.taskid;
                LeaveCriticalSection(&queue->cs);
            }
        }
        if (FAILED(hr))
            WARN("Failed to join %s, hr %#lx.\n", debugstr_w(config.class_name), hr);
    }
    /* Try again before the next item. */
    if (FAILED(hr))
    {
        thread->generation = 0;
        return;
    }
    thread->generation = config.generation;
    mmcss_release_keeper(thread);
}

/* Serial queues have no threads, find the pool that runs their items. */
static HRESULT grab_pool_queue(DWORD queue_id, struct queue **queue)
{
    HRESULT hr;

    while (SUCCEEDED(hr = grab_queue(queue_id, queue)) && (*queue)->ops != &pool_queue_ops)
        queue_id = (*queue)->target_queue;

    return hr;
}

static struct mmcss_request *mmcss_request_from_IRtwqAsyncCallback(IRtwqAsyncCallback *iface)
{
    return CONTAINING_RECORD(iface, struct mmcss_request, IRtwqAsyncCallback_iface);
}

static HRESULT WINAPI mmcss_request_QueryInterface(IRtwqAsyncCallback *iface, REFIID riid, void **obj)
{
    if (IsEqualIID(riid, &IID_IRtwqAsyncCallback) || IsEqualIID(riid, &IID_IUnknown))
    {
        *obj = iface;
        IRtwqAsyncCallback_AddRef(iface);
        return S_OK;
    }

    *obj = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI mmcss_request_AddRef(IRtwqAsyncCallback *iface)
{
    return InterlockedIncrement(&mmcss_request_from_IRtwqAsyncCallback(iface)->refcount);
}

static ULONG WINAPI mmcss_request_Release(IRtwqAsyncCallback *iface)
{
    struct mmcss_request *request = mmcss_request_from_IRtwqAsyncCallback(iface);
    ULONG refcount = InterlockedDecrement(&request->refcount);

    if (!refcount)
        free(request);

    return refcount;
}

static HRESULT WINAPI mmcss_request_GetParameters(IRtwqAsyncCallback *iface, DWORD *flags, DWORD *queue_id)
{
    return E_NOTIMPL;
}

static HRESULT mmcss_request_register(struct mmcss_request *request, struct queue *queue, struct mmcss_thread *thread)
{
    struct mmcss_config config;
    HRESULT hr;

    mmcss_get_config(queue, &config);
    if (thread->handle && request->taskid && request->taskid == thread->taskid
            && !lstrcmpiW(request->class_name, config.class_name))
    {
        if (FAILED(hr = mmcss_set_thread_priority(thread->handle, request->priority)))
            return hr;
    }
    else
    {
        /* This can be the last thread of its task, and the task would end when it leaves. Hold the task until this
           thread is in the new one or back in the old one. */
        if (thread->handle && thread->taskid == config.taskid && !thread->keeper
                && FAILED(hr = mmcss_start_keeper(config.class_name, &config.taskid, config.priority,
                &thread->keeper, &thread->keeper_stop)))
            return hr;
        hr = mmcss_join(thread, request->class_name, &request->taskid, request->priority);
    }

    if (SUCCEEDED(hr))
    {
        thread->generation = mmcss_set_config(queue, request->class_name, request->taskid, request->priority);
        mmcss_release_keeper(thread);
    }
    else
    {
        thread->generation = 0;
        mmcss_sync_thread(queue);
    }

    return hr;
}

static HRESULT WINAPI mmcss_request_Invoke(IRtwqAsyncCallback *iface, IRtwqAsyncResult *result)
{
    struct mmcss_request *request = mmcss_request_from_IRtwqAsyncCallback(iface);
    IRtwqAsyncResult *caller_result = (IRtwqAsyncResult *)IRtwqAsyncResult_GetStateNoAddRef(result);
    struct mmcss_thread *thread;
    struct queue *queue;
    HRESULT hr;

    if (SUCCEEDED(hr = grab_pool_queue(request->queue_id, &queue)))
    {
        if (!(thread = mmcss_get_thread()))
            hr = E_OUTOFMEMORY;
        else if (request->enable)
            hr = mmcss_request_register(request, queue, thread);
        else
        {
            mmcss_leave(thread);
            thread->generation = mmcss_set_config(queue, L"", 0, 0);
            mmcss_release_keeper(thread);
        }
    }

    IRtwqAsyncResult_SetStatus(caller_result, hr);
    return RtwqInvokeCallback(caller_result);
}

static const IRtwqAsyncCallbackVtbl mmcss_request_vtbl =
{
    mmcss_request_QueryInterface,
    mmcss_request_AddRef,
    mmcss_request_Release,
    mmcss_request_GetParameters,
    mmcss_request_Invoke,
};

static HRESULT mmcss_check_class(const WCHAR *class_name)
{
    if (!class_name)
        return E_POINTER;
    if (!*class_name || lstrlenW(class_name) >= MMCSS_CLASS_LENGTH)
        return E_INVALIDARG;
    return S_OK;
}

static HRESULT mmcss_submit_request(DWORD queue_id, const WCHAR *class_name, DWORD taskid, LONG priority,
        IRtwqAsyncCallback *callback, IUnknown *state)
{
    IRtwqAsyncResult *caller_result, *result;
    struct mmcss_request *request;
    HRESULT hr;

    if (!callback)
        return E_POINTER;
    if (!(request = calloc(1, sizeof(*request))))
        return E_OUTOFMEMORY;

    request->IRtwqAsyncCallback_iface.lpVtbl = &mmcss_request_vtbl;
    request->refcount = 1;
    request->queue_id = queue_id;
    request->taskid = taskid;
    request->priority = priority;
    if ((request->enable = class_name != NULL))
        lstrcpynW(request->class_name, class_name, ARRAY_SIZE(request->class_name));

    if (SUCCEEDED(hr = RtwqCreateAsyncResult((IUnknown *)&request->IRtwqAsyncCallback_iface, callback, state,
            &caller_result)))
    {
        hr = RtwqCreateAsyncResult(NULL, &request->IRtwqAsyncCallback_iface, (IUnknown *)caller_result, &result);
        if (SUCCEEDED(hr))
        {
            if (SUCCEEDED(hr = lock_user_queue(queue_id)))
            {
                hr = queue_put_work_item(queue_id, 0, result);
                unlock_user_queue(queue_id);
            }
            IRtwqAsyncResult_Release(result);
        }
        IRtwqAsyncResult_Release(caller_result);
    }
    IRtwqAsyncCallback_Release(&request->IRtwqAsyncCallback_iface);

    return hr;
}

static HRESULT mmcss_finish_request(IRtwqAsyncResult *result, BOOL enable, DWORD *taskid)
{
    struct mmcss_request *request;
    IUnknown *object;
    HRESULT hr;

    if (!result)
        return E_POINTER;
    if (FAILED(hr = IRtwqAsyncResult_GetObject(result, &object)))
        return hr;

    request = mmcss_request_from_IRtwqAsyncCallback((IRtwqAsyncCallback *)object);
    if (((IRtwqAsyncCallback *)object)->lpVtbl != &mmcss_request_vtbl || request->enable != enable)
        hr = E_INVALIDARG;
    else if (SUCCEEDED(hr = IRtwqAsyncResult_GetStatus(result)) && taskid)
        *taskid = request->taskid;
    IUnknown_Release(object);

    return hr;
}

static void mmcss_set_platform_config(const WCHAR *class_name, DWORD taskid, LONG priority)
{
    unsigned int i;

    EnterCriticalSection(&queues_section);
    lstrcpynW(platform_mmcss.class_name, class_name, ARRAY_SIZE(platform_mmcss.class_name));
    platform_mmcss.taskid = taskid;
    platform_mmcss.priority = priority;
    for (i = 0; i < ARRAY_SIZE(system_queues); ++i)
    {
        if (system_queues[i].pool)
            mmcss_set_config(&system_queues[i], class_name, taskid, priority);
    }
    LeaveCriticalSection(&queues_section);
}

static HRESULT mmcss_register_platform(const WCHAR *class_name, DWORD *taskid, LONG priority)
{
    HANDLE thread, stop;
    HRESULT hr;

    if (FAILED(hr = mmcss_start_keeper(class_name, taskid, priority, &thread, &stop)))
        return hr;

    EnterCriticalSection(&platform_mmcss_section);
    mmcss_stop_keeper(platform_keeper, platform_keeper_stop);
    platform_keeper = thread;
    platform_keeper_stop = stop;
    mmcss_set_platform_config(class_name, *taskid, priority);
    LeaveCriticalSection(&platform_mmcss_section);

    return S_OK;
}

static void mmcss_unregister_platform(void)
{
    EnterCriticalSection(&platform_mmcss_section);
    if (platform_keeper)
    {
        mmcss_set_platform_config(L"", 0, 0);
        mmcss_stop_keeper(platform_keeper, platform_keeper_stop);
        platform_keeper = platform_keeper_stop = NULL;
    }
    LeaveCriticalSection(&platform_mmcss_section);
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, void *reserved)
{
    if (reason == DLL_PROCESS_DETACH && !reserved && mmcss_fls != FLS_OUT_OF_INDEXES)
        FlsFree(mmcss_fls);

    return TRUE;
}
