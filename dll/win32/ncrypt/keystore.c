/*
 * PROJECT:     LiberNT Cryptography
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Persisted key files of the software key storage provider
 * COPYRIGHT:   Copyright 2026 Ahmed ARIF <arif.ing@outlook.com>
 */

#include <stdarg.h>
#include <stdlib.h>
#include <stdio.h>
#include <wchar.h>

#include "ntstatus.h"
#define WIN32_NO_STATUS
#include "windef.h"
#include "winbase.h"
#include "winreg.h"
#include "sddl.h"
#include "wincrypt.h"
#include "ncrypt.h"
#include "bcrypt.h"
#include "ncrypt_internal.h"
#include "keystore.h"
#include "wine/debug.h"

WINE_DEFAULT_DEBUG_CHANNEL(ncrypt);

#define KEYSTORE_MAGIC 0x4B544E4C
#define KEYSTORE_VERSION 1
#define KEYSTORE_UNIQUE_LENGTH 65
#define KEYSTORE_PROPERTY_CUSTOM 1

struct keystore_enum_state
{
    DWORD magic;
    DWORD index;
};

struct keystore_header
{
    DWORD magic;
    DWORD version;
    DWORD name_size;
    DWORD algorithm_size;
    DWORD length;
    DWORD export_policy;
    DWORD key_usage;
    DWORD protected_size;
};

/* one stored property: this header, the name with its terminator, then the value */
struct keystore_property
{
    DWORD flags;
    DWORD name_size;
    DWORD value_size;
};

union user_buffer
{
    TOKEN_USER token;
    BYTE data[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE];
};

static BOOL current_user(union user_buffer *user)
{
    HANDLE token;
    DWORD size;
    BOOL ret;

    if (!OpenThreadToken(GetCurrentThread(), TOKEN_QUERY, TRUE, &token) &&
        (GetLastError() != ERROR_NO_TOKEN || !OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)))
        return FALSE;
    ret = GetTokenInformation(token, TokenUser, user, sizeof(*user), &size);
    CloseHandle(token);
    return ret;
}

/* SYSTEM, the administrators and the creator; nothing comes from the folder above */
static PSECURITY_DESCRIPTOR key_file_security(PSID creator, BOOL directory)
{
    const WCHAR *inherit = directory ? L"OICI" : L"";
    PSECURITY_DESCRIPTOR security = NULL;
    WCHAR sddl[320], *sid;

    if (!ConvertSidToStringSidW(creator, &sid))
        return NULL;
    if (swprintf(sddl, ARRAYSIZE(sddl), L"D:P(A;%ls;FA;;;SY)(A;%ls;FA;;;BA)(A;%ls;FA;;;%ls)", inherit, inherit, inherit,
                 sid) > 0 &&
        !ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, SDDL_REVISION_1, &security, NULL))
        security = NULL;
    LocalFree(sid);
    return security;
}

/* every user may add a machine key and list the folder, only administrators may touch the keys of others */
static PSECURITY_DESCRIPTOR folder_security(BOOL machine)
{
    static const WCHAR machine_sddl[] = L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;;0x1200ab;;;AU)";
    union user_buffer user;
    PSECURITY_DESCRIPTOR security = NULL;

    if (!machine)
        return current_user(&user) ? key_file_security(user.token.User.Sid, TRUE) : NULL;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(machine_sddl, SDDL_REVISION_1, &security, NULL))
        return NULL;
    return security;
}

/* replaces the inherited rights that older versions left on machine keys, as far as the caller may */
static void protect_existing(const WCHAR *path, HANDLE file, PSECURITY_DESCRIPTOR security)
{
    SECURITY_DESCRIPTOR_CONTROL control;
    PSECURITY_DESCRIPTOR present;
    DWORD size = 0, revision;
    HANDLE writable;

    GetKernelObjectSecurity(file, DACL_SECURITY_INFORMATION, NULL, 0, &size);
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || !(present = malloc(size)))
        return;
    if (GetKernelObjectSecurity(file, DACL_SECURITY_INFORMATION, present, size, &size) &&
        GetSecurityDescriptorControl(present, &control, &revision) && !(control & SE_DACL_PROTECTED))
    {
        writable = CreateFileW(path, WRITE_DAC, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                               OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
        if (writable != INVALID_HANDLE_VALUE)
        {
            if (!SetKernelObjectSecurity(writable, DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION,
                                         security))
                WARN("old rights stay on %s, error %lu\n", debugstr_w(path), GetLastError());
            CloseHandle(writable);
        }
    }
    free(present);
}

