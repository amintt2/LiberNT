/*
 * Copyright 2012 Detlef Riekenberg
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301, USA
 */

#define COBJMACROS

#include <stdio.h>
#include "initguid.h"
#include "taskschd.h"
#ifdef __LIBERNT__
#include <sddl.h>
#include <wtsapi32.h>
#include <xmllite.h>
#endif

#include "wine/debug.h"

WINE_DEFAULT_DEBUG_CHANNEL(schtasks);

#ifdef __LIBERNT__
static void report_error(const char *format, ...)
{
    va_list args;

    va_start(args, format);
    fputs("ERROR: ", stderr);
    vfprintf(stderr, format, args);
    va_end(args);
}

#undef FIXME
#define FIXME report_error

static void print_hresult_error(HRESULT hres);
#endif

static ITaskFolder *get_tasks_root_folder(void)
{
    ITaskService *service;
    ITaskFolder *root;
    VARIANT empty;
    HRESULT hres;

    hres = CoCreateInstance(&CLSID_TaskScheduler, NULL, CLSCTX_INPROC_SERVER,
                            &IID_ITaskService, (void**)&service);
#ifdef __LIBERNT__
    if (FAILED(hres)) {
        print_hresult_error(hres);
        return NULL;
    }
#else
    if (FAILED(hres))
        return NULL;
#endif

    V_VT(&empty) = VT_EMPTY;
    hres = ITaskService_Connect(service, empty, empty, empty, empty);
    if (FAILED(hres)) {
        FIXME("Connect failed: %08lx\n", hres);
#ifdef __LIBERNT__
        ITaskService_Release(service);
#endif
        return NULL;
    }

    hres = ITaskService_GetFolder(service, NULL, &root);
    ITaskService_Release(service);
    if (FAILED(hres)) {
        FIXME("GetFolder failed: %08lx\n", hres);
        return NULL;
    }

    return root;
}

static IRegisteredTask *get_registered_task(const WCHAR *name)
{
    IRegisteredTask *registered_task;
    ITaskFolder *root;
    BSTR str;
    HRESULT hres;

    root = get_tasks_root_folder();
    if (!root)
        return NULL;

    str = SysAllocString(name);
    hres = ITaskFolder_GetTask(root, str, &registered_task);
    SysFreeString(str);
    ITaskFolder_Release(root);
    if (FAILED(hres)) {
#ifdef __LIBERNT__
        print_hresult_error(hres);
#else
        FIXME("GetTask failed: %08lx\n", hres);
#endif
        return NULL;
    }

    return registered_task;
}

static BSTR read_file_to_bstr(const WCHAR *file_name)
{
    LARGE_INTEGER file_size;
    DWORD read_size, size;
    unsigned char *data;
    HANDLE file;
    BOOL r = FALSE;
    BSTR ret;

    file = CreateFileW(file_name, GENERIC_READ, FILE_SHARE_READ, NULL,
                       OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        FIXME("Could not open file\n");
        return NULL;
    }

    if (!GetFileSizeEx(file, &file_size) || !file_size.QuadPart) {
        FIXME("Empty file\n");
        CloseHandle(file);
        return NULL;
    }

    data = HeapAlloc(GetProcessHeap(), 0, file_size.QuadPart);
    if (data)
        r = ReadFile(file, data, file_size.QuadPart, &read_size, NULL);
    CloseHandle(file);
    if (!r) {
        FIXME("Read failed\n");
        HeapFree(GetProcessHeap(), 0, data);
        return NULL;
    }

    if (read_size > 2 && data[0] == 0xff && data[1] == 0xfe) { /* UTF-16 BOM */
        ret = SysAllocStringLen((const WCHAR *)(data + 2), (read_size - 2) / sizeof(WCHAR));
    }else {
        size = MultiByteToWideChar(CP_ACP, 0, (const char *)data, read_size, NULL, 0);
        ret = SysAllocStringLen(NULL, size);
        if (ret)
            MultiByteToWideChar(CP_ACP, 0, (const char *)data, read_size, ret, size);
    }
    HeapFree(GetProcessHeap(), 0, data);

    return ret;
}

