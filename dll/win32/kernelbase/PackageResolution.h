/*
 * PROJECT:     LiberNT KernelBase
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The package that a dependency is resolved to, for all processes of a user
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

/* User is the user of this process. The caller holds a lock of its own, and no thread impersonates in here */
LONG LockResolutions(_In_ PSID User, _Out_ PHANDLE Lock);
VOID UnlockResolutions(_In_ HANDLE Lock);

/* The records are in a key of the user, so the reader decides which full names can belong to the dependency */
typedef BOOL (*PRESOLUTION_FILTER)(_In_ PCWSTR FullName, _In_ const VOID *Context);
LONG ReadResolution(_In_ PCWSTR Sid, _In_ PCWSTR Id, _In_ PRESOLUTION_FILTER Filter, _In_ const VOID *Context,
                    _Outptr_result_maybenull_ PWSTR *FullName);
LONG WriteResolution(_In_ PCWSTR Sid, _In_ PCWSTR Id, _In_ PCWSTR FullName);
VOID RemoveResolution(_In_ PCWSTR Sid, _In_ PCWSTR Id);
LONG QueryProcesses(_Outptr_ PSYSTEM_PROCESS_INFORMATION *Processes);
