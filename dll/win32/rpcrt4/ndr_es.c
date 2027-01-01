/*
 * NDR Serialization Services
 *
 * Copyright (c) 2007 Robert Shearman for CodeWeavers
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

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

#include "windef.h"
#include "winbase.h"
#include "winerror.h"
#include "rpc.h"
#include "midles.h"
#include "ndrtypes.h"

#include "ndr_misc.h"
#include "ndr_stubless.h"

#include "wine/debug.h"
#ifdef __LIBERNT__
#include "wine/exception.h"
#endif

WINE_DEFAULT_DEBUG_CHANNEL(ole);

#ifdef __LIBERNT__
/* Programs know MIDL_ES_MESSAGE, so what only this file needs comes after it. */
struct mes_handle
{
    MIDL_ES_MESSAGE message;
    /* The output in *pDynBuffer, if there is any, came from the allocator that belongs to this function. */
    void (__RPC_API *free_output)(void *);
    /* The buffer that replaces the output once it has all the data, and its function */
    unsigned char *next_output;
    void (__RPC_API *free_next_output)(void *);
};

static MIDL_ES_MESSAGE *alloc_MIDL_ES_MESSAGE(void)
{
    struct mes_handle *handle = calloc(1, sizeof(*handle));

    return handle ? &handle->message : NULL;
}

/* An encoding that raised an exception leaves its buffer behind. */
static void discard_next_output(MIDL_ES_MESSAGE *pEsMsg)
{
    struct mes_handle *handle = CONTAINING_RECORD(pEsMsg, struct mes_handle, message);
    unsigned char *buffer = handle->next_output;

    handle->next_output = NULL;
    if (buffer) handle->free_next_output(buffer);
}
#endif

static inline void init_MIDL_ES_MESSAGE(MIDL_ES_MESSAGE *pEsMsg)
{
#ifdef __LIBERNT__
    /* The output so far belongs to the program. */
    discard_next_output(pEsMsg);
    memset(CONTAINING_RECORD(pEsMsg, struct mes_handle, message), 0, sizeof(struct mes_handle));
#else
    memset(pEsMsg, 0, sizeof(*pEsMsg));
#endif
    /* even if we are unmarshalling, as we don't want pointers to be pointed
     * to buffer memory */
    pEsMsg->StubMsg.IsClient = TRUE;
    pEsMsg->MesVersion = 1;
}

/***********************************************************************
 *            MesEncodeIncrementalHandleCreate [RPCRT4.@]
 */
RPC_STATUS WINAPI MesEncodeIncrementalHandleCreate(
    void *UserState, MIDL_ES_ALLOC AllocFn, MIDL_ES_WRITE WriteFn,
    handle_t *pHandle)
{
    MIDL_ES_MESSAGE *pEsMsg;

    TRACE("(%p, %p, %p, %p)\n", UserState, AllocFn, WriteFn, pHandle);

#ifdef __LIBERNT__
    pEsMsg = alloc_MIDL_ES_MESSAGE();
#else
    pEsMsg = malloc(sizeof(*pEsMsg));
#endif
    if (!pEsMsg)
        return RPC_S_OUT_OF_MEMORY;

    init_MIDL_ES_MESSAGE(pEsMsg);

    pEsMsg->Operation = MES_ENCODE;
    pEsMsg->UserState = UserState;
    pEsMsg->HandleStyle = MES_INCREMENTAL_HANDLE;
    pEsMsg->Alloc = AllocFn;
    pEsMsg->Write = WriteFn;

    *pHandle = (handle_t)pEsMsg;

    return RPC_S_OK;
}

/***********************************************************************
 *            MesDecodeIncrementalHandleCreate [RPCRT4.@]
 */
RPC_STATUS WINAPI MesDecodeIncrementalHandleCreate(
    void *UserState, MIDL_ES_READ ReadFn, handle_t *pHandle)
{
    MIDL_ES_MESSAGE *pEsMsg;

    TRACE("(%p, %p, %p)\n", UserState, ReadFn, pHandle);

#ifdef __LIBERNT__
    pEsMsg = alloc_MIDL_ES_MESSAGE();
#else
    pEsMsg = malloc(sizeof(*pEsMsg));
#endif
    if (!pEsMsg)
        return RPC_S_OUT_OF_MEMORY;

    init_MIDL_ES_MESSAGE(pEsMsg);

    pEsMsg->Operation = MES_DECODE;
    pEsMsg->UserState = UserState;
    pEsMsg->HandleStyle = MES_INCREMENTAL_HANDLE;
    pEsMsg->Read = ReadFn;

    *pHandle = (handle_t)pEsMsg;

    return RPC_S_OK;
}

/***********************************************************************
 *            MesIncrementalHandleReset [RPCRT4.@]
 */
RPC_STATUS WINAPI MesIncrementalHandleReset(
    handle_t Handle, void *UserState, MIDL_ES_ALLOC AllocFn,
    MIDL_ES_WRITE WriteFn, MIDL_ES_READ ReadFn, MIDL_ES_CODE Operation)
{
    MIDL_ES_MESSAGE *pEsMsg = Handle;

    TRACE("(%p, %p, %p, %p, %p, %d)\n", Handle, UserState, AllocFn,
        WriteFn, ReadFn, Operation);

    init_MIDL_ES_MESSAGE(pEsMsg);

    pEsMsg->Operation = Operation;
    pEsMsg->UserState = UserState;
    pEsMsg->HandleStyle = MES_INCREMENTAL_HANDLE;
    pEsMsg->Alloc = AllocFn;
    pEsMsg->Write = WriteFn;
    pEsMsg->Read = ReadFn;

    return RPC_S_OK;
}

/***********************************************************************
 *            MesBufferHandleReset [RPCRT4.@]
 */
RPC_STATUS WINAPI MesBufferHandleReset(handle_t Handle, ULONG HandleStyle,
    MIDL_ES_CODE Operation, char **Buffer, ULONG BufferSize, ULONG *EncodedSize)
{
    MIDL_ES_MESSAGE *pEsMsg = (MIDL_ES_MESSAGE *)Handle;

    TRACE("(%p, %lu, %d, %p, %lu, %p)\n", Handle, HandleStyle, Operation, Buffer,
        BufferSize, EncodedSize);

    if (!Handle || !Buffer || !EncodedSize)
        return RPC_S_INVALID_ARG;

    if (Operation != MES_ENCODE && Operation != MES_DECODE && Operation != MES_ENCODE_NDR64)
        return RPC_S_INVALID_ARG;

    if (HandleStyle != MES_FIXED_BUFFER_HANDLE && HandleStyle != MES_DYNAMIC_BUFFER_HANDLE)
        return RPC_S_INVALID_ARG;

    init_MIDL_ES_MESSAGE(pEsMsg);

    pEsMsg->Operation = Operation;
    pEsMsg->HandleStyle = HandleStyle;
    if (HandleStyle == MES_FIXED_BUFFER_HANDLE)
        pEsMsg->Buffer = (unsigned char*)*Buffer;
    else
        pEsMsg->pDynBuffer = (unsigned char**)Buffer;
    pEsMsg->BufferSize = BufferSize;
    pEsMsg->pEncodedSize = EncodedSize;

    return RPC_S_OK;
}

/***********************************************************************
 *            MesHandleFree [RPCRT4.@]
 */
RPC_STATUS WINAPI MesHandleFree(handle_t Handle)
{
    TRACE("(%p)\n", Handle);
#ifdef __LIBERNT__
    if (Handle) discard_next_output(Handle);
#endif
    free(Handle);
    return RPC_S_OK;
}

