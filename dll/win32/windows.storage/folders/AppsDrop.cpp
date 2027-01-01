/*
 * PROJECT:     LiberNT Windows Storage
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Programs dropped on the Applications folder
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <precomp.h>
#include "AppsDrop.h"
#include "InstalledApps.h"
#include "../resource.h"
#include "../../../../base/applications/cmdutils/lntget/addcodes.h"

#define ADD_OUTPUT_MAX (256 * 1024)
#define ADD_PROGRESS_DELAY_MS 1000

struct CHOICE
{
    CStringW File;
    CStringW Program;
    CSimpleArray<CStringW> Programs;
};

/* Signs that turn the reading direction could make "exe.txt" of another name */
static CStringW
ReadablePath(PCWSTR Path)
{
    CStringW Name;

    for (; *Path; Path++)
    {
        WCHAR Sign = *Path;

        if (Sign < 0x20 || Sign == 0x61C || Sign == 0x200E || Sign == 0x200F || (Sign >= 0x202A && Sign <= 0x202E) ||
            (Sign >= 0x2066 && Sign <= 0x2069))
            Sign = L'_';
        Name += Sign;
    }
    return Name;
}

static CStringW
ReadableName(PCWSTR Path)
{
    return ReadablePath(PathFindFileNameW(Path));
}

static BOOL
IsAddable(PCWSTR Path)
{
    PCWSTR Extension = PathFindExtensionW(Path);

    return !PathIsDirectoryW(Path) &&
           (!lstrcmpiW(Extension, L".exe") || !lstrcmpiW(Extension, L".zip") || !lstrcmpiW(Extension, L".msi"));
}

/* The data comes from another program: the list must end inside it */
static BOOL
IsWholeList(const BYTE *List, SIZE_T Size)
{
    while (Size >= sizeof(USHORT))
    {
        USHORT Item = *(const UNALIGNED USHORT *)List;

        if (!Item)
            return TRUE;
        if (Item < sizeof(USHORT) || Item > Size)
            return FALSE;
        List += Item;
        Size -= Item;
    }
    return FALSE;
}

