/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The audio sessions that other processes make, rename, start, stop and end reach the programs that listen
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include <stdlib.h>

static void *test_calloc(size_t count, size_t size);
#define calloc test_calloc
#include "dll/win32/audioses/reactos_session.c"
#include "dll/win32/audioses/sessions.c"
#undef calloc
#include <hostcheck.h>

#define THIS_PROCESS 1
#define EVENTS 32
#define PROCESSES 100

struct fake_event
{
    WCHAR name[104];
    int handles, sets;
};

const GUID GUID_NULL, IID_IUnknown = { 1 }, IID_IAudioSessionControl = { 2 }, IID_IAudioSessionControl2 = { 3 };
const GUID IID_ISimpleAudioVolume = { 4 }, IID_IChannelAudioVolume = { 5 }, IID_IAudioMeterInformation = { 6 };

static struct shared_audio_session_registry storage;
static struct fake_event events[EVENTS];
static BOOL ended[PROCESSES];
static int processes_open, threads, locks_held, module_references;
static DWORD last_error, current_process = THIS_PROCESS;

static int names, states;
static BOOL no_thread, no_module, other_thread, entry_skipped;
static IAudioSessionControl *released_meanwhile;
static size_t failing_size;
static int calls_before_failure;
static AudioSessionState last_state;
static WCHAR last_name[128];

struct fake_client
{
    IAudioSessionNotification iface;
    int made, references;
};

/* Memory runs out, and another thread gives its control back at this moment */
static void *test_calloc(size_t count, size_t size)
{
    if (size != failing_size || calls_before_failure-- > 0)
        return calloc(count, size);
    failing_size = calls_before_failure = 0;
    if (released_meanwhile)
    {
        other_thread = TRUE;
        IAudioSessionControl_Release(released_meanwhile);
        other_thread = FALSE;
        released_meanwhile = NULL;
    }
    return NULL;
}

static size_t length(const WCHAR *text)
{
    size_t count = 0;

    while (text[count])
        count++;
    return count;
}

static struct fake_event *find_event(const WCHAR *name)
{
    int i;

    for (i = 0; i < EVENTS; i++)
    {
        if (events[i].handles && events[i].name[0] && length(events[i].name) == length(name) &&
            !memcmp(events[i].name, name, length(name) * sizeof(WCHAR)))
            return &events[i];
    }
    return NULL;
}

DWORD WINAPI GetLastError(void) { return last_error; }
void WINAPI SetLastError(DWORD error) { last_error = error; }
DWORD WINAPI GetCurrentProcessId(void) { return current_process; }
DWORD WINAPI GetTickCount(void) { return 0; }
BOOL WINAPI ReleaseMutex(HANDLE mutex) { return TRUE; }
BOOL WINAPI InitOnceExecuteOnce(PINIT_ONCE once, PINIT_ONCE_FN function, PVOID parameter, LPVOID *context)
{
    return TRUE;
}

HLOCAL WINAPI LocalFree(HLOCAL memory) { return NULL; }
void WINAPI CoTaskMemFree(LPVOID block) { free(block); }
LPVOID WINAPI CoTaskMemAlloc(SIZE_T size) { return malloc(size); }
HRESULT WINAPI CoInitializeEx(LPVOID reserved, DWORD model) { return S_OK; }
void WINAPI CoUninitialize(void) { }
BOOL WINAPI FreeLibrary(HMODULE module) { module_references--; return TRUE; }
void WINAPI FreeLibraryAndExitThread(HMODULE module, DWORD code) { abort(); }
LSTATUS WINAPI RegOpenKeyExW(HKEY key, LPCWSTR name, DWORD options, REGSAM access, PHKEY result) { return 2; }
DWORD WINAPI GetModuleFileNameW(HMODULE module, LPWSTR path, DWORD size) { path[0] = 0; return 0; }

BOOL WINAPI ConvertStringSecurityDescriptorToSecurityDescriptorW(LPCWSTR text, DWORD revision,
                                                                  PSECURITY_DESCRIPTOR *descriptor, PULONG size)
{
    *descriptor = (PSECURITY_DESCRIPTOR)1;
    return TRUE;
}

