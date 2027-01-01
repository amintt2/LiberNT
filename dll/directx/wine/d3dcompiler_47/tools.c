/*
 * PROJECT:     LiberNT D3D compiler
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Private data, instruction offsets, partial disassembly and sets of compressed shaders
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "d3dcompiler_private.h"
#include "wine/winternl.h"

WINE_DEFAULT_DEBUG_CHANNEL(d3dcompiler);

/* Numbers of the shader model 4 and 5 token format */
#define OPCODE_CUSTOM_DATA              0x35
#define CUSTOM_DATA_TYPE_MASK           0x7800
#define CUSTOM_DATA_IMMEDIATE_CONSTANT_BUFFER (3 << 11)
#define OPCODE_FIRST_SM4_DECLARATION    0x58
#define OPCODE_LAST_SM4_DECLARATION     0x6a
#define OPCODE_HS_DECLARATIONS          0x71
#define OPCODE_HS_JOIN_PHASE            0x74
#define OPCODE_FIRST_SM5_DECLARATION    0x8f
#define OPCODE_LAST_SM5_DECLARATION     0xa2
#define OPCODE_DCL_GS_INSTANCE_COUNT    0xce

/* After the version and the number of tokens */
#define FIRST_INSTRUCTION               2

#define SHADER_SET_MAGIC                MAKE_TAG('L', 'N', 'S', 'C')
#define MAX_SHADER_SET_SIZE             0x40000000

struct shader_set_header
{
    uint32_t magic;
    uint32_t count;
    uint32_t size;
    uint32_t compressed_size;
};

static HRESULT disassembly_error(int result)
{
    return result == VKD3D_ERROR_OUT_OF_MEMORY ? E_OUTOFMEMORY : D3DERR_INVALIDCALL;
}

static HRESULT blob_from_data(const void *data, SIZE_T size, ID3DBlob **blob)
{
    HRESULT hr;

    if (SUCCEEDED(hr = D3DCreateBlob(size, blob)))
        memcpy(ID3D10Blob_GetBufferPointer(*blob), data, size);
    return hr;
}

HRESULT WINAPI D3DSetBlobPart(const void *data, SIZE_T data_size, D3D_BLOB_PART part, UINT flags, const void *part_data,
        SIZE_T part_size, ID3DBlob **blob)
{
    const struct vkd3d_shader_code src = {.code = data, .size = data_size};
    struct vkd3d_shader_dxbc_section_desc *sections;
    struct vkd3d_shader_dxbc_desc desc;
    struct vkd3d_shader_code dst;
    size_t count = 0, i;
    HRESULT hr;

    TRACE("data %p, data_size %Iu, part %s, flags %#x, part_data %p, part_size %Iu, blob %p.\n", data, data_size,
            debug_d3dcompiler_d3d_blob_part(part), flags, part_data, part_size, blob);

    if (!data || data_size < DXBC_HEADER_SIZE || part != D3D_BLOB_PRIVATE_DATA || flags || !part_data
            || part_size > MAX_SHADER_SET_SIZE || !blob)
        return D3DERR_INVALIDCALL;
    if (vkd3d_shader_parse_dxbc(&src, 0, &desc, NULL) < 0)
        return D3DERR_INVALIDCALL;

    if (!(sections = calloc(desc.section_count + 1, sizeof(*sections))))
    {
        vkd3d_shader_free_dxbc(&desc);
        return E_OUTOFMEMORY;
    }
    for (i = 0; i < desc.section_count; ++i)
    {
        if (desc.sections[i].tag != TAG_PRIV)
            sections[count++] = desc.sections[i];
    }
    sections[count].tag = TAG_PRIV;
    sections[count].data.code = part_data;
    sections[count++].data.size = part_size;

    if (vkd3d_shader_serialize_dxbc(count, sections, &dst, NULL) < 0)
        hr = E_OUTOFMEMORY;
    else
    {
        hr = blob_from_data(dst.code, dst.size, blob);
        vkd3d_shader_free_shader_code(&dst);
    }
    free(sections);
    vkd3d_shader_free_dxbc(&desc);

    return hr;
}

struct instruction_reader
{
    struct vkd3d_shader_dxbc_desc desc;
    const struct vkd3d_shader_dxbc_section_desc *section;
    const uint32_t *tokens;
    size_t offset;
    uint32_t position, count;
};