static int change_command(int argc, WCHAR *argv[])
{
    BOOL have_option = FALSE, enable = FALSE;
#ifdef __LIBERNT__
    BOOL disable = FALSE;
#endif
    const WCHAR *task_name = NULL;
    IRegisteredTask *task;
    HRESULT hres;

    while (argc) {
        if (!wcsicmp(argv[0], L"/tn")) {
            if (argc < 2) {
                FIXME("Missing /tn value\n");
                return 1;
            }

            if (task_name) {
                FIXME("Duplicated /tn argument\n");
                return 1;
            }

            task_name = argv[1];
            argc -= 2;
            argv += 2;
        } else if (!wcsicmp(argv[0], L"/enable")) {
            enable = TRUE;
            have_option = TRUE;
            argc--;
            argv++;
#ifdef __LIBERNT__
        } else if (!wcsicmp(argv[0], L"/disable")) {
            disable = TRUE;
            have_option = TRUE;
            argc--;
            argv++;
#endif
        } else if (!wcsicmp(argv[0], L"/tr")) {
            if (argc < 2) {
                FIXME("Missing /tr value\n");
                return 1;
            }

            FIXME("Unsupported /tr option %s\n", debugstr_w(argv[1]));
#ifdef __LIBERNT__
            return 1;
#endif
            have_option = TRUE;
            argc -= 2;
            argv += 2;
        }else {
            FIXME("Unsupported arguments %s\n", debugstr_w(argv[0]));
            return 1;
        }
    }

    if (!task_name) {
        FIXME("Missing /tn option\n");
        return 1;
    }

    if (!have_option) {
        FIXME("Missing change options\n");
        return 1;
    }

#ifdef __LIBERNT__
    if (enable && disable) {
        FIXME("/enable and /disable cannot be used together\n");
        return 1;
    }
#endif

    task = get_registered_task(task_name);
    if (!task)
        return 1;

#ifdef __LIBERNT__
    if (disable) {
        hres = IRegisteredTask_put_Enabled(task, VARIANT_FALSE);
        if (FAILED(hres)) {
            IRegisteredTask_Release(task);
            print_hresult_error(hres);
            return 1;
        }
    }
#endif

    if (enable) {
        hres = IRegisteredTask_put_Enabled(task, VARIANT_TRUE);
        if (FAILED(hres)) {
            IRegisteredTask_Release(task);
            FIXME("put_Enabled failed: %08lx\n", hres);
            return 1;
        }
    }

    IRegisteredTask_Release(task);
#ifdef __LIBERNT__
    wprintf(L"SUCCESS: The parameters of scheduled task \"%s\" have been changed.\n", task_name);
#endif
    return 0;
}

#ifdef __LIBERNT__
struct task_info {
    WCHAR user[256];
    WCHAR group[256];
    BOOL logon_trigger;
    BOOL other_trigger;
};

static BOOL is_path(const WCHAR *path, const WCHAR *expected)
{
    return !wcscmp(path, expected);
}

/* The path has the local names of the open elements, so prefixes and comments do not matter */
static HRESULT walk_task_xml(IXmlReader *reader, struct task_info *info)
{
    WCHAR path[256] = L"";
    const WCHAR *text;
    XmlNodeType type;
    WCHAR *end;
    UINT length;
    HRESULT hres;

    while ((hres = IXmlReader_Read(reader, &type)) == S_OK) {
        if (type == XmlNodeType_Element) {
            BOOL empty = IXmlReader_IsEmptyElement(reader);

            hres = IXmlReader_GetLocalName(reader, &text, &length);
            if (FAILED(hres))
                return hres;
            if (is_path(path, L"/Task/Triggers")) {
                if (!wcscmp(text, L"LogonTrigger"))
                    info->logon_trigger = TRUE;
                else
                    info->other_trigger = TRUE;
            }
            if (empty)
                continue;
            if (wcslen(path) + length + 2 > ARRAYSIZE(path))
                return SCHED_E_MALFORMEDXML;
            wcscat(path, L"/");
            wcscat(path, text);
        } else if (type == XmlNodeType_EndElement) {
            end = wcsrchr(path, '/');
            if (end)
                *end = 0;
        } else if (type == XmlNodeType_Text || type == XmlNodeType_CDATA) {
            WCHAR *target = is_path(path, L"/Task/Principals/Principal/UserId") ? info->user :
                            is_path(path, L"/Task/Principals/Principal/GroupId") ? info->group : NULL;

            if (!target)
                continue;
            hres = IXmlReader_GetValue(reader, &text, &length);
            if (FAILED(hres))
                return hres;
            if (wcslen(target) + length + 1 > ARRAYSIZE(info->user))
                return SCHED_E_MALFORMEDXML;
            wcscat(target, text);
        }
    }
    return FAILED(hres) ? hres : S_OK;
}

