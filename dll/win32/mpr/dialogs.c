/*
 * PROJECT:     LiberNT Multiple Provider Router
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Dialogs to connect and disconnect network drives
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"

#include "wnetpriv.h"

#define DIALOG_CANCELLED ((DWORD)-1)
#define NO_DEVICE        ((DWORD)-1)

/*
 * Values for EndDialog outside the range of control IDs: DialogBoxParam itself returns 0 and -1 when it fails,
 * and the ID of the default button when WM_QUIT ends the dialog
 */
#define RESULT_DONE      0x10001
#define RESULT_CANCELLED 0x10002

static DWORD Finish(DWORD Status)
{
    if (Status != WN_SUCCESS && Status != DIALOG_CANCELLED)
        SetLastError(Status);
    return Status;
}

static BOOL HasProvider(void)
{
    PF_NPGetCaps GetCaps;
    HMODULE Module;
    LPCWSTR Name;

    return wnetGetProvider(0, &Module, &Name, &GetCaps);
}

static int ShowError(HWND Owner, DWORD Error, LPCWSTR Name, UINT Type)
{
    WCHAR Text[512], Provider[128];
    DWORD Code;

    Text[0] = UNICODE_NULL;
    if (Error == ERROR_EXTENDED_ERROR)
        WNetGetLastErrorW(&Code, Text, ARRAYSIZE(Text), Provider, ARRAYSIZE(Provider));
    if (!Text[0])
    {
        FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, Error, 0, Text, ARRAYSIZE(Text), NULL);
    }
    return MessageBoxW(Owner, Text, Name, Type);
}

static void FillDrives(HWND Combo)
{
    DWORD Used = GetLogicalDrives();
    WCHAR Name[] = L"Z:";
    LRESULT Item;

    for (; Name[0] >= 'D'; Name[0]--)
    {
        if (Used & (1 << (Name[0] - 'A')))
            continue;
        Item = SendMessageW(Combo, CB_ADDSTRING, 0, (LPARAM)Name);
        SendMessageW(Combo, CB_SETITEMDATA, Item, Name[0]);
    }
    Item = SendMessageW(Combo, CB_ADDSTRING, 0, (LPARAM)L"-");
    SendMessageW(Combo, CB_SETITEMDATA, Item, 0);
    SendMessageW(Combo, CB_SETCURSEL, 0, 0);
}

static void Connect(HWND Dialog, CONNECTDLGSTRUCTW *Data)
{
    HWND Folder = GetDlgItem(Dialog, IDC_FOLDER);
    WCHAR Local[] = L"?:";
    NETRESOURCEW Resource = { 0 };
    DWORD Length, Status, Flags = CONNECT_INTERACTIVE;
    LRESULT Drive;
    LPWSTR Remote;

    Length = GetWindowTextLengthW(Folder) + 1;
    Remote = malloc(Length * sizeof(WCHAR));
    if (!Remote)
    {
        ShowError(Dialog, ERROR_NOT_ENOUGH_MEMORY, NULL, MB_OK | MB_ICONERROR);
        return;
    }
    GetWindowTextW(Folder, Remote, Length);

    Drive = SendDlgItemMessageW(Dialog, IDC_DRIVE, CB_GETCURSEL, 0, 0);
    Drive = SendDlgItemMessageW(Dialog, IDC_DRIVE, CB_GETITEMDATA, Drive, 0);
    Resource.dwType = RESOURCETYPE_DISK;
    Resource.lpRemoteName = Remote;
    if (Drive)
    {
        Local[0] = (WCHAR)Drive;
        Resource.lpLocalName = Local;
        if (IsDlgButtonChecked(Dialog, IDC_RECONNECT) == BST_CHECKED)
            Flags |= CONNECT_UPDATE_PROFILE;
    }

    Status = WNetAddConnection3W(Dialog, &Resource, NULL, NULL, Flags);
    if (Status == WN_SUCCESS)
    {
        Data->dwDevNum = Drive ? (DWORD)(Drive - 'A' + 1) : NO_DEVICE;
        EndDialog(Dialog, RESULT_DONE);
    }
    else if (Status != ERROR_CANCELLED)
    {
        ShowError(Dialog, Status, Remote, MB_OK | MB_ICONERROR);
    }
    free(Remote);
}

