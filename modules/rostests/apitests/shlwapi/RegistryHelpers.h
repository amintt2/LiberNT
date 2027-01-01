/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The checks of RegistryHelpers.c, compiled once for each character set
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define ROOT T("Software\\LiberNT_shlwapi_test")

static void NAME(TestKeys)(void)
{
    HKEY Key;
    CH Name[40];
    DWORD Size, Type, Value = 0x12345678, Read, Counts[4], Index, Seen;

    FN(RegDeleteTree)(HKEY_CURRENT_USER, ROOT);
    ok_status(FN(SHSetValue)(HKEY_CURRENT_USER, ROOT T("\\sub1"), T("number"), REG_DWORD, &Value, sizeof(Value)), ERROR_SUCCESS);
    ok_status(FN(SHSetValue)(HKEY_CURRENT_USER, ROOT T("\\subkey2"), NULL, REG_SZ, T("x"), 2 * sizeof(CH)), ERROR_SUCCESS);
    ok_status(FN(SHSetValue)(HKEY_CURRENT_USER, ROOT, T("four"), REG_DWORD, &Value, sizeof(Value)), ERROR_SUCCESS);
    ok_status(FN(SHSetValue)((HKEY)0x1234, NULL, T("four"), REG_DWORD, &Value, sizeof(Value)), ERROR_INVALID_HANDLE);
    FN(RegOpenKeyEx)(HKEY_CURRENT_USER, ROOT, 0, KEY_ALL_ACCESS, &Key);
    FN(RegSetValueEx)(Key, T("second"), 0, REG_SZ, (const BYTE *)T("text"), 5 * sizeof(CH));

    ok_status(FN(SHQueryInfoKey)(Key, &Counts[0], &Counts[1], &Counts[2], &Counts[3]), ERROR_SUCCESS);
    ok_int(Counts[0], 2);
    ok_int(Counts[1], 7);
    ok_int(Counts[2], 2);
    ok_int(Counts[3], 6);
    ok_status(FN(SHQueryInfoKey)((HKEY)0x1234, &Counts[0], NULL, NULL, NULL), ERROR_INVALID_HANDLE);

    /* The order is not documented */
    for (Seen = Index = 0; Index < 2; Index++)
    {
        Size = 40;
        ok_status(FN(SHEnumKeyEx)(Key, Index, Name, &Size), ERROR_SUCCESS);
        if (EQUAL(Name, T("sub1")) && Size == 4) Seen |= 1;
        if (EQUAL(Name, T("subkey2")) && Size == 7) Seen |= 2;
    }
    ok_int(Seen, 3);
    Size = 4;
    ok_status(FN(SHEnumKeyEx)(Key, 1, Name, &Size), ERROR_MORE_DATA);
    Size = 40;
    ok_status(FN(SHEnumKeyEx)(Key, 2, Name, &Size), ERROR_NO_MORE_ITEMS);

    for (Seen = Index = 0; Index < 2; Index++)
    {
        CH Data[8] = { 0 };

        Size = 40;
        Read = sizeof(Data);
        ok_status(FN(SHEnumValue)(Key, Index, Name, &Size, &Type, Data, &Read), ERROR_SUCCESS);
        if (EQUAL(Name, T("four")) && Size == 4 && Type == REG_DWORD && Read == 4 && *(DWORD *)Data == 0x12345678) Seen |= 1;
        if (EQUAL(Name, T("second")) && Size == 6 && Type == REG_SZ && EQUAL(Data, T("text"))) Seen |= 2;
    }
    ok_int(Seen, 3);
    Size = 40;
    ok_status(FN(SHEnumValue)(Key, 2, Name, &Size, NULL, NULL, NULL), ERROR_NO_MORE_ITEMS);
    RegCloseKey(Key);

    /* Only an empty key is deleted */
    ok(FN(SHDeleteEmptyKey)(HKEY_CURRENT_USER, ROOT) != ERROR_SUCCESS, "a key with subkeys was deleted\n");
    ok_status(FN(RegCreateKey)(HKEY_CURRENT_USER, ROOT T("\\empty"), &Key), ERROR_SUCCESS);
    RegCloseKey(Key);
    ok_status(FN(SHDeleteEmptyKey)(HKEY_CURRENT_USER, ROOT T("\\empty")), ERROR_SUCCESS);
    ok_status(FN(RegOpenKey)(HKEY_CURRENT_USER, ROOT T("\\empty"), &Key), ERROR_FILE_NOT_FOUND);
    ok_status(FN(RegOpenKey)(HKEY_CURRENT_USER, ROOT T("\\sub1"), &Key), ERROR_SUCCESS);
    RegCloseKey(Key);
    FN(RegDeleteTree)(HKEY_CURRENT_USER, ROOT);
}

