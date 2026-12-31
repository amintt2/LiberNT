/*
 * PROJECT:     LiberNT D3D compiler
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Reflection of shader libraries
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "shaderlink.h"
#include "libraryreflection.h"

struct parameter_reflection
{
    ID3D11FunctionParameterReflection ID3D11FunctionParameterReflection_iface;
    const struct parameter *param;
};

struct function_reflection
{
    ID3D11FunctionReflection ID3D11FunctionReflection_iface;
    const struct library_function *function;
    ID3D11ShaderReflection *shader;
    struct parameter_reflection *params;
};

struct library_reflection
{
    ID3D11LibraryReflection ID3D11LibraryReflection_iface;
    LONG refcount;
    IID iid;
    ID3D11Module *module;
    uint32_t function_count;
    struct function_reflection *functions;
};

static HRESULT STDMETHODCALLTYPE parameter_GetDesc(ID3D11FunctionParameterReflection *iface, D3D11_PARAMETER_DESC *desc)
{
    const struct parameter *param = CONTAINING_RECORD(iface, struct parameter_reflection,
            ID3D11FunctionParameterReflection_iface)->param;

    if (!param || !desc)
        return E_FAIL;
    desc->Name = param->name;
    desc->SemanticName = param->semantic;
    desc->Type = param->type;
    desc->Class = param->class;
    desc->Rows = param->rows;
    desc->Columns = param->columns;
    desc->InterpolationMode = param->interpolation;
    desc->Flags = param->flags;
    desc->FirstInRegister = param->in_reg;
    desc->FirstInComponent = param->in_comp;
    desc->FirstOutRegister = param->out_reg;
    desc->FirstOutComponent = param->out_comp;
    return S_OK;
}

static const struct ID3D11FunctionParameterReflectionVtbl parameter_vtbl =
{
    parameter_GetDesc,
};

static struct parameter_reflection null_parameter = {{&parameter_vtbl}};

static struct function_reflection *function_from_iface(ID3D11FunctionReflection *iface)
{
    return CONTAINING_RECORD(iface, struct function_reflection, ID3D11FunctionReflection_iface);
}

static D3D_FEATURE_LEVEL function_feature_level(const struct library_function *function, UINT version)
{
    if (function->vs_legacy || function->ps_legacy)
        return max(function->vs_legacy, function->ps_legacy) >= 0x300 ? D3D_FEATURE_LEVEL_9_3 : D3D_FEATURE_LEVEL_9_1;
    if (D3D11_SHVER_GET_MAJOR(version) >= 5)
        return D3D_FEATURE_LEVEL_11_0;
    return D3D11_SHVER_GET_MINOR(version) ? D3D_FEATURE_LEVEL_10_1 : D3D_FEATURE_LEVEL_10_0;
}

static HRESULT STDMETHODCALLTYPE function_GetDesc(ID3D11FunctionReflection *iface, D3D11_FUNCTION_DESC *desc)
{
    struct function_reflection *reflection = function_from_iface(iface);
    D3D11_SHADER_DESC shader;
    HRESULT hr;

    if (!reflection->shader || !desc)
        return E_FAIL;
    if (FAILED(hr = reflection->shader->lpVtbl->GetDesc(reflection->shader, &shader)))
        return hr;

    desc->Version = shader.Version;
    desc->Creator = shader.Creator;
    desc->Flags = shader.Flags;
    desc->ConstantBuffers = shader.ConstantBuffers;
    desc->BoundResources = shader.BoundResources;
    desc->InstructionCount = shader.InstructionCount;
    desc->TempRegisterCount = shader.TempRegisterCount;
    desc->TempArrayCount = shader.TempArrayCount;
    desc->DefCount = shader.DefCount;
    desc->DclCount = shader.DclCount;
    desc->TextureNormalInstructions = shader.TextureNormalInstructions;
    desc->TextureLoadInstructions = shader.TextureLoadInstructions;
    desc->TextureCompInstructions = shader.TextureCompInstructions;
    desc->TextureBiasInstructions = shader.TextureBiasInstructions;
    desc->TextureGradientInstructions = shader.TextureGradientInstructions;
    desc->FloatInstructionCount = shader.FloatInstructionCount;
    desc->IntInstructionCount = shader.IntInstructionCount;
    desc->UintInstructionCount = shader.UintInstructionCount;
    desc->StaticFlowControlCount = shader.StaticFlowControlCount;
    desc->DynamicFlowControlCount = shader.DynamicFlowControlCount;
    desc->MacroInstructionCount = shader.MacroInstructionCount;
    desc->ArrayInstructionCount = shader.ArrayInstructionCount;
    desc->MovInstructionCount = reflection->shader->lpVtbl->GetMovInstructionCount(reflection->shader);
    desc->MovcInstructionCount = reflection->shader->lpVtbl->GetMovcInstructionCount(reflection->shader);
    desc->ConversionInstructionCount = reflection->shader->lpVtbl->GetConversionInstructionCount(reflection->shader);
    desc->BitwiseInstructionCount = reflection->shader->lpVtbl->GetBitwiseInstructionCount(reflection->shader);
    desc->MinFeatureLevel = function_feature_level(reflection->function, shader.Version);
    desc->RequiredFeatureFlags = reflection->shader->lpVtbl->GetRequiresFlags(reflection->shader);
    desc->Name = reflection->function->name;
    /* The first parameter of a function is its result. */
    desc->FunctionParameterCount = reflection->function->param_count - 1;
    desc->HasReturn = reflection->function->params[0].type != D3D_SVT_VOID;
    desc->Has10Level9VertexShader = !!reflection->function->vs_legacy;
    desc->Has10Level9PixelShader = !!reflection->function->ps_legacy;
    return S_OK;
}

