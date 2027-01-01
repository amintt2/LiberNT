/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for DdeConnectList, DdeQueryNextServer and DdeDisconnectList
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

/* The expected values come from the public documentation of each function */

#include "precomp.h"
#include <ddeml.h>

#define SERVERS 2
#define TOPICS 2

typedef struct _SERVER
{
    HANDLE Ready;
    HANDLE Thread;
    DWORD ThreadId;
    BOOL Registered;
} SERVER;

static const WCHAR Service[] = L"LiberNTListService";
static const PCWSTR Topics[TOPICS] = { L"First", L"Second" };

static DWORD ServerTls = TLS_OUT_OF_INDEXES;

static
HDDEDATA
CALLBACK
ServerCallback(
    _In_ UINT Type,
    _In_ UINT Format,
    _In_ HCONV Conversation,
    _In_ HSZ Topic,
    _In_ HSZ Name,
    _In_ HDDEDATA Data,
    _In_ ULONG_PTR Data1,
    _In_ ULONG_PTR Data2)
{
    HSZ *Strings = TlsGetValue(ServerTls);
    HSZPAIR Pairs[TOPICS + 1] = { 0 };
    ULONG Index, Count = 0;

    if (Type == XTYP_CONNECT)
    {
        for (Index = 0; Index < TOPICS; Index++)
        {
            if (!DdeCmpStringHandles(Topic, Strings[Index + 1]))
                return (HDDEDATA)TRUE;
        }
        return NULL;
    }
    if (Type == XTYP_WILDCONNECT)
    {
        if (Name && DdeCmpStringHandles(Name, Strings[0]))
            return NULL;
        for (Index = 0; Index < TOPICS; Index++)
        {
            if (Topic && DdeCmpStringHandles(Topic, Strings[Index + 1]))
                continue;
            Pairs[Count].hszSvc = Strings[0];
            Pairs[Count++].hszTopic = Strings[Index + 1];
        }
        return DdeCreateDataHandle((DWORD)(ULONG_PTR)Strings[TOPICS + 1], (PBYTE)Pairs, (Count + 1) * sizeof(Pairs[0]),
                                   0, NULL, 0, 0);
    }
    return NULL;
}

static
DWORD
WINAPI
ServerThread(
    _In_ PVOID Parameter)
{
    SERVER *Server = Parameter;
    HSZ Strings[TOPICS + 2];
    DWORD Instance = 0;
    ULONG Index;
    MSG Msg;

    TlsSetValue(ServerTls, Strings);
    if (DdeInitializeW(&Instance, ServerCallback, APPCLASS_STANDARD, 0) == DMLERR_NO_ERROR)
    {
        Strings[0] = DdeCreateStringHandleW(Instance, Service, CP_WINUNICODE);
        for (Index = 0; Index < TOPICS; Index++)
            Strings[Index + 1] = DdeCreateStringHandleW(Instance, Topics[Index], CP_WINUNICODE);
        Strings[TOPICS + 1] = (HSZ)(ULONG_PTR)Instance;
        Server->Registered = DdeNameService(Instance, Strings[0], NULL, DNS_REGISTER) != NULL;
    }
    PeekMessageW(&Msg, NULL, 0, 0, PM_NOREMOVE);
    SetEvent(Server->Ready);
    while (GetMessageW(&Msg, NULL, 0, 0) > 0)
        DispatchMessageW(&Msg);
    if (Instance)
        DdeUninitialize(Instance);
    return 0;
}

static
HDDEDATA
CALLBACK
ClientCallback(
    _In_ UINT Type,
    _In_ UINT Format,
    _In_ HCONV Conversation,
    _In_ HSZ String1,
    _In_ HSZ String2,
    _In_ HDDEDATA Data,
    _In_ ULONG_PTR Data1,
    _In_ ULONG_PTR Data2)
{
    return NULL;
}

