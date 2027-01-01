/*
 * PROJECT:     LiberNT Setup API
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     INF signature checks, version information and WMI security
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "setupapi_private.h"

#define MAX_HASH_SIZE 64

typedef struct _INF_SIGNER
{
    WCHAR Catalog[MAX_PATH];
    WCHAR Name[MAX_PATH];
    WCHAR Version[MAX_PATH];
    DWORD Score;
} INF_SIGNER;

static BOOL
IsTrustedPublisher(
    IN PCCERT_CONTEXT Certificate)
{
    static const DWORD Locations[] = { CERT_SYSTEM_STORE_LOCAL_MACHINE, CERT_SYSTEM_STORE_CURRENT_USER };
    PCCERT_CONTEXT Found = NULL;
    HCERTSTORE Store;
    DWORD i;

    for (i = 0; i < ARRAYSIZE(Locations) && !Found; i++)
    {
        Store = CertOpenStore(CERT_STORE_PROV_SYSTEM_W, 0, 0,
                              Locations[i] | CERT_STORE_READONLY_FLAG | CERT_STORE_OPEN_EXISTING_FLAG, L"TrustedPublisher");
        if (!Store)
            continue;
        Found = CertFindCertificateInStore(Store, X509_ASN_ENCODING, 0, CERT_FIND_EXISTING, Certificate, NULL);
        CertCloseStore(Store, 0);
    }
    if (!Found)
        return FALSE;
    CertFreeCertificateContext(Found);
    return TRUE;
}

static LONG
VerifyMember(
    IN HCATADMIN Admin,
    IN HANDLE File,
    IN PCWSTR InfPath,
    IN PBYTE Hash,
    IN DWORD HashSize,
    IN OUT INF_SIGNER *Signer)
{
    GUID DriverVerify = DRIVER_ACTION_VERIFY, GenericVerify = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    WCHAR Tag[MAX_HASH_SIZE * 2 + 1];
    WINTRUST_CATALOG_INFO Catalog;
    CRYPT_PROVIDER_DATA *Provider;
    CRYPT_PROVIDER_SGNR *Chain;
    CRYPT_PROVIDER_CERT *Certificate;
    DRIVER_VER_INFO Version;
    WINTRUST_DATA Data;
    LONG Result;
    DWORD i;

    for (i = 0; i < HashSize; i++)
        swprintf(&Tag[i * 2], 3, L"%02X", Hash[i]);

    ZeroMemory(&Catalog, sizeof(Catalog));
    Catalog.cbStruct = sizeof(Catalog);
    Catalog.pcwszCatalogFilePath = Signer->Catalog;
    Catalog.pcwszMemberTag = Tag;
    Catalog.pcwszMemberFilePath = InfPath;
    Catalog.hMemberFile = File;
    Catalog.pbCalculatedFileHash = Hash;
    Catalog.cbCalculatedFileHash = HashSize;
#if (NTDDI_VERSION >= NTDDI_WIN8)
    Catalog.hCatAdmin = Admin;
#endif

    ZeroMemory(&Version, sizeof(Version));
    Version.cbStruct = sizeof(Version);
    ZeroMemory(&Data, sizeof(Data));
    Data.cbStruct = sizeof(Data);
    Data.pPolicyCallbackData = &Version;
    Data.dwUIChoice = WTD_UI_NONE;
    Data.fdwRevocationChecks = WTD_REVOKE_NONE;
    Data.dwUnionChoice = WTD_CHOICE_CATALOG;
    Data.pCatalog = &Catalog;
    Data.dwStateAction = WTD_STATEACTION_VERIFY;
    Data.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL | WTD_REVOCATION_CHECK_NONE;

    Result = WinVerifyTrust((HWND)INVALID_HANDLE_VALUE, &DriverVerify, &Data);
    Data.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust((HWND)INVALID_HANDLE_VALUE, &DriverVerify, &Data);
    if (Version.pcSignerCertContext)
        CertFreeCertificateContext(Version.pcSignerCertContext);
    if (Result == ERROR_SUCCESS)
    {
        lstrcpynW(Signer->Name, Version.wszSignedBy, ARRAYSIZE(Signer->Name));
        lstrcpynW(Signer->Version, Version.wszVersion, ARRAYSIZE(Signer->Version));
        Signer->Score = SETUPAPI_GetCatalogSignerScore(Signer->Catalog);
        return ERROR_SUCCESS;
    }

    Data.pPolicyCallbackData = NULL;
    Data.hWVTStateData = NULL;
    Data.dwStateAction = WTD_STATEACTION_VERIFY;
    Result = WinVerifyTrust((HWND)INVALID_HANDLE_VALUE, &GenericVerify, &Data);
    if (Result == ERROR_SUCCESS)
    {
        Provider = WTHelperProvDataFromStateData(Data.hWVTStateData);
        Chain = Provider ? WTHelperGetProvSignerFromChain(Provider, 0, FALSE, 0) : NULL;
        Certificate = Chain ? WTHelperGetProvCertFromChain(Chain, 0) : NULL;
        Result = ERROR_AUTHENTICODE_TRUST_NOT_ESTABLISHED;
        if (Certificate && Certificate->pCert)
        {
            CertGetNameStringW(Certificate->pCert, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, NULL, Signer->Name,
                               ARRAYSIZE(Signer->Name));
            if (IsTrustedPublisher(Certificate->pCert))
                Result = ERROR_AUTHENTICODE_TRUSTED_PUBLISHER;
        }
        Signer->Score = SIGNERSCORE_AUTHENTICODE;
    }
    Data.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust((HWND)INVALID_HANDLE_VALUE, &GenericVerify, &Data);
    return Result;
}

static BOOL
IsSignedResult(
    IN LONG Result)
{
    return Result == ERROR_SUCCESS || (DWORD)Result == ERROR_AUTHENTICODE_TRUSTED_PUBLISHER ||
           (DWORD)Result == ERROR_AUTHENTICODE_TRUST_NOT_ESTABLISHED;
}

static LONG
VerifyInf(
    IN PCWSTR InfPath,
    IN BOOL Installed,
    IN OUT INF_SIGNER *Signer)
{
    static const PCWSTR Algorithms[] = { L"SHA256", L"SHA1" };
    static const GUID DriverVerify = DRIVER_ACTION_VERIFY;
    CATALOG_INFO Info = { sizeof(Info) };
    LONG Result = ERROR_NO_CATALOG_FOR_OEM_INF;
    BYTE Hash[MAX_HASH_SIZE];
    HCATADMIN Admin;
    HCATINFO Catalog;
    DWORD HashSize, i;
    HANDLE File;

    File = CreateFileW(InfPath, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (File == INVALID_HANDLE_VALUE)
        return GetLastError();

    for (i = 0; i < ARRAYSIZE(Algorithms) && !IsSignedResult(Result); i++)
    {
        if (!CryptCATAdminAcquireContext2(&Admin, &DriverVerify, Algorithms[i], NULL, 0))
        {
            Result = GetLastError();
            continue;
        }
        HashSize = sizeof(Hash);
        /* The hash starts at the file pointer, which the pass before left at the end */
        if (SetFilePointer(File, 0, NULL, FILE_BEGIN) == INVALID_SET_FILE_POINTER ||
            !CryptCATAdminCalcHashFromFileHandle2(Admin, File, &HashSize, Hash, 0))
        {
            Result = GetLastError();
        }
        else if (!Installed)
        {
            Result = VerifyMember(Admin, File, InfPath, Hash, HashSize, Signer);
        }
        else
        {
            Catalog = CryptCATAdminEnumCatalogFromHash(Admin, Hash, HashSize, 0, NULL);
            while (Catalog)
            {
                if (CryptCATCatalogInfoFromContext(Catalog, &Info, 0))
                {
                    lstrcpynW(Signer->Catalog, Info.wszCatalogFile, ARRAYSIZE(Signer->Catalog));
                    Result = VerifyMember(Admin, File, InfPath, Hash, HashSize, Signer);
                    if (IsSignedResult(Result))
                    {
                        CryptCATAdminReleaseCatalogContext(Admin, Catalog, 0);
                        break;
                    }
                }
                Catalog = CryptCATAdminEnumCatalogFromHash(Admin, Hash, HashSize, 0, &Catalog);
            }
        }
        CryptCATAdminReleaseContext(Admin, 0);
    }

    CloseHandle(File);
    return Result;
}

