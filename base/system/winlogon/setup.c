/*
 * COPYRIGHT:       See COPYING in the top level directory
 * PROJECT:         ReactOS Winlogon
 * FILE:            base/system/winlogon/setup.c
 * PURPOSE:         Setup support functions
 * PROGRAMMERS:     Eric Kohl
 */

/* INCLUDES *****************************************************************/

#include "winlogon.h"

#define SETUP_TRIES 5
#define SETUP_RETRY_DELAY 1000

static LONG SetupWaits;

/* FUNCTIONS ****************************************************************/

DWORD
GetSetupType(VOID)
{
    DWORD dwError;
    HKEY hKey;
    DWORD dwType;
    DWORD dwSize;
    DWORD dwSetupType;

    TRACE("GetSetupType()\n");

    /* Open key */
    dwError = RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                            L"SYSTEM\\Setup",
                            0,
                            KEY_QUERY_VALUE,
                            &hKey);
    if (dwError != ERROR_SUCCESS)
        return 0;

    /* Read key */
    dwSize = sizeof(DWORD);
    dwError = RegQueryValueExW(hKey,
                               L"SetupType",
                               NULL,
                               &dwType,
                               (LPBYTE)&dwSetupType,
                               &dwSize);

    /* Close key, and check if returned values are correct */
    RegCloseKey(hKey);
    if (dwError != ERROR_SUCCESS || dwType != REG_DWORD || dwSize != sizeof(DWORD))
        return 0;

    TRACE("GetSetupType() returns %lu\n", dwSetupType);
    return dwSetupType;
}


BOOL
IsLiveSystem(VOID)
{
    PWSTR Options = NULL, Option, Next;
    DWORD Type, Size = 0;
    BOOL Live = FALSE;
    HKEY hKey;

    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control", 0, KEY_QUERY_VALUE, &hKey) != ERROR_SUCCESS)
        return FALSE;

    if (RegQueryValueExW(hKey, L"SystemStartOptions", NULL, &Type, NULL, &Size) == ERROR_SUCCESS && Type == REG_SZ)
        Options = HeapAlloc(GetProcessHeap(), 0, Size + sizeof(WCHAR));
    if (Options && RegQueryValueExW(hKey, L"SystemStartOptions", NULL, &Type, (LPBYTE)Options, &Size) == ERROR_SUCCESS &&
        Type == REG_SZ)
    {
        Options[Size / sizeof(WCHAR)] = UNICODE_NULL;
        for (Option = Options; Option && !Live; Option = Next)
        {
            Next = wcschr(Option, L' ');
            if (Next)
                *Next++ = UNICODE_NULL;
            Live = (_wcsicmp(Option, L"MININT") == 0);
        }
    }
    RegCloseKey(hKey);

    if (Options)
        HeapFree(GetProcessHeap(), 0, Options);
    TRACE("IsLiveSystem() returns %d\n", Live);
    return Live;
}


/* FALSE once the PC restarts. Without an answer, setup tries again */
static
BOOL
AskSetupRetry(VOID)
{
    WCHAR Text[256], Caption[64];
    INT Answer = 0;

    if (SetThreadDesktop(WLSession->WinlogonDesktop) &&
        LoadStringW(hAppInstance, IDS_SETUP_NOT_SHOWN, Text, ARRAYSIZE(Text)) &&
        LoadStringW(hAppInstance, IDS_SETUP_NOT_SHOWN_TITLE, Caption, ARRAYSIZE(Caption)))
    {
        Answer = MessageBoxW(NULL, Text, Caption, MB_RETRYCANCEL | MB_ICONERROR | MB_SETFOREGROUND | MB_TOPMOST);
    }
    if (!Answer)
        ERR("WL: Cannot ask what to do about setup (error %lu)\n", GetLastError());
    if (Answer != IDCANCEL)
        return TRUE;

    /* Comes back only when the restart failed */
    SendMessageW(WLSession->SASWindow, WM_LOGONNOTIFY, LN_LOGOFF, EWX_SHUTDOWN | EWX_REBOOT);
    return WLSession->LogonState == STATE_INIT;
}

/* The thread of the SAS window moves the input, so that its own tries to show the Winlogon desktop cannot interfere */
static
BOOL
ShowSetupDesktop(VOID)
{
    UINT Try;

    for (Try = 1; !SendMessageW(WLSession->SASWindow, WL_WM_SETUP_DESKTOP, TRUE, 0); Try++)
    {
        if (WLSession->LogonState != STATE_INIT)
            return FALSE;
        if (Try % SETUP_TRIES == 0)
        {
            RemoveStatusMessage(WLSession);
            if (!AskSetupRetry())
                return FALSE;
        }
        Sleep(SETUP_RETRY_DELAY);
    }
    return TRUE;
}

static
DWORD
WINAPI
ReturnToSetupThreadProc(
    IN LPVOID lpParameter)
{
    ShowSetupDesktop();
    InterlockedExchange(&SetupWaits, FALSE);
    return 0;
}

