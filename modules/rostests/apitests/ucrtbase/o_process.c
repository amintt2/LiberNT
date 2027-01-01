/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for the process, thread and error state functions of ucrtbase and their _o_ exports
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "o_exports.h"
#include <corecrt_startup.h>
#include <fcntl.h>
#include <float.h>
#include <malloc.h>
#include <math.h>
#include <process.h>
#include <signal.h>
#include <stdio.h>
#include <wchar.h>
#include "o_state.h"

/*
 * No public source describes these functions, so their expectations are not verified: __fpe_flt_rounds, the __p_ functions, __std_exception_copy,
 * __std_exception_destroy, __std_type_info_destroy_list, __std_type_info_name, the functions for the arguments, the initial environment and the WinMain
 * command line, _get_terminate, _getdllprocaddr, _loaddll, _unloaddll, _seh_filter_dll, _seh_filter_exe.
 */

typedef void (__cdecl *VOIDFN)(void);
typedef void (__cdecl *EXITFN)(int);
typedef VOIDFN (__cdecl *SETTERMINATE)(VOIDFN);
typedef int (__cdecl *ROUNDS)(void);
typedef intptr_t (__cdecl *LOADDLL)(char *);
typedef int (__cdecl *UNLOADDLL)(intptr_t);
typedef VOIDFN (__cdecl *GETPROC)(intptr_t, char *, intptr_t);
typedef struct _EXCEPTION_DATA { const char *What; unsigned char DoFree; } EXCEPTION_DATA;
typedef void (__cdecl *EXCEPTIONCOPY)(const EXCEPTION_DATA *, EXCEPTION_DATA *);
typedef void (__cdecl *EXCEPTIONDESTROY)(EXCEPTION_DATA *);
typedef struct _TYPE_DATA { const char *Undecorated; char Decorated[4]; } TYPE_DATA;
typedef const char *(__cdecl *TYPENAME)(TYPE_DATA *, SLIST_HEADER *);
typedef void (__cdecl *TYPELIST)(SLIST_HEADER *);

static char Program[MAX_PATH];
static wchar_t WideProgram[MAX_PATH];
static int Order[3], OrderCount, Signals;
static volatile LONG Reached;

static void __cdecl ExitWith57(void) { ExitProcess(57); }
static int __cdecl ExitWith58(void) { ExitProcess(58); }
static int __cdecl First(void) { Order[OrderCount++] = 1; return 0; }
static int __cdecl Second(void) { Order[OrderCount++] = 2; return 0; }
static void __cdecl OnSignal(int Signal) { Signals += Signal; }

static void __cdecl ExitWith59(const wchar_t *Expression, const wchar_t *Function, const wchar_t *File, unsigned int Line, uintptr_t Reserved)
{
    ExitProcess(59);
}

static void __cdecl CountInvalid(const wchar_t *Expression, const wchar_t *Function, const wchar_t *File, unsigned int Line, uintptr_t Reserved)
{
    Signals++;
}

/* The environment of the tests has O_PROCESS_PARENT, the one they give to a new process has O_PROCESS_GIVEN instead */
static BOOL IsEnvironment(BOOL Given)
{
    const char *Value = getenv(Given ? "O_PROCESS_GIVEN" : "O_PROCESS_PARENT");

    return Value && !strcmp(Value, "yes") && !getenv(Given ? "O_PROCESS_PARENT" : "O_PROCESS_GIVEN");
}

static char EventVariable[60];
static wchar_t WideEventVariable[60];
static const char *const Environment[] = { EventVariable, "O_PROCESS_GIVEN=yes", NULL };
static const wchar_t *const WideEnvironment[] = { WideEventVariable, L"O_PROCESS_GIVEN=yes", NULL };

