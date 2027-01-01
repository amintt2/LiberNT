/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Private data, instruction offsets, partial disassembly, shader sets and library reflection
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>

#define COBJMACROS
#include <initguid.h>
#include <d3dcompiler.h>
#include <d3d11shader.h>

#include "linker_libraries.h"

#define CALL(Object, Method, ...) ((Object)->lpVtbl->Method((Object), ##__VA_ARGS__))
#define CALL0(Object, Method) ((Object)->lpVtbl->Method(Object))

static HRESULT (WINAPI *pD3DCompressShaders)(UINT, D3D_SHADER_DATA *, UINT, ID3DBlob **);
static HRESULT (WINAPI *pD3DDecompressShaders)(LPCVOID, SIZE_T, UINT, UINT, UINT *, UINT, ID3DBlob **, UINT *);
static HRESULT (WINAPI *pD3DDisassembleRegion)(LPCVOID, SIZE_T, UINT, LPCSTR, SIZE_T, SIZE_T, SIZE_T *, ID3DBlob **);
static HRESULT (WINAPI *pD3DGetTraceInstructionOffsets)(LPCVOID, SIZE_T, UINT, SIZE_T, SIZE_T, SIZE_T *, SIZE_T *);
static HRESULT (WINAPI *pD3DReflectLibrary)(LPCVOID, SIZE_T, REFIID, LPVOID *);
static HRESULT (WINAPI *pD3DSetBlobPart)(LPCVOID, SIZE_T, D3D_BLOB_PART, UINT, LPCVOID, SIZE_T, ID3DBlob **);

static const char VertexSource[] =
    "cbuffer C : register(b0) { float4 k; }; float4 main(float4 p : POSITION) : SV_Position { return p * k + k.x; }";
static const char PixelSource[] = "float4 main(float4 c : COLOR) : SV_Target { return c * 0.5 + 0.25; }";

static const char BranchSource[] =
    "float4 main(float4 c : COLOR) : SV_Target\n"
    "{\n"
    "    float4 r;\n"
    "    [branch] if (c.x > 0.5) r = c * c.y + 0.25; else r = c - c.z;\n"
    "    return r * c.w;\n"
    "}";

static ID3DBlob *
CompileTestShader(const char *Source, const char *Profile)
{
    ID3DBlob *Code = NULL;
    HRESULT hr;

    hr = D3DCompile(Source, strlen(Source), NULL, NULL, NULL, "main", Profile, 0, 0, &Code, NULL);
    ok(hr == S_OK, "D3DCompile returned %#lx for %s\n", hr, Profile);
    return Code;
}

static BOOL
BlobHasData(ID3DBlob *Blob, const void *Data, SIZE_T Size)
{
    return Blob && ID3D10Blob_GetBufferSize(Blob) == Size && !memcmp(ID3D10Blob_GetBufferPointer(Blob), Data, Size);
}