static RPC_STATUS validate_mes_buffer_pointer(const char *Buffer)
{
    if (!Buffer)
        return RPC_S_INVALID_ARG;

    if (((ULONG_PTR)Buffer & 7) != 0)
        return RPC_X_INVALID_BUFFER;

    return RPC_S_OK;
}

/***********************************************************************
 *            MesEncodeFixedBufferHandleCreate [RPCRT4.@]
 */
RPC_STATUS RPC_ENTRY MesEncodeFixedBufferHandleCreate(
    char *Buffer, ULONG BufferSize, ULONG *pEncodedSize, handle_t *pHandle)
{
    MIDL_ES_MESSAGE *pEsMsg;
    RPC_STATUS status;

    TRACE("(%p, %ld, %p, %p)\n", Buffer, BufferSize, pEncodedSize, pHandle);

    if ((status = validate_mes_buffer_pointer(Buffer)))
        return status;

    if (!pEncodedSize)
        return RPC_S_INVALID_ARG;

#ifdef __LIBERNT__
    if (!BufferSize)
        return RPC_S_INVALID_ARG;
#else
    /* FIXME: check BufferSize too */
#endif

#ifdef __LIBERNT__
    pEsMsg = alloc_MIDL_ES_MESSAGE();
#else
    pEsMsg = malloc(sizeof(*pEsMsg));
#endif
    if (!pEsMsg)
        return RPC_S_OUT_OF_MEMORY;

    init_MIDL_ES_MESSAGE(pEsMsg);

    pEsMsg->Operation = MES_ENCODE;
    pEsMsg->HandleStyle = MES_FIXED_BUFFER_HANDLE;
    pEsMsg->Buffer = (unsigned char *)Buffer;
    pEsMsg->BufferSize = BufferSize;
    pEsMsg->pEncodedSize = pEncodedSize;

    *pHandle = (handle_t)pEsMsg;

    return RPC_S_OK;
}

/***********************************************************************
 *            MesEncodeDynBufferHandleCreate [RPCRT4.@]
 */
RPC_STATUS RPC_ENTRY MesEncodeDynBufferHandleCreate(char **Buffer,
        ULONG *pEncodedSize, handle_t *pHandle)
{
    MIDL_ES_MESSAGE *pEsMsg;

    TRACE("(%p, %p, %p)\n", Buffer, pEncodedSize, pHandle);

    if (!pEncodedSize)
        return RPC_S_INVALID_ARG;

#ifdef __LIBERNT__
    pEsMsg = alloc_MIDL_ES_MESSAGE();
#else
    pEsMsg = malloc(sizeof(*pEsMsg));
#endif
    if (!pEsMsg)
        return RPC_S_OUT_OF_MEMORY;

    init_MIDL_ES_MESSAGE(pEsMsg);

    pEsMsg->Operation = MES_ENCODE;
    pEsMsg->HandleStyle = MES_DYNAMIC_BUFFER_HANDLE;
    pEsMsg->pDynBuffer = (unsigned char **)Buffer;
    pEsMsg->pEncodedSize = pEncodedSize;

    *pHandle = (handle_t)pEsMsg;

    return RPC_S_OK;
}

/***********************************************************************
 *            MesDecodeBufferHandleCreate [RPCRT4.@]
 */
RPC_STATUS RPC_ENTRY MesDecodeBufferHandleCreate(
    char *Buffer, ULONG BufferSize, handle_t *pHandle)
{
    MIDL_ES_MESSAGE *pEsMsg;
    RPC_STATUS status;

    TRACE("(%p, %ld, %p)\n", Buffer, BufferSize, pHandle);

    if ((status = validate_mes_buffer_pointer(Buffer)))
        return status;

#ifdef __LIBERNT__
    pEsMsg = alloc_MIDL_ES_MESSAGE();
#else
    pEsMsg = malloc(sizeof(*pEsMsg));
#endif
    if (!pEsMsg)
        return RPC_S_OUT_OF_MEMORY;

    init_MIDL_ES_MESSAGE(pEsMsg);

    pEsMsg->Operation = MES_DECODE;
    pEsMsg->HandleStyle = MES_FIXED_BUFFER_HANDLE;
    pEsMsg->Buffer = (unsigned char *)Buffer;
    pEsMsg->BufferSize = BufferSize;

    *pHandle = (handle_t)pEsMsg;

    return RPC_S_OK;
}

#ifndef __LIBERNT__ /* see mes_proc_encode_decode() */
static void es_data_alloc(MIDL_ES_MESSAGE *pEsMsg, ULONG size)
{
    if (pEsMsg->HandleStyle == MES_INCREMENTAL_HANDLE)
    {
        unsigned int tmpsize = size;
        TRACE("%ld with incremental handle\n", size);
        pEsMsg->Alloc(pEsMsg->UserState, (char **)&pEsMsg->StubMsg.Buffer, &tmpsize);
        if (tmpsize < size)
        {
            ERR("not enough bytes allocated - requested %ld, got %d\n", size, tmpsize);
            RpcRaiseException(RPC_S_OUT_OF_MEMORY);
        }
    }
    else if (pEsMsg->HandleStyle == MES_FIXED_BUFFER_HANDLE)
    {
        TRACE("%ld with fixed buffer handle\n", size);
        pEsMsg->StubMsg.Buffer = pEsMsg->Buffer;
    }
    pEsMsg->StubMsg.RpcMsg->Buffer = pEsMsg->StubMsg.BufferStart = pEsMsg->StubMsg.Buffer;
}

static void es_data_read(MIDL_ES_MESSAGE *pEsMsg, ULONG size)
{
    if (pEsMsg->HandleStyle == MES_INCREMENTAL_HANDLE)
    {
        unsigned int tmpsize = size;
        TRACE("%ld from incremental handle\n", size);
        pEsMsg->Read(pEsMsg->UserState, (char **)&pEsMsg->StubMsg.Buffer, &tmpsize);
        if (tmpsize < size)
        {
            ERR("not enough bytes read - requested %ld, got %d\n", size, tmpsize);
            RpcRaiseException(RPC_S_OUT_OF_MEMORY);
        }
    }
    else
    {
        TRACE("%ld from fixed or dynamic buffer handle\n", size);
        /* FIXME: validate BufferSize? */
        pEsMsg->StubMsg.Buffer = pEsMsg->Buffer;
        pEsMsg->Buffer += size;
        pEsMsg->BufferSize -= size;
    }
    pEsMsg->StubMsg.BufferLength = size;
    pEsMsg->StubMsg.RpcMsg->Buffer = pEsMsg->StubMsg.BufferStart = pEsMsg->StubMsg.Buffer;
    pEsMsg->StubMsg.BufferEnd = pEsMsg->StubMsg.Buffer + size;
}

static void es_data_write(MIDL_ES_MESSAGE *pEsMsg, ULONG size)
{
    if (pEsMsg->HandleStyle == MES_INCREMENTAL_HANDLE)
    {
        TRACE("%ld to incremental handle\n", size);
        pEsMsg->Write(pEsMsg->UserState, (char *)pEsMsg->StubMsg.BufferStart, size);
    }
    else
    {
        TRACE("%ld to dynamic or fixed buffer handle\n", size);
        *pEsMsg->pEncodedSize += size;
    }
}

static inline ULONG mes_proc_header_buffer_size(void)
{
    return 4 + 2*sizeof(RPC_SYNTAX_IDENTIFIER) + 12;
}

