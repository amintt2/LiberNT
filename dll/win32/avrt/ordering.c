/*
 * PROJECT:     LiberNT Multimedia Class Scheduler
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Thread ordering groups
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdarg.h>
#include <stdio.h>
#include <windef.h>
#include <winbase.h>
#include <winnls.h>
#include <rpc.h>
#include <avrt.h>

#define MAX_MEMBERS         1024
#define MIN_INTERVAL        5000LL
#define MAX_INTERVAL        0x1FFFFFFFFFFFFFFFLL
#define NO_DEADLINE         MAXLONGLONG
#define OBJECT_NAME_LENGTH  80

enum MEMBER_STATE { MemberFree, MemberJoined, MemberWaiting, MemberRunning };
enum MEMBER_SIDE { SideBefore, SideParent, SideAfter, SideCount };

/* Shared between processes, 32-bit and 64-bit */
typedef struct _ORDER_MEMBER
{
    UINT64 Sequence;
    INT64 JoinTime;
    UINT32 ThreadId;
    UINT32 Side;
    UINT32 State;
    UINT32 Reserved;
} ORDER_MEMBER;

typedef struct _ORDER_GROUP
{
    INT64 Period;
    INT64 Limit;
    UINT64 LastSequence;
    ORDER_MEMBER Members[MAX_MEMBERS];
} ORDER_GROUP;

/* Only the creator keeps this section open, so the identifier is free again as soon as the group ends. */
typedef struct _ORDER_DIRECTORY
{
    LONG ProcessId;
    volatile LONG Number;
} ORDER_DIRECTORY;

typedef struct _ORDER_INSTANCE
{
    LONG ProcessId;
    LONG Number;
} ORDER_INSTANCE;

typedef struct _ORDER_CONTEXT
{
    struct _ORDER_CONTEXT *Next;
    ORDER_INSTANCE Instance;
    ORDER_GROUP *Group;
    HANDLE Section;
    HANDLE Lock;
    HANDLE Alive;
    HANDLE Run;
    HANDLE Arrived;
    HANDLE Stop;
    HANDLE Server;
    UINT64 Sequence;
    DWORD Slot;
    DWORD ThreadId;
    INT OldPriority;
    BOOL Parent;
} ORDER_CONTEXT;

typedef struct _ORDER_SERVER_SLOT
{
    UINT64 Sequence;
    HANDLE Run;
    HANDLE Arrived;
} ORDER_SERVER_SLOT;

typedef struct _ORDER_SERVER
{
    ORDER_INSTANCE Instance;
    ORDER_GROUP *Group;
    HANDLE Section;
    HANDLE Directory;
    HANDLE Lock;
    HANDLE Alive;
    HANDLE Stop;
    HANDLE Timer;
    ORDER_SERVER_SLOT Slots[MAX_MEMBERS];
} ORDER_SERVER;

/* On the stack of the creator, valid until Ready is set */
typedef struct _ORDER_START
{
    ORDER_SERVER *Server;
    PCWSTR TaskName;
    HANDLE Ready;
    DWORD Error;
} ORDER_START;

static SRWLOCK ContextLock = SRWLOCK_INIT;
static ORDER_CONTEXT *ContextList;
static LONG LastInstance;

static INT64
OrderTime(VOID)
{
    LARGE_INTEGER Counter, Frequency;

    QueryPerformanceCounter(&Counter);
    QueryPerformanceFrequency(&Frequency);
    return Counter.QuadPart / Frequency.QuadPart * 10000000 +
           Counter.QuadPart % Frequency.QuadPart * 10000000 / Frequency.QuadPart;
}

static INT64
OrderDeadline(
    _In_ const ORDER_GROUP *Group,
    _In_ INT64 Start)
{
    return Group->Limit == NO_DEADLINE ? NO_DEADLINE : Start + Group->Limit;
}