static HRESULT read_task_info(BSTR xml, struct task_info *info)
{
    IXmlReader *reader = NULL;
    IStream *stream;
    HGLOBAL memory;
    HRESULT hres;

    memset(info, 0, sizeof(*info));
    memory = GlobalAlloc(GMEM_MOVEABLE, SysStringByteLen(xml));
    if (!memory)
        return E_OUTOFMEMORY;
    memcpy(GlobalLock(memory), xml, SysStringByteLen(xml));
    GlobalUnlock(memory);
    hres = CreateStreamOnHGlobal(memory, TRUE, &stream);
    if (FAILED(hres)) {
        GlobalFree(memory);
        return hres;
    }

    hres = CreateXmlReader(&IID_IXmlReader, (void **)&reader, NULL);
    if (SUCCEEDED(hres))
        hres = IXmlReader_SetInput(reader, (IUnknown *)stream);
    if (SUCCEEDED(hres))
        hres = walk_task_xml(reader, info);
    if (reader)
        IXmlReader_Release(reader);
    IStream_Release(stream);
    return hres;
}

static BOOL get_account_sid(const WCHAR *account, BYTE sid[SECURITY_MAX_SID_SIZE], SID_NAME_USE *use)
{
    WCHAR name[256], domain[256];
    DWORD sid_size = SECURITY_MAX_SID_SIZE, name_size = ARRAYSIZE(name), domain_size = ARRAYSIZE(domain);
    PSID parsed;
    BOOL ret;

    if (!ConvertStringSidToSidW(account, &parsed))
        return LookupAccountNameW(NULL, account, sid, &sid_size, domain, &domain_size, use);

    ret = CopySid(sid_size, sid, parsed) &&
          LookupAccountSidW(NULL, sid, name, &name_size, domain, &domain_size, use);
    LocalFree(parsed);
    return ret;
}

static BOOL is_console_user(PSID sid)
{
    WCHAR *user = NULL, *domain = NULL, account[512];
    BYTE console_sid[SECURITY_MAX_SID_SIZE];
    DWORD session = WTSGetActiveConsoleSessionId(), size;
    SID_NAME_USE use;
    BOOL ret = FALSE;

    if (WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE, session, WTSUserName, &user, &size) && *user &&
        WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE, session, WTSDomainName, &domain, &size)) {
        swprintf(account, ARRAYSIZE(account), L"%s\\%s", domain, user);
        ret = get_account_sid(account, console_sid, &use) && EqualSid(sid, console_sid);
    }
    WTSFreeMemory(user);
    WTSFreeMemory(domain);
    return ret;
}