static void
Test_PrivateData(ID3DBlob *Shader)
{
    static const char First[] = "first", Second[] = "the second text";
    const void *Code = ID3D10Blob_GetBufferPointer(Shader);
    SIZE_T Size = ID3D10Blob_GetBufferSize(Shader);
    ID3DBlob *Changed = NULL, *Again = NULL, *Part = NULL;
    HRESULT hr;

    hr = D3DGetBlobPart(Code, Size, D3D_BLOB_PRIVATE_DATA, 0, &Part);
    ok(FAILED(hr), "a new shader has private data: %#lx\n", hr);

    hr = pD3DSetBlobPart(Code, Size, D3D_BLOB_DEBUG_INFO, 0, First, sizeof(First), &Changed);
    ok(FAILED(hr), "the debug information was set: %#lx\n", hr);
    hr = pD3DSetBlobPart(Code, Size, D3D_BLOB_PRIVATE_DATA, 1, First, sizeof(First), &Changed);
    ok(FAILED(hr), "an unknown flag was accepted: %#lx\n", hr);

    hr = pD3DSetBlobPart(Code, Size, D3D_BLOB_PRIVATE_DATA, 0, First, sizeof(First), &Changed);
    ok(hr == S_OK, "D3DSetBlobPart returned %#lx\n", hr);
    if (FAILED(hr))
        return;
    hr = D3DGetBlobPart(ID3D10Blob_GetBufferPointer(Changed), ID3D10Blob_GetBufferSize(Changed), D3D_BLOB_PRIVATE_DATA, 0, &Part);
    ok(hr == S_OK && BlobHasData(Part, First, sizeof(First)), "the private data is wrong: %#lx\n", hr);
    if (SUCCEEDED(hr))
        ID3D10Blob_Release(Part);

    hr = pD3DSetBlobPart(ID3D10Blob_GetBufferPointer(Changed), ID3D10Blob_GetBufferSize(Changed), D3D_BLOB_PRIVATE_DATA, 0,
                         Second, sizeof(Second), &Again);
    ok(hr == S_OK, "D3DSetBlobPart returned %#lx\n", hr);
    if (SUCCEEDED(hr))
    {
        hr = D3DGetBlobPart(ID3D10Blob_GetBufferPointer(Again), ID3D10Blob_GetBufferSize(Again), D3D_BLOB_PRIVATE_DATA, 0, &Part);
        ok(hr == S_OK && BlobHasData(Part, Second, sizeof(Second)), "the private data was not replaced: %#lx\n", hr);
        if (SUCCEEDED(hr))
            ID3D10Blob_Release(Part);
        ID3D10Blob_Release(Again);
    }
    ID3D10Blob_Release(Changed);
}

static DWORD
CountLines(const char *Text)
{
    DWORD Count = 0;

    while ((Text = strchr(Text, '\n')))
    {
        Count++;
        Text++;
    }
    return Count;
}

static BOOL
LineHasWord(const char *Line, const char *Word)
{
    const char *Found = strstr(Line, Word), *End = strchr(Line, '\n');

    return Found && (!End || Found < End);
}

/* Disassembles executable instructions from First up to End, which is not included, with and without offsets.
   Instruction WordIndex must have Word in its line. Only the presence and the order of the offsets are checked,
   the digits around them are not documented. */
