/*
 * COPYRIGHT:       See COPYING in the top level directory
 * PROJECT:         NetAPI DLL
 * FILE:            reactos/dll/win32/netapi32/dfs.c
 * PURPOSE:         Distributed File System Service interface code
 * PROGRAMMERS:     Eric Kohl
 */

/* INCLUDES ******************************************************************/

#include "netapi32.h"

#include <rpc.h>
#include <dsgetdc.h>
#include <lmwksta.h>
#include "netdfs_c.h"
#include "dfsinfo.h"

/* FUNCTIONS *****************************************************************/

#define DFS_CALL(Status, Call)                      \
    RpcTryExcept                                    \
    {                                               \
        Status = Call;                              \
    }                                               \
    RpcExcept(EXCEPTION_EXECUTE_HANDLER)            \
    {                                               \
        Status = RpcExceptionCode();                \
    }                                               \
    RpcEndExcept

/* After an exception the answer may be half written, so nothing in it may be used or freed */
#define DFS_CALL_ANSWER(Status, Raised, Call)       \
    Raised = FALSE;                                 \
    RpcTryExcept                                    \
    {                                               \
        Status = Call;                              \
    }                                               \
    RpcExcept(EXCEPTION_EXECUTE_HANDLER)            \
    {                                               \
        Status = RpcExceptionCode();                \
        Raised = TRUE;                              \
    }                                               \
    RpcEndExcept

/* What the first name of a path stands for */
typedef enum _DFS_NAME
{
    DfsNameServer,
    DfsNameDomain,
    DfsNameNamespace
} DFS_NAME;

static BOOL
DfsIsThisComputer(
    _In_ PCWSTR Name)
{
    static const COMPUTER_NAME_FORMAT Formats[] = {ComputerNameNetBIOS, ComputerNameDnsHostname,
                                                   ComputerNameDnsFullyQualified};
    WCHAR Computer[256];
    DWORD Size;
    ULONG Index;

    for (Index = 0; Index < _countof(Formats); Index++)
    {
        Size = _countof(Computer);
        if (GetComputerNameExW(Formats[Index], Computer, &Size) && _wcsicmp(Computer, Name) == 0)
            return TRUE;
    }
    return FALSE;
}

static BOOL
DfsIsAddress(
    _In_ PCWSTR Name)
{
    ULONG Dots = 0;

    for (; *Name != UNICODE_NULL; Name++)
    {
        if (*Name == L'.')
            Dots++;
        else if (*Name < L'0' || *Name > L'9')
            return FALSE;
    }
    return Dots == 3;
}

/*
 * The name of a domain leads to one of its controllers, which has another name of its own.
 * A failed search for a domain proves nothing: there may be no locator, or no controller may answer it.
 */
static NET_API_STATUS
DfsConfirmServer(
    _In_ PCWSTR Name)
{
    PDOMAIN_CONTROLLER_INFOW Controller = NULL;
    PWKSTA_INFO_100 Computer = NULL;
    NET_API_STATUS Status;
    SIZE_T Length;

    if (DfsIsThisComputer(Name) || DfsIsAddress(Name))
        return NERR_Success;

    /* TODO: Ask the domain for a root target of the namespace, its own name is no server */
    if (DsGetDcNameW(NULL, Name, NULL, NULL, 0, &Controller) == ERROR_SUCCESS)
    {
        NetApiBufferFree(Controller);
        return ERROR_NOT_SUPPORTED;
    }

    Status = NetWkstaGetInfo((PWSTR)Name, 100, (PBYTE*)&Computer);
    if (Status != NERR_Success)
        return Status;
    Length = min(wcscspn(Name, L"."), MAX_COMPUTERNAME_LENGTH);
    if (Computer == NULL || Computer->wki100_computername == NULL ||
        wcslen(Computer->wki100_computername) != Length ||
        _wcsnicmp(Computer->wki100_computername, Name, Length) != 0)
    {
        /* A domain or an alias; the DFS server must not be asked before it is known which */
        Status = ERROR_NOT_SUPPORTED;
    }
    NetApiBufferFree(Computer);
    return Status;
}