static LONG
FindInfCatalog(
    IN PCWSTR InfName,
    OUT PWSTR InfPath,
    OUT PBOOL Installed,
    OUT PWSTR Catalog)
{
    WCHAR Directory[MAX_PATH], Name[MAX_PATH];
    PCWSTR Opened;
    PWSTR Separator;
    HINF hInf;
    LONG Result = ERROR_SUCCESS;

    hInf = SetupOpenInfFileW(InfName, NULL, INF_STYLE_WIN4 | INF_STYLE_OLDNT, NULL);
    if (hInf == INVALID_HANDLE_VALUE)
        return GetLastError();

    Opened = PARSER_get_inf_filename(hInf);
    Separator = wcsrchr(Opened, L'\\');
    if (lstrlenW(Opened) >= MAX_PATH || !Separator)
    {
        SetupCloseInfFile(hInf);
        return ERROR_FILENAME_EXCED_RANGE;
    }
    lstrcpyW(InfPath, Opened);
    lstrcpynW(Directory, Opened, (int)(Separator - Opened) + 1);

    *Installed = SETUPAPI_IsSystemInfDirectory(Directory);
    if (!*Installed)
    {
        if (!SETUPAPI_GetInfCatalogFile(hInf, Name, ARRAYSIZE(Name)))
            Result = ERROR_NO_CATALOG_FOR_OEM_INF;
        else if (lstrlenW(Directory) + 1 + lstrlenW(Name) >= MAX_PATH)
            Result = ERROR_FILENAME_EXCED_RANGE;
        else
        {
            lstrcpyW(Catalog, Directory);
            lstrcatW(Catalog, L"\\");
            lstrcatW(Catalog, Name);
            if (GetFileAttributesW(Catalog) == INVALID_FILE_ATTRIBUTES)
                Result = GetLastError();
        }
    }
    SetupCloseInfFile(hInf);
    return Result;
}

