/*
 * PROJECT:     LiberNT HTTP Server API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Service configuration records: URL reservations, certificates and the IP listen list
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdlib.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <ip2string.h>
#include <sddl.h>
#include <wincrypt.h>
#include "httpapi_private.h"
#include "wine/debug.h"

WINE_DEFAULT_DEBUG_CHANNEL(http);

#define PARAMETERS_KEY L"SYSTEM\\CurrentControlSet\\Services\\HTTP\\Parameters"
#define LISTEN_VALUE L"ListenOnlyList"
#define MAX_RECORD_NAME 256
#define MAX_RECORD_TEXT 256
#define MAX_HASH_LENGTH 64
#define MAX_URL_LENGTH 2048

BOOLEAN NTAPI RtlValidRelativeSecurityDescriptor(PSECURITY_DESCRIPTOR, ULONG, SECURITY_INFORMATION);

struct packer
{
    BYTE *buffer;
    ULONG size;
    ULONG used;
};

struct ssl_record
{
    HTTP_SERVICE_CONFIG_SSL_PARAM param;
    BYTE hash[MAX_HASH_LENGTH];
    WCHAR store[MAX_RECORD_TEXT];
    WCHAR ctl[MAX_RECORD_TEXT];
    WCHAR ctl_store[MAX_RECORD_TEXT];
};

static void *pack(struct packer *packer, const void *data, ULONG length)
{
    ULONG offset = (packer->used + sizeof(void *) - 1) & ~(sizeof(void *) - 1);

    packer->used = offset + length;
    if (!packer->buffer || packer->used > packer->size)
        return NULL;
    return memcpy(packer->buffer + offset, data, length);
}

static WCHAR *pack_string(struct packer *packer, const WCHAR *string)
{
    return string ? pack(packer, string, (wcslen(string) + 1) * sizeof(WCHAR)) : NULL;
}

static ULONG finish_pack(struct packer *packer, const void *header, ULONG length, ULONG *ret_length)
{
    if (ret_length)
        *ret_length = packer->used;
    if (!packer->buffer || packer->used > packer->size)
        return ERROR_INSUFFICIENT_BUFFER;
    memcpy(packer->buffer, header, length);
    return ERROR_SUCCESS;
}

static ULONG format_address(const SOCKADDR *address, BOOL with_port, WCHAR *text, ULONG count)
{
    NTSTATUS status;

    if (!address)
        return ERROR_INVALID_PARAMETER;
    if (address->sa_family == AF_INET)
    {
        const SOCKADDR_IN *in = (const SOCKADDR_IN *)address;
        if (with_port && !in->sin_port)
            return ERROR_INVALID_PARAMETER;
        status = RtlIpv4AddressToStringExW(&in->sin_addr, with_port ? in->sin_port : 0, text, &count);
    }
    else if (address->sa_family == AF_INET6)
    {
        const SOCKADDR_IN6 *in6 = (const SOCKADDR_IN6 *)address;
        if (with_port && !in6->sin6_port)
            return ERROR_INVALID_PARAMETER;
        status = RtlIpv6AddressToStringExW(&in6->sin6_addr, 0, with_port ? in6->sin6_port : 0, text, &count);
    }
    else
    {
        return ERROR_INVALID_PARAMETER;
    }
    return status ? ERROR_INVALID_PARAMETER : ERROR_SUCCESS;
}

static BOOL parse_address(const WCHAR *text, SOCKADDR_STORAGE *address)
{
    SOCKADDR_IN6 *in6 = (SOCKADDR_IN6 *)address;
    SOCKADDR_IN *in = (SOCKADDR_IN *)address;
    ULONG scope;

    memset(address, 0, sizeof(*address));
    if (!RtlIpv4StringToAddressExW(text, TRUE, &in->sin_addr, &in->sin_port))
    {
        in->sin_family = AF_INET;
        return TRUE;
    }
    if (!RtlIpv6StringToAddressExW(text, &in6->sin6_addr, &scope, &in6->sin6_port))
    {
        in6->sin6_family = AF_INET6;
        return TRUE;
    }
    return FALSE;
}

static ULONG open_config_key(const WCHAR *name, REGSAM access, BOOL create, HKEY *key)
{
    WCHAR path[ARRAYSIZE(PARAMETERS_KEY) + 32] = PARAMETERS_KEY;

    if (name)
    {
        wcscat(path, L"\\");
        wcscat(path, name);
    }
    if (create)
        return RegCreateKeyExW(HKEY_LOCAL_MACHINE, path, 0, NULL, 0, access, NULL, key, NULL);
    return RegOpenKeyExW(HKEY_LOCAL_MACHINE, path, 0, access, key);
}

struct config_lock
{
    HANDLE space;
    HANDLE mutex;
};

/* The prefix of a private namespace is known to the whole process */
static SRWLOCK config_prefix_lock = SRWLOCK_INIT;

