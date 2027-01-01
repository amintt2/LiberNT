/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Authentication buffers of both layouts, and damaged ones
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdlib.h>
#include <string.h>
#include "dll/win32/credui/authbuf.c"
#include <hostcheck.h>

static DWORD LastError;
static BOOL OtherSession;

DWORD WINAPI GetLastError(VOID) { return LastError; }
VOID WINAPI SetLastError(DWORD Error) { LastError = Error; }
VOID WINAPI CredFree(PVOID Buffer) { free(Buffer); }

BOOL WINAPI CredUnmarshalCredentialW(LPCWSTR Text, PCRED_MARSHAL_TYPE Type, PVOID *Credential)
{
    if (wcsncmp(Text, L"@@B", 3) != 0)
        return FALSE;
    *Type = CertCredential;
    *Credential = malloc(1);
    return TRUE;
}

BOOL WINAPI CredProtectW(BOOL Self, LPWSTR Plain, DWORD Chars, LPWSTR Protected, DWORD *Max, CRED_PROTECTION_TYPE *Type)
{
    DWORD Available = *Max, Index;

    *Max = Chars + 2;
    if (Available < Chars + 2)
    {
        LastError = ERROR_INSUFFICIENT_BUFFER;
        return FALSE;
    }
    Protected[0] = Protected[1] = L'#';
    for (Index = 0; Index < Chars; Index++)
        Protected[Index + 2] = Plain[Index] ? Plain[Index] + 1 : 0;
    *Type = CredUserProtection;
    return TRUE;
}

BOOL WINAPI CredIsProtectedW(LPWSTR Text, CRED_PROTECTION_TYPE *Type)
{
    *Type = Text[0] == L'#' && Text[1] == L'#' ? CredUserProtection : CredUnprotected;
    return TRUE;
}

BOOL WINAPI CredUnprotectW(BOOL Self, LPWSTR Protected, DWORD Chars, LPWSTR Plain, DWORD *Max)
{
    DWORD Available = *Max, Index;

    if (OtherSession)
    {
        LastError = ERROR_INVALID_DATA;
        return FALSE;
    }
    *Max = Chars - 2;
    if (Available < Chars - 2)
    {
        LastError = ERROR_INSUFFICIENT_BUFFER;
        return FALSE;
    }
    for (Index = 0; Index < Chars - 2; Index++)
        Plain[Index] = Protected[Index + 2] ? Protected[Index + 2] - 1 : 0;
    return TRUE;
}

int WINAPI MultiByteToWideChar(UINT Page, DWORD Flags, LPCCH Text, int Bytes, LPWSTR Wide, int Chars)
{
    int Length = strlen(Text) + 1, Index;

    for (Index = 0; Index < Length && Index < Chars; Index++)
        Wide[Index] = Text[Index];
    return Length;
}

int WINAPI WideCharToMultiByte(UINT Page, DWORD Flags, LPCWCH Wide, int Chars, LPSTR Text, int Bytes, LPCCH Default,
                               LPBOOL Used)
{
    int Length = wcslen(Wide) + 1, Index;

    for (Index = 0; Index < Length && Index < Bytes; Index++)
        Text[Index] = Wide[Index];
    return Length;
}

static BYTE Packed[1024];
static DWORD PackedSize;
static WCHAR User[64], Domain[64], Password[64];
static DWORD UserChars, DomainChars, PasswordChars;

static BOOL Pack(DWORD Flags, PCWSTR Name, PCWSTR Secret)
{
    PackedSize = sizeof(Packed);
    memset(Packed, 0xCC, sizeof(Packed));
    return CredPackAuthenticationBufferW(Flags, (PWSTR)Name, (PWSTR)Secret, Packed, &PackedSize);
}

static BOOL UnpackAll(DWORD Flags, PVOID Buffer, DWORD Size)
{
    UserChars = DomainChars = PasswordChars = 64;
    wcscpy(User, L"?");
    wcscpy(Domain, L"?");
    wcscpy(Password, L"?");
    LastError = 0;
    return CredUnPackAuthenticationBufferW(Flags, Buffer, Size, User, &UserChars, Domain, &DomainChars, Password,
                                           &PasswordChars);
}

#define HOST_CHECK_EQ(Left, Right) HOST_CHECK((Left) == (Right))
#define EXPECT(DomainName, UserName, Secret) \
    HOST_CHECK(wcscmp(Domain, DomainName) == 0 && wcscmp(User, UserName) == 0 && wcscmp(Password, Secret) == 0)