/* Returns the server to talk to, with its two leading separators */
static NET_API_STATUS
DfsFindServer(
    _In_ PCWSTR Name,
    _In_ DFS_NAME Kind,
    _Outptr_ PWSTR *Server)
{
    PDOMAIN_CONTROLLER_INFOW Controller = NULL;
    NET_API_STATUS Status;
    SIZE_T Size;

    *Server = NULL;
    if (Kind == DfsNameDomain)
    {
        Status = DsGetDcNameW(NULL, Name, NULL, NULL, DS_DIRECTORY_SERVICE_REQUIRED, &Controller);
        if (Status != ERROR_SUCCESS)
            return Status;
        Name = Controller->DomainControllerName;
        if (Name == NULL)
        {
            NetApiBufferFree(Controller);
            return ERROR_NO_SUCH_DOMAIN;
        }
        while (*Name == L'\\')
            Name++;
    }
    else if (Kind == DfsNameNamespace)
    {
        Status = DfsConfirmServer(Name);
        if (Status != NERR_Success)
            return Status;
    }

    Size = (wcslen(Name) + 3) * sizeof(WCHAR);
    *Server = HeapAlloc(GetProcessHeap(), 0, Size);
    if (*Server != NULL)
    {
        wcscpy(*Server, L"\\\\");
        wcscat(*Server, Name);
    }
    NetApiBufferFree(Controller);
    return *Server != NULL ? NERR_Success : ERROR_NOT_ENOUGH_MEMORY;
}

static NET_API_STATUS
DfsBind(
    _In_opt_ PCWSTR Path,
    _In_ DFS_NAME Kind,
    _Out_ handle_t *Binding)
{
    PWSTR Name, Server, StringBinding;
    NET_API_STATUS Error;
    RPC_STATUS Status;
    SIZE_T Length;

    *Binding = NULL;
    if (Path == NULL)
        return ERROR_INVALID_PARAMETER;
    while (*Path == L'\\')
        Path++;
    Length = wcscspn(Path, L"\\");
    if (Length == 0)
        return ERROR_INVALID_PARAMETER;
    Name = HeapAlloc(GetProcessHeap(), 0, (Length + 1) * sizeof(WCHAR));
    if (Name == NULL)
        return ERROR_NOT_ENOUGH_MEMORY;
    CopyMemory(Name, Path, Length * sizeof(WCHAR));
    Name[Length] = UNICODE_NULL;
    Error = DfsFindServer(Name, Kind, &Server);
    HeapFree(GetProcessHeap(), 0, Name);
    if (Error != NERR_Success)
        return Error;

    Status = RpcStringBindingComposeW(NULL, L"ncacn_np", Server, L"\\pipe\\netdfs", NULL, &StringBinding);
    HeapFree(GetProcessHeap(), 0, Server);
    if (Status != RPC_S_OK)
        return Status;
    Status = RpcBindingFromStringBindingW(StringBinding, Binding);
    RpcStringFreeW(&StringBinding);
    return Status;
}

NET_API_STATUS
WINAPI
NetDfsAdd(
    _In_ LPWSTR DfsEntryPath,
    _In_ LPWSTR ServerName,
    _In_ LPWSTR PathName,
    _In_opt_ LPWSTR Comment,
    _In_ DWORD Flags)
{
    NET_API_STATUS Status;
    handle_t Binding;

    if (ServerName == NULL || PathName == NULL)
        return ERROR_INVALID_PARAMETER;
    Status = DfsBind(DfsEntryPath, DfsNameNamespace, &Binding);
    if (Status != NERR_Success)
        return Status;
    DFS_CALL(Status, NetrDfsAdd(Binding, DfsEntryPath, ServerName, PathName, Comment, Flags));
    RpcBindingFree(&Binding);
    return Status;
}