/* Only administrators get into the namespace, so nobody else can take the mutex or its name first */
static ULONG open_config_mutex(struct config_lock *lock)
{
    SECURITY_ATTRIBUTES attributes = {sizeof(attributes)};
    BYTE sid[SECURITY_MAX_SID_SIZE];
    DWORD size = sizeof(sid);
    HANDLE boundary;
    ULONG ret = ERROR_SUCCESS, tries;

    if (!CreateWellKnownSid(WinBuiltinAdministratorsSid, NULL, sid, &size))
        return GetLastError();
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;;GA;;;SY)(A;;GA;;;BA)", SDDL_REVISION_1,
            &attributes.lpSecurityDescriptor, NULL))
        return GetLastError();
    if (!(boundary = CreateBoundaryDescriptorW(L"LiberNT HTTP configuration", 0)))
    {
        ret = GetLastError();
        goto done;
    }
    if (!AddSIDToBoundaryDescriptor(&boundary, sid))
    {
        ret = GetLastError();
        goto done;
    }

    /* The last user can close the namespace between the two calls */
    for (tries = 0; tries < 100; tries++)
    {
        if ((lock->space = CreatePrivateNamespaceW(&attributes, boundary, L"LiberNTHttpConfig")))
            break;
        if ((ret = GetLastError()) != ERROR_ALREADY_EXISTS)
            goto done;
        if ((lock->space = OpenPrivateNamespaceW(boundary, L"LiberNTHttpConfig")))
            break;
        if ((ret = GetLastError()) != ERROR_PATH_NOT_FOUND)
            goto done;
        Sleep(1);
    }
    if (!lock->space)
        goto done;
    ret = ERROR_SUCCESS;
    if (!(lock->mutex = CreateMutexW(&attributes, FALSE, L"LiberNTHttpConfig\\Lock")))
    {
        ret = GetLastError();
        ClosePrivateNamespace(lock->space, 0);
    }

done:
    if (boundary)
        DeleteBoundaryDescriptor(boundary);
    LocalFree(attributes.lpSecurityDescriptor);
    return ret;
}

/* Keeps other threads and processes from changing the records between a check and the change that depends on it */
static ULONG lock_config(struct config_lock *lock)
{
    ULONG ret;

    memset(lock, 0, sizeof(*lock));
    AcquireSRWLockExclusive(&config_prefix_lock);
    if (!(ret = open_config_mutex(lock)))
    {
        /*
         * An address list and a reservation are written by a single call. An owner that ended while it wrote a
         * certificate record leaves that record incomplete, which an update or a deletion repairs.
         */
        switch (WaitForSingleObject(lock->mutex, 30000))
        {
            case WAIT_OBJECT_0:
            case WAIT_ABANDONED:
                return ERROR_SUCCESS;
            case WAIT_TIMEOUT:
                ret = ERROR_TIMEOUT;
                break;
            default:
                ret = GetLastError();
                break;
        }
        CloseHandle(lock->mutex);
        ClosePrivateNamespace(lock->space, 0);
    }
    ReleaseSRWLockExclusive(&config_prefix_lock);
    ERR("The configuration cannot be locked, error %lu.\n", ret);
    return ret;
}

static void unlock_config(struct config_lock *lock)
{
    ReleaseMutex(lock->mutex);
    CloseHandle(lock->mutex);
    ClosePrivateNamespace(lock->space, 0);
    ReleaseSRWLockExclusive(&config_prefix_lock);
}

static BOOL is_reservation_url(const WCHAR *url)
{
    const WCHAR *host, *port, *end;
    ULONG number;
    WCHAR *stop;

    if (!url || wcslen(url) >= MAX_URL_LENGTH)
        return FALSE;
    if (!_wcsnicmp(url, L"http://", 7))
        host = url + 7;
    else if (!_wcsnicmp(url, L"https://", 8))
        host = url + 8;
    else
        return FALSE;

    if (!(end = wcschr(host, '/')) || url[wcslen(url) - 1] != '/' || wcspbrk(host, L"?#"))
        return FALSE;
    for (port = end; port > host && *port != ':'; port--) ;
    if (port == host || port[1] < '0' || port[1] > '9')
        return FALSE;
    number = wcstoul(port + 1, &stop, 10);
    return stop == end && number && number <= USHRT_MAX;
}