static void TestLayout(void)
{
    ULONG Value;
    ULONGLONG Offset;

    HOST_CHECK(Pack(CRED_PACK_WOW_BUFFER, L"DOM\\bob", L"pass"));
    HOST_CHECK_EQ(PackedSize, 28 + 6 + 6 + 8);
    memcpy(&Value, Packed, 4);
    HOST_CHECK_EQ(Value, 2);
    HOST_CHECK_EQ(*(USHORT *)(Packed + 4), 6);
    HOST_CHECK_EQ(*(USHORT *)(Packed + 6), 6);
    HOST_CHECK_EQ(*(ULONG *)(Packed + 8), 28);
    HOST_CHECK_EQ(*(USHORT *)(Packed + 12), 6);
    HOST_CHECK_EQ(*(ULONG *)(Packed + 16), 34);
    HOST_CHECK_EQ(*(USHORT *)(Packed + 20), 8);
    HOST_CHECK_EQ(*(ULONG *)(Packed + 24), 40);
    HOST_CHECK(memcmp(Packed + 28, L"DOMbobpass", 20) == 0);
    HOST_CHECK(UnpackAll(0, Packed, PackedSize));
    EXPECT(L"DOM", L"bob", L"pass");

    HOST_CHECK(Pack(0, L"DOM\\bob", L"pass"));
    HOST_CHECK_EQ(PackedSize, 56 + 20);
    HOST_CHECK_EQ(*(USHORT *)(Packed + 8), 6);
    memcpy(&Offset, Packed + 16, 8);
    HOST_CHECK_EQ(Offset, 56);
    memcpy(&Offset, Packed + 48, 8);
    HOST_CHECK_EQ(Offset, 68);
    HOST_CHECK(UnpackAll(0, Packed, PackedSize));
    EXPECT(L"DOM", L"bob", L"pass");
    HOST_CHECK_EQ(UserChars, 4);
    HOST_CHECK_EQ(DomainChars, 4);
    HOST_CHECK_EQ(PasswordChars, 5);

    (*(USHORT *)(Packed + 24))--;
    HOST_CHECK(!UnpackAll(0, Packed, PackedSize));
    *(USHORT *)(Packed + 24) = 8;
    HOST_CHECK(!UnpackAll(0, Packed, PackedSize));
    *(USHORT *)(Packed + 24) = 6;

    Packed[0] = KerbWorkstationUnlockLogon;
    HOST_CHECK(UnpackAll(0, Packed, PackedSize));
    Packed[0] = 13;
    HOST_CHECK(!UnpackAll(0, Packed, PackedSize));
    HOST_CHECK_EQ(LastError, ERROR_NOT_SUPPORTED);
}

static void TestNames(void)
{
    static const DWORD Layouts[] = {0, CRED_PACK_WOW_BUFFER};
    ULONG Index;

    for (Index = 0; Index < 2; Index++)
    {
        HOST_CHECK(Pack(Layouts[Index], L"bob@example.com", L"x"));
        HOST_CHECK(UnpackAll(0, Packed, PackedSize));
        EXPECT(L"", L"bob@example.com", L"x");
        HOST_CHECK_EQ(DomainChars, 0);

        PackedSize = 7;
        HOST_CHECK(!CredPackAuthenticationBufferW(Layouts[Index] | CRED_PACK_GENERIC_CREDENTIALS, L"DOM\\bob", L"x",
                                                  NULL, &PackedSize));
        HOST_CHECK_EQ(LastError, ERROR_NOT_SUPPORTED);
        HOST_CHECK_EQ(PackedSize, 7);

        PackedSize = sizeof(Packed);
        HOST_CHECK(PackAuthStrings(Layouts[Index], TRUE, L"DOM\\bob", L"x", Packed, &PackedSize));
        HOST_CHECK(UnpackAll(0, Packed, PackedSize));
        EXPECT(L"", L"DOM\\bob", L"x");

        HOST_CHECK(Pack(Layouts[Index], L"", L""));
        HOST_CHECK(UnpackAll(0, Packed, PackedSize));
        EXPECT(L"", L"", L"");
        HOST_CHECK_EQ(UserChars, 1);
        HOST_CHECK_EQ(PasswordChars, 1);
    }

    HOST_CHECK(!Pack(0, L"@@BcertificateHash", L"1234"));
    HOST_CHECK_EQ(LastError, ERROR_NOT_SUPPORTED);
    HOST_CHECK(!Pack(CRED_PACK_ID_PROVIDER_CREDENTIALS, L"bob", L"x"));
    HOST_CHECK_EQ(LastError, ERROR_NOT_SUPPORTED);
    HOST_CHECK(!Pack(0x100, L"bob", L"x"));
    HOST_CHECK_EQ(LastError, ERROR_INVALID_PARAMETER);
}