static BOOL
CheckInfFile(
    IN PCWSTR InfName,
    IN PSP_ALTPLATFORM_INFO AltPlatformInfo OPTIONAL,
    OUT INF_SIGNER *Signer,
    OUT PBOOL Signed)
{
    WCHAR InfPath[MAX_PATH];
    BOOL Installed;
    LONG Result;

    *Signed = FALSE;
    ZeroMemory(Signer, sizeof(*Signer));
    Signer->Score = SIGNERSCORE_UNSIGNED;
    if (AltPlatformInfo)
    {
        if (AltPlatformInfo->cbSize != sizeof(SP_ALTPLATFORM_INFO_V1) &&
            AltPlatformInfo->cbSize != sizeof(SP_ALTPLATFORM_INFO_V2) &&
            AltPlatformInfo->cbSize != sizeof(SP_ALTPLATFORM_INFO_V3))
        {
            SetLastError(ERROR_INVALID_USER_BUFFER);
            return FALSE;
        }
        FIXME("The catalog is not checked against the alternate platform\n");
    }

    Result = FindInfCatalog(InfName, InfPath, &Installed, Signer->Catalog);
    if (Result == ERROR_SUCCESS)
        Result = VerifyInf(InfPath, Installed, Signer);
    *Signed = IsSignedResult(Result);
    SetLastError(Result);
    return Result == ERROR_SUCCESS;
}

