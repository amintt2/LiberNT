/*
 * PROJECT:     LiberNT COM
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Check of the sizes a sender gives to the user-marshal routines
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#pragma once

/* A handle or pointer in the packet means something only when the sender is this process. The sender chooses the
 * tag in front of it, so the context of the call decides. */
static inline void check_inproc(const ULONG *flags)
{
    if (LOWORD(*flags) != MSHCTX_INPROC && LOWORD(*flags) != MSHCTX_CROSSCTX)
        RaiseException(RPC_X_BAD_STUB_DATA, 0, 0, NULL);
}

/* Raises an exception unless the received buffer still has Size bytes at Buffer.
 * A caller outside the RPC runtime may leave BufferEnd empty; then there is nothing to compare with. */
static inline void check_wire(const ULONG *flags, const unsigned char *buffer, ULONGLONG size)
{
    const USER_MARSHAL_CB *umcb = (const USER_MARSHAL_CB *)flags;
    const unsigned char *end;

    if (umcb->Signature != USER_MARSHAL_CB_SIGNATURE || !umcb->pStubMsg)
        return;
    end = umcb->pStubMsg->BufferEnd;
    if (end && (buffer > end || size > (ULONGLONG)(end - buffer)))
        RaiseException(RPC_X_BAD_STUB_DATA, 0, 0, NULL);
}