/* The service has no stored passwords, so it can start a task only as itself or with the token of a user who is there */
static BOOL get_principal(const WCHAR *account, WCHAR **principal, TASK_LOGON_TYPE *logon)
{
    BYTE sid[SECURITY_MAX_SID_SIZE];
    SID_NAME_USE use;

    if (!*account)
        account = L"S-1-5-18";
    if (!get_account_sid(account, sid, &use)) {
        print_hresult_error(HRESULT_FROM_WIN32(GetLastError()));
        return FALSE;
    }

    if (IsWellKnownSid(sid, WinLocalSystemSid))
        *logon = TASK_LOGON_SERVICE_ACCOUNT;
    else if (use == SidTypeUser && is_console_user(sid))
        *logon = TASK_LOGON_INTERACTIVE_TOKEN;
    else if ((use == SidTypeGroup || use == SidTypeAlias || use == SidTypeWellKnownGroup) &&
             !IsWellKnownSid(sid, WinLocalServiceSid) && !IsWellKnownSid(sid, WinNetworkServiceSid))
        *logon = TASK_LOGON_GROUP;
    else {
        FIXME("LiberNT runs tasks only as SYSTEM, as the user of the console session or for a group, not as %ls\n", account);
        return FALSE;
    }

    if (!ConvertSidToStringSidW(sid, principal)) {
        print_hresult_error(HRESULT_FROM_WIN32(GetLastError()));
        return FALSE;
    }
    return TRUE;
}

/* A task that names nobody belongs to the user who creates it */
static HRESULT get_caller_principal(WCHAR **principal, TASK_LOGON_TYPE *logon)
{
    BYTE buffer[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE];
    PSID sid = NULL;
    HANDLE token;
    DWORD size;
    BOOL ret;

    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
        return HRESULT_FROM_WIN32(GetLastError());
    ret = GetTokenInformation(token, TokenUser, buffer, sizeof(buffer), &size);
    if (ret) {
        sid = ((TOKEN_USER *)buffer)->User.Sid;
        ret = ConvertSidToStringSidW(sid, principal);
    }
    size = GetLastError();
    CloseHandle(token);
    if (!ret)
        return HRESULT_FROM_WIN32(size);

    *logon = IsWellKnownSid(sid, WinLocalSystemSid) ? TASK_LOGON_SERVICE_ACCOUNT : TASK_LOGON_INTERACTIVE_TOKEN;
    return S_OK;
}

static HRESULT register_task_as(ITaskFolder *root, BSTR name, BSTR xml, LONG flags, const WCHAR *principal,
                                TASK_LOGON_TYPE logon, IRegisteredTask **task)
{
    ITaskService *service;
    ITaskDefinition *definition = NULL;
    VARIANT account, empty;
    HRESULT hres;

    hres = CoCreateInstance(&CLSID_TaskScheduler, NULL, CLSCTX_INPROC_SERVER,
                            &IID_ITaskService, (void**)&service);
    if (FAILED(hres))
        return hres;

    V_VT(&empty) = VT_EMPTY;
    hres = ITaskService_Connect(service, empty, empty, empty, empty);
    if (SUCCEEDED(hres))
        hres = ITaskService_NewTask(service, 0, &definition);
    ITaskService_Release(service);
    if (FAILED(hres))
        return hres;

    hres = ITaskDefinition_put_XmlText(definition, xml);
    if (SUCCEEDED(hres)) {
        V_VT(&account) = VT_BSTR;
        V_BSTR(&account) = SysAllocString(principal);
        /* Without the account the task would be registered as somebody else */
        if (V_BSTR(&account))
            hres = ITaskFolder_RegisterTaskDefinition(root, name, definition, flags, account, empty, logon, empty, task);
        else
            hres = E_OUTOFMEMORY;
        VariantClear(&account);
    }
    ITaskDefinition_Release(definition);
    return hres;
}
#endif

