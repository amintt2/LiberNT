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
static BOOL is_system_account(const WCHAR *user)
{
    return !*user || !wcsicmp(user, L"SYSTEM") || !wcsicmp(user, L"NT AUTHORITY\\SYSTEM") || !wcsicmp(user, L"S-1-5-18");
}

static HRESULT get_logon_type(const WCHAR *user, TASK_LOGON_TYPE *logon)
{
    WCHAR domain[256];
    BYTE sid[SECURITY_MAX_SID_SIZE];
    DWORD sid_size = sizeof(sid), domain_size = ARRAYSIZE(domain);
    SID_NAME_USE use;

    if (is_system_account(user)) {
        *logon = TASK_LOGON_SERVICE_ACCOUNT;
        return S_OK;
    }

    if (!LookupAccountNameW(NULL, user, sid, &sid_size, domain, &domain_size, &use))
        return HRESULT_FROM_WIN32(GetLastError());

    *logon = use == SidTypeUser ? TASK_LOGON_INTERACTIVE_TOKEN : TASK_LOGON_GROUP;
    return S_OK;
}

static HRESULT register_task_as(ITaskFolder *root, BSTR name, BSTR xml, LONG flags, const WCHAR *user,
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
        V_BSTR(&account) = SysAllocString(is_system_account(user) ? L"S-1-5-18" : user);
        hres = ITaskFolder_RegisterTaskDefinition(root, name, definition, flags, account, empty, logon, empty, task);
        VariantClear(&account);
    }
    ITaskDefinition_Release(definition);
    return hres;
}

static BOOL has_unsupported_trigger(const WCHAR *xml)
{
    static const WCHAR *const triggers[] = {
        L"<BootTrigger", L"<CalendarTrigger", L"<EventTrigger", L"<IdleTrigger",
        L"<RegistrationTrigger", L"<SessionStateChangeTrigger", L"<TimeTrigger"
    };
    unsigned int i;

    for (i = 0; i < ARRAYSIZE(triggers); i++)
        if (wcsstr(xml, triggers[i]))
            return TRUE;
    return FALSE;
}
#endif

static int create_command(int argc, WCHAR *argv[])
{
    const WCHAR *task_name = NULL, *xml_file = NULL;
    ITaskFolder *root = NULL;
    LONG flags = TASK_CREATE;
    IRegisteredTask *task;
    VARIANT empty;
    BSTR str, xml;
    HRESULT hres;
#ifdef __LIBERNT__
    const WCHAR *user = NULL;
    TASK_LOGON_TYPE logon;
    BOOL unsupported_trigger;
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

#ifdef __LIBERNT__
    if (user) {
        hres = get_logon_type(user, &logon);
        if (FAILED(hres)) {
            print_hresult_error(hres);
            return 1;
        }
    }
#endif

    xml = read_file_to_bstr(xml_file);
    if (!xml)
        return 1;

    root = get_tasks_root_folder();
    if (!root) {
        SysFreeString(xml);
        return 1;
    }

    V_VT(&empty) = VT_EMPTY;
    str = SysAllocString(task_name);
#ifdef __LIBERNT__
    unsupported_trigger = has_unsupported_trigger(xml);
    if (user)
        hres = register_task_as(root, str, xml, flags, user, logon, &task);
    else
#endif
    hres = ITaskFolder_RegisterTask(root, str, xml, flags, empty, empty,
                                    TASK_LOGON_NONE, empty, &task);
    SysFreeString(str);
    SysFreeString(xml);
    ITaskFolder_Release(root);
#ifdef __LIBERNT__
    if (FAILED(hres)) {
        print_hresult_error(hres);
        return 1;
    }

    if (unsupported_trigger)
        fputs("WARNING: LiberNT starts tasks only at logon or with /run. The other triggers of this task have no effect.\n", stderr);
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
        fwprintf(stderr, L"ERROR: %s", text);
        LocalFree(text);
    }
    else
        fwprintf(stderr, L"ERROR: 0x%08lx\n", hres);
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
    if (!task)
        return 1;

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

static HRESULT print_task(IRegisteredTask *task, enum query_format format, BOOL xml)
{
    HRESULT hres;
    BSTR text;

    hres = xml ? IRegisteredTask_get_Xml(task, &text) : IRegisteredTask_get_Path(task, &text);
    if (FAILED(hres))
        return hres;

    if (xml)
        wprintf(L"%s\n", text);
    else if (format == FORMAT_LIST)
        wprintf(L"TaskName:      %s\nNext Run Time: N/A\nStatus:        %s\n\n", text, get_state_name(task));
    else if (format == FORMAT_CSV)
        wprintf(L"\"%s\",\"N/A\",\"%s\"\n", text, get_state_name(task));
    else
        wprintf(L"%-40s %-22s %s\n", text, L"N/A", get_state_name(task));
    SysFreeString(text);
    return S_OK;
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

    if (task) {
        hres = print_task(task, format, xml);
        IRegisteredTask_Release(task);
    } else {
        hres = print_folder(root, format, xml);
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