static void NAME(TestStreams)(void)
{
    static const BYTE Data[] = { 1, 2, 3, 4, 5 };
    BYTE Read[8];
    IStream *Stream;
    ULONG Size;
    DWORD Type, Bytes, Round;

    for (Round = 0; Round < 2; Round++)
    {
        FN(RegDeleteTree)(HKEY_CURRENT_USER, ROOT);
        Stream = Round ? FN(SHOpenRegStream2)(HKEY_CURRENT_USER, ROOT, T("data"), STGM_WRITE)
                       : FN(SHOpenRegStream)(HKEY_CURRENT_USER, ROOT, T("data"), STGM_WRITE);
        ok(Stream != NULL, "no stream to write\n");
        if (!Stream) continue;
        ok_hr(Stream->lpVtbl->Write(Stream, Data, sizeof(Data), &Size), S_OK);
        ok_int(Size, 5);
        Stream->lpVtbl->Release(Stream);

        /* The data is a binary value of the key when the stream is gone */
        Bytes = sizeof(Read);
        Type = 0;
        ok_status(FN(SHGetValue)(HKEY_CURRENT_USER, ROOT, T("data"), &Type, Read, &Bytes), ERROR_SUCCESS);
        ok_int(Type, REG_BINARY);
        ok(Bytes == 5 && !memcmp(Read, Data, 5), "%lu other bytes\n", Bytes);

        Stream = Round ? FN(SHOpenRegStream2)(HKEY_CURRENT_USER, ROOT, T("data"), STGM_READ)
                       : FN(SHOpenRegStream)(HKEY_CURRENT_USER, ROOT, T("data"), STGM_READ);
        ok(Stream != NULL, "no stream to read\n");
        if (!Stream) continue;
        memset(Read, 0, sizeof(Read));
        Stream->lpVtbl->Read(Stream, Read, sizeof(Read), &Size);
        ok(Size == 5 && !memcmp(Read, Data, 5), "%lu other bytes\n", Size);
        Stream->lpVtbl->Read(Stream, Read, sizeof(Read), &Size);
        ok_int(Size, 0);
        Stream->lpVtbl->Release(Stream);
    }
    ok(FN(SHOpenRegStream2)((HKEY)0x1234, ROOT, T("data"), STGM_WRITE) == NULL, "a stream of a wrong key\n");
    FN(RegDeleteTree)(HKEY_CURRENT_USER, ROOT);
}

static void NAME(TestPaths)(void)
{
    CH Path[MAX_PATH], Stored[MAX_PATH], Read[MAX_PATH];
    DWORD Type = 0, Bytes = sizeof(Stored);
    HKEY Key;

    FN(GetWindowsDirectory)(Path, MAX_PATH);
    FN(PathAppend)(Path, T("some.file"));
    ok_status(FN(SHRegSetPath)(HKEY_CURRENT_USER, ROOT, T("path"), Path, 0), ERROR_SUCCESS);

    /* The folder is stored as an environment variable and expanded when it is read */
    FN(RegOpenKey)(HKEY_CURRENT_USER, ROOT, &Key);
    ok_status(FN(RegQueryValueEx)(Key, T("path"), NULL, &Type, (BYTE *)Stored, &Bytes), ERROR_SUCCESS);
    RegCloseKey(Key);
    ok_int(Type, REG_EXPAND_SZ);
    ok(EQUAL(Stored, T("%SystemRoot%\\some.file")) || EQUAL(Stored, T("%windir%\\some.file")), "no variable\n");
    ok_status(FN(SHRegGetPath)(HKEY_CURRENT_USER, ROOT, T("path"), Read, 0), ERROR_SUCCESS);
    ok(EQUAL(Read, Path), "another path\n");
    ok_status(FN(SHRegGetPath)(HKEY_CURRENT_USER, ROOT, T("missing"), Read, 0), ERROR_FILE_NOT_FOUND);
    FN(RegDeleteTree)(HKEY_CURRENT_USER, ROOT);
}