static int create_command(int argc, WCHAR *argv[])
{
    const WCHAR *task_name = NULL, *xml_file = NULL;
    ITaskFolder *root = NULL;
    LONG flags = TASK_CREATE;
    IRegisteredTask *task;
#ifndef __LIBERNT__
    VARIANT empty;
#endif
    BSTR str, xml;
    HRESULT hres;
#ifdef __LIBERNT__
    const WCHAR *user = NULL;
    WCHAR *principal = NULL;
    TASK_LOGON_TYPE logon;
    struct task_info info;
#endif

    while (argc) {
        if (!wcsicmp(argv[0], L"/xml")) {
            if (argc < 2) {
                FIXME("Missing /xml value\n");
                return 1;
            }

            if (xml_file) {
                FIXME("Duplicated /xml argument\n");
                return 1;
            }

            xml_file = argv[1];
            argc -= 2;
            argv += 2;
        } else if (!wcsicmp(argv[0], L"/tn")) {
            if (argc < 2) {
                FIXME("Missing /tn value\n");
                return 1;
            }

            if (task_name) {
                FIXME("Duplicated /tn argument\n");
                return 1;
            }

            task_name = argv[1];
            argc -= 2;
            argv += 2;
        } else if (!wcsicmp(argv[0], L"/f")) {
            flags = TASK_CREATE_OR_UPDATE;
            argc--;
            argv++;
        } else if (!wcsicmp(argv[0], L"/ru")) {
            if (argc < 2) {
                FIXME("Missing /ru value\n");
                return 1;
            }

#ifdef __LIBERNT__
            if (user) {
                FIXME("Duplicated /ru argument\n");
                return 1;
            }

            user = argv[1];
#else
            FIXME("Unsupported /ru option %s\n", debugstr_w(argv[1]));
#endif
            argc -= 2;
            argv += 2;
        }else {
            FIXME("Unsupported argument %s\n", debugstr_w(argv[0]));
            return 1;
        }
    }

    if (!task_name) {
        FIXME("Missing /tn argument\n");
        return 1;
    }

    if (!xml_file) {
        FIXME("Missing /xml argument\n");
        return E_FAIL;
    }

    xml = read_file_to_bstr(xml_file);
    if (!xml)
        return 1;

#ifdef __LIBERNT__
    hres = read_task_info(xml, &info);
    if (FAILED(hres)) {
        SysFreeString(xml);
        print_hresult_error(hres);
        return 1;
    }
    if (!user && *info.user)
        user = info.user;
    else if (!user && *info.group)
        user = info.group;
    if (user) {
        if (!get_principal(user, &principal, &logon)) {
            SysFreeString(xml);
            return 1;
        }
    } else if (FAILED(hres = get_caller_principal(&principal, &logon))) {
        SysFreeString(xml);
        print_hresult_error(hres);
        return 1;
    }
#endif

    root = get_tasks_root_folder();
    if (!root) {
#ifdef __LIBERNT__
        LocalFree(principal);
#endif
        SysFreeString(xml);
        return 1;
    }

#ifndef __LIBERNT__
    V_VT(&empty) = VT_EMPTY;
#endif
    str = SysAllocString(task_name);
#ifdef __LIBERNT__
    hres = register_task_as(root, str, xml, flags, principal, logon, &task);
#else
    hres = ITaskFolder_RegisterTask(root, str, xml, flags, empty, empty,
                                    TASK_LOGON_NONE, empty, &task);
#endif
    SysFreeString(str);
    SysFreeString(xml);
    ITaskFolder_Release(root);
#ifdef __LIBERNT__
    LocalFree(principal);
    if (FAILED(hres)) {
        print_hresult_error(hres);
        return 1;
    }

    if (info.other_trigger && info.logon_trigger)
        fputs("WARNING: LiberNT starts this task only at logon and with /run. Its other triggers have no effect.\n", stderr);
    else if (info.other_trigger)
        fputs("WARNING: LiberNT does not support the triggers of this task. It will not start by itself, only with /run.\n", stderr);
    wprintf(L"SUCCESS: The scheduled task \"%s\" has successfully been created.\n", task_name);
#else
    if (FAILED(hres))
        return 1;
#endif

    IRegisteredTask_Release(task);
    return 0;
}

