/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     How a link opens its file: what others may do meanwhile, and what it does when they have the file open
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "shelllinkworld.h"

#define LINK_FILE L"C:\\links\\open.lnk"
#define COPIED_SIZE (1024 * 1024)
#define SHARE_ALL (FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE)
#define SHARING_ERROR HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION)

/* Long enough for more than one read */
static WCHAR Arguments[5001];
static UINT Reads;

/* A link file. Zeros behind the end of the link make it as large as asked */
static void PutLink(ULONG Size = 0)
{
    HostStream *Stream = new HostStream;
    BYTE *Zeros;

    HostPutHeader(Stream, SLDF_HAS_ARGS | SLDF_UNICODE);
    HostPutString(Stream, Arguments);
    Stream->PutLong(0);
    if (Size > Stream->Size)
    {
        Zeros = (BYTE *)calloc(1, Size);
        Stream->Put(Zeros, Size - Stream->Size);
        free(Zeros);
    }
    HostPutFile(LINK_FILE, Stream);
    Stream->Release();
    HostFileStreams = Reads = 0;
}

static void CheckLoad(PCSTR What, DWORD Mode, HRESULT Expected, UINT Streams)
{
    static WCHAR Text[_countof(Arguments)];
    const UINT Before = HostOpenCount();
    LPOLESTR Name = NULL;
    HOST_LINK Link;
    HRESULT hr = Link.File->Load(LINK_FILE, Mode);

    HOST_CHECK_MSG(hr == Expected, "%s: %x, expected %x", What, (unsigned)hr, (unsigned)Expected);
    HOST_CHECK_MSG(HostFileStreams == Streams, "%s: %u streams on the file", What, HostFileStreams);
    HOST_CHECK_MSG(HostOpenCount() == Before, "%s: the file stays open", What);
    HOST_CHECK(Link.File->GetCurFile(&Name) == (Expected == S_OK ? S_OK : S_FALSE));
    CoTaskMemFree(Name);
    if (Expected != S_OK)
        return;
    Text[0] = 0;
    HOST_CHECK(Link.Link->GetArguments(Text, _countof(Text)) == S_OK);
    HOST_CHECK_MSG(!wcscmp(Text, Arguments), "%s: other contents", What);
}