static void
Test_Region(const BYTE *Code, SIZE_T Size, const SIZE_T *Offsets, SIZE_T First, SIZE_T End, SIZE_T WordIndex, const char *Word)
{
    ID3DBlob *Text = NULL, *Plain = NULL;
    const char *Position, *Next, *PlainLine, *LineEnd, *PlainEnd;
    SIZE_T Finish = 0, Index, Line;
    char Number[16];
    HRESULT hr;

    hr = pD3DDisassembleRegion(Code, Size, 0, "// region\n", Offsets[First], End - First, NULL, &Plain);
    ok(hr == S_OK && Plain, "region %Iu to %Iu: %#lx\n", First, End, hr);
    if (hr != S_OK)
        Plain = NULL;
    hr = pD3DDisassembleRegion(Code, Size, D3D_DISASM_ENABLE_INSTRUCTION_OFFSET, "// region\n", Offsets[First],
                               End - First, &Finish, &Text);
    ok(hr == S_OK && Text, "region %Iu to %Iu with offsets: %#lx\n", First, End, hr);
    if (hr != S_OK)
        Text = NULL;

    if (Plain)
    {
        Position = ID3D10Blob_GetBufferPointer(Plain);
        ok(!strncmp(Position, "// region\n", 10), "no comment at the start of %s\n", Position);
        /* The comment, the version and a line for every instruction */
        ok(CountLines(Position) == 2 + End - First, "%lu lines for %Iu instructions in %s\n",
           CountLines(Position), End - First, Position);
        for (Next = Position, Line = 0; Next && Line < 2 + WordIndex - First; Line++)
            Next = (Next = strchr(Next, '\n')) ? Next + 1 : NULL;
        ok(Next && LineHasWord(Next, Word), "no %s in line %Iu of %s\n", Word, Line, Position);
        for (Index = First; Index < End; Index++)
        {
            sprintf(Number, "%08X", (UINT)Offsets[Index]);
            ok(!strstr(Position, Number), "%s is in the text without offsets\n", Number);
        }
    }
    if (Text)
    {
        ok(Finish > Offsets[End - 1] && Finish <= Size, "the region ends at %Iu\n", Finish);
        Position = ID3D10Blob_GetBufferPointer(Text);
        ok(!strncmp(Position, "// region\n", 10), "no comment at the start of %s\n", Position);
        ok(CountLines(Position) == 2 + End - First, "%lu lines for %Iu instructions in %s\n",
           CountLines(Position), End - First, Position);
        for (Index = First; Index < End; Index++)
        {
            sprintf(Number, "%08X", (UINT)Offsets[Index]);
            Next = strstr(Position, Number);
            ok(Next != NULL, "offset %s is not in %s\n", Number, Position);
            if (Next)
            {
                Position = Next + strlen(Number);
                ok(Index != WordIndex || LineHasWord(Position, Word), "no %s in the line of %s: %s\n", Word, Number, Position);
            }
        }
        /* Apart from the offsets both texts are the same. */
        Position = ID3D10Blob_GetBufferPointer(Text);
        PlainLine = Plain ? ID3D10Blob_GetBufferPointer(Plain) : NULL;
        for (Line = 0; PlainLine && (LineEnd = strchr(Position, '\n')) && (PlainEnd = strchr(PlainLine, '\n')); Line++)
        {
            ok(LineEnd - Position >= PlainEnd - PlainLine &&
               !memcmp(LineEnd - (PlainEnd - PlainLine), PlainLine, PlainEnd - PlainLine),
               "line %Iu is %.*s, without offsets %.*s\n", Line, (int)(LineEnd - Position), Position,
               (int)(PlainEnd - PlainLine), PlainLine);
            Position = LineEnd + 1;
            PlainLine = PlainEnd + 1;
        }
        if (First)
        {
            sprintf(Number, "%08X", (UINT)Offsets[First - 1]);
            ok(!strstr(ID3D10Blob_GetBufferPointer(Text), Number), "%s is before the region\n", Number);
        }
        ID3D10Blob_Release(Text);
    }
    if (Plain)
        ID3D10Blob_Release(Plain);
}

/* Regions with a whole block, and regions that start or end inside one */
static void
Test_ConditionalRegions(ID3DBlob *Shader)
{
    const BYTE *Code = ID3D10Blob_GetBufferPointer(Shader);
    SIZE_T Size = ID3D10Blob_GetBufferSize(Shader);
    const SIZE_T Missing = ~(SIZE_T)0;
    SIZE_T Offsets[64], Count = 0, If = Missing, Else = Missing, EndIf = Missing, Index;
    UINT Token;
    HRESULT hr;

    hr = pD3DGetTraceInstructionOffsets(Code, Size, 0, 0, _countof(Offsets), Offsets, &Count);
    ok(hr == S_OK && Count && Count <= _countof(Offsets), "D3DGetTraceInstructionOffsets: %#lx, %Iu\n", hr, Count);
    if (hr != S_OK || Count > _countof(Offsets))
        return;
    for (Index = 0; Index < Count && Offsets[Index] <= Size - sizeof(Token); Index++)
    {
        memcpy(&Token, Code + Offsets[Index], sizeof(Token));
        switch (Token & 0x7ff)
        {
            case 0x1f: If = Index; break;
            case 0x12: Else = Index; break;
            case 0x15: EndIf = Index; break;
        }
    }
    ok(If != Missing && Else != Missing && EndIf != Missing, "no conditional: %Iu, %Iu, %Iu\n", If, Else, EndIf);
    if (If == Missing || Else == Missing || EndIf == Missing)
        return;
    ok(If < Else && Else < EndIf, "the blocks are at %Iu, %Iu, %Iu of %Iu\n", If, Else, EndIf, Count);
    if (If >= Else || Else >= EndIf)
        return;

    Test_Region(Code, Size, Offsets, If, EndIf + 1, EndIf, "endif");
    Test_Region(Code, Size, Offsets, If, If + 1, If, "if");
    Test_Region(Code, Size, Offsets, If, Else, If, "if");
    Test_Region(Code, Size, Offsets, Else, EndIf + 1, Else, "else");
    Test_Region(Code, Size, Offsets, EndIf, EndIf + 1, EndIf, "endif");
    Test_Region(Code, Size, Offsets, EndIf, Count, Count - 1, "ret");
    Test_Region(Code, Size, Offsets, 0, Count, Else, "else");
}

