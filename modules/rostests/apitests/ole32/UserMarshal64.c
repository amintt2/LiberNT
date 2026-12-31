/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for the NDR64 user marshalers of ole32
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define COBJMACROS
#include <apitest.h>
#include <objbase.h>
#include <stdio.h>

typedef ULONG (__RPC_USER *SIZE_ROUTINE)(ULONG *, ULONG, void *);
typedef unsigned char *(__RPC_USER *MARSHAL_ROUTINE)(ULONG *, unsigned char *, void *);
typedef void (__RPC_USER *FREE_ROUTINE)(ULONG *, void *);

typedef struct
{
    SIZE_ROUTINE Size;
    MARSHAL_ROUTINE Marshal, Unmarshal;
    FREE_ROUTINE Free;
} ROUTINES;

static USER_MARSHAL_CB Callback;
static MIDL_STUB_MESSAGE Stub;
static __declspec(align(8)) BYTE Wire[4096];
static SIZE_T Written;

static BOOL GetRoutines(ROUTINES *Routines, const char *Type, const char *Suffix)
{
    static const char *const Names[] = { "Size", "Marshal", "Unmarshal", "Free" };
    FARPROC *Entry = (FARPROC *)Routines;
    HMODULE Ole32 = GetModuleHandleW(L"ole32.dll");
    char Name[64];
    ULONG i;

    for (i = 0; i < ARRAYSIZE(Names); i++)
    {
        sprintf(Name, "%s_User%s%s", Type, Names[i], Suffix);
        Entry[i] = GetProcAddress(Ole32, Name);
        ok(Entry[i] != NULL, "%s is missing\n", Name);
        if (!Entry[i]) return FALSE;
    }
    return TRUE;
}

/* Marshals Source into Wire and reads it back into Target */
static BOOL RoundTrip(const ROUTINES *Routines, const char *Name, ULONG Context, void *Source, void *Target)
{
    unsigned char *End;
    ULONG Size, Code = 0;

    memset(Wire, 0xcc, sizeof(Wire));
    Stub.pfnAllocate = CoTaskMemAlloc;
    Stub.pfnFree = CoTaskMemFree;
    Callback.Flags = MAKELONG(Context, NDR_LOCAL_DATA_REPRESENTATION);
    Callback.pStubMsg = &Stub;
    Callback.Signature = USER_MARSHAL_CB_SIGNATURE;
    _SEH2_TRY
    {
        Size = Routines->Size(&Callback.Flags, 0, Source);
        End = Routines->Marshal(&Callback.Flags, Wire, Source);
        Written = End - Wire;
        ok(Size >= Written && Written && Written < sizeof(Wire), "%s: size %lu, %Iu bytes written\n", Name, Size, Written);
        ok(Wire[Written] == 0xcc, "%s: written behind the end\n", Name);
        End = Routines->Unmarshal(&Callback.Flags, Wire, Target);
        ok(End == Wire + Written, "%s: %Id bytes read, %Iu written\n", Name, End - Wire, Written);
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        Code = _SEH2_GetExceptionCode();
    }
    _SEH2_END;
    ok(!Code, "%s: exception %#lx\n", Name, Code);
    return !Code;
}

static ULONG UnmarshalCode(const ROUTINES *Routines, void *Target)
{
    ULONG Code = 0;

    _SEH2_TRY
    {
        Routines->Unmarshal(&Callback.Flags, Wire, Target);
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        Code = _SEH2_GetExceptionCode();
    }
    _SEH2_END;
    return Code;
}

#define CheckUlong(Offset, Value) \
    ok(*(ULONG *)(Wire + (Offset)) == (ULONG)(Value), "offset %u: %#lx, expected %#lx\n", (unsigned)(Offset), \
       *(ULONG *)(Wire + (Offset)), (ULONG)(Value))
#define CheckUlong64(Offset, Value) \
    ok(*(ULONG64 *)(Wire + (Offset)) == (ULONG64)(Value), "offset %u: %#I64x, expected %#I64x\n", (unsigned)(Offset), \
       *(ULONG64 *)(Wire + (Offset)), (ULONG64)(Value))