static void mes_proc_header_marshal(MIDL_ES_MESSAGE *pEsMsg)
{
    const RPC_CLIENT_INTERFACE *client_interface = pEsMsg->StubMsg.StubDesc->RpcInterfaceInformation;
    *(WORD *)pEsMsg->StubMsg.Buffer = 0x0101;
    pEsMsg->StubMsg.Buffer += 2;
    *(WORD *)pEsMsg->StubMsg.Buffer = 0xcccc;
    pEsMsg->StubMsg.Buffer += 2;
    memcpy(pEsMsg->StubMsg.Buffer, &client_interface->TransferSyntax, sizeof(RPC_SYNTAX_IDENTIFIER));
    pEsMsg->StubMsg.Buffer += sizeof(RPC_SYNTAX_IDENTIFIER);
    memcpy(pEsMsg->StubMsg.Buffer, &pEsMsg->InterfaceId, sizeof(RPC_SYNTAX_IDENTIFIER));
    pEsMsg->StubMsg.Buffer += sizeof(RPC_SYNTAX_IDENTIFIER);
    *(DWORD *)pEsMsg->StubMsg.Buffer = pEsMsg->ProcNumber;
    pEsMsg->StubMsg.Buffer += 4;
    *(DWORD *)pEsMsg->StubMsg.Buffer = 0x00000001;
    pEsMsg->StubMsg.Buffer += 4;
    *(DWORD *)pEsMsg->StubMsg.Buffer = pEsMsg->ByteCount;
    pEsMsg->StubMsg.Buffer += 4;
}

static void mes_proc_header_unmarshal(MIDL_ES_MESSAGE *pEsMsg)
{
    const RPC_CLIENT_INTERFACE *client_interface = pEsMsg->StubMsg.StubDesc->RpcInterfaceInformation;

    es_data_read(pEsMsg, mes_proc_header_buffer_size());

    if (*(WORD *)pEsMsg->StubMsg.Buffer != 0x0101)
    {
        FIXME("unknown value at Buffer[0] 0x%04x\n", *(WORD *)pEsMsg->StubMsg.Buffer);
        RpcRaiseException(RPC_X_WRONG_ES_VERSION);
    }
    pEsMsg->StubMsg.Buffer += 2;
    if (*(WORD *)pEsMsg->StubMsg.Buffer != 0xcccc)
        FIXME("unknown value at Buffer[2] 0x%04x\n", *(WORD *)pEsMsg->StubMsg.Buffer);
    pEsMsg->StubMsg.Buffer += 2;
    if (memcmp(pEsMsg->StubMsg.Buffer, &client_interface->TransferSyntax, sizeof(RPC_SYNTAX_IDENTIFIER)))
    {
        const RPC_SYNTAX_IDENTIFIER *AlienTransferSyntax = (const RPC_SYNTAX_IDENTIFIER *)pEsMsg->StubMsg.Buffer;
        ERR("bad transfer syntax %s {%d.%d}\n", debugstr_guid(&AlienTransferSyntax->SyntaxGUID),
            AlienTransferSyntax->SyntaxVersion.MajorVersion,
            AlienTransferSyntax->SyntaxVersion.MinorVersion);
        RpcRaiseException(RPC_S_UNSUPPORTED_TRANS_SYN);
    }
    pEsMsg->StubMsg.Buffer += sizeof(RPC_SYNTAX_IDENTIFIER);
    memcpy(&pEsMsg->InterfaceId, pEsMsg->StubMsg.Buffer, sizeof(RPC_SYNTAX_IDENTIFIER));
    pEsMsg->StubMsg.Buffer += sizeof(RPC_SYNTAX_IDENTIFIER);
    pEsMsg->ProcNumber = *(DWORD *)pEsMsg->StubMsg.Buffer;
    pEsMsg->StubMsg.Buffer += 4;
    if (*(DWORD *)pEsMsg->StubMsg.Buffer != 0x00000001)
        FIXME("unknown value 0x%08lx, expected 0x00000001\n", *(DWORD *)pEsMsg->StubMsg.Buffer);
    pEsMsg->StubMsg.Buffer += 4;
    pEsMsg->ByteCount = *(DWORD *)pEsMsg->StubMsg.Buffer;
    pEsMsg->StubMsg.Buffer += 4;
    if (pEsMsg->ByteCount + mes_proc_header_buffer_size() < pEsMsg->ByteCount)
        RpcRaiseException(RPC_S_INVALID_BOUND);
}

/***********************************************************************
 *            NdrMesProcEncodeDecode [RPCRT4.@]
 */
void WINAPIV NdrMesProcEncodeDecode(handle_t Handle, const MIDL_STUB_DESC * pStubDesc, PFORMAT_STRING pFormat, ...)
{
    /* pointer to start of stack where arguments start */
    RPC_MESSAGE rpcMsg;
    MIDL_ES_MESSAGE *pEsMsg = Handle;
    /* size of stack */
    unsigned short stack_size;
    /* header for procedure string */
    const NDR_PROC_HEADER *pProcHeader = (const NDR_PROC_HEADER *)&pFormat[0];
    const RPC_CLIENT_INTERFACE *client_interface;
    va_list args;
    unsigned int number_of_params;
    ULONG_PTR arg_buffer[256];

    TRACE("Handle %p, pStubDesc %p, pFormat %p, ...\n", Handle, pStubDesc, pFormat);

    /* Later NDR language versions probably won't be backwards compatible */
    if (pStubDesc->Version > 0x50002)
    {
        FIXME("Incompatible stub description version: 0x%lx\n", pStubDesc->Version);
        RpcRaiseException(RPC_X_WRONG_STUB_VERSION);
    }

    client_interface = pStubDesc->RpcInterfaceInformation;
    pEsMsg->InterfaceId = client_interface->InterfaceId;

    if (pProcHeader->Oi_flags & Oi_HAS_RPCFLAGS)
    {
        const NDR_PROC_HEADER_RPC *header_rpc = (const NDR_PROC_HEADER_RPC *)&pFormat[0];
        stack_size = header_rpc->stack_size;
        pEsMsg->ProcNumber = header_rpc->proc_num;
        pFormat += sizeof(NDR_PROC_HEADER_RPC);
    }
    else
    {
        stack_size = pProcHeader->stack_size;
        pEsMsg->ProcNumber = pProcHeader->proc_num;
        pFormat += sizeof(NDR_PROC_HEADER);
    }

    if (pProcHeader->handle_type == 0)
    {
        switch (*pFormat) /* handle_type */
        {
        case FC_BIND_PRIMITIVE: /* explicit primitive */
            pFormat += sizeof(NDR_EHD_PRIMITIVE);
            break;
        case FC_BIND_GENERIC: /* explicit generic */
            pFormat += sizeof(NDR_EHD_GENERIC);
            break;
        case FC_BIND_CONTEXT: /* explicit context */
            pFormat += sizeof(NDR_EHD_CONTEXT);
            break;
        default:
            ERR("bad explicit binding handle type (0x%02x)\n", pProcHeader->handle_type);
            RpcRaiseException(RPC_X_BAD_STUB_DATA);
        }
    }

    TRACE("stack size: 0x%x\n", stack_size);
    TRACE("proc num: %ld\n", pEsMsg->ProcNumber);

    memset(&rpcMsg, 0, sizeof(rpcMsg));
    pEsMsg->StubMsg.RpcMsg = &rpcMsg;
    pEsMsg->StubMsg.StubDesc = pStubDesc;
    pEsMsg->StubMsg.pfnAllocate = pStubDesc->pfnAllocate;
    pEsMsg->StubMsg.pfnFree = pStubDesc->pfnFree;

    /* create the full pointer translation tables, if requested */
    if (pProcHeader->Oi_flags & Oi_FULL_PTR_USED)
        pEsMsg->StubMsg.FullPtrXlatTables = NdrFullPointerXlatInit(0,XLAT_CLIENT);

    TRACE("Oi_flags = 0x%02x\n", pProcHeader->Oi_flags);
    TRACE("stubdesc version = 0x%lx\n", pStubDesc->Version);
    TRACE("MIDL stub version = 0x%lx\n", pStubDesc->MIDLVersion);

    /* needed for conformance of top-level objects */
    va_start( args, pFormat );
    pEsMsg->StubMsg.StackTop = va_arg( args, unsigned char * );
    va_end( args );

    pFormat = convert_old_args( &pEsMsg->StubMsg, pFormat, stack_size, FALSE,
                                arg_buffer, sizeof(arg_buffer), &number_of_params );

    switch (pEsMsg->Operation)
    {
    case MES_ENCODE:
        pEsMsg->StubMsg.BufferLength = mes_proc_header_buffer_size();

        client_do_args( &pEsMsg->StubMsg, pFormat, STUBLESS_CALCSIZE, FALSE, number_of_params, NULL );

        pEsMsg->ByteCount = pEsMsg->StubMsg.BufferLength - mes_proc_header_buffer_size();
        es_data_alloc(pEsMsg, pEsMsg->StubMsg.BufferLength);

        mes_proc_header_marshal(pEsMsg);

        client_do_args( &pEsMsg->StubMsg, pFormat, STUBLESS_MARSHAL, FALSE, number_of_params, NULL );

        es_data_write(pEsMsg, pEsMsg->ByteCount);
        break;
    case MES_DECODE:
        mes_proc_header_unmarshal(pEsMsg);

        es_data_read(pEsMsg, pEsMsg->ByteCount);

        client_do_args( &pEsMsg->StubMsg, pFormat, STUBLESS_UNMARSHAL, FALSE, number_of_params, NULL );
        break;
    default:
        RpcRaiseException(RPC_S_INTERNAL_ERROR);
        return;
    }
    /* free the full pointer translation tables */
    if (pProcHeader->Oi_flags & Oi_FULL_PTR_USED)
        NdrFullPointerXlatFree(pEsMsg->StubMsg.FullPtrXlatTables);
}
#endif