/* The screen of Ctrl+Alt+Del is the way out of the live system: Cancel tries again, and it can restart the PC */
VOID
ReturnToSetup(
    _Inout_ PWLSESSION Session)
{
    HANDLE hThread;

    if (ShowUserDesktop(Session))
        return;
    if (Session->LiveSystem)
    {
        PostMessageW(Session->SASWindow, WLX_WM_SAS, WLX_SAS_TYPE_CTRL_ALT_DEL, 0);
        return;
    }
    if (InterlockedExchange(&SetupWaits, TRUE))
        return;
    hThread = CreateThread(NULL, 0, ReturnToSetupThreadProc, NULL, 0, NULL);
    if (hThread)
    {
        CloseHandle(hThread);
        return;
    }
    ERR("WL: Cannot wait for the desktop of setup (error %lu)\n", GetLastError());
    InterlockedExchange(&SetupWaits, FALSE);
}

static
BOOL
StartSetup(
    _Inout_ PWSTR CommandLine,
    _In_ LPSTARTUPINFOW StartupInfo,
    _Out_ LPPROCESS_INFORMATION Information)
{
    do
    {
        if (!ShowSetupDesktop())
            return FALSE;
        RemoveStatusMessage(WLSession);
        if (CreateProcessW(NULL, CommandLine, NULL, NULL, FALSE, DETACHED_PROCESS, NULL, NULL, StartupInfo,
                           Information))
        {
            return TRUE;
        }
        ERR("WL: Failed to run the setup process (error %lu)\n", GetLastError());
        SendMessageW(WLSession->SASWindow, WL_WM_SETUP_DESKTOP, FALSE, 0);
    } while (AskSetupRetry());
    return FALSE;
}

static
DWORD
WINAPI
RunSetupThreadProc(
    IN LPVOID lpParameter)
{
    PROCESS_INFORMATION ProcessInformation;
    STARTUPINFOW StartupInfo;
    WCHAR Shell[MAX_PATH];
    WCHAR CommandLine[MAX_PATH];
    BOOL Result;
    DWORD dwError;
    HKEY hKey;
    DWORD dwType;
    DWORD dwSize;
    DWORD dwExitCode;

    TRACE("RunSetup() called\n");

    /* Open key */
    dwError = RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                            L"SYSTEM\\Setup",
                            0,
                            KEY_QUERY_VALUE,
                            &hKey);
    if (dwError != ERROR_SUCCESS)
        return FALSE;

    /* Read key */
    dwSize = sizeof(Shell);
    dwError = RegQueryValueExW(hKey,
                               L"CmdLine",
                               NULL,
                               &dwType,
                               (LPBYTE)Shell,
                               &dwSize);
    RegCloseKey(hKey);
    if (dwError != ERROR_SUCCESS)
        return FALSE;

    /* Finish string */
    Shell[dwSize / sizeof(WCHAR)] = UNICODE_NULL;

    /* Expand string (if applicable) */
    if (dwType == REG_EXPAND_SZ)
        ExpandEnvironmentStringsW(Shell, CommandLine, ARRAYSIZE(CommandLine));
    else if (dwType == REG_SZ)
        wcscpy(CommandLine, Shell);
    else
        return FALSE;

    TRACE("Should run '%s' now\n", debugstr_w(CommandLine));

    /* Start process */
    StartupInfo.cb = sizeof(StartupInfo);
    StartupInfo.lpReserved = NULL;
    StartupInfo.lpDesktop = L"WinSta0\\Default";
    StartupInfo.lpTitle = NULL;
    StartupInfo.dwFlags = 0;
    StartupInfo.cbReserved2 = 0;
    StartupInfo.lpReserved2 = 0;

    InterlockedExchange(&SetupWaits, TRUE);
    Result = StartSetup(CommandLine, &StartupInfo, &ProcessInformation);
    InterlockedExchange(&SetupWaits, FALSE);
    if (!Result)
        return FALSE;

    /* Wait for process termination */
    WaitForSingleObject(ProcessInformation.hProcess, INFINITE);

    Result = GetExitCodeProcess(ProcessInformation.hProcess, &dwExitCode);

    /* Close handles */
    CloseHandle(ProcessInformation.hThread);
    CloseHandle(ProcessInformation.hProcess);

    /* The live system has no logon: its setup exits once it has started the shell */
    if (WLSession->LiveSystem && Result && dwExitCode == ERROR_SUCCESS)
        ReportBootOk();

    // SwitchDesktop(WLSession->WinlogonDesktop);

    if (GetSetupType() == 0)
        PostMessageW(WLSession->SASWindow, WL_WM_SETUP_DONE, 0, 0);

    TRACE ("RunSetup() done\n");

    return TRUE;
}


BOOL
RunSetup(VOID)
{
    HANDLE hThread;

    hThread = CreateThread(NULL,
                           0,
                           RunSetupThreadProc,
                           NULL,
                           0,
                           NULL);
    if (hThread != NULL)
        CloseHandle(hThread);

    return hThread != NULL;
}

/* EOF */