/* The functions that do not return run in a child: "test o_process KIND EXPORT" */
static void RunChild(const char *Kind, const char *Name)
{
    FARPROC Function = GetProcAddress(GetModuleHandleW(L"ucrtbase.dll"), Name);
    BOOL Given = strstr(Name, "ve") || strstr(Name, "vpe");
    const char *const Arguments[] = { Program, "o_process", "signal", Given ? "given" : "inherited", NULL };
    const wchar_t *const WideArguments[] = { WideProgram, L"o_process", L"signal", Given ? L"given" : L"inherited", NULL };

    if (!strcmp(Kind, "code"))
        ExitProcess(atoi(Name));
    if (!strcmp(Kind, "signal"))
    {
        const char *EventName = getenv("O_PROCESS_EVENT");
        HANDLE Event = EventName ? OpenEventA(EVENT_MODIFY_STATE, FALSE, EventName) : NULL;

        ExitProcess(Event && IsEnvironment(!strcmp(Name, "given")) && SetEvent(Event) ? 0 : 1);
    }
    if (!strcmp(Kind, "given") || !strcmp(Kind, "inherited"))
        ExitProcess(IsEnvironment(Kind[0] == 'g') ? atoi(Name) : 1);
    if (!Function)
        ExitProcess(99);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    if (!strcmp(Kind, "exit"))
        ((EXITFN)Function)(42);
    if (!strcmp(Kind, "atexit"))
    {
        _crt_atexit((_PVFV)ExitWith58);
        ((EXITFN)Function)(42);
    }
    if (!strcmp(Kind, "register"))
    {
        ((int (__cdecl *)(VOIDFN))Function)((VOIDFN)ExitWith58);
        exit(42);
    }
    if (!strcmp(Kind, "cexit"))
    {
        _crt_atexit((_PVFV)First);
        ((VOIDFN)Function)();
        ExitProcess(OrderCount == 1 ? 60 : 1);
    }
    if (!strcmp(Kind, "abort"))
        ((VOIDFN)Function)();
    if (!strcmp(Kind, "purecall"))
    {
        _set_purecall_handler(ExitWith57);
        ((VOIDFN)Function)();
    }
    if (!strcmp(Kind, "invalid"))
    {
        _set_invalid_parameter_handler(ExitWith59);
        ((VOIDFN)Function)();
    }
    if (!strcmp(Kind, "exec"))
        ((intptr_t (__cdecl *)(const char *, const char *const *, const char *const *))Function)(Program, Arguments, Environment);
    if (!strcmp(Kind, "wexec"))
        ((intptr_t (__cdecl *)(const wchar_t *, const wchar_t *const *, const wchar_t *const *))Function)(WideProgram, WideArguments, WideEnvironment);
    ExitProcess(98);
}

static DWORD StartChild(const char *Kind, const char *Name)
{
    STARTUPINFOA Startup = { sizeof(Startup) };
    PROCESS_INFORMATION Process;
    char CommandLine[MAX_PATH + 80];
    DWORD Code = 97;

    sprintf(CommandLine, "\"%s\" o_process %s %s", Program, Kind, Name);
    if (!CreateProcessA(NULL, CommandLine, NULL, NULL, FALSE, 0, NULL, NULL, &Startup, &Process))
        return 96;
    if (WaitForSingleObject(Process.hProcess, 20000) != WAIT_OBJECT_0)
        TerminateProcess(Process.hProcess, 97);
    GetExitCodeProcess(Process.hProcess, &Code);
    CloseHandle(Process.hProcess);
    CloseHandle(Process.hThread);
    return Code;
}

#define CHILD(Kind, Base, Twin, Code) \
    do \
    { \
        const char *Name = Base; \
        ok_int(StartChild(Kind, Base), Code); \
        Name = Twin; \
        ok_int(StartChild(Kind, Twin), Code); \
    } while (0)

static void TestEnd(void)
{
    static const char *const Exec[] = { "_o__execv", "_o__execve", "_o__execvp", "_o__execvpe", "_o__wexecv", "_o__wexecve", "_o__wexecvp", "_o__wexecvpe" };
    HANDLE Event = CreateEventA(NULL, FALSE, FALSE, strchr(EventVariable, '=') + 1);
    unsigned int i;

    CHILD("exit", "exit", "_o_exit", 42);
    CHILD("exit", "_exit", "_o__exit", 42);
    CHILD("atexit", "exit", "_o_exit", 58);
    CHILD("atexit", "_exit", "_o__exit", 42);
    CHILD("register", "_crt_atexit", "_o__crt_atexit", 58);
    CHILD("cexit", "_cexit", "_o__cexit", 60);
    CHILD("abort", "abort", "_o_abort", 3);
    CHILD("abort", "terminate", "_o_terminate", 3);
    CHILD("purecall", "_purecall", "_o__purecall", 57);
    CHILD("invalid", "_invalid_parameter_noinfo_noreturn", "_o__invalid_parameter_noinfo_noreturn", 59);

    for (i = 0; i < _countof(Exec); i++)
    {
        DWORD Code = StartChild(i < 4 ? "exec" : "wexec", Exec[i]);

        ok(Code < 96, "%s: did not replace the process, %lu\n", Exec[i], Code);
        if (Code < 96)
            ok(WaitForSingleObject(Event, 20000) == WAIT_OBJECT_0, "%s: the new program did not run with its environment\n", Exec[i]);
    }
    CloseHandle(Event);
}