/* A program that is dragged out of Applications is already there */
static BOOL
ComesFrom(IDataObject *Data, PCIDLIST_ABSOLUTE Folder)
{
    FORMATETC Format = { (CLIPFORMAT)RegisterClipboardFormatW(CFSTR_SHELLIDLISTW), NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    STGMEDIUM Medium;
    const CIDA *Items;
    BOOL Same = FALSE;
    SIZE_T Size;

    if (FAILED(Data->GetData(&Format, &Medium)))
        return FALSE;
    Size = GlobalSize(Medium.hGlobal);
    Items = (const CIDA *)GlobalLock(Medium.hGlobal);
    if (Items)
    {
        if (Size >= sizeof(*Items) && Items->aoffset[0] < Size)
        {
            const BYTE *Source = (const BYTE *)Items + Items->aoffset[0];

            Same = IsWholeList(Source, Size - Items->aoffset[0]) && ILIsEqual((PCIDLIST_ABSOLUTE)Source, Folder);
        }
        GlobalUnlock(Medium.hGlobal);
    }
    ReleaseStgMedium(&Medium);
    return Same;
}

static BOOL
ReadFiles(IDataObject *Data, PCIDLIST_ABSOLUTE Folder, CSimpleArray<CStringW> &Files)
{
    FORMATETC Format = { CF_HDROP, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    STGMEDIUM Medium;
    UINT Count;
    BOOL Good;

    if (!Data || ComesFrom(Data, Folder) || FAILED(Data->GetData(&Format, &Medium)))
        return FALSE;
    Count = DragQueryFileW((HDROP)Medium.hGlobal, 0xFFFFFFFF, NULL, 0);
    Good = Count != 0;
    for (UINT i = 0; i < Count && Good; i++)
    {
        WCHAR Path[MAX_PATH];

        Good = DragQueryFileW((HDROP)Medium.hGlobal, i, NULL, 0) < _countof(Path) &&
               DragQueryFileW((HDROP)Medium.hGlobal, i, Path, _countof(Path)) && IsAddable(Path) && Files.Add(CStringW(Path));
    }
    ReleaseStgMedium(&Medium);
    return Good;
}

static void
ReadPrograms(HANDLE Output, CSimpleArray<CStringW> &Programs)
{
    CHeapPtr<char> Text;
    DWORD Read = 0;
    PSTR Line, Next;

    if (!Text.Allocate(ADD_OUTPUT_MAX + 1) || SetFilePointer(Output, 0, NULL, FILE_BEGIN) == INVALID_SET_FILE_POINTER ||
        !ReadFile(Output, Text.m_pData, ADD_OUTPUT_MAX, &Read, NULL))
        return;
    Text[Read] = ANSI_NULL;
    for (Line = Text.m_pData; (Next = StrChrA(Line, '\n')) != NULL; Line = Next + 1)
    {
        WCHAR Program[MAX_PATH];

        *Next = ANSI_NULL;
        if (Next > Line && Next[-1] == '\r')
            Next[-1] = ANSI_NULL;
        if (!StrCmpNA(Line, LNTGET_ADD_PROGRAM_LINE, sizeof(LNTGET_ADD_PROGRAM_LINE) - 1) &&
            MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, Line + sizeof(LNTGET_ADD_PROGRAM_LINE) - 1, -1, Program,
                                _countof(Program)))
            Programs.Add(CStringW(Program));
    }
}

static void
WaitWithProgress(HANDLE Process, PCWSTR Name)
{
    CComPtr<IProgressDialog> Progress;

    if (WaitForSingleObject(Process, ADD_PROGRESS_DELAY_MS) == WAIT_OBJECT_0)
        return;
    if (SUCCEEDED(CoCreateInstance(CLSID_ProgressDialog, NULL, CLSCTX_INPROC_SERVER, IID_PPV_ARG(IProgressDialog, &Progress))))
    {
        Progress->SetTitle(Name);
        Progress->SetLine(1, Name, FALSE, NULL);
        Progress->StartProgressDialog(NULL, NULL, PROGDLG_NOCANCEL | PROGDLG_NOTIME | PROGDLG_MARQUEEPROGRESS, NULL);
    }
    WaitForSingleObject(Process, INFINITE);
    if (Progress)
        Progress->StopProgressDialog();
}

static DWORD
RunAdd(CHOICE &Choice)
{
    SECURITY_ATTRIBUTES Inherit = { sizeof(Inherit), NULL, TRUE };
    STARTUPINFOW Startup = { sizeof(Startup) };
    PROCESS_INFORMATION Process;
    WCHAR System[MAX_PATH], Program[MAX_PATH], Folder[MAX_PATH], Output[MAX_PATH];
    CStringW Line;
    DWORD Error = ERROR_SUCCESS;

    if (!GetSystemDirectoryW(System, _countof(System)) || !PathCombineW(Program, System, L"lntget.exe") ||
        !GetTempPathW(_countof(Folder), Folder) || !GetTempFileNameW(Folder, L"add", 0, Output))
        return ERROR_PATH_NOT_FOUND;
    Startup.dwFlags = STARTF_USESTDHANDLES;
    Startup.hStdOutput = CreateFileW(Output, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &Inherit,
                                     CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, NULL);
    if (Startup.hStdOutput == INVALID_HANDLE_VALUE)
        return GetLastError();
    Line.Format(L"\"%s\" add \"%s\"", Program, (PCWSTR)Choice.File);
    if (!Choice.Program.IsEmpty())
        Line += L" --program \"" + Choice.Program + L"\"";
    if (CreateProcessW(Program, Line.GetBuffer(), NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, System, &Startup, &Process))
    {
        CloseHandle(Process.hThread);
        WaitWithProgress(Process.hProcess, ReadableName(Choice.File));
        if (!GetExitCodeProcess(Process.hProcess, &Error))
            Error = GetLastError();
        CloseHandle(Process.hProcess);
        if (Error == LNTGET_ADD_CHOOSE)
            ReadPrograms(Startup.hStdOutput, Choice.Programs);
    }
    else
        Error = GetLastError();
    CloseHandle(Startup.hStdOutput);
    return Error;
}

static INT_PTR CALLBACK
ChooseDialogProc(HWND Dialog, UINT Message, WPARAM wParam, LPARAM lParam)
{
    CHOICE *Choice = (CHOICE *)GetWindowLongPtrW(Dialog, DWLP_USER);

    switch (Message)
    {
        case WM_INITDIALOG:
            Choice = (CHOICE *)lParam;
            SetWindowLongPtrW(Dialog, DWLP_USER, lParam);
            SetWindowTextW(Dialog, ReadableName(Choice->File));
            SetDlgItemTextW(Dialog, IDC_APPS_TEXT, AppsText(IDS_APPS_CHOOSE, ReadableName(Choice->File)));
            SetDlgItemTextW(Dialog, IDOK, CStringW(MAKEINTRESOURCEW(IDS_APPS_ADD)));
            SetDlgItemTextW(Dialog, IDCANCEL, CStringW(MAKEINTRESOURCEW(IDS_APPS_CANCEL)));
            for (int i = 0; i < Choice->Programs.GetSize(); i++)
                SendDlgItemMessageW(Dialog, IDC_APPS_PROGRAMS, LB_ADDSTRING, 0, (LPARAM)(PCWSTR)ReadablePath(Choice->Programs[i]));
            SendDlgItemMessageW(Dialog, IDC_APPS_PROGRAMS, LB_SETCURSEL, 0, 0);
            return TRUE;
        case WM_COMMAND:
            if (LOWORD(wParam) == IDOK || (LOWORD(wParam) == IDC_APPS_PROGRAMS && HIWORD(wParam) == LBN_DBLCLK))
            {
                LRESULT Index = SendDlgItemMessageW(Dialog, IDC_APPS_PROGRAMS, LB_GETCURSEL, 0, 0);

                if (Index < 0 || Index >= Choice->Programs.GetSize())
                    return TRUE;
                Choice->Program = Choice->Programs[(int)Index];
                EndDialog(Dialog, IDOK);
            }
            else if (LOWORD(wParam) == IDCANCEL)
                EndDialog(Dialog, IDCANCEL);
            return TRUE;
    }
    return FALSE;
}

static void
ShowFailure(PCWSTR Name, DWORD Error)
{
    CStringW Text = AppsText(IDS_APPS_ADDFAILED, Name);
    WCHAR Reason[512];

    if (FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, Error, 0, Reason, _countof(Reason), NULL))
    {
        Text += L"\n\n";
        Text += Reason;
        Text.Replace(L"%1", Name);
    }
    MessageBoxW(NULL, Text, Name, MB_OK | MB_ICONERROR | MB_SETFOREGROUND);
}