HRESULT WINAPI CoCreateGuid(GUID *guid)
{
    static DWORD next;

    ZeroMemory(guid, sizeof(*guid));
    guid->Data1 = ++next;
    return S_OK;
}

BOOL WINAPI GetModuleHandleExW(DWORD flags, LPCWSTR name, HMODULE *module)
{
    if (no_module)
    {
        last_error = ERROR_MOD_NOT_FOUND;
        return FALSE;
    }
    *module = (HMODULE)1;
    module_references++;
    return TRUE;
}

/* The locks are not recursive: a second entry is a deadlock */
void WINAPI AcquireSRWLockExclusive(PSRWLOCK lock)
{
    if (lock->Ptr && other_thread)
    {
        /* The other thread waits until the lock is free */
        entry_skipped = TRUE;
        return;
    }
    if (lock->Ptr)
        abort();
    lock->Ptr = (PVOID)1;
    locks_held++;
}

void WINAPI ReleaseSRWLockExclusive(PSRWLOCK lock)
{
    if (entry_skipped)
    {
        entry_skipped = FALSE;
        return;
    }
    lock->Ptr = NULL;
    locks_held--;
}

void WINAPI AcquireSRWLockShared(PSRWLOCK lock) { AcquireSRWLockExclusive(lock); }
void WINAPI ReleaseSRWLockShared(PSRWLOCK lock) { ReleaseSRWLockExclusive(lock); }

HANDLE WINAPI CreateEventW(LPSECURITY_ATTRIBUTES attributes, BOOL manual, BOOL set, LPCWSTR name)
{
    struct fake_event *event = name ? find_event(name) : NULL;
    int i;

    if (event)
    {
        event->handles++;
        last_error = ERROR_ALREADY_EXISTS;
        return event;
    }
    for (i = 0; events[i].handles; i++)
        ;
    events[i].handles = 1;
    events[i].sets = 0;
    events[i].name[0] = 0;
    if (name)
        memcpy(events[i].name, name, (length(name) + 1) * sizeof(WCHAR));
    return &events[i];
}

HANDLE WINAPI OpenEventW(DWORD access, BOOL inherit, LPCWSTR name)
{
    struct fake_event *event = find_event(name);

    if (event)
        event->handles++;
    return event;
}

BOOL WINAPI SetEvent(HANDLE handle)
{
    ((struct fake_event *)handle)->sets++;
    return TRUE;
}

HANDLE WINAPI OpenProcess(DWORD access, BOOL inherit, DWORD id)
{
    if (id >= PROCESSES || ended[id])
    {
        last_error = ERROR_INVALID_PARAMETER;
        return NULL;
    }
    processes_open++;
    return (HANDLE)(ULONG_PTR)(0x1000 + id);
}

BOOL WINAPI CloseHandle(HANDLE handle)
{
    if ((char *)handle >= (char *)events && (char *)handle < (char *)(events + EVENTS))
        ((struct fake_event *)handle)->handles--;
    else if ((ULONG_PTR)handle >= 0x1000 && (ULONG_PTR)handle < 0x1000 + PROCESSES)
        processes_open--;
    return TRUE;
}

DWORD WINAPI WaitForSingleObject(HANDLE handle, DWORD timeout)
{
    if ((ULONG_PTR)handle >= 0x1000 && (ULONG_PTR)handle < 0x1000 + PROCESSES)
        return ended[(ULONG_PTR)handle - 0x1000] ? WAIT_OBJECT_0 : WAIT_TIMEOUT;
    return WAIT_OBJECT_0;
}

BOOL WINAPI GetProcessTimes(HANDLE process, LPFILETIME created, LPFILETIME left, LPFILETIME kernel, LPFILETIME user)
{
    ZeroMemory(created, sizeof(*created));
    return TRUE;
}

