/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     Tests for looking up lines by file name, symbol scopes and bulk type queries
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <windows.h>
#include <dbghelp.h>
#include <cvconst.h>

int extract_msvc_dll(char szFile[MAX_PATH], char szPath[MAX_PATH]);
void cleanup_msvc_dll(void);

#define BASE 0x600000ull

typedef BOOL (WINAPI *ENUM_LINESW)(HANDLE, ULONG64, PCWSTR, PCWSTR, PSYM_ENUMLINES_CALLBACKW, PVOID);
typedef ULONG (WINAPI *GET_OFFSETS)(HANDLE, PCSTR, PCSTR, PDWORD64, ULONG);
typedef BOOL (WINAPI *GET_SCOPE)(HANDLE, ULONG64, DWORD, PSYMBOL_INFO);
typedef BOOL (WINAPI *GET_TYPE_INFO_EX)(HANDLE, DWORD64, PIMAGEHLP_GET_TYPE_INFO_PARAMS);

static HANDLE Process;
static HMODULE Module;

struct lines
{
    ULONG Count;
    ULONG StopAt;
    DWORD64 LastAddress;
    DWORD LastLine;
};

static BOOL CALLBACK CountLines(PSRCCODEINFO Info, PVOID Context)
{
    struct lines *Lines = Context;

    Lines->Count++;
    Lines->LastAddress = Info->Address;
    Lines->LastLine = Info->LineNumber;
    return Lines->Count != Lines->StopAt;
}

static BOOL CALLBACK CountLinesW(PSRCCODEINFOW Info, PVOID Context)
{
    struct lines *Lines = Context;

    ok(Info->SizeOfStruct == sizeof(*Info) && Info->ModBase == BASE, "size %lu base %I64x\n", Info->SizeOfStruct, Info->ModBase);
    ok(wcsstr(Info->FileName, L"uffs.c") || wcsstr(Info->FileName, L"ffslib.c"), "File %ls\n", Info->FileName);
    Lines->Count++;
    Lines->LastAddress = Info->Address;
    Lines->LastLine = Info->LineNumber;
    return Lines->Count != Lines->StopAt;
}

static VOID TestEnumeration(VOID)
{
    static const struct
    {
        PCSTR File;
        DWORD Line;
        DWORD Flags;
        ULONG Count;
    } Tests[] =
    {
        { NULL, 0, 0, 14 },
        { "", 0, 0, 14 },
        { "uffs.c", 0, 0, 6 },
        { "UFFS.C", 0, 0, 6 },
        { "ffslib.c", 0, 0, 8 },
        { "*.c", 0, 0, 14 },
        { "?ffs.c", 0, 0, 6 },
        { "uffs.c", 19, 0, 1 },
        { NULL, 20, 0, 2 },
        { "uffs.c", 21, 0, 0 },
        { "uffs.h", 0, 0, 0 },
        { "uffs.c", 0, ESLFLAG_FULLPATH, 0 },
        { "*\\uffs.c", 0, ESLFLAG_FULLPATH, 6 },
        { "r:/src/trunk/reactos/dll/win32/uffs/uffs.c", 0, ESLFLAG_FULLPATH, 6 },
    };
    ENUM_LINESW EnumLinesW = (ENUM_LINESW)GetProcAddress(Module, "SymEnumLinesW");
    struct lines Lines;
    WCHAR File[MAX_PATH];
    ULONG i;

    for (i = 0; i < ARRAYSIZE(Tests); i++)
    {
        memset(&Lines, 0, sizeof(Lines));
        ok(SymEnumSourceLines(Process, BASE, NULL, Tests[i].File, Tests[i].Line, Tests[i].Flags, CountLines, &Lines),
           "%lu: failed %lu\n", i, GetLastError());
        ok(Lines.Count == Tests[i].Count, "%lu: %lu lines, expected %lu\n", i, Lines.Count, Tests[i].Count);
        if (Tests[i].File)
            MultiByteToWideChar(CP_ACP, 0, Tests[i].File, -1, File, ARRAYSIZE(File));
        memset(&Lines, 0, sizeof(Lines));
        ok(SymEnumSourceLinesW(Process, BASE, NULL, Tests[i].File ? File : NULL, Tests[i].Line, Tests[i].Flags,
                               CountLinesW, &Lines), "%lu: W failed %lu\n", i, GetLastError());
        ok(Lines.Count == Tests[i].Count, "%lu: W %lu lines, expected %lu\n", i, Lines.Count, Tests[i].Count);
    }

    memset(&Lines, 0, sizeof(Lines));
    Lines.StopAt = 2;
    SymEnumSourceLines(Process, BASE, NULL, NULL, 0, 0, CountLines, &Lines);
    ok(Lines.Count == 2, "%lu lines after a stop\n", Lines.Count);

    ok(EnumLinesW != NULL, "SymEnumLinesW missing\n");
    if (!EnumLinesW)
        return;
    memset(&Lines, 0, sizeof(Lines));
    ok(EnumLinesW(Process, BASE, NULL, NULL, CountLinesW, &Lines) && Lines.Count == 14, "%lu lines\n", Lines.Count);
}