static VOID
OrderObjectName(
    _Out_writes_(OBJECT_NAME_LENGTH) PWCHAR Name,
    _In_ const ORDER_INSTANCE *Instance,
    _In_ PCWSTR Kind,
    _In_ UINT64 Sequence)
{
    _snwprintf(Name, OBJECT_NAME_LENGTH, L"Local\\ThreadOrder.%08lx.%08lx.%s.%I64x",
               Instance->ProcessId, Instance->Number, Kind, Sequence);
    Name[OBJECT_NAME_LENGTH - 1] = UNICODE_NULL;
}

static VOID
OrderDirectoryName(
    _Out_writes_(OBJECT_NAME_LENGTH) PWCHAR Name,
    _In_ const GUID *Guid)
{
    _snwprintf(Name, OBJECT_NAME_LENGTH,
               L"Local\\ThreadOrder.{%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}",
               Guid->Data1, Guid->Data2, Guid->Data3, Guid->Data4[0], Guid->Data4[1], Guid->Data4[2],
               Guid->Data4[3], Guid->Data4[4], Guid->Data4[5], Guid->Data4[6], Guid->Data4[7]);
    Name[OBJECT_NAME_LENGTH - 1] = UNICODE_NULL;
}

static VOID
OrderClose(
    _In_opt_ HANDLE Handle)
{
    if (Handle != NULL)
        CloseHandle(Handle);
}

static VOID
OrderLock(
    _In_ HANDLE Lock)
{
    WaitForSingleObject(Lock, INFINITE);
}

static BOOL
OrderOpenMember(
    _In_ const ORDER_INSTANCE *Instance,
    _In_ UINT64 Sequence,
    _Out_ HANDLE *Run,
    _Out_ HANDLE *Arrived)
{
    WCHAR Name[OBJECT_NAME_LENGTH];

    *Arrived = NULL;
    OrderObjectName(Name, Instance, L"Run", Sequence);
    *Run = CreateEventW(NULL, FALSE, FALSE, Name);
    if (*Run == NULL)
        return FALSE;
    OrderObjectName(Name, Instance, L"Arrived", Sequence);
    *Arrived = CreateEventW(NULL, FALSE, FALSE, Name);
    if (*Arrived == NULL)
    {
        CloseHandle(*Run);
        *Run = NULL;
        return FALSE;
    }
    return TRUE;
}

/* The caller holds the lock of the group. */
static DWORD
OrderAddMember(
    _Inout_ ORDER_CONTEXT *Context,
    _In_ UINT32 Side)
{
    ORDER_GROUP *Group = Context->Group;
    DWORD Index, Free = MAX_MEMBERS;
    ORDER_MEMBER *Member;

    for (Index = 0; Index < MAX_MEMBERS; Index++)
    {
        Member = &Group->Members[Index];
        if (Member->State == MemberFree)
        {
            if (Free == MAX_MEMBERS)
                Free = Index;
        }
        else if (Member->ThreadId == Context->ThreadId)
            return ERROR_ALREADY_EXISTS;
    }
    if (Free == MAX_MEMBERS)
        return ERROR_NO_SYSTEM_RESOURCES;

    if (!OrderOpenMember(&Context->Instance, Group->LastSequence + 1, &Context->Run, &Context->Arrived))
        return GetLastError();

    Context->Slot = Free;
    Context->Sequence = ++Group->LastSequence;
    Member = &Group->Members[Free];
    Member->Sequence = Context->Sequence;
    Member->JoinTime = OrderTime();
    Member->ThreadId = Context->ThreadId;
    Member->Side = Side;
    Member->State = MemberJoined;
    return ERROR_SUCCESS;
}

static VOID
OrderInsertContext(
    _Inout_ ORDER_CONTEXT *Context)
{
    Context->OldPriority = GetThreadPriority(GetCurrentThread());
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);

    AcquireSRWLockExclusive(&ContextLock);
    Context->Next = ContextList;
    ContextList = Context;
    ReleaseSRWLockExclusive(&ContextLock);
}

