#pragma once

#define CONST_VTABLE
#define COBJMACROS
#include <windef.h>
#include <winbase.h>
#include <objbase.h>
#include <amsi.h>

typedef struct _PROVIDER_LOG
{
    AMSI_RESULT NextResult;
    HRESULT NextStatus;
    LONG References;
    ULONG Scans;
    WCHAR AppName[32];
    WCHAR ContentName[32];
    ULONG AppNameSize;
    ULONG ContentNameSize;
    ULONGLONG ContentSize;
    PVOID Address;
    HAMSISESSION Session;
    BYTE Data[8];
    ULONG ReadSize;
    ULONG ShortSize;
    HRESULT AppNameStatus;
    HRESULT ContentNameStatus;
    HRESULT ContentSizeStatus;
    HRESULT AddressStatus;
    HRESULT SessionStatus;
    HRESULT ShortStatus;
    HRESULT ReadStatus;
    ULONGLONG ClosedSession;
    ULONG Notifications;
    ULONG NotifyLength;
} PROVIDER_LOG;

typedef PROVIDER_LOG * (WINAPI *PFN_GET_PROVIDER_LOG)(void);