static int delete_command(int argc, WCHAR *argv[])
{
    const WCHAR *task_name = NULL;
    ITaskFolder *root = NULL;
    BSTR str;
    HRESULT hres;

    while (argc) {
        if (!wcsicmp(argv[0], L"/f")) {
            TRACE("force opt\n");
            argc--;
            argv++;
        } else if (!wcsicmp(argv[0], L"/tn")) {
            if (argc < 2) {
                FIXME("Missing /tn value\n");
                return 1;
            }

            if (task_name) {
                FIXME("Duplicated /tn argument\n");
                return 1;
            }

            task_name = argv[1];
            argc -= 2;
            argv += 2;
        }else {
            FIXME("Unsupported argument %s\n", debugstr_w(argv[0]));
            return 1;
        }
    }

    if (!task_name) {
        FIXME("Missing /tn argument\n");
        return 1;
    }

    root = get_tasks_root_folder();
    if (!root)
        return 1;

    str = SysAllocString(task_name);
    hres = ITaskFolder_DeleteTask(root, str, 0);
    SysFreeString(str);
    ITaskFolder_Release(root);
#ifdef __LIBERNT__
    if (FAILED(hres)) {
        print_hresult_error(hres);
        return 1;
    }

    wprintf(L"SUCCESS: The scheduled task \"%s\" was successfully deleted.\n", task_name);
#else
    if (FAILED(hres))
        return 1;
#endif

    return 0;
}

static void print_hresult_error(HRESULT hres)
{
    WCHAR *text = NULL;

    if (FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                       NULL, hres, 0, (WCHAR *)&text, 0, NULL) && text)
    {
#ifdef __LIBERNT__
        fwprintf(stderr, L"ERROR: %s", text);
#else
        wprintf(L"ERROR: %s", text);
#endif
        LocalFree(text);
    }
    else
#ifdef __LIBERNT__
        fwprintf(stderr, L"ERROR: 0x%08lx\n", hres);
#else
        wprintf(L"ERROR: 0x%08lx\n", hres);
#endif
}

static int run_command(int argc, WCHAR *argv[])
{
    const WCHAR *task_name = NULL;
    IRegisteredTask *task;
    IRunningTask *running = NULL;
    LONG flags = TASK_RUN_NO_FLAGS;
    VARIANT params;
    HRESULT hres;

    while (argc) {
        if (!wcsicmp(argv[0], L"/tn") && argc >= 2 && !task_name) {
            task_name = argv[1];
            argc -= 2;
            argv += 2;
        } else if (!wcsicmp(argv[0], L"/i")) {
            flags |= TASK_RUN_IGNORE_CONSTRAINTS;
            argc--;
            argv++;
        } else {
            FIXME("Unsupported argument %s\n", debugstr_w(argv[0]));
            return 1;
        }
    }

    if (!task_name) {
        FIXME("Missing /tn argument\n");
        return 1;
    }

    task = get_registered_task(task_name);
#ifdef __LIBERNT__
    if (!task)
        return 1;
#else
    if (!task) {
        print_hresult_error(HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND));
        return 1;
    }
#endif

    V_VT(&params) = VT_EMPTY;
    hres = IRegisteredTask_RunEx(task, params, flags, 0, NULL, &running);
    IRegisteredTask_Release(task);
    if (running)
        IRunningTask_Release(running);
    if (FAILED(hres)) {
        print_hresult_error(hres);
        return 1;
    }

    wprintf(L"SUCCESS: Attempted to run the scheduled task \"%s\".\n", task_name);
    return 0;
}

#ifdef __LIBERNT__
enum query_format { FORMAT_TABLE, FORMAT_LIST, FORMAT_CSV };

static const WCHAR *get_state_name(IRegisteredTask *task)
{
    TASK_STATE state;

    if (FAILED(IRegisteredTask_get_State(task, &state)))
        return L"Unknown";

    switch (state) {
    case TASK_STATE_DISABLED: return L"Disabled";
    case TASK_STATE_QUEUED: return L"Queued";
    case TASK_STATE_READY: return L"Ready";
    case TASK_STATE_RUNNING: return L"Running";
    default: return L"Unknown";
    }
}

/* The output is UTF-8, as its declaration says, except on a console, which takes UTF-16 */
static HRESULT write_xml(const WCHAR *text)
{
    HANDLE console = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode, written;
    char *bytes;
    int size;
    BOOL ret;

    if (GetConsoleMode(console, &mode)) {
        fflush(stdout);
        ret = WriteConsoleW(console, text, wcslen(text), &written, NULL);
        return ret ? S_OK : HRESULT_FROM_WIN32(GetLastError());
    }

    size = WideCharToMultiByte(CP_UTF8, 0, text, -1, NULL, 0, NULL, NULL);
    bytes = HeapAlloc(GetProcessHeap(), 0, size);
    if (!bytes)
        return E_OUTOFMEMORY;
    WideCharToMultiByte(CP_UTF8, 0, text, -1, bytes, size, NULL, NULL);
    ret = fputs(bytes, stdout) >= 0;
    HeapFree(GetProcessHeap(), 0, bytes);
    return ret ? S_OK : HRESULT_FROM_WIN32(ERROR_WRITE_FAULT);
}