static void
Test_Instructions(ID3DBlob *Shader)
{
    const BYTE *Code = ID3D10Blob_GetBufferPointer(Shader);
    SIZE_T Size = ID3D10Blob_GetBufferSize(Shader);
    SIZE_T Total = 0, Executable = 0, Offsets[64], Finish = 0, Index;
    ID3DBlob *Text = NULL, *Whole = NULL;
    UINT Token;
    HRESULT hr;

    hr = pD3DGetTraceInstructionOffsets(Code, Size, D3D_GET_INST_OFFSETS_INCLUDE_NON_EXECUTABLE, 0, 0, NULL, &Total);
    ok(hr == S_OK && Total, "all instructions: %#lx, %Iu\n", hr, Total);
    hr = pD3DGetTraceInstructionOffsets(Code, Size, 0, 0, 0, NULL, &Executable);
    ok(hr == S_OK && Executable && Executable < Total, "executable instructions: %#lx, %Iu of %Iu\n", hr, Executable, Total);
    if (hr != S_OK || !Executable || Executable > _countof(Offsets))
        return;

    memset(Offsets, 0xff, sizeof(Offsets));
    hr = pD3DGetTraceInstructionOffsets(Code, Size, 0, 0, Executable, Offsets, NULL);
    ok(hr == S_OK, "D3DGetTraceInstructionOffsets returned %#lx\n", hr);
    for (Index = 0; Index < Executable; Index++)
    {
        ok(Offsets[Index] < Size && !(Offsets[Index] % 4), "instruction %Iu is at %Iu\n", Index, Offsets[Index]);
        ok(!Index || Offsets[Index] > Offsets[Index - 1], "instruction %Iu is before the last one\n", Index);
    }
    if (Offsets[Executable - 1] > Size - sizeof(Token))
        return;
    /* 0x3e is ret. */
    memcpy(&Token, Code + Offsets[Executable - 1], sizeof(Token));
    ok((Token & 0x7ff) == 0x3e, "the last instruction is %#x\n", Token & 0x7ff);

    hr = pD3DDisassembleRegion(Code, Size, 0, NULL, Offsets[Executable - 1], 1, &Finish, &Text);
    ok(hr == S_OK && Text, "D3DDisassembleRegion returned %#lx\n", hr);
    if (hr == S_OK)
    {
        ok(Finish == Offsets[Executable - 1] + 4, "the region ends at %Iu, expected %Iu\n", Finish, Offsets[Executable - 1] + 4);
        ok(strstr(ID3D10Blob_GetBufferPointer(Text), "ret") != NULL, "no ret in %s\n", (char *)ID3D10Blob_GetBufferPointer(Text));
        ok(!strstr(ID3D10Blob_GetBufferPointer(Text), "dcl_"), "a declaration in %s\n", (char *)ID3D10Blob_GetBufferPointer(Text));
        ID3D10Blob_Release(Text);
    }
    hr = pD3DDisassembleRegion(Code, Size, 0, NULL, Offsets[0], Executable - 1, &Finish, &Text);
    ok(hr == S_OK && Text, "D3DDisassembleRegion returned %#lx\n", hr);
    if (hr == S_OK)
    {
        ok(Finish == Offsets[Executable - 1], "the region ends at %Iu, expected %Iu\n", Finish, Offsets[Executable - 1]);
        ok(!strstr(ID3D10Blob_GetBufferPointer(Text), "ret"), "the last instruction is in %s\n", (char *)ID3D10Blob_GetBufferPointer(Text));
        hr = D3DDisassemble(Code, Size, 0, NULL, &Whole);
        ok(hr == S_OK, "D3DDisassemble returned %#lx\n", hr);
        if (SUCCEEDED(hr))
        {
            ok(ID3D10Blob_GetBufferSize(Whole) > ID3D10Blob_GetBufferSize(Text), "the region is as long as the shader\n");
            ID3D10Blob_Release(Whole);
        }
        ID3D10Blob_Release(Text);
    }

    if (Executable > 1)
        Test_Region(Code, Size, Offsets, Executable / 2, Executable, Executable - 1, "ret");

    hr = pD3DDisassembleRegion(Code, Size, 0, NULL, Offsets[0] + 1, 1, NULL, &Text);
    ok(FAILED(hr), "a region in the middle of an instruction: %#lx\n", hr);
    hr = pD3DGetTraceInstructionOffsets(VertexSource, sizeof(VertexSource), 0, 0, 0, NULL, &Total);
    ok(FAILED(hr), "offsets of source text: %#lx\n", hr);
}

