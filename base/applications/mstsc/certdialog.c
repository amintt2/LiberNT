/*
 * PROJECT:     LiberNT Remote Desktop Client
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Questions to the user about a remote computer that is not verified or not protected
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"

#include <strsafe.h>

#include "certificate.h"

typedef struct _CERTIFICATE_QUESTION
{
    PCCERT_CONTEXT Certificate;
    PCWSTR Server;
    const BYTE *Fingerprint;
    DWORD Problems;
    BOOL Remember;
} CERTIFICATE_QUESTION;

typedef struct _UNPROTECTED_QUESTION
{
    PCWSTR Server;
    BOOL Downgrade;
    BOOL Remember;
} UNPROTECTED_QUESTION;

static void
SetCertificateName(
    _In_ HWND Dialog,
    _In_ int Control,
    _In_ PCCERT_CONTEXT Certificate,
    _In_ DWORD Flags)
{
    WCHAR Name[256];

    CertGetNameStringW(Certificate, CERT_NAME_SIMPLE_DISPLAY_TYPE, Flags, NULL, Name, ARRAYSIZE(Name));
    SetDlgItemTextW(Dialog, Control, Name);
}

static void
InitQuestion(
    _In_ HWND Dialog,
    _In_ const CERTIFICATE_QUESTION *Question)
{
    static const struct
    {
        DWORD Problem;
        UINT Text;
    } Texts[] =
    {
        { CERTIFICATE_UNKNOWN_ISSUER, IDS_CERT_UNKNOWN_ISSUER },
        { CERTIFICATE_OTHER_NAME, IDS_CERT_OTHER_NAME },
        { CERTIFICATE_OUT_OF_DATE, IDS_CERT_OUT_OF_DATE },
        { CERTIFICATE_OTHER_USAGE, IDS_CERT_OTHER_USAGE },
    };
    WCHAR Problems[1024] = L"", Line[256], Fingerprint[FINGERPRINT_SIZE * 3 + 1] = L"";
    ULONG i;

    for (i = 0; i < ARRAYSIZE(Texts); i++)
    {
        if ((Question->Problems & Texts[i].Problem) &&
            LoadStringW(GetModuleHandleW(NULL), Texts[i].Text, Line, ARRAYSIZE(Line)))
        {
            StringCchCatW(Problems, ARRAYSIZE(Problems), Line);
            StringCchCatW(Problems, ARRAYSIZE(Problems), L"\n");
        }
    }
    for (i = 0; i < FINGERPRINT_SIZE; i++)
        StringCchPrintfW(Fingerprint + i * 3, 4, i + 1 < FINGERPRINT_SIZE ? L"%02X " : L"%02X", Question->Fingerprint[i]);

    SetDlgItemTextW(Dialog, IDC_CERT_PROBLEMS, Problems);
    SetDlgItemTextW(Dialog, IDC_CERT_COMPUTER, Question->Server);
    SetDlgItemTextW(Dialog, IDC_CERT_FINGERPRINT, Fingerprint);
    SetCertificateName(Dialog, IDC_CERT_NAME, Question->Certificate, 0);
    SetCertificateName(Dialog, IDC_CERT_ISSUER, Question->Certificate, CERT_NAME_ISSUER_FLAG);
}

static INT_PTR CALLBACK
QuestionProc(
    _In_ HWND Dialog,
    _In_ UINT Message,
    _In_ WPARAM WParam,
    _In_ LPARAM LParam)
{
    CERTIFICATE_QUESTION *Question;

    switch (Message)
    {
        case WM_INITDIALOG:
            SetWindowLongPtrW(Dialog, DWLP_USER, LParam);
            InitQuestion(Dialog, (CERTIFICATE_QUESTION *)LParam);
            SetForegroundWindow(Dialog);
            SetFocus(GetDlgItem(Dialog, IDCANCEL));
            return FALSE;

        case WM_COMMAND:
            if (LOWORD(WParam) != IDYES && LOWORD(WParam) != IDCANCEL)
                break;
            Question = (CERTIFICATE_QUESTION *)GetWindowLongPtrW(Dialog, DWLP_USER);
            Question->Remember = IsDlgButtonChecked(Dialog, IDC_CERT_REMEMBER) == BST_CHECKED;
            EndDialog(Dialog, LOWORD(WParam));
            return TRUE;
    }
    return FALSE;
}

static INT_PTR CALLBACK
UnprotectedProc(
    _In_ HWND Dialog,
    _In_ UINT Message,
    _In_ WPARAM WParam,
    _In_ LPARAM LParam)
{
    UNPROTECTED_QUESTION *Question;
    WCHAR Text[1024] = L"";

    switch (Message)
    {
        case WM_INITDIALOG:
            SetWindowLongPtrW(Dialog, DWLP_USER, LParam);
            Question = (UNPROTECTED_QUESTION *)LParam;
            LoadStringW(GetModuleHandleW(NULL), Question->Downgrade ? IDS_UNPROTECTED_DOWNGRADE : IDS_UNPROTECTED, Text,
                        ARRAYSIZE(Text));
            SetDlgItemTextW(Dialog, IDC_UNPROTECTED_TEXT, Text);
            SetDlgItemTextW(Dialog, IDC_CERT_COMPUTER, Question->Server);
            SendDlgItemMessageW(Dialog, IDC_UNPROTECTED_ICON, STM_SETICON,
                                (WPARAM)LoadIconW(NULL, Question->Downgrade ? (PCWSTR)IDI_ERROR : (PCWSTR)IDI_WARNING), 0);
            if (Question->Downgrade)
                ShowWindow(GetDlgItem(Dialog, IDC_CERT_REMEMBER), SW_HIDE);
            SetForegroundWindow(Dialog);
            SetFocus(GetDlgItem(Dialog, IDCANCEL));
            return FALSE;

        case WM_COMMAND:
            if (LOWORD(WParam) != IDYES && LOWORD(WParam) != IDCANCEL)
                break;
            Question = (UNPROTECTED_QUESTION *)GetWindowLongPtrW(Dialog, DWLP_USER);
            Question->Remember = !Question->Downgrade && IsDlgButtonChecked(Dialog, IDC_CERT_REMEMBER) == BST_CHECKED;
            EndDialog(Dialog, LOWORD(WParam));
            return TRUE;
    }
    return FALSE;
}

static void
ShowRefusal(
    _In_ UINT Reason,
    _In_ PCWSTR Server)
{
    WCHAR Title[128] = L"", Format[512] = L"", Text[1024];

    LoadStringW(GetModuleHandleW(NULL), IDS_HEADERTEXT1, Title, ARRAYSIZE(Title));
    LoadStringW(GetModuleHandleW(NULL), Reason, Format, ARRAYSIZE(Format));
    StringCchPrintfW(Text, ARRAYSIZE(Text), Format, Server);
    MessageBoxW(GetActiveWindow(), Text, Title, MB_OK | MB_ICONERROR | MB_SETFOREGROUND);
}

BOOL
ConfirmServerCertificate(
    _In_ PCCERT_CONTEXT Certificate,
    _In_ PCWSTR Server)
{
    static BYTE Accepted[FINGERPRINT_SIZE];
    static WCHAR AcceptedServer[256];
    BYTE Fingerprint[FINGERPRINT_SIZE];
    CERTIFICATE_QUESTION Question = { Certificate, Server, Fingerprint };
    CERTIFICATE_ACCESS Access;

    Question.Problems = GetCertificateProblems(Certificate, Server);
    Access = GetCertificateAccess(Server, Question.Problems,
                                  GetCertificateFingerprint(Certificate, Fingerprint) ? Fingerprint : NULL);
    if (Access == CertificateAllowed)
        return TRUE;
    if (Access != CertificateAsk)
    {
        ShowRefusal(Access == CertificateForbidden ? IDS_CERT_FORBIDDEN : IDS_CERT_REFUSED, Server);
        return FALSE;
    }
    /* A reconnection of the same session asks no second time */
    if (!_wcsicmp(AcceptedServer, Server) && !memcmp(Accepted, Fingerprint, sizeof(Accepted)))
        return TRUE;

    if (DialogBoxParamW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(IDD_CERTIFICATE), GetActiveWindow(), QuestionProc,
                        (LPARAM)&Question) != IDYES)
    {
        return FALSE;
    }
    if (Question.Remember)
        RememberCertificate(Server, Fingerprint);
    if (SUCCEEDED(StringCchCopyW(AcceptedServer, ARRAYSIZE(AcceptedServer), Server)))
        memcpy(Accepted, Fingerprint, sizeof(Accepted));
    return TRUE;
}

/* Nothing is asked when the answer is known. In a downgrade no answer is kept, not even for a reconnection. */
BOOL
ConfirmUnprotectedConnection(
    _In_ PCWSTR Server,
    _Out_ BOOL *Asked)
{
    static WCHAR AcceptedServer[256];
    UNPROTECTED_ACCESS Access = GetUnprotectedAccess(Server);
    UNPROTECTED_QUESTION Question = { Server, Access == UnprotectedDowngrade };

    *Asked = FALSE;
    if (Access == UnprotectedForbidden)
    {
        ShowRefusal(IDS_UNPROTECTED_FORBIDDEN, Server);
        return FALSE;
    }
    if (Access == UnprotectedAllowed || (!Question.Downgrade && *Server && !_wcsicmp(AcceptedServer, Server)))
        return TRUE;

    *Asked = TRUE;
    if (DialogBoxParamW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(IDD_UNPROTECTED), GetActiveWindow(), UnprotectedProc,
                        (LPARAM)&Question) != IDYES)
    {
        return FALSE;
    }
    if (Question.Remember)
        AllowUnprotectedConnection(Server);
    if (!Question.Downgrade)
        StringCchCopyW(AcceptedServer, ARRAYSIZE(AcceptedServer), Server);
    return TRUE;
}