static HRESULT write_xml_declaration(void)
{
    return write_xml(L"<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n");
}

/* The task comes with a declaration of its own, for UTF-16 */
static HRESULT write_task_xml(const WCHAR *text)
{
    const WCHAR *end;
    HRESULT hres;

    if (!wcsncmp(text, L"<?xml", 5) && (end = wcsstr(text, L"?>")))
        text = end + 2;
    while (iswspace(*text))
        text++;

    hres = write_xml(text);
    return SUCCEEDED(hres) ? write_xml(L"\n") : hres;
}

static HRESULT print_task(IRegisteredTask *task, enum query_format format, BOOL xml)
{
    HRESULT hres;
    BSTR text;

    hres = xml ? IRegisteredTask_get_Xml(task, &text) : IRegisteredTask_get_Path(task, &text);
    if (FAILED(hres))
        return hres;

    if (xml)
        hres = write_task_xml(text);
    else if (format == FORMAT_LIST)
        wprintf(L"TaskName:      %s\nNext Run Time: N/A\nStatus:        %s\n\n", text, get_state_name(task));
    else if (format == FORMAT_CSV)
        wprintf(L"\"%s\",\"N/A\",\"%s\"\n", text, get_state_name(task));
    else
        wprintf(L"%-40s %-22s %s\n", text, L"N/A", get_state_name(task));
    SysFreeString(text);
    return hres;
}

static HRESULT print_folder(ITaskFolder *folder, enum query_format format, BOOL xml)
{
    IRegisteredTaskCollection *tasks;
    ITaskFolderCollection *folders;
    IRegisteredTask *task;
    ITaskFolder *child;
    LONG i, count = 0;
    VARIANT index;
    HRESULT hres;

    V_VT(&index) = VT_I4;
    hres = ITaskFolder_GetTasks(folder, TASK_ENUM_HIDDEN, &tasks);
    if (FAILED(hres))
        return hres;

    hres = IRegisteredTaskCollection_get_Count(tasks, &count);
    for (i = 1; SUCCEEDED(hres) && i <= count; i++) {
        V_I4(&index) = i;
        hres = IRegisteredTaskCollection_get_Item(tasks, index, &task);
        if (SUCCEEDED(hres)) {
            hres = print_task(task, format, xml);
            IRegisteredTask_Release(task);
        }
    }
    IRegisteredTaskCollection_Release(tasks);
    if (FAILED(hres))
        return hres;

    hres = ITaskFolder_GetFolders(folder, 0, &folders);
    if (FAILED(hres))
        return hres;

    hres = ITaskFolderCollection_get_Count(folders, &count);
    for (i = 1; SUCCEEDED(hres) && i <= count; i++) {
        V_I4(&index) = i;
        hres = ITaskFolderCollection_get_Item(folders, index, &child);
        if (SUCCEEDED(hres)) {
            hres = print_folder(child, format, xml);
            ITaskFolder_Release(child);
        }
    }
    ITaskFolderCollection_Release(folders);
    return hres;
}

