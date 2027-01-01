/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The DFS functions ask the right server and do not believe all it says
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdlib.h>
#include <string.h>
#include "dll/win32/netapi32/netapi32.h"
#include <rpc.h>

/* stdlib.h of the host declares some names of winsock2.h otherwise */
#define u_long winsock_u_long
#define _SYS_TYPES_FD_SET
#define timeval winsock_timeval
#define select winsock_select
#include <dsgetdc.h>
#undef u_long
#undef timeval
#undef select

/* An RPC exception leaves the call like a long jump */
static void *Jump[5];
static DWORD Exception;

#undef RpcTryExcept
#undef RpcExcept
#undef RpcEndExcept
#undef RpcExceptionCode
#define RpcTryExcept if (__builtin_setjmp(Jump) == 0)
#define RpcExcept(Filter) else
#define RpcEndExcept
#define RpcExceptionCode() Exception

/* The one of the host counts in its own wide characters */
static SIZE_T CountUntil(PCWSTR String, PCWSTR Ends)
{
    SIZE_T Length = 0;

    while (String[Length] != 0 && wcschr(Ends, String[Length]) == NULL)
        Length++;
    return Length;
}

#define wcscspn CountUntil

#include "dll/win32/netapi32/dfsinfo.c"
#include "dll/win32/netapi32/dfs.c"
#include <hostcheck.h>

#define STANDALONE 0x100

static LONG Blocks;
static WCHAR Bound[64];
static ULONG Calls, Binds, OldCalls;
static PVOID Sent[3];

/* What the server does */
static enum { Answers, AnswersOtherLevel, AnswersOtherContainer, IsOld, IsOldAndFails, Fails, Refuses } Behaviour;

static void Raise(DWORD Error)
{
    Exception = Error;
    __builtin_longjmp(Jump, 1);
}

static PVOID Take(SIZE_T Size)
{
    Blocks++;
    return calloc(1, Size);
}

static void Give(PVOID Memory)
{
    if (Memory != NULL)
        Blocks--;
    free(Memory);
}

HANDLE WINAPI GetProcessHeap(VOID) { return NULL; }
LPVOID WINAPI HeapAlloc(HANDLE Heap, DWORD Flags, SIZE_T Size) { return Take(Size); }
BOOL WINAPI HeapFree(HANDLE Heap, DWORD Flags, LPVOID Memory) { Give(Memory); return TRUE; }
NET_API_STATUS WINAPI NetApiBufferFree(LPVOID Memory) { Give(Memory); return NERR_Success; }
void __RPC_USER midl_user_free(void *Memory) { Give(Memory); }

NET_API_STATUS WINAPI NetApiBufferAllocate(DWORD Size, LPVOID *Buffer)
{
    *Buffer = Take(Size);
    return NERR_Success;
}

static PWSTR Text(PCWSTR Value)
{
    PWSTR Copy = Take((wcslen(Value) + 1) * sizeof(WCHAR));

    wcscpy(Copy, Value);
    return Copy;
}

BOOL WINAPI GetComputerNameExW(COMPUTER_NAME_FORMAT Format, LPWSTR Buffer, LPDWORD Size)
{
    wcscpy(Buffer, Format == ComputerNameDnsFullyQualified ? L"here.corp.example" : L"HERE");
    return TRUE;
}

/* Why no domain is found, like the locator of this system, which finds none at all */
static DWORD Locator;

/* The name of a domain leads to one of its controllers */
NET_API_STATUS WINAPI NetWkstaGetInfo(LPWSTR Server, DWORD Level, LPBYTE *Buffer)
{
    struct { WKSTA_INFO_100 Info; WCHAR Name[16]; } *Answer;

    *Buffer = NULL;
    HOST_CHECK(Level == 100);
    if (_wcsicmp(Server, L"off") == 0)
        return ERROR_BAD_NETPATH;
    Answer = Take(sizeof(*Answer));
    wcscpy(Answer->Name, L"DC1");
    if (_wcsicmp(Server, L"files") == 0 || _wcsicmp(Server, L"files.corp.example") == 0)
        wcscpy(Answer->Name, L"FILES");
    else if (_wcsicmp(Server, L"fileserver-of-berlin") == 0)
        wcscpy(Answer->Name, L"FILESERVER-OF-B");
    Answer->Info.wki100_computername = Answer->Name;
    *Buffer = (LPBYTE)Answer;
    return NERR_Success;
}