static void
Test_ShaderSet(ID3DBlob *First, ID3DBlob *Second)
{
    D3D_SHADER_DATA Data[3];
    ID3DBlob *Set = NULL, *Shaders[3] = { NULL };
    UINT Indices[] = { 2, 1 }, Total = 0, Index;
    HRESULT hr;

    for (Index = 0; Index < 3; Index++)
    {
        Data[Index].pBytecode = ID3D10Blob_GetBufferPointer(Index == 1 ? Second : First);
        Data[Index].BytecodeLength = ID3D10Blob_GetBufferSize(Index == 1 ? Second : First);
    }

    hr = pD3DCompressShaders(3, Data, D3D_COMPRESS_SHADER_KEEP_ALL_PARTS, &Set);
    ok(hr == S_OK && Set, "D3DCompressShaders returned %#lx\n", hr);
    if (FAILED(hr))
        return;
    ok(ID3D10Blob_GetBufferSize(Set) < Data[0].BytecodeLength + Data[1].BytecodeLength + Data[2].BytecodeLength,
       "the set has %Iu bytes and is not smaller\n", ID3D10Blob_GetBufferSize(Set));

    hr = pD3DDecompressShaders(ID3D10Blob_GetBufferPointer(Set), ID3D10Blob_GetBufferSize(Set), 3, 0, NULL, 0, Shaders, &Total);
    ok(hr == S_OK && Total == 3, "D3DDecompressShaders returned %#lx, %u shaders\n", hr, Total);
    for (Index = 0; Index < 3 && SUCCEEDED(hr); Index++)
    {
        ok(BlobHasData(Shaders[Index], Data[Index].pBytecode, Data[Index].BytecodeLength), "shader %u differs\n", Index);
        ID3D10Blob_Release(Shaders[Index]);
    }
    hr = pD3DDecompressShaders(ID3D10Blob_GetBufferPointer(Set), ID3D10Blob_GetBufferSize(Set), 1, 1, NULL, 0, Shaders, NULL);
    ok(hr == S_OK && BlobHasData(Shaders[0], Data[1].pBytecode, Data[1].BytecodeLength), "shader 1 alone: %#lx\n", hr);
    if (SUCCEEDED(hr))
        ID3D10Blob_Release(Shaders[0]);
    hr = pD3DDecompressShaders(ID3D10Blob_GetBufferPointer(Set), ID3D10Blob_GetBufferSize(Set), 2, 0, Indices, 0, Shaders, NULL);
    ok(hr == S_OK && BlobHasData(Shaders[1], Data[1].pBytecode, Data[1].BytecodeLength), "shaders by index: %#lx\n", hr);
    if (SUCCEEDED(hr))
    {
        ID3D10Blob_Release(Shaders[0]);
        ID3D10Blob_Release(Shaders[1]);
    }
    hr = pD3DDecompressShaders(Data[0].pBytecode, Data[0].BytecodeLength, 1, 0, NULL, 0, Shaders, NULL);
    ok(FAILED(hr), "a shader was taken for a set: %#lx\n", hr);
    ID3D10Blob_Release(Set);
}

