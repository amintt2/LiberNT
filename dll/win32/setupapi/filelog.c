/*
 * PROJECT:     LiberNT SetupAPI
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Entries of setup file logs
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "setupapi_private.h"

#define SYSTEM_LOG_SECTION L"Files.WinNt"

static struct FileLog *
GetFileLog(HSPFILELOG Handle, BOOL Write, PCWSTR *Section)
{
    struct FileLog *Log = Handle;

    if (!Log || Handle == INVALID_HANDLE_VALUE)
    {
        SetLastError(ERROR_INVALID_HANDLE);
        return NULL;
    }
    if (Write && Log->ReadOnly)
    {
        SetLastError(ERROR_ACCESS_DENIED);
        return NULL;
    }
    if (!*Section)
    {
        if (!Log->SystemLog)
        {
            SetLastError(ERROR_INVALID_PARAMETER);
            return NULL;
        }
        *Section = SYSTEM_LOG_SECTION;
    }
    return Log;
}

static PWSTR
AppendField(PWSTR Out, PCWSTR Text)
{
    *Out++ = L'"';
    for (; Text && *Text; Text++)
    {
        if (*Text == L'"')
            *Out++ = L'"';
        *Out++ = *Text;
    }
    *Out++ = L'"';
    return Out;
}

/* The profile functions strip the first and the last quote of a line, so parsing starts inside the first field. */
static VOID
ExtractField(PWSTR Line, UINT Index)
{
    PWSTR In = Line, Out = Line;

    for (;;)
    {
        if (!*In)
        {
            if (Index)
                Out = Line;
            break;
        }
        if (In[0] == L'"' && In[1] == L'"')
        {
            *Out++ = L'"';
            In += 2;
        }
        else if (In[0] == L'"')
        {
            if (!Index--)
                break;
            Out = Line;
            In++;
            while (*In == L',' || *In == L' ')
                In++;
            if (*In == L'"')
                In++;
        }
        else
        {
            *Out++ = *In++;
        }
    }
    *Out = UNICODE_NULL;
}

static PWSTR
ReadEntry(const struct FileLog *Log, PCWSTR Section, PCWSTR Target)
{
    static const WCHAR Missing[] = L"\x01";
    DWORD Size = 512, Length;
    PWSTR Line;

    for (;;)
    {
        Line = HeapAlloc(GetProcessHeap(), 0, Size * sizeof(WCHAR));
        if (!Line)
        {
            SetLastError(ERROR_NOT_ENOUGH_MEMORY);
            return NULL;
        }
        Length = GetPrivateProfileStringW(Section, Target, Missing, Line, Size, Log->LogName);
        if (Length < Size - 1)
            break;
        HeapFree(GetProcessHeap(), 0, Line);
        Size *= 2;
    }
    if (!wcscmp(Line, Missing))
    {
        HeapFree(GetProcessHeap(), 0, Line);
        SetLastError(ERROR_FILE_NOT_FOUND);
        return NULL;
    }
    return Line;
}

BOOL WINAPI
SetupLogFileW(HSPFILELOG Handle, PCWSTR Section, PCWSTR Source, PCWSTR Target, DWORD Checksum, PCWSTR DiskTagfile,
              PCWSTR DiskDescription, PCWSTR OtherInfo, DWORD Flags)
{
    struct FileLog *Log = GetFileLog(Handle, TRUE, &Section);
    PCWSTR Fields[5];
    WCHAR ChecksumText[16];
    SIZE_T Size = 1;
    PWSTR Line, Out;
    UINT i;
    BOOL Ret;

    if (!Log)
        return FALSE;
    if (!Source || !Target || !*Target || (Flags & ~SPFILELOG_OEMFILE) ||
        (Log->SystemLog && (Flags & SPFILELOG_OEMFILE) && (!DiskTagfile || !DiskDescription)))
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (Log->SystemLog && !(Flags & SPFILELOG_OEMFILE))
        DiskTagfile = DiskDescription = NULL;

    swprintf(ChecksumText, ARRAYSIZE(ChecksumText), L"%lx", Checksum);
    Fields[0] = Source;
    Fields[1] = ChecksumText;
    Fields[2] = DiskTagfile;
    Fields[3] = DiskDescription;
    Fields[4] = OtherInfo;
    for (i = 0; i < ARRAYSIZE(Fields); i++)
        Size += 3 + (Fields[i] ? 2 * wcslen(Fields[i]) : 0);

    Line = HeapAlloc(GetProcessHeap(), 0, Size * sizeof(WCHAR));
    if (!Line)
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    for (i = 0, Out = Line; i < ARRAYSIZE(Fields); i++)
    {
        if (i)
            *Out++ = L',';
        Out = AppendField(Out, Fields[i]);
    }
    *Out = UNICODE_NULL;

    Ret = WritePrivateProfileStringW(Section, Target, Line, Log->LogName);
    HeapFree(GetProcessHeap(), 0, Line);
    return Ret;
}