NET_API_STATUS
WINAPI
NetDfsAddFtRoot(
    _In_ LPWSTR ServerName,
    _In_ LPWSTR RootShare,
    _In_ LPWSTR FtDfsName,
    _In_opt_ LPWSTR Comment,
    _In_ DWORD Flags)
{
    /* TODO: Create the root in the directory of the domain */
    return ERROR_NOT_SUPPORTED;
}


NET_API_STATUS
WINAPI
NetDfsAddStdRoot(
    _In_ LPWSTR ServerName,
    _In_ LPWSTR RootShare,
    _In_opt_ LPWSTR Comment,
    _In_ DWORD Flags)
{
    NET_API_STATUS Status;
    handle_t Binding;

    if (RootShare == NULL)
        return ERROR_INVALID_PARAMETER;
    Status = DfsBind(ServerName, DfsNameServer, &Binding);
    if (Status != NERR_Success)
        return Status;
    DFS_CALL(Status, NetrDfsAddStdRoot(Binding, ServerName, RootShare, Comment ? Comment : L"", Flags));
    RpcBindingFree(&Binding);
    return Status;
}


NET_API_STATUS
WINAPI
NetDfsAddStdRootForced(
    _In_ LPWSTR ServerName,
    _In_ LPWSTR RootShare,
    _In_opt_ LPWSTR Comment,
    _In_ LPWSTR Store)
{
    NET_API_STATUS Status;
    handle_t Binding;

    if (RootShare == NULL || Store == NULL)
        return ERROR_INVALID_PARAMETER;
    Status = DfsBind(ServerName, DfsNameServer, &Binding);
    if (Status != NERR_Success)
        return Status;
    DFS_CALL(Status, NetrDfsAddStdRootForced(Binding, ServerName, RootShare, Comment ? Comment : L"", Store));
    RpcBindingFree(&Binding);
    return Status;
}


NET_API_STATUS
WINAPI
NetDfsEnum(
    _In_ LPWSTR DfsName,
    _In_ DWORD Level,
    _In_ DWORD PrefMaxLen,
    _Out_ LPBYTE *Buffer,
    _Out_ LPDWORD EntriesRead,
    _Inout_ LPDWORD ResumeHandle)
{
    DFS_INFO_1_CONTAINER Container = {0, NULL};
    DFS_INFO_ENUM_STRUCT Info;
    NET_API_STATUS Status;
    PWSTR Path = NULL;
    handle_t Binding;
    BOOL Raised;

    if (Buffer == NULL || EntriesRead == NULL || ResumeHandle == NULL)
        return ERROR_INVALID_PARAMETER;
    *Buffer = NULL;
    *EntriesRead = 0;
    if (!DfsIsKnownLevel(Level) || Level == 7 || Level == 50 || Level == 100 || Level == 150)
        return ERROR_INVALID_LEVEL;
    Status = DfsBind(DfsName, Level == 200 ? DfsNameDomain : Level == 300 ? DfsNameServer : DfsNameNamespace,
                     &Binding);
    if (Status != NERR_Success)
        return Status;

    /* The server wants two separators in front of a path, callers may leave them out */
    if (Level != 200 && Level != 300 && DfsName[0] != L'\\')
    {
        Path = HeapAlloc(GetProcessHeap(), 0, (wcslen(DfsName) + 3) * sizeof(WCHAR));
        if (Path == NULL)
        {
            RpcBindingFree(&Binding);
            return ERROR_NOT_ENOUGH_MEMORY;
        }
        wcscpy(Path, L"\\\\");
        wcscat(Path, DfsName);
    }

    /* The containers of all levels have the same form */
    Info.Level = Level;
    Info.DfsInfoContainer.DfsInfo1Container = &Container;
    DFS_CALL_ANSWER(Status, Raised,
                    NetrDfsEnumEx(Binding, Path ? Path : DfsName, Level, PrefMaxLen, &Info, ResumeHandle));
    if (Raised && Status == RPC_S_PROCNUM_OUT_OF_RANGE)
    {
        ZeroMemory(&Container, sizeof(Container));
        Info.Level = Level;
        Info.DfsInfoContainer.DfsInfo1Container = &Container;
        DFS_CALL_ANSWER(Status, Raised, NetrDfsEnum(Binding, Level, PrefMaxLen, &Info, ResumeHandle));
    }
    RpcBindingFree(&Binding);
    HeapFree(GetProcessHeap(), 0, Path);
    if (Raised)
        return Status;

    /* The server writes the level too. Entries of another one have other fields, they are not even freed. */
    if (Info.Level != Level || Info.DfsInfoContainer.DfsInfo1Container != &Container)
        return ERROR_INVALID_DATA;

    if (Status == NERR_Success)
        Status = DfsPackInfo(Level, Container.Buffer, Container.EntriesRead, Buffer);
    if (Status == NERR_Success)
        *EntriesRead = Container.EntriesRead;
    DfsFreeInfo(Level, Container.Buffer, Container.EntriesRead);
    return Status;
}


