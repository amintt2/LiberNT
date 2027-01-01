/*
 * PROJECT:     LiberNT WinSock 2 API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Service classes, which the name space providers store
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <ws2_32.h>

#define NDEBUG
#include <debug.h>

#define CLASS_BUFFER_SIZE 1024
#define CLASS_QUERY_TRIES 4

typedef enum _WS_CLASS_OPERATION
{
    WsClassInstall,
    WsClassRemove,
    WsClassQuery
} WS_CLASS_OPERATION;

typedef struct _WS_CLASS_CONTEXT
{
    PNSCATALOG Catalog;
    WS_CLASS_OPERATION Operation;
    LPWSASERVICECLASSINFOW Info;
    LPGUID ClassId;
    BOOLEAN Succeeded;
    INT ErrorCode;
} WS_CLASS_CONTEXT, *PWS_CLASS_CONTEXT;

static
INT
WsClassReturn(IN INT ErrorCode)
{
    if (ErrorCode == ERROR_SUCCESS)
        return ERROR_SUCCESS;
    SetLastError(ErrorCode);
    return SOCKET_ERROR;
}

static
INT
WsQueryClass(IN PNS_PROVIDER Provider,
             IN LPGUID ClassId,
             OUT LPWSASERVICECLASSINFOW *Result)
{
    LPWSASERVICECLASSINFOW Info;
    DWORD Size = CLASS_BUFFER_SIZE, Needed;
    INT ErrorCode = WSAEFAULT, i;

    for (i = 0; i < CLASS_QUERY_TRIES && ErrorCode == WSAEFAULT; i++)
    {
        Info = HeapAlloc(WsSockHeap, HEAP_ZERO_MEMORY, Size);
        if (!Info)
            return WSA_NOT_ENOUGH_MEMORY;
        Info->lpServiceClassId = ClassId;
        Needed = Size;
        SetLastError(ERROR_SUCCESS);
        if (Provider->Service.NSPGetServiceClassInfo(&Provider->ProviderId, &Needed, Info) == ERROR_SUCCESS)
        {
            *Result = Info;
            return ERROR_SUCCESS;
        }
        ErrorCode = GetLastError();
        HeapFree(WsSockHeap, 0, Info);
        if (Needed <= Size)
            break;
        Size = Needed;
    }
    return ErrorCode ? ErrorCode : WSATYPE_NOT_FOUND;
}

static
VOID
WsClassOnEntry(IN PWS_CLASS_CONTEXT Context,
               IN PNSCATALOG_ENTRY Entry)
{
    INT ErrorCode = WSAEOPNOTSUPP;
    PNS_PROVIDER Provider;
    BOOL Failed = TRUE;

    if (!Entry->Provider && WsNcLoadProvider(Context->Catalog, Entry) != ERROR_SUCCESS)
        return;
    Provider = Entry->Provider;
    if (!Provider)
        return;

    SetLastError(ERROR_SUCCESS);
    switch (Context->Operation)
    {
    case WsClassInstall:
        if (Provider->Service.NSPInstallServiceClass)
        {
            Failed = Provider->Service.NSPInstallServiceClass(&Provider->ProviderId, Context->Info) != ERROR_SUCCESS;
            ErrorCode = GetLastError();
        }
        break;

    case WsClassRemove:
        if (Provider->Service.NSPRemoveServiceClass)
        {
            Failed = Provider->Service.NSPRemoveServiceClass(&Provider->ProviderId, Context->ClassId) != ERROR_SUCCESS;
            ErrorCode = GetLastError();
        }
        break;

    case WsClassQuery:
        if (Provider->Service.NSPGetServiceClassInfo)
        {
            ErrorCode = WsQueryClass(Provider, Context->ClassId, &Context->Info);
            Failed = ErrorCode != ERROR_SUCCESS;
        }
        break;
    }

    if (!Failed)
        Context->Succeeded = TRUE;
    else if (ErrorCode != ERROR_CALL_NOT_IMPLEMENTED && ErrorCode != WSAEOPNOTSUPP && ErrorCode != ERROR_SUCCESS)
        Context->ErrorCode = ErrorCode;
}

static
BOOL
WSAAPI
WsClassEnumerationProc(IN PVOID Parameter,
                       IN PNSCATALOG_ENTRY Entry)
{
    PWS_CLASS_CONTEXT Context = Parameter;

    if (Entry->Enabled)
        WsClassOnEntry(Context, Entry);
    return Context->Operation != WsClassQuery || !Context->Succeeded;
}

static
INT
WsClassCall(IN OUT PWS_CLASS_CONTEXT Context,
            IN LPGUID ProviderId OPTIONAL)
{
    PNSCATALOG_ENTRY Entry;
    PWSPROCESS Process;
    PWSTHREAD Thread;
    INT ErrorCode;

    if ((ErrorCode = WsApiProlog(&Process, &Thread)) != ERROR_SUCCESS)
        return ErrorCode;

    Context->Catalog = WsProcGetNsCatalog(Process);
    Context->Succeeded = FALSE;
    Context->ErrorCode = WSAEOPNOTSUPP;
    if (ProviderId)
    {
        if (WsNcGetCatalogFromProviderId(Context->Catalog, ProviderId, &Entry) != ERROR_SUCCESS)
            return WSAEINVAL;
        WsClassOnEntry(Context, Entry);
        WsNcEntryDereference(Entry);
    }
    else
    {
        WsNcEnumerateCatalogItems(Context->Catalog, WsClassEnumerationProc, Context);
    }
    return Context->Succeeded ? ERROR_SUCCESS : Context->ErrorCode;
}

static
PVOID
WsClassReserve(IN OUT PDWORD Used,
               IN PVOID Buffer,
               IN DWORD Size,
               IN DWORD Length,
               IN DWORD Alignment)
{
    DWORD Offset = (*Used + Alignment - 1) & ~(Alignment - 1);

    *Used = Offset + Length;
    return *Used <= Size ? (PBYTE)Buffer + Offset : NULL;
}

static
PVOID
WsClassPackString(IN OUT PDWORD Used,
                  IN PVOID Buffer,
                  IN DWORD Size,
                  IN LPCWSTR String,
                  IN BOOLEAN Unicode)
{
    DWORD Length;
    PVOID Target;

    if (!String)
        return NULL;
    if (Unicode)
    {
        Length = ((DWORD)wcslen(String) + 1) * sizeof(WCHAR);
        Target = WsClassReserve(Used, Buffer, Size, Length, sizeof(WCHAR));
        if (Target)
            RtlCopyMemory(Target, String, Length);
    }
    else
    {
        Length = WideCharToMultiByte(CP_ACP, 0, String, -1, NULL, 0, NULL, NULL);
        Target = WsClassReserve(Used, Buffer, Size, Length, sizeof(CHAR));
        if (Target)
            WideCharToMultiByte(CP_ACP, 0, String, -1, Target, Length, NULL, NULL);
    }
    return Target;
}

C_ASSERT(sizeof(WSASERVICECLASSINFOA) == sizeof(WSASERVICECLASSINFOW));
C_ASSERT(sizeof(WSANSCLASSINFOA) == sizeof(WSANSCLASSINFOW));

static
INT
WsClassPack(IN LPWSASERVICECLASSINFOW Info,
            IN LPGUID ClassId,
            IN BOOLEAN Unicode,
            OUT PVOID Buffer,
            IN OUT LPDWORD BufferSize)
{
    LPWSASERVICECLASSINFOW Target = Buffer;
    DWORD Size = *BufferSize, Used = sizeof(*Target), i;
    LPWSANSCLASSINFOW Entries;
    LPWSTR Name;
    LPGUID Id;
    PVOID Value;

    Id = WsClassReserve(&Used, Buffer, Size, sizeof(*Id), sizeof(PVOID));
    Entries = WsClassReserve(&Used, Buffer, Size, Info->dwCount * sizeof(*Entries), sizeof(PVOID));
    for (i = 0; i < Info->dwCount; i++)
    {
        Value = NULL;
        if (Info->lpClassInfos[i].dwValueSize)
        {
            Value = WsClassReserve(&Used, Buffer, Size, Info->lpClassInfos[i].dwValueSize, sizeof(PVOID));
            if (Value)
                RtlCopyMemory(Value, Info->lpClassInfos[i].lpValue, Info->lpClassInfos[i].dwValueSize);
        }
        Name = WsClassPackString(&Used, Buffer, Size, Info->lpClassInfos[i].lpszName, Unicode);
        if (Used <= Size)
        {
            Entries[i] = Info->lpClassInfos[i];
            Entries[i].lpszName = Name;
            Entries[i].lpValue = Value;
        }
    }
    Name = WsClassPackString(&Used, Buffer, Size, Info->lpszServiceClassName, Unicode);
    if (Used > Size)
    {
        *BufferSize = Used;
        return WSAEFAULT;
    }

    *Id = *ClassId;
    Target->lpServiceClassId = Id;
    Target->lpszServiceClassName = Name;
    Target->dwCount = Info->dwCount;
    Target->lpClassInfos = Info->dwCount ? Entries : NULL;
    return ERROR_SUCCESS;
}

static
INT
WsGetClassInfo(IN LPGUID ProviderId,
               IN LPGUID ClassId,
               IN OUT LPDWORD BufferSize,
               OUT PVOID Buffer,
               IN BOOLEAN Unicode)
{
    WS_CLASS_CONTEXT Context;
    INT ErrorCode;

    if (!ProviderId || !ClassId || !BufferSize || !Buffer)
        return WSAEINVAL;

    RtlZeroMemory(&Context, sizeof(Context));
    Context.Operation = WsClassQuery;
    Context.ClassId = ClassId;
    ErrorCode = WsClassCall(&Context, ProviderId);
    if (ErrorCode == ERROR_SUCCESS)
    {
        ErrorCode = WsClassPack(Context.Info, ClassId, Unicode, Buffer, BufferSize);
        HeapFree(WsSockHeap, 0, Context.Info);
    }
    return ErrorCode;
}

/*
 * @implemented
 */