static void TestSizes(void)
{
    DWORD Size = 0, Small;
    BYTE Guard[64];

    HOST_CHECK(!CredPackAuthenticationBufferW(0, L"D\\u", L"p", NULL, &Size));
    HOST_CHECK_EQ(LastError, ERROR_INSUFFICIENT_BUFFER);
    HOST_CHECK_EQ(Size, 62);
    Small = Size - 1;
    memset(Guard, 0xAA, sizeof(Guard));
    HOST_CHECK(!CredPackAuthenticationBufferW(0, L"D\\u", L"p", Guard, &Small));
    HOST_CHECK_EQ(Small, 62);
    HOST_CHECK_EQ(Guard[0], 0xAA);

    HOST_CHECK(Pack(0, L"DOM\\bob", L"pass"));
    UserChars = 4;
    DomainChars = 3;
    PasswordChars = 5;
    User[0] = L'!';
    HOST_CHECK(!CredUnPackAuthenticationBufferW(0, Packed, PackedSize, User, &UserChars, Domain, &DomainChars, Password,
                                           &PasswordChars));
    HOST_CHECK_EQ(LastError, ERROR_INSUFFICIENT_BUFFER);
    HOST_CHECK_EQ(DomainChars, 4);
    HOST_CHECK_EQ(User[0], L'!');

    UserChars = 0;
    HOST_CHECK(!CredUnPackAuthenticationBufferW(0, Packed, PackedSize, NULL, &UserChars, NULL, NULL, NULL, NULL));
    HOST_CHECK_EQ(UserChars, 4);
    HOST_CHECK(CredUnPackAuthenticationBufferW(0, Packed, PackedSize, User, &UserChars, NULL, NULL, NULL, NULL));
    HOST_CHECK(wcscmp(User, L"bob") == 0);
}

static void TestProtection(void)
{
    HOST_CHECK(Pack(CRED_PACK_PROTECTED_CREDENTIALS, L"DOM\\bob", L"pass"));
    HOST_CHECK(UnpackAll(0, Packed, PackedSize));
    EXPECT(L"DOM", L"bob", L"##qbtt");
    HOST_CHECK(UnpackAll(CRED_PACK_PROTECTED_CREDENTIALS, Packed, PackedSize));
    EXPECT(L"DOM", L"bob", L"pass");

    OtherSession = TRUE;
    HOST_CHECK(!UnpackAll(CRED_PACK_PROTECTED_CREDENTIALS, Packed, PackedSize));
    HOST_CHECK_EQ(LastError, ERROR_NOT_CAPABLE);
    HOST_CHECK(wcscmp(Password, L"?") == 0);
    OtherSession = FALSE;

    HOST_CHECK(Pack(0, L"DOM\\bob", L"pass"));
    HOST_CHECK(UnpackAll(CRED_PACK_PROTECTED_CREDENTIALS, Packed, PackedSize));
    EXPECT(L"DOM", L"bob", L"pass");
}

static void TestAnsi(void)
{
    CHAR AnsiUser[16], AnsiDomain[16], AnsiPassword[16];
    DWORD Users = 16, Domains = 16, Passwords = 16;

    PackedSize = sizeof(Packed);
    HOST_CHECK(CredPackAuthenticationBufferA(0, "DOM\\bob", "pass", Packed, &PackedSize));
    HOST_CHECK(CredUnPackAuthenticationBufferA(0, Packed, PackedSize, AnsiUser, &Users, AnsiDomain, &Domains,
                                               AnsiPassword, &Passwords));
    HOST_CHECK(strcmp(AnsiUser, "bob") == 0 && strcmp(AnsiDomain, "DOM") == 0 && strcmp(AnsiPassword, "pass") == 0);
    HOST_CHECK_EQ(Users, 4);
    Passwords = 4;
    HOST_CHECK(!CredUnPackAuthenticationBufferA(0, Packed, PackedSize, AnsiUser, &Users, AnsiDomain, &Domains,
                                                AnsiPassword, &Passwords));
    HOST_CHECK_EQ(LastError, ERROR_INSUFFICIENT_BUFFER);
    HOST_CHECK_EQ(Passwords, 5);
}

/* Every copy has exactly the size it claims, so a sanitizer sees any read past the end */
static void TestDamage(void)
{
    static const DWORD Layouts[] = {0, CRED_PACK_WOW_BUFFER};
    ULONG Index, Round, Size, Refused = 0;
    WCHAR Name[64];
    PBYTE Copy;

    srand(1);
    for (Index = 0; Index < 2; Index++)
    {
        HOST_CHECK(Pack(Layouts[Index], L"DOM\\bob", L"pass"));
        for (Size = 0; Size < PackedSize; Size++)
        {
            Copy = malloc(Size + !Size);
            memcpy(Copy, Packed, Size);
            HOST_CHECK(!UnpackAll(0, Copy, Size));
            free(Copy);
        }
        for (Round = 0; Round < 20000; Round++)
        {
            Copy = malloc(PackedSize);
            memcpy(Copy, Packed, PackedSize);
            Copy[4 + rand() % 52 % (PackedSize - 4)] = rand();
            Copy[4 + rand() % 52 % (PackedSize - 4)] = rand();
            Refused += !UnpackAll(0, Copy, PackedSize);
            ReadAuthUserName(Copy, PackedSize, Name, 64);
            free(Copy);
        }
    }
    HOST_CHECK(Refused > 1000);

    HOST_CHECK(Pack(0, L"DOM\\bob", L"pass"));
    HOST_CHECK(ReadAuthUserName(Packed, PackedSize, Name, 8));
    HOST_CHECK(wcscmp(Name, L"DOM\\bob") == 0);
    HOST_CHECK(!ReadAuthUserName(Packed, PackedSize, Name, 7));
}

int main(void)
{
    TestLayout();
    TestNames();
    TestSizes();
    TestProtection();
    TestAnsi();
    TestDamage();
    return HOST_CHECK_DONE();
}