/* FAT keeps no owners: there is nothing to check and nothing to protect */
static BOOL volume_has_owners(const WCHAR *path)
{
    WCHAR volume[MAX_PATH];
    DWORD flags;

    return !GetVolumePathNameW(path, volume, ARRAYSIZE(volume)) ||
           !GetVolumeInformationW(volume, NULL, 0, NULL, NULL, &flags, NULL, 0) || (flags & FILE_PERSISTENT_ACLS);
}

/* any user can put a file into the machine folder: only administrators, SYSTEM and the caller are believed */
static BOOL machine_file_trusted(const WCHAR *path, HANDLE file)
{
    union user_buffer user;
    PSECURITY_DESCRIPTOR security, wanted;
    BOOL trusted = FALSE, defaulted;
    PSID owner = NULL;
    DWORD size = 0;

    if (!volume_has_owners(path))
        return TRUE;
    GetKernelObjectSecurity(file, OWNER_SECURITY_INFORMATION, NULL, 0, &size);
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || !(security = malloc(size)))
        return FALSE;
    if (GetKernelObjectSecurity(file, OWNER_SECURITY_INFORMATION, security, size, &size) &&
        GetSecurityDescriptorOwner(security, &owner, &defaulted) && owner)
        trusted = IsWellKnownSid(owner, WinLocalSystemSid) || IsWellKnownSid(owner, WinBuiltinAdministratorsSid) ||
                  (current_user(&user) && EqualSid(owner, user.token.User.Sid));
    if (trusted && (wanted = key_file_security(owner, FALSE)))
    {
        protect_existing(path, file, wanted);
        LocalFree(wanted);
    }
    free(security);
    return trusted;
}

static BOOL create_key_folder(const WCHAR *path, BOOL machine)
{
    SECURITY_ATTRIBUTES attributes = { sizeof(attributes) };
    HANDLE folder;
    BOOL ret;

    if (!(attributes.lpSecurityDescriptor = folder_security(machine)))
        return FALSE;
    ret = CreateDirectoryW(path, &attributes);
    if (!ret && (ret = GetLastError() == ERROR_ALREADY_EXISTS) && machine)
    {
        folder = CreateFileW(path, READ_CONTROL, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                             OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
        if (folder != INVALID_HANDLE_VALUE)
        {
            protect_existing(path, folder, attributes.lpSecurityDescriptor);
            CloseHandle(folder);
        }
    }
    LocalFree(attributes.lpSecurityDescriptor);
    return ret;
}

static BOOL keystore_directory(BOOL machine, WCHAR *path, DWORD count, BOOL create)
{
    static const WCHAR suffix[] = L"\\Microsoft\\Crypto\\Keys";
    DWORD length;
    WCHAR *p;

    length = GetEnvironmentVariableW(machine ? L"ALLUSERSPROFILE" : L"APPDATA", path, count);
    if (!length || length >= count)
    {
        if (machine)
            return FALSE;
        length = GetEnvironmentVariableW(L"USERPROFILE", path, count);
        if (!length || length + 17 >= count)
            return FALSE;
        wcscat(path, L"\\AppData\\Roaming");
        length = wcslen(path);
    }
    if (length + ARRAYSIZE(suffix) >= count)
        return FALSE;
    wcscat(path, suffix);
    if (!create)
        return TRUE;
    for (p = path + length + 1; *p; p++)
    {
        if (*p != L'\\')
            continue;
        *p = 0;
        CreateDirectoryW(path, NULL);
        *p = L'\\';
    }
    return create_key_folder(path, machine);
}

HANDLE keystore_watch(BOOL machine)
{
    WCHAR path[MAX_PATH];

    if (!keystore_directory(machine, path, ARRAYSIZE(path), TRUE))
        return INVALID_HANDLE_VALUE;
    return FindFirstChangeNotificationW(path, FALSE, FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_SIZE |
                                        FILE_NOTIFY_CHANGE_LAST_WRITE);
}

BOOL keystore_unique_name(const WCHAR *name, WCHAR *unique, DWORD count)
{
    BYTE digest[32];
    WCHAR *lower;
    size_t size;
    DWORD i;

    if (count < KEYSTORE_UNIQUE_LENGTH || !(lower = wcsdup(name)))
        return FALSE;
    for (i = 0; lower[i]; i++)
        lower[i] = towlower(lower[i]);
    size = wcslen(lower) * sizeof(WCHAR);
    if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, NULL, 0, (UCHAR *)lower, (ULONG)size, digest, sizeof(digest)))
    {
        free(lower);
        return FALSE;
    }
    free(lower);
    for (i = 0; i < sizeof(digest); i++)
        swprintf(unique + i * 2, 3, L"%02x", digest[i]);
    return TRUE;
}

