/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     A process that ends without closing its sockets ends without an exception
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "ws2_32.h"

#define EXIT_CLEAN 0x5a
#define EXIT_EXCEPTION 0xbad

static LONG WINAPI
ExceptionDuringExit(PEXCEPTION_POINTERS Pointers)
{
    if (Pointers->ExceptionRecord->ExceptionCode == STATUS_ACCESS_VIOLATION)
        TerminateProcess(GetCurrentProcess(), EXIT_EXCEPTION);
    return EXCEPTION_CONTINUE_SEARCH;
}

static DWORD WINAPI
ReceiveForever(LPVOID Context)
{
    char Byte;

    recv((SOCKET)Context, &Byte, 1, 0);
    return 0;
}

static VOID
RunChild(const char *Mode)
{
    struct sockaddr_in Address = { AF_INET };
    WSADATA Data;
    SOCKET Socket;

    AddVectoredExceptionHandler(TRUE, ExceptionDuringExit);
    if (!strcmp(Mode, "loaded"))
        ExitProcess(EXIT_CLEAN);
    if (WSAStartup(MAKEWORD(2, 2), &Data) != 0)
        ExitProcess(1);
    if (!strcmp(Mode, "started"))
        ExitProcess(EXIT_CLEAN);
    Socket = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    Address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (Socket == INVALID_SOCKET || bind(Socket, (struct sockaddr *)&Address, sizeof(Address)) != 0)
        ExitProcess(2);
    if (!strcmp(Mode, "socket"))
        ExitProcess(EXIT_CLEAN);
    if (!CreateThread(NULL, 0, ReceiveForever, (LPVOID)Socket, 0, NULL))
        ExitProcess(3);
    Sleep(200);
    ExitProcess(EXIT_CLEAN);
}

START_TEST(ProcessExit)
{
    static const char *const Modes[] = { "loaded", "started", "socket", "receiving" };
    char **Arguments, Command[MAX_PATH + 40];
    PROCESS_INFORMATION Process;
    STARTUPINFOA Startup;
    DWORD Code, Wait;
    UINT Index;

    if (winetest_get_mainargs(&Arguments) > 2)
    {
        RunChild(Arguments[2]);
        return;
    }

    for (Index = 0; Index < _countof(Modes); ++Index)
    {
        ZeroMemory(&Startup, sizeof(Startup));
        Startup.cb = sizeof(Startup);
        _snprintf(Command, _countof(Command), "\"%s\" ProcessExit %s", Arguments[0], Modes[Index]);
        Command[_countof(Command) - 1] = ANSI_NULL;
        if (!CreateProcessA(NULL, Command, NULL, NULL, FALSE, 0, NULL, NULL, &Startup, &Process))
        {
            ok(0, "%s: the child was not started: %lu\n", Modes[Index], GetLastError());
            continue;
        }
        Wait = WaitForSingleObject(Process.hProcess, 30000);
        ok(Wait == WAIT_OBJECT_0, "%s: the child did not end: %lu\n", Modes[Index], Wait);
        if (Wait != WAIT_OBJECT_0)
            TerminateProcess(Process.hProcess, 4);
        Code = 0;
        ok(GetExitCodeProcess(Process.hProcess, &Code) && Code == EXIT_CLEAN, "%s: the child ended with 0x%lx\n",
           Modes[Index], Code);
        CloseHandle(Process.hThread);
        CloseHandle(Process.hProcess);
    }
}