static VOID
OrderFreeContext(
    _In_ ORDER_CONTEXT *Context)
{
    OrderClose(Context->Section);
    OrderClose(Context->Run);
    OrderClose(Context->Arrived);
    OrderClose(Context->Lock);
    OrderClose(Context->Alive);
    OrderClose(Context->Stop);
    OrderClose(Context->Server);
    if (Context->Group != NULL)
        UnmapViewOfFile(Context->Group);
    HeapFree(GetProcessHeap(), 0, Context);
}

/* Only the thread of a context uses and frees it, so the pointer stays valid after the lock is released. */
static ORDER_CONTEXT *
OrderFindContext(
    _In_ HANDLE Handle,
    _In_ BOOL Remove,
    _In_ BOOL Parent)
{
    ORDER_CONTEXT **Link, *Context;
    DWORD Error = ERROR_INVALID_PARAMETER;

    AcquireSRWLockExclusive(&ContextLock);
    for (Link = &ContextList; (Context = *Link) != NULL; Link = &Context->Next)
    {
        if (Context == Handle)
            break;
    }
    if (Context != NULL && (Context->ThreadId != GetCurrentThreadId() || (Remove && Context->Parent != Parent)))
    {
        Error = ERROR_INVALID_FUNCTION;
        Context = NULL;
    }
    if (Context != NULL && Remove)
        *Link = Context->Next;
    ReleaseSRWLockExclusive(&ContextLock);

    if (Context == NULL)
        SetLastError(Error);
    return Context;
}

static VOID
OrderCloseServerSlot(
    _Inout_ ORDER_SERVER_SLOT *Slot)
{
    OrderClose(Slot->Run);
    OrderClose(Slot->Arrived);
    ZeroMemory(Slot, sizeof(*Slot));
}

static ORDER_SERVER_SLOT *
OrderGetServerSlot(
    _Inout_ ORDER_SERVER *Server,
    _In_ DWORD Index,
    _In_ UINT64 Sequence)
{
    ORDER_SERVER_SLOT *Slot = &Server->Slots[Index];

    if (Slot->Sequence == Sequence)
        return Slot;
    OrderCloseServerSlot(Slot);
    if (!OrderOpenMember(&Server->Instance, Sequence, &Slot->Run, &Slot->Arrived))
        return NULL;
    Slot->Sequence = Sequence;
    return Slot;
}

/* Returns FALSE when the group has to end. */
static BOOL
OrderServerWait(
    _In_ ORDER_SERVER *Server,
    _In_opt_ HANDLE Event,
    _In_ INT64 Deadline,
    _Out_ PBOOL TimedOut)
{
    HANDLE Handles[3] = { Server->Stop, Server->Timer, Event };
    LARGE_INTEGER DueTime;
    INT64 Left;
    DWORD Result;

    *TimedOut = FALSE;
    if (Deadline == NO_DEADLINE)
        CancelWaitableTimer(Server->Timer);
    else
    {
        Left = Deadline - OrderTime();
        DueTime.QuadPart = Left > 0 ? -Left : -1;
        if (!SetWaitableTimer(Server->Timer, &DueTime, 0, NULL, NULL, FALSE))
            return FALSE;
    }

    /* The timer stays signaled from an earlier wait only until SetWaitableTimer, but not after a cancel. */
    if (Deadline == NO_DEADLINE)
    {
        Handles[1] = Event;
        Result = WaitForMultipleObjects(Event != NULL ? 2 : 1, Handles, FALSE, INFINITE);
        return Result == WAIT_OBJECT_0 + 1;
    }
    Result = WaitForMultipleObjects(Event != NULL ? 3 : 2, Handles, FALSE, INFINITE);
    *TimedOut = Result == WAIT_OBJECT_0 + 1;
    return Result == WAIT_OBJECT_0 + 1 || Result == WAIT_OBJECT_0 + 2;
}