static void NAME(TestUserKeys)(void)
{
    HUSKEY Key = NULL, Sub = NULL;
    CH Name[40], Text[40];
    DWORD Type, Bytes, Size, Counts[4], Value = 7, Default = 99, Index, Seen;

    ok_status(FN(SHRegCreateUSKey)(ROOT, KEY_ALL_ACCESS, NULL, &Key, SHREGSET_HKCU), ERROR_SUCCESS);
    if (!Key) return;
    ok_status(FN(SHRegCreateUSKey)(T("sub"), KEY_ALL_ACCESS, Key, &Sub, SHREGSET_HKCU), ERROR_SUCCESS);
    SHRegCloseUSKey(Sub);
    ok_status(FN(SHRegWriteUSValue)(Key, T("number"), REG_DWORD, &Value, sizeof(Value), SHREGSET_FORCE_HKCU), ERROR_SUCCESS);
    ok_status(FN(SHRegSetUSValue)(ROOT, T("text"), REG_SZ, (void *)T("yes"), 4 * sizeof(CH), SHREGSET_FORCE_HKCU), ERROR_SUCCESS);

    Bytes = sizeof(Value);
    Value = 0;
    ok_status(FN(SHRegQueryUSValue)(Key, T("number"), &Type, &Value, &Bytes, FALSE, NULL, 0), ERROR_SUCCESS);
    ok_int(Type, REG_DWORD);
    ok_int(Value, 7);
    /* A missing value gives the default */
    Bytes = sizeof(Value);
    ok_status(FN(SHRegQueryUSValue)(Key, T("missing"), &Type, &Value, &Bytes, FALSE, &Default, sizeof(Default)), ERROR_SUCCESS);
    ok_int(Value, 99);
    Bytes = sizeof(Value);
    ok(FN(SHRegQueryUSValue)(Key, T("missing"), &Type, &Value, &Bytes, FALSE, NULL, 0) != ERROR_SUCCESS, "a missing value was read\n");

    Bytes = sizeof(Text);
    ok_status(FN(SHRegGetUSValue)(ROOT, T("text"), &Type, Text, &Bytes, FALSE, NULL, 0), ERROR_SUCCESS);
    ok_int(Type, REG_SZ);
    ok(EQUAL(Text, T("yes")), "another text\n");
    Bytes = sizeof(Text);
    ok(FN(SHRegGetUSValue)(ROOT, T("missing"), &Type, Text, &Bytes, FALSE, NULL, 0) != ERROR_SUCCESS, "a missing value was read\n");

    ok_int(FN(SHRegGetBoolUSValue)(ROOT, T("text"), FALSE, FALSE), TRUE);
    FN(SHRegSetUSValue)(ROOT, T("text"), REG_SZ, (void *)T("no"), 3 * sizeof(CH), SHREGSET_FORCE_HKCU);
    ok_int(FN(SHRegGetBoolUSValue)(ROOT, T("text"), FALSE, TRUE), FALSE);
    ok_int(FN(SHRegGetBoolUSValue)(ROOT, T("missing"), FALSE, TRUE), TRUE);
    ok_int(FN(SHRegGetBoolUSValue)(ROOT, T("missing"), FALSE, FALSE), FALSE);

    ok_status(FN(SHRegQueryInfoUSKey)(Key, &Counts[0], &Counts[1], &Counts[2], &Counts[3], SHREGENUM_HKCU), ERROR_SUCCESS);
    ok_int(Counts[0], 1);
    ok_int(Counts[1], 3);
    ok_int(Counts[2], 2);
    ok_int(Counts[3], 6);
    Size = 40;
    ok_status(FN(SHRegEnumUSKey)(Key, 0, Name, &Size, SHREGENUM_HKCU), ERROR_SUCCESS);
    ok(EQUAL(Name, T("sub")), "another key\n");
    Size = 40;
    ok_status(FN(SHRegEnumUSKey)(Key, 1, Name, &Size, SHREGENUM_HKCU), ERROR_NO_MORE_ITEMS);
    for (Seen = Index = 0; Index < 2; Index++)
    {
        Size = 40;
        Bytes = sizeof(Text);
        ok_status(FN(SHRegEnumUSValue)(Key, Index, Name, &Size, &Type, Text, &Bytes, SHREGENUM_HKCU), ERROR_SUCCESS);
        if (EQUAL(Name, T("number")) && Type == REG_DWORD && *(DWORD *)Text == 7) Seen |= 1;
        if (EQUAL(Name, T("text")) && Type == REG_SZ && EQUAL(Text, T("no"))) Seen |= 2;
    }
    ok_int(Seen, 3);
    Size = 40;
    ok_status(FN(SHRegEnumUSValue)(Key, 2, Name, &Size, NULL, NULL, NULL, SHREGENUM_HKCU), ERROR_NO_MORE_ITEMS);

    ok_status(FN(SHRegDeleteUSValue)(Key, T("number"), SHREGDEL_HKCU), ERROR_SUCCESS);
    ok(FN(SHRegDeleteUSValue)(Key, T("number"), SHREGDEL_HKCU) != ERROR_SUCCESS, "deleted twice\n");
    ok_status(FN(SHRegDeleteEmptyUSKey)(Key, T("sub"), SHREGDEL_HKCU), ERROR_SUCCESS);
    ok(FN(SHRegDeleteEmptyUSKey)(Key, T("sub"), SHREGDEL_HKCU) != ERROR_SUCCESS, "deleted twice\n");
    SHRegCloseUSKey(Key);

    ok_status(FN(SHRegOpenUSKey)(ROOT, KEY_READ, NULL, &Key, FALSE), ERROR_SUCCESS);
    SHRegCloseUSKey(Key);
    FN(RegDeleteTree)(HKEY_CURRENT_USER, ROOT);
    ok(FN(SHRegOpenUSKey)(ROOT, KEY_READ, NULL, &Key, FALSE) != ERROR_SUCCESS, "a missing key was opened\n");
}

#undef ROOT