/* TODO: http.sys does not read the reservations, so they do not keep other users from an URL */
static ULONG set_url_acl(const HTTP_SERVICE_CONFIG_URLACL_SET *set)
{
    PSECURITY_DESCRIPTOR sd;
    struct config_lock lock;
    ULONG ret, size;
    HKEY key;

    if (!is_reservation_url(set->KeyDesc.pUrlPrefix) || !set->ParamDesc.pStringSecurityDescriptor)
        return ERROR_INVALID_PARAMETER;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(set->ParamDesc.pStringSecurityDescriptor,
            SDDL_REVISION_1, &sd, &size))
        return ERROR_INVALID_PARAMETER;

    if (!(ret = open_config_key(L"UrlAclInfo", KEY_QUERY_VALUE | KEY_SET_VALUE, TRUE, &key)))
    {
        if (!(ret = lock_config(&lock)))
        {
            ret = RegQueryValueExW(key, set->KeyDesc.pUrlPrefix, NULL, NULL, NULL, NULL);
            if (!ret)
                ret = ERROR_ALREADY_EXISTS;
            else if (ret == ERROR_FILE_NOT_FOUND)
                ret = RegSetValueExW(key, set->KeyDesc.pUrlPrefix, 0, REG_BINARY, sd, size);
            unlock_config(&lock);
        }
        RegCloseKey(key);
    }
    LocalFree(sd);
    return ret;
}

static ULONG delete_url_acl(const HTTP_SERVICE_CONFIG_URLACL_SET *set)
{
    ULONG ret;
    HKEY key;

    if (!set->KeyDesc.pUrlPrefix || !*set->KeyDesc.pUrlPrefix)
        return ERROR_INVALID_PARAMETER;
    if ((ret = open_config_key(L"UrlAclInfo", KEY_SET_VALUE, FALSE, &key)))
        return ret;
    ret = RegDeleteValueW(key, set->KeyDesc.pUrlPrefix);
    RegCloseKey(key);
    return ret;
}

static ULONG query_url_acl(const HTTP_SERVICE_CONFIG_URLACL_QUERY *query, void *buffer, ULONG size,
        ULONG *ret_length)
{
    struct packer packer = {buffer, size, sizeof(HTTP_SERVICE_CONFIG_URLACL_SET)};
    HTTP_SERVICE_CONFIG_URLACL_SET set;
    WCHAR *url = NULL, *text;
    BYTE *sd = NULL;
    DWORD name_length = MAX_URL_LENGTH, sd_size = 0, type;
    ULONG ret;
    HKEY key;

    if (query->QueryDesc == HttpServiceConfigQueryExact)
    {
        if (!query->KeyDesc.pUrlPrefix || wcslen(query->KeyDesc.pUrlPrefix) >= MAX_URL_LENGTH)
            return ERROR_INVALID_PARAMETER;
    }
    else if (query->QueryDesc != HttpServiceConfigQueryNext)
    {
        return ERROR_INVALID_PARAMETER;
    }

    if ((ret = open_config_key(L"UrlAclInfo", KEY_QUERY_VALUE, FALSE, &key)))
        goto done;
    if (!(url = malloc(MAX_URL_LENGTH * sizeof(WCHAR))))
    {
        ret = ERROR_OUTOFMEMORY;
        goto close;
    }
    if (query->QueryDesc == HttpServiceConfigQueryNext)
        ret = RegEnumValueW(key, query->dwToken, url, &name_length, NULL, NULL, NULL, NULL);
    else
        wcscpy(url, query->KeyDesc.pUrlPrefix);
    if (!ret)
        ret = RegQueryValueExW(key, url, NULL, &type, NULL, &sd_size);
    if (!ret && !(sd = malloc(sd_size ? sd_size : 1)))
        ret = ERROR_OUTOFMEMORY;
    if (!ret)
        ret = RegQueryValueExW(key, url, NULL, &type, sd, &sd_size);
    if (!ret && (type != REG_BINARY || !RtlValidRelativeSecurityDescriptor(sd, sd_size, 0)))
        ret = ERROR_INVALID_DATA;
    if (!ret && !ConvertSecurityDescriptorToStringSecurityDescriptorW(sd, SDDL_REVISION_1,
            DACL_SECURITY_INFORMATION, &text, NULL))
        ret = GetLastError();
    if (!ret)
    {
        set.KeyDesc.pUrlPrefix = pack_string(&packer, url);
        set.ParamDesc.pStringSecurityDescriptor = pack_string(&packer, text);
        LocalFree(text);
        ret = finish_pack(&packer, &set, sizeof(set), ret_length);
    }
    free(sd);
    free(url);
close:
    RegCloseKey(key);
done:
    if (ret == ERROR_FILE_NOT_FOUND && query->QueryDesc == HttpServiceConfigQueryNext)
        ret = ERROR_NO_MORE_ITEMS;
    return ret;
}

static ULONG read_listen_list(HKEY key, WCHAR **list, DWORD *size)
{
    DWORD type;
    ULONG ret;

    *list = NULL;
    *size = 0;
    ret = RegGetValueW(key, NULL, LISTEN_VALUE, RRF_RT_REG_MULTI_SZ, &type, NULL, size);
    if (ret == ERROR_FILE_NOT_FOUND)
    {
        *size = 0;
        return ERROR_SUCCESS;
    }
    if (ret)
        return ret;
    if (!(*list = malloc(*size)))
        return ERROR_OUTOFMEMORY;
    if ((ret = RegGetValueW(key, NULL, LISTEN_VALUE, RRF_RT_REG_MULTI_SZ, &type, *list, size)))
    {
        free(*list);
        *list = NULL;
    }
    return ret;
}