static ID3D11ShaderReflectionConstantBuffer * STDMETHODCALLTYPE function_GetConstantBufferByIndex(
        ID3D11FunctionReflection *iface, UINT index)
{
    ID3D11ShaderReflection *shader = function_from_iface(iface)->shader;

    return shader ? shader->lpVtbl->GetConstantBufferByIndex(shader, index) : reflection_get_null_constant_buffer();
}

static ID3D11ShaderReflectionConstantBuffer * STDMETHODCALLTYPE function_GetConstantBufferByName(
        ID3D11FunctionReflection *iface, const char *name)
{
    ID3D11ShaderReflection *shader = function_from_iface(iface)->shader;

    return shader ? shader->lpVtbl->GetConstantBufferByName(shader, name) : reflection_get_null_constant_buffer();
}

static HRESULT STDMETHODCALLTYPE function_GetResourceBindingDesc(ID3D11FunctionReflection *iface, UINT index,
        D3D11_SHADER_INPUT_BIND_DESC *desc)
{
    ID3D11ShaderReflection *shader = function_from_iface(iface)->shader;

    return shader ? shader->lpVtbl->GetResourceBindingDesc(shader, index, desc) : E_FAIL;
}

static ID3D11ShaderReflectionVariable * STDMETHODCALLTYPE function_GetVariableByName(ID3D11FunctionReflection *iface,
        const char *name)
{
    ID3D11ShaderReflection *shader = function_from_iface(iface)->shader;

    return shader ? shader->lpVtbl->GetVariableByName(shader, name) : reflection_get_null_variable();
}

static HRESULT STDMETHODCALLTYPE function_GetResourceBindingDescByName(ID3D11FunctionReflection *iface, const char *name,
        D3D11_SHADER_INPUT_BIND_DESC *desc)
{
    ID3D11ShaderReflection *shader = function_from_iface(iface)->shader;

    return shader ? shader->lpVtbl->GetResourceBindingDescByName(shader, name, desc) : E_FAIL;
}

static ID3D11FunctionParameterReflection * STDMETHODCALLTYPE function_GetFunctionParameter(ID3D11FunctionReflection *iface,
        INT index)
{
    struct function_reflection *reflection = function_from_iface(iface);

    if (!reflection->function || index < D3D_RETURN_PARAMETER_INDEX
            || (uint32_t)(index + 1) >= reflection->function->param_count)
        return &null_parameter.ID3D11FunctionParameterReflection_iface;
    return &reflection->params[index + 1].ID3D11FunctionParameterReflection_iface;
}

static const struct ID3D11FunctionReflectionVtbl function_vtbl =
{
    function_GetDesc,
    function_GetConstantBufferByIndex,
    function_GetConstantBufferByName,
    function_GetResourceBindingDesc,
    function_GetVariableByName,
    function_GetResourceBindingDescByName,
    function_GetFunctionParameter,
};

static struct function_reflection null_function = {{&function_vtbl}};

static struct library_reflection *library_from_iface(ID3D11LibraryReflection *iface)
{
    return CONTAINING_RECORD(iface, struct library_reflection, ID3D11LibraryReflection_iface);
}

static HRESULT STDMETHODCALLTYPE library_QueryInterface(ID3D11LibraryReflection *iface, REFIID iid, void **out)
{
    if (!out)
        return E_INVALIDARG;
    *out = NULL;
    if (!IsEqualGUID(iid, &library_from_iface(iface)->iid) && !IsEqualGUID(iid, &IID_IUnknown))
        return E_NOINTERFACE;
    COM_ADDREF(iface);
    *out = iface;
    return S_OK;
}