/* Waits until a running or new member calls AvRtWaitOnThreadOrderingGroup or leaves. */
static BOOL
OrderServerWaitForMember(
    _In_ ORDER_SERVER *Server,
    _In_ DWORD Index,
    _In_ const ORDER_SERVER_SLOT *Slot,
    _In_ INT64 Deadline)
{
    ORDER_MEMBER *Member = &Server->Group->Members[Index];
    BOOL TimedOut, Done, Continue = TRUE;

    do
    {
        if (!OrderServerWait(Server, Slot->Arrived, Deadline, &TimedOut))
            return FALSE;

        OrderLock(Server->Lock);
        Done = Member->Sequence != Slot->Sequence || Member->State == MemberFree || Member->State == MemberWaiting;
        if (!Done && TimedOut)
        {
            Member->State = MemberFree;
            Continue = Member->Side != SideParent;
            Done = TRUE;
        }
        ReleaseMutex(Server->Lock);
    } while (!Done);

    return Continue;
}

static BOOL
OrderServerRunSide(
    _Inout_ ORDER_SERVER *Server,
    _In_ UINT32 Side)
{
    ORDER_GROUP *Group = Server->Group;
    ORDER_MEMBER *Member;
    ORDER_SERVER_SLOT *Slot;
    UINT64 Last = 0;
    DWORD Index, Next;

    for (;;)
    {
        Slot = NULL;
        Next = MAX_MEMBERS;
        OrderLock(Server->Lock);
        for (Index = 0; Index < MAX_MEMBERS; Index++)
        {
            Member = &Group->Members[Index];
            if (Member->State == MemberWaiting && Member->Side == Side && Member->Sequence > Last &&
                (Next == MAX_MEMBERS || Member->Sequence < Group->Members[Next].Sequence))
            {
                Next = Index;
            }
        }
        if (Next != MAX_MEMBERS)
        {
            Member = &Group->Members[Next];
            Last = Member->Sequence;
            Slot = OrderGetServerSlot(Server, Next, Last);
            if (Slot != NULL)
            {
                ResetEvent(Slot->Arrived);
                Member->State = MemberRunning;
                SetEvent(Slot->Run);
            }
        }
        ReleaseMutex(Server->Lock);

        if (Next == MAX_MEMBERS)
            return TRUE;
        if (Slot == NULL)
            return FALSE;
        if (!OrderServerWaitForMember(Server, Next, Slot, OrderDeadline(Group, OrderTime())))
            return FALSE;
    }
}

static VOID
OrderServerRemoveLateMembers(
    _Inout_ ORDER_SERVER *Server)
{
    ORDER_GROUP *Group = Server->Group;
    INT64 Now = OrderTime();
    ORDER_MEMBER *Member;
    DWORD Index;

    OrderLock(Server->Lock);
    for (Index = 0; Index < MAX_MEMBERS; Index++)
    {
        Member = &Group->Members[Index];
        if (Member->State == MemberJoined && OrderDeadline(Group, Member->JoinTime) < Now)
            Member->State = MemberFree;
        if (Member->State == MemberFree && Server->Slots[Index].Sequence != 0)
            OrderCloseServerSlot(&Server->Slots[Index]);
    }
    ReleaseMutex(Server->Lock);
}

static VOID
OrderServerLoop(
    _Inout_ ORDER_SERVER *Server)
{
    ORDER_GROUP *Group = Server->Group;
    ORDER_SERVER_SLOT *Slot;
    INT64 Start, Now;
    BOOL TimedOut;
    UINT32 Side;

    /* The parent is the first member. */
    Slot = OrderGetServerSlot(Server, 0, Group->Members[0].Sequence);
    if (Slot == NULL ||
        !OrderServerWaitForMember(Server, 0, Slot, OrderDeadline(Group, Group->Members[0].JoinTime)))
    {
        return;
    }

    Start = OrderTime();
    for (;;)
    {
        for (Side = SideBefore; Side < SideCount; Side++)
        {
            if (!OrderServerRunSide(Server, Side))
                return;
        }
        OrderServerRemoveLateMembers(Server);

        Start += Group->Period;
        Now = OrderTime();
        if (Start < Now)
            Start = Now;
        if (!OrderServerWait(Server, NULL, Start, &TimedOut))
            return;
    }
}