static VOID TestByName(VOID)
{
    static const struct
    {
        PCSTR Module;
        PCSTR File;
        DWORD Line;
        DWORD Rva;
    } Tests[] =
    {
        { NULL, "uffs.c", 17, 0x1010 },
        { "uffs", "uffs.c", 19, 0x101b },
        { "uffs", "UFFS/uffs.C", 23, 0x102c },
        { NULL, "r:\\src\\trunk\\reactos\\sdk\\lib\\fslib\\ffslib\\ffslib.c", 35, 0x105e },
        { NULL, "ffslib.c", 20, 0x1070 },
        { NULL, "ffs.c", 17, 0 },
        { "uffs", "uffs.c", 21, 0 },
        { "missing", "uffs.c", 17, 0 },
        { NULL, NULL, 17, 0 },
    };
    IMAGEHLP_LINE64 Line;
    IMAGEHLP_LINEW64 LineW;
    WCHAR ModuleName[64], File[MAX_PATH];
    LONG Displacement;
    BOOL Ret;
    ULONG i;

    for (i = 0; i < ARRAYSIZE(Tests); i++)
    {
        memset(&Line, 0, sizeof(Line));
        Line.SizeOfStruct = sizeof(Line);
        Displacement = -1;
        Ret = SymGetLineFromName64(Process, Tests[i].Module, Tests[i].File, Tests[i].Line, &Displacement, &Line);
        ok(Ret == !!Tests[i].Rva, "%lu: got %d, error %lu\n", i, Ret, GetLastError());
        if (Ret)
        {
            ok(Line.Address == BASE + Tests[i].Rva && Line.LineNumber == Tests[i].Line && !Displacement,
               "%lu: %I64x line %lu displacement %ld\n", i, Line.Address, Line.LineNumber, Displacement);
            ok(Line.FileName && strstr(Line.FileName, "ffs"), "%lu: file %s\n", i, Line.FileName);
        }

        if (Tests[i].Module)
            MultiByteToWideChar(CP_ACP, 0, Tests[i].Module, -1, ModuleName, ARRAYSIZE(ModuleName));
        if (Tests[i].File)
            MultiByteToWideChar(CP_ACP, 0, Tests[i].File, -1, File, ARRAYSIZE(File));
        memset(&LineW, 0, sizeof(LineW));
        LineW.SizeOfStruct = sizeof(LineW);
        Ret = SymGetLineFromNameW64(Process, Tests[i].Module ? ModuleName : NULL, Tests[i].File ? File : NULL,
                                    Tests[i].Line, &Displacement, &LineW);
        ok(Ret == !!Tests[i].Rva, "%lu: W got %d, error %lu\n", i, Ret, GetLastError());
        if (Ret)
            ok(LineW.Address == BASE + Tests[i].Rva && LineW.LineNumber == Tests[i].Line,
               "%lu: W %I64x line %lu\n", i, LineW.Address, LineW.LineNumber);
    }

    /* the returned key continues with the following line */
    memset(&Line, 0, sizeof(Line));
    Line.SizeOfStruct = sizeof(Line);
    if (SymGetLineFromName64(Process, NULL, "uffs.c", 17, &Displacement, &Line))
        ok(SymGetLineNext64(Process, &Line) && Line.LineNumber == 18 && Line.Address == BASE + 0x1015,
           "Next line %lu at %I64x\n", Line.LineNumber, Line.Address);
}