HANDLE WINAPI CreateThread(LPSECURITY_ATTRIBUTES attributes, SIZE_T size, LPTHREAD_START_ROUTINE start,
                           LPVOID parameter, DWORD flags, LPDWORD id)
{
    if (no_thread)
    {
        last_error = ERROR_NOT_ENOUGH_MEMORY;
        return NULL;
    }
    threads++;
    return (HANDLE)2;
}

DWORD WINAPI WaitForMultipleObjects(DWORD count, const HANDLE *handles, BOOL all, DWORD timeout) { abort(); }

LPWSTR WINAPI lstrcpynW(LPWSTR to, LPCWSTR from, int size)
{
    int i;

    for (i = 0; i < size - 1 && from[i]; i++)
        to[i] = from[i];
    to[i] = 0;
    return to;
}

int WINAPI lstrcmpW(LPCWSTR left, LPCWSTR right)
{
    return length(left) != length(right) || memcmp(left, right, length(left) * sizeof(WCHAR));
}

int __cdecl swprintf(WCHAR *buffer, size_t size, const WCHAR *format, ...)
{
    size_t count = 0;
    va_list args;

    va_start(args, format);
    for (; *format; format++)
    {
        const WCHAR *text;

        if (*format != '%')
        {
            buffer[count++] = *format;
            continue;
        }
        format++;
        for (text = va_arg(args, const WCHAR *); *text; text++)
            buffer[count++] = *text;
    }
    va_end(args);
    buffer[count] = 0;
    return count;
}

static HRESULT WINAPI device_get_id(IMMDevice *device, LPWSTR *id)
{
    *id = calloc(2, sizeof(WCHAR));
    (*id)[0] = 'x';
    return S_OK;
}

static struct reactos_audio_session_id make_foreign(DWORD process, DWORD guid);
static DWORD player_after_scan;

static ULONG WINAPI device_add(IMMDevice *device) { return 1; }

/* A round gives the device back between its scan for the clients that exist and the one for the client to come */
static ULONG WINAPI device_release(IMMDevice *device)
{
    DWORD player = player_after_scan;

    player_after_scan = 0;
    if (player)
        make_foreign(player, 1);
    return 1;
}

static HRESULT WINAPI on_created(IAudioSessionNotification *iface, IAudioSessionControl *control)
{
    HOST_CHECK(!locks_held && control);
    CONTAINING_RECORD(iface, struct fake_client, iface)->made++;
    return S_OK;
}

static ULONG WINAPI on_created_add(IAudioSessionNotification *iface)
{
    return ++CONTAINING_RECORD(iface, struct fake_client, iface)->references;
}

static ULONG WINAPI on_created_release(IAudioSessionNotification *iface)
{
    return --CONTAINING_RECORD(iface, struct fake_client, iface)->references;
}

static int event_references;
static ULONG WINAPI on_event_add(IAudioSessionEvents *iface) { return ++event_references; }
static ULONG WINAPI on_event_release(IAudioSessionEvents *iface) { return --event_references; }

static HRESULT WINAPI on_name(IAudioSessionEvents *iface, LPCWSTR name, LPCGUID context)
{
    HOST_CHECK(!locks_held);
    names++;
    lstrcpynW(last_name, name, ARRAYSIZE(last_name));
    return S_OK;
}

static HRESULT WINAPI on_state(IAudioSessionEvents *iface, AudioSessionState state)
{
    HOST_CHECK(!locks_held);
    states++;
    last_state = state;
    return S_OK;
}

static IAudioSessionNotificationVtbl notification_methods =
    { .AddRef = on_created_add, .Release = on_created_release, .OnSessionCreated = on_created };
static IAudioSessionEventsVtbl event_methods =
    { .AddRef = on_event_add, .Release = on_event_release,
      .OnDisplayNameChanged = on_name, .OnStateChanged = on_state };

static IMMDeviceVtbl device_methods =
    { .GetId = device_get_id, .AddRef = device_add, .Release = device_release };
static IMMDevice device = { &device_methods };