/* Without a path and without a choice of the caller the dialog shows a read-only path */
static BOOL IsPathReadOnly(const CONNECTDLGSTRUCTW *Data)
{
    if (Data->dwFlags & (CONNDLG_RO_PATH | CONNDLG_USE_MRU))
        return !!(Data->dwFlags & CONNDLG_RO_PATH);
    return !Data->lpConnRes->lpRemoteName || !*Data->lpConnRes->lpRemoteName;
}

static INT_PTR CALLBACK ConnectProc(HWND Dialog, UINT Message, WPARAM wParam, LPARAM lParam)
{
    CONNECTDLGSTRUCTW *Data = (CONNECTDLGSTRUCTW *)GetWindowLongPtrW(Dialog, DWLP_USER);

    switch (Message)
    {
        case WM_INITDIALOG:
            Data = (CONNECTDLGSTRUCTW *)lParam;
            SetWindowLongPtrW(Dialog, DWLP_USER, lParam);
            FillDrives(GetDlgItem(Dialog, IDC_DRIVE));
            SetDlgItemTextW(Dialog, IDC_FOLDER, Data->lpConnRes->lpRemoteName);
            SendDlgItemMessageW(Dialog, IDC_FOLDER, EM_SETREADONLY, IsPathReadOnly(Data), 0);
            CheckDlgButton(Dialog, IDC_RECONNECT, Data->dwFlags & CONNDLG_NOT_PERSIST ? BST_UNCHECKED : BST_CHECKED);
            if (Data->dwFlags & CONNDLG_HIDE_BOX)
                ShowWindow(GetDlgItem(Dialog, IDC_RECONNECT), SW_HIDE);
            return TRUE;

        case WM_COMMAND:
            if (LOWORD(wParam) == IDOK)
                Connect(Dialog, Data);
            else if (LOWORD(wParam) == IDCANCEL)
                EndDialog(Dialog, RESULT_CANCELLED);
            else
                return FALSE;
            return TRUE;
    }
    return FALSE;
}

static DWORD RunDialog(HWND Owner, UINT Id, DLGPROC Procedure, LPARAM Parameter)
{
    INT_PTR Result;

    if (!HasProvider())
        return WN_NO_NETWORK;

    SetLastError(ERROR_SUCCESS);
    Result = DialogBoxParamW(mpr_instance, MAKEINTRESOURCEW(Id), Owner, Procedure, Parameter);
    if (Result == RESULT_DONE)
        return WN_SUCCESS;
    if (Result == RESULT_CANCELLED)
        return DIALOG_CANCELLED;
    return GetLastError() != ERROR_SUCCESS ? GetLastError() : ERROR_GEN_FAILURE;
}

DWORD WINAPI WNetConnectionDialog1W(LPCONNECTDLGSTRUCTW lpConnDlgStruct)
{
    DWORD Flags;

    if (!lpConnDlgStruct || lpConnDlgStruct->cbStructure != sizeof(*lpConnDlgStruct) || !lpConnDlgStruct->lpConnRes)
        return Finish(ERROR_INVALID_PARAMETER);

    Flags = lpConnDlgStruct->dwFlags;
    if (((Flags & CONNDLG_RO_PATH) && (Flags & CONNDLG_USE_MRU)) || ((Flags & CONNDLG_PERSIST) && (Flags & CONNDLG_NOT_PERSIST)))
        return Finish(ERROR_INVALID_PARAMETER);
    if ((Flags & CONNDLG_RO_PATH) &&
        (!lpConnDlgStruct->lpConnRes->lpRemoteName || !*lpConnDlgStruct->lpConnRes->lpRemoteName))
    {
        return Finish(ERROR_INVALID_PARAMETER);
    }
    if (lpConnDlgStruct->lpConnRes->dwType != RESOURCETYPE_DISK)
        return Finish(ERROR_BAD_DEV_TYPE);

    return Finish(RunDialog(lpConnDlgStruct->hwndOwner, IDD_CONNECT, ConnectProc, (LPARAM)lpConnDlgStruct));
}

