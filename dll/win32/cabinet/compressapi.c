/*
 * Compression API
 *
 * Copyright 2026 Chris Kadar
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301, USA
 */

#include <string.h>

#include "windef.h"
#include "winbase.h"
#include "winternl.h"
#include "compressapi.h"
#include "zlib.h"
#include "wine/debug.h"
#include "xpress.h"

WINE_DEFAULT_DEBUG_CHANNEL(cabinet);

#define COMPRESSOR_MAGIC    0x504d4f43
#define DECOMPRESSOR_MAGIC  0x504d4344

#define BUFFER_MAGIC        0xc0e5510a
#define MSZIP_BLOCK         32768
#define MSZIP_SIGNATURE     0x4b43
#define XPRESS_RAW_LIMIT    0x40000000

/* Buffer mode: this header, then for every block its compressed size and its data */
struct buffer_header
{
    DWORD magic;
    WORD header_size;
    BYTE checksum;
    BYTE algorithm;
    ULONGLONG uncompressed_size;
    ULONGLONG block_size;
};

C_ASSERT( sizeof(struct buffer_header) == 0x18 );

struct compressor
{
    DWORD magic;
    DWORD algorithm;
    BOOL raw;
    DWORD level;
    PFN_COMPRESS_ALLOCATE alloc;
    PFN_COMPRESS_FREE free;
    void *context;
    XPRESS_WORK *work;
    z_stream stream;
};

static void * CDECL heap_allocate( void *context, SIZE_T size )
{
    return HeapAlloc( GetProcessHeap(), 0, size );
}

static void CDECL heap_free( void *context, void *memory )
{
    HeapFree( GetProcessHeap(), 0, memory );
}

static voidpf zip_alloc( voidpf opaque, uInt items, uInt size )
{
    struct compressor *object = opaque;
    return object->alloc( object->context, (SIZE_T)items * size );
}

static void zip_free( voidpf opaque, voidpf memory )
{
    struct compressor *object = opaque;
    object->free( object->context, memory );
}

static BOOL fail( DWORD error )
{
    SetLastError( error );
    return FALSE;
}

static struct compressor *get_object( const void *handle, DWORD magic )
{
    struct compressor *object = (struct compressor *)handle;

    if (!object || object->magic != magic)
    {
        SetLastError( ERROR_INVALID_HANDLE );
        return NULL;
    }
    return object;
}

static BOOL create_object( DWORD magic, DWORD algorithm, const COMPRESS_ALLOCATION_ROUTINES *routines, void **handle )
{
    PFN_COMPRESS_ALLOCATE alloc = heap_allocate;
    PFN_COMPRESS_FREE free = heap_free;
    struct compressor *object;
    void *context = NULL;
    BOOL ok = FALSE;

    if (!handle) return fail( ERROR_INVALID_PARAMETER );

    switch (algorithm & ~COMPRESS_RAW)
    {
    case COMPRESS_ALGORITHM_MSZIP:
    case COMPRESS_ALGORITHM_XPRESS:
    case COMPRESS_ALGORITHM_XPRESS_HUFF:
        break;
    case COMPRESS_ALGORITHM_LZMS:
        /* TODO: LZMS */
        FIXME( "LZMS is not supported\n" );
        return fail( ERROR_NOT_SUPPORTED );
    default:
        return fail( ERROR_NOT_SUPPORTED );
    }

    if (routines)
    {
        if (!routines->Allocate || !routines->Free) return fail( ERROR_INVALID_PARAMETER );
        alloc = routines->Allocate;
        free = routines->Free;
        context = routines->UserContext;
    }

    if (!(object = alloc( context, sizeof(*object) ))) return fail( ERROR_NOT_ENOUGH_MEMORY );
    memset( object, 0, sizeof(*object) );
    object->magic = magic;
    object->algorithm = algorithm & ~COMPRESS_RAW;
    object->raw = !!(algorithm & COMPRESS_RAW);
    object->alloc = alloc;
    object->free = free;
    object->context = context;

    if (object->algorithm == COMPRESS_ALGORITHM_MSZIP)
    {
        object->stream.zalloc = zip_alloc;
        object->stream.zfree = zip_free;
        object->stream.opaque = object;
        if (magic == COMPRESSOR_MAGIC)
            ok = deflateInit2( &object->stream, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY ) == Z_OK;
        else
            ok = inflateInit2( &object->stream, -15 ) == Z_OK;
    }
    else
    {
        object->work = alloc( context, sizeof(*object->work) );
        ok = object->work != NULL;
    }

    if (!ok)
    {
        free( context, object );
        return fail( ERROR_NOT_ENOUGH_MEMORY );
    }
    *handle = object;
    return TRUE;
}