static int all_sets(void)
{
    int i, sets = 0;

    for (i = 0; i < EVENTS; i++)
        sets += events[i].handles ? events[i].sets : 0;
    return sets;
}

/* Another process works with the same shared memory */
static struct reactos_audio_session_id make_foreign(DWORD process, DWORD guid)
{
    struct reactos_audio_session_snapshot snapshot;
    struct reactos_audio_session_id id = { 0 };
    GUID session = { guid };

    current_process = process;
    HOST_CHECK(reactos_audio_session_register(&device, &session, 2, &id, &snapshot) == S_OK);
    current_process = THIS_PROCESS;
    return id;
}

/* What the thread does between two waits */
static BOOL run_round(DWORD *waits)
{
    struct watch_report *reports = NULL;
    HANDLE handles[MAXIMUM_WAIT_OBJECTS];
    BOOL more = prepare_watch(handles, waits, &reports);

    send_reports(reports);
    if (more)
        close_processes(handles, waits);
    HOST_CHECK(!processes_open && !locks_held);
    return more;
}

static DWORD count_waits(void)
{
    struct watch_report *reports = NULL;
    HANDLE handles[MAXIMUM_WAIT_OBJECTS];
    DWORD count, result;

    HOST_CHECK(prepare_watch(handles, &count, &reports) && !reports);
    result = count;
    close_processes(handles, &count);
    return result;
}

static void test_names(void)
{
    HANDLE watchers[SESSION_WATCHER_CAPACITY], again;
    struct fake_client client = { { &notification_methods } };
    IAudioSessionEvents listener = { &event_methods };
    IAudioSessionManager2 *manager;
    IAudioSessionControl *control;
    struct audio_session *session;
    struct reactos_audio_session_id id;
    int i;

    for (i = 0; i < SESSION_WATCHER_CAPACITY; i++)
    {
        HOST_CHECK(reactos_audio_session_create_watch(&watchers[i]) == S_OK);
        HOST_CHECK(watchers[i] != NULL && ((struct fake_event *)watchers[i])->handles == 1);
    }
    HOST_CHECK(reactos_audio_session_create_watch(&again) == HRESULT_FROM_WIN32(ERROR_NO_SYSTEM_RESOURCES) && !again);
    id = make_foreign(5, 1);
    for (i = 0; i < SESSION_WATCHER_CAPACITY; i++)
        HOST_CHECK(((struct fake_event *)watchers[i])->sets == 1 && ((struct fake_event *)watchers[i])->handles == 1);

    /* No name is left: a registration that would hear nothing fails and leaves nothing behind */
    HOST_CHECK(AudioSessionManager_Create(&device, &manager) == S_OK);
    HOST_CHECK(FAILED(IAudioSessionManager2_RegisterSessionNotification(manager, &client.iface)));
    HOST_CHECK(!client.references && !threads && !watch_event && !watched);
    HOST_CHECK(IAudioSessionManager2_UnregisterSessionNotification(manager, &client.iface) == E_NOTFOUND);
    IAudioSessionManager2_Release(manager);
    HOST_CHECK(get_session(&device, &id, &session, &(BOOL){ 0 }) == S_OK);
    HOST_CHECK(session_get_control(session, &IID_IAudioSessionControl, (void **)&control) == S_OK);
    session_release(session);
    HOST_CHECK(FAILED(IAudioSessionControl_RegisterAudioSessionNotification(control, &listener)));
    HOST_CHECK(!event_references && !threads && !watch_event && !watched && !session->clients);
    IAudioSessionControl_Release(control);

    CloseHandle(watchers[4]);
    HOST_CHECK(reactos_audio_session_create_watch(&again) == S_OK && again == watchers[4]);

    i = all_sets();
    make_foreign(5, 1);
    HOST_CHECK(all_sets() == i);
    HOST_CHECK(reactos_audio_session_set_state(&id, AudioSessionStateInactive) == S_OK && all_sets() == i);
    HOST_CHECK(reactos_audio_session_set_master(&id, 0.5f) == S_OK && all_sets() == i);
    HOST_CHECK(reactos_audio_session_set_state(&id, AudioSessionStateActive) == S_OK && all_sets() == i + 16);
    HOST_CHECK(reactos_audio_session_set_strings(&id, L"", NULL) == S_OK && all_sets() == i + 32);
    HOST_CHECK(reactos_audio_session_remove_ended() == S_OK && all_sets() == i + 32);
    ended[5] = TRUE;
    HOST_CHECK(reactos_audio_session_remove_ended() == S_OK && all_sets() == i + 48);
    HOST_CHECK(!storage.sessions[id.slot].occupied);
    ended[5] = FALSE;
    for (i = 0; i < SESSION_WATCHER_CAPACITY; i++)
        CloseHandle(watchers[i]);
    HOST_CHECK(!all_sets());
}