/* The computer HERE has the name of a domain too, which must not matter */
DWORD WINAPI DsGetDcNameW(LPCWSTR Computer, LPCWSTR Domain, GUID *Guid, LPCWSTR Site, ULONG Flags,
                          PDOMAIN_CONTROLLER_INFOW *Info)
{
    struct { DOMAIN_CONTROLLER_INFOW Info; WCHAR Name[32]; } *Answer;

    if (Locator != ERROR_SUCCESS)
        return Locator;
    if (_wcsicmp(Domain, L"corp.example") != 0 && _wcsicmp(Domain, L"here") != 0)
        return ERROR_NO_SUCH_DOMAIN;
    Answer = Take(sizeof(*Answer));
    wcscpy(Answer->Name, L"\\\\dc1.corp.example");
    Answer->Info.DomainControllerName = Answer->Name;
    *Info = &Answer->Info;
    return ERROR_SUCCESS;
}

RPC_STATUS WINAPI RpcStringBindingComposeW(RPC_WSTR Uuid, RPC_WSTR Protocol, RPC_WSTR Address, RPC_WSTR Endpoint,
                                           RPC_WSTR Options, RPC_WSTR *Binding)
{
    wcscpy(Bound, Address);
    HOST_CHECK(wcscmp(Endpoint, L"\\pipe\\netdfs") == 0);
    *Binding = Text(L"");
    return RPC_S_OK;
}

RPC_STATUS WINAPI RpcBindingFromStringBindingW(RPC_WSTR Text, RPC_BINDING_HANDLE *Binding)
{
    Binds++;
    *Binding = (RPC_BINDING_HANDLE)1;
    return RPC_S_OK;
}

RPC_STATUS WINAPI RpcStringFreeW(RPC_WSTR *Memory) { Give(*Memory); return RPC_S_OK; }
RPC_STATUS WINAPI RpcBindingFree(RPC_BINDING_HANDLE *Binding) { Binds--; return RPC_S_OK; }

/* Two namespaces of level 300 or of level 200, or two roots of level 1 */
static NET_API_STATUS FillEnum(DWORD Level, DFS_INFO_ENUM_STRUCT *Enum)
{
    static DFS_INFO_1_CONTAINER Foreign;
    DFS_INFO_1_CONTAINER *Container = Enum->DfsInfoContainer.DfsInfo1Container;
    DFS_INFO_300 *Entries;
    DFS_INFO_1 *Roots;

    HOST_CHECK(Enum->Level == Level && Container != NULL && Container->EntriesRead == 0 && Container->Buffer == NULL);
    if (Level == 300)
    {
        Entries = Take(2 * sizeof(*Entries));
        Entries[0].DfsName = Text(L"\\\\files\\one");
        Entries[1].DfsName = Text(L"\\\\files\\two");
        Entries[1].Flags = STANDALONE;
        Container->Buffer = (DFS_INFO_1 *)Entries;
    }
    else
    {
        Roots = Take(2 * sizeof(*Roots));
        Roots[0].EntryPath = Text(L"one");
        Roots[1].EntryPath = Text(L"two");
        Container->Buffer = Roots;
    }
    Container->EntriesRead = 2;
    Sent[0] = Container->Buffer;
    Sent[1] = Level == 300 ? Entries[0].DfsName : Roots[0].EntryPath;
    Sent[2] = Level == 300 ? Entries[1].DfsName : Roots[1].EntryPath;
    if (Behaviour == AnswersOtherLevel)
        Enum->Level = Level == 300 ? 9 : 300;
    if (Behaviour == AnswersOtherContainer)
        Enum->DfsInfoContainer.DfsInfo1Container = &Foreign;
    return NERR_Success;
}

static void Obey(void)
{
    Calls++;
    HOST_CHECK(Binds == 1);
    if (Behaviour == Fails)
        Raise(RPC_S_SERVER_UNAVAILABLE);
}