NET_API_STATUS
WINAPI
NetDfsGetClientInfo(
    _In_ LPWSTR DfsEntryPath,
    _In_opt_ LPWSTR ServerName,
    _In_opt_ LPWSTR ShareName,
    _In_ DWORD Level,
    _Out_ LPBYTE *Buffer)
{
    /* TODO: Read the referrals that the DFS client keeps */
    if (Buffer != NULL)
        *Buffer = NULL;
    return ERROR_NOT_SUPPORTED;
}


NET_API_STATUS
WINAPI
NetDfsGetDcAddress(
    _In_ LPWSTR ServerName,
    _Out_ LPWSTR *DcIpAddress,
    _Out_ PBOOLEAN IsRoot,
    _Out_ PULONG Timeout)
{
    NET_API_STATUS Status;
    PWSTR Address = NULL;
    BOOLEAN Root = FALSE;
    ULONG Seconds = 0;
    handle_t Binding;
    PVOID Copy;
    DWORD Size;

    if (DcIpAddress == NULL || IsRoot == NULL || Timeout == NULL)
        return ERROR_INVALID_PARAMETER;
    *DcIpAddress = NULL;
    Status = DfsBind(ServerName, DfsNameServer, &Binding);
    if (Status != NERR_Success)
        return Status;
    DFS_CALL(Status, NetrDfsGetDcAddress(Binding, ServerName, &Address, &Root, &Seconds));
    RpcBindingFree(&Binding);
    if (Status == NERR_Success && Address != NULL)
    {
        Size = (DWORD)(wcslen(Address) + 1) * sizeof(WCHAR);
        Status = NetApiBufferAllocate(Size, &Copy);
        if (Status == NERR_Success)
        {
            CopyMemory(Copy, Address, Size);
            *DcIpAddress = Copy;
        }
    }
    midl_user_free(Address);
    if (Status == NERR_Success)
    {
        *IsRoot = Root;
        *Timeout = Seconds;
    }
    return Status;
}


NET_API_STATUS
WINAPI
NetDfsGetFtContainerSecurity(
    _In_ LPWSTR DomainName,
    _In_ SECURITY_INFORMATION SecurityInformation,
    _Out_ PSECURITY_DESCRIPTOR *ppSecurityDescriptor,
    _Out_ LPDWORD lpcbSecurityDescriptor)
{
    /* TODO: The place of these descriptors is not documented */
    if (ppSecurityDescriptor != NULL)
        *ppSecurityDescriptor = NULL;
    if (lpcbSecurityDescriptor != NULL)
        *lpcbSecurityDescriptor = 0;
    return ERROR_NOT_SUPPORTED;
}


