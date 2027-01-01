/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     A server learns of every failed impersonation, whatever the transport and the reason
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

/* The host C library declares its own socket types */
#define fd_set host_fd_set
#define select host_select
#define u_long host_u_long
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#undef fd_set
#undef select
#undef u_long
#undef FD_CLR
#undef FD_ISSET
#undef FD_SET
#undef FD_SETSIZE
#undef FD_ZERO

/* The host C library has its own timeval, a swprintf that takes a size and no stricmp */
#define timeval rpcrt4_timeval
#define swprintf rpcrt4_swprintf
int rpcrt4_swprintf(wchar_t *Buffer, const wchar_t *Format, ...) { (void)Format; Buffer[0] = 0; return 0; }
int stricmp(const char *a, const char *b) { return strcasecmp(a, b); }
#include "wine/debug.h"
#undef TRACE
#undef WARN
#define TRACE(...) do { } while (0)
#define WARN(...) do { } while (0)
#include "dll/win32/rpcrt4/rpc_transport.c"
#undef swprintf
#undef timeval

static unsigned Checks, Failures;
static DWORD LastError;
static BOOL Succeed;
static RPC_STATUS LoginStatus;

void * RPC_ENTRY I_RpcAllocate(unsigned int Size) { return malloc(Size); }
void RPC_ENTRY I_RpcFree(void *Object) { free(Object); }
DWORD WINAPI GetLastError(void) { return LastError; }
BOOL WINAPI ImpersonateNamedPipeClient(HANDLE Pipe) { (void)Pipe; return Succeed; }
BOOL WINAPI RevertToSelf(void) { return Succeed; }
RPC_STATUS RPCRT4_default_impersonate_client(RpcConnection *Connection) { (void)Connection; return LoginStatus; }
RPC_STATUS RPCRT4_default_revert_to_self(RpcConnection *Connection) { (void)Connection; return LoginStatus; }

static void Check(int Condition, const char *Transport, const char *What, unsigned Value)
{
    Checks++;
    if (!Condition)
    {
        Failures++;
        printf("check failed: %s: %s: %u\n", Transport, What, Value);
    }
}

int main(void)
{
    static RpcAuthInfo Info;
    RpcConnection_np Connection;
    ULONG i;

    for (i = 0; i < ARRAYSIZE(conn_protseq_list); i++)
    {
        const struct connection_ops *Ops = &conn_protseq_list[i];
        BOOL Pipe = !strcmp(Ops->name, "ncacn_np") || !strcmp(Ops->name, "ncalrpc");

        memset(&Connection, 0, sizeof(Connection));
        SecInvalidateHandle(&Connection.common.ctx);
        Connection.common.ops = Ops;
        if (Pipe)
        {
            Succeed = TRUE;
            LastError = ERROR_ACCESS_DENIED;
            Check(Ops->impersonate_client(&Connection.common) == RPC_S_OK, Ops->name, "impersonation", 0);
            Check(Ops->revert_to_self(&Connection.common) == RPC_S_OK, Ops->name, "going back", 0);
            Succeed = FALSE;
            for (LastError = 0; LastError < 2000; LastError++)
            {
                Check(Ops->impersonate_client(&Connection.common) == RPC_S_NO_CONTEXT_AVAILABLE, Ops->name,
                      "a failed impersonation", LastError);
                Check(Ops->revert_to_self(&Connection.common) != RPC_S_OK, Ops->name, "a failed way back", LastError);
            }
        }

        /* The identity of the login counts, also on a pipe that could be impersonated */
        Connection.common.AuthInfo = &Info;
        Connection.common.ctx.dwLower = Connection.common.ctx.dwUpper = 1;
        Succeed = TRUE;
        for (LoginStatus = 0; LoginStatus < 2; LoginStatus++)
        {
            Check(Ops->impersonate_client(&Connection.common) == LoginStatus, Ops->name, "the login", LoginStatus);
            Check(Ops->revert_to_self(&Connection.common) == LoginStatus, Ops->name, "back from the login", LoginStatus);
        }
    }
    Check(i == 4, "all", "transports", i);
    printf("%u checks, %u failures\n", Checks, Failures);
    return Failures != 0;
}