static VOID TestOffsets(VOID)
{
    GET_OFFSETS GetOffsets = (GET_OFFSETS)GetProcAddress(Module, "SymGetFileLineOffsets64");
    DWORD64 Offsets[24];
    ULONG Ret;

    ok(GetOffsets != NULL, "SymGetFileLineOffsets64 missing\n");
    if (!GetOffsets)
        return;
    memset(Offsets, 0xcc, sizeof(Offsets));
    Ret = GetOffsets(Process, NULL, "uffs.c", Offsets, ARRAYSIZE(Offsets));
    ok(Ret == 23, "Highest line %lu\n", Ret);
    ok(Offsets[16] == BASE + 0x1010 && Offsets[17] == BASE + 0x1015 && Offsets[22] == BASE + 0x102c,
       "%I64x %I64x %I64x\n", Offsets[16], Offsets[17], Offsets[22]);
    ok(Offsets[15] == 0xccccccccccccccccull && Offsets[20] == 0xccccccccccccccccull &&
       Offsets[23] == 0xccccccccccccccccull, "Lines without code were written\n");
    memset(Offsets, 0xcc, sizeof(Offsets));
    Ret = GetOffsets(Process, "uffs", "uffs.c", Offsets, 17);
    ok(Ret == 23 && Offsets[16] == BASE + 0x1010 && Offsets[17] == 0xccccccccccccccccull,
       "Small buffer: %lu %I64x %I64x\n", Ret, Offsets[16], Offsets[17]);
    ok(!GetOffsets(Process, NULL, "missing.c", Offsets, ARRAYSIZE(Offsets)), "Found a missing file\n");
}