NET_API_STATUS
WINAPI
NetDfsGetInfo(
    _In_ LPWSTR DfsEntryPath,
    _In_opt_ LPWSTR ServerName,
    _In_opt_ LPWSTR ShareName,
    _In_ DWORD Level,
    _Out_ LPBYTE *Buffer)
{
    DFS_INFO_STRUCT Info = {0};
    NET_API_STATUS Status;
    handle_t Binding;
    BOOL Raised;

    if (Buffer == NULL)
        return ERROR_INVALID_PARAMETER;
    *Buffer = NULL;
    if (!DfsIsKnownLevel(Level) || Level == 200 || Level == 300)
        return ERROR_INVALID_LEVEL;
    Status = DfsBind(DfsEntryPath, DfsNameNamespace, &Binding);
    if (Status != NERR_Success)
        return Status;
    DFS_CALL_ANSWER(Status, Raised, NetrDfsGetInfo(Binding, DfsEntryPath, ServerName, ShareName, Level, &Info));
    RpcBindingFree(&Binding);
    if (Raised)
        return Status;
    if (Status == NERR_Success)
        Status = DfsPackInfo(Level, Info.DfsInfo1, 1, Buffer);
    DfsFreeInfo(Level, Info.DfsInfo1, 1);
    return Status;
}


NET_API_STATUS
WINAPI
NetDfsGetSecurity(
    _In_ LPWSTR DfsEntryPath,
    _In_ SECURITY_INFORMATION SecurityInformation,
    _Out_ PSECURITY_DESCRIPTOR *ppSecurityDescriptor,
    _Out_ LPDWORD lpcbSecurityDescriptor)
{
    /* TODO: The place of these descriptors is not documented */
    if (ppSecurityDescriptor != NULL)
        *ppSecurityDescriptor = NULL;
    if (lpcbSecurityDescriptor != NULL)
        *lpcbSecurityDescriptor = 0;
    return ERROR_NOT_SUPPORTED;
}


NET_API_STATUS
WINAPI
NetDfsGetStdContainerSecurity(
    _In_ LPWSTR MachineName,
    _In_ SECURITY_INFORMATION SecurityInformation,
    _Out_ PSECURITY_DESCRIPTOR *ppSecurityDescriptor,
    _Out_ LPDWORD lpcbSecurityDescriptor)
{
    /* TODO: The place of these descriptors is not documented */
    if (ppSecurityDescriptor != NULL)
        *ppSecurityDescriptor = NULL;
    if (lpcbSecurityDescriptor != NULL)
        *lpcbSecurityDescriptor = 0;
    return ERROR_NOT_SUPPORTED;
}


/* NetDfsManagerGetConfigInfo */


NET_API_STATUS
WINAPI
NetDfsManagerInitialize(
    _In_ LPWSTR ServerName,
    _Reserved_ DWORD Flags)
{
    NET_API_STATUS Status;
    handle_t Binding;

    Status = DfsBind(ServerName, DfsNameServer, &Binding);
    if (Status != NERR_Success)
        return Status;
    DFS_CALL(Status, NetrDfsManagerInitialize(Binding, ServerName, Flags));
    RpcBindingFree(&Binding);
    return Status;
}


/* NetDfsManagerSendSiteInfo */


NET_API_STATUS
WINAPI
NetDfsMove(
    _In_ LPWSTR Path,
    _In_ LPWSTR NewPath,
    _In_ ULONG Flags)
{
    NET_API_STATUS Status;
    handle_t Binding;

    if (NewPath == NULL)
        return ERROR_INVALID_PARAMETER;
    Status = DfsBind(Path, DfsNameNamespace, &Binding);
    if (Status != NERR_Success)
        return Status;
    DFS_CALL(Status, NetrDfsRename(Binding, Path, NewPath, Flags));
    RpcBindingFree(&Binding);
    return Status;
}