static void TestProcesses(void)
{
    BOTH(_spawnv, "_spawnv", "_o__spawnv",
        const char *const Arguments[] = { Program, "o_process", "inherited", "42", NULL };
        int Code = 0;
        intptr_t Process;
        ok_int(pfn(_P_WAIT, Program, Arguments), 42);
        Process = pfn(_P_NOWAIT, Program, Arguments);
        ok_int(_cwait(&Code, Process, 0), Process);
        ok_int(Code, 42);
        errno = 0;
        ok_int(pfn(_P_WAIT, "o_missing.exe", Arguments), -1);
        ok_int(errno, ENOENT));
    BOTH(_spawnvp, "_spawnvp", "_o__spawnvp",
        const char *const Arguments[] = { Program, "o_process", "inherited", "42", NULL };
        int Code = 0;
        intptr_t Process;
        ok_int(pfn(_P_WAIT, Program, Arguments), 42);
        Process = pfn(_P_NOWAIT, Program, Arguments);
        ok_int(_cwait(&Code, Process, 0), Process);
        ok_int(Code, 42);
        errno = 0;
        ok_int(pfn(_P_WAIT, "o_missing.exe", Arguments), -1);
        ok_int(errno, ENOENT));
    BOTH(_spawnve, "_spawnve", "_o__spawnve",
        const char *const Arguments[] = { Program, "o_process", "given", "42", NULL };
        int Code = 0;
        intptr_t Process;
        ok_int(pfn(_P_WAIT, Program, Arguments, Environment), 42);
        Process = pfn(_P_NOWAIT, Program, Arguments, Environment);
        ok_int(_cwait(&Code, Process, 0), Process);
        ok_int(Code, 42);
        errno = 0;
        ok_int(pfn(_P_WAIT, "o_missing.exe", Arguments, Environment), -1);
        ok_int(errno, ENOENT));
    BOTH(_spawnvpe, "_spawnvpe", "_o__spawnvpe",
        const char *const Arguments[] = { Program, "o_process", "given", "42", NULL };
        int Code = 0;
        intptr_t Process;
        ok_int(pfn(_P_WAIT, Program, Arguments, Environment), 42);
        Process = pfn(_P_NOWAIT, Program, Arguments, Environment);
        ok_int(_cwait(&Code, Process, 0), Process);
        ok_int(Code, 42);
        errno = 0;
        ok_int(pfn(_P_WAIT, "o_missing.exe", Arguments, Environment), -1);
        ok_int(errno, ENOENT));
    BOTH(system, "system", "_o_system",
        ok(pfn(NULL) != 0, "%s: no command interpreter\n", Name);
        ok_int(pfn("exit 7"), 7);
        ok_int(pfn("exit 0"), 0));
    BOTH(_popen, "_popen", "_o__popen",
        char Buffer[16] = "";
        FILE *Pipe = pfn("echo abc&exit 5", "r");
        ok(Pipe != NULL, "%s: no pipe\n", Name);
        if (Pipe) { ok_ptr_eq(fgets(Buffer, 16, Pipe), Buffer); ok_a(Buffer, "abc\n"); ok_int(_pclose(Pipe), 5); };
        errno = 0;
        ok_ptr_eq(pfn("echo", "q"), NULL);
        ok_int(errno, EINVAL));
    BOTH(_wspawnv, "_wspawnv", "_o__wspawnv",
        const wchar_t *const Arguments[] = { WideProgram, L"o_process", L"inherited", L"42", NULL };
        int Code = 0;
        intptr_t Process;
        ok_int(pfn(_P_WAIT, WideProgram, Arguments), 42);
        Process = pfn(_P_NOWAIT, WideProgram, Arguments);
        ok_int(_cwait(&Code, Process, 0), Process);
        ok_int(Code, 42);
        errno = 0;
        ok_int(pfn(_P_WAIT, L"o_missing.exe", Arguments), -1);
        ok_int(errno, ENOENT));
    BOTH(_wspawnvp, "_wspawnvp", "_o__wspawnvp",
        const wchar_t *const Arguments[] = { WideProgram, L"o_process", L"inherited", L"42", NULL };
        int Code = 0;
        intptr_t Process;
        ok_int(pfn(_P_WAIT, WideProgram, Arguments), 42);
        Process = pfn(_P_NOWAIT, WideProgram, Arguments);
        ok_int(_cwait(&Code, Process, 0), Process);
        ok_int(Code, 42);
        errno = 0;
        ok_int(pfn(_P_WAIT, L"o_missing.exe", Arguments), -1);
        ok_int(errno, ENOENT));
    BOTH(_wspawnve, "_wspawnve", "_o__wspawnve",
        const wchar_t *const Arguments[] = { WideProgram, L"o_process", L"given", L"42", NULL };
        int Code = 0;
        intptr_t Process;
        ok_int(pfn(_P_WAIT, WideProgram, Arguments, WideEnvironment), 42);
        Process = pfn(_P_NOWAIT, WideProgram, Arguments, WideEnvironment);
        ok_int(_cwait(&Code, Process, 0), Process);
        ok_int(Code, 42);
        errno = 0;
        ok_int(pfn(_P_WAIT, L"o_missing.exe", Arguments, WideEnvironment), -1);
        ok_int(errno, ENOENT));
    BOTH(_wspawnvpe, "_wspawnvpe", "_o__wspawnvpe",
        const wchar_t *const Arguments[] = { WideProgram, L"o_process", L"given", L"42", NULL };
        int Code = 0;
        intptr_t Process;
        ok_int(pfn(_P_WAIT, WideProgram, Arguments, WideEnvironment), 42);
        Process = pfn(_P_NOWAIT, WideProgram, Arguments, WideEnvironment);
        ok_int(_cwait(&Code, Process, 0), Process);
        ok_int(Code, 42);
        errno = 0;
        ok_int(pfn(_P_WAIT, L"o_missing.exe", Arguments, WideEnvironment), -1);
        ok_int(errno, ENOENT));
    BOTH(_wsystem, "_wsystem", "_o__wsystem",
        ok(pfn(NULL) != 0, "%s: no command interpreter\n", Name);
        ok_int(pfn(L"exit 7"), 7);
        ok_int(pfn(L"exit 0"), 0));
    BOTH(_wpopen, "_wpopen", "_o__wpopen",
        char Buffer[16] = "";
        FILE *Pipe = pfn(L"echo abc&exit 5", L"r");
        ok(Pipe != NULL, "%s: no pipe\n", Name);
        if (Pipe) { ok_ptr_eq(fgets(Buffer, 16, Pipe), Buffer); ok_a(Buffer, "abc\n"); ok_int(_pclose(Pipe), 5); };
        errno = 0;
        ok_ptr_eq(pfn(L"echo", L"q"), NULL);
        ok_int(errno, EINVAL));
    BOTH(_pclose, "_pclose", "_o__pclose",
        FILE *Pipe = _popen("exit 6", "r");
        ok_int(pfn(Pipe), 6);
        errno = 0;
        ok_int(pfn(NULL), -1);
        ok_int(errno, EINVAL));
    BOTH(_cwait, "_cwait", "_o__cwait",
        const char *const Arguments[] = { Program, "o_process", "code", "43", NULL };
        int Code = 0;
        intptr_t Process = _spawnv(_P_NOWAIT, Program, Arguments);
        ok_int(pfn(&Code, Process, 0), Process);
        ok_int(Code, 43);
        errno = 0;
        ok_int(pfn(&Code, -1, 0), -1);
        ok_int(errno, ECHILD));
}