static void destroy_object( struct compressor *object )
{
    if (object->work) object->free( object->context, object->work );
    else if (object->magic == COMPRESSOR_MAGIC) deflateEnd( &object->stream );
    else inflateEnd( &object->stream );
    object->magic = 0;
    object->free( object->context, object );
}

static SIZE_T block_limit( const struct compressor *object )
{
    if (object->algorithm == COMPRESS_ALGORITHM_MSZIP) return MSZIP_BLOCK;
    return object->raw ? XPRESS_RAW_LIMIT : XPRESS_BLOCK;
}

/* Space that is enough for every input of this size */
static SIZE_T compressed_bound( const struct compressor *object, SIZE_T size )
{
    if (!object->raw)
        return sizeof(struct buffer_header) + size + (size / block_limit( object ) + 1) * sizeof(DWORD);

    switch (object->algorithm)
    {
    case COMPRESS_ALGORITHM_MSZIP:  return sizeof(WORD) + compressBound( size );
    case COMPRESS_ALGORITHM_XPRESS: return XpressBound( size );
    default:                        return XpressHuffBound( size );
    }
}

static BOOL compress_block( struct compressor *object, const BYTE *in, SIZE_T in_size,
                            BYTE *out, SIZE_T out_size, SIZE_T *written )
{
    z_stream *stream = &object->stream;

    switch (object->algorithm)
    {
    case COMPRESS_ALGORITHM_XPRESS:
        return XpressCompress( object->work, object->level, in, in_size, out, out_size, written );
    case COMPRESS_ALGORITHM_XPRESS_HUFF:
        return XpressHuffCompress( object->work, object->level, in, in_size, out, out_size, written );
    }

    if (out_size < sizeof(WORD)) return FALSE;
    out[0] = MSZIP_SIGNATURE & 0xff;
    out[1] = MSZIP_SIGNATURE >> 8;
    if (deflateReset( stream ) != Z_OK) return FALSE;
    stream->next_in = (Bytef *)in;
    stream->avail_in = in_size;
    stream->next_out = out + sizeof(WORD);
    stream->avail_out = min( out_size - sizeof(WORD), 0x7fffffff );
    if (deflate( stream, Z_FINISH ) != Z_STREAM_END) return FALSE;
    *written = stream->next_out - out;
    return TRUE;
}

/* history is the number of bytes in front of the output that a MSZIP block may refer to */
static BOOL decompress_block( struct compressor *object, const BYTE *in, SIZE_T in_size,
                              BYTE *out, SIZE_T out_size, SIZE_T history )
{
    z_stream *stream = &object->stream;
    int ret;

    switch (object->algorithm)
    {
    case COMPRESS_ALGORITHM_XPRESS:
        return XpressDecompress( in, in_size, out, out_size );
    case COMPRESS_ALGORITHM_XPRESS_HUFF:
        return XpressHuffDecompress( object->work, in, in_size, out, out_size );
    }

    if (in_size < sizeof(WORD) || (in[0] | in[1] << 8) != MSZIP_SIGNATURE) return FALSE;
    if (inflateReset( stream ) != Z_OK) return FALSE;
    history = min( history, MSZIP_BLOCK );
    if (history && inflateSetDictionary( stream, out - history, history ) != Z_OK) return FALSE;
    stream->next_in = (Bytef *)in + sizeof(WORD);
    stream->avail_in = min( in_size - sizeof(WORD), 0x7fffffff );
    stream->next_out = out;
    stream->avail_out = out_size;
    ret = inflate( stream, Z_FINISH );
    return ret == Z_STREAM_END && !stream->avail_out;
}