NET_API_STATUS
WINAPI
NetDfsRemove(
    _In_ LPWSTR DfsEntryPath,
    _In_opt_ LPWSTR ServerName,
    _In_opt_ LPWSTR ShareName)
{
    NET_API_STATUS Status;
    handle_t Binding;

    Status = DfsBind(DfsEntryPath, DfsNameNamespace, &Binding);
    if (Status != NERR_Success)
        return Status;
    DFS_CALL(Status, NetrDfsRemove(Binding, DfsEntryPath, ServerName, ShareName));
    RpcBindingFree(&Binding);
    return Status;
}


NET_API_STATUS
WINAPI
NetDfsRemoveFtRoot(
    _In_ LPWSTR ServerName,
    _In_ LPWSTR RootShare,
    _In_ LPWSTR FtDfsName,
    _Reserved_ DWORD Flags)
{
    /* TODO: Remove the root from the directory of the domain */
    return ERROR_NOT_SUPPORTED;
}


NET_API_STATUS
WINAPI
NetDfsRemoveFtRootForced(
    _In_ LPWSTR DomainName,
    _In_ LPWSTR ServerName,
    _In_ LPWSTR RootShare,
    _In_ LPWSTR FtDfsName,
    _Reserved_ DWORD Flags)
{
    /* TODO: Remove the root from the directory of the domain */
    return ERROR_NOT_SUPPORTED;
}


NET_API_STATUS
WINAPI
NetDfsRemoveStdRoot(
    _In_ LPWSTR ServerName,
    _In_ LPWSTR RootShare,
    _In_ DWORD Flags)
{
    NET_API_STATUS Status;
    handle_t Binding;

    if (RootShare == NULL)
        return ERROR_INVALID_PARAMETER;
    Status = DfsBind(ServerName, DfsNameServer, &Binding);
    if (Status != NERR_Success)
        return Status;
    DFS_CALL(Status, NetrDfsRemoveStdRoot(Binding, ServerName, RootShare, Flags));
    RpcBindingFree(&Binding);
    return Status;
}


NET_API_STATUS
WINAPI
NetDfsRename(
    _In_ LPWSTR Path,
    _In_ LPWSTR NewPath)
{
    return ERROR_NOT_SUPPORTED;
}


NET_API_STATUS
WINAPI
NetDfsSetClientInfo(
    _In_ LPWSTR DfsEntryPath,
    _In_opt_ LPWSTR ServerName,
    _In_opt_ LPWSTR ShareName,
    _In_ DWORD Level,
    _In_ LPBYTE Buffer)
{
    /* TODO: Change the referrals that the DFS client keeps */
    return ERROR_NOT_SUPPORTED;
}


NET_API_STATUS
WINAPI
NetDfsSetFtContainerSecurity(
    _In_ LPWSTR DomainName,
    _In_ SECURITY_INFORMATION SecurityInformation,
    _In_ PSECURITY_DESCRIPTOR pSecurityDescriptor)
{
    return ERROR_NOT_SUPPORTED;
}


NET_API_STATUS
WINAPI
NetDfsSetInfo(
    _In_ LPWSTR DfsEntryPath,
    _In_opt_ LPWSTR ServerName,
    _In_opt_ LPWSTR ShareName,
    _In_ DWORD Level,
    _In_ LPBYTE Buffer)
{
    DFS_INFO_STRUCT Info;
    NET_API_STATUS Status;
    handle_t Binding;

    if (Buffer == NULL)
        return ERROR_INVALID_PARAMETER;
    if ((Level < 100 || Level > 107) && Level != 150)
        return ERROR_INVALID_LEVEL;
    Info.DfsInfo100 = (DFS_INFO_100 *)Buffer;
    Status = DfsBind(DfsEntryPath, DfsNameNamespace, &Binding);
    if (Status != NERR_Success)
        return Status;
    DFS_CALL(Status, NetrDfsSetInfo(Binding, DfsEntryPath, ServerName, ShareName, Level, &Info));
    RpcBindingFree(&Binding);
    return Status;
}