static VOID TestClipFormat(VOID)
{
    static const WCHAR Name[] = L"LiberNT marshal test";
    CLIPFORMAT Format = CF_TEXT, Out = 0;
    ROUTINES Routines;

    if (!GetRoutines(&Routines, "CLIPFORMAT", "64")) return;

    if (RoundTrip(&Routines, "CF_TEXT", MSHCTX_DIFFERENTMACHINE, &Format, &Out))
    {
        ok(Out == CF_TEXT && Written == 16, "%#x, %Iu bytes\n", Out, Written);
        CheckUlong(0, WDT_INPROC_CALL);
        CheckUlong(8, CF_TEXT);
    }

    Format = RegisterClipboardFormatW(Name);
    ok(Format >= 0xc000, "Format %#x\n", Format);
    if (RoundTrip(&Routines, "local format", MSHCTX_LOCAL, &Format, &Out))
        ok(Out == Format && Written == 16, "%#x, %Iu bytes\n", Out, Written);
    Out = 0;
    if (RoundTrip(&Routines, "remote format", MSHCTX_DIFFERENTMACHINE, &Format, &Out))
    {
        ok(Out == Format, "%#x, expected %#x\n", Out, Format);
        CheckUlong(0, WDT_REMOTE_CALL);
        CheckUlong64(16, ARRAYSIZE(Name));
        CheckUlong64(24, 0);
        CheckUlong64(32, ARRAYSIZE(Name));
        ok(!memcmp(Wire + 40, Name, sizeof(Name)) && Written == 40 + sizeof(Name), "%Iu bytes\n", Written);

        *(ULONG64 *)(Wire + 32) = 5;
        ok(UnmarshalCode(&Routines, &Out) == RPC_S_INVALID_BOUND, "wrong count accepted\n");
    }
}

static VOID TestGlobal(VOID)
{
    static const char Text[] = "eleven char";
    HGLOBAL Global = GlobalAlloc(GMEM_FIXED, sizeof(Text)), Out = NULL, Null = NULL;
    SIZE_T Size = GlobalSize(Global);
    ROUTINES Routines;

    strcpy(Global, Text);
    if (GetRoutines(&Routines, "HGLOBAL", "64"))
    {
        if (RoundTrip(&Routines, "HGLOBAL inproc", MSHCTX_INPROC, &Global, &Out))
        {
            ok(Out == Global && Written == 16, "%p, %Iu bytes\n", Out, Written);
            CheckUlong(0, WDT_INPROC64_CALL);
            CheckUlong64(8, (ULONG_PTR)Global);
        }
        if (RoundTrip(&Routines, "HGLOBAL", MSHCTX_LOCAL, &Global, &Out))
        {
            ok(Out && Out != Global && GlobalSize(Out) >= Size, "%p\n", Out);
            ok(Out && !strcmp(GlobalLock(Out), Text), "wrong contents\n");
            GlobalUnlock(Out);
            ok(Written == 32 + Size, "%Iu bytes\n", Written);
            CheckUlong(0, WDT_REMOTE_CALL);
            CheckUlong64(16, Size);
            CheckUlong(28, Size);
            Routines.Free(&Callback.Flags, &Out);

            *(ULONG *)(Wire + 28) = Size + 1;
            ok(UnmarshalCode(&Routines, &Out) == RPC_X_BAD_STUB_DATA, "wrong size accepted\n");
            *(ULONG *)Wire = 1;
            ok(UnmarshalCode(&Routines, &Out) == RPC_S_INVALID_TAG, "wrong context accepted\n");
        }
        Out = Global;
        if (RoundTrip(&Routines, "NULL HGLOBAL", MSHCTX_LOCAL, &Null, &Out))
            ok(!Out && Written == 16, "%p, %Iu bytes\n", Out, Written);
    }
    GlobalFree(Global);
}

static VOID TestPalette(const char *Suffix)
{
    struct { WORD Version, Count; PALETTEENTRY Entries[3]; } Log = { 0x300, 3, { { 1, 2, 3 }, { 40, 50, 60 }, { 255 } } };
    HPALETTE Palette = CreatePalette((LOGPALETTE *)&Log), Out = NULL;
    PALETTEENTRY Read[4] = { { 0 } };
    const ULONG Header = *Suffix ? 24 : 12;
    ROUTINES Routines;

    if (GetRoutines(&Routines, "HPALETTE", Suffix))
    {
        if (RoundTrip(&Routines, "HPALETTE inproc", MSHCTX_INPROC, &Palette, &Out))
            ok(Out == Palette, "%p, expected %p\n", Out, Palette);
        if (RoundTrip(&Routines, "HPALETTE", MSHCTX_LOCAL, &Palette, &Out))
        {
            ok(Out && Out != Palette, "%p\n", Out);
            ok(GetPaletteEntries(Out, 0, 4, Read) == 3 && !memcmp(Read, Log.Entries, sizeof(Log.Entries)),
               "wrong entries\n");
            ok(Written == Header + sizeof(Log) && !memcmp(Wire + Header, &Log, sizeof(Log)), "%Iu bytes\n", Written);
            Routines.Free(&Callback.Flags, &Out);
        }
    }
    DeleteObject(Palette);
}