static void test_reports(void)
{
    static const WCHAR name[] = { 'n', 'e', 'w', 0 };
    struct fake_client first = { { &notification_methods } }, second = { { &notification_methods } };
    IAudioSessionEvents listener = { &event_methods };
    IAudioSessionControl *control, *own;
    IAudioSessionManager2 *manager, *other;
    IAudioSessionEnumerator *list;
    struct reactos_audio_session_id old, id;
    struct audio_session *session;
    DWORD waits;
    int count;

    old = make_foreign(5, 1);
    HOST_CHECK(AudioSessionManager_Create(&device, &manager) == S_OK);
    HOST_CHECK(AudioSessionManager_Create(&device, &other) == S_OK);
    HOST_CHECK(IAudioSessionManager2_RegisterSessionNotification(manager, &first.iface) == S_OK);
    HOST_CHECK(threads == 1 && !first.made);
    HOST_CHECK(run_round(&waits) && !first.made);
    HOST_CHECK(count_waits() == 2);

    /* A program starts */
    id = make_foreign(6, 1);
    HOST_CHECK(watch_event && ((struct fake_event *)watch_event)->sets);
    HOST_CHECK(run_round(&waits) && first.made == 1);
    HOST_CHECK(run_round(&waits) && first.made == 1);
    HOST_CHECK(count_waits() == 3);
    make_foreign(6, 2);
    HOST_CHECK(run_round(&waits) && first.made == 2);
    HOST_CHECK(count_waits() == 3);

    /* A second client hears nothing about what is there, and takes nothing from the first */
    make_foreign(7, 1);
    HOST_CHECK(IAudioSessionManager2_RegisterSessionNotification(other, &second.iface) == S_OK);
    HOST_CHECK(threads == 1);
    HOST_CHECK(first.made == 3 && second.made == 0);
    HOST_CHECK(run_round(&waits) && first.made == 3 && second.made == 0);
    make_foreign(7, 2);
    HOST_CHECK(run_round(&waits) && first.made == 4 && second.made == 1);
    HOST_CHECK(run_round(&waits) && first.made == 4 && second.made == 1);

    /* Somebody listens to a new session before the watcher has seen it: both clients still hear of it */
    id = make_foreign(8, 1);
    HOST_CHECK(get_session(&device, &id, &session, &(BOOL){ 0 }) == S_OK);
    HOST_CHECK(session_get_control(session, &IID_IAudioSessionControl, (void **)&control) == S_OK);
    session_release(session);
    HOST_CHECK(IAudioSessionControl_RegisterAudioSessionNotification(control, &listener) == S_OK);
    HOST_CHECK(run_round(&waits) && first.made == 5 && second.made == 2);
    HOST_CHECK(run_round(&waits) && first.made == 5 && second.made == 2);
    HOST_CHECK(IAudioSessionControl_UnregisterAudioSessionNotification(control, &listener) == S_OK);
    IAudioSessionControl_Release(control);
    ended[8] = TRUE;
    HOST_CHECK(run_round(&waits) && !states);
    id = make_foreign(6, 1);

    /* session_open tells about the sessions of this process, once */
    HOST_CHECK(session_open(&device, &(GUID){ 9 }, 2, 0, &session) == S_OK && first.made == 6 && second.made == 3);
    HOST_CHECK(run_round(&waits) && first.made == 6 && second.made == 3);
    HOST_CHECK(session_get_control(session, &IID_IAudioSessionControl, (void **)&own) == S_OK);
    HOST_CHECK(IAudioSessionControl_RegisterAudioSessionNotification(own, &listener) == S_OK);
    session_stream_started(session);
    HOST_CHECK(states == 1);
    HOST_CHECK(run_round(&waits) && states == 1);
    session_stream_stopped(session);
    HOST_CHECK(run_round(&waits) && states == 2);
    IAudioSessionControl_Release(own);
    session_release(session);

    /* Changes of a session of another process */
    states = names = 0;
    HOST_CHECK(IAudioSessionManager2_GetSessionEnumerator(manager, &list) == S_OK);
    HOST_CHECK(IAudioSessionEnumerator_GetCount(list, &count) == S_OK && count == 6);
    IAudioSessionEnumerator_Release(list);
    HOST_CHECK(get_session(&device, &id, &session, &(BOOL){ 0 }) == S_OK);
    HOST_CHECK(session_get_control(session, &IID_IAudioSessionControl, (void **)&control) == S_OK);
    session_release(session);
    HOST_CHECK(IAudioSessionControl_RegisterAudioSessionNotification(control, &listener) == S_OK);
    HOST_CHECK(run_round(&waits) && !states && !names);
    reactos_audio_session_set_state(&id, AudioSessionStateActive);
    reactos_audio_session_set_strings(&id, name, NULL);
    HOST_CHECK(run_round(&waits) && states == 1 && last_state == AudioSessionStateActive);
    HOST_CHECK(names == 1 && !lstrcmpW(last_name, name));
    reactos_audio_session_set_master(&id, 0.25f);
    HOST_CHECK(run_round(&waits) && states == 1 && names == 1);

    /* The other clients go: the session that somebody listens to is enough */
    HOST_CHECK(IAudioSessionManager2_UnregisterSessionNotification(manager, &first.iface) == S_OK);
    IAudioSessionManager2_Release(manager);
    IAudioSessionManager2_Release(other);
    HOST_CHECK(!first.references && !second.references);
    HOST_CHECK(run_round(&waits) && count_waits() == 2);

    /* The program crashes, and nobody but its own process handle says so */
    ended[6] = TRUE;
    HOST_CHECK(!run_round(&waits) && states == 2 && last_state == AudioSessionStateExpired);
    HOST_CHECK(!watch_running && !watch_event && !watched && !all_sets());
    HOST_CHECK(IAudioSessionControl_UnregisterAudioSessionNotification(control, &listener) == S_OK);
    IAudioSessionControl_Release(control);
    HOST_CHECK(!sessions && !managers);

    /* A listener that goes ends the thread */
    HOST_CHECK(get_session(&device, &old, &session, &(BOOL){ 0 }) == S_OK);
    HOST_CHECK(session_get_control(session, &IID_IAudioSessionControl, (void **)&control) == S_OK);
    session_release(session);
    HOST_CHECK(IAudioSessionControl_RegisterAudioSessionNotification(control, &listener) == S_OK && threads == 2);
    HOST_CHECK(run_round(&waits));
    IAudioSessionControl_Release(control);
    HOST_CHECK(!run_round(&waits) && !watched && !sessions && !all_sets());
}