INT
WSAAPI
WSAGetServiceClassInfoA(IN LPGUID lpProviderId,
                        IN LPGUID lpServiceClassId,
                        IN OUT LPDWORD lpdwBufferLength,
                        OUT LPWSASERVICECLASSINFOA lpServiceClassInfo)
{
    DPRINT("WSAGetServiceClassInfoA: %p\n", lpProviderId);
    return WsClassReturn(WsGetClassInfo(lpProviderId, lpServiceClassId, lpdwBufferLength, lpServiceClassInfo, FALSE));
}

/*
 * @implemented
 */
INT
WSAAPI
WSAGetServiceClassInfoW(IN LPGUID lpProviderId,
                        IN LPGUID lpServiceClassId,
                        IN OUT LPDWORD lpdwBufferLength,
                        OUT LPWSASERVICECLASSINFOW lpServiceClassInfo)
{
    DPRINT("WSAGetServiceClassInfoW: %p\n", lpProviderId);
    return WsClassReturn(WsGetClassInfo(lpProviderId, lpServiceClassId, lpdwBufferLength, lpServiceClassInfo, TRUE));
}

static
INT
WsGetClassName(IN LPGUID ClassId,
               OUT PVOID Name,
               IN OUT LPDWORD Length,
               IN BOOLEAN Unicode)
{
    WS_CLASS_CONTEXT Context;
    DWORD Needed;
    INT ErrorCode;

    if (!ClassId)
        return WSA_INVALID_PARAMETER;
    if (!Length)
        return WSAEFAULT;

    RtlZeroMemory(&Context, sizeof(Context));
    Context.Operation = WsClassQuery;
    Context.ClassId = ClassId;
    ErrorCode = WsClassCall(&Context, NULL);
    if (ErrorCode != ERROR_SUCCESS)
        return ErrorCode;

    if (!Context.Info->lpszServiceClassName)
    {
        ErrorCode = WSANO_DATA;
    }
    else
    {
        if (Unicode)
            Needed = (DWORD)wcslen(Context.Info->lpszServiceClassName) + 1;
        else
            Needed = WideCharToMultiByte(CP_ACP, 0, Context.Info->lpszServiceClassName, -1, NULL, 0, NULL, NULL);
        if (!Name || *Length < Needed)
            ErrorCode = WSAEFAULT;
        else if (Unicode)
            RtlCopyMemory(Name, Context.Info->lpszServiceClassName, Needed * sizeof(WCHAR));
        else
            WideCharToMultiByte(CP_ACP, 0, Context.Info->lpszServiceClassName, -1, Name, Needed, NULL, NULL);
        *Length = Needed;
    }
    HeapFree(WsSockHeap, 0, Context.Info);
    return ErrorCode;
}