static BOOL keystore_path(const WCHAR *name, BOOL machine, BOOL create, WCHAR *path, DWORD count)
{
    WCHAR unique[KEYSTORE_UNIQUE_LENGTH];
    size_t length;

    if (!keystore_unique_name(name, unique, ARRAYSIZE(unique)) || !keystore_directory(machine, path, count, create))
        return FALSE;
    length = wcslen(path);
    if (length + 1 + wcslen(unique) >= count)
        return FALSE;
    path[length] = L'\\';
    wcscpy(path + length + 1, unique);
    return TRUE;
}

static BYTE *read_file(const WCHAR *path, BOOL machine, DWORD *size)
{
    HANDLE file;
    BYTE *data = NULL;
    DWORD read;

    *size = 0;
    file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (file == INVALID_HANDLE_VALUE)
        return NULL;
    if (machine && !machine_file_trusted(path, file))
    {
        WARN("%s has an untrusted owner\n", debugstr_w(path));
        CloseHandle(file);
        return NULL;
    }
    *size = GetFileSize(file, NULL);
    if (*size != INVALID_FILE_SIZE && *size >= sizeof(struct keystore_header) && (data = malloc(*size)) &&
        (!ReadFile(file, data, *size, &read, NULL) || read != *size))
    {
        free(data);
        data = NULL;
    }
    CloseHandle(file);
    return data;
}

static const struct keystore_header *parse_header(const BYTE *data, DWORD size, const WCHAR **name,
                                                  const WCHAR **algorithm, const BYTE **protected)
{
    const struct keystore_header *header = (const struct keystore_header *)data;
    ULONGLONG needed;

    if (!data || size < sizeof(*header) || header->magic != KEYSTORE_MAGIC || header->version != KEYSTORE_VERSION)
        return NULL;
    needed = sizeof(*header) + (ULONGLONG)header->name_size + header->algorithm_size + header->protected_size;
    if (needed > size || header->name_size < sizeof(WCHAR) || header->algorithm_size < sizeof(WCHAR) ||
        header->name_size % sizeof(WCHAR) || header->algorithm_size % sizeof(WCHAR))
        return NULL;
    *name = (const WCHAR *)(data + sizeof(*header));
    *algorithm = (const WCHAR *)(data + sizeof(*header) + header->name_size);
    *protected = data + sizeof(*header) + header->name_size + header->algorithm_size;
    if ((*name)[header->name_size / sizeof(WCHAR) - 1] || (*algorithm)[header->algorithm_size / sizeof(WCHAR) - 1])
        return NULL;
    return header;
}

SECURITY_STATUS keystore_exists(const WCHAR *name, BOOL machine)
{
    WCHAR path[MAX_PATH];

    if (!keystore_path(name, machine, FALSE, path, ARRAYSIZE(path)))
        return NTE_BAD_KEYSET;
    return GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES ? NTE_BAD_KEYSET : ERROR_SUCCESS;
}

/* the standard properties that outlive the handle; the UI policy and the PIN do not */
BOOL keystore_can_persist(const WCHAR *name)
{
    return !wcscmp(name, NCRYPT_USE_CONTEXT_PROPERTY) || !wcscmp(name, NCRYPT_CERTIFICATE_PROPERTY);
}