static unsigned __stdcall ThreadEx(void *Argument)
{
    return *(unsigned int *)Argument;
}

static void __cdecl ThreadPlain(void *Argument)
{
    SetEvent(Argument);
}

static unsigned __stdcall ThreadEnd(void *Function)
{
    ((VOIDFN)Function)();
    Reached = 1;
    return 5;
}

static unsigned __stdcall ThreadEndEx(void *Function)
{
    ((void (__cdecl *)(unsigned))Function)(77);
    Reached = 1;
    return 5;
}

static DWORD JoinThread(uintptr_t Thread)
{
    DWORD Code = 0;

    WaitForSingleObject((HANDLE)Thread, 10000);
    GetExitCodeThread((HANDLE)Thread, &Code);
    CloseHandle((HANDLE)Thread);
    return Code;
}

static void TestThreads(void)
{
    BOTH(_beginthreadex, "_beginthreadex", "_o__beginthreadex",
        unsigned int Id = 0, Value = 1234;
        uintptr_t Thread = pfn(NULL, 0, ThreadEx, &Value, 0, &Id);
        ok(Thread != 0 && Id != 0, "%s: no thread\n", Name);
        ok_int(JoinThread(Thread), 1234);
        errno = 0;
        ok_int(pfn(NULL, 0, NULL, NULL, 0, NULL), 0);
        ok_int(errno, EINVAL));
    BOTH(_beginthread, "_beginthread", "_o__beginthread",
        HANDLE Event = CreateEventW(NULL, FALSE, FALSE, NULL);
        uintptr_t Thread = pfn(ThreadPlain, 0, Event);
        ok(Thread != 0 && Thread != (uintptr_t)-1, "%s: no thread\n", Name);
        ok_int(WaitForSingleObject(Event, 10000), WAIT_OBJECT_0);
        CloseHandle(Event);
        errno = 0;
        ok_int(pfn(NULL, 0, NULL), -1);
        ok_int(errno, EINVAL));
    BOTH(_endthread, "_endthread", "_o__endthread",
        Reached = 0;
        ok_int(JoinThread(_beginthreadex(NULL, 0, ThreadEnd, pfn, 0, NULL)), 0);
        ok_int(Reached, 0));
    BOTH(_endthreadex, "_endthreadex", "_o__endthreadex",
        Reached = 0;
        ok_int(JoinThread(_beginthreadex(NULL, 0, ThreadEndEx, pfn, 0, NULL)), 77);
        ok_int(Reached, 0));
}