/*
 * @implemented
 */
INT
WSAAPI
WSAGetServiceClassNameByClassIdA(IN LPGUID lpServiceClassId,
                                 OUT LPSTR lpszServiceClassName,
                                 IN OUT LPDWORD lpdwBufferLength)
{
    DPRINT("WSAGetServiceClassNameByClassIdA: %p\n", lpServiceClassId);
    return WsClassReturn(WsGetClassName(lpServiceClassId, lpszServiceClassName, lpdwBufferLength, FALSE));
}

/*
 * @implemented
 */
INT
WSAAPI
WSAGetServiceClassNameByClassIdW(IN LPGUID lpServiceClassId,
                                 OUT LPWSTR lpszServiceClassName,
                                 IN OUT LPDWORD lpdwBufferLength)
{
    DPRINT("WSAGetServiceClassNameByClassIdW: %p\n", lpServiceClassId);
    return WsClassReturn(WsGetClassName(lpServiceClassId, lpszServiceClassName, lpdwBufferLength, TRUE));
}

static
INT
WsInstallClass(IN LPWSASERVICECLASSINFOW Info)
{
    WS_CLASS_CONTEXT Context;

    RtlZeroMemory(&Context, sizeof(Context));
    Context.Operation = WsClassInstall;
    Context.Info = Info;
    return WsClassCall(&Context, NULL);
}

