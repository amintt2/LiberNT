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

static void
CheckPatchedUpn(PCSTR Name, DWORD Offset, BYTE Value)
{
    BYTE Copy[sizeof(ClientCert)];
    PCCERT_CONTEXT Cert;
    DWORD i;

    memcpy(Copy, ClientCert, sizeof(Copy));
    for (i = 2; i + 17 < sizeof(Copy) && memcmp(Copy + i, "user@example.test", 17); i++)
        ;
    Copy[i - 1 + Offset] = Value;
    Cert = CertCreateCertificateContext(X509_ASN_ENCODING, Copy, sizeof(Copy));
    ok(Cert != NULL, "%s: no certificate, error %#lx\n", Name, GetLastError());
    if (Cert)
        CheckName(Name, Cert, CERT_NAME_UPN_TYPE, NULL, L"");
    CertFreeCertificateContext(Cert);
}

static void
CheckMoreNames(PCCERT_CONTEXT Client, PCCERT_CONTEXT Names)
{
    PCCERT_CONTEXT Empty = CertCreateCertificateContext(X509_ASN_ENCODING, EmptyUpnCert, sizeof(EmptyUpnCert));
    PCCERT_CONTEXT Mail = CertCreateCertificateContext(X509_ASN_ENCODING, MailCert, sizeof(MailCert));
    DWORD Type = CERT_X500_NAME_STR, Ret;
    CHAR Text[32];

    ok(Empty && Mail, "Creating the certificates failed with %#lx\n", GetLastError());
    if (Empty && Mail)
    {
        CheckName("empty UPN", Empty, CERT_NAME_UPN_TYPE, NULL, L"");
        /* Learn, CertGetNameStringW: attributes of the subject or of the alternative directory name come before the mail address */
        CheckName("directory name before mail address", Mail, CERT_NAME_SIMPLE_DISPLAY_TYPE, NULL, L"Compat Directory");
        CheckName("mail address", Mail, CERT_NAME_EMAIL_TYPE, NULL, L"mail@example.test");
    }
    /* The offset counts from the length byte of the UPN */
    CheckPatchedUpn("UPN with a zero inside", 5, 0);
    CheckPatchedUpn("UPN with a zero at the end", 17, 0);
    CheckPatchedUpn("UPN with data behind it", 0, 16);
    CheckPatchedUpn("UPN one byte short", 0, 18);
    CheckPatchedUpn("UPN many bytes short", 0, 100);
    CheckName("converted directory name", Names, CERT_NAME_RDN_TYPE, &Type, L"O=LiberNT Tests, CN=Compat Directory");

    Ret = CertGetNameStringA(Client, CERT_NAME_UPN_TYPE, 0, NULL, NULL, 0);
    ok(Ret == 18, "ANSI size %lu\n", Ret);
    memset(Text, 0x55, sizeof(Text));
    Ret = CertGetNameStringA(Client, CERT_NAME_UPN_TYPE, 0, NULL, Text, sizeof(Text));
    ok(Ret == 18 && !strcmp(Text, "user@example.test"), "ANSI length %lu\n", Ret);
    CertFreeCertificateContext(Empty);
    CertFreeCertificateContext(Mail);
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
    CheckMoreNames(Client, Names);

    CertFreeCertificateContext(Client);
    CertFreeCertificateContext(Names);
    CertFreeCertificateContext(Address);
}