static void TestState(void)
{
    BOTH(_errno, "_errno", "_o__errno",
        errno = 33;
        ok_int(*pfn(), 33);
        *pfn() = 34;
        ok_int(errno, 34));
    BOTH(_get_errno, "_get_errno", "_o__get_errno",
        int Value = 0;
        _set_errno(33);
        ok_int(pfn(&Value), 0);
        ok_int(Value, 33);
        ok_int(pfn(NULL), EINVAL));
    BOTH(_set_errno, "_set_errno", "_o__set_errno",
        ok_int(pfn(33), 0);
        ok_int(errno, 33));
    BOTH(_get_doserrno, "_get_doserrno", "_o__get_doserrno",
        unsigned long Value = 0;
        _set_doserrno(33);
        ok_int(pfn(&Value), 0);
        ok_int(Value, 33);
        ok_int(pfn(NULL), EINVAL));
    BOTH(_set_doserrno, "_set_doserrno", "_o__set_doserrno",
        ok_int(pfn(33), 0);
        ok_int(_doserrno, 33));
    BOTH(_get_fmode, "_get_fmode", "_o__get_fmode",
        int Mode = 0;
        _set_fmode(_O_BINARY);
        ok_int(pfn(&Mode), 0);
        ok_int(Mode, _O_BINARY);
        _set_fmode(_O_TEXT);
        ok_int(pfn(NULL), EINVAL));
    BOTH(_set_fmode, "_set_fmode", "_o__set_fmode",
        int Mode = 0;
        ok_int(pfn(_O_BINARY), 0);
        _get_fmode(&Mode);
        ok_int(Mode, _O_BINARY);
        ok_int(pfn(1), EINVAL);
        ok_int(pfn(_O_TEXT), 0));
    BOTH(__p__fmode, "__p__fmode", "_o___p__fmode",
        _set_fmode(_O_BINARY);
        ok_int(*pfn(), _O_BINARY);
        *pfn() = _O_TEXT;
        _get_fmode(&Signals);
        ok_int(Signals, _O_TEXT));
    BOTH(__p__commode, "__p__commode", "_o___p__commode",
        ok_int(*pfn(), 0));
    BOTH(_set_app_type, "_set_app_type", "_o__set_app_type",
        pfn(_crt_gui_app);
        ok_int(_query_app_type(), _crt_gui_app);
        pfn(_crt_console_app);
        ok_int(_query_app_type(), _crt_console_app));
    BOTH(_seterrormode, "_seterrormode", "_o__seterrormode",
        UINT Old = GetErrorMode();
        pfn(SEM_FAILCRITICALERRORS);
        ok_int(GetErrorMode() & SEM_FAILCRITICALERRORS, SEM_FAILCRITICALERRORS);
        pfn(0);
        ok_int(GetErrorMode() & SEM_FAILCRITICALERRORS, 0);
        SetErrorMode(Old));
    BOTH(_controlfp_s, "_controlfp_s", "_o__controlfp_s",
        unsigned int Old = 0, Current = 0;
        ok_int(pfn(&Old, 0, 0), 0);
        ok_int(pfn(&Current, _RC_DOWN, _MCW_RC), 0);
        ok_int(Current & _MCW_RC, _RC_DOWN);
        ok(rint(1.75) == 1.0, "%s: the rounding did not change\n", Name);
        ok_int(pfn(&Current, _RC_UP, _MCW_RC), 0);
        ok(rint(1.25) == 2.0, "%s: the rounding did not change\n", Name);
        ok_int(pfn(NULL, Old, _MCW_RC), 0);
        ok(rint(1.25) == 1.0, "%s: the rounding did not come back\n", Name));
    /* C11 5.2.4.2.2: FLT_ROUNDS */
    BOTH_TYPE(ROUNDS, "__fpe_flt_rounds", "_o___fpe_flt_rounds",
        unsigned int Old, Current;
        _controlfp_s(&Old, 0, 0);
        ok_int(pfn(), 1);
        _controlfp_s(&Current, _RC_CHOP, _MCW_RC);
        ok_int(pfn(), 0);
        _controlfp_s(&Current, _RC_UP, _MCW_RC);
        ok_int(pfn(), 2);
        _controlfp_s(&Current, _RC_DOWN, _MCW_RC);
        ok_int(pfn(), 3);
        _controlfp_s(&Current, Old, _MCW_RC));
    BOTH(_sleep, "_sleep", "_o__sleep",
        LARGE_INTEGER Before, After, Frequency;
        QueryPerformanceFrequency(&Frequency);
        QueryPerformanceCounter(&Before);
        pfn(50);
        QueryPerformanceCounter(&After);
        ok((After.QuadPart - Before.QuadPart) * 1000 / Frequency.QuadPart >= 30, "%s: came back at once\n", Name));
}

