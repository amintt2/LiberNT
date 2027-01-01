/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Test list for rpcrt4.dll
 * COPYRIGHT:   Copyright 2026 Ahmed ARIF <arif.ing@outlook.com>
 */

#define STANDALONE
#include <apitest.h>

extern void func_EncodingServices(void);
extern void func_EndpointSecurity(void);
extern void func_AsyncCall(void);
extern void func_AuthTrailer(void);
extern void func_BindContexts(void);
extern void func_CallInfo(void);
extern void func_CertPrincipal(void);
extern void func_ClientLocal(void);
extern void func_ContextBinding(void);
extern void func_CustomMarshal(void);
extern void func_DispatchBounds(void);
extern void func_EmbeddedPointers(void);
extern void func_ErrorRecords(void);
extern void func_HttpChallenge(void);
extern void func_ImpersonationErrors(void);
extern void func_InterfaceGroup(void);
extern void func_InterfaceIid(void);
extern void func_Ndr64Exports(void);
extern void func_ProxyFactory(void);
extern void func_RpcMisc(void);
extern void func_RpcSsAllocate(void);
extern void func_ServerCallAll(void);
extern void func_ServerRestart(void);
extern void func_SizeLimit(void);
extern void func_TypePickling(void);
extern void func_UuidAndBinding(void);

const struct test winetest_testlist[] =
{
    { "EncodingServices", func_EncodingServices },
    { "EndpointSecurity", func_EndpointSecurity },
    { "AsyncCall", func_AsyncCall },
    { "AuthTrailer", func_AuthTrailer },
    { "BindContexts", func_BindContexts },
    { "CallInfo", func_CallInfo },
    { "CertPrincipal", func_CertPrincipal },
    { "ClientLocal", func_ClientLocal },
    { "ContextBinding", func_ContextBinding },
    { "CustomMarshal", func_CustomMarshal },
    { "DispatchBounds", func_DispatchBounds },
    { "EmbeddedPointers", func_EmbeddedPointers },
    { "ErrorRecords", func_ErrorRecords },
    { "HttpChallenge", func_HttpChallenge },
    { "ImpersonationErrors", func_ImpersonationErrors },
    { "InterfaceGroup", func_InterfaceGroup },
    { "InterfaceIid", func_InterfaceIid },
    { "Ndr64Exports", func_Ndr64Exports },
    { "ProxyFactory", func_ProxyFactory },
    { "RpcMisc", func_RpcMisc },
    { "RpcSsAllocate", func_RpcSsAllocate },
    { "ServerCallAll", func_ServerCallAll },
    { "ServerRestart", func_ServerRestart },
    { "SizeLimit", func_SizeLimit },
    { "TypePickling", func_TypePickling },
    { "UuidAndBinding", func_UuidAndBinding },
    { 0, 0 }
};