static HRESULT instruction_reader_init(struct instruction_reader *reader, const void *data, SIZE_T data_size)
{
    const struct vkd3d_shader_code src = {.code = data, .size = data_size};
    size_t i;

    if (!data || data_size < DXBC_HEADER_SIZE || vkd3d_shader_parse_dxbc(&src, 0, &reader->desc, NULL) < 0)
        return D3DERR_INVALIDCALL;

    for (i = 0; i < reader->desc.section_count; ++i)
    {
        const struct vkd3d_shader_dxbc_section_desc *section = &reader->desc.sections[i];

        if (section->tag != TAG_SHDR && section->tag != TAG_SHEX)
            continue;
        reader->section = section;
        reader->tokens = section->data.code;
        reader->offset = (const char *)section->data.code - (const char *)data;
        reader->position = FIRST_INSTRUCTION;
        if (section->data.size < 2 * sizeof(uint32_t) || reader->offset % sizeof(uint32_t)
                || (reader->count = reader->tokens[1]) < 2 || reader->count > section->data.size / sizeof(uint32_t))
            break;
        return S_OK;
    }

    vkd3d_shader_free_dxbc(&reader->desc);
    return D3DERR_INVALIDCALL;
}

/* Returns S_FALSE after the last instruction. */
static HRESULT instruction_reader_next(struct instruction_reader *reader, uint32_t *position, BOOL *executable)
{
    uint32_t token, opcode, length;

    if (reader->position == reader->count)
        return S_FALSE;

    token = reader->tokens[reader->position];
    opcode = token & 0x7ff;
    if (opcode == OPCODE_CUSTOM_DATA)
        length = reader->count - reader->position > 1 ? reader->tokens[reader->position + 1] : 0;
    else
        length = (token >> 24) & 0x7f;
    if (!length || length > reader->count - reader->position)
        return D3DERR_INVALIDCALL;

    *position = reader->position;
    *executable = opcode != OPCODE_CUSTOM_DATA
            && !(opcode >= OPCODE_FIRST_SM4_DECLARATION && opcode <= OPCODE_LAST_SM4_DECLARATION)
            && !(opcode >= OPCODE_HS_DECLARATIONS && opcode <= OPCODE_HS_JOIN_PHASE)
            && !(opcode >= OPCODE_FIRST_SM5_DECLARATION && opcode <= OPCODE_LAST_SM5_DECLARATION)
            && opcode != OPCODE_DCL_GS_INSTANCE_COUNT;
    reader->position += length;
    return S_OK;
}

HRESULT WINAPI D3DGetTraceInstructionOffsets(const void *data, SIZE_T data_size, UINT flags, SIZE_T start, SIZE_T count,
        SIZE_T *offsets, SIZE_T *total)
{
    struct instruction_reader reader;
    uint32_t position;
    SIZE_T index = 0;
    BOOL executable;
    HRESULT hr;

    TRACE("data %p, data_size %Iu, flags %#x, start %Iu, count %Iu, offsets %p, total %p.\n", data, data_size, flags,
            start, count, offsets, total);

    if (flags & ~D3D_GET_INST_OFFSETS_INCLUDE_NON_EXECUTABLE)
        return D3DERR_INVALIDCALL;
    if (FAILED(hr = instruction_reader_init(&reader, data, data_size)))
        return hr;

    while ((hr = instruction_reader_next(&reader, &position, &executable)) == S_OK)
    {
        if (!executable && !(flags & D3D_GET_INST_OFFSETS_INCLUDE_NON_EXECUTABLE))
            continue;
        if (offsets && index >= start && index - start < count)
            offsets[index - start] = reader.offset + position * sizeof(uint32_t);
        ++index;
    }
    vkd3d_shader_free_dxbc(&reader.desc);

    if (FAILED(hr))
        return hr;
    if (total)
        *total = index;
    return S_OK;
}

/* The instructions before the token at 'end' */
static HRESULT disassemble_tokens(const struct instruction_reader *reader, uint32_t end, BOOL colour,
        struct vkd3d_shader_code *text)
{
    struct vkd3d_shader_compile_option option =
    {
        .name = VKD3D_SHADER_COMPILE_OPTION_FORMATTING,
        .value = colour ? VKD3D_SHADER_COMPILE_OPTION_FORMATTING_COLOUR : VKD3D_SHADER_COMPILE_OPTION_FORMATTING_NONE,
    };
    struct vkd3d_shader_compile_info info = {.type = VKD3D_SHADER_STRUCTURE_TYPE_COMPILE_INFO};
    struct vkd3d_shader_dxbc_section_desc *sections;
    size_t count = reader->desc.section_count, i;
    struct vkd3d_shader_code dxbc;
    uint32_t *tokens;
    int ret;