static ULONG change_listen_list(const HTTP_SERVICE_CONFIG_IP_LISTEN_PARAM *param, BOOL add)
{
    WCHAR address[INET6_ADDRSTRLEN + 8], *list, *new_list, *entry, *next;
    struct config_lock lock;
    DWORD size, length;
    BOOL found = FALSE;
    ULONG ret;
    HKEY key;

    if (!param->pAddress || param->AddrLength < sizeof(SOCKADDR_IN) ||
        (param->pAddress->sa_family == AF_INET6 && param->AddrLength < sizeof(SOCKADDR_IN6)))
        return ERROR_INVALID_PARAMETER;
    /* TODO: http.sys listens on IPv4 only, so an IPv6 address would promise a server that does not exist */
    if (add && param->pAddress->sa_family == AF_INET6)
    {
        FIXME("IPv6 addresses in the IP listen list are not supported.\n");
        return ERROR_CALL_NOT_IMPLEMENTED;
    }
    if ((ret = format_address(param->pAddress, FALSE, address, ARRAYSIZE(address))))
        return ret;
    if ((ret = open_config_key(NULL, KEY_QUERY_VALUE | KEY_SET_VALUE, TRUE, &key)))
        return ret;
    if ((ret = lock_config(&lock)))
        goto close;
    if ((ret = read_listen_list(key, &list, &size)))
        goto unlock;

    length = (wcslen(address) + 1) * sizeof(WCHAR);
    if (!(new_list = calloc(1, size + length + sizeof(WCHAR))))
    {
        free(list);
        ret = ERROR_OUTOFMEMORY;
        goto unlock;
    }
    next = new_list;
    for (entry = list; entry && *entry; entry += wcslen(entry) + 1)
    {
        if (!_wcsicmp(entry, address))
        {
            found = TRUE;
            continue;
        }
        wcscpy(next, entry);
        next += wcslen(next) + 1;
    }

    if (add)
    {
        wcscpy(next, address);
        next += wcslen(next) + 1;
    }

    if (found == add)
        ret = add ? ERROR_ALREADY_EXISTS : ERROR_FILE_NOT_FOUND;
    else if (next == new_list)
        ret = RegDeleteValueW(key, LISTEN_VALUE);
    else
        ret = RegSetValueExW(key, LISTEN_VALUE, 0, REG_MULTI_SZ, (BYTE *)new_list,
                             (BYTE *)(next + 1) - (BYTE *)new_list);
    free(new_list);
    free(list);
unlock:
    unlock_config(&lock);
close:
    RegCloseKey(key);
    return ret;
}

static ULONG query_listen_list(void *buffer, ULONG size, ULONG *ret_length)
{
    HTTP_SERVICE_CONFIG_IP_LISTEN_QUERY *query = buffer;
    SOCKADDR_STORAGE address;
    ULONG ret, count = 0, needed;
    WCHAR *list = NULL, *entry;
    DWORD list_size;
    HKEY key;

    if (!(ret = open_config_key(NULL, KEY_QUERY_VALUE, FALSE, &key)))
    {
        ret = read_listen_list(key, &list, &list_size);
        RegCloseKey(key);
    }
    if (ret && ret != ERROR_FILE_NOT_FOUND)
        return ret;

    for (entry = list; entry && *entry; entry += wcslen(entry) + 1)
        count += parse_address(entry, &address);
    needed = FIELD_OFFSET(HTTP_SERVICE_CONFIG_IP_LISTEN_QUERY, AddrList) + count * sizeof(SOCKADDR_STORAGE);
    if (ret_length)
        *ret_length = needed;
    if (!buffer || size < needed)
    {
        free(list);
        return ERROR_INSUFFICIENT_BUFFER;
    }

    query->AddrCount = 0;
    for (entry = list; entry && *entry; entry += wcslen(entry) + 1)
    {
        if (parse_address(entry, &address))
            query->AddrList[query->AddrCount++] = address;
    }
    free(list);
    return ERROR_SUCCESS;
}

static const WCHAR *ssl_store_name(HTTP_SERVICE_CONFIG_ID type)
{
    switch (type)
    {
        case HttpServiceConfigSSLCertInfo: return L"SslBindingInfo";
        case HttpServiceConfigSslSniCertInfo: return L"SslSniBindingInfo";
        case HttpServiceConfigSslCcsCertInfo: return L"SslCcsBindingInfo";
        default: return NULL;
    }
}