/* INFO_NEEDED: which checksum Windows uses, decompression does not depend on it */
static BYTE header_checksum( const struct buffer_header *header )
{
    const BYTE *data = (const BYTE *)header;
    DWORD skip = FIELD_OFFSET( struct buffer_header, checksum );
    DWORD crc = RtlComputeCrc32( 0, data, skip );

    return (BYTE)RtlComputeCrc32( crc, data + skip + 1, sizeof(*header) - skip - 1 );
}

static BOOL compress_buffer( struct compressor *object, const BYTE *in, SIZE_T in_size,
                             BYTE *out, SIZE_T out_size, SIZE_T *written )
{
    SIZE_T limit = block_limit( object ), pos = sizeof(struct buffer_header), room, size, done;
    struct buffer_header header;

    if (out_size < pos) return FALSE;

    header.magic = BUFFER_MAGIC;
    header.header_size = sizeof(header);
    header.algorithm = object->algorithm;
    header.uncompressed_size = in_size;
    header.block_size = limit;
    header.checksum = header_checksum( &header );
    memcpy( out, &header, sizeof(header) );

    while (in_size)
    {
        size = min( in_size, limit );
        if (out_size - pos < sizeof(DWORD)) return FALSE;
        pos += sizeof(DWORD);
        room = out_size - pos;

        /* A block that does not get smaller is stored */
        if (!compress_block( object, in, size, out + pos, min( room, size - 1 ), &done ))
        {
            if (room < size) return FALSE;
            memcpy( out + pos, in, size );
            done = size;
        }
        *(UNALIGNED DWORD *)(out + pos - sizeof(DWORD)) = done;
        pos += done;
        in += size;
        in_size -= size;
    }
    *written = pos;
    return TRUE;
}

static BOOL decompress_buffer( struct compressor *object, const BYTE *in, SIZE_T in_size,
                               BYTE *out, SIZE_T out_size, SIZE_T *written )
{
    struct buffer_header header;
    SIZE_T total, pos = 0, size;
    DWORD packed;

    if (in_size < sizeof(header)) return fail( ERROR_BAD_COMPRESSION_BUFFER );
    memcpy( &header, in, sizeof(header) );
    if (header.magic != BUFFER_MAGIC || header.header_size != sizeof(header) ||
        header.algorithm != object->algorithm || !header.block_size ||
        header.block_size > XPRESS_RAW_LIMIT || header.uncompressed_size > MAXLONG_PTR)
        return fail( ERROR_BAD_COMPRESSION_BUFFER );

    total = header.uncompressed_size;
    if (written) *written = total;
    if (out_size < total) return fail( ERROR_INSUFFICIENT_BUFFER );
    if (total && !out) return fail( ERROR_INVALID_PARAMETER );

    in += sizeof(header);
    in_size -= sizeof(header);
    while (pos < total)
    {
        size = min( total - pos, (SIZE_T)header.block_size );
        if (in_size < sizeof(DWORD)) return fail( ERROR_BAD_COMPRESSION_BUFFER );
        packed = *(const UNALIGNED DWORD *)in;
        in += sizeof(DWORD);
        in_size -= sizeof(DWORD);
        if (packed > in_size) return fail( ERROR_BAD_COMPRESSION_BUFFER );

        if (packed == size) memcpy( out + pos, in, size );
        else if (!decompress_block( object, in, packed, out + pos, size, pos ))
            return fail( ERROR_BAD_COMPRESSION_BUFFER );
        in += packed;
        in_size -= packed;
        pos += size;
    }
    return TRUE;
}