static
ULONG
CountConversations(
    _In_ HCONVLIST List,
    _In_opt_ HSZ Topic)
{
    CONVINFO Information;
    HCONV Conversation = NULL;
    ULONG Count = 0;

    while ((Conversation = DdeQueryNextServer(List, Conversation)) != NULL && Count < 100)
    {
        Information.cb = sizeof(Information);
        ok(DdeQueryConvInfo(Conversation, QID_SYNC, &Information) != 0, "DdeQueryConvInfo failed\n");
        ok((Information.wStatus & (ST_CONNECTED | ST_CLIENT)) == (ST_CONNECTED | ST_CLIENT), "Got status 0x%x\n",
           Information.wStatus);
        if (!Topic || !DdeCmpStringHandles(Information.hszTopic, Topic))
            Count++;
    }
    return Count;
}

START_TEST(DdeConnectList)
{
    SERVER Servers[SERVERS] = { 0 };
    DWORD Instance = 0;
    HSZ Name, First, Second, Unknown;
    HCONVLIST List, Old;
    ULONG Index;

    ServerTls = TlsAlloc();
    for (Index = 0; Index < SERVERS; Index++)
    {
        Servers[Index].Ready = CreateEventW(NULL, FALSE, FALSE, NULL);
        Servers[Index].Thread = CreateThread(NULL, 0, ServerThread, &Servers[Index], 0, &Servers[Index].ThreadId);
        ok_int(WaitForSingleObject(Servers[Index].Ready, 10000), WAIT_OBJECT_0);
        ok(Servers[Index].Registered, "Server %lu did not register\n", Index);
    }

    ok_int(DdeInitializeW(&Instance, ClientCallback, APPCMD_CLIENTONLY, 0), DMLERR_NO_ERROR);
    Name = DdeCreateStringHandleW(Instance, Service, CP_WINUNICODE);
    First = DdeCreateStringHandleW(Instance, Topics[0], CP_WINUNICODE);
    Second = DdeCreateStringHandleW(Instance, Topics[1], CP_WINUNICODE);
    Unknown = DdeCreateStringHandleW(Instance, L"LiberNTNoSuchTopic", CP_WINUNICODE);

    List = DdeConnectList(Instance, Name, Unknown, NULL, NULL);
    ok_ptr(List, NULL);
    ok_int(DdeGetLastError(Instance), DMLERR_NO_CONV_ESTABLISHED);

    /* One conversation with every server of the topic */
    List = DdeConnectList(Instance, Name, First, NULL, NULL);
    ok(List != NULL, "DdeConnectList failed: 0x%x\n", DdeGetLastError(Instance));
    ok_int(CountConversations(List, First), SERVERS);

    /* The old list gives its conversations to the new one, without those that ended */
    Old = List;
    List = DdeConnectList(Instance, Name, First, Old, NULL);
    ok(List != NULL, "DdeConnectList failed: 0x%x\n", DdeGetLastError(Instance));
    ok_int(CountConversations(List, NULL), SERVERS);
    ok_int(DdeDisconnect(DdeQueryNextServer(List, NULL)), TRUE);
    ok_int(CountConversations(List, NULL), SERVERS - 1);
    List = DdeConnectList(Instance, Name, First, List, NULL);
    ok_int(CountConversations(List, First), SERVERS);
    ok_int(DdeDisconnectList(List), TRUE);

    /* A topic of zero means all topics */
    List = DdeConnectList(Instance, Name, NULL, NULL, NULL);
    ok(List != NULL, "DdeConnectList failed: 0x%x\n", DdeGetLastError(Instance));
    ok_int(CountConversations(List, First), SERVERS);
    ok_int(CountConversations(List, Second), SERVERS);
    ok_int(CountConversations(List, NULL), SERVERS * TOPICS);
    ok_int(DdeDisconnectList(List), TRUE);
    ok_int(DdeDisconnectList(NULL), FALSE);

    DdeFreeStringHandle(Instance, Name);
    DdeFreeStringHandle(Instance, First);
    DdeFreeStringHandle(Instance, Second);
    DdeFreeStringHandle(Instance, Unknown);
    ok_int(DdeUninitialize(Instance), TRUE);
    for (Index = 0; Index < SERVERS; Index++)
    {
        PostThreadMessageW(Servers[Index].ThreadId, WM_QUIT, 0, 0);
        ok_int(WaitForSingleObject(Servers[Index].Thread, 10000), WAIT_OBJECT_0);
        CloseHandle(Servers[Index].Thread);
        CloseHandle(Servers[Index].Ready);
    }
    TlsFree(ServerTls);
}