static ULONG ssl_record_name(HTTP_SERVICE_CONFIG_ID type, const void *key, WCHAR *name)
{
    const HTTP_SERVICE_CONFIG_SSL_SNI_KEY *sni = key;
    const SOCKADDR_IN *in;

    if (type == HttpServiceConfigSSLCertInfo)
        return format_address(((const HTTP_SERVICE_CONFIG_SSL_KEY *)key)->pIpPort, TRUE, name, MAX_RECORD_NAME);
    if (type == HttpServiceConfigSslCcsCertInfo)
        return format_address((const SOCKADDR *)&((const HTTP_SERVICE_CONFIG_SSL_CCS_KEY *)key)->LocalAddress,
                              TRUE, name, MAX_RECORD_NAME);

    in = (const SOCKADDR_IN *)&sni->IpPort;
    if (in->sin_family != AF_INET || in->sin_addr.s_addr || !in->sin_port || !sni->Host || !*sni->Host ||
        wcslen(sni->Host) > MAX_RECORD_NAME - 8 || wcspbrk(sni->Host, L"\\/: "))
        return ERROR_INVALID_PARAMETER;
    swprintf(name, MAX_RECORD_NAME, L"%s:%u", sni->Host, _byteswap_ushort(in->sin_port));
    return ERROR_SUCCESS;
}

static ULONG check_certificate(const HTTP_SERVICE_CONFIG_SSL_PARAM *param)
{
    CRYPT_HASH_BLOB hash = {param->SslHashLength, param->pSslHash};
    const CERT_CONTEXT *cert;
    HCERTSTORE store;
    DWORD size = 0;
    BOOL usable = FALSE;

    if (!(store = CertOpenStore(CERT_STORE_PROV_SYSTEM_W, 0, 0, CERT_SYSTEM_STORE_LOCAL_MACHINE |
            CERT_STORE_READONLY_FLAG | CERT_STORE_OPEN_EXISTING_FLAG,
            param->pSslCertStoreName ? param->pSslCertStoreName : L"MY")))
        return ERROR_NO_SUCH_LOGON_SESSION;
    if ((cert = CertFindCertificateInStore(store, X509_ASN_ENCODING, 0, CERT_FIND_HASH, &hash, NULL)))
    {
        usable = CertGetCertificateContextProperty(cert, CERT_KEY_PROV_INFO_PROP_ID, NULL, &size);
        CertFreeCertificateContext(cert);
    }
    CertCloseStore(store, 0);
    return usable ? ERROR_SUCCESS : ERROR_NO_SUCH_LOGON_SESSION;
}

static ULONG check_ssl_param(HTTP_SERVICE_CONFIG_ID type, const HTTP_SERVICE_CONFIG_SSL_PARAM *param)
{
    if (param->SslHashLength > MAX_HASH_LENGTH || (param->SslHashLength && !param->pSslHash) ||
        (!param->SslHashLength && type != HttpServiceConfigSslCcsCertInfo) ||
        (param->pSslCertStoreName && wcslen(param->pSslCertStoreName) >= MAX_RECORD_TEXT) ||
        (param->pDefaultSslCtlIdentifier && wcslen(param->pDefaultSslCtlIdentifier) >= MAX_RECORD_TEXT) ||
        (param->pDefaultSslCtlStoreName && wcslen(param->pDefaultSslCtlStoreName) >= MAX_RECORD_TEXT))
        return ERROR_INVALID_PARAMETER;
    return type == HttpServiceConfigSSLCertInfo ? check_certificate(param) : ERROR_SUCCESS;
}

static ULONG write_text(HKEY key, const WCHAR *name, const WCHAR *text)
{
    ULONG ret;

    if (text)
        return RegSetValueExW(key, name, 0, REG_SZ, (const BYTE *)text, (wcslen(text) + 1) * sizeof(WCHAR));
    ret = RegDeleteValueW(key, name);
    return ret == ERROR_FILE_NOT_FOUND ? ERROR_SUCCESS : ret;
}

static ULONG write_number(HKEY key, const WCHAR *name, DWORD value)
{
    return RegSetValueExW(key, name, 0, REG_DWORD, (const BYTE *)&value, sizeof(value));
}

static ULONG write_ssl_param(HKEY key, const HTTP_SERVICE_CONFIG_SSL_PARAM *param)
{
    ULONG ret;

    if ((ret = RegSetValueExW(key, L"SslCertHash", 0, REG_BINARY, param->pSslHash, param->SslHashLength)) ||
        (ret = RegSetValueExW(key, L"AppId", 0, REG_BINARY, (const BYTE *)&param->AppId, sizeof(param->AppId))) ||
        (ret = write_text(key, L"SslCertStoreName", param->pSslCertStoreName)) ||
        (ret = write_number(key, L"DefaultSslCertCheckMode", param->DefaultCertCheckMode)) ||
        (ret = write_number(key, L"DefaultSslRevocationFreshnessTime", param->DefaultRevocationFreshnessTime)) ||
        (ret = write_number(key, L"DefaultSslRevocationUrlRetrievalTimeout",
                            param->DefaultRevocationUrlRetrievalTimeout)) ||
        (ret = write_text(key, L"DefaultSslCtlIdentifier", param->pDefaultSslCtlIdentifier)) ||
        (ret = write_text(key, L"DefaultSslCtlStoreName", param->pDefaultSslCtlStoreName)))
        return ret;
    return write_number(key, L"DefaultFlags", param->DefaultFlags);
}