static BOOL query_information( const struct compressor *object, COMPRESS_INFORMATION_CLASS class, void *info, SIZE_T size )
{
    if (class != COMPRESS_INFORMATION_CLASS_LEVEL || object->magic != COMPRESSOR_MAGIC ||
        object->algorithm == COMPRESS_ALGORITHM_MSZIP)
        return fail( ERROR_UNSUPPORTED_TYPE );
    if (size < sizeof(DWORD)) return fail( ERROR_INSUFFICIENT_BUFFER );
    if (!info) return fail( ERROR_INVALID_PARAMETER );
    *(DWORD *)info = object->level;
    return TRUE;
}

static BOOL set_information( struct compressor *object, COMPRESS_INFORMATION_CLASS class, const void *info, SIZE_T size )
{
    if (class != COMPRESS_INFORMATION_CLASS_LEVEL || object->magic != COMPRESSOR_MAGIC ||
        object->algorithm == COMPRESS_ALGORITHM_MSZIP)
        return fail( ERROR_UNSUPPORTED_TYPE );
    if (!info || size != sizeof(DWORD) || *(const DWORD *)info > 1) return fail( ERROR_INVALID_PARAMETER );
    object->level = *(const DWORD *)info;
    return TRUE;
}

/***********************************************************************
 *		CreateCompressor (CABINET.30)
 */
BOOL WINAPI CreateCompressor( DWORD algorithm, COMPRESS_ALLOCATION_ROUTINES *routines, COMPRESSOR_HANDLE *handle )
{
    TRACE( "%#lx %p %p\n", algorithm, routines, handle );
    return create_object( COMPRESSOR_MAGIC, algorithm, routines, (void **)handle );
}

/***********************************************************************
 *		SetCompressorInformation (CABINET.31)
 */
BOOL WINAPI SetCompressorInformation( COMPRESSOR_HANDLE handle, COMPRESS_INFORMATION_CLASS class,
                                      const VOID *info, SIZE_T size )
{
    struct compressor *object = get_object( handle, COMPRESSOR_MAGIC );
    return object && set_information( object, class, info, size );
}

/***********************************************************************
 *		QueryCompressorInformation (CABINET.32)
 */
BOOL WINAPI QueryCompressorInformation( COMPRESSOR_HANDLE handle, COMPRESS_INFORMATION_CLASS class,
                                        VOID *info, SIZE_T size )
{
    struct compressor *object = get_object( handle, COMPRESSOR_MAGIC );
    return object && query_information( object, class, info, size );
}

/***********************************************************************
 *		Compress (CABINET.33)
 */
BOOL WINAPI Compress( COMPRESSOR_HANDLE handle, const VOID *data, SIZE_T data_size,
                      VOID *buffer, SIZE_T buffer_size, SIZE_T *compressed_data_size )
{
    struct compressor *object = get_object( handle, COMPRESSOR_MAGIC );
    SIZE_T done;
    BOOL ok;

    TRACE( "%p %p %Iu %p %Iu %p\n", handle, data, data_size, buffer, buffer_size, compressed_data_size );

    if (!object) return FALSE;
    if ((!data && data_size) || (!buffer && buffer_size) || data_size > MAXLONG_PTR / 2 ||
        (object->raw && data_size > block_limit( object )))
        return fail( ERROR_INVALID_PARAMETER );

    if (object->raw) ok = compress_block( object, data, data_size, buffer, buffer_size, &done );
    else ok = compress_buffer( object, data, data_size, buffer, buffer_size, &done );

    if (compressed_data_size) *compressed_data_size = ok ? done : compressed_bound( object, data_size );
    if (ok) return TRUE;
    return fail( buffer_size < compressed_bound( object, data_size ) ? ERROR_INSUFFICIENT_BUFFER : ERROR_FUNCTION_FAILED );
}