SECURITY_STATUS keystore_pack_properties(const struct object *object, struct keystore_record *record)
{
    struct keystore_property entry;
    ULONGLONG size = 0;
    BYTE *output;
    DWORD i;

    for (i = 0; i < object->num_properties; i++)
        if (object->properties[i].custom || object->properties[i].persist)
            size += sizeof(entry) + (wcslen(object->properties[i].key) + 1) * sizeof(WCHAR) +
                    object->properties[i].value_size;
    if (!size)
        return ERROR_SUCCESS;
    if (size > MAXLONG)
        return NTE_INVALID_PARAMETER;
    if (!(output = record->properties = malloc((size_t)size)))
        return NTE_NO_MEMORY;
    record->properties_size = (DWORD)size;
    for (i = 0; i < object->num_properties; i++)
    {
        const struct object_property *property = &object->properties[i];

        if (!property->custom && !property->persist)
            continue;
        entry.flags = property->custom ? KEYSTORE_PROPERTY_CUSTOM : 0;
        entry.name_size = (DWORD)((wcslen(property->key) + 1) * sizeof(WCHAR));
        entry.value_size = property->value_size;
        memcpy(output, &entry, sizeof(entry));
        memcpy(output + sizeof(entry), property->key, entry.name_size);
        memcpy(output + sizeof(entry) + entry.name_size, property->value, entry.value_size);
        output += sizeof(entry) + entry.name_size + entry.value_size;
    }
    return ERROR_SUCCESS;
}

SECURITY_STATUS keystore_unpack_properties(const struct keystore_record *record, struct object *object)
{
    const BYTE *input = record->properties;
    DWORD left = record->properties_size;
    struct keystore_property entry;
    SECURITY_STATUS status;
    BOOL custom;
    WCHAR *name;

    while (left)
    {
        if (left < sizeof(entry))
            return NTE_BAD_DATA;
        memcpy(&entry, input, sizeof(entry));
        input += sizeof(entry);
        left -= sizeof(entry);
        if (entry.name_size < sizeof(WCHAR) || entry.name_size % sizeof(WCHAR) || entry.name_size > left ||
            entry.value_size > left - entry.name_size)
            return NTE_BAD_DATA;
        if (!(name = malloc(entry.name_size)))
            return NTE_NO_MEMORY;
        memcpy(name, input, entry.name_size);
        custom = !!(entry.flags & KEYSTORE_PROPERTY_CUSTOM);
        /* a damaged file must not replace the properties that describe the key itself */
        if (name[entry.name_size / sizeof(WCHAR) - 1] || (!custom && !keystore_can_persist(name)))
            status = NTE_BAD_DATA;
        else
            status = store_object_property(object, name, input + entry.name_size, entry.value_size, custom);
        free(name);
        if (status)
            return status;
        if (!custom)
            object->properties[object->num_properties - 1].persist = TRUE;
        input += entry.name_size + entry.value_size;
        left -= entry.name_size + entry.value_size;
    }
    return ERROR_SUCCESS;
}

/* writes a new file and renames it, so that a failure never leaves a key half written */
static SECURITY_STATUS replace_file(const WCHAR *path, BOOL overwrite, const BYTE *data, DWORD size)
{
    union user_buffer user;
    SECURITY_ATTRIBUTES attributes = { sizeof(attributes) };
    WCHAR temporary[MAX_PATH];
    SECURITY_STATUS status = ERROR_SUCCESS;
    DWORD written, error;
    ULONGLONG random;
    HANDLE file;

    if (BCryptGenRandom(NULL, (UCHAR *)&random, sizeof(random), BCRYPT_USE_SYSTEM_PREFERRED_RNG) ||
        swprintf(temporary, ARRAYSIZE(temporary), L"%ls.%I64x", path, random) < 0 ||
        !current_user(&user) ||
        !(attributes.lpSecurityDescriptor = key_file_security(user.token.User.Sid, FALSE)))
        return NTE_INTERNAL_ERROR;
    /* never into a file that somebody else prepared: it would keep its owner and rights */
    file = CreateFileW(temporary, GENERIC_WRITE, 0, &attributes, CREATE_NEW, FILE_ATTRIBUTE_SYSTEM, NULL);
    LocalFree(attributes.lpSecurityDescriptor);
    if (file == INVALID_HANDLE_VALUE)
        return NTE_INTERNAL_ERROR;
    if (!WriteFile(file, data, size, &written, NULL) || written != size || !FlushFileBuffers(file))
        status = NTE_INTERNAL_ERROR;
    CloseHandle(file);
    if (!status && !MoveFileExW(temporary, path, overwrite ? MOVEFILE_REPLACE_EXISTING : 0))
    {
        error = GetLastError();
        status = error == ERROR_FILE_EXISTS || error == ERROR_ALREADY_EXISTS ? NTE_EXISTS : NTE_INTERNAL_ERROR;
    }
    if (status)
        DeleteFileW(temporary);
    return status;
}

