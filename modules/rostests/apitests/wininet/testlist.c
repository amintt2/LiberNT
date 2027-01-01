
#define STANDALONE
#include <apitest.h>

extern void func_FtpListing(void);
extern void func_HeadCache(void);
extern void func_InternetOpen(void);
extern void func_KeepAliveQuery(void);

extern void func_MiscExports(void);
extern void func_PasswordDialog(void);
extern void func_ProxyTunnel(void);
extern void func_QueryNumber(void);
extern void func_RequestFragment(void);
extern void func_StatusCodeSize(void);
extern void func_UrlCacheSyncTime(void);
extern void func_WriteUnconnected(void);
extern void func_WinsockUnload(void);
extern void func_CookieStore(void);
extern void func_CacheGroups(void);
extern void func_FtpFileSize(void);
extern void func_StrictTransport(void);
const struct test winetest_testlist[] =
{
    { "FtpListing", func_FtpListing },
    { "HeadCache", func_HeadCache },
    { "InternetOpen", func_InternetOpen },
    { "KeepAliveQuery", func_KeepAliveQuery },

    { "MiscExports", func_MiscExports },
    { "PasswordDialog", func_PasswordDialog },
    { "ProxyTunnel", func_ProxyTunnel },
    { "QueryNumber", func_QueryNumber },
    { "RequestFragment", func_RequestFragment },
    { "StatusCodeSize", func_StatusCodeSize },
    { "UrlCacheSyncTime", func_UrlCacheSyncTime },
    { "WriteUnconnected", func_WriteUnconnected },
    { "WinsockUnload", func_WinsockUnload },
    { "CookieStore", func_CookieStore },
    { "CacheGroups", func_CacheGroups },
    { "FtpFileSize", func_FtpFileSize },
    { "StrictTransport", func_StrictTransport },
    { 0, 0 }
};