    sections = malloc(count * sizeof(*sections));
    tokens = malloc(end * sizeof(*tokens));
    if (!sections || !tokens)
    {
        free(sections);
        free(tokens);
        return E_OUTOFMEMORY;
    }
    tokens[0] = reader->tokens[0];
    tokens[1] = end;
    memcpy(tokens + FIRST_INSTRUCTION, reader->tokens + FIRST_INSTRUCTION, (end - FIRST_INSTRUCTION) * sizeof(*tokens));

    memcpy(sections, reader->desc.sections, count * sizeof(*sections));
    i = reader->section - reader->desc.sections;
    sections[i].data.code = tokens;
    sections[i].data.size = tokens[1] * sizeof(*tokens);
    ret = vkd3d_shader_serialize_dxbc(count, sections, &dxbc, NULL);
    free(sections);
    free(tokens);
    if (ret < 0)
        return disassembly_error(ret);

    info.source = dxbc;
    info.source_type = VKD3D_SHADER_SOURCE_DXBC_TPF;
    info.target_type = VKD3D_SHADER_TARGET_D3D_ASM;
    info.options = &option;
    info.option_count = 1;
    info.log_level = VKD3D_SHADER_LOG_NONE;
    ret = vkd3d_shader_compile(&info, text, NULL);
    vkd3d_shader_free_shader_code(&dxbc);
    return ret < 0 ? disassembly_error(ret) : S_OK;
}

struct text_buffer
{
    char *data;
    size_t size, capacity;
};

static HRESULT text_buffer_append(struct text_buffer *buffer, const char *data, size_t size)
{
    if (size > buffer->capacity - buffer->size)
    {
        size_t capacity = max(buffer->capacity * 2, buffer->size + size);
        char *new_data;

        if (!(new_data = realloc(buffer->data, capacity)))
            return E_OUTOFMEMORY;
        buffer->data = new_data;
        buffer->capacity = capacity;
    }
    if (size)
        memcpy(buffer->data + buffer->size, data, size);
    buffer->size += size;
    return S_OK;
}

/* An instruction is one line of text, an immediate constant buffer has a line more for every four values and one for
   the closing brace. */
static uint32_t instruction_line_count(const struct instruction_reader *reader, uint32_t position, uint32_t length)
{
    if ((reader->tokens[position] & 0x7ff) == OPCODE_CUSTOM_DATA
            && (reader->tokens[position] & CUSTOM_DATA_TYPE_MASK) == CUSTOM_DATA_IMMEDIATE_CONSTANT_BUFFER)
        return (length - 2) / 4 + 2;
    return 1;
}

static const char *skip_lines(const char *text, const char *end, uint32_t count)
{
    while (text && count--)
    {
        if ((text = memchr(text, '\n', end - text)))
            ++text;
    }
    return text;
}

/* The disassembler checks that blocks are complete: a region can start with the end of one. So it gets everything up
   to the end of the region, and the lines before the region are left out. */
static HRESULT disassemble_region(const struct instruction_reader *reader, uint32_t start, uint32_t end, UINT flags,
        const char *comments, ID3DBlob **blob)
{
    struct instruction_reader walk = *reader;
    const char *line, *next, *text_end;
    struct text_buffer buffer = {0};
    struct vkd3d_shader_code text;
    uint32_t position;
    char prefix[16];
    BOOL executable;
    HRESULT hr;

    if (FAILED(hr = disassemble_tokens(reader, end, flags & D3D_DISASM_ENABLE_COLOR_CODE, &text)))
        return hr;
    line = text.code;
    text_end = line + text.size;

    hr = text_buffer_append(&buffer, comments, comments ? strlen(comments) : 0);
    /* The first line is the version of the shader. */
    if (!(next = skip_lines(line, text_end, 1)))
        hr = E_FAIL;
    if (SUCCEEDED(hr))
        hr = text_buffer_append(&buffer, line, next - line);

    walk.position = FIRST_INSTRUCTION;
    while (SUCCEEDED(hr) && walk.position < end)
    {
        if (FAILED(hr = instruction_reader_next(&walk, &position, &executable)))
            break;
        line = next;
        if (!(next = skip_lines(line, text_end, instruction_line_count(reader, position, walk.position - position))))
        {
            ERR("The text ends before the instruction at token %u.\n", position);
            hr = E_FAIL;
            break;
        }
        if (position < start)
            continue;
        if (flags & D3D_DISASM_ENABLE_INSTRUCTION_OFFSET)
        {
            sprintf(prefix, "0x%08X: ", (unsigned int)(reader->offset + position * sizeof(uint32_t)));
            hr = text_buffer_append(&buffer, prefix, strlen(prefix));
        }
        if (SUCCEEDED(hr))
            hr = text_buffer_append(&buffer, line, next - line);
    }
    vkd3d_shader_free_shader_code(&text);

    if (SUCCEEDED(hr))
        hr = text_buffer_append(&buffer, "", 1);
    if (SUCCEEDED(hr))
        hr = blob_from_data(buffer.data, buffer.size, blob);
    free(buffer.data);
    return hr;
}