#ifdef __LIBERNT__
#define MES_TYPE_HEADER_DONE 0x01
#define MES_PROC_ID_VALID    0x02
#define MES_TYPE_COMMON_HEADER_SIZE 8
#define MES_TYPE_PRIVATE_HEADER_SIZE 8

static void * __RPC_USER mes_type_alloc(SIZE_T size)
{
    return HeapAlloc(GetProcessHeap(), 0, size);
}

static void __RPC_USER mes_type_free(void *ptr)
{
    HeapFree(GetProcessHeap(), 0, ptr);
}

/* The program frees what it gets with the functions that it gave to its stubs, so they have to allocate it. */
static BOOL mes_has_allocator(const MIDL_STUB_DESC *pStubDesc)
{
    return pStubDesc && pStubDesc->pfnAllocate && pStubDesc->pfnFree;
}

static void * (__RPC_API *mes_allocator(const MIDL_STUB_DESC *pStubDesc))(SIZE_T)
{
    return mes_has_allocator(pStubDesc) ? pStubDesc->pfnAllocate : mes_type_alloc;
}

static void (__RPC_API *mes_deallocator(const MIDL_STUB_DESC *pStubDesc))(void *)
{
    return mes_has_allocator(pStubDesc) ? pStubDesc->pfnFree : mes_type_free;
}

static void mes_type_init(MIDL_ES_MESSAGE *pEsMsg, RPC_MESSAGE *rpcMsg, const MIDL_STUB_DESC *pStubDesc)
{
    memset(&pEsMsg->StubMsg, 0, sizeof(pEsMsg->StubMsg));
    memset(rpcMsg, 0, sizeof(*rpcMsg));
    rpcMsg->DataRepresentation = NDR_LOCAL_DATA_REPRESENTATION;
    pEsMsg->StubMsg.RpcMsg = rpcMsg;
    pEsMsg->StubMsg.StubDesc = pStubDesc;
    pEsMsg->StubMsg.IsClient = TRUE;
    pEsMsg->StubMsg.pfnAllocate = mes_allocator(pStubDesc);
    pEsMsg->StubMsg.pfnFree = mes_deallocator(pStubDesc);
}

static ULONG mes_type_data_size(MIDL_ES_MESSAGE *pEsMsg, PFORMAT_STRING pFormat, const void *pObject)
{
    NDR_BUFFERSIZE sizer = NdrBufferSizer[*pFormat & 127];

    if (!sizer)
        RpcRaiseException(RPC_X_BAD_STUB_DATA);
    pEsMsg->StubMsg.BufferLength = 0;
    sizer(&pEsMsg->StubMsg, (unsigned char *)pObject, pFormat);
    return (pEsMsg->StubMsg.BufferLength + 7) & ~7;
}

static ULONG mes_type_header_size(MIDL_ES_MESSAGE *pEsMsg)
{
    return (pEsMsg->HandleFlags & MES_TYPE_HEADER_DONE) ? 0 : MES_TYPE_COMMON_HEADER_SIZE;
}

/* Returns room for the next piece of the encoded data. mes_buffer_done() makes it a part of the output. */
static unsigned char *mes_get_buffer(MIDL_ES_MESSAGE *pEsMsg, const MIDL_STUB_DESC *pStubDesc, ULONG size)
{
    struct mes_handle *handle = CONTAINING_RECORD(pEsMsg, struct mes_handle, message);
    ULONG offset = pEsMsg->IncrDataSize;
    unsigned char *buffer = NULL;
    unsigned int allocated;

    if (size > ~0u - offset)
        RpcRaiseException(RPC_S_OUT_OF_MEMORY);

    switch (pEsMsg->HandleStyle)
    {
    case MES_FIXED_BUFFER_HANDLE:
        if (offset > pEsMsg->BufferSize || pEsMsg->BufferSize - offset < size)
            RpcRaiseException(RPC_S_BUFFER_TOO_SMALL);
        return pEsMsg->Buffer + offset;
    case MES_DYNAMIC_BUFFER_HANDLE:
        discard_next_output(pEsMsg);
        buffer = mes_allocator(pStubDesc)(offset + size);
        if (!buffer)
            RpcRaiseException(RPC_S_OUT_OF_MEMORY);
        handle->next_output = buffer;
        handle->free_next_output = mes_deallocator(pStubDesc);
        if (offset)
            memcpy(buffer, *pEsMsg->pDynBuffer, offset);
        return buffer + offset;
    case MES_INCREMENTAL_HANDLE:
        allocated = size;
        pEsMsg->Alloc(pEsMsg->UserState, (char **)&buffer, &allocated);
        if (!buffer || allocated < size)
            RpcRaiseException(RPC_S_OUT_OF_MEMORY);
        return buffer;
    default:
        RpcRaiseException(RPC_S_INVALID_ARG);
        return NULL;
    }
}

static void mes_buffer_done(MIDL_ES_MESSAGE *pEsMsg, unsigned char *buffer, ULONG size)
{
    struct mes_handle *handle = CONTAINING_RECORD(pEsMsg, struct mes_handle, message);
    void (__RPC_API *free_output)(void *) = handle->free_output;
    unsigned char *output;

    if (pEsMsg->HandleStyle == MES_INCREMENTAL_HANDLE)
        pEsMsg->Write(pEsMsg->UserState, (char *)buffer, size);
    else if (pEsMsg->HandleStyle == MES_DYNAMIC_BUFFER_HANDLE)
    {
        /* Every call can come with another stub, and only the allocator of the old output can free it. */
        output = *pEsMsg->pDynBuffer;
        *pEsMsg->pDynBuffer = handle->next_output;
        handle->free_output = handle->free_next_output;
        handle->next_output = NULL;
        if (free_output) free_output(output);
    }
    pEsMsg->IncrDataSize += size;
    if (pEsMsg->pEncodedSize)
        *pEsMsg->pEncodedSize = pEsMsg->IncrDataSize;
}

