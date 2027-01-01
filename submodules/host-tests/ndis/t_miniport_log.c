/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Check the ring buffer of a miniport driver log
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "drivers/network/ndis/ndis/miniport.c"
#include <hostrt.h>

ULONG DebugTraceLevel;

static void ExpectLog(PNDIS_LOG Log, const char *Expected)
{
    UINT i, Length = (UINT)strlen(Expected);

    HOST_CHECK_MSG(Log->CurrentSize == Length, "expected %u bytes, the log has %u", Length, Log->CurrentSize);
    for (i = 0; i < Length; i++)
        HOST_CHECK_MSG(Log->LogBuf[(Log->OutPtr + i) % Log->TotalSize] == (UCHAR)Expected[i], "byte %u of \"%s\" is wrong", i, Expected);
    HOST_CHECK(Log->InPtr == (Log->OutPtr + Log->CurrentSize) % Log->TotalSize);
}

int main(void)
{
    static LOGICAL_ADAPTER Adapter;
    NDIS_HANDLE Handle;
    PNDIS_LOG Log;

    HOST_CHECK(NdisMCreateLog(&Adapter, 8, &Handle) == NDIS_STATUS_SUCCESS);
    Log = Handle;
    ExpectLog(Log, "");
    HOST_CHECK(NdisMWriteLogData(Handle, "abcde", 5) == NDIS_STATUS_SUCCESS);
    ExpectLog(Log, "abcde");
    HOST_CHECK(NdisMWriteLogData(Handle, "fgh", 3) == NDIS_STATUS_SUCCESS);
    ExpectLog(Log, "abcdefgh");
    HOST_CHECK(NdisMWriteLogData(Handle, "ij", 2) == NDIS_STATUS_SUCCESS);
    ExpectLog(Log, "cdefghij");
    HOST_CHECK(NdisMWriteLogData(Handle, "123456789", 9) == NDIS_STATUS_BUFFER_OVERFLOW);
    ExpectLog(Log, "cdefghij");
    HOST_CHECK(NdisMWriteLogData(Handle, "12345678", 8) == NDIS_STATUS_SUCCESS);
    ExpectLog(Log, "12345678");
    HOST_CHECK(NdisMWriteLogData(Handle, "", 0) == NDIS_STATUS_SUCCESS);
    ExpectLog(Log, "12345678");
    NdisMFlushLog(Handle);
    HOST_CHECK(NdisMWriteLogData(Handle, "xyz", 3) == NDIS_STATUS_SUCCESS);
    ExpectLog(Log, "xyz");
    NdisMCloseLog(Handle);
    HOST_CHECK(HostPoolAllocations == 1 && HostPoolFrees == 1);
    return HOST_CHECK_DONE();
}