DWORD WINAPI WNetConnectionDialog1A(LPCONNECTDLGSTRUCTA lpConnDlgStruct)
{
    CONNECTDLGSTRUCTW Data = { sizeof(Data) };
    NETRESOURCEW Resource = { 0 };
    DWORD Status;

    if (!lpConnDlgStruct || lpConnDlgStruct->cbStructure != sizeof(*lpConnDlgStruct) || !lpConnDlgStruct->lpConnRes)
        return Finish(ERROR_INVALID_PARAMETER);

    Resource.dwType = lpConnDlgStruct->lpConnRes->dwType;
    Resource.lpRemoteName = strdupFromAnsi(lpConnDlgStruct->lpConnRes->lpRemoteName);
    if (lpConnDlgStruct->lpConnRes->lpRemoteName && !Resource.lpRemoteName)
        return Finish(ERROR_NOT_ENOUGH_MEMORY);
    Data.hwndOwner = lpConnDlgStruct->hwndOwner;
    Data.lpConnRes = &Resource;
    Data.dwFlags = lpConnDlgStruct->dwFlags;

    Status = WNetConnectionDialog1W(&Data);
    if (Status == WN_SUCCESS)
        lpConnDlgStruct->dwDevNum = Data.dwDevNum;
    free(Resource.lpRemoteName);
    return Status;
}

DWORD WINAPI WNetDisconnectDialog1W(LPDISCDLGSTRUCTW lpConnDlgStruct)
{
    DWORD Status, Flags;
    LPCWSTR Name;
    BOOL Force;

    if (!lpConnDlgStruct || lpConnDlgStruct->cbStructure != sizeof(*lpConnDlgStruct))
        return Finish(ERROR_INVALID_PARAMETER);

    Name = lpConnDlgStruct->lpLocalName;
    Flags = lpConnDlgStruct->dwFlags & DISC_UPDATE_PROFILE ? CONNECT_UPDATE_PROFILE : 0;
    if (!Name || !*Name)
    {
        Name = lpConnDlgStruct->lpRemoteName;
        Flags = 0;
    }
    if (!Name || !*Name)
        return Finish(ERROR_INVALID_PARAMETER);
    if (!HasProvider())
        return Finish(WN_NO_NETWORK);

    Force = !(lpConnDlgStruct->dwFlags & DISC_NO_FORCE);
    Status = WNetCancelConnection2W(Name, Flags, Force);
    if (!Force && (Status == ERROR_OPEN_FILES || Status == ERROR_DEVICE_IN_USE))
    {
        if (ShowError(lpConnDlgStruct->hwndOwner, Status, Name, MB_OKCANCEL | MB_ICONWARNING | MB_DEFBUTTON2) != IDOK)
            return Finish(ERROR_CANCELLED);
        Status = WNetCancelConnection2W(Name, Flags, TRUE);
    }
    if (Status != WN_SUCCESS)
        ShowError(lpConnDlgStruct->hwndOwner, Status, Name, MB_OK | MB_ICONERROR);
    return Finish(Status);
}