/***********************************************************************
 *              SetupVerifyInfFileW (SETUPAPI.@)
 */
BOOL WINAPI
SetupVerifyInfFileW(
    IN PCWSTR InfName,
    IN PSP_ALTPLATFORM_INFO AltPlatformInfo OPTIONAL,
    OUT PSP_INF_SIGNER_INFO_W InfSignerInfo)
{
    SP_INF_SIGNER_INFO_V2_W *Info = (SP_INF_SIGNER_INFO_V2_W *)InfSignerInfo;
    INF_SIGNER *Signer;
    DWORD Error;
    BOOL Signed, ret;

    TRACE("%s %p %p\n", debugstr_w(InfName), AltPlatformInfo, InfSignerInfo);

    if (!InfName || !Info)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (Info->cbSize != sizeof(SP_INF_SIGNER_INFO_V1_W) && Info->cbSize != sizeof(SP_INF_SIGNER_INFO_V2_W))
    {
        SetLastError(ERROR_INVALID_USER_BUFFER);
        return FALSE;
    }
    Signer = MyMalloc(sizeof(*Signer));
    if (!Signer)
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }

    ret = CheckInfFile(InfName, AltPlatformInfo, Signer, &Signed);
    Error = GetLastError();
    if (Signed)
    {
        lstrcpyW(Info->CatalogFile, Signer->Catalog);
        lstrcpyW(Info->DigitalSigner, Signer->Name);
        lstrcpyW(Info->DigitalSignerVersion, Signer->Version);
        if (Info->cbSize == sizeof(SP_INF_SIGNER_INFO_V2_W))
            Info->SignerScore = Signer->Score;
    }
    MyFree(Signer);
    SetLastError(Error);
    return ret;
}

/***********************************************************************
 *              SetupVerifyInfFileA (SETUPAPI.@)
 */
BOOL WINAPI
SetupVerifyInfFileA(
    IN PCSTR InfName,
    IN PSP_ALTPLATFORM_INFO AltPlatformInfo OPTIONAL,
    OUT PSP_INF_SIGNER_INFO_A InfSignerInfo)
{
    SP_INF_SIGNER_INFO_V2_A *Info = (SP_INF_SIGNER_INFO_V2_A *)InfSignerInfo;
    INF_SIGNER *Signer;
    PWSTR InfNameW;
    DWORD Error;
    BOOL Signed, ret;

    TRACE("%s %p %p\n", debugstr_a(InfName), AltPlatformInfo, InfSignerInfo);

    if (!InfName || !Info)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (Info->cbSize != sizeof(SP_INF_SIGNER_INFO_V1_A) && Info->cbSize != sizeof(SP_INF_SIGNER_INFO_V2_A))
    {
        SetLastError(ERROR_INVALID_USER_BUFFER);
        return FALSE;
    }
    InfNameW = pSetupMultiByteToUnicode(InfName, CP_ACP);
    Signer = MyMalloc(sizeof(*Signer));
    if (!InfNameW || !Signer)
    {
        MyFree(InfNameW);
        MyFree(Signer);
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }

    ret = CheckInfFile(InfNameW, AltPlatformInfo, Signer, &Signed);
    Error = GetLastError();
    if (Signed)
    {
        if (!WideCharToMultiByte(CP_ACP, 0, Signer->Catalog, -1, Info->CatalogFile, MAX_PATH, NULL, NULL) ||
            !WideCharToMultiByte(CP_ACP, 0, Signer->Name, -1, Info->DigitalSigner, MAX_PATH, NULL, NULL) ||
            !WideCharToMultiByte(CP_ACP, 0, Signer->Version, -1, Info->DigitalSignerVersion, MAX_PATH, NULL, NULL))
        {
            Error = GetLastError();
            ret = FALSE;
        }
        if (Info->cbSize == sizeof(SP_INF_SIGNER_INFO_V2_A))
            Info->SignerScore = Signer->Score;
    }
    MyFree(InfNameW);
    MyFree(Signer);
    SetLastError(Error);
    return ret;
}