static HANDLE OpenLink(DWORD Access, DWORD Share)
{
    return CreateFileW(LINK_FILE, Access, Share, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
}

/* While the file is copied, others can read and delete it, but not write to it */
static void UseWhileRead()
{
    HANDLE File;

    if (Reads++)
        return;
    HostLastError = 0;
    File = OpenLink(GENERIC_WRITE, SHARE_ALL);
    HOST_CHECK_MSG(File == INVALID_HANDLE_VALUE, "somebody can write to the link while it is read");
    HOST_CHECK(GetLastError() == ERROR_SHARING_VIOLATION);
    if (File != INVALID_HANDLE_VALUE)
        CloseHandle(File);
    File = OpenLink(GENERIC_READ, SHARE_ALL);
    HOST_CHECK(File != INVALID_HANDLE_VALUE);
    if (File != INVALID_HANDLE_VALUE)
        CloseHandle(File);
    HOST_CHECK_MSG(DeleteFileW(LINK_FILE), "nobody can delete the link while it is read");
}

static void TestUseWhileRead()
{
    PutLink();
    HostReadHook = UseWhileRead;
    CheckLoad("deleted while it is read", STGM_READ, S_OK, 0);
    HostReadHook = NULL;
    HOST_CHECK_MSG(Reads > 1, "%u reads", Reads);
    HOST_CHECK(!HostFind(LINK_FILE));
}

/* Only the stream on the file lets others write, so it reads a link that somebody has open for writing */
static void TestOtherOpener()
{
    static struct { PCSTR Name; DWORD Access, Share; HRESULT Result; UINT Streams; } const Cases[] =
    {
        { "reader", GENERIC_READ, FILE_SHARE_READ, S_OK, 0 },
        { "reader that shares all", GENERIC_READ, SHARE_ALL, S_OK, 0 },
        { "deleter", DELETE, SHARE_ALL, S_OK, 0 },
        { "writer", GENERIC_WRITE, FILE_SHARE_READ, S_OK, 1 },
        { "writer that shares all", GENERIC_READ | GENERIC_WRITE, SHARE_ALL, S_OK, 1 },
        { "writer that shares nothing", GENERIC_WRITE, 0, SHARING_ERROR, 1 },
        { "reader that shares nothing", GENERIC_READ, 0, SHARING_ERROR, 1 },
        { "reader that shares no reading", GENERIC_READ, FILE_SHARE_WRITE | FILE_SHARE_DELETE, SHARING_ERROR, 1 },
    };

    for (UINT i = 0; i < _countof(Cases); i++)
    {
        HANDLE Other;

        PutLink();
        Other = OpenLink(Cases[i].Access, Cases[i].Share);
        HOST_CHECK(Other != INVALID_HANDLE_VALUE);
        CheckLoad(Cases[i].Name, STGM_READ, Cases[i].Result, Cases[i].Streams);
        CloseHandle(Other);
        HostFileStreams = 0;
        CheckLoad("closed again", STGM_READ, S_OK, 0);
    }
}

/* Any other error is the result, and no second try with a stream hides it */
static void TestErrors()
{
    HostRemove(LINK_FILE);
    HostFileStreams = 0;
    CheckLoad("missing file", STGM_READ, HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND), 0);
    HostAdd(LINK_FILE, FILE_ATTRIBUTE_DIRECTORY);
    CheckLoad("folder", STGM_READ, HRESULT_FROM_WIN32(ERROR_ACCESS_DENIED), 0);
    PutLink();
    HostFind(LINK_FILE)->Error = ERROR_ACCESS_DENIED;
    CheckLoad("no access", STGM_READ, HRESULT_FROM_WIN32(ERROR_ACCESS_DENIED), 0);
    PutLink();
    HostReadLimit = 4096;
    HostReadError = ERROR_CRC;
    CheckLoad("bad sector", STGM_READ, HRESULT_FROM_WIN32(ERROR_CRC), 0);
    HostReadError = 0;
    CheckLoad("early end", STGM_READ, HRESULT_FROM_WIN32(ERROR_HANDLE_EOF), 0);
    HostReadLimit = ~0U;
}

static void TestSizes()
{
    PutLink(COPIED_SIZE);
    CheckLoad("largest copy", STGM_READ, S_OK, 0);
    PutLink(COPIED_SIZE + 1);
    CheckLoad("too large for a copy", STGM_READ, S_OK, 1);
    PutLink();
    HostSizeError = ERROR_INVALID_FUNCTION;
    CheckLoad("no size", STGM_READ, S_OK, 1);
    HostSizeError = 0;
}

/* Who wants to write, or says what others may do, gets the stream on the file */
static void TestModes()
{
    static struct { PCSTR Name; DWORD Mode; UINT Streams; } const Cases[] =
    {
        { "read", STGM_READ, 0 },
        { "read, deny none", STGM_READ | STGM_SHARE_DENY_NONE, 0 },
        { "read, deny write", STGM_READ | STGM_SHARE_DENY_WRITE, 1 },
        { "read, exclusive", STGM_READ | STGM_SHARE_EXCLUSIVE, 1 },
        { "write", STGM_WRITE, 1 },
        { "read and write", STGM_READWRITE, 1 },
    };

    for (UINT i = 0; i < _countof(Cases); i++)
    {
        PutLink();
        CheckLoad(Cases[i].Name, Cases[i].Mode, S_OK, Cases[i].Streams);
    }
}

int main()
{
    static void (*const Tests[])() = { TestUseWhileRead, TestOtherOpener, TestErrors, TestSizes, TestModes };

    for (UINT i = 0; i < _countof(Arguments) - 1; i++)
        Arguments[i] = L'a' + i % 26;
    for (UINT i = 0; i < _countof(Tests); i++)
    {
        HostReset();
        Tests[i]();
    }
    HOST_CHECK(!HostStreams && !HostOpenCount());
    return HOST_CHECK_DONE();
}