BOOL WINAPI
SetupLogFileA(HSPFILELOG Handle, PCSTR Section, PCSTR Source, PCSTR Target, DWORD Checksum, PCSTR DiskTagfile,
              PCSTR DiskDescription, PCSTR OtherInfo, DWORD Flags)
{
    PCSTR Ansi[] = { Section, Source, Target, DiskTagfile, DiskDescription, OtherInfo };
    PWSTR Unicode[ARRAYSIZE(Ansi)];
    BOOL Ret = TRUE;
    UINT i;

    for (i = 0; i < ARRAYSIZE(Ansi); i++)
    {
        Unicode[i] = strdupAtoW(Ansi[i]);
        if (Ansi[i] && !Unicode[i])
            Ret = FALSE;
    }
    if (Ret)
        Ret = SetupLogFileW(Handle, Unicode[0], Unicode[1], Unicode[2], Checksum, Unicode[3], Unicode[4], Unicode[5], Flags);
    else
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    for (i = 0; i < ARRAYSIZE(Ansi); i++)
        HeapFree(GetProcessHeap(), 0, Unicode[i]);
    return Ret;
}

BOOL WINAPI
SetupQueryFileLogW(HSPFILELOG Handle, PCWSTR Section, PCWSTR Target, SetupFileLogInfo DesiredInfo, PWSTR DataOut,
                   DWORD ReturnBufferSize, PDWORD RequiredSize)
{
    struct FileLog *Log = GetFileLog(Handle, FALSE, &Section);
    DWORD Length;
    PWSTR Line;

    if (!Log)
        return FALSE;
    if (!Target || (UINT)DesiredInfo > SetupFileLogOtherInfo)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    Line = ReadEntry(Log, Section, Target);
    if (!Line)
        return FALSE;
    ExtractField(Line, DesiredInfo);
    Length = wcslen(Line) + 1;
    if (RequiredSize)
        *RequiredSize = Length;
    if (DataOut && ReturnBufferSize < Length)
    {
        HeapFree(GetProcessHeap(), 0, Line);
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return FALSE;
    }
    if (DataOut)
        wcscpy(DataOut, Line);
    HeapFree(GetProcessHeap(), 0, Line);
    return TRUE;
}

BOOL WINAPI
SetupQueryFileLogA(HSPFILELOG Handle, PCSTR Section, PCSTR Target, SetupFileLogInfo DesiredInfo, PSTR DataOut,
                   DWORD ReturnBufferSize, PDWORD RequiredSize)
{
    PWSTR SectionW = strdupAtoW(Section), TargetW = strdupAtoW(Target), Data = NULL;
    DWORD Size;
    BOOL Ret = FALSE;

    if ((Section && !SectionW) || (Target && !TargetW))
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        goto Exit;
    }
    if (!SetupQueryFileLogW(Handle, SectionW, TargetW, DesiredInfo, NULL, 0, &Size))
        goto Exit;
    Data = HeapAlloc(GetProcessHeap(), 0, Size * sizeof(WCHAR));
    if (!Data)
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        goto Exit;
    }
    if (!SetupQueryFileLogW(Handle, SectionW, TargetW, DesiredInfo, Data, Size, NULL))
        goto Exit;

    Size = WideCharToMultiByte(CP_ACP, 0, Data, -1, NULL, 0, NULL, NULL);
    if (RequiredSize)
        *RequiredSize = Size;
    if (DataOut && ReturnBufferSize < Size)
    {
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        goto Exit;
    }
    if (DataOut)
        WideCharToMultiByte(CP_ACP, 0, Data, -1, DataOut, ReturnBufferSize, NULL, NULL);
    Ret = TRUE;

Exit:
    HeapFree(GetProcessHeap(), 0, Data);
    HeapFree(GetProcessHeap(), 0, TargetW);
    HeapFree(GetProcessHeap(), 0, SectionW);
    return Ret;
}

BOOL WINAPI
SetupRemoveFileLogEntryW(HSPFILELOG Handle, PCWSTR Section, PCWSTR Target)
{
    struct FileLog *Log = GetFileLog(Handle, TRUE, &Section);
    PWSTR Line;

    if (!Log)
        return FALSE;
    if (!Target)
    {
        if (Log->SystemLog && !_wcsicmp(Section, SYSTEM_LOG_SECTION))
        {
            SetLastError(ERROR_INVALID_PARAMETER);
            return FALSE;
        }
    }
    else
    {
        Line = ReadEntry(Log, Section, Target);
        if (!Line)
            return FALSE;
        HeapFree(GetProcessHeap(), 0, Line);
    }
    return WritePrivateProfileStringW(Section, Target, NULL, Log->LogName);
}

BOOL WINAPI
SetupRemoveFileLogEntryA(HSPFILELOG Handle, PCSTR Section, PCSTR Target)
{
    PWSTR SectionW = strdupAtoW(Section), TargetW = strdupAtoW(Target);
    BOOL Ret = FALSE;

    if ((Section && !SectionW) || (Target && !TargetW))
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    else
        Ret = SetupRemoveFileLogEntryW(Handle, SectionW, TargetW);
    HeapFree(GetProcessHeap(), 0, TargetW);
    HeapFree(GetProcessHeap(), 0, SectionW);
    return Ret;
}