static VOID
OrderFreeServer(
    _In_ ORDER_SERVER *Server)
{
    DWORD Index;

    for (Index = 0; Index < MAX_MEMBERS; Index++)
        OrderCloseServerSlot(&Server->Slots[Index]);
    OrderClose(Server->Timer);
    OrderClose(Server->Section);
    OrderClose(Server->Directory);
    OrderClose(Server->Lock);
    OrderClose(Server->Alive);
    OrderClose(Server->Stop);
    if (Server->Group != NULL)
        UnmapViewOfFile(Server->Group);
    HeapFree(GetProcessHeap(), 0, Server);
}

static DWORD
WINAPI
OrderServerThread(
    _In_ PVOID Parameter)
{
    ORDER_START *Start = Parameter;
    ORDER_SERVER *Server = Start->Server;
    HANDLE Task = NULL, Alive = Server->Alive;
    DWORD TaskIndex = 0, Index, Error = ERROR_SUCCESS;
    HMODULE Module;

    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (PCWSTR)OrderServerThread, &Module))
        Module = NULL;

    if (Start->TaskName != NULL)
    {
        Task = AvSetMmThreadCharacteristicsW(Start->TaskName, &TaskIndex);
        if (Task == NULL)
            Error = GetLastError();
    }

    /* The members wait for this mutex too, so they notice the end of this thread in any case. */
    WaitForSingleObject(Alive, INFINITE);
    Start->Error = Error;
    SetEvent(Start->Ready);

    if (Error == ERROR_SUCCESS)
        OrderServerLoop(Server);

    OrderLock(Server->Lock);
    for (Index = 0; Index < MAX_MEMBERS; Index++)
        Server->Group->Members[Index].State = MemberFree;
    Server->Group->Limit = 0;
    ReleaseMutex(Server->Lock);

    if (Task != NULL)
        AvRevertMmThreadCharacteristics(Task);
    Server->Alive = NULL;
    OrderFreeServer(Server);
    ReleaseMutex(Alive);
    CloseHandle(Alive);

    if (Module != NULL)
        FreeLibraryAndExitThread(Module, 0);
    return 0;
}

/* A section loses its name with its last handle, also while views exist, so the creator gets the handle. */
static ORDER_GROUP *
OrderMapGroup(
    _In_ const ORDER_INSTANCE *Instance,
    _Out_opt_ HANDLE *NewSection)
{
    WCHAR Name[OBJECT_NAME_LENGTH];
    BOOL Create = NewSection != NULL;
    ORDER_GROUP *Group;
    HANDLE Section;

    OrderObjectName(Name, Instance, L"Group", 0);
    if (Create)
        Section = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, sizeof(*Group), Name);
    else
        Section = OpenFileMappingW(FILE_MAP_READ | FILE_MAP_WRITE, FALSE, Name);
    if (Section == NULL)
        return NULL;
    if (Create && GetLastError() == ERROR_ALREADY_EXISTS)
    {
        CloseHandle(Section);
        SetLastError(ERROR_ALREADY_EXISTS);
        return NULL;
    }

    Group = MapViewOfFile(Section, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, sizeof(*Group));
    if (Create && Group != NULL)
        *NewSection = Section;
    else
        CloseHandle(Section);
    return Group;
}

static HANDLE
OrderDuplicate(
    _In_ HANDLE Handle)
{
    HANDLE Copy;

    if (!DuplicateHandle(GetCurrentProcess(), Handle, GetCurrentProcess(), &Copy, 0, FALSE, DUPLICATE_SAME_ACCESS))
        return NULL;
    return Copy;
}

static BOOL
OrderOpenMutexes(
    _Inout_ ORDER_CONTEXT *Context)
{
    WCHAR Name[OBJECT_NAME_LENGTH];

    OrderObjectName(Name, &Context->Instance, L"Lock", 0);
    Context->Lock = CreateMutexW(NULL, FALSE, Name);
    OrderObjectName(Name, &Context->Instance, L"Alive", 0);
    Context->Alive = CreateMutexW(NULL, FALSE, Name);
    return Context->Lock != NULL && Context->Alive != NULL;
}

static INT64
OrderClampInterval(
    _In_ INT64 Interval)
{
    return min(max(Interval, MIN_INTERVAL), MAX_INTERVAL);
}