NET_API_STATUS __stdcall NetrDfsEnumEx(handle_t Binding, WCHAR *Path, DWORD Level, DWORD Length,
                                       DFS_INFO_ENUM_STRUCT *Enum, DWORD *Resume)
{
    Obey();
    HOST_CHECK(Level == 200 || Level == 300 || (Path[0] == L'\\' && Path[1] == L'\\'));
    if (Behaviour == Refuses)
        return ERROR_ACCESS_DENIED;
    if (Behaviour == IsOld || Behaviour == IsOldAndFails)
    {
        /* what a call left behind when it raised is rubbish */
        Enum->DfsInfoContainer.DfsInfo1Container->EntriesRead = 5;
        Enum->DfsInfoContainer.DfsInfo1Container->Buffer = (DFS_INFO_1 *)8;
        Raise(RPC_S_PROCNUM_OUT_OF_RANGE);
    }
    return FillEnum(Level, Enum);
}

NET_API_STATUS __stdcall NetrDfsEnum(handle_t Binding, DWORD Level, DWORD Length, DFS_INFO_ENUM_STRUCT *Enum,
                                     DWORD *Resume)
{
    OldCalls++;
    if (Behaviour == IsOldAndFails)
    {
        Enum->DfsInfoContainer.DfsInfo1Container->EntriesRead = 5;
        Enum->DfsInfoContainer.DfsInfo1Container->Buffer = (DFS_INFO_1 *)8;
        Raise(RPC_X_BAD_STUB_DATA);
    }
    return FillEnum(Level, Enum);
}

NET_API_STATUS __stdcall NetrDfsGetInfo(handle_t Binding, WCHAR *Path, WCHAR *Server, WCHAR *Share, DWORD Level,
                                        DFS_INFO_STRUCT *Info)
{
    HOST_CHECK(Level == 3);
    if (Behaviour == Fails)
        Info->DfsInfo3 = (DFS_INFO_3 *)8;
    Obey();
    if (Behaviour == Refuses)
        return NERR_DfsNoSuchVolume;
    Info->DfsInfo3 = Take(sizeof(*Info->DfsInfo3));
    Info->DfsInfo3->EntryPath = Text(Path);
    Info->DfsInfo3->NumberOfStorages = 1;
    Info->DfsInfo3->Storage = Take(sizeof(*Info->DfsInfo3->Storage));
    Info->DfsInfo3->Storage->ServerName = Text(L"target");
    return NERR_Success;
}

#define PLAIN(Name, ...) NET_API_STATUS __stdcall Name(handle_t Binding, __VA_ARGS__) \
    { Obey(); return Behaviour == Refuses ? ERROR_ACCESS_DENIED : NERR_Success; }

PLAIN(NetrDfsAdd, WCHAR *Path, WCHAR *Server, WCHAR *Share, WCHAR *Comment, DWORD Flags)
PLAIN(NetrDfsRemove, WCHAR *Path, WCHAR *Server, WCHAR *Share)
PLAIN(NetrDfsSetInfo, WCHAR *Path, WCHAR *Server, WCHAR *Share, DWORD Level, DFS_INFO_STRUCT *Info)
PLAIN(NetrDfsRename, WCHAR *Path, WCHAR *New, ULONG Flags)
PLAIN(NetrDfsAddStdRoot, WCHAR *Server, WCHAR *Share, WCHAR *Comment, DWORD Flags)
PLAIN(NetrDfsAddStdRootForced, WCHAR *Server, WCHAR *Share, WCHAR *Comment, WCHAR *Store)
PLAIN(NetrDfsRemoveStdRoot, WCHAR *Server, WCHAR *Share, DWORD Flags)
PLAIN(NetrDfsManagerInitialize, WCHAR *Server, DWORD Flags)
PLAIN(NetrDfsGetDcAddress, WCHAR *Server, WCHAR **Name, BOOLEAN *Root, ULONG *Timeout)
PLAIN(NetrDfsAddRootTarget, LPWSTR Path, LPWSTR Target, ULONG Version, LPWSTR Comment, BOOLEAN New, ULONG Flags)
PLAIN(NetrDfsRemoveRootTarget, LPWSTR Path, LPWSTR Target, ULONG Flags)
PLAIN(NetrDfsGetSupportedNamespaceVersion, DFS_NAMESPACE_VERSION_ORIGIN Origin, NETDFS_SERVER_OR_DOMAIN_HANDLE Name,
      PDFS_SUPPORTED_NAMESPACE_VERSION_INFO Info)