static void TestHandlers(void)
{
    BOTH(_set_invalid_parameter_handler, "_set_invalid_parameter_handler", "_o__set_invalid_parameter_handler",
        _invalid_parameter_handler Old = pfn(CountInvalid);
        Signals = 0;
        _set_errno(0);
        _get_errno(NULL);
        ok_int(Signals, 1);
        ok_ptr_eq(pfn(Old), CountInvalid));
    BOTH(_get_invalid_parameter_handler, "_get_invalid_parameter_handler", "_o__get_invalid_parameter_handler",
        _invalid_parameter_handler Old = _set_invalid_parameter_handler(CountInvalid);
        ok_ptr_eq(pfn(), CountInvalid);
        _set_invalid_parameter_handler(Old);
        ok_ptr_eq(pfn(), Old));
    BOTH(_set_thread_local_invalid_parameter_handler, "_set_thread_local_invalid_parameter_handler", "_o__set_thread_local_invalid_parameter_handler",
        ok_ptr_eq(pfn(CountInvalid), NULL);
        Signals = 0;
        _get_errno(NULL);
        ok_int(Signals, 1);
        ok_ptr_eq(pfn(NULL), CountInvalid);
        _get_errno(NULL);
        ok_int(Signals, 1));
    BOTH(_get_thread_local_invalid_parameter_handler, "_get_thread_local_invalid_parameter_handler", "_o__get_thread_local_invalid_parameter_handler",
        ok_ptr_eq(pfn(), NULL);
        _set_thread_local_invalid_parameter_handler(CountInvalid);
        ok_ptr_eq(pfn(), CountInvalid);
        _set_thread_local_invalid_parameter_handler(NULL));
    BOTH(_invalid_parameter_noinfo, "_invalid_parameter_noinfo", "_o__invalid_parameter_noinfo",
        _invalid_parameter_handler Old = _set_invalid_parameter_handler(CountInvalid);
        Signals = 0;
        pfn();
        ok_int(Signals, 1);
        _set_invalid_parameter_handler(Old));
    BOTH_TYPE(SETTERMINATE, "set_terminate", "_o_set_terminate",
        VOIDFN Old = pfn(ExitWith57);
        ok_ptr_eq(pfn(Old), ExitWith57));
    BOTH_TYPE(VOIDFN, "_get_terminate", "_o__get_terminate",
        VOIDFN (__cdecl *Set)(VOIDFN) = (SETTERMINATE)GetCrtExport("set_terminate");
        VOIDFN Old = Set(ExitWith57);
        ok_ptr_eq(((VOIDFN (__cdecl *)(void))pfn)(), ExitWith57);
        Set(Old));
    BOTH(_set_abort_behavior, "_set_abort_behavior", "_o__set_abort_behavior",
        unsigned int Old = pfn(0, _CALL_REPORTFAULT);
        ok_int(pfn(_CALL_REPORTFAULT, _CALL_REPORTFAULT) & _CALL_REPORTFAULT, 0);
        ok_int(pfn(Old, _CALL_REPORTFAULT) & _CALL_REPORTFAULT, _CALL_REPORTFAULT));
    BOTH(raise, "raise", "_o_raise",
        Signals = 0;
        signal(SIGTERM, OnSignal);
        ok_int(pfn(SIGTERM), 0);
        ok_int(Signals, SIGTERM);
        signal(SIGTERM, SIG_IGN);
        ok_int(pfn(SIGTERM), 0);
        ok_int(Signals, SIGTERM);
        signal(SIGTERM, SIG_DFL);
        errno = 0;
        ok(pfn(999) != 0, "%s: no error\n", Name);
        ok_int(errno, EINVAL));
    BOTH(_seh_filter_exe, "_seh_filter_exe", "_o__seh_filter_exe",
        EXCEPTION_RECORD Record = { 0xc0000005 };
        CONTEXT Context = { 0 };
        EXCEPTION_POINTERS Pointers = { &Record, &Context };
        Signals = 0;
        ok_int(pfn(0xc0000005, &Pointers), EXCEPTION_CONTINUE_SEARCH);
        signal(SIGSEGV, OnSignal);
        ok_int(pfn(0xc0000005, &Pointers), EXCEPTION_CONTINUE_EXECUTION);
        ok_int(Signals, SIGSEGV);
        ok_int(pfn(0x12345678, &Pointers), EXCEPTION_CONTINUE_SEARCH));
    BOTH(_seh_filter_dll, "_seh_filter_dll", "_o__seh_filter_dll",
        EXCEPTION_RECORD Record = { 0xc0000005 };
        CONTEXT Context = { 0 };
        EXCEPTION_POINTERS Pointers = { &Record, &Context };
        Signals = 0;
        signal(SIGSEGV, OnSignal);
        ok_int(pfn(0xc0000005, &Pointers), EXCEPTION_CONTINUE_SEARCH);
        ok_int(Signals, 0);
        signal(SIGSEGV, SIG_DFL));
    BOTH(_initialize_onexit_table, "_initialize_onexit_table", "_o__initialize_onexit_table",
        _onexit_table_t Table = { 0 };
        OrderCount = 0;
        ok_int(pfn(&Table), 0);
        ok_ptr_eq(Table._first, Table._last);
        ok_ptr_eq(Table._first, Table._end);
        _register_onexit_function(&Table, First);
        /* A table with functions is not cleared */
        ok_int(pfn(&Table), 0);
        ok_int(_execute_onexit_table(&Table), 0);
        ok_int(OrderCount, 1);
        ok_int(pfn(NULL), -1));
    BOTH(_register_onexit_function, "_register_onexit_function", "_o__register_onexit_function",
        _onexit_table_t Table = { 0 };
        OrderCount = 0;
        _initialize_onexit_table(&Table);
        ok_int(pfn(&Table, First), 0);
        ok_int(pfn(&Table, Second), 0);
        _execute_onexit_table(&Table);
        ok_int(OrderCount, 2);
        ok_int(Order[0], 2);
        ok_int(Order[1], 1);
        ok_int(pfn(NULL, First), -1));
    BOTH(_execute_onexit_table, "_execute_onexit_table", "_o__execute_onexit_table",
        _onexit_table_t Table = { 0 };
        OrderCount = 0;
        _initialize_onexit_table(&Table);
        _register_onexit_function(&Table, First);
        ok_int(pfn(&Table), 0);
        ok_int(OrderCount, 1);
        ok_int(pfn(&Table), 0);
        ok_int(OrderCount, 1);
        ok_int(pfn(NULL), -1));
}