static DWORD
OrderStartServer(
    _Inout_ ORDER_CONTEXT *Context,
    _In_ HANDLE Directory,
    _In_opt_ PCWSTR TaskName)
{
    ORDER_START Start = { NULL, TaskName, NULL, ERROR_NO_SYSTEM_RESOURCES };
    ORDER_SERVER *Server;

    Server = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*Server));
    if (Server == NULL)
        return ERROR_NOT_ENOUGH_MEMORY;

    Server->Instance = Context->Instance;
    Server->Group = OrderMapGroup(&Context->Instance, NULL);
    Server->Section = OrderDuplicate(Context->Section);
    Server->Directory = OrderDuplicate(Directory);
    Server->Lock = OrderDuplicate(Context->Lock);
    Server->Alive = OrderDuplicate(Context->Alive);
    Server->Stop = OrderDuplicate(Context->Stop);
    Server->Timer = CreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (Server->Timer == NULL)
        Server->Timer = CreateWaitableTimerW(NULL, FALSE, NULL);
    Start.Server = Server;
    Start.Ready = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (Server->Group != NULL && Server->Section != NULL && Server->Directory != NULL && Server->Lock != NULL &&
        Server->Alive != NULL && Server->Stop != NULL && Server->Timer != NULL && Start.Ready != NULL)
    {
        Context->Server = CreateThread(NULL, 0, OrderServerThread, &Start, 0, NULL);
    }

    if (Context->Server != NULL)
        WaitForSingleObject(Start.Ready, INFINITE);
    else
        OrderFreeServer(Server);
    OrderClose(Start.Ready);
    return Start.Error;
}

BOOL
WINAPI
AvRtCreateThreadOrderingGroupExW(
    _Out_ PHANDLE Context,
    _In_ PLARGE_INTEGER Period,
    _Inout_ GUID *ThreadOrderingGuid,
    _In_opt_ PLARGE_INTEGER Timeout,
    _In_opt_ LPCWSTR TaskName)
{
    WCHAR Name[OBJECT_NAME_LENGTH];
    ORDER_DIRECTORY *Directory;
    ORDER_CONTEXT *NewContext;
    HANDLE DirectorySection;
    INT64 TimeoutValue;
    DWORD Error;
    GUID Guid;

    if (Context == NULL || Period == NULL || ThreadOrderingGuid == NULL)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    Guid = *ThreadOrderingGuid;
    if (IsEqualGUID(&Guid, &GUID_NULL) && FAILED(HRESULT_FROM_WIN32(UuidCreate(&Guid))))
    {
        SetLastError(ERROR_NO_SYSTEM_RESOURCES);
        return FALSE;
    }

    OrderDirectoryName(Name, &Guid);
    DirectorySection = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, sizeof(*Directory), Name);
    if (DirectorySection == NULL)
        return FALSE;
    if (GetLastError() == ERROR_ALREADY_EXISTS)
    {
        CloseHandle(DirectorySection);
        SetLastError(ERROR_ALREADY_EXISTS);
        return FALSE;
    }

    Directory = MapViewOfFile(DirectorySection, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, sizeof(*Directory));
    NewContext = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*NewContext));
    if (Directory == NULL || NewContext == NULL)
    {
        Error = ERROR_NOT_ENOUGH_MEMORY;
        goto Cleanup;
    }

    NewContext->Parent = TRUE;
    NewContext->ThreadId = GetCurrentThreadId();
    NewContext->Instance.ProcessId = GetCurrentProcessId();
    do
    {
        do
        {
            NewContext->Instance.Number = InterlockedIncrement(&LastInstance);
        } while (NewContext->Instance.Number == 0);
        NewContext->Group = OrderMapGroup(&NewContext->Instance, &NewContext->Section);
    } while (NewContext->Group == NULL && GetLastError() == ERROR_ALREADY_EXISTS);
    if (NewContext->Group == NULL || !OrderOpenMutexes(NewContext) ||
        (NewContext->Stop = CreateEventW(NULL, TRUE, FALSE, NULL)) == NULL)
    {
        Error = GetLastError();
        goto Cleanup;
    }

    NewContext->Group->Period = OrderClampInterval(Period->QuadPart);
    if (Timeout == THREAD_ORDER_GROUP_INFINITE_TIMEOUT)
        NewContext->Group->Limit = NO_DEADLINE;
    else
    {
        if (Timeout != NULL && Timeout->QuadPart != 0)
            TimeoutValue = Timeout->QuadPart;
        else if (NewContext->Group->Period > MAX_INTERVAL / 5)
            TimeoutValue = MAX_INTERVAL;
        else
            TimeoutValue = NewContext->Group->Period * 5;
        NewContext->Group->Limit = NewContext->Group->Period + OrderClampInterval(TimeoutValue);
    }

    Error = OrderAddMember(NewContext, SideParent);
    if (Error == ERROR_SUCCESS)
        Error = OrderStartServer(NewContext, DirectorySection, TaskName);
    if (Error == ERROR_SUCCESS)
    {
        Directory->ProcessId = NewContext->Instance.ProcessId;
        InterlockedExchange(&Directory->Number, NewContext->Instance.Number);
        OrderInsertContext(NewContext);
        *ThreadOrderingGuid = Guid;
        *Context = NewContext;
        NewContext = NULL;
    }