/* The call went to Server, or to nobody when that is NULL, and left nothing behind */
#define WENT(Call, Expected, Server) do { NET_API_STATUS Got; \
    Calls = OldCalls = 0; Bound[0] = 0; Got = (Call); \
    HOST_CHECK_MSG(Got == (Expected), "line %d: %u", __LINE__, Got); \
    HOST_CHECK_MSG((Calls != 0) == ((Server) != NULL), "line %d: %u calls", __LINE__, Calls); \
    HOST_CHECK_MSG((Server) == NULL || wcscmp(Bound, (Server) ? (Server) : L"") == 0, "line %d: server", __LINE__); \
    HOST_CHECK(Binds == 0); } while (0)

#define DC L"\\\\dc1.corp.example"

static NET_API_STATUS Enumerate(PWSTR Name, DWORD Level, LPBYTE *Buffer, DWORD *Count)
{
    DWORD Resume = 0;

    *Buffer = (LPBYTE)0x5555;
    *Count = 77;
    return NetDfsEnum(Name, Level, MAX_PREFERRED_LENGTH, Buffer, Count, &Resume);
}

static void TestServer(void)
{
    DFS_INFO_100 Comment = {L"text"};
    PDFS_SUPPORTED_NAMESPACE_VERSION_INFO Version;
    BOOLEAN Root;
    LPWSTR Address;
    LPBYTE Buffer;
    ULONG Timeout;
    DWORD Count;

    Behaviour = Answers;
    /* a namespace of a server, with and without separators */
    WENT(NetDfsAdd(L"\\\\files\\root\\link", L"a", L"b", NULL, 0), NERR_Success, L"\\\\files");
    WENT(NetDfsAdd(L"files\\root\\link", L"a", L"b", NULL, 0), NERR_Success, L"\\\\files");
    WENT(NetDfsRemove(L"\\\\HERE\\root\\link", NULL, NULL), NERR_Success, L"\\\\HERE");
    WENT(NetDfsRemove(L"\\\\here.corp.example\\root\\link", NULL, NULL), NERR_Success, L"\\\\here.corp.example");

    /* a namespace of a domain has no server of that name */
    WENT(NetDfsAdd(L"\\\\corp.example\\root\\link", L"a", L"b", NULL, 0), ERROR_NOT_SUPPORTED, NULL);
    WENT(NetDfsRemove(L"\\\\CORP.example\\root\\link", NULL, NULL), ERROR_NOT_SUPPORTED, NULL);
    WENT(NetDfsMove(L"\\\\corp.example\\root\\a", L"\\\\corp.example\\root\\b", 0), ERROR_NOT_SUPPORTED, NULL);
    WENT(NetDfsSetInfo(L"\\\\corp.example\\root", NULL, NULL, 100, (LPBYTE)&Comment), ERROR_NOT_SUPPORTED, NULL);
    WENT(NetDfsGetInfo(L"\\\\corp.example\\root", NULL, NULL, 3, &Buffer), ERROR_NOT_SUPPORTED, NULL);
    WENT(NetDfsAddRootTarget(L"\\\\corp.example\\root", NULL, 2, NULL, 0), ERROR_NOT_SUPPORTED, NULL);
    WENT(NetDfsRemoveRootTarget(L"\\\\corp.example\\root", NULL, 0), ERROR_NOT_SUPPORTED, NULL);
    WENT(Enumerate(L"\\\\corp.example\\root", 1, &Buffer, &Count), ERROR_NOT_SUPPORTED, NULL);
    HOST_CHECK(Buffer == NULL && Count == 0);

    /* its targets are servers, its controllers know the names of its namespaces */
    WENT(NetDfsAddRootTarget(L"\\\\corp.example\\root", L"\\\\files\\root", 2, NULL, 0), NERR_Success, L"\\\\files");
    WENT(NetDfsRemoveRootTarget(L"\\\\corp.example\\root", L"\\\\files\\root", 0), NERR_Success, L"\\\\files");
    WENT(Enumerate(L"corp.example", 200, &Buffer, &Count), NERR_Success, DC);
    HOST_CHECK(Count == 2 && Buffer != NULL && wcscmp(((DFS_INFO_200 *)Buffer)[1].FtDfsName, L"two") == 0);
    NetApiBufferFree(Buffer);
    WENT(Enumerate(L"files", 200, &Buffer, &Count), ERROR_NO_SUCH_DOMAIN, NULL);
    WENT(NetDfsGetSupportedNamespaceVersion(DFS_NAMESPACE_VERSION_ORIGIN_DOMAIN, L"corp.example", &Version),
         NERR_Success, DC);
    NetApiBufferFree(Version);

    WENT(NetDfsGetSupportedNamespaceVersion(DFS_NAMESPACE_VERSION_ORIGIN_SERVER, L"files", &Version), NERR_Success,
         L"\\\\files");
    NetApiBufferFree(Version);
    WENT(NetDfsAddStdRoot(L"files", L"root", NULL, 0), NERR_Success, L"\\\\files");
    WENT(NetDfsAddStdRootForced(L"files", L"root", NULL, L"c:\\root"), NERR_Success, L"\\\\files");
    WENT(NetDfsRemoveStdRoot(L"files", L"root", 0), NERR_Success, L"\\\\files");
    WENT(NetDfsManagerInitialize(L"files", 0), NERR_Success, L"\\\\files");
    WENT(NetDfsGetDcAddress(L"files", &Address, &Root, &Timeout), NERR_Success, L"\\\\files");
    WENT(NetDfsManagerInitialize(L"\\\\", 0), ERROR_INVALID_PARAMETER, NULL);
    WENT(NetDfsManagerInitialize(NULL, 0), ERROR_INVALID_PARAMETER, NULL);

    /* what the server refuses, and a server that is not there */
    for (Behaviour = Fails; Behaviour <= Refuses; Behaviour++)
    {
        DWORD Error = Behaviour == Fails ? RPC_S_SERVER_UNAVAILABLE : ERROR_ACCESS_DENIED;

        WENT(NetDfsAdd(L"\\\\files\\root\\link", L"a", L"b", NULL, 0), Error, L"\\\\files");
        WENT(NetDfsRemove(L"\\\\files\\root\\link", NULL, NULL), Error, L"\\\\files");
        WENT(NetDfsSetInfo(L"\\\\files\\root", NULL, NULL, 100, (LPBYTE)&Comment), Error, L"\\\\files");
        WENT(NetDfsRemoveStdRoot(L"files", L"root", 0), Error, L"\\\\files");
        WENT(NetDfsGetSupportedNamespaceVersion(DFS_NAMESPACE_VERSION_ORIGIN_SERVER, L"files", &Version), Error,
             L"\\\\files");
        HOST_CHECK(Version == NULL);
    }
    HOST_CHECK(Blocks == 0);
}

