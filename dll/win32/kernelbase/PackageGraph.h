/*
 * PROJECT:     LiberNT KernelBase
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     What other parts of kernelbase need from the package graph of the process
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

BOOL PrependPackageGraph(_Inout_ PWSTR *SearchPath);
LONG GetDynamicPackageInfo(_In_ UINT32 Flags, _Inout_ UINT32 *BufferLength,
                           _Out_writes_bytes_opt_(*BufferLength) BYTE *Buffer, _Out_opt_ UINT32 *Count);