static void mes_write_type_header(unsigned char *buffer)
{
    buffer[0] = 1;
    buffer[1] = NDR_LOCAL_ENDIAN;
    *(USHORT *)(buffer + 2) = MES_TYPE_COMMON_HEADER_SIZE;
    *(ULONG *)(buffer + 4) = 0xcccccccc;
}

SIZE_T RPC_ENTRY NdrMesTypeAlignSize2(handle_t Handle, const MIDL_TYPE_PICKLING_INFO *pPicklingInfo,
    const MIDL_STUB_DESC *pStubDesc, PFORMAT_STRING pFormatString, const void *pObject)
{
    MIDL_ES_MESSAGE *pEsMsg = Handle;
    RPC_MESSAGE rpcMsg;

    TRACE("(%p, %p, %p, %p, %p)\n", Handle, pPicklingInfo, pStubDesc, pFormatString, pObject);

    if (!pEsMsg || pEsMsg->Operation != MES_ENCODE)
        RpcRaiseException(RPC_S_INVALID_ARG);
    mes_type_init(pEsMsg, &rpcMsg, pStubDesc);
    return mes_type_header_size(pEsMsg) + MES_TYPE_PRIVATE_HEADER_SIZE +
           mes_type_data_size(pEsMsg, pFormatString, pObject);
}

void RPC_ENTRY NdrMesTypeEncode2(handle_t Handle, const MIDL_TYPE_PICKLING_INFO *pPicklingInfo,
    const MIDL_STUB_DESC *pStubDesc, PFORMAT_STRING pFormatString, const void *pObject)
{
    MIDL_ES_MESSAGE *pEsMsg = Handle;
    NDR_MARSHALL marshaller = NdrMarshaller[*pFormatString & 127];
    ULONG header, data, total;
    unsigned char *buffer;
    RPC_MESSAGE rpcMsg;

    TRACE("(%p, %p, %p, %p, %p)\n", Handle, pPicklingInfo, pStubDesc, pFormatString, pObject);

    if (!pEsMsg || pEsMsg->Operation != MES_ENCODE || !marshaller)
        RpcRaiseException(RPC_S_INVALID_ARG);
    mes_type_init(pEsMsg, &rpcMsg, pStubDesc);
    header = mes_type_header_size(pEsMsg);
    data = mes_type_data_size(pEsMsg, pFormatString, pObject);
    total = header + MES_TYPE_PRIVATE_HEADER_SIZE + data;

    buffer = mes_get_buffer(pEsMsg, pStubDesc, total);

    memset(buffer, 0, total);
    if (header) mes_write_type_header(buffer);
    *(ULONG *)(buffer + header) = data;
    pEsMsg->StubMsg.Buffer = pEsMsg->StubMsg.BufferStart = buffer + header + MES_TYPE_PRIVATE_HEADER_SIZE;
    pEsMsg->StubMsg.BufferEnd = pEsMsg->StubMsg.Buffer + data;
    pEsMsg->StubMsg.BufferLength = data;
    rpcMsg.Buffer = pEsMsg->StubMsg.Buffer;
    rpcMsg.BufferLength = data;
    marshaller(&pEsMsg->StubMsg, (unsigned char *)pObject, pFormatString);

    pEsMsg->HandleFlags |= MES_TYPE_HEADER_DONE;
    mes_buffer_done(pEsMsg, buffer, total);
}

static unsigned char *mes_type_read(MIDL_ES_MESSAGE *pEsMsg, ULONG size)
{
    unsigned char *data;
    unsigned int read;

    if (pEsMsg->HandleStyle == MES_INCREMENTAL_HANDLE)
    {
        read = size;
        data = NULL;
        pEsMsg->Read(pEsMsg->UserState, (char **)&data, &read);
        if (!data || read < size)
            RpcRaiseException(RPC_X_BAD_STUB_DATA);
        return data;
    }
    if (!pEsMsg->Buffer || pEsMsg->BufferSize < size)
        RpcRaiseException(RPC_X_BAD_STUB_DATA);
    data = pEsMsg->Buffer;
    pEsMsg->Buffer += size;
    pEsMsg->BufferSize -= size;
    return data;
}

static void mes_read_type_header(MIDL_ES_MESSAGE *pEsMsg)
{
    unsigned char *header;

    if (pEsMsg->HandleFlags & MES_TYPE_HEADER_DONE)
        return;
    header = mes_type_read(pEsMsg, MES_TYPE_COMMON_HEADER_SIZE);
    if (header[0] != 1 || header[1] != NDR_LOCAL_ENDIAN ||
        *(USHORT *)(header + 2) != MES_TYPE_COMMON_HEADER_SIZE)
        RpcRaiseException(RPC_X_BAD_STUB_DATA);
    pEsMsg->HandleFlags |= MES_TYPE_HEADER_DONE;
}

void RPC_ENTRY NdrMesTypeDecode2(handle_t Handle, const MIDL_TYPE_PICKLING_INFO *pPicklingInfo,
    const MIDL_STUB_DESC *pStubDesc, PFORMAT_STRING pFormatString, void *pObject)
{
    MIDL_ES_MESSAGE *pEsMsg = Handle;
    NDR_UNMARSHALL unmarshaller = NdrUnmarshaller[*pFormatString & 127];
    unsigned char *header, *memory = pObject;
    RPC_MESSAGE rpcMsg;
    ULONG data;

    TRACE("(%p, %p, %p, %p, %p)\n", Handle, pPicklingInfo, pStubDesc, pFormatString, pObject);

    if (!pEsMsg || pEsMsg->Operation != MES_DECODE || !unmarshaller)
        RpcRaiseException(RPC_S_INVALID_ARG);
    mes_type_init(pEsMsg, &rpcMsg, pStubDesc);
    mes_read_type_header(pEsMsg);
    header = mes_type_read(pEsMsg, MES_TYPE_PRIVATE_HEADER_SIZE);
    data = *(ULONG *)header;
    if (data & 7)
        RpcRaiseException(RPC_X_BAD_STUB_DATA);
    pEsMsg->StubMsg.Buffer = pEsMsg->StubMsg.BufferStart = mes_type_read(pEsMsg, data);
    pEsMsg->StubMsg.BufferEnd = pEsMsg->StubMsg.Buffer + data;
    pEsMsg->StubMsg.BufferLength = data;
    rpcMsg.Buffer = pEsMsg->StubMsg.Buffer;
    rpcMsg.BufferLength = data;
    unmarshaller(&pEsMsg->StubMsg, &memory, pFormatString, FALSE);
}

void RPC_ENTRY NdrMesTypeFree2(handle_t Handle, const MIDL_TYPE_PICKLING_INFO *pPicklingInfo,
    const MIDL_STUB_DESC *pStubDesc, PFORMAT_STRING pFormatString, void *pObject)
{
    MIDL_ES_MESSAGE *pEsMsg = Handle;
    NDR_FREE freer = NdrFreer[*pFormatString & 127];
    RPC_MESSAGE rpcMsg;

    TRACE("(%p, %p, %p, %p, %p)\n", Handle, pPicklingInfo, pStubDesc, pFormatString, pObject);

    if (!pEsMsg)
        RpcRaiseException(RPC_S_INVALID_ARG);
    mes_type_init(pEsMsg, &rpcMsg, pStubDesc);
    if (freer)
        freer(&pEsMsg->StubMsg, pObject, pFormatString);
}

/***********************************************************************
 *            NdrMesTypeAlignSize [RPCRT4.@]
 */