static ID3D11FunctionReflection *
FindFunction(ID3D11LibraryReflection *Library, UINT Count, const char *Name, D3D11_FUNCTION_DESC *Desc)
{
    ID3D11FunctionReflection *Function;
    UINT Index;

    for (Index = 0; Index < Count; Index++)
    {
        Function = CALL(Library, GetFunctionByIndex, Index);
        memset(Desc, 0, sizeof(*Desc));
        if (CALL(Function, GetDesc, Desc) == S_OK && !strcmp(Desc->Name, Name))
            return Function;
    }
    ok(FALSE, "no function %s\n", Name);
    return NULL;
}

static void
Test_Library(void)
{
    ID3D11FunctionReflection *Function;
    ID3D11LibraryReflection *Library = NULL;
    ID3D11ShaderReflectionConstantBuffer *Buffer;
    D3D11_SHADER_INPUT_BIND_DESC Binding;
    D3D11_SHADER_BUFFER_DESC BufferDesc;
    D3D11_PARAMETER_DESC Parameter;
    D3D11_FUNCTION_DESC Desc;
    D3D11_LIBRARY_DESC LibraryDesc = { 0 };
    HRESULT hr;

    hr = pD3DReflectLibrary(Library50, sizeof(Library50), &IID_ID3D11ShaderReflection, (void **)&Library);
    ok(FAILED(hr), "a library gave a shader reflection: %#lx\n", hr);
    hr = pD3DReflectLibrary(VertexShader, sizeof(VertexShader), &IID_ID3D11LibraryReflection, (void **)&Library);
    ok(FAILED(hr), "a shader was taken for a library: %#lx\n", hr);
    hr = pD3DReflectLibrary(Library50, sizeof(Library50), &IID_ID3D11LibraryReflection, (void **)&Library);
    ok(hr == S_OK && Library, "D3DReflectLibrary returned %#lx\n", hr);
    if (FAILED(hr))
        return;

    hr = CALL(Library, GetDesc, &LibraryDesc);
    ok(hr == S_OK && LibraryDesc.FunctionCount > 10, "library: %#lx, %u functions\n", hr, LibraryDesc.FunctionCount);

    Function = FindFunction(Library, LibraryDesc.FunctionCount, "Mul", &Desc);
    if (Function)
    {
        ok(Desc.FunctionParameterCount == 2, "Mul has %d parameters\n", Desc.FunctionParameterCount);
        ok(Desc.HasReturn, "Mul returns nothing\n");
        ok(Desc.ConstantBuffers == 0 && Desc.BoundResources == 0, "Mul uses %u buffers, %u resources\n", Desc.ConstantBuffers, Desc.BoundResources);
        hr = CALL(CALL(Function, GetFunctionParameter, 1), GetDesc, &Parameter);
        ok(hr == S_OK && Parameter.Name && !strcmp(Parameter.Name, "b"), "parameter 1: %#lx, %s\n", hr, hr == S_OK ? Parameter.Name : "");
        ok(Parameter.Type == D3D_SVT_FLOAT && Parameter.Columns == 4 && Parameter.Flags == D3D_PF_IN,
           "parameter 1: type %u, %u columns, flags %#x\n", Parameter.Type, Parameter.Columns, Parameter.Flags);
        hr = CALL(CALL(Function, GetFunctionParameter, D3D_RETURN_PARAMETER_INDEX), GetDesc, &Parameter);
        ok(hr == S_OK && Parameter.Flags == D3D_PF_OUT, "result: %#lx, flags %#x\n", hr, Parameter.Flags);
        hr = CALL(CALL(Function, GetFunctionParameter, 2), GetDesc, &Parameter);
        ok(FAILED(hr), "a third parameter: %#lx\n", hr);
    }
    Function = FindFunction(Library, LibraryDesc.FunctionCount, "Two", &Desc);
    if (Function)
        ok(!Desc.HasReturn && Desc.FunctionParameterCount == 3, "Two: result %d, %d parameters\n", Desc.HasReturn, Desc.FunctionParameterCount);

    Function = FindFunction(Library, LibraryDesc.FunctionCount, "Cst", &Desc);
    if (Function)
    {
        ok(Desc.ConstantBuffers == 1, "Cst uses %u constant buffers\n", Desc.ConstantBuffers);
        Buffer = CALL(Function, GetConstantBufferByName, "CB");
        memset(&BufferDesc, 0, sizeof(BufferDesc));
        hr = CALL(Buffer, GetDesc, &BufferDesc);
        ok(hr == S_OK && BufferDesc.Variables == 3, "CB: %#lx, %u variables\n", hr, BufferDesc.Variables);
        hr = CALL(Function, GetResourceBindingDescByName, "CB", &Binding);
        ok(hr == S_OK && Binding.BindPoint == 1 && Binding.Type == D3D_SIT_CBUFFER, "binding of CB: %#lx\n", hr);
    }
    hr = CALL(CALL(Library, GetFunctionByIndex, LibraryDesc.FunctionCount), GetDesc, &Desc);
    ok(FAILED(hr), "a function after the last one: %#lx\n", hr);
    ok(CALL0(Library, Release) == 0, "the library reflection is still referenced\n");
}