DWORD WINAPI WNetDisconnectDialog1A(LPDISCDLGSTRUCTA lpConnDlgStruct)
{
    DISCDLGSTRUCTW Data = { sizeof(Data) };
    DWORD Status = ERROR_NOT_ENOUGH_MEMORY;

    if (!lpConnDlgStruct || lpConnDlgStruct->cbStructure != sizeof(*lpConnDlgStruct))
        return Finish(ERROR_INVALID_PARAMETER);

    Data.hwndOwner = lpConnDlgStruct->hwndOwner;
    Data.dwFlags = lpConnDlgStruct->dwFlags;
    Data.lpLocalName = strdupFromAnsi(lpConnDlgStruct->lpLocalName);
    Data.lpRemoteName = strdupFromAnsi(lpConnDlgStruct->lpRemoteName);
    if ((!lpConnDlgStruct->lpLocalName || Data.lpLocalName) && (!lpConnDlgStruct->lpRemoteName || Data.lpRemoteName))
        Status = WNetDisconnectDialog1W(&Data);
    free(Data.lpLocalName);
    free(Data.lpRemoteName);
    return Finish(Status);
}

static void FillConnections(HWND List)
{
    BYTE *Buffer = malloc(0x4000);
    NETRESOURCEW *Resource = (NETRESOURCEW *)Buffer;
    DWORD Count, Size, Index;
    HANDLE Enum;

    if (!Buffer)
        return;
    if (WNetOpenEnumW(RESOURCE_CONNECTED, RESOURCETYPE_DISK, 0, NULL, &Enum) == WN_SUCCESS)
    {
        for (;;)
        {
            Count = (DWORD)-1;
            Size = 0x4000;
            if (WNetEnumResourceW(Enum, &Count, Buffer, &Size) != WN_SUCCESS || !Count)
                break;
            for (Index = 0; Index < Count; Index++)
            {
                if (Resource[Index].lpLocalName && *Resource[Index].lpLocalName)
                    SendMessageW(List, LB_ADDSTRING, 0, (LPARAM)Resource[Index].lpLocalName);
                else if (Resource[Index].lpRemoteName)
                    SendMessageW(List, LB_ADDSTRING, 0, (LPARAM)Resource[Index].lpRemoteName);
            }
        }
        WNetCloseEnum(Enum);
    }
    free(Buffer);
}

static void Disconnect(HWND Dialog)
{
    HWND List = GetDlgItem(Dialog, IDC_CONNECTIONS);
    LRESULT Item = SendMessageW(List, LB_GETCURSEL, 0, 0);
    DISCDLGSTRUCTW Data = { sizeof(Data) };
    LPWSTR Name;

    if (Item == LB_ERR)
        return;
    Name = malloc((SendMessageW(List, LB_GETTEXTLEN, Item, 0) + 1) * sizeof(WCHAR));
    if (!Name)
        return;
    SendMessageW(List, LB_GETTEXT, Item, (LPARAM)Name);

    Data.hwndOwner = Dialog;
    Data.dwFlags = DISC_UPDATE_PROFILE | DISC_NO_FORCE;
    if (Name[0] == '\\')
        Data.lpRemoteName = Name;
    else
        Data.lpLocalName = Name;
    if (WNetDisconnectDialog1W(&Data) == WN_SUCCESS)
        EndDialog(Dialog, RESULT_DONE);
    free(Name);
}

static INT_PTR CALLBACK DisconnectProc(HWND Dialog, UINT Message, WPARAM wParam, LPARAM lParam)
{
    switch (Message)
    {
        case WM_INITDIALOG:
            FillConnections(GetDlgItem(Dialog, IDC_CONNECTIONS));
            return TRUE;

        case WM_COMMAND:
            if (LOWORD(wParam) == IDOK || (LOWORD(wParam) == IDC_CONNECTIONS && HIWORD(wParam) == LBN_DBLCLK))
                Disconnect(Dialog);
            else if (LOWORD(wParam) == IDCANCEL)
                EndDialog(Dialog, RESULT_CANCELLED);
            else
                return FALSE;
            return TRUE;
    }
    return FALSE;
}

DWORD WINAPI WNetDisconnectDialog(HWND hwnd, DWORD dwType)
{
    return Finish(RunDialog(hwnd, IDD_DISCONNECT, DisconnectProc, 0));
}