SIZE_T RPC_ENTRY NdrMesTypeAlignSize(handle_t Handle, const MIDL_STUB_DESC *pStubDesc, PFORMAT_STRING pFormatString,
    const void *pObject)
{
    return NdrMesTypeAlignSize2(Handle, NULL, pStubDesc, pFormatString, pObject);
}

/***********************************************************************
 *            NdrMesTypeEncode [RPCRT4.@]
 */
void RPC_ENTRY NdrMesTypeEncode(handle_t Handle, const MIDL_STUB_DESC *pStubDesc, PFORMAT_STRING pFormatString,
    const void *pObject)
{
    NdrMesTypeEncode2(Handle, NULL, pStubDesc, pFormatString, pObject);
}

/***********************************************************************
 *            NdrMesTypeDecode [RPCRT4.@]
 */
void RPC_ENTRY NdrMesTypeDecode(handle_t Handle, const MIDL_STUB_DESC *pStubDesc, PFORMAT_STRING pFormatString,
    void *pObject)
{
    NdrMesTypeDecode2(Handle, NULL, pStubDesc, pFormatString, pObject);
}

/* A primitive type has no private header and fills eight bytes. */
#define MES_SIMPLE_TYPE_SIZE 8

/***********************************************************************
 *            NdrMesSimpleTypeAlignSize [RPCRT4.@]
 */
SIZE_T RPC_ENTRY NdrMesSimpleTypeAlignSize(handle_t Handle)
{
    MIDL_ES_MESSAGE *pEsMsg = Handle;

    TRACE("(%p)\n", Handle);

    if (!pEsMsg || pEsMsg->Operation != MES_ENCODE)
        RpcRaiseException(RPC_S_INVALID_ARG);
    return mes_type_header_size(pEsMsg) + MES_SIMPLE_TYPE_SIZE;
}

/***********************************************************************
 *            NdrMesSimpleTypeEncode [RPCRT4.@]
 */
void RPC_ENTRY NdrMesSimpleTypeEncode(handle_t Handle, const MIDL_STUB_DESC *pStubDesc, const void *pObject, short Size)
{
    MIDL_ES_MESSAGE *pEsMsg = Handle;
    unsigned char *buffer;
    ULONG header;

    TRACE("(%p, %p, %p, %d)\n", Handle, pStubDesc, pObject, Size);

    if (!pEsMsg || pEsMsg->Operation != MES_ENCODE || Size <= 0 || Size > MES_SIMPLE_TYPE_SIZE)
        RpcRaiseException(RPC_S_INVALID_ARG);

    header = mes_type_header_size(pEsMsg);
    buffer = mes_get_buffer(pEsMsg, pStubDesc, header + MES_SIMPLE_TYPE_SIZE);
    memset(buffer, 0, header + MES_SIMPLE_TYPE_SIZE);
    if (header) mes_write_type_header(buffer);
    memcpy(buffer + header, pObject, Size);
    pEsMsg->HandleFlags |= MES_TYPE_HEADER_DONE;
    mes_buffer_done(pEsMsg, buffer, header + MES_SIMPLE_TYPE_SIZE);
}

/***********************************************************************
 *            NdrMesSimpleTypeDecode [RPCRT4.@]
 */
void RPC_ENTRY NdrMesSimpleTypeDecode(handle_t Handle, void *pObject, short Size)
{
    MIDL_ES_MESSAGE *pEsMsg = Handle;

    TRACE("(%p, %p, %d)\n", Handle, pObject, Size);

    if (!pEsMsg || pEsMsg->Operation != MES_DECODE || Size <= 0 || Size > MES_SIMPLE_TYPE_SIZE)
        RpcRaiseException(RPC_S_INVALID_ARG);

    mes_read_type_header(pEsMsg);
    memcpy(pObject, mes_type_read(pEsMsg, MES_SIMPLE_TYPE_SIZE), Size);
}

/*
 * Stubs for several transfer syntaxes describe each of them. Data is always written as NDR here, which is
 * what every handle asks for that was not reset to MES_ENCODE_NDR64.
 */
static const GUID ndr_syntax = { 0x8a885d04, 0x1ceb, 0x11c9, { 0x9f, 0xe8, 0x08, 0x00, 0x2b, 0x10, 0x48, 0x60 } };

static const MIDL_SYNTAX_INFO *mes_find_ndr_syntax(const MIDL_STUBLESS_PROXY_INFO *pProxyInfo, ULONG *index)
{
    ULONG i;

    for (i = 0; pProxyInfo->pSyntaxInfo && i < pProxyInfo->nCount; i++)
    {
        if (IsEqualGUID(&pProxyInfo->pSyntaxInfo[i].TransferSyntax.SyntaxGUID, &ndr_syntax))
        {
            *index = i;
            return &pProxyInfo->pSyntaxInfo[i];
        }
    }

    WARN("The stubs have no NDR description\n");
    RpcRaiseException(RPC_S_UNSUPPORTED_TRANS_SYN);
    return NULL;
}

static PFORMAT_STRING mes_find_type(const MIDL_STUBLESS_PROXY_INFO *pProxyInfo, const ULONG *ArrTypeOffset[],
    ULONG nTypeIndex)
{
    const MIDL_SYNTAX_INFO *syntax;
    ULONG index;

    syntax = mes_find_ndr_syntax(pProxyInfo, &index);
    return syntax->TypeString + ArrTypeOffset[index][nTypeIndex];
}

/***********************************************************************
 *            NdrMesTypeAlignSize3 [RPCRT4.@]
 */
size_t WINAPI NdrMesTypeAlignSize3(handle_t Handle, const MIDL_TYPE_PICKLING_INFO *pPicklingInfo,
    const MIDL_STUBLESS_PROXY_INFO *pProxyInfo, const ULONG *ArrTypeOffset[], ULONG nTypeIndex, const void *pObject)
{
    return NdrMesTypeAlignSize2(Handle, pPicklingInfo, pProxyInfo->pStubDesc,
                                mes_find_type(pProxyInfo, ArrTypeOffset, nTypeIndex), pObject);
}

/***********************************************************************
 *            NdrMesTypeEncode3 [RPCRT4.@]
 */
void WINAPI NdrMesTypeEncode3(handle_t Handle, const MIDL_TYPE_PICKLING_INFO *pPicklingInfo,
    const MIDL_STUBLESS_PROXY_INFO *pProxyInfo, const ULONG *ArrTypeOffset[], ULONG nTypeIndex, const void *pObject)
{
    NdrMesTypeEncode2(Handle, pPicklingInfo, pProxyInfo->pStubDesc,
                      mes_find_type(pProxyInfo, ArrTypeOffset, nTypeIndex), pObject);
}

/***********************************************************************
 *            NdrMesTypeDecode3 [RPCRT4.@]
 */
void WINAPI NdrMesTypeDecode3(handle_t Handle, const MIDL_TYPE_PICKLING_INFO *pPicklingInfo,
    const MIDL_STUBLESS_PROXY_INFO *pProxyInfo, const ULONG *ArrTypeOffset[], ULONG nTypeIndex, void *pObject)
{
    NdrMesTypeDecode2(Handle, pPicklingInfo, pProxyInfo->pStubDesc,
                      mes_find_type(pProxyInfo, ArrTypeOffset, nTypeIndex), pObject);
}

/***********************************************************************
 *            NdrMesTypeFree3 [RPCRT4.@]
 */
void WINAPI NdrMesTypeFree3(handle_t Handle, const MIDL_TYPE_PICKLING_INFO *pPicklingInfo,
    const MIDL_STUBLESS_PROXY_INFO *pProxyInfo, const ULONG *ArrTypeOffset[], ULONG nTypeIndex, void *pObject)
{
    NdrMesTypeFree2(Handle, pPicklingInfo, pProxyInfo->pStubDesc,
                    mes_find_type(pProxyInfo, ArrTypeOffset, nTypeIndex), pObject);
}