/* An installer goes where it wants, so it only starts after a yes */
static void
OfferInstaller(PCWSTR File)
{
    CStringW Name = ReadableName(File);
    SHELLEXECUTEINFOW Execute = { sizeof(Execute), SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI };

    if (!lstrcmpiW(PathFindExtensionW(File), L".zip"))
    {
        MessageBoxW(NULL, AppsText(IDS_APPS_EXTRACT, Name), Name, MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND);
        return;
    }
    if (MessageBoxW(NULL, AppsText(IDS_APPS_INSTALLER, Name), Name,
                    MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2 | MB_SETFOREGROUND) != IDYES)
        return;
    Execute.lpFile = File;
    Execute.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&Execute) && GetLastError() != ERROR_CANCELLED)
        ShowFailure(Name, GetLastError());
}

static void
AddDropped(PCWSTR File)
{
    CStringW Name = ReadableName(File);
    CHOICE Choice;
    DWORD Error;

    Choice.File = File;
    Error = RunAdd(Choice);
    if (Error == LNTGET_ADD_CHOOSE && Choice.Programs.GetSize())
    {
        if (DialogBoxParamW(shell32_hInstance, MAKEINTRESOURCEW(IDD_APPS_CHOOSE), NULL, ChooseDialogProc, (LPARAM)&Choice) != IDOK)
            return;
        Error = RunAdd(Choice);
    }
    if (Error == ERROR_SUCCESS)
        AppsFolderNotify();
    else if (Error == LNTGET_ADD_INSTALLER)
        OfferInstaller(File);
    else if (Error == LNTGET_ADD_PRESENT)
        MessageBoxW(NULL, AppsText(IDS_APPS_PRESENT, Name), Name, MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND);
    else
        ShowFailure(Name, Error);
}

static DWORD WINAPI
AddThread(PVOID Parameter)
{
    CSimpleArray<CStringW> *Files = (CSimpleArray<CStringW> *)Parameter;

    for (int i = 0; i < Files->GetSize(); i++)
        AddDropped((*Files)[i]);
    delete Files;
    return 0;
}

class CAppsDrop :
    public CComObjectRootEx<CComMultiThreadModelNoCS>,
    public IDropTarget
{
private:
    CComHeapPtr<ITEMIDLIST> m_Folder;
    BOOL m_Accepts = FALSE;

    DWORD Effect(DWORD Allowed) const
    {
        return m_Accepts ? Allowed & DROPEFFECT_COPY : DROPEFFECT_NONE;
    }

public:
    HRESULT WINAPI Initialize(PCIDLIST_ABSOLUTE Folder)
    {
        m_Folder.Attach(ILClone(Folder));
        return m_Folder ? S_OK : E_OUTOFMEMORY;
    }

    STDMETHOD(DragEnter)(IDataObject *pDataObject, DWORD dwKeyState, POINTL pt, DWORD *pdwEffect) override
    {
        CSimpleArray<CStringW> Files;

        m_Accepts = ReadFiles(pDataObject, m_Folder, Files);
        *pdwEffect = Effect(*pdwEffect);
        return S_OK;
    }

    STDMETHOD(DragOver)(DWORD dwKeyState, POINTL pt, DWORD *pdwEffect) override
    {
        *pdwEffect = Effect(*pdwEffect);
        return S_OK;
    }

    STDMETHOD(DragLeave)() override
    {
        m_Accepts = FALSE;
        return S_OK;
    }

    STDMETHOD(Drop)(IDataObject *pDataObject, DWORD dwKeyState, POINTL pt, DWORD *pdwEffect) override
    {
        CSimpleArray<CStringW> *Files = new CSimpleArray<CStringW>;

        m_Accepts = Files && ReadFiles(pDataObject, m_Folder, *Files);
        *pdwEffect = Effect(*pdwEffect);
        m_Accepts = FALSE;
        if (*pdwEffect && SHCreateThread(AddThread, Files, CTF_COINIT_STA | CTF_PROCESS_REF, NULL))
            return S_OK;
        *pdwEffect = DROPEFFECT_NONE;
        delete Files;
        return S_OK;
    }

    BEGIN_COM_MAP(CAppsDrop)
        COM_INTERFACE_ENTRY_IID(IID_IDropTarget, IDropTarget)
    END_COM_MAP()
};

HRESULT
AppsDropCreate(PCIDLIST_ABSOLUTE Folder, REFIID riid, LPVOID *ppvOut)
{
    return ShellObjectCreatorInit<CAppsDrop>(Folder, riid, ppvOut);
}