static VOID TestRemotableHandle(const char *Type, const char *Suffix)
{
    HANDLE Handle = LongToHandle(0x12345678), Out = NULL;
    ROUTINES Routines;

    if (!GetRoutines(&Routines, Type, Suffix)) return;
    if (RoundTrip(&Routines, Type, MSHCTX_LOCAL, &Handle, &Out))
    {
        ok(Out == Handle && Written == 8, "%s%s: %p, %Iu bytes\n", Type, Suffix, Out, Written);
        CheckUlong(0, WDT_INPROC_CALL);
        CheckUlong(4, 0x12345678);
    }
}

static HMETAFILE MakeMetafile(VOID)
{
    HDC Dc = CreateMetaFileW(NULL);

    Rectangle(Dc, 1, 2, 30, 40);
    return CloseMetaFile(Dc);
}

static VOID TestMetafiles(VOID)
{
    HMETAFILE Metafile = MakeMetafile(), Out = NULL;
    HENHMETAFILE Enhanced, EnhancedOut = NULL;
    HMETAFILEPICT PictOut = NULL;
    HGLOBAL Pict;
    METAFILEPICT *Lock;
    ROUTINES Routines;
    UINT Size = GetMetaFileBitsEx(Metafile, 0, NULL);
    HDC Dc = CreateEnhMetaFileW(NULL, NULL, NULL, NULL);

    Rectangle(Dc, 1, 2, 30, 40);
    Enhanced = CloseEnhMetaFile(Dc);

    if (GetRoutines(&Routines, "HMETAFILE", "64") &&
        RoundTrip(&Routines, "HMETAFILE", MSHCTX_LOCAL, &Metafile, &Out))
    {
        ok(Out && Out != Metafile && GetMetaFileBitsEx(Out, 0, NULL) == Size, "%p\n", Out);
        ok(Written == 28 + Size, "%Iu bytes, metafile %u\n", Written, Size);
        CheckUlong64(16, Size);
        CheckUlong(24, Size);
        Routines.Free(&Callback.Flags, &Out);
    }
    if (GetRoutines(&Routines, "HENHMETAFILE", "64") &&
        RoundTrip(&Routines, "HENHMETAFILE", MSHCTX_LOCAL, &Enhanced, &EnhancedOut))
    {
        ok(EnhancedOut && EnhancedOut != Enhanced &&
           GetEnhMetaFileBits(EnhancedOut, 0, NULL) == GetEnhMetaFileBits(Enhanced, 0, NULL), "%p\n", EnhancedOut);
        Routines.Free(&Callback.Flags, &EnhancedOut);
    }

    Pict = GlobalAlloc(GMEM_MOVEABLE, sizeof(*Lock));
    Lock = GlobalLock(Pict);
    Lock->mm = MM_ANISOTROPIC;
    Lock->xExt = 100;
    Lock->yExt = -200;
    Lock->hMF = Metafile;
    GlobalUnlock(Pict);
    if (GetRoutines(&Routines, "HMETAFILEPICT", "64") &&
        RoundTrip(&Routines, "HMETAFILEPICT", MSHCTX_LOCAL, &Pict, &PictOut))
    {
        Lock = GlobalLock(PictOut);
        ok(Lock && Lock->mm == MM_ANISOTROPIC && Lock->xExt == 100 && Lock->yExt == -200, "wrong extents\n");
        ok(Lock && Lock->hMF && Lock->hMF != Metafile && GetMetaFileBitsEx(Lock->hMF, 0, NULL) == Size, "wrong file\n");
        GlobalUnlock(PictOut);
        CheckUlong(16, MM_ANISOTROPIC);
        CheckUlong(40, WDT_REMOTE_CALL);
        Routines.Free(&Callback.Flags, &PictOut);
    }
    GlobalFree(Pict);
    DeleteMetaFile(Metafile);
    DeleteEnhMetaFile(Enhanced);
}

static VOID TestSnb(VOID)
{
    WCHAR First[] = L"one", Second[] = L"second", *Names[] = { First, Second, NULL };
    SNB Source = Names, Out = NULL;
    ROUTINES Routines;

    if (!GetRoutines(&Routines, "SNB", "64")) return;
    if (!RoundTrip(&Routines, "SNB", MSHCTX_LOCAL, &Source, &Out)) return;
    ok(Out && !wcscmp(Out[0], First) && !wcscmp(Out[1], Second) && !Out[2], "wrong names\n");
    ok(Written == 16 + sizeof(First) + sizeof(Second), "%Iu bytes\n", Written);
    CheckUlong64(0, 11);
    CheckUlong(8, 2);
    CheckUlong(12, 11);
    *(ULONG *)(Wire + 8) = 3;
    ok(UnmarshalCode(&Routines, &Out) == RPC_X_BAD_STUB_DATA, "wrong number of names accepted\n");
    Routines.Free(&Callback.Flags, &Out);

    Source = NULL;
    Out = NULL;
    if (RoundTrip(&Routines, "NULL SNB", MSHCTX_LOCAL, &Source, &Out))
        ok(!Out && Written == 16, "%p, %Iu bytes\n", Out, Written);
}