static void TestStartup(void)
{
    BOTH(__p__acmdln, "__p__acmdln", "_o___p__acmdln",
        ok_a(*pfn(), GetCommandLineA()));
    BOTH(__p__pgmptr, "__p__pgmptr", "_o___p__pgmptr",
        ok_a(*pfn(), Program));
    BOTH(_get_pgmptr, "_get_pgmptr", "_o__get_pgmptr",
        char *Path = NULL;
        ok_int(pfn(&Path), 0);
        ok_a(Path, Program);
        ok_int(pfn(NULL), EINVAL));
    BOTH(__p___argv, "__p___argv", "_o___p___argv",
        _configure_narrow_argv(_crt_argv_unexpanded_arguments);
        ok_a((*pfn())[1], "o_process");
        ok_ptr_eq((*pfn())[*__p___argc()], NULL));
    BOTH(_configure_narrow_argv, "_configure_narrow_argv", "_o__configure_narrow_argv",
        ok_int(pfn(_crt_argv_unexpanded_arguments), 0);
        ok_a((*__p___argv())[1], "o_process");
        ok_int(pfn(99), EINVAL));
    BOTH(_initialize_narrow_environment, "_initialize_narrow_environment", "_o__initialize_narrow_environment",
        ok_int(pfn(), 0);
        ok(*__p__environ() != NULL, "%s: no environment\n", Name));
    BOTH(_get_initial_narrow_environment, "_get_initial_narrow_environment", "_o__get_initial_narrow_environment",
        char **Entry;
        BOOL Found = FALSE;
        _initialize_narrow_environment();
        for (Entry = pfn(); Entry && *Entry; Entry++) Found |= !_strnicmp(*Entry, "PATH=", 5);
        ok(Found, "%s: no PATH\n", Name));
    BOTH(_get_narrow_winmain_command_line, "_get_narrow_winmain_command_line", "_o__get_narrow_winmain_command_line",
        char *Arguments = pfn();
        ok(Arguments && !strncmp(Arguments, "o_process", 9), "%s: wrong arguments\n", Name));
    BOTH(__p__wcmdln, "__p__wcmdln", "_o___p__wcmdln",
        ok_w(*pfn(), GetCommandLineW()));
    BOTH(__p___wargv, "__p___wargv", "_o___p___wargv",
        _configure_wide_argv(_crt_argv_unexpanded_arguments);
        ok_w((*pfn())[1], L"o_process");
        ok_ptr_eq((*pfn())[*__p___argc()], NULL));
    BOTH(_configure_wide_argv, "_configure_wide_argv", "_o__configure_wide_argv",
        ok_int(pfn(_crt_argv_unexpanded_arguments), 0);
        ok_w((*__p___wargv())[1], L"o_process");
        ok_int(pfn(99), EINVAL));
    BOTH(__p__wpgmptr, "__p__wpgmptr", "_o___p__wpgmptr",
        ok_w(*pfn(), WideProgram));
    BOTH(_get_wpgmptr, "_get_wpgmptr", "_o__get_wpgmptr",
        wchar_t *Path = NULL;
        ok_int(pfn(&Path), 0);
        ok_w(Path, WideProgram);
        ok_int(pfn(NULL), EINVAL));
    BOTH(_initialize_wide_environment, "_initialize_wide_environment", "_o__initialize_wide_environment",
        ok_int(pfn(), 0);
        ok(*__p__wenviron() != NULL, "%s: no environment\n", Name));
    BOTH(_get_initial_wide_environment, "_get_initial_wide_environment", "_o__get_initial_wide_environment",
        wchar_t **Entry;
        BOOL Found = FALSE;
        _initialize_wide_environment();
        for (Entry = pfn(); Entry && *Entry; Entry++) Found |= !_wcsnicmp(*Entry, L"PATH=", 5);
        ok(Found, "%s: no PATH\n", Name));
    BOTH(_get_wide_winmain_command_line, "_get_wide_winmain_command_line", "_o__get_wide_winmain_command_line",
        wchar_t *Arguments = pfn();
        ok(Arguments && !wcsncmp(Arguments, L"o_process", 9), "%s: wrong arguments\n", Name));
    BOTH(__p___argc, "__p___argc", "_o___p___argc",
        ok_int(*pfn(), 3));
    BOTH_TYPE(LOADDLL, "_loaddll", "_o__loaddll",
        intptr_t Module = pfn("version.dll");
        ok_ptr_eq(Module, GetModuleHandleA("version.dll"));
        ok(Module != 0, "%s: not loaded\n", Name);
        FreeLibrary((HMODULE)Module);
        ok_int(pfn("o_missing.dll"), 0));
    BOTH_TYPE(UNLOADDLL, "_unloaddll", "_o__unloaddll",
        HMODULE Module = LoadLibraryA("version.dll");
        ok_int(pfn((intptr_t)Module), 0);
        ok_ptr_eq(GetModuleHandleA("version.dll"), NULL);
        ok(pfn(0) != 0, "%s: no error\n", Name));
    BOTH_TYPE(GETPROC, "_getdllprocaddr", "_o__getdllprocaddr",
        HMODULE Module = GetModuleHandleA("kernel32.dll");
        ok_ptr_eq(pfn((intptr_t)Module, "GetTickCount", -1), GetProcAddress(Module, "GetTickCount"));
        ok_ptr_eq(pfn((intptr_t)Module, "NoSuchFunction", -1), NULL));
    /* The structures of vcruntime_exception.h and vcruntime_typeinfo.h */
    BOTH_TYPE(EXCEPTIONCOPY, "__std_exception_copy", "_o___std_exception_copy",
        EXCEPTION_DATA From = { "what", 1 }, To = { NULL, 0 };
        pfn(&From, &To);
        ok_a(To.What, "what");
        ok(To.What != From.What, "%s: no copy\n", Name);
        ok_int(To.DoFree, 1);
        free((void *)To.What);
        From.DoFree = 0;
        To.What = NULL;
        pfn(&From, &To);
        ok_ptr_eq(To.What, From.What);
        ok_int(To.DoFree, 0));
    BOTH_TYPE(EXCEPTIONDESTROY, "__std_exception_destroy", "_o___std_exception_destroy",
        EXCEPTION_DATA Data = { _strdup("what"), 1 };
        pfn(&Data);
        ok_ptr_eq(Data.What, NULL);
        ok_int(Data.DoFree, 0);
        ok_int(_heapchk(), _HEAPOK));
    BOTH_TYPE(TYPENAME, "__std_type_info_name", "_o___std_type_info_name",
        DECLSPEC_ALIGN(16) SLIST_HEADER List;
        TYPE_DATA Data = { NULL, ".H" };
        const char *Text;
        InitializeSListHead(&List);
        Text = pfn(&Data, &List);
        ok_a(Text, "int");
        ok_ptr_eq(pfn(&Data, &List), Text);
        ok_int(QueryDepthSList(&List), 1));
    BOTH_TYPE(TYPELIST, "__std_type_info_destroy_list", "_o___std_type_info_destroy_list",
        DECLSPEC_ALIGN(16) SLIST_HEADER List;
        TYPE_DATA Data = { NULL, ".H" };
        TYPENAME GetName = (TYPENAME)GetCrtExport("__std_type_info_name");
        InitializeSListHead(&List);
        GetName(&Data, &List);
        pfn(&List);
        ok_int(QueryDepthSList(&List), 0);
        ok_int(_heapchk(), _HEAPOK));
}