static int query_command(int argc, WCHAR *argv[])
{
    enum query_format format = FORMAT_TABLE;
    BOOL header = TRUE, xml = FALSE;
    const WCHAR *task_name = NULL;
    IRegisteredTask *task = NULL;
    ITaskFolder *root = NULL;
    HRESULT hres;

    while (argc) {
        if (!wcsicmp(argv[0], L"/tn") && argc >= 2 && !task_name) {
            task_name = argv[1];
            argc -= 2;
            argv += 2;
        } else if (!wcsicmp(argv[0], L"/fo") && argc >= 2) {
            if (!wcsicmp(argv[1], L"table"))
                format = FORMAT_TABLE;
            else if (!wcsicmp(argv[1], L"list"))
                format = FORMAT_LIST;
            else if (!wcsicmp(argv[1], L"csv"))
                format = FORMAT_CSV;
            else {
                FIXME("Invalid /fo value %s\n", debugstr_w(argv[1]));
                return 1;
            }
            argc -= 2;
            argv += 2;
        } else if (!wcsicmp(argv[0], L"/nh")) {
            header = FALSE;
            argc--;
            argv++;
        } else if (!wcsicmp(argv[0], L"/xml")) {
            xml = TRUE;
            argc--;
            argv++;
        } else {
            FIXME("Unsupported argument %s\n", debugstr_w(argv[0]));
            return 1;
        }
    }

    if (!header && format == FORMAT_LIST) {
        FIXME("/nh is valid only for the TABLE and CSV formats\n");
        return 1;
    }

    if (task_name)
        task = get_registered_task(task_name);
    else
        root = get_tasks_root_folder();
    if (!task && !root)
        return 1;

    if (header && !xml && format == FORMAT_TABLE)
        wprintf(L"%-40s %-22s %s\n", L"TaskName", L"Next Run Time", L"Status");
    else if (header && !xml && format == FORMAT_CSV)
        wprintf(L"\"TaskName\",\"Next Run Time\",\"Status\"\n");

    hres = xml ? write_xml_declaration() : S_OK;
    if (task) {
        if (SUCCEEDED(hres))
            hres = print_task(task, format, xml);
        IRegisteredTask_Release(task);
    } else {
        /* A document has one root, however many tasks there are */
        if (SUCCEEDED(hres) && xml)
            hres = write_xml(L"<Tasks>\n");
        if (SUCCEEDED(hres))
            hres = print_folder(root, format, xml);
        if (SUCCEEDED(hres) && xml)
            hres = write_xml(L"</Tasks>\n");
        ITaskFolder_Release(root);
    }
    if (FAILED(hres)) {
        print_hresult_error(hres);
        return 1;
    }
    return 0;
}

static void print_usage(void)
{
    fputws(L"SCHTASKS /parameter [arguments]\n\n"
           L"  /Create /TN name /XML file [/RU user] [/F]\n"
           L"  /Delete /TN name [/F]\n"
           L"  /Query [/TN name] [/FO TABLE|LIST|CSV] [/NH] [/XML]\n"
           L"  /Change /TN name {/ENABLE | /DISABLE}\n"
           L"  /Run /TN name [/I]\n\n"
           L"Tasks start at logon or with /Run. Other schedules are not supported.\n", stdout);
}
#endif

int __cdecl wmain(int argc, WCHAR *argv[])
{
    int i, ret = 0;

    for (i = 0; i < argc; i++)
        TRACE(" %s", wine_dbgstr_w(argv[i]));
    TRACE("\n");

    CoInitialize(NULL);

#ifdef __LIBERNT__
    if (argc < 2)
        ret = query_command(0, NULL);
    else if (!wcsicmp(argv[1], L"/?"))
        print_usage();
    else if (!wcsicmp(argv[1], L"/query"))
        ret = query_command(argc - 2, argv + 2);
#else
    if (argc < 2)
        FIXME("Print current tasks state\n");
#endif
    else if (!wcsicmp(argv[1], L"/change"))
        ret = change_command(argc - 2, argv + 2);
    else if (!wcsicmp(argv[1], L"/create"))
        ret = create_command(argc - 2, argv + 2);
    else if (!wcsicmp(argv[1], L"/delete"))
        ret = delete_command(argc - 2, argv + 2);
    else if (!wcsicmp(argv[1], L"/run"))
        ret = run_command(argc - 2, argv + 2);
#ifdef __LIBERNT__
    else {
        FIXME("Unsupported command %s\n", debugstr_w(argv[1]));
        ret = 1;
    }
#else
    else
        FIXME("Unsupported command %s\n", debugstr_w(argv[1]));
#endif

    CoUninitialize();
    return ret;
}