static VOID CheckStream(IUnknown *Unknown)
{
    IStream *Stream = NULL;
    STATSTG Stat;

    ok(Unknown && IUnknown_QueryInterface(Unknown, &IID_IStream, (void **)&Stream) == S_OK, "no stream\n");
    if (!Stream) return;
    ok(IStream_Stat(Stream, &Stat, STATFLAG_NONAME) == S_OK && Stat.cbSize.QuadPart == 3, "wrong stream\n");
    IStream_Release(Stream);
}

static VOID TestMedium(const char *Suffix)
{
    static WCHAR FileName[] = L"C:\\file.txt";
    static const DWORD Bits[2] = { 0x11223344, 0x55667788 };
    const BOOL Wide = *Suffix != 0;
    STGMEDIUM Medium = { TYMED_NULL }, Out;
    ROUTINES Routines;
    IStream *Stream;
    BITMAP Info;

    if (!GetRoutines(&Routines, "STGMEDIUM", Suffix)) return;
    if (FAILED(CreateStreamOnHGlobal(NULL, TRUE, &Stream))) return;
    IStream_Write(Stream, "ABC", 3, NULL);

    memset(&Out, 0, sizeof(Out));
    if (RoundTrip(&Routines, "TYMED_NULL", MSHCTX_LOCAL, &Medium, &Out))
        ok(Out.tymed == TYMED_NULL && Written == (Wide ? 16 : 8), "%lu, %Iu bytes\n", Out.tymed, Written);

    Medium.tymed = TYMED_ISTREAM;
    Medium.pstm = Stream;
    memset(&Out, 0, sizeof(Out));
    if (RoundTrip(&Routines, "TYMED_ISTREAM", MSHCTX_LOCAL, &Medium, &Out))
    {
        ok(Out.tymed == TYMED_ISTREAM, "%lu\n", Out.tymed);
        CheckStream((IUnknown *)Out.pstm);
        Routines.Free(&Callback.Flags, &Out);
    }

    /* What follows the file name must not overwrite it */
    Medium.tymed = TYMED_FILE;
    Medium.lpszFileName = FileName;
    Medium.pUnkForRelease = (IUnknown *)Stream;
    memset(&Out, 0, sizeof(Out));
    if (RoundTrip(&Routines, "TYMED_FILE", MSHCTX_LOCAL, &Medium, &Out))
    {
        ok(Out.tymed == TYMED_FILE && Out.lpszFileName && !wcscmp(Out.lpszFileName, FileName), "wrong name\n");
        CheckStream(Out.pUnkForRelease);
        if (Out.pUnkForRelease) IUnknown_Release(Out.pUnkForRelease);
        CoTaskMemFree(Out.lpszFileName);
    }
    Medium.pUnkForRelease = NULL;

    Medium.tymed = TYMED_GDI;
    Medium.hBitmap = CreateBitmap(2, 1, 1, 32, Bits);
    memset(&Out, 0, sizeof(Out));
    if (RoundTrip(&Routines, "TYMED_GDI", MSHCTX_LOCAL, &Medium, &Out))
    {
        ok(Out.hBitmap && Out.hBitmap != Medium.hBitmap && GetObjectW(Out.hBitmap, sizeof(Info), &Info) == sizeof(Info) &&
           Info.bmWidth == 2 && Info.bmHeight == 1, "wrong bitmap %p\n", Out.hBitmap);
        DeleteObject(Out.hBitmap);
    }
    DeleteObject(Medium.hBitmap);

    Medium.tymed = 0x4000;
    if (Wide)
    {
        memset(Wire, 0, 64);
        *(ULONG *)Wire = Medium.tymed;
        ok(UnmarshalCode(&Routines, &Out) == DV_E_TYMED, "wrong type accepted\n");
    }
    IStream_Release(Stream);
}

START_TEST(UserMarshal64)
{
    HRESULT Result = CoInitializeEx(NULL, COINIT_MULTITHREADED);

    ok(SUCCEEDED(Result), "CoInitializeEx returned %#lx\n", Result);
    if (FAILED(Result)) return;
    TestPalette("");
    TestRemotableHandle("HMONITOR", "");
    TestRemotableHandle("HRGN", "");
    TestMedium("");
    if (sizeof(void *) == 8)
    {
        TestPalette("64");
        TestRemotableHandle("HMONITOR", "64");
        TestRemotableHandle("HRGN", "64");
        TestClipFormat();
        TestGlobal();
        TestMetafiles();
        TestSnb();
        TestMedium("64");
    }
    CoUninitialize();
}
