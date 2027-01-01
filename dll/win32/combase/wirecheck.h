/*
 * PROJECT:     LiberNT COM
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Check of the sizes a sender gives to the user-marshal routines
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#pragma once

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