START_TEST(o_process)
{
    _invalid_parameter_handler Previous;
    char **Arguments;
    int Count = winetest_get_mainargs(&Arguments);

    GetModuleFileNameA(NULL, Program, MAX_PATH);
    GetModuleFileNameW(NULL, WideProgram, MAX_PATH);
    if (Count >= 4)
    {
        const char *EventName = getenv("O_PROCESS_EVENT");

        sprintf(EventVariable, "O_PROCESS_EVENT=%.40s", EventName ? EventName : "");
        swprintf(WideEventVariable, _countof(WideEventVariable), L"%hs", EventVariable);
        RunChild(Arguments[2], Arguments[3]);
    }
    if (Count < 3)
    {
        RunInChild("o_process", 0, 120);
        return;
    }

    sprintf(EventVariable, "O_PROCESS_EVENT=o_process_%lx", GetCurrentProcessId());
    swprintf(WideEventVariable, _countof(WideEventVariable), L"%hs", EventVariable);
    _putenv(EventVariable);
    _putenv("O_PROCESS_PARENT=yes");
    Previous = _set_invalid_parameter_handler(IgnoreInvalidParameter);
    TestStartup();
    TestState();
    TestHandlers();
    TestThreads();
    TestProcesses();
    TestEnd();
    _set_invalid_parameter_handler(Previous);
}