static VOID TestTypes(VOID)
{
    struct record
    {
        DWORD Offset;
        PWSTR Name;
        ULONG64 Valid;
        DWORD Nested;
    } Records[4];
    IMAGEHLP_SYMBOL_TYPE_INFO Kinds[] = { TI_GET_OFFSET, TI_GET_SYMNAME, TI_GTIEX_REQS_VALID, TI_GET_THISADJUST };
    ULONG_PTR Offsets[] = { FIELD_OFFSET(struct record, Offset), FIELD_OFFSET(struct record, Name),
                            FIELD_OFFSET(struct record, Valid), FIELD_OFFSET(struct record, Nested) };
    ULONG Sizes[] = { sizeof(DWORD), sizeof(PWSTR), sizeof(ULONG64), sizeof(DWORD) };
    static const PCWSTR Names[] = { L"Length", L"MaximumLength", L"Buffer" };
    static const DWORD Expected[] = { 0, 2, 4 };
    GET_TYPE_INFO_EX GetTypeInfoEx = (GET_TYPE_INFO_EX)GetProcAddress(Module, "SymGetTypeInfoEx");
    GET_SCOPE GetScope = (GET_SCOPE)GetProcAddress(Module, "SymGetScope");
    BYTE Buffer[sizeof(SYMBOL_INFO) + 64];
    PSYMBOL_INFO Info = (PSYMBOL_INFO)Buffer;
    IMAGEHLP_GET_TYPE_INFO_PARAMS Params;
    ULONG64 Valid[4];
    DWORD Parent;
    ULONG Id, i;

    ok(GetTypeInfoEx && GetScope, "Exports missing\n");
    if (!GetTypeInfoEx || !GetScope)
        return;

    memset(Buffer, 0, sizeof(Buffer));
    Info->SizeOfStruct = sizeof(*Info);
    Info->MaxNameLen = 64;
    ok(SymGetTypeFromName(Process, BASE, "_UNICODE_STRING", Info), "Type not found: %lu\n", GetLastError());
    Id = Info->TypeIndex;

    memset(&Params, 0, sizeof(Params));
    memset(Records, 0, sizeof(Records));
    Params.SizeOfStruct = sizeof(Params);
    Params.Flags = IMAGEHLP_GET_TYPE_INFO_CHILDREN;
    Params.NumIds = 1;
    Params.TypeIds = &Id;
    Params.TagFilter = 1ull << SymTagData;
    Params.NumReqs = ARRAYSIZE(Kinds);
    Params.ReqKinds = Kinds;
    Params.ReqOffsets = Offsets;
    Params.ReqSizes = Sizes;
    Params.ReqStride = sizeof(Records[0]);
    Params.BufferSize = sizeof(Records);
    Params.Buffer = Records;
    Params.NumReqsValid = ARRAYSIZE(Valid);
    Params.ReqsValid = Valid;
    ok(GetTypeInfoEx(Process, BASE, &Params), "SymGetTypeInfoEx failed: %lu\n", GetLastError());
    ok(Params.EntriesMatched == 3 && Params.EntriesFilled == 3, "%lu matched, %lu filled\n", Params.EntriesMatched,
       Params.EntriesFilled);
    ok(Params.TagsFound == 1ull << SymTagData, "Tags %I64x\n", Params.TagsFound);
    ok((Params.AllReqsValid & 7) == 7, "Valid %I64x\n", Params.AllReqsValid);
    for (i = 0; i < 3 && i < Params.EntriesFilled; i++)
    {
        ok(Records[i].Offset == Expected[i] && Records[i].Name && !wcscmp(Records[i].Name, Names[i]) &&
           (Valid[i] & 7) == 7, "%lu: offset %lu name %ls valid %I64x\n", i, Records[i].Offset, Records[i].Name, Valid[i]);
        LocalFree(Records[i].Name);
    }

    /* only what fits is filled, the type itself is counted by its tag */
    memset(Records, 0, sizeof(Records));
    Params.BufferSize = sizeof(Records[0]);
    ok(GetTypeInfoEx(Process, BASE, &Params) && Params.EntriesMatched == 3 && Params.EntriesFilled == 1 && !Records[1].Name,
       "%lu matched, %lu filled\n", Params.EntriesMatched, Params.EntriesFilled);
    LocalFree(Records[0].Name);
    Params.Flags = 0;
    ok(GetTypeInfoEx(Process, BASE, &Params) && !Params.EntriesMatched && Params.TagsFound == 1ull << SymTagUDT,
       "%lu matched, tags %I64x\n", Params.EntriesMatched, Params.TagsFound);
    Offsets[3] = sizeof(Records[0]) - 1;
    ok(!GetTypeInfoEx(Process, BASE, &Params), "Request past the record accepted\n");

    ok(SymFromAddr(Process, BASE + 0x1010, NULL, Info), "DllMain not found: %lu\n", GetLastError());
    ok(SymGetTypeInfo(Process, BASE, Info->Index, TI_GET_LEXICALPARENT, &Parent), "No parent: %lu\n", GetLastError());
    Id = Info->Index;
    ok(GetScope(Process, BASE, Id, Info) && Info->Scope == Parent && Parent && Info->Address == BASE + 0x1010,
       "Scope %lu, expected %lu\n", Info->Scope, Parent);
}

START_TEST(SourceLines)
{
    char File[MAX_PATH], Path[MAX_PATH];
    DWORD Options = SymGetOptions();
    DWORD64 Base;

    Process = GetCurrentProcess();
    Module = LoadLibraryW(L"dbghelp.dll");
    if (!extract_msvc_dll(File, Path))
        return;
    SymSetOptions(Options | SYMOPT_LOAD_LINES);
    ok(SymInitialize(Process, Path, FALSE), "SymInitialize failed: %lu\n", GetLastError());
    Base = SymLoadModule64(Process, NULL, File, NULL, BASE, 0);
    ok(Base == BASE, "SymLoadModule64: %I64x\n", Base);
    if (Base == BASE)
    {
        TestEnumeration();
        TestByName();
        TestOffsets();
        TestTypes();
    }
    SymCleanup(Process);
    SymSetOptions(Options);
    cleanup_msvc_dll();
}