/***********************************************************************
 *		ResetCompressor (CABINET.34)
 *
 * No state is kept from one call of Compress to the next one.
 */
BOOL WINAPI ResetCompressor( COMPRESSOR_HANDLE handle )
{
    return get_object( handle, COMPRESSOR_MAGIC ) != NULL;
}

/***********************************************************************
 *		CloseCompressor  (CABINET.35)
 */
BOOL WINAPI CloseCompressor( COMPRESSOR_HANDLE handle )
{
    struct compressor *object = get_object( handle, COMPRESSOR_MAGIC );

    if (!object) return FALSE;
    destroy_object( object );
    return TRUE;
}

/***********************************************************************
 *		CreateDecompressor (CABINET.40)
 */
BOOL WINAPI CreateDecompressor( DWORD algorithm, COMPRESS_ALLOCATION_ROUTINES *routines, DECOMPRESSOR_HANDLE *handle )
{
    TRACE( "%#lx %p %p\n", algorithm, routines, handle );
    return create_object( DECOMPRESSOR_MAGIC, algorithm, routines, (void **)handle );
}

/***********************************************************************
 *		SetDecompressorInformation (CABINET.41)
 */
BOOL WINAPI SetDecompressorInformation( DECOMPRESSOR_HANDLE handle, COMPRESS_INFORMATION_CLASS class,
                                        const VOID *info, SIZE_T size )
{
    struct compressor *object = get_object( handle, DECOMPRESSOR_MAGIC );
    return object && set_information( object, class, info, size );
}

/***********************************************************************
 *		QueryDecompressorInformation (CABINET.42)
 */
BOOL WINAPI QueryDecompressorInformation( DECOMPRESSOR_HANDLE handle, COMPRESS_INFORMATION_CLASS class,
                                          VOID *info, SIZE_T size )
{
    struct compressor *object = get_object( handle, DECOMPRESSOR_MAGIC );
    return object && query_information( object, class, info, size );
}

/***********************************************************************
 *		Decompress (CABINET.43)
 */
BOOL WINAPI Decompress( DECOMPRESSOR_HANDLE handle, const VOID *data, SIZE_T data_size,
                        VOID *buffer, SIZE_T buffer_size, SIZE_T *decompressed_data_size)
{
    struct compressor *object = get_object( handle, DECOMPRESSOR_MAGIC );

    TRACE( "%p %p %Iu %p %Iu %p\n", handle, data, data_size, buffer, buffer_size, decompressed_data_size );

    if (!object) return FALSE;
    if (!data_size)
    {
        /* Documented: tells how large the compressed data can become */
        if (decompressed_data_size) *decompressed_data_size = compressed_bound( object, buffer_size );
        return fail( ERROR_INSUFFICIENT_BUFFER );
    }
    if (!data) return fail( ERROR_INVALID_PARAMETER );
    if (!object->raw) return decompress_buffer( object, data, data_size, buffer, buffer_size, decompressed_data_size );

    if ((!buffer && buffer_size) || buffer_size > block_limit( object )) return fail( ERROR_INVALID_PARAMETER );
    if (!decompress_block( object, data, data_size, buffer, buffer_size, 0 ))
        return fail( ERROR_BAD_COMPRESSION_BUFFER );
    if (decompressed_data_size) *decompressed_data_size = buffer_size;
    return TRUE;
}

/***********************************************************************
 *		ResetDecompressor (CABINET.44)
 */
BOOL WINAPI ResetDecompressor( DECOMPRESSOR_HANDLE handle )
{
    return get_object( handle, DECOMPRESSOR_MAGIC ) != NULL;
}

/***********************************************************************
 *		CloseDecompressor  (CABINET.45)
 */
BOOL WINAPI CloseDecompressor( DECOMPRESSOR_HANDLE handle )
{
    struct compressor *object = get_object( handle, DECOMPRESSOR_MAGIC );

    if (!object) return FALSE;
    destroy_object( object );
    return TRUE;
}