HRESULT WINAPI D3DDisassembleRegion(const void *data, SIZE_T data_size, UINT flags, const char *comments,
        SIZE_T start_offset, SIZE_T count, SIZE_T *finish_offset, ID3DBlob **disassembly)
{
    uint32_t position, start = 0, end = 0;
    struct instruction_reader reader;
    BOOL executable;
    HRESULT hr;

    TRACE("data %p, data_size %Iu, flags %#x, comments %s, start_offset %Iu, count %Iu, finish_offset %p, disassembly %p.\n",
            data, data_size, flags, debugstr_a(comments), start_offset, count, finish_offset, disassembly);

    if (!disassembly)
        return D3DERR_INVALIDCALL;
    if (flags & ~(D3D_DISASM_ENABLE_COLOR_CODE | D3D_DISASM_ENABLE_INSTRUCTION_OFFSET))
        FIXME("Ignoring flags %#x.\n", flags);
    if (FAILED(hr = instruction_reader_init(&reader, data, data_size)))
        return hr;

    while ((hr = instruction_reader_next(&reader, &position, &executable)) == S_OK)
    {
        if (!start && reader.offset + position * sizeof(uint32_t) == start_offset)
            start = end = position;
        if (start)
        {
            if (!count)
                break;
            --count;
            end = reader.position;
        }
    }
    if (SUCCEEDED(hr))
        hr = start ? disassemble_region(&reader, start, end, flags, comments, disassembly) : D3DERR_INVALIDCALL;
    if (SUCCEEDED(hr) && finish_offset)
        *finish_offset = reader.offset + end * sizeof(uint32_t);
    vkd3d_shader_free_dxbc(&reader.desc);

    return hr;
}

static HRESULT compress_shader_set(uint32_t count, const uint32_t *sizes, UCHAR *src, uint32_t src_size, ID3DBlob **blob)
{
    const USHORT format = COMPRESSION_FORMAT_LZNT1 | COMPRESSION_ENGINE_STANDARD;
    ULONG workspace_size, fragment_size, dst_size, final_size = 0;
    struct shader_set_header *header;
    size_t header_size;
    void *workspace;
    NTSTATUS status;
    HRESULT hr;

    if (RtlGetCompressionWorkSpaceSize(format, &workspace_size, &fragment_size))
        return E_FAIL;

    header_size = sizeof(*header) + count * sizeof(*sizes);
    /* Every chunk of 4096 bytes can grow by its header of two bytes. */
    dst_size = src_size + (src_size / 4096 + 1) * 2 + 16;
    workspace = malloc(workspace_size);
    header = malloc(header_size + dst_size);
    if (!workspace || !header)
    {
        free(workspace);
        free(header);
        return E_OUTOFMEMORY;
    }

    status = RtlCompressBuffer(format, src, src_size, (UCHAR *)header + header_size, dst_size, 4096, &final_size, workspace);
    free(workspace);
    if (status < 0)
        hr = E_FAIL;
    else
    {
        header->magic = SHADER_SET_MAGIC;
        header->count = count;
        header->size = src_size;
        header->compressed_size = final_size;
        memcpy(header + 1, sizes, count * sizeof(*sizes));
        hr = blob_from_data(header, header_size + final_size, blob);
    }
    free(header);
    return hr;
}