NET_API_STATUS
WINAPI
NetDfsSetSecurity(
    _In_ LPWSTR DfsEntryPath,
    _In_ SECURITY_INFORMATION SecurityInformation,
    _In_ PSECURITY_DESCRIPTOR pSecurityDescriptor)
{
    return ERROR_NOT_SUPPORTED;
}


NET_API_STATUS
WINAPI
NetDfsSetStdContainerSecurity(
    _In_ LPWSTR MachineName,
    _In_ SECURITY_INFORMATION SecurityInformation,
    _In_ PSECURITY_DESCRIPTOR pSecurityDescriptor)
{
    return ERROR_NOT_SUPPORTED;
}

NET_API_STATUS
WINAPI
NetDfsAddRootTarget(
    _In_ LPWSTR pDfsPath,
    _In_opt_ LPWSTR pTargetPath,
    _In_ ULONG MajorVersion,
    _In_opt_ LPWSTR pComment,
    _In_ ULONG Flags)
{
    NET_API_STATUS Status;
    handle_t Binding;

    if (pDfsPath == NULL || Flags != 0)
        return ERROR_INVALID_PARAMETER;
    Status = DfsBind(pTargetPath ? pTargetPath : pDfsPath, pTargetPath ? DfsNameServer : DfsNameNamespace,
                     &Binding);
    if (Status != NERR_Success)
        return Status;
    DFS_CALL(Status, NetrDfsAddRootTarget(Binding, pDfsPath, pTargetPath, MajorVersion, pComment,
                                          MajorVersion != 0, Flags));
    RpcBindingFree(&Binding);
    return Status;
}


NET_API_STATUS
WINAPI
NetDfsRemoveRootTarget(
    _In_ LPWSTR pDfsPath,
    _In_opt_ LPWSTR pTargetPath,
    _In_ ULONG Flags)
{
    NET_API_STATUS Status;
    handle_t Binding;

    if (pDfsPath == NULL)
        return ERROR_INVALID_PARAMETER;
    Status = DfsBind(pTargetPath ? pTargetPath : pDfsPath, pTargetPath ? DfsNameServer : DfsNameNamespace,
                     &Binding);
    if (Status != NERR_Success)
        return Status;
    DFS_CALL(Status, NetrDfsRemoveRootTarget(Binding, pDfsPath, pTargetPath, Flags));
    RpcBindingFree(&Binding);
    return Status;
}


NET_API_STATUS
WINAPI
NetDfsGetSupportedNamespaceVersion(
    _In_ DFS_NAMESPACE_VERSION_ORIGIN Origin,
    _In_ PWSTR pName,
    _Outptr_ PDFS_SUPPORTED_NAMESPACE_VERSION_INFO *ppVersionInfo)
{
    DFS_SUPPORTED_NAMESPACE_VERSION_INFO Info = {0};
    NET_API_STATUS Status;
    handle_t Binding;
    PVOID Copy;

    if (ppVersionInfo == NULL || (ULONG)Origin > DFS_NAMESPACE_VERSION_ORIGIN_DOMAIN)
        return ERROR_INVALID_PARAMETER;
    *ppVersionInfo = NULL;
    Status = DfsBind(pName, Origin == DFS_NAMESPACE_VERSION_ORIGIN_DOMAIN ? DfsNameDomain : DfsNameServer,
                     &Binding);
    if (Status != NERR_Success)
        return Status;
    DFS_CALL(Status, NetrDfsGetSupportedNamespaceVersion(Binding, Origin, pName, &Info));
    RpcBindingFree(&Binding);
    if (Status != NERR_Success)
        return Status;
    Status = NetApiBufferAllocate(sizeof(Info), &Copy);
    if (Status == NERR_Success)
    {
        CopyMemory(Copy, &Info, sizeof(Info));
        *ppVersionInfo = Copy;
    }
    return Status;
}

/* EOF */