static IAudioSessionControl *listen(const struct reactos_audio_session_id *id, IAudioSessionEvents *listener)
{
    IAudioSessionControl *control;
    struct audio_session *session;

    HOST_CHECK(get_session(&device, id, &session, &(BOOL){ 0 }) == S_OK);
    HOST_CHECK(session_get_control(session, &IID_IAudioSessionControl, (void **)&control) == S_OK);
    session_release(session);
    HOST_CHECK(IAudioSessionControl_RegisterAudioSessionNotification(control, listener) == S_OK);
    return control;
}

static void test_failures(void)
{
    static const WCHAR name[] = { 'x', 0 };
    struct fake_client client = { { &notification_methods } };
    IAudioSessionEvents listener = { &event_methods };
    struct reactos_audio_session_id id = make_foreign(9, 1);
    IAudioSessionManager2 *manager;
    IAudioSessionControl *control;
    struct audio_session *session;
    DWORD waits;
    int i;

    HOST_CHECK(AudioSessionManager_Create(&device, &manager) == S_OK);
    for (i = 0; i < 2; i++)
    {
        no_thread = !i;
        no_module = i;
        HOST_CHECK(FAILED(IAudioSessionManager2_RegisterSessionNotification(manager, &client.iface)));
        HOST_CHECK(!client.references && !watch_event && !watch_running && !watched && !module_references);
        HOST_CHECK(get_session(&device, &id, &session, &(BOOL){ 0 }) == S_OK);
        HOST_CHECK(session_get_control(session, &IID_IAudioSessionControl, (void **)&control) == S_OK);
        session_release(session);
        HOST_CHECK(FAILED(IAudioSessionControl_RegisterAudioSessionNotification(control, &listener)));
        HOST_CHECK(!event_references && !watch_event && !watched && !session->clients);
        IAudioSessionControl_Release(control);
    }
    no_thread = no_module = FALSE;

    /* No memory to report a change, while the last control goes */
    control = listen(&id, &listener);
    HOST_CHECK(run_round(&waits));
    reactos_audio_session_set_strings(&id, name, NULL);
    failing_size = sizeof(struct watch_report);
    released_meanwhile = control;
    names = 0;
    run_round(&waits);
    HOST_CHECK(!failing_size && !names && !event_references && !sessions);
    HOST_CHECK(!run_round(&waits) || !run_round(&waits));
    HOST_CHECK(!watched && !watch_event);

    /* No memory to report a creation */
    HOST_CHECK(IAudioSessionManager2_RegisterSessionNotification(manager, &client.iface) == S_OK);
    make_foreign(9, 2);
    failing_size = sizeof(struct watch_report);
    /* The watched session comes first */
    calls_before_failure = sizeof(struct watched_session) == failing_size;
    HOST_CHECK(run_round(&waits) && !failing_size && !client.made && !sessions && client.references == 1);
    make_foreign(9, 3);
    HOST_CHECK(run_round(&waits) && client.made == 1);
    IAudioSessionManager2_Release(manager);
    HOST_CHECK(!client.references && !run_round(&waits) && !sessions);
}

