/*
 * PROJECT:     LiberNT SetupAPI
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Dialogs for failed file operations
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "setupapi_private.h"

static UINT
AskFileError(HWND Parent, PCWSTR Title, UINT DefaultTitle, UINT TextId, PCWSTR Source, PCWSTR Target,
             UINT Error, DWORD Style)
{
    WCHAR DefaultTitleText[RC_STRING_MAX_SIZE], Format[RC_STRING_MAX_SIZE], Unknown[RC_STRING_MAX_SIZE];
    WCHAR Warning[RC_STRING_MAX_SIZE], ErrorText[512];
    DWORD_PTR Arguments[3];
    UINT Flags, Answer;
    PWSTR Text;

    if (GlobalSetupFlags & PSPGF_NONINTERACTIVE)
        return DPROMPT_CANCEL;

    LoadStringW(hInstance, IDS_UNKNOWN, Unknown, ARRAYSIZE(Unknown));
    LoadStringW(hInstance, TextId, Format, ARRAYSIZE(Format));
    if (!Title)
    {
        LoadStringW(hInstance, DefaultTitle, DefaultTitleText, ARRAYSIZE(DefaultTitleText));
        Title = DefaultTitleText;
    }
    ErrorText[0] = UNICODE_NULL;
    if (!(Style & IDF_NODETAILS) &&
        !FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, Error, 0,
                        ErrorText, ARRAYSIZE(ErrorText), NULL))
    {
        swprintf(ErrorText, ARRAYSIZE(ErrorText), L"0x%08x", Error);
    }

    Arguments[0] = (DWORD_PTR)(Source ? Source : Unknown);
    Arguments[1] = (DWORD_PTR)(Target ? Target : Unknown);
    Arguments[2] = (DWORD_PTR)ErrorText;
    if (!FormatMessageW(FORMAT_MESSAGE_FROM_STRING | FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_ARGUMENT_ARRAY,
                        Format, 0, 0, (PWSTR)&Text, 0, (va_list *)Arguments))
    {
        return DPROMPT_OUTOFMEMORY;
    }

    if (!(Style & IDF_NOBEEP))
        MessageBeep(MB_ICONERROR);
    Flags = MB_ICONERROR | (Style & IDF_NOSKIP ? MB_RETRYCANCEL : MB_CANCELTRYCONTINUE);
    if (!(Style & IDF_NOFOREGROUND))
        Flags |= MB_SETFOREGROUND;

    for (;;)
    {
        Answer = MessageBoxW(Parent, Text, Title, Flags);
        if (Answer != IDCONTINUE || !(Style & IDF_WARNIFSKIP))
            break;
        LoadStringW(hInstance, IDS_SKIP_WARNING, Warning, ARRAYSIZE(Warning));
        if (MessageBoxW(Parent, Warning, Title, MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) == IDYES)
            break;
    }
    LocalFree(Text);

    switch (Answer)
    {
        case 0:
            return DPROMPT_OUTOFMEMORY;
        case IDRETRY:
        case IDTRYAGAIN:
            return DPROMPT_SUCCESS;
        case IDCONTINUE:
            return DPROMPT_SKIPFILE;
        default:
            return DPROMPT_CANCEL;
    }
}

UINT WINAPI
SetupDeleteErrorW(HWND Parent, PCWSTR Title, PCWSTR File, UINT Error, DWORD Style)
{
    return AskFileError(Parent, Title, IDS_DELETE_ERROR, IDS_DELETE_ERROR_TEXT, File, NULL, Error,
                        Style & (IDF_NOBEEP | IDF_NOFOREGROUND));
}

UINT WINAPI
SetupRenameErrorW(HWND Parent, PCWSTR Title, PCWSTR Source, PCWSTR Target, UINT Error, DWORD Style)
{
    return AskFileError(Parent, Title, IDS_RENAME_ERROR, IDS_RENAME_ERROR_TEXT, Source, Target, Error,
                        Style & (IDF_NOBEEP | IDF_NOFOREGROUND));
}

UINT WINAPI
SetupBackupErrorW(HWND Parent, PCWSTR Title, PCWSTR Source, PCWSTR Target, UINT Error, DWORD Style)
{
    return AskFileError(Parent, Title, IDS_BACKUP_ERROR, IDS_BACKUP_ERROR_TEXT, Source, Target, Error,
                        Style & (IDF_NOBEEP | IDF_NOFOREGROUND));
}

static BOOL
SourceFileExists(PCWSTR Directory, PCWSTR File, DWORD Style)
{
    WCHAR Path[MAX_PATH];
    SIZE_T Length = wcslen(Directory);
    INT Written;

    Written = _snwprintf(Path, ARRAYSIZE(Path), L"%ls%ls%ls", Directory,
                         Length && Directory[Length - 1] == L'\\' ? L"" : L"\\", File);
    if (Written <= 0 || Written >= ARRAYSIZE(Path))
        return FALSE;
    if (GetFileAttributesW(Path) != INVALID_FILE_ATTRIBUTES)
        return TRUE;
    if (Style & IDF_NOCOMPRESSED)
        return FALSE;
    Path[Written - 1] = L'_';
    return GetFileAttributesW(Path) != INVALID_FILE_ATTRIBUTES;
}

UINT WINAPI
SetupCopyErrorW(HWND Parent, PCWSTR Title, PCWSTR DiskName, PCWSTR SourcePath, PCWSTR SourceFile, PCWSTR Target,
                UINT Error, DWORD Style, PWSTR PathBuffer, DWORD PathBufferSize, PDWORD PathRequiredSize)
{
    WCHAR Source[MAX_PATH], DefaultTitle[RC_STRING_MAX_SIZE];
    DWORD Length;
    INT Written;
    UINT Result;

    if (!SourcePath || !SourceFile)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return DPROMPT_CANCEL;
    }

    Length = wcslen(SourcePath);
    Written = _snwprintf(Source, ARRAYSIZE(Source), L"%ls%ls%ls", SourcePath,
                         Length && SourcePath[Length - 1] == L'\\' ? L"" : L"\\", SourceFile);
    Result = AskFileError(Parent, Title, IDS_COPY_ERROR, IDS_COPY_ERROR_TEXT,
                          Written > 0 && Written < ARRAYSIZE(Source) ? Source : SourceFile, Target, Error, Style);
    if (Result != DPROMPT_SUCCESS)
        return Result;

    if (PathBuffer && !(Style & IDF_NOBROWSE) && !SourceFileExists(SourcePath, SourceFile, Style))
    {
        if (!Title)
        {
            LoadStringW(hInstance, IDS_COPY_ERROR, DefaultTitle, ARRAYSIZE(DefaultTitle));
            Title = DefaultTitle;
        }
        return SetupPromptForDiskW(Parent, Title, DiskName, SourcePath, SourceFile, NULL, Style & ~IDF_WARNIFSKIP,
                                   PathBuffer, PathBufferSize, PathRequiredSize);
    }

    if (PathRequiredSize)
        *PathRequiredSize = Length + 1;
    if (PathBuffer)
    {
        if (PathBufferSize <= Length)
            return DPROMPT_BUFFERTOOSMALL;
        wcscpy(PathBuffer, SourcePath);
    }
    return DPROMPT_SUCCESS;
}

static BOOL
ConvertStrings(const PCSTR *Ansi, PWSTR *Unicode, UINT Count)
{
    BOOL Ret = TRUE;
    UINT i;

    for (i = 0; i < Count; i++)
    {
        Unicode[i] = strdupAtoW(Ansi[i]);
        if (Ansi[i] && !Unicode[i])
            Ret = FALSE;
    }
    return Ret;
}

static VOID
FreeStrings(PWSTR *Unicode, UINT Count)
{
    while (Count--)
        HeapFree(GetProcessHeap(), 0, Unicode[Count]);
}

UINT WINAPI
SetupDeleteErrorA(HWND Parent, PCSTR Title, PCSTR File, UINT Error, DWORD Style)
{
    PCSTR Ansi[] = { Title, File };
    PWSTR Unicode[ARRAYSIZE(Ansi)];
    UINT Result = DPROMPT_OUTOFMEMORY;

    if (ConvertStrings(Ansi, Unicode, ARRAYSIZE(Ansi)))
        Result = SetupDeleteErrorW(Parent, Unicode[0], Unicode[1], Error, Style);
    FreeStrings(Unicode, ARRAYSIZE(Unicode));
    return Result;
}

UINT WINAPI
SetupRenameErrorA(HWND Parent, PCSTR Title, PCSTR Source, PCSTR Target, UINT Error, DWORD Style)
{
    PCSTR Ansi[] = { Title, Source, Target };
    PWSTR Unicode[ARRAYSIZE(Ansi)];
    UINT Result = DPROMPT_OUTOFMEMORY;

    if (ConvertStrings(Ansi, Unicode, ARRAYSIZE(Ansi)))
        Result = SetupRenameErrorW(Parent, Unicode[0], Unicode[1], Unicode[2], Error, Style);
    FreeStrings(Unicode, ARRAYSIZE(Unicode));
    return Result;
}

UINT WINAPI
SetupBackupErrorA(HWND Parent, PCSTR Title, PCSTR Source, PCSTR Target, UINT Error, DWORD Style)
{
    PCSTR Ansi[] = { Title, Source, Target };
    PWSTR Unicode[ARRAYSIZE(Ansi)];
    UINT Result = DPROMPT_OUTOFMEMORY;

    if (ConvertStrings(Ansi, Unicode, ARRAYSIZE(Ansi)))
        Result = SetupBackupErrorW(Parent, Unicode[0], Unicode[1], Unicode[2], Error, Style);
    FreeStrings(Unicode, ARRAYSIZE(Unicode));
    return Result;
}

UINT WINAPI
SetupCopyErrorA(HWND Parent, PCSTR Title, PCSTR DiskName, PCSTR SourcePath, PCSTR SourceFile, PCSTR Target,
                UINT Error, DWORD Style, PSTR PathBuffer, DWORD PathBufferSize, PDWORD PathRequiredSize)
{
    PCSTR Ansi[] = { Title, DiskName, SourcePath, SourceFile, Target };
    PWSTR Unicode[ARRAYSIZE(Ansi)];
    UINT Result = DPROMPT_OUTOFMEMORY;
    WCHAR Path[MAX_PATH];
    DWORD Size;

    if (ConvertStrings(Ansi, Unicode, ARRAYSIZE(Ansi)))
    {
        Result = SetupCopyErrorW(Parent, Unicode[0], Unicode[1], Unicode[2], Unicode[3], Unicode[4], Error, Style,
                                 PathBuffer ? Path : NULL, ARRAYSIZE(Path), PathRequiredSize);
        if (Result == DPROMPT_SUCCESS && PathBuffer)
        {
            Size = WideCharToMultiByte(CP_ACP, 0, Path, -1, NULL, 0, NULL, NULL);
            if (PathRequiredSize)
                *PathRequiredSize = Size;
            if (Size > PathBufferSize)
                Result = DPROMPT_BUFFERTOOSMALL;
            else
                WideCharToMultiByte(CP_ACP, 0, Path, -1, PathBuffer, PathBufferSize, NULL, NULL);
        }
    }
    FreeStrings(Unicode, ARRAYSIZE(Unicode));
    return Result;
}
