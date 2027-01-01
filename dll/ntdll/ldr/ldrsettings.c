/*
 * PROJECT:     LiberNT NT User-Mode Library
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Settings that the manifest of the program gives to the process
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <ntdll.h>
#include <ldrstart.h>

#define NDEBUG
#include <debug.h>

VOID NTAPI RtlpApplyManifestCodePage(PPEB Peb);

/* The program and the administrator both have to allow long paths */
static
VOID
LdrpInitializeLongPaths(
    _Inout_ PPEB Peb)
{
    static const WCHAR Namespace[] = L"http://schemas.microsoft.com/SMI/2016/WindowsSettings";
    UNICODE_STRING KeyName =
        RTL_CONSTANT_STRING(L"\\Registry\\Machine\\System\\CurrentControlSet\\Control\\FileSystem");
    UNICODE_STRING ValueName = RTL_CONSTANT_STRING(L"LongPathsEnabled");
    KEY_VALUE_PARTIAL_INFORMATION Value;
    OBJECT_ATTRIBUTES Attributes;
    WCHAR Setting[16];
    NTSTATUS Status;
    ULONG Length;
    HANDLE Key;

    C_ASSERT(sizeof(Value) >= FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + sizeof(ULONG));
    ASSERT(!Peb->IsLongPathAwareProcess);

    /* The size leaves out the terminating null */
    Status = RtlQueryActivationContextApplicationSettings(0, NULL, Namespace, L"longPathAware", Setting,
                                                          RTL_NUMBER_OF(Setting) - 1, NULL);
    if (!NT_SUCCESS(Status) || _wcsicmp(Setting, L"true") != 0)
        return;

    InitializeObjectAttributes(&Attributes, &KeyName, OBJ_CASE_INSENSITIVE, NULL, NULL);
    if (!NT_SUCCESS(NtOpenKey(&Key, KEY_QUERY_VALUE, &Attributes)))
        return;
    Status = NtQueryValueKey(Key, &ValueName, KeyValuePartialInformation, &Value, sizeof(Value), &Length);
    NtClose(Key);
    if (NT_SUCCESS(Status) && Value.Type == REG_DWORD && Value.DataLength == sizeof(ULONG))
        Peb->IsLongPathAwareProcess = *(PULONG)Value.Data == 1;
}

VOID
LdrpApplyManifestSettings(
    _Inout_ PPEB Peb)
{
    LdrpInitializeLongPaths(Peb);
    RtlpApplyManifestCodePage(Peb);
}
