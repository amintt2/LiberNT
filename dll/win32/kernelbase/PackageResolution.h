/*
 * PROJECT:     LiberNT KernelBase
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The package that a dependency is resolved to, for all processes of a user
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

LONG LockResolutions(_In_ PSID User, _In_ PCWSTR Sid, _Out_ PHANDLE Lock);
VOID UnlockResolutions(_In_ HANDLE Lock);
LONG ReadResolution(_In_ PCWSTR Sid, _In_ PCWSTR Id, _Outptr_result_maybenull_ PWSTR *FullName);
LONG WriteResolution(_In_ PCWSTR Sid, _In_ PCWSTR Id, _In_ PCWSTR FullName);
VOID RemoveResolution(_In_ PCWSTR Sid, _In_ PCWSTR Id);
LONG QueryProcesses(_Outptr_ PSYSTEM_PROCESS_INFORMATION *Processes);