/* Only a computer that says its own name is a server, a failed search for a domain is no proof */
static void TestLocator(void)
{
    static const DWORD Errors[] = {ERROR_NO_SUCH_DOMAIN, NERR_DCNotFound, RPC_S_SERVER_UNAVAILABLE};
    LPBYTE Buffer;
    DWORD Count;
    ULONG Index;

    Behaviour = Answers;
    for (Index = 0; Index < _countof(Errors); Index++)
    {
        Locator = Errors[Index];
        WENT(NetDfsAdd(L"\\\\corp.example\\root\\link", L"a", L"b", NULL, 0), ERROR_NOT_SUPPORTED, NULL);
        WENT(NetDfsRemove(L"\\\\corp\\root\\link", NULL, NULL), ERROR_NOT_SUPPORTED, NULL);
        WENT(Enumerate(L"\\\\corp.example\\root", 1, &Buffer, &Count), ERROR_NOT_SUPPORTED, NULL);
        WENT(NetDfsRemove(L"\\\\off\\root\\link", NULL, NULL), ERROR_BAD_NETPATH, NULL);
        WENT(NetDfsRemove(L"\\\\files\\root\\link", NULL, NULL), NERR_Success, L"\\\\files");
        WENT(NetDfsRemove(L"\\\\files.corp.example\\root\\link", NULL, NULL), NERR_Success,
             L"\\\\files.corp.example");
        WENT(NetDfsRemove(L"\\\\fileserver-of-berlin\\root\\link", NULL, NULL), NERR_Success,
             L"\\\\fileserver-of-berlin");
        WENT(NetDfsRemove(L"\\\\HERE\\root\\link", NULL, NULL), NERR_Success, L"\\\\HERE");
        WENT(NetDfsRemove(L"\\\\10.0.0.5\\root\\link", NULL, NULL), NERR_Success, L"\\\\10.0.0.5");
        WENT(Enumerate(L"corp.example", 200, &Buffer, &Count), Errors[Index], NULL);
        HOST_CHECK(Blocks == 0);
    }
    Locator = ERROR_SUCCESS;
}

