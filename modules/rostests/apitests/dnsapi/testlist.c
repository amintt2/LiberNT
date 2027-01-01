#define STANDALONE
#include <apitest.h>

extern void func_AddressName(void);
extern void func_ContextHandle(void);
extern void func_DnsQuery(void);
extern void func_DnsQueryEx(void);
extern void func_DnsQueryTwoAdapters(void);
extern void func_DynamicUpdate(void);
extern void func_HostsFile(void);
extern void func_Messages(void);
extern void func_MulticastDns(void);
extern void func_QueryConfig(void);
extern void func_ResolverCore(void);
extern void func_ReverseLoopback(void);

const struct test winetest_testlist[] =
{
    { "AddressName", func_AddressName },
    { "ContextHandle", func_ContextHandle },
    { "DnsQuery", func_DnsQuery },
    { "DnsQueryEx", func_DnsQueryEx },
    { "DnsQueryTwoAdapters", func_DnsQueryTwoAdapters },
    { "DynamicUpdate", func_DynamicUpdate },
    { "HostsFile", func_HostsFile },
    { "Messages", func_Messages },
    { "MulticastDns", func_MulticastDns },
    { "QueryConfig", func_QueryConfig },
    { "ResolverCore", func_ResolverCore },
    { "ReverseLoopback", func_ReverseLoopback },
    { 0, 0 }
};