SECURITY_STATUS keystore_write(const WCHAR *name, BOOL machine, BOOL overwrite, const struct keystore_record *record)
{
    struct keystore_header header;
    DATA_BLOB plain, protected = {0};
    WCHAR path[MAX_PATH];
    SECURITY_STATUS status;
    ULONGLONG total;
    DWORD size;
    BYTE *data;

    if (!keystore_path(name, machine, TRUE, path, ARRAYSIZE(path)))
        return NTE_INTERNAL_ERROR;
    plain.pbData = record->blob;
    plain.cbData = record->blob_size;
    if (!CryptProtectData(&plain, NULL, NULL, NULL, NULL,
                          CRYPTPROTECT_UI_FORBIDDEN | (machine ? CRYPTPROTECT_LOCAL_MACHINE : 0), &protected))
        return NTE_INTERNAL_ERROR;
    header.magic = KEYSTORE_MAGIC;
    header.version = KEYSTORE_VERSION;
    header.name_size = (DWORD)((wcslen(name) + 1) * sizeof(WCHAR));
    header.algorithm_size = (DWORD)((wcslen(record->algorithm) + 1) * sizeof(WCHAR));
    header.length = record->length;
    header.export_policy = record->export_policy;
    header.key_usage = record->key_usage;
    header.protected_size = protected.cbData;
    size = sizeof(header) + header.name_size + header.algorithm_size + header.protected_size;
    total = (ULONGLONG)size + record->properties_size;
    if (total > MAXLONG || !(data = malloc((size_t)total)))
    {
        LocalFree(protected.pbData);
        return NTE_NO_MEMORY;
    }
    memcpy(data, &header, sizeof(header));
    memcpy(data + sizeof(header), name, header.name_size);
    memcpy(data + sizeof(header) + header.name_size, record->algorithm, header.algorithm_size);
    memcpy(data + sizeof(header) + header.name_size + header.algorithm_size, protected.pbData, protected.cbData);
    if (record->properties_size)
        memcpy(data + size, record->properties, record->properties_size);
    SecureZeroMemory(protected.pbData, protected.cbData);
    LocalFree(protected.pbData);
    status = replace_file(path, overwrite, data, (DWORD)total);
    free(data);
    return status;
}

SECURITY_STATUS keystore_read(const WCHAR *name, BOOL machine, struct keystore_record *record)
{
    const struct keystore_header *header;
    const WCHAR *stored_name, *algorithm;
    const BYTE *protected_data;
    DATA_BLOB protected, plain = {0};
    WCHAR path[MAX_PATH];
    SECURITY_STATUS status = NTE_BAD_KEYSET;
    BYTE *data;
    DWORD size, used;

    memset(record, 0, sizeof(*record));
    if (!keystore_path(name, machine, FALSE, path, ARRAYSIZE(path)) || !(data = read_file(path, machine, &size)))
        return NTE_BAD_KEYSET;
    if ((header = parse_header(data, size, &stored_name, &algorithm, &protected_data)) && !lstrcmpiW(stored_name, name))
    {
        protected.pbData = (BYTE *)protected_data;
        protected.cbData = header->protected_size;
        used = (DWORD)(protected_data - data) + header->protected_size;
        record->properties_size = size - used;
        if (size > used && !(record->properties = malloc(size - used)))
        {
            free(data);
            keystore_free_record(record);
            return NTE_NO_MEMORY;
        }
        if (size > used)
            memcpy(record->properties, data + used, size - used);
        status = NTE_BAD_DATA;
        if (CryptUnprotectData(&protected, NULL, NULL, NULL, NULL, CRYPTPROTECT_UI_FORBIDDEN, &plain))
        {
            if ((record->algorithm = wcsdup(algorithm)) && (record->blob = malloc(plain.cbData)))
            {
                memcpy(record->blob, plain.pbData, plain.cbData);
                record->blob_size = plain.cbData;
                record->length = header->length;
                record->export_policy = header->export_policy;
                record->key_usage = header->key_usage;
                status = ERROR_SUCCESS;
            }
            else
            {
                status = NTE_NO_MEMORY;
            }
            SecureZeroMemory(plain.pbData, plain.cbData);
            LocalFree(plain.pbData);
        }
    }
    free(data);
    if (status)
        keystore_free_record(record);
    return status;
}

