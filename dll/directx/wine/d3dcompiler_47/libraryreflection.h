/*
 * PROJECT:     LiberNT D3D compiler
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     What the reflection of libraries needs from the reflection of shaders
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#ifndef D3DCOMPILER_LIBRARYREFLECTION_H
#define D3DCOMPILER_LIBRARYREFLECTION_H

DEFINE_GUID(IID_ID3D12LibraryReflection, 0x8e349d19, 0x54db, 0x4a56, 0x9d, 0xc9, 0x11, 0x9d, 0x87, 0xbd, 0xb8, 0x04);

HRESULT reflection_create_for_function(const void *data, SIZE_T size, BOOL d3d12, ID3D11ShaderReflection **reflection);
ID3D11ShaderReflectionConstantBuffer *reflection_get_null_constant_buffer(void);
ID3D11ShaderReflectionVariable *reflection_get_null_variable(void);

#endif