static PWSTR
ReadVersionKeys(
    IN HINF hInf,
    OUT PDWORD Length)
{
    INFCONTEXT Context;
    PWSTR List = NULL;
    DWORD Total, Size;
    BOOL Found, Fill;

    for (Fill = FALSE; ; Fill = TRUE)
    {
        Total = 0;
        for (Found = SetupFindFirstLineW(hInf, L"Version", NULL, &Context); Found; Found = SetupFindNextLine(&Context, &Context))
        {
            if (!SetupGetStringFieldW(&Context, 0, Fill ? List + Total : NULL, Fill ? *Length - Total : 0, &Size))
                goto fail;
            Total += Size;
        }
        if (Fill)
            break;
        *Length = Total + 1;
        List = MyMalloc(*Length * sizeof(WCHAR));
        if (!List)
        {
            SetLastError(ERROR_NOT_ENOUGH_MEMORY);
            return NULL;
        }
    }
    List[Total] = UNICODE_NULL;
    return List;

fail:
    MyFree(List);
    return NULL;
}

static PWSTR
ReadVersionValue(
    IN HINF hInf,
    IN PCWSTR Key,
    OUT PDWORD Length)
{
    INFCONTEXT Context;
    PWSTR Value;

    if (!SetupFindFirstLineW(hInf, L"Version", Key, &Context) ||
        !SetupGetLineTextW(&Context, NULL, NULL, NULL, NULL, 0, Length))
    {
        return NULL;
    }
    Value = MyMalloc(*Length * sizeof(WCHAR));
    if (!Value)
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    if (!SetupGetLineTextW(&Context, NULL, NULL, NULL, Value, *Length, NULL))
    {
        MyFree(Value);
        return NULL;
    }
    return Value;
}

static PWSTR
QueryInfVersion(
    IN PSP_INF_INFORMATION InfInformation,
    IN UINT InfIndex,
    IN PCWSTR Key OPTIONAL,
    OUT PDWORD Length)
{
    PWSTR Value;
    DWORD Error;
    HINF hInf;

    if (!InfInformation || InfIndex >= InfInformation->InfCount)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }

    hInf = SetupOpenInfFileW((PCWSTR)InfInformation->VersionData, NULL, INF_STYLE_WIN4 | INF_STYLE_OLDNT, NULL);
    if (hInf == INVALID_HANDLE_VALUE)
        return NULL;
    /* TODO: INFO_NEEDED: whether Windows 11 returns the values next to the keys when Key is NULL */
    Value = Key ? ReadVersionValue(hInf, Key, Length) : ReadVersionKeys(hInf, Length);
    Error = GetLastError();
    SetupCloseInfFile(hInf);
    if (!Value)
        SetLastError(Error);
    return Value;
}

static BOOL
CheckVersionBuffer(
    IN PVOID ReturnBuffer OPTIONAL,
    IN DWORD ReturnBufferSize,
    IN DWORD Length,
    OUT PDWORD RequiredSize OPTIONAL)
{
    if (RequiredSize)
        *RequiredSize = Length;
    if (ReturnBuffer && ReturnBufferSize < Length)
    {
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return FALSE;
    }
    return TRUE;
}

/***********************************************************************
 *              SetupQueryInfVersionInformationW (SETUPAPI.@)
 */