/*
 * @implemented
 */
INT
WSAAPI
WSAInstallServiceClassA(IN LPWSASERVICECLASSINFOA lpServiceClassInfo)
{
    LPWSANSCLASSINFOW Entries;
    WSASERVICECLASSINFOW Info;
    INT ErrorCode = ERROR_SUCCESS;
    DWORD i;

    DPRINT("WSAInstallServiceClassA: %p\n", lpServiceClassInfo);
    if (!lpServiceClassInfo || !lpServiceClassInfo->lpServiceClassId || !lpServiceClassInfo->lpszServiceClassName ||
        (lpServiceClassInfo->dwCount && !lpServiceClassInfo->lpClassInfos))
        return WsClassReturn(WSAEINVAL);

    Entries = HeapAlloc(WsSockHeap, HEAP_ZERO_MEMORY, ((SIZE_T)lpServiceClassInfo->dwCount + 1) * sizeof(*Entries));
    Info.lpServiceClassId = lpServiceClassInfo->lpServiceClassId;
    Info.lpszServiceClassName = UnicodeDupFromAnsi(lpServiceClassInfo->lpszServiceClassName);
    Info.dwCount = lpServiceClassInfo->dwCount;
    Info.lpClassInfos = Info.dwCount ? Entries : NULL;
    if (!Entries || !Info.lpszServiceClassName)
        ErrorCode = WSA_NOT_ENOUGH_MEMORY;
    for (i = 0; i < Info.dwCount && ErrorCode == ERROR_SUCCESS; i++)
    {
        Entries[i].dwNameSpace = lpServiceClassInfo->lpClassInfos[i].dwNameSpace;
        Entries[i].dwValueType = lpServiceClassInfo->lpClassInfos[i].dwValueType;
        Entries[i].dwValueSize = lpServiceClassInfo->lpClassInfos[i].dwValueSize;
        Entries[i].lpValue = lpServiceClassInfo->lpClassInfos[i].lpValue;
        if (lpServiceClassInfo->lpClassInfos[i].lpszName)
        {
            Entries[i].lpszName = UnicodeDupFromAnsi(lpServiceClassInfo->lpClassInfos[i].lpszName);
            if (!Entries[i].lpszName)
                ErrorCode = WSA_NOT_ENOUGH_MEMORY;
        }
    }
    if (ErrorCode == ERROR_SUCCESS)
        ErrorCode = WsInstallClass(&Info);

    for (i = 0; Entries && i < Info.dwCount; i++)
    {
        if (Entries[i].lpszName)
            HeapFree(WsSockHeap, 0, Entries[i].lpszName);
    }
    if (Entries)
        HeapFree(WsSockHeap, 0, Entries);
    if (Info.lpszServiceClassName)
        HeapFree(WsSockHeap, 0, Info.lpszServiceClassName);
    return WsClassReturn(ErrorCode);
}

/*
 * @implemented
 */
INT
WSAAPI
WSAInstallServiceClassW(IN LPWSASERVICECLASSINFOW lpServiceClassInfo)
{
    DPRINT("WSAInstallServiceClassW: %p\n", lpServiceClassInfo);
    if (!lpServiceClassInfo || !lpServiceClassInfo->lpServiceClassId || !lpServiceClassInfo->lpszServiceClassName ||
        (lpServiceClassInfo->dwCount && !lpServiceClassInfo->lpClassInfos))
        return WsClassReturn(WSAEINVAL);
    return WsClassReturn(WsInstallClass(lpServiceClassInfo));
}

/*
 * @implemented
 */
INT
WSAAPI
WSARemoveServiceClass(IN LPGUID lpServiceClassId)
{
    WS_CLASS_CONTEXT Context;
    INT ErrorCode;

    DPRINT("WSARemoveServiceClass: %p\n", lpServiceClassId);
    if (!lpServiceClassId)
        return WsClassReturn(WSAEINVAL);

    RtlZeroMemory(&Context, sizeof(Context));
    Context.Operation = WsClassRemove;
    Context.ClassId = lpServiceClassId;
    ErrorCode = WsClassCall(&Context, NULL);
    return WsClassReturn(ErrorCode == WSAEOPNOTSUPP ? WSATYPE_NOT_FOUND : ErrorCode);
}