static WCHAR *read_text(HKEY key, const WCHAR *name, WCHAR *text)
{
    DWORD size = MAX_RECORD_TEXT * sizeof(WCHAR);

    return RegGetValueW(key, NULL, name, RRF_RT_REG_SZ, NULL, text, &size) ? NULL : text;
}

static DWORD read_number(HKEY key, const WCHAR *name)
{
    DWORD value, size = sizeof(value);

    return RegGetValueW(key, NULL, name, RRF_RT_REG_DWORD, NULL, &value, &size) ? 0 : value;
}

static ULONG read_ssl_param(HKEY key, struct ssl_record *record)
{
    HTTP_SERVICE_CONFIG_SSL_PARAM *param = &record->param;
    DWORD size = sizeof(record->hash);
    ULONG ret;

    memset(record, 0, sizeof(*record));
    if ((ret = RegGetValueW(key, NULL, L"SslCertHash", RRF_RT_REG_BINARY, NULL, record->hash, &size)))
        return ret;
    param->SslHashLength = size;
    size = sizeof(param->AppId);
    if ((ret = RegGetValueW(key, NULL, L"AppId", RRF_RT_REG_BINARY, NULL, &param->AppId, &size)))
        return ret;
    param->pSslCertStoreName = read_text(key, L"SslCertStoreName", record->store);
    param->DefaultCertCheckMode = read_number(key, L"DefaultSslCertCheckMode");
    param->DefaultRevocationFreshnessTime = read_number(key, L"DefaultSslRevocationFreshnessTime");
    param->DefaultRevocationUrlRetrievalTimeout = read_number(key, L"DefaultSslRevocationUrlRetrievalTimeout");
    param->pDefaultSslCtlIdentifier = read_text(key, L"DefaultSslCtlIdentifier", record->ctl);
    param->pDefaultSslCtlStoreName = read_text(key, L"DefaultSslCtlStoreName", record->ctl_store);
    param->DefaultFlags = read_number(key, L"DefaultFlags");
    return ERROR_SUCCESS;
}

static const HTTP_SERVICE_CONFIG_SSL_PARAM *ssl_set_param(HTTP_SERVICE_CONFIG_ID type, const void *config)
{
    if (type == HttpServiceConfigSSLCertInfo)
        return &((const HTTP_SERVICE_CONFIG_SSL_SET *)config)->ParamDesc;
    if (type == HttpServiceConfigSslSniCertInfo)
        return &((const HTTP_SERVICE_CONFIG_SSL_SNI_SET *)config)->ParamDesc;
    return &((const HTTP_SERVICE_CONFIG_SSL_CCS_SET *)config)->ParamDesc;
}

static ULONG set_ssl_record(HTTP_SERVICE_CONFIG_ID type, const void *config, BOOL update)
{
    const HTTP_SERVICE_CONFIG_SSL_PARAM *param = ssl_set_param(type, config);
    WCHAR name[MAX_RECORD_NAME];
    struct config_lock lock;
    DWORD disposition;
    HKEY store, key;
    ULONG ret;

    if ((ret = ssl_record_name(type, config, name)) || (ret = check_ssl_param(type, param)))
        return ret;
    if ((ret = open_config_key(ssl_store_name(type), KEY_CREATE_SUB_KEY, !update, &store)))
        return ret;
    /* A record has many values: those of two writers must not mix, and a failed one may only delete its own record */
    if ((ret = lock_config(&lock)))
    {
        RegCloseKey(store);
        return ret;
    }

    if (update)
    {
        ret = RegOpenKeyExW(store, name, 0, KEY_SET_VALUE, &key);
    }
    else
    {
        ret = RegCreateKeyExW(store, name, 0, NULL, 0, KEY_SET_VALUE, NULL, &key, &disposition);
        if (!ret && disposition == REG_OPENED_EXISTING_KEY)
        {
            RegCloseKey(key);
            ret = ERROR_ALREADY_EXISTS;
        }
    }
    if (!ret)
    {
        ret = write_ssl_param(key, param);
        RegCloseKey(key);
        if (ret && !update)
            RegDeleteKeyW(store, name);
    }
    unlock_config(&lock);
    RegCloseKey(store);
    return ret;
}

