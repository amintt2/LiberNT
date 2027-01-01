host_c_test(NAME rpcrt4.ncalrpc_pipe_name SOURCE t_ncalrpc_pipe_name.c COMPONENT rpcrt4)
host_c_test(NAME rpcrt4.ndr_wire_checks SOURCE t_ndr_wire_checks.c COMPONENT rpcrt4)
host_c_test(NAME rpcrt4.rpc_fragments SOURCE t_rpc_fragments.c COMPONENT rpcrt4)
host_c_test(NAME rpcrt4.rpc_impersonation SOURCE t_rpc_impersonation.c COMPONENT rpcrt4)

host_c_test(NAME rpcrt4.listen_lock_order SOURCE t_listen_lock_order.c COMPONENT rpcrt4 DEFINES _WINSOCK2API_ _WINSOCKAPI_ WINE_NO_TRACE_MSGS WINE_NO_DEBUG_MSGS)