BOOL WINAPI
SetupQueryInfVersionInformationW(
    IN PSP_INF_INFORMATION InfInformation,
    IN UINT InfIndex,
    IN PCWSTR Key OPTIONAL,
    OUT PWSTR ReturnBuffer OPTIONAL,
    IN DWORD ReturnBufferSize,
    OUT PDWORD RequiredSize OPTIONAL)
{
    PWSTR Value;
    DWORD Length;
    BOOL ret;

    TRACE("%p %u %s %p %lu %p\n", InfInformation, InfIndex, debugstr_w(Key), ReturnBuffer, ReturnBufferSize,
          RequiredSize);

    if (!ReturnBuffer && ReturnBufferSize)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    Value = QueryInfVersion(InfInformation, InfIndex, Key, &Length);
    if (!Value)
        return FALSE;
    ret = CheckVersionBuffer(ReturnBuffer, ReturnBufferSize, Length, RequiredSize);
    if (ret && ReturnBuffer)
        memcpy(ReturnBuffer, Value, Length * sizeof(WCHAR));
    MyFree(Value);
    return ret;
}

/***********************************************************************
 *              SetupQueryInfVersionInformationA (SETUPAPI.@)
 */
BOOL WINAPI
SetupQueryInfVersionInformationA(
    IN PSP_INF_INFORMATION InfInformation,
    IN UINT InfIndex,
    IN PCSTR Key OPTIONAL,
    OUT PSTR ReturnBuffer OPTIONAL,
    IN DWORD ReturnBufferSize,
    OUT PDWORD RequiredSize OPTIONAL)
{
    PWSTR Value, KeyW = NULL;
    DWORD Length, LengthA;
    BOOL ret;

    if (!ReturnBuffer && ReturnBufferSize)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (Key && !(KeyW = pSetupMultiByteToUnicode(Key, CP_ACP)))
        return FALSE;
    Value = QueryInfVersion(InfInformation, InfIndex, KeyW, &Length);
    MyFree(KeyW);
    if (!Value)
        return FALSE;

    LengthA = WideCharToMultiByte(CP_ACP, 0, Value, Length, NULL, 0, NULL, NULL);
    ret = LengthA && CheckVersionBuffer(ReturnBuffer, ReturnBufferSize, LengthA, RequiredSize);
    if (ret && ReturnBuffer)
        ret = WideCharToMultiByte(CP_ACP, 0, Value, Length, ReturnBuffer, ReturnBufferSize, NULL, NULL) != 0;
    MyFree(Value);
    return ret;
}

static PWSTR
GetFieldString(
    IN PINFCONTEXT Context,
    IN DWORD Field)
{
    PWSTR Value;
    DWORD Length;

    if (!SetupGetStringFieldW(Context, Field, NULL, 0, &Length))
        return NULL;
    Value = MyMalloc(Length * sizeof(WCHAR));
    if (!Value)
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    if (!SetupGetStringFieldW(Context, Field, Value, Length, NULL))
    {
        MyFree(Value);
        return NULL;
    }
    return Value;
}

static LONG
StoreWmiSecurity(
    IN HKEY hSecurity,
    IN PCWSTR ValueName,
    IN HINF InfHandle,
    IN PCWSTR ClassSection,
    IN BOOL Clobber)
{
    PSECURITY_DESCRIPTOR Descriptor;
    INFCONTEXT Context;
    PWSTR Text;
    ULONG Size;
    LONG Result;

    if (!SetupFindFirstLineW(InfHandle, ClassSection, L"Security", &Context))
        return ERROR_SUCCESS;
    Text = GetFieldString(&Context, 1);
    if (!Text)
        return GetLastError();
    if (SetupFindNextMatchLineW(&Context, L"Security", &Context))
    {
        WARN("Section %s has more than one Security entry\n", debugstr_w(ClassSection));
        MyFree(Text);
        return ERROR_SUCCESS;
    }
    if (!Clobber && RegQueryValueExW(hSecurity, ValueName, NULL, NULL, NULL, NULL) == ERROR_SUCCESS)
    {
        MyFree(Text);
        return ERROR_SUCCESS;
    }

    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(Text, SDDL_REVISION_1, &Descriptor, &Size))
    {
        Result = GetLastError();
    }
    else
    {
        Result = RegSetValueExW(hSecurity, ValueName, 0, REG_BINARY, Descriptor, Size);
        LocalFree(Descriptor);
    }
    MyFree(Text);
    return Result;
}