static ULONG delete_ssl_record(HTTP_SERVICE_CONFIG_ID type, const void *config)
{
    WCHAR name[MAX_RECORD_NAME];
    struct config_lock lock;
    HKEY store, key;
    ULONG ret;

    if ((ret = ssl_record_name(type, config, name)))
        return ret;
    if ((ret = open_config_key(ssl_store_name(type), KEY_ENUMERATE_SUB_KEYS, FALSE, &store)))
        return ret;
    /* Without the right to delete the record there is no right to the lock either, so this gives the error */
    if (!(ret = RegOpenKeyExW(store, name, 0, DELETE, &key)))
    {
        RegCloseKey(key);
        if (!(ret = lock_config(&lock)))
        {
            ret = RegDeleteKeyW(store, name);
            unlock_config(&lock);
        }
    }
    RegCloseKey(store);
    return ret;
}

static ULONG pack_ssl_record(HTTP_SERVICE_CONFIG_ID type, WCHAR *name, struct ssl_record *record,
        void *buffer, ULONG size, ULONG *ret_length)
{
    struct packer packer = {buffer, size};
    union
    {
        HTTP_SERVICE_CONFIG_SSL_SET ssl;
        HTTP_SERVICE_CONFIG_SSL_SNI_SET sni;
        HTTP_SERVICE_CONFIG_SSL_CCS_SET ccs;
    } set;
    HTTP_SERVICE_CONFIG_SSL_PARAM *param = &record->param;
    SOCKADDR_STORAGE address;
    SOCKADDR_IN *in = (SOCKADDR_IN *)&address;
    WCHAR *port;

    if (type == HttpServiceConfigSslSniCertInfo)
    {
        if (!(port = wcsrchr(name, ':')))
            return ERROR_INVALID_DATA;
        *port++ = 0;
        memset(&address, 0, sizeof(address));
        in->sin_family = AF_INET;
        in->sin_port = _byteswap_ushort((USHORT)wcstoul(port, NULL, 10));
    }
    else if (!parse_address(name, &address))
    {
        return ERROR_INVALID_DATA;
    }

    memset(&set, 0, sizeof(set));
    packer.used = type == HttpServiceConfigSSLCertInfo ? sizeof(set.ssl) :
                  type == HttpServiceConfigSslSniCertInfo ? sizeof(set.sni) : sizeof(set.ccs);
    size = packer.used;
    if (type == HttpServiceConfigSSLCertInfo)
        set.ssl.KeyDesc.pIpPort = pack(&packer, &address, sizeof(address));
    else if (type == HttpServiceConfigSslSniCertInfo)
        set.sni.KeyDesc.Host = pack_string(&packer, name);

    param->pSslHash = param->SslHashLength ? pack(&packer, record->hash, param->SslHashLength) : NULL;
    param->pSslCertStoreName = pack_string(&packer, param->pSslCertStoreName);
    param->pDefaultSslCtlIdentifier = pack_string(&packer, param->pDefaultSslCtlIdentifier);
    param->pDefaultSslCtlStoreName = pack_string(&packer, param->pDefaultSslCtlStoreName);

    if (type == HttpServiceConfigSSLCertInfo)
    {
        set.ssl.ParamDesc = *param;
    }
    else if (type == HttpServiceConfigSslSniCertInfo)
    {
        set.sni.KeyDesc.IpPort = address;
        set.sni.ParamDesc = *param;
    }
    else
    {
        set.ccs.KeyDesc.LocalAddress = address;
        set.ccs.ParamDesc = *param;
    }
    return finish_pack(&packer, &set, size, ret_length);
}

static ULONG query_ssl_record(HTTP_SERVICE_CONFIG_ID type, const void *query, void *buffer, ULONG size,
        ULONG *ret_length)
{
    HTTP_SERVICE_CONFIG_QUERY_TYPE mode = *(const HTTP_SERVICE_CONFIG_QUERY_TYPE *)query;
    WCHAR name[MAX_RECORD_NAME];
    struct ssl_record *record;
    const void *key_desc;
    DWORD token, length = ARRAYSIZE(name);
    HKEY store, key;
    ULONG ret;

    if (type == HttpServiceConfigSSLCertInfo)
    {
        key_desc = &((const HTTP_SERVICE_CONFIG_SSL_QUERY *)query)->KeyDesc;
        token = ((const HTTP_SERVICE_CONFIG_SSL_QUERY *)query)->dwToken;
    }
    else if (type == HttpServiceConfigSslSniCertInfo)
    {
        key_desc = &((const HTTP_SERVICE_CONFIG_SSL_SNI_QUERY *)query)->KeyDesc;
        token = ((const HTTP_SERVICE_CONFIG_SSL_SNI_QUERY *)query)->dwToken;
    }
    else
    {
        key_desc = &((const HTTP_SERVICE_CONFIG_SSL_CCS_QUERY *)query)->KeyDesc;
        token = ((const HTTP_SERVICE_CONFIG_SSL_CCS_QUERY *)query)->dwToken;
    }

    if (mode != HttpServiceConfigQueryExact && mode != HttpServiceConfigQueryNext)
        return ERROR_INVALID_PARAMETER;
    if (mode == HttpServiceConfigQueryExact && (ret = ssl_record_name(type, key_desc, name)))
        return ret;

    if (!(ret = open_config_key(ssl_store_name(type), KEY_ENUMERATE_SUB_KEYS, FALSE, &store)))
    {
        if (mode == HttpServiceConfigQueryNext)
            ret = RegEnumKeyExW(store, token, name, &length, NULL, NULL, NULL, NULL);
        if (!ret)
            ret = RegOpenKeyExW(store, name, 0, KEY_QUERY_VALUE, &key);
        RegCloseKey(store);
    }
    if (ret == ERROR_FILE_NOT_FOUND && mode == HttpServiceConfigQueryNext)
        ret = ERROR_NO_MORE_ITEMS;
    if (ret)
        return ret;

    if (!(record = malloc(sizeof(*record))))
        ret = ERROR_OUTOFMEMORY;
    if (!ret && !(ret = read_ssl_param(key, record)))
        ret = pack_ssl_record(type, name, record, buffer, size, ret_length);
    free(record);
    RegCloseKey(key);
    return ret;
}