static ULONG STDMETHODCALLTYPE library_AddRef(ID3D11LibraryReflection *iface)
{
    return InterlockedIncrement(&library_from_iface(iface)->refcount);
}

static ULONG STDMETHODCALLTYPE library_Release(ID3D11LibraryReflection *iface)
{
    struct library_reflection *library = library_from_iface(iface);
    ULONG refcount = InterlockedDecrement(&library->refcount);
    uint32_t i;

    if (!refcount)
    {
        for (i = 0; library->functions && i < library->function_count; ++i)
        {
            if (library->functions[i].shader)
                COM_RELEASE(library->functions[i].shader);
            free(library->functions[i].params);
        }
        free(library->functions);
        if (library->module)
            COM_RELEASE(library->module);
        free(library);
    }
    return refcount;
}

static HRESULT STDMETHODCALLTYPE library_GetDesc(ID3D11LibraryReflection *iface, D3D11_LIBRARY_DESC *desc)
{
    struct library_reflection *library = library_from_iface(iface);
    D3D11_SHADER_DESC shader;

    if (!desc)
        return E_FAIL;
    desc->Creator = NULL;
    desc->Flags = 0;
    desc->FunctionCount = library->function_count;
    if (library->function_count && SUCCEEDED(library->functions[0].shader->lpVtbl->GetDesc(library->functions[0].shader, &shader)))
    {
        desc->Creator = shader.Creator;
        desc->Flags = shader.Flags;
    }
    return S_OK;
}

static ID3D11FunctionReflection * STDMETHODCALLTYPE library_GetFunctionByIndex(ID3D11LibraryReflection *iface, INT index)
{
    struct library_reflection *library = library_from_iface(iface);

    if (index < 0 || (uint32_t)index >= library->function_count)
        return &null_function.ID3D11FunctionReflection_iface;
    return &library->functions[index].ID3D11FunctionReflection_iface;
}

static const struct ID3D11LibraryReflectionVtbl library_vtbl =
{
    library_QueryInterface,
    library_AddRef,
    library_Release,
    library_GetDesc,
    library_GetFunctionByIndex,
};

static HRESULT library_init(struct library_reflection *library, const void *data, SIZE_T size, bool d3d12)
{
    const struct library_module *module;
    struct function_reflection *reflection;
    HRESULT hr;
    uint32_t i, j;

    if (FAILED(hr = D3DLoadModule(data, size, &library->module)))
        return hr;
    module = module_from_iface(library->module);
    if (module->function_count && !(library->functions = calloc(module->function_count, sizeof(*library->functions))))
        return E_OUTOFMEMORY;
    library->function_count = module->function_count;

    for (i = 0; i < module->function_count; ++i)
    {
        reflection = &library->functions[i];
        reflection->ID3D11FunctionReflection_iface.lpVtbl = &function_vtbl;
        reflection->function = &module->functions[i];
        if (!(reflection->params = calloc(reflection->function->param_count, sizeof(*reflection->params))))
            return E_OUTOFMEMORY;
        for (j = 0; j < reflection->function->param_count; ++j)
        {
            reflection->params[j].ID3D11FunctionParameterReflection_iface.lpVtbl = &parameter_vtbl;
            reflection->params[j].param = &reflection->function->params[j];
        }
        if (FAILED(hr = reflection_create_for_function(reflection->function->dxbc.code, reflection->function->dxbc.size,
                d3d12, &reflection->shader)))
            return hr;
    }
    return S_OK;
}

HRESULT WINAPI D3DReflectLibrary(const void *data, SIZE_T size, REFIID iid, void **out)
{
    bool d3d12 = IsEqualGUID(iid, &IID_ID3D12LibraryReflection);
    struct library_reflection *library;
    HRESULT hr;

    if (!data || !size || !out)
        return E_INVALIDARG;
    *out = NULL;
    if (!d3d12 && !IsEqualGUID(iid, &IID_ID3D11LibraryReflection))
        return E_INVALIDARG;

    if (!(library = calloc(1, sizeof(*library))))
        return E_OUTOFMEMORY;
    library->ID3D11LibraryReflection_iface.lpVtbl = &library_vtbl;
    library->refcount = 1;
    library->iid = *iid;
    if (FAILED(hr = library_init(library, data, size, d3d12)))
    {
        COM_RELEASE(&library->ID3D11LibraryReflection_iface);
        return hr;
    }
    *out = &library->ID3D11LibraryReflection_iface;
    return S_OK;
}
