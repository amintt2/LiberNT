/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Check the names CertGetNameStringW takes from alternative names and properties
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <wincrypt.h>
#include "CompatCerts.h"

static void
CheckName(PCSTR Name, PCCERT_CONTEXT Cert, DWORD Type, void *Parameter, PCWSTR Expected)
{
    const DWORD Length = lstrlenW(Expected) + 1;
    WCHAR Buffer[64];
    DWORD Ret;

    Ret = CertGetNameStringW(Cert, Type, 0, Parameter, NULL, 0);
    ok(Ret == Length, "%s: size %lu, expected %lu\n", Name, Ret, Length);
    memset(Buffer, 0x55, sizeof(Buffer));
    Ret = CertGetNameStringW(Cert, Type, 0, Parameter, Buffer, ARRAYSIZE(Buffer));
    ok(Ret == Length, "%s: length %lu, expected %lu\n", Name, Ret, Length);
    Buffer[ARRAYSIZE(Buffer) - 1] = UNICODE_NULL;
    ok(!lstrcmpW(Buffer, Expected), "%s: '%ls', expected '%ls'\n", Name, Buffer, Expected);
    memset(Buffer, 0x55, sizeof(Buffer));
    CertGetNameStringW(Cert, Type, 0, Parameter, Buffer, 4);
    ok(Buffer[min(Length, 4) - 1] == UNICODE_NULL, "%s: short buffer is not terminated\n", Name);
    ok(Buffer[4] == 0x5555, "%s: wrote past the short buffer\n", Name);
}

START_TEST(CertNameString)
{
    PCCERT_CONTEXT Client = CertCreateCertificateContext(X509_ASN_ENCODING, ClientCert, sizeof(ClientCert));
    PCCERT_CONTEXT Names = CertCreateCertificateContext(X509_ASN_ENCODING, NamesCert, sizeof(NamesCert));
    PCCERT_CONTEXT Address = CertCreateCertificateContext(X509_ASN_ENCODING, AddressCert, sizeof(AddressCert));
    WCHAR Friendly[] = L"A friendly name";
    CRYPT_DATA_BLOB Blob = { sizeof(Friendly), (BYTE *)Friendly };

    ok(Client && Names && Address, "Creating the certificates failed with %#lx\n", GetLastError());
    if (!Client || !Names || !Address)
        return;

    /* Learn, CertGetNameStringW, dwType table */
    CheckName("UPN", Client, CERT_NAME_UPN_TYPE, NULL, L"user@example.test");
    CheckName("UPN after other names", Names, CERT_NAME_UPN_TYPE, NULL, L"second@example.test");
    CheckName("no UPN", Address, CERT_NAME_UPN_TYPE, NULL, L"");
    CheckName("display name", Client, CERT_NAME_SIMPLE_DISPLAY_TYPE, NULL, L"Compat Client");
    CheckName("display name of a directory name", Names, CERT_NAME_SIMPLE_DISPLAY_TYPE, NULL, L"Compat Directory");
    CheckName("display name of an address", Address, CERT_NAME_SIMPLE_DISPLAY_TYPE, NULL, L"");
    CheckName("attribute", Client, CERT_NAME_ATTR_TYPE, (void *)szOID_ORGANIZATION_NAME, L"LiberNT Tests");
    CheckName("attribute of a directory name", Names, CERT_NAME_ATTR_TYPE, (void *)szOID_COMMON_NAME, L"Compat Directory");
    CheckName("no friendly name", Client, CERT_NAME_FRIENDLY_DISPLAY_TYPE, NULL, L"Compat Client");
    ok(CertSetCertificateContextProperty(Client, CERT_FRIENDLY_NAME_PROP_ID, 0, &Blob), "Setting the name failed with %#lx\n",
       GetLastError());
    CheckName("friendly name", Client, CERT_NAME_FRIENDLY_DISPLAY_TYPE, NULL, Friendly);

    CertFreeCertificateContext(Client);
    CertFreeCertificateContext(Names);
    CertFreeCertificateContext(Address);
}