static ULONG set_size(HTTP_SERVICE_CONFIG_ID type)
{
    switch (type)
    {
        case HttpServiceConfigIPListenList: return sizeof(HTTP_SERVICE_CONFIG_IP_LISTEN_PARAM);
        case HttpServiceConfigUrlAclInfo: return sizeof(HTTP_SERVICE_CONFIG_URLACL_SET);
        case HttpServiceConfigSSLCertInfo: return sizeof(HTTP_SERVICE_CONFIG_SSL_SET);
        case HttpServiceConfigSslSniCertInfo: return sizeof(HTTP_SERVICE_CONFIG_SSL_SNI_SET);
        case HttpServiceConfigSslCcsCertInfo: return sizeof(HTTP_SERVICE_CONFIG_SSL_CCS_SET);
        default: return 0;
    }
}

static ULONG query_size(HTTP_SERVICE_CONFIG_ID type)
{
    switch (type)
    {
        case HttpServiceConfigUrlAclInfo: return sizeof(HTTP_SERVICE_CONFIG_URLACL_QUERY);
        case HttpServiceConfigSSLCertInfo: return sizeof(HTTP_SERVICE_CONFIG_SSL_QUERY);
        case HttpServiceConfigSslSniCertInfo: return sizeof(HTTP_SERVICE_CONFIG_SSL_SNI_QUERY);
        case HttpServiceConfigSslCcsCertInfo: return sizeof(HTTP_SERVICE_CONFIG_SSL_CCS_QUERY);
        default: return 0;
    }
}

ULONG change_config_record(HTTP_SERVICE_CONFIG_ID type, const void *config, ULONG length, enum config_change change)
{
    ULONG size = set_size(type);

    if (!size)
    {
        FIXME("Unhandled configuration type %d.\n", type);
        return ERROR_CALL_NOT_IMPLEMENTED;
    }
    if (!config)
        return ERROR_INVALID_PARAMETER;
    if (length < size)
        return ERROR_INSUFFICIENT_BUFFER;

    if (type == HttpServiceConfigIPListenList)
    {
        /* http.sys reads the list when a port is opened. Ports that are open keep their addresses. */
        return change_listen_list(config, change != CONFIG_DELETE);
    }
    if (type == HttpServiceConfigUrlAclInfo)
        return change == CONFIG_SET ? set_url_acl(config) : delete_url_acl(config);
    if (change == CONFIG_DELETE)
        return delete_ssl_record(type, config);
    return set_ssl_record(type, config, change == CONFIG_UPDATE);
}

ULONG query_config_record(HTTP_SERVICE_CONFIG_ID type, const void *query, ULONG query_length, void *buffer,
        ULONG size, ULONG *ret_length)
{
    if (ret_length)
        *ret_length = 0;
    if (type == HttpServiceConfigIPListenList)
        return query_listen_list(buffer, size, ret_length);
    if (!query_size(type))
    {
        FIXME("Unhandled configuration type %d.\n", type);
        return ERROR_CALL_NOT_IMPLEMENTED;
    }
    if (!query || query_length < query_size(type))
        return ERROR_INVALID_PARAMETER;
    if (type == HttpServiceConfigUrlAclInfo)
        return query_url_acl(query, buffer, size, ret_length);
    return query_ssl_record(type, query, buffer, size, ret_length);
}

/***********************************************************************
 *        HttpUpdateServiceConfiguration     (HTTPAPI.@)
 */
ULONG WINAPI HttpUpdateServiceConfiguration(HANDLE handle, HTTP_SERVICE_CONFIG_ID type, void *config,
        ULONG length, OVERLAPPED *ovl)
{
    TRACE("handle %p, type %d, config %p, length %lu, ovl %p.\n", handle, type, config, length, ovl);

    if (handle || ovl || !ssl_store_name(type))
        return ERROR_INVALID_PARAMETER;
    return change_config_record(type, config, length, CONFIG_UPDATE);
}