void keystore_free_record(struct keystore_record *record)
{
    if (record->blob)
        SecureZeroMemory(record->blob, record->blob_size);
    free(record->blob);
    free(record->properties);
    free(record->algorithm);
    memset(record, 0, sizeof(*record));
}

SECURITY_STATUS keystore_delete(const WCHAR *name, BOOL machine)
{
    WCHAR path[MAX_PATH];

    if (!keystore_path(name, machine, FALSE, path, ARRAYSIZE(path)))
        return NTE_BAD_KEYSET;
    return DeleteFileW(path) ? ERROR_SUCCESS : NTE_BAD_KEYSET;
}

SECURITY_STATUS keystore_enum(BOOL machine, void **state, NCryptKeyName **key_name)
{
    struct keystore_enum_state *enum_state;
    const struct keystore_header *header;
    const WCHAR *name, *algorithm;
    const BYTE *protected_data;
    WCHAR directory[MAX_PATH], path[MAX_PATH];
    WIN32_FIND_DATAW find;
    NCryptKeyName *result;
    DWORD skip, size;
    HANDLE handle;
    BYTE *data;

    if (!key_name || !state)
        return NTE_INVALID_PARAMETER;
    *key_name = NULL;
    enum_state = *state;
    if (enum_state && enum_state->magic != KEYSTORE_MAGIC)
        return NTE_INVALID_PARAMETER;
    if (!enum_state)
    {
        if (!(enum_state = calloc(1, sizeof(*enum_state))))
            return NTE_NO_MEMORY;
        enum_state->magic = KEYSTORE_MAGIC;
        *state = enum_state;
    }
    if (!keystore_directory(machine, directory, ARRAYSIZE(directory), FALSE) ||
        wcslen(directory) + 3 >= ARRAYSIZE(path))
        return NTE_NO_MORE_ITEMS;
    swprintf(path, ARRAYSIZE(path), L"%ls\\*", directory);
    if ((handle = FindFirstFileW(path, &find)) == INVALID_HANDLE_VALUE)
        return NTE_NO_MORE_ITEMS;
    skip = enum_state->index;
    do
    {
        if (find.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY || wcslen(find.cFileName) != KEYSTORE_UNIQUE_LENGTH - 1 ||
            wcslen(directory) + 1 + wcslen(find.cFileName) >= ARRAYSIZE(path))
            continue;
        swprintf(path, ARRAYSIZE(path), L"%ls\\%ls", directory, find.cFileName);
        if (!(data = read_file(path, machine, &size)))
            continue;
        if ((header = parse_header(data, size, &name, &algorithm, &protected_data)))
        {
            if (skip)
            {
                skip--;
            }
            else if ((result = malloc(sizeof(*result) + header->name_size + header->algorithm_size)))
            {
                result->pszName = (WCHAR *)(result + 1);
                result->pszAlgid = (WCHAR *)((BYTE *)result->pszName + header->name_size);
                memcpy(result->pszName, name, header->name_size);
                memcpy(result->pszAlgid, algorithm, header->algorithm_size);
                result->dwLegacyKeySpec = 0;
                result->dwFlags = machine ? NCRYPT_MACHINE_KEY_FLAG : 0;
                free(data);
                FindClose(handle);
                enum_state->index++;
                *key_name = result;
                return ERROR_SUCCESS;
            }
            else
            {
                free(data);
                FindClose(handle);
                return NTE_NO_MEMORY;
            }
        }
        free(data);
    } while (FindNextFileW(handle, &find));
    FindClose(handle);
    return NTE_NO_MORE_ITEMS;
}