static void TestAnswers(void)
{
    DFS_INFO_300 *Entries;
    DFS_INFO_3 *Link;
    LPBYTE Buffer;
    DWORD Count;

    for (Behaviour = Answers; Behaviour <= IsOld; Behaviour += IsOld)
    {
        WENT(Enumerate(L"files", 300, &Buffer, &Count), NERR_Success, L"\\\\files");
        HOST_CHECK(Count == 2 && Buffer != NULL && OldCalls == (Behaviour == IsOld));
        /* everything of the server is free again, one buffer is left */
        HOST_CHECK(Blocks == 1);
        Entries = (DFS_INFO_300 *)Buffer;
        if (Buffer != NULL)
        {
            HOST_CHECK(wcscmp(Entries[0].DfsName, L"\\\\files\\one") == 0 && Entries[0].Flags == 0);
            HOST_CHECK(wcscmp(Entries[1].DfsName, L"\\\\files\\two") == 0 &&
                       Entries[1].Flags == STANDALONE);
        }
        NetApiBufferFree(Buffer);
    }
    Behaviour = Answers;
    WENT(Enumerate(L"files\\root", 1, &Buffer, &Count), NERR_Success, L"\\\\files");
    HOST_CHECK(Count == 2 && Buffer != NULL && wcscmp(((DFS_INFO_1 *)Buffer)[0].EntryPath, L"one") == 0);
    NetApiBufferFree(Buffer);

    WENT(NetDfsGetInfo(L"\\\\files\\root\\link", NULL, NULL, 3, &Buffer), NERR_Success, L"\\\\files");
    HOST_CHECK(Buffer != NULL && Blocks == 1);
    Link = (DFS_INFO_3 *)Buffer;
    if (Link != NULL)
        HOST_CHECK(wcscmp(Link->EntryPath, L"\\\\files\\root\\link") == 0 && Link->NumberOfStorages == 1 &&
                   wcscmp(Link->Storage[0].ServerName, L"target") == 0);
    NetApiBufferFree(Buffer);
    HOST_CHECK(Blocks == 0);

    for (Behaviour = Fails; Behaviour <= Refuses; Behaviour++)
    {
        WENT(NetDfsGetInfo(L"\\\\files\\root\\link", NULL, NULL, 3, &Buffer),
             Behaviour == Fails ? RPC_S_SERVER_UNAVAILABLE : NERR_DfsNoSuchVolume, L"\\\\files");
        HOST_CHECK(Buffer == NULL && Blocks == 0);
        WENT(Enumerate(L"files", 300, &Buffer, &Count),
             Behaviour == Fails ? RPC_S_SERVER_UNAVAILABLE : ERROR_ACCESS_DENIED, L"\\\\files");
        HOST_CHECK(Buffer == NULL && Count == 0 && Blocks == 0);
    }
    Behaviour = IsOldAndFails;
    WENT(Enumerate(L"files", 300, &Buffer, &Count), RPC_X_BAD_STUB_DATA, L"\\\\files");
    HOST_CHECK(Buffer == NULL && Count == 0 && Blocks == 0);
}

/* Entries of another level have pointers in other places */
static void TestHostileServer(void)
{
    static const DWORD Levels[] = {300, 1};
    LPBYTE Buffer;
    DWORD Count;
    ULONG Index;

    for (Behaviour = AnswersOtherLevel; Behaviour <= AnswersOtherContainer; Behaviour++)
    {
        for (Index = 0; Index < _countof(Levels); Index++)
        {
            WENT(Enumerate(L"files", Levels[Index], &Buffer, &Count), ERROR_INVALID_DATA, L"\\\\files");
            HOST_CHECK(Buffer == NULL && Count == 0);
            /* the three blocks of the answer stay, their form is not known */
            HOST_CHECK(Blocks == 3);
            Give(Sent[0]);
            Give(Sent[1]);
            Give(Sent[2]);
        }
    }
}

int main(void)
{
    TestServer();
    TestLocator();
    TestAnswers();
    TestHostileServer();
    return HOST_CHECK_DONE();
}