/***********************************************************************
 *            NdrMesSimpleTypeAlignSizeAll [RPCRT4.@]
 */
size_t WINAPI NdrMesSimpleTypeAlignSizeAll(handle_t Handle, const MIDL_STUBLESS_PROXY_INFO *pProxyInfo)
{
    return NdrMesSimpleTypeAlignSize(Handle);
}

/***********************************************************************
 *            NdrMesSimpleTypeEncodeAll [RPCRT4.@]
 */
void WINAPI NdrMesSimpleTypeEncodeAll(handle_t Handle, const MIDL_STUBLESS_PROXY_INFO *pProxyInfo, const void *pObject,
    short Size)
{
    NdrMesSimpleTypeEncode(Handle, pProxyInfo ? pProxyInfo->pStubDesc : NULL, pObject, Size);
}

/***********************************************************************
 *            NdrMesSimpleTypeDecodeAll [RPCRT4.@]
 */
void WINAPI NdrMesSimpleTypeDecodeAll(handle_t Handle, const MIDL_STUBLESS_PROXY_INFO *pProxyInfo, void *pObject,
    short Size)
{
    NdrMesSimpleTypeDecode(Handle, pObject, Size);
}

struct mes_proc_header
{
    USHORT version;
    USHORT filler;
    RPC_SYNTAX_IDENTIFIER transfer_syntax;
    RPC_SYNTAX_IDENTIFIER interface_id;
    ULONG proc_num;
    ULONG unknown;
    ULONG byte_count;
};
C_ASSERT(sizeof(struct mes_proc_header) == 56);

/* Stays valid until the procedure is decoded, so that MesInqProcEncodingId() can look ahead. */
static void mes_read_proc_header(MIDL_ES_MESSAGE *pEsMsg)
{
    struct mes_proc_header header;

    if (pEsMsg->HandleFlags & MES_PROC_ID_VALID)
        return;

    memcpy(&header, mes_type_read(pEsMsg, sizeof(header)), sizeof(header));
    if (header.version != 0x0101)
        RpcRaiseException(RPC_X_WRONG_ES_VERSION);
    if (!IsEqualGUID(&header.transfer_syntax.SyntaxGUID, &ndr_syntax))
        RpcRaiseException(RPC_S_UNSUPPORTED_TRANS_SYN);

    pEsMsg->InterfaceId = header.interface_id;
    pEsMsg->ProcNumber = header.proc_num;
    pEsMsg->ByteCount = header.byte_count;
    pEsMsg->HandleFlags |= MES_PROC_ID_VALID;
}

/***********************************************************************
 *            MesInqProcEncodingId [RPCRT4.@]
 */
RPC_STATUS RPC_ENTRY MesInqProcEncodingId(handle_t Handle, RPC_SYNTAX_IDENTIFIER *pInterfaceId, ULONG *pProcNum)
{
    MIDL_ES_MESSAGE *pEsMsg = Handle;
    RPC_STATUS status = RPC_S_OK;

    TRACE("(%p, %p, %p)\n", Handle, pInterfaceId, pProcNum);

    if (!pEsMsg || !pInterfaceId || !pProcNum)
        return RPC_S_INVALID_ARG;

    if (pEsMsg->Operation == MES_DECODE)
    {
        __TRY
        {
            mes_read_proc_header(pEsMsg);
        }
        __EXCEPT_ALL
        {
            status = GetExceptionCode();
        }
        __ENDTRY
        if (status)
            return status;
    }
    else if (!(pEsMsg->HandleFlags & MES_PROC_ID_VALID))
        return RPC_X_INVALID_ES_ACTION;

    *pInterfaceId = pEsMsg->InterfaceId;
    *pProcNum = pEsMsg->ProcNumber;
    return RPC_S_OK;
}

static void mes_proc_encode(MIDL_ES_MESSAGE *pEsMsg, PFORMAT_STRING params, unsigned int count)
{
    const RPC_CLIENT_INTERFACE *client_interface = pEsMsg->StubMsg.StubDesc->RpcInterfaceInformation;
    struct mes_proc_header header;
    unsigned char *buffer;
    ULONG size;

    pEsMsg->StubMsg.BufferLength = sizeof(header);
    client_do_args(&pEsMsg->StubMsg, params, STUBLESS_CALCSIZE, FALSE, count, NULL);
    size = (pEsMsg->StubMsg.BufferLength + 7) & ~7;
    pEsMsg->ByteCount = size - sizeof(header);

    header.version = 0x0101;
    header.filler = 0xcccc;
    header.transfer_syntax = client_interface->TransferSyntax;
    header.interface_id = pEsMsg->InterfaceId;
    header.proc_num = pEsMsg->ProcNumber;
    header.unknown = 1;
    header.byte_count = pEsMsg->ByteCount;

    buffer = mes_get_buffer(pEsMsg, pEsMsg->StubMsg.StubDesc, size);
    memset(buffer, 0, size);
    memcpy(buffer, &header, sizeof(header));

    pEsMsg->StubMsg.RpcMsg->Buffer = pEsMsg->StubMsg.BufferStart = buffer;
    pEsMsg->StubMsg.RpcMsg->BufferLength = pEsMsg->StubMsg.BufferLength = size;
    pEsMsg->StubMsg.BufferEnd = buffer + size;
    pEsMsg->StubMsg.Buffer = buffer + sizeof(header);
    client_do_args(&pEsMsg->StubMsg, params, STUBLESS_MARSHAL, FALSE, count, NULL);

    pEsMsg->HandleFlags |= MES_PROC_ID_VALID;
    mes_buffer_done(pEsMsg, buffer, size);
}

static void mes_proc_decode(MIDL_ES_MESSAGE *pEsMsg, PFORMAT_STRING params, unsigned int count)
{
    unsigned char *buffer = NULL;

    mes_read_proc_header(pEsMsg);
    pEsMsg->HandleFlags &= ~MES_PROC_ID_VALID;
    if (pEsMsg->ByteCount)
        buffer = mes_type_read(pEsMsg, pEsMsg->ByteCount);

    pEsMsg->StubMsg.RpcMsg->Buffer = pEsMsg->StubMsg.Buffer = pEsMsg->StubMsg.BufferStart = buffer;
    pEsMsg->StubMsg.RpcMsg->BufferLength = pEsMsg->StubMsg.BufferLength = pEsMsg->ByteCount;
    pEsMsg->StubMsg.BufferEnd = buffer + pEsMsg->ByteCount;
    client_do_args(&pEsMsg->StubMsg, params, STUBLESS_UNMARSHAL, FALSE, count, NULL);
}