Cleanup:
    if (NewContext != NULL)
        OrderFreeContext(NewContext);
    if (Directory != NULL)
        UnmapViewOfFile(Directory);
    CloseHandle(DirectorySection);
    if (Error != ERROR_SUCCESS)
        SetLastError(Error);
    return Error == ERROR_SUCCESS;
}

BOOL
WINAPI
AvRtCreateThreadOrderingGroupExA(
    _Out_ PHANDLE Context,
    _In_ PLARGE_INTEGER Period,
    _Inout_ GUID *ThreadOrderingGuid,
    _In_opt_ PLARGE_INTEGER Timeout,
    _In_opt_ LPCSTR TaskName)
{
    WCHAR TaskNameW[MAX_PATH];

    if (TaskName != NULL && !MultiByteToWideChar(CP_ACP, 0, TaskName, -1, TaskNameW, ARRAYSIZE(TaskNameW)))
    {
        SetLastError(ERROR_INVALID_TASK_NAME);
        return FALSE;
    }
    return AvRtCreateThreadOrderingGroupExW(Context, Period, ThreadOrderingGuid, Timeout,
                                            TaskName != NULL ? TaskNameW : NULL);
}

BOOL
WINAPI
AvRtCreateThreadOrderingGroup(
    _Out_ PHANDLE Context,
    _In_ PLARGE_INTEGER Period,
    _Inout_ GUID *ThreadOrderingGuid,
    _In_opt_ PLARGE_INTEGER Timeout)
{
    return AvRtCreateThreadOrderingGroupExW(Context, Period, ThreadOrderingGuid, Timeout, NULL);
}

BOOL
WINAPI
AvRtJoinThreadOrderingGroup(
    _Out_ PHANDLE Context,
    _In_ GUID *ThreadOrderingGuid,
    _In_ BOOL Before)
{
    WCHAR Name[OBJECT_NAME_LENGTH];
    ORDER_DIRECTORY *Directory;
    ORDER_CONTEXT *NewContext;
    HANDLE Section;
    DWORD Error;

    if (Context == NULL || ThreadOrderingGuid == NULL)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    OrderDirectoryName(Name, ThreadOrderingGuid);
    Section = OpenFileMappingW(FILE_MAP_READ, FALSE, Name);
    if (Section == NULL)
        return FALSE;
    Directory = MapViewOfFile(Section, FILE_MAP_READ, 0, 0, sizeof(*Directory));
    CloseHandle(Section);
    NewContext = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*NewContext));
    if (Directory == NULL || NewContext == NULL)
    {
        Error = ERROR_NOT_ENOUGH_MEMORY;
        goto Cleanup;
    }

    NewContext->ThreadId = GetCurrentThreadId();
    NewContext->Instance.Number = Directory->Number;
    MemoryBarrier();
    NewContext->Instance.ProcessId = Directory->ProcessId;
    if (NewContext->Instance.Number == 0)
    {
        Error = ERROR_FILE_NOT_FOUND;
        goto Cleanup;
    }

    NewContext->Group = OrderMapGroup(&NewContext->Instance, NULL);
    if (NewContext->Group == NULL || !OrderOpenMutexes(NewContext))
    {
        Error = GetLastError();
        goto Cleanup;
    }

    OrderLock(NewContext->Lock);
    if (NewContext->Group->Limit == 0)
        Error = ERROR_FILE_NOT_FOUND;
    else
        Error = OrderAddMember(NewContext, Before ? SideBefore : SideAfter);
    ReleaseMutex(NewContext->Lock);

    if (Error == ERROR_SUCCESS)
    {
        OrderInsertContext(NewContext);
        *Context = NewContext;
        NewContext = NULL;
    }