START_TEST(ShaderTools)
{
    HMODULE Module = GetModuleHandleW(L"d3dcompiler_47.dll");
    ID3DBlob *Vertex, *Pixel, *Branch;

    pD3DCompressShaders = (void *)GetProcAddress(Module, "D3DCompressShaders");
    pD3DDecompressShaders = (void *)GetProcAddress(Module, "D3DDecompressShaders");
    pD3DDisassembleRegion = (void *)GetProcAddress(Module, "D3DDisassembleRegion");
    pD3DGetTraceInstructionOffsets = (void *)GetProcAddress(Module, "D3DGetTraceInstructionOffsets");
    pD3DReflectLibrary = (void *)GetProcAddress(Module, "D3DReflectLibrary");
    pD3DSetBlobPart = (void *)GetProcAddress(Module, "D3DSetBlobPart");
    ok(pD3DCompressShaders && pD3DDecompressShaders && pD3DDisassembleRegion && pD3DGetTraceInstructionOffsets &&
       pD3DReflectLibrary && pD3DSetBlobPart, "a function is missing\n");

    Vertex = CompileTestShader(VertexSource, "vs_5_0");
    Pixel = CompileTestShader(PixelSource, "ps_4_0");
    if (Vertex && Pixel)
    {
        Test_PrivateData(Vertex);
        Test_Instructions(Vertex);
        Test_Instructions(Pixel);
        Test_ShaderSet(Vertex, Pixel);
    }
    Branch = CompileTestShader(BranchSource, "ps_4_0");
    if (Branch)
    {
        Test_ConditionalRegions(Branch);
        ID3D10Blob_Release(Branch);
    }
    if (Vertex)
        ID3D10Blob_Release(Vertex);
    if (Pixel)
        ID3D10Blob_Release(Pixel);
    Test_Library();
}