static void mes_proc_encode_decode(MIDL_ES_MESSAGE *pEsMsg, const MIDL_STUB_DESC *pStubDesc, PFORMAT_STRING pFormat,
    unsigned char *stack_top)
{
    const NDR_PROC_HEADER *pProcHeader = (const NDR_PROC_HEADER *)pFormat;
    const RPC_CLIENT_INTERFACE *client_interface = pStubDesc->RpcInterfaceInformation;
    unsigned int number_of_params;
    unsigned short stack_size;
    NDR_PARAM_OIF old_args[256];
    RPC_STATUS status = RPC_S_OK;
    RPC_MESSAGE rpcMsg;
    ULONG proc_num;

    if (!pEsMsg || (pEsMsg->Operation != MES_ENCODE && pEsMsg->Operation != MES_DECODE))
        RpcRaiseException(RPC_S_INVALID_ARG);

    if (pStubDesc->Version > 0x60001)
    {
        FIXME("Incompatible stub description version: 0x%lx\n", pStubDesc->Version);
        RpcRaiseException(RPC_X_WRONG_STUB_VERSION);
    }

    if (pProcHeader->Oi_flags & Oi_HAS_RPCFLAGS)
    {
        const NDR_PROC_HEADER_RPC *header_rpc = (const NDR_PROC_HEADER_RPC *)pFormat;
        stack_size = header_rpc->stack_size;
        proc_num = header_rpc->proc_num;
        pFormat += sizeof(NDR_PROC_HEADER_RPC);
    }
    else
    {
        stack_size = pProcHeader->stack_size;
        proc_num = pProcHeader->proc_num;
        pFormat += sizeof(NDR_PROC_HEADER);
    }

    if (!pProcHeader->handle_type)
    {
        switch (*pFormat)
        {
        case FC_BIND_PRIMITIVE:
            pFormat += sizeof(NDR_EHD_PRIMITIVE);
            break;
        case FC_BIND_GENERIC:
            pFormat += sizeof(NDR_EHD_GENERIC);
            break;
        case FC_BIND_CONTEXT:
            pFormat += sizeof(NDR_EHD_CONTEXT);
            break;
        default:
            ERR("bad explicit binding handle type (0x%02x)\n", *pFormat);
            RpcRaiseException(RPC_X_BAD_STUB_DATA);
        }
    }

    memset(&pEsMsg->StubMsg, 0, sizeof(pEsMsg->StubMsg));
    memset(&rpcMsg, 0, sizeof(rpcMsg));
    rpcMsg.DataRepresentation = NDR_LOCAL_DATA_REPRESENTATION;
    pEsMsg->StubMsg.RpcMsg = &rpcMsg;
    pEsMsg->StubMsg.StubDesc = pStubDesc;
    pEsMsg->StubMsg.IsClient = TRUE;
    pEsMsg->StubMsg.pfnAllocate = pStubDesc->pfnAllocate;
    pEsMsg->StubMsg.pfnFree = pStubDesc->pfnFree;
    pEsMsg->StubMsg.StackTop = stack_top;

    if (pStubDesc->Version >= 0x20000)
    {
        const NDR_PROC_PARTIAL_OIF_HEADER *pOIFHeader = (const NDR_PROC_PARTIAL_OIF_HEADER *)pFormat;

        number_of_params = pOIFHeader->number_of_params;
        pFormat += sizeof(NDR_PROC_PARTIAL_OIF_HEADER);
        if (pOIFHeader->Oi2Flags.HasExtensions)
            pFormat += ((const NDR_PROC_HEADER_EXTS *)pFormat)->Size;
    }
    else
        pFormat = convert_old_args(&pEsMsg->StubMsg, pFormat, stack_size, FALSE, old_args, sizeof(old_args),
                                   &number_of_params);

    /* The returned status is not a part of the encoded data. */
    if (number_of_params && ((const NDR_PARAM_OIF *)pFormat)[number_of_params - 1].attr.IsReturn)
        number_of_params--;

    if (pProcHeader->Oi_flags & Oi_FULL_PTR_USED)
        pEsMsg->StubMsg.FullPtrXlatTables = NdrFullPointerXlatInit(0, XLAT_CLIENT);

    __TRY
    {
        if (pEsMsg->Operation == MES_ENCODE)
        {
            pEsMsg->InterfaceId = client_interface->InterfaceId;
            pEsMsg->ProcNumber = proc_num;
            mes_proc_encode(pEsMsg, pFormat, number_of_params);
        }
        else
            mes_proc_decode(pEsMsg, pFormat, number_of_params);
    }
    __EXCEPT_ALL
    {
        status = GetExceptionCode();
    }
    __ENDTRY

    if (pProcHeader->Oi_flags & Oi_FULL_PTR_USED)
        NdrFullPointerXlatFree(pEsMsg->StubMsg.FullPtrXlatTables);
    pEsMsg->StubMsg.RpcMsg = NULL;
    if (status)
        RpcRaiseException(status);
}

/* The stubs pass the address of the arguments on x86 and the arguments themselves elsewhere. */
#ifdef __i386__
#define MES_STACK_TOP(args) va_arg(args, unsigned char *)
#else
#define MES_STACK_TOP(args) ((unsigned char *)(args))
#endif

/***********************************************************************
 *            NdrMesProcEncodeDecode [RPCRT4.@]
 */
void WINAPIV NdrMesProcEncodeDecode(handle_t Handle, const MIDL_STUB_DESC *pStubDesc, PFORMAT_STRING pFormat, ...)
{
    va_list args;

    TRACE("(%p, %p, %p)\n", Handle, pStubDesc, pFormat);

    va_start(args, pFormat);
    mes_proc_encode_decode(Handle, pStubDesc, pFormat, MES_STACK_TOP(args));
    va_end(args);
}

/***********************************************************************
 *            NdrMesProcEncodeDecode2 [RPCRT4.@]
 */
CLIENT_CALL_RETURN WINAPIV NdrMesProcEncodeDecode2(handle_t Handle, const MIDL_STUB_DESC *pStubDesc,
    PFORMAT_STRING pFormat, ...)
{
    CLIENT_CALL_RETURN ret = { 0 };
    va_list args;

    TRACE("(%p, %p, %p)\n", Handle, pStubDesc, pFormat);

    va_start(args, pFormat);
    mes_proc_encode_decode(Handle, pStubDesc, pFormat, MES_STACK_TOP(args));
    va_end(args);
    return ret;
}

/***********************************************************************
 *            NdrMesProcEncodeDecode3 [RPCRT4.@]
 */
CLIENT_CALL_RETURN WINAPIV NdrMesProcEncodeDecode3(handle_t Handle, const MIDL_STUBLESS_PROXY_INFO *pProxyInfo,
    ULONG nProcNum, void *pReturnValue, ...)
{
    const MIDL_SYNTAX_INFO *syntax;
    CLIENT_CALL_RETURN ret = { 0 };
    va_list args;
    ULONG index;

    TRACE("(%p, %p, %lu, %p)\n", Handle, pProxyInfo, nProcNum, pReturnValue);

    syntax = mes_find_ndr_syntax(pProxyInfo, &index);
    va_start(args, pReturnValue);
    mes_proc_encode_decode(Handle, pProxyInfo->pStubDesc, syntax->ProcString + syntax->FmtStringOffset[nProcNum],
                           (unsigned char *)args);
    va_end(args);
    return ret;
}
#else
void RPC_ENTRY NdrMesTypeDecode2(handle_t Handle, const MIDL_TYPE_PICKLING_INFO *pPicklingInfo,
    const MIDL_STUB_DESC *pStubDesc, PFORMAT_STRING pFormatString, void *pObject)
{
    FIXME("(%p, %p, %p, %p, %p)\n", Handle, pPicklingInfo, pStubDesc, pFormatString, pObject);
}

void RPC_ENTRY NdrMesTypeEncode2(handle_t Handle, const MIDL_TYPE_PICKLING_INFO *pPicklingInfo,
    const MIDL_STUB_DESC *pStubDesc, PFORMAT_STRING pFormatString, const void *pObject)
{
    FIXME("(%p, %p, %p, %p, %p)\n", Handle, pPicklingInfo, pStubDesc, pFormatString, pObject);
}

void RPC_ENTRY NdrMesTypeFree2(handle_t Handle, const MIDL_TYPE_PICKLING_INFO *pPicklingInfo,
    const MIDL_STUB_DESC *pStubDesc, PFORMAT_STRING pFormatString, void *pObject)
{
    FIXME("(%p, %p, %p, %p, %p)\n", Handle, pPicklingInfo, pStubDesc, pFormatString, pObject);
}
#endif