/* A player starts while a second client registers, after the scan for the first one */
static void test_second_client(void)
{
    struct fake_client first = { { &notification_methods } }, second = { { &notification_methods } };
    IAudioSessionManager2 *manager, *other;
    DWORD waits;

    make_foreign(20, 1);
    HOST_CHECK(AudioSessionManager_Create(&device, &manager) == S_OK);
    HOST_CHECK(AudioSessionManager_Create(&device, &other) == S_OK);
    HOST_CHECK(IAudioSessionManager2_RegisterSessionNotification(manager, &first.iface) == S_OK && !first.made);
    HOST_CHECK(!sessions);
    player_after_scan = 21;
    HOST_CHECK(IAudioSessionManager2_RegisterSessionNotification(other, &second.iface) == S_OK);
    HOST_CHECK(!player_after_scan && first.made == 1 && second.made == 0);
    HOST_CHECK(run_round(&waits) && first.made == 1 && second.made == 0);
    HOST_CHECK(run_round(&waits) && first.made == 1 && second.made == 0);
    make_foreign(22, 1);
    HOST_CHECK(run_round(&waits) && first.made == 2 && second.made == 1);
    IAudioSessionManager2_Release(manager);
    IAudioSessionManager2_Release(other);
    HOST_CHECK(!first.references && !second.references && !run_round(&waits) && !sessions);
}

int main(void)
{
    registry = &storage;
    registry_mutex = (HANDLE)1;
    test_names();
    test_reports();
    module_references = 0;
    test_failures();
    test_second_client();
    return HOST_CHECK_DONE();
}