static LONG
ConfigureWmiInterface(
    IN HKEY hSecurity,
    IN HINF InfHandle,
    IN PINFCONTEXT Context,
    IN DWORD Flags)
{
    DWORD Fields = SetupGetFieldCount(Context), SectionField = Fields >= 3 ? 3 : 2;
    PWSTR Guid, Section = NULL;
    INT LineFlags = 0;
    GUID Class;
    LONG Result;

    if (Fields < 2)
        return ERROR_INVALID_DATA;
    if (Fields >= 3 && !SetupGetIntField(Context, 2, &LineFlags))
        return GetLastError();

    Guid = GetFieldString(Context, 1);
    Section = GetFieldString(Context, SectionField);
    if (!Guid || !Section)
    {
        Result = GetLastError();
    }
    else if (pSetupGuidFromString(Guid, &Class) != ERROR_SUCCESS)
    {
        Result = ERROR_INVALID_DATA;
    }
    else
    {
        /* The WMI security key names its values with the GUID without braces */
        Guid[lstrlenW(Guid) - 1] = UNICODE_NULL;
        Result = StoreWmiSecurity(hSecurity, Guid + 1, InfHandle, Section, (Flags | LineFlags) & SCWMI_CLOBBER_SECURITY);
    }
    MyFree(Guid);
    MyFree(Section);
    return Result;
}

/***********************************************************************
 *              SetupConfigureWmiFromInfSectionW (SETUPAPI.@)
 */
BOOL WINAPI
SetupConfigureWmiFromInfSectionW(
    IN HINF InfHandle,
    IN PCWSTR SectionName,
    IN DWORD Flags)
{
    INFCONTEXT Context;
    HKEY hSecurity;
    LONG Result;
    BOOL Found;

    TRACE("%p %s %lx\n", InfHandle, debugstr_w(SectionName), Flags);

    if (Flags & ~SCWMI_CLOBBER_SECURITY)
    {
        SetLastError(ERROR_INVALID_FLAGS);
        return FALSE;
    }
    if (!InfHandle || InfHandle == INVALID_HANDLE_VALUE)
    {
        SetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    }
    if (!SectionName)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (SetupGetLineCountW(InfHandle, SectionName) < 0)
    {
        SetLastError(ERROR_SECTION_NOT_FOUND);
        return FALSE;
    }

    Result = RegCreateKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\WMI\\Security", 0, NULL, 0,
                             KEY_QUERY_VALUE | KEY_SET_VALUE, NULL, &hSecurity, NULL);
    if (Result == ERROR_SUCCESS)
    {
        for (Found = SetupFindFirstLineW(InfHandle, SectionName, L"WMIInterface", &Context);
             Found && Result == ERROR_SUCCESS;
             Found = SetupFindNextMatchLineW(&Context, L"WMIInterface", &Context))
        {
            Result = ConfigureWmiInterface(hSecurity, InfHandle, &Context, Flags);
        }
        RegCloseKey(hSecurity);
    }
    SetLastError(Result);
    return Result == ERROR_SUCCESS;
}

/***********************************************************************
 *              SetupConfigureWmiFromInfSectionA (SETUPAPI.@)
 */
BOOL WINAPI
SetupConfigureWmiFromInfSectionA(
    IN HINF InfHandle,
    IN PCSTR SectionName,
    IN DWORD Flags)
{
    PWSTR SectionNameW = NULL;
    BOOL ret;

    if (SectionName && !(SectionNameW = pSetupMultiByteToUnicode(SectionName, CP_ACP)))
        return FALSE;
    ret = SetupConfigureWmiFromInfSectionW(InfHandle, SectionNameW, Flags);
    MyFree(SectionNameW);
    return ret;
}