Cleanup:
    if (NewContext != NULL)
        OrderFreeContext(NewContext);
    if (Directory != NULL)
        UnmapViewOfFile(Directory);
    if (Error != ERROR_SUCCESS)
        SetLastError(Error);
    return Error == ERROR_SUCCESS;
}

/* Changes the state of the calling member; fails when the server removed it. */
static BOOL
OrderSetState(
    _In_ ORDER_CONTEXT *Context,
    _In_ UINT32 State)
{
    ORDER_MEMBER *Member = &Context->Group->Members[Context->Slot];
    BOOL Present;

    OrderLock(Context->Lock);
    Present = Member->State != MemberFree && Member->Sequence == Context->Sequence;
    if (Present)
    {
        Member->State = State;
        SetEvent(Context->Arrived);
    }
    ReleaseMutex(Context->Lock);
    return Present;
}

BOOL
WINAPI
AvRtWaitOnThreadOrderingGroup(
    _In_ HANDLE Context)
{
    ORDER_CONTEXT *Member;
    HANDLE Handles[2];
    DWORD Result;

    Member = OrderFindContext(Context, FALSE, FALSE);
    if (Member == NULL)
        return FALSE;

    if (OrderSetState(Member, MemberWaiting))
    {
        Handles[0] = Member->Run;
        Handles[1] = Member->Alive;
        Result = WaitForMultipleObjects(ARRAYSIZE(Handles), Handles, FALSE, INFINITE);
        if (Result == WAIT_OBJECT_0)
            return TRUE;
        if (Result == WAIT_OBJECT_0 + 1 || Result == WAIT_ABANDONED_0 + 1)
            ReleaseMutex(Member->Alive);
    }

    SetThreadPriority(GetCurrentThread(), Member->OldPriority);
    SetLastError(ERROR_ACCESS_DENIED);
    return FALSE;
}

BOOL
WINAPI
AvRtLeaveThreadOrderingGroup(
    _In_ HANDLE Context)
{
    ORDER_CONTEXT *Member;
    BOOL Present;

    Member = OrderFindContext(Context, TRUE, FALSE);
    if (Member == NULL)
        return FALSE;

    Present = OrderSetState(Member, MemberFree);
    SetThreadPriority(GetCurrentThread(), Member->OldPriority);
    OrderFreeContext(Member);
    if (!Present)
        SetLastError(ERROR_INVALID_PARAMETER);
    return Present;
}

BOOL
WINAPI
AvRtDeleteThreadOrderingGroup(
    _In_ HANDLE Context)
{
    ORDER_CONTEXT *Member;
    BOOL Present;

    Member = OrderFindContext(Context, TRUE, TRUE);
    if (Member == NULL)
        return FALSE;

    Present = OrderSetState(Member, MemberJoined);
    SetEvent(Member->Stop);
    WaitForSingleObject(Member->Server, INFINITE);
    SetThreadPriority(GetCurrentThread(), Member->OldPriority);
    OrderFreeContext(Member);
    if (!Present)
        SetLastError(ERROR_INVALID_PARAMETER);
    return Present;
}