/* TODO: the data format of Windows is not documented, so sets that were compressed there are refused */
HRESULT WINAPI D3DCompressShaders(UINT count, D3D_SHADER_DATA *shaders, UINT flags, ID3DBlob **compressed)
{
    ID3DBlob **stripped = NULL;
    uint32_t *sizes = NULL;
    UCHAR *src = NULL;
    size_t size = 0;
    HRESULT hr = S_OK;
    UINT i;

    TRACE("count %u, shaders %p, flags %#x, compressed %p.\n", count, shaders, flags, compressed);

    if (!count || count > MAX_SHADER_SET_SIZE / DXBC_HEADER_SIZE || !shaders || !compressed
            || (flags & ~D3D_COMPRESS_SHADER_KEEP_ALL_PARTS))
        return D3DERR_INVALIDCALL;

    if (!(stripped = calloc(count, sizeof(*stripped))) || !(sizes = calloc(count, sizeof(*sizes))))
        hr = E_OUTOFMEMORY;

    for (i = 0; i < count && SUCCEEDED(hr); ++i)
    {
        if (!shaders[i].pBytecode || !shaders[i].BytecodeLength || shaders[i].BytecodeLength > MAX_SHADER_SET_SIZE)
            hr = D3DERR_INVALIDCALL;
        else if (flags & D3D_COMPRESS_SHADER_KEEP_ALL_PARTS)
            hr = blob_from_data(shaders[i].pBytecode, shaders[i].BytecodeLength, &stripped[i]);
        else
            hr = D3DStripShader(shaders[i].pBytecode, shaders[i].BytecodeLength, D3DCOMPILER_STRIP_DEBUG_INFO, &stripped[i]);
        if (SUCCEEDED(hr))
        {
            sizes[i] = ID3D10Blob_GetBufferSize(stripped[i]);
            if ((size += sizes[i]) > MAX_SHADER_SET_SIZE)
                hr = D3DERR_INVALIDCALL;
        }
    }

    if (SUCCEEDED(hr) && !(src = malloc(size)))
        hr = E_OUTOFMEMORY;
    if (SUCCEEDED(hr))
    {
        for (i = 0, size = 0; i < count; size += sizes[i++])
            memcpy(src + size, ID3D10Blob_GetBufferPointer(stripped[i]), sizes[i]);
        hr = compress_shader_set(count, sizes, src, size, compressed);
    }

    for (i = 0; stripped && i < count; ++i)
    {
        if (stripped[i])
            ID3D10Blob_Release(stripped[i]);
    }
    free(stripped);
    free(sizes);
    free(src);
    return hr;
}

static HRESULT shader_set_check(const struct shader_set_header *header, SIZE_T size)
{
    const uint32_t *sizes = (const uint32_t *)(header + 1);
    uint64_t sum = 0;
    uint32_t i;

    if (size < sizeof(*header) || header->magic != SHADER_SET_MAGIC || header->size > MAX_SHADER_SET_SIZE
            || header->count > (size - sizeof(*header)) / sizeof(*sizes)
            || header->compressed_size != size - sizeof(*header) - header->count * sizeof(*sizes))
        return D3DERR_INVALIDCALL;
    for (i = 0; i < header->count; ++i)
        sum += sizes[i];
    return sum == header->size ? S_OK : D3DERR_INVALIDCALL;
}

HRESULT WINAPI D3DDecompressShaders(const void *data, SIZE_T data_size, UINT count, UINT start, UINT *indices, UINT flags,
        ID3DBlob **shaders, UINT *total)
{
    const struct shader_set_header *header = data;
    const uint32_t *sizes;
    ULONG final_size = 0;
    uint32_t index, j;
    size_t position;
    HRESULT hr;
    UCHAR *dst;
    UINT i;

    TRACE("data %p, data_size %Iu, count %u, start %u, indices %p, flags %#x, shaders %p, total %p.\n", data, data_size,
            count, start, indices, flags, shaders, total);

    if (!data || (ULONG_PTR)data % sizeof(uint32_t) || flags || (count && !shaders))
        return D3DERR_INVALIDCALL;
    if (FAILED(hr = shader_set_check(header, data_size)))
        return hr;
    if (start > header->count || count > header->count - start)
        return D3DERR_INVALIDCALL;
    for (i = 0; i < count; ++i)
    {
        shaders[i] = NULL;
        if (indices && indices[start + i] >= header->count)
            return D3DERR_INVALIDCALL;
    }

    sizes = (const uint32_t *)(header + 1);
    if (!(dst = malloc(max(header->size, 1))))
        return E_OUTOFMEMORY;
    if (RtlDecompressBuffer(COMPRESSION_FORMAT_LZNT1, dst, header->size, (UCHAR *)(sizes + header->count),
            header->compressed_size, &final_size) < 0 || final_size != header->size)
        hr = D3DERR_INVALIDCALL;

    for (i = 0; i < count && SUCCEEDED(hr); ++i)
    {
        index = indices ? indices[start + i] : start + i;
        for (j = 0, position = 0; j < index; ++j)
            position += sizes[j];
        hr = blob_from_data(dst + position, sizes[index], &shaders[i]);
    }
    free(dst);

    if (FAILED(hr))
    {
        for (i = 0; i < count; ++i)
        {
            if (shaders[i])
                ID3D10Blob_Release(shaders[i]);
            shaders[i] = NULL;
        }
    }
    else if (total)
        *total = header->count;
    return hr;
}
