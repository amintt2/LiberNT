/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test for I/O rings
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include <ioringapi.h>

#define BLOCK 4096

static HRESULT (WINAPI *pQueryIoRingCapabilities)(IORING_CAPABILITIES *);
static BOOL (WINAPI *pIsIoRingOpSupported)(HIORING, IORING_OP_CODE);
static HRESULT (WINAPI *pCreateIoRing)(IORING_VERSION, IORING_CREATE_FLAGS, UINT32, UINT32, HIORING *);
static HRESULT (WINAPI *pGetIoRingInfo)(HIORING, IORING_INFO *);
static HRESULT (WINAPI *pSubmitIoRing)(HIORING, UINT32, UINT32, UINT32 *);
static HRESULT (WINAPI *pCloseIoRing)(HIORING);
static HRESULT (WINAPI *pPopIoRingCompletion)(HIORING, IORING_CQE *);
static HRESULT (WINAPI *pSetIoRingCompletionEvent)(HIORING, HANDLE);
static HRESULT (WINAPI *pBuildIoRingCancelRequest)(HIORING, IORING_HANDLE_REF, UINT_PTR, UINT_PTR);
static HRESULT (WINAPI *pBuildIoRingReadFile)(HIORING, IORING_HANDLE_REF, IORING_BUFFER_REF, UINT32, UINT64, UINT_PTR, IORING_SQE_FLAGS);
static HRESULT (WINAPI *pBuildIoRingWriteFile)(HIORING, IORING_HANDLE_REF, IORING_BUFFER_REF, UINT32, UINT64, FILE_WRITE_FLAGS, UINT_PTR, IORING_SQE_FLAGS);
static HRESULT (WINAPI *pBuildIoRingFlushFile)(HIORING, IORING_HANDLE_REF, FILE_FLUSH_MODE, UINT_PTR, IORING_SQE_FLAGS);
static HRESULT (WINAPI *pBuildIoRingRegisterFileHandles)(HIORING, UINT32, HANDLE const [], UINT_PTR);
static HRESULT (WINAPI *pBuildIoRingRegisterBuffers)(HIORING, UINT32, IORING_BUFFER_INFO const [], UINT_PTR);
static HRESULT (WINAPI *pBuildIoRingReadFileScatter)(HIORING, IORING_HANDLE_REF, UINT32, FILE_SEGMENT_ELEMENT [], UINT32, UINT64, UINT_PTR, IORING_SQE_FLAGS);
static HRESULT (WINAPI *pBuildIoRingWriteFileGather)(HIORING, IORING_HANDLE_REF, UINT32, FILE_SEGMENT_ELEMENT [], UINT32, UINT64, FILE_WRITE_FLAGS, UINT_PTR, IORING_SQE_FLAGS);

static BOOL LoadFunctions(void)
{
    HMODULE Module = GetModuleHandleW(L"kernelbase.dll");

#define LOAD(Name) p##Name = (void *)GetProcAddress(Module, #Name); if (!p##Name) { skip(#Name " is missing\n"); return FALSE; }
    LOAD(QueryIoRingCapabilities)
    LOAD(IsIoRingOpSupported)
    LOAD(CreateIoRing)
    LOAD(GetIoRingInfo)
    LOAD(SubmitIoRing)
    LOAD(CloseIoRing)
    LOAD(PopIoRingCompletion)
    LOAD(SetIoRingCompletionEvent)
    LOAD(BuildIoRingCancelRequest)
    LOAD(BuildIoRingReadFile)
    LOAD(BuildIoRingWriteFile)
    LOAD(BuildIoRingFlushFile)
    LOAD(BuildIoRingRegisterFileHandles)
    LOAD(BuildIoRingRegisterBuffers)
#undef LOAD
    pBuildIoRingReadFileScatter = (void *)GetProcAddress(Module, "BuildIoRingReadFileScatter");
    pBuildIoRingWriteFileGather = (void *)GetProcAddress(Module, "BuildIoRingWriteFileGather");
    return TRUE;
}

static IORING_HANDLE_REF RawFile(HANDLE File)
{
    IORING_HANDLE_REF Reference = { IORING_REF_RAW };

    Reference.Handle.Handle = File;
    return Reference;
}

static IORING_HANDLE_REF RegisteredFile(UINT32 Index)
{
    IORING_HANDLE_REF Reference = { IORING_REF_REGISTERED };

    Reference.Handle.Index = Index;
    return Reference;
}

static IORING_BUFFER_REF RawBuffer(void *Address)
{
    IORING_BUFFER_REF Reference = { IORING_REF_RAW };

    Reference.Buffer.Address = Address;
    return Reference;
}

static IORING_BUFFER_REF RegisteredBuffer(UINT32 Index, UINT32 Offset)
{
    IORING_BUFFER_REF Reference = { IORING_REF_REGISTERED };

    Reference.Buffer.IndexAndOffset.BufferIndex = Index;
    Reference.Buffer.IndexAndOffset.Offset = Offset;
    return Reference;
}

static HIORING CreateRing(IORING_VERSION Version, UINT32 Submissions, UINT32 Completions)
{
    IORING_CREATE_FLAGS Flags = { IORING_CREATE_REQUIRED_FLAGS_NONE, IORING_CREATE_ADVISORY_FLAGS_NONE };
    HIORING Ring = NULL;
    HRESULT Result = pCreateIoRing(Version, Flags, Submissions, Completions, &Ring);

    ok(Result == S_OK, "CreateIoRing returned %lx\n", Result);
    return Ring;
}

static void ExpectCompletion(HIORING Ring, UINT_PTR UserData, HRESULT Code, ULONG_PTR Information, int Line)
{
    IORING_CQE Entry = { 0 };
    HRESULT Result = pPopIoRingCompletion(Ring, &Entry);

    ok_(__FILE__, Line)(Result == S_OK, "PopIoRingCompletion returned %lx\n", Result);
    ok_(__FILE__, Line)(Entry.UserData == UserData, "user data %Ix, expected %Ix\n", Entry.UserData, UserData);
    ok_(__FILE__, Line)(Entry.ResultCode == Code, "result %lx, expected %lx\n", Entry.ResultCode, Code);
    ok_(__FILE__, Line)(Entry.Information == Information, "information %Iu, expected %Iu\n", (UINT_PTR)Entry.Information, (UINT_PTR)Information);
}
#define EXPECT(Ring, UserData, Code, Information) ExpectCompletion(Ring, UserData, Code, Information, __LINE__)

static void TestCreate(IORING_CAPABILITIES *Capabilities)
{
    IORING_CREATE_FLAGS Flags = { IORING_CREATE_REQUIRED_FLAGS_NONE, IORING_CREATE_ADVISORY_FLAGS_NONE };
    IORING_INFO Info = { 0 };
    IORING_CQE Entry;
    HIORING Ring = NULL;
    HRESULT Result;

    Result = pCreateIoRing(IORING_VERSION_1, Flags, Capabilities->MaxSubmissionQueueSize + 1, 0, &Ring);
    ok(Result == IORING_E_SUBMISSION_QUEUE_TOO_BIG, "got %lx\n", Result);
    Result = pCreateIoRing(IORING_VERSION_1, Flags, 8, Capabilities->MaxCompletionQueueSize + 1, &Ring);
    ok(Result == IORING_E_COMPLETION_QUEUE_TOO_BIG, "got %lx\n", Result);
    Result = pCreateIoRing((IORING_VERSION)12345, Flags, 8, 8, &Ring);
    ok(Result == IORING_E_VERSION_NOT_SUPPORTED, "got %lx\n", Result);

    Ring = CreateRing(IORING_VERSION_1, 5, 3);
    if (!Ring)
        return;
    Result = pGetIoRingInfo(Ring, &Info);
    ok(Result == S_OK, "got %lx\n", Result);
    ok(Info.IoRingVersion == IORING_VERSION_1, "version %d\n", Info.IoRingVersion);
    ok(Info.SubmissionQueueSize == 8, "submission queue %u\n", Info.SubmissionQueueSize);
    ok(Info.CompletionQueueSize == 16, "completion queue %u\n", Info.CompletionQueueSize);
    ok(pIsIoRingOpSupported(Ring, IORING_OP_READ), "read is not supported\n");
    ok(!pIsIoRingOpSupported(Ring, IORING_OP_WRITE), "write is supported by version 1\n");
    ok(!pIsIoRingOpSupported(Ring, (IORING_OP_CODE)99), "operation 99 is supported\n");
    Result = pPopIoRingCompletion(Ring, &Entry);
    ok(Result == S_FALSE, "got %lx\n", Result);
    Result = pCloseIoRing(Ring);
    ok(Result == S_OK, "got %lx\n", Result);
    ok(!pIsIoRingOpSupported(NULL, IORING_OP_READ), "read is supported without a ring\n");
}

static void TestTransfers(HANDLE File)
{
    static UCHAR Out[2 * BLOCK], In[2 * BLOCK];
    IORING_BUFFER_INFO Buffer = { In, sizeof(In) };
    UINT32 Submitted = 0, i;
    HANDLE Event;
    HIORING Ring;
    HRESULT Result;

    Ring = CreateRing(IORING_VERSION_3, 8, 16);
    if (!Ring)
        return;
    for (i = 0; i < sizeof(Out); i++)
        Out[i] = (UCHAR)(i * 7 + i / 256);
    Event = CreateEventW(NULL, FALSE, FALSE, NULL);
    Result = pSetIoRingCompletionEvent(Ring, Event);
    ok(Result == S_OK, "got %lx\n", Result);

    Result = pBuildIoRingWriteFile(Ring, RawFile(File), RawBuffer(Out), sizeof(Out), 0, FILE_WRITE_FLAGS_NONE, 1, IOSQE_FLAGS_NONE);
    ok(Result == S_OK, "got %lx\n", Result);
    Result = pSubmitIoRing(Ring, 1, 10000, &Submitted);
    ok(Result == S_OK, "got %lx\n", Result);
    ok(Submitted == 1, "submitted %u\n", Submitted);
    ok(WaitForSingleObject(Event, 0) == WAIT_OBJECT_0, "the event is not set\n");
    EXPECT(Ring, 1, S_OK, sizeof(Out));

    Result = pBuildIoRingRegisterFileHandles(Ring, 1, &File, 2);
    ok(Result == S_OK, "got %lx\n", Result);
    Result = pBuildIoRingRegisterBuffers(Ring, 1, &Buffer, 3);
    ok(Result == S_OK, "got %lx\n", Result);
    Result = pSubmitIoRing(Ring, 2, 10000, &Submitted);
    ok(Result == S_OK, "got %lx\n", Result);
    ok(Submitted == 2, "submitted %u\n", Submitted);
    EXPECT(Ring, 2, S_OK, 0);
    EXPECT(Ring, 3, S_OK, 0);

    Result = pBuildIoRingReadFile(Ring, RegisteredFile(0), RegisteredBuffer(0, BLOCK), BLOCK, BLOCK, 4, IOSQE_FLAGS_NONE);
    ok(Result == S_OK, "got %lx\n", Result);
    Result = pSubmitIoRing(Ring, 1, 10000, NULL);
    ok(Result == S_OK, "got %lx\n", Result);
    EXPECT(Ring, 4, S_OK, BLOCK);
    ok(!memcmp(In + BLOCK, Out + BLOCK, BLOCK), "the data differs\n");
    ok(In[0] == 0 && In[BLOCK - 1] == 0, "the read wrote before its offset\n");

    Result = pBuildIoRingReadFile(Ring, RawFile(File), RawBuffer(In), BLOCK, sizeof(Out), 5, IOSQE_FLAGS_NONE);
    ok(Result == S_OK, "got %lx\n", Result);
    Result = pSubmitIoRing(Ring, 1, 10000, NULL);
    ok(Result == S_OK, "got %lx\n", Result);
    EXPECT(Ring, 5, HRESULT_FROM_WIN32(ERROR_HANDLE_EOF), 0);

    Result = pBuildIoRingFlushFile(Ring, RegisteredFile(0), FILE_FLUSH_DEFAULT, 6, IOSQE_FLAGS_DRAIN_PRECEDING_OPS);
    ok(Result == S_OK, "got %lx\n", Result);
    Result = pSubmitIoRing(Ring, 1, 10000, NULL);
    ok(Result == S_OK, "got %lx\n", Result);
    EXPECT(Ring, 6, S_OK, 0);

    for (i = 0; i < 8; i++)
    {
        Result = pBuildIoRingFlushFile(Ring, RegisteredFile(0), FILE_FLUSH_DEFAULT, 7, IOSQE_FLAGS_NONE);
        ok(Result == S_OK, "%u: got %lx\n", i, Result);
    }
    Result = pBuildIoRingFlushFile(Ring, RegisteredFile(0), FILE_FLUSH_DEFAULT, 7, IOSQE_FLAGS_NONE);
    ok(Result == IORING_E_SUBMISSION_QUEUE_FULL, "got %lx\n", Result);

    pCloseIoRing(Ring);
    CloseHandle(Event);
}

static void TestSegments(const WCHAR *Path)
{
    FILE_SEGMENT_ELEMENT Segments[3];
    UCHAR *Memory;
    HIORING Ring;
    HANDLE File;
    HRESULT Result;

    if (!pBuildIoRingReadFileScatter || !pBuildIoRingWriteFileGather)
    {
        skip("no scatter and gather operations\n");
        return;
    }
    File = CreateFileW(Path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                       OPEN_EXISTING, FILE_FLAG_OVERLAPPED | FILE_FLAG_NO_BUFFERING, NULL);
    ok(File != INVALID_HANDLE_VALUE, "CreateFileW failed with %lu\n", GetLastError());
    Memory = VirtualAlloc(NULL, 4 * BLOCK, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    Ring = CreateRing(IORING_VERSION_4, 4, 8);
    if (File == INVALID_HANDLE_VALUE || !Memory || !Ring)
        return;
    memset(Memory, 'a', BLOCK);
    memset(Memory + BLOCK, 'b', BLOCK);

    memset(Segments, 0, sizeof(Segments));
    Segments[0].Buffer = PtrToPtr64(Memory + BLOCK);
    Segments[1].Buffer = PtrToPtr64(Memory);
    Result = pBuildIoRingWriteFileGather(Ring, RawFile(File), 2, Segments, 2 * BLOCK, 0, FILE_WRITE_FLAGS_NONE, 1, IOSQE_FLAGS_NONE);
    ok(Result == S_OK, "got %lx\n", Result);
    Result = pSubmitIoRing(Ring, 1, 10000, NULL);
    ok(Result == S_OK, "got %lx\n", Result);
    EXPECT(Ring, 1, S_OK, 2 * BLOCK);

    Segments[0].Buffer = PtrToPtr64(Memory + 2 * BLOCK);
    Segments[1].Buffer = PtrToPtr64(Memory + 3 * BLOCK);
    Result = pBuildIoRingReadFileScatter(Ring, RawFile(File), 2, Segments, 2 * BLOCK, 0, 2, IOSQE_FLAGS_NONE);
    ok(Result == S_OK, "got %lx\n", Result);
    Result = pSubmitIoRing(Ring, 1, 10000, NULL);
    ok(Result == S_OK, "got %lx\n", Result);
    EXPECT(Ring, 2, S_OK, 2 * BLOCK);
    ok(Memory[2 * BLOCK] == 'b' && Memory[3 * BLOCK - 1] == 'b', "the first segment is wrong\n");
    ok(Memory[3 * BLOCK] == 'a' && Memory[4 * BLOCK - 1] == 'a', "the second segment is wrong\n");

    pCloseIoRing(Ring);
    CloseHandle(File);
    VirtualFree(Memory, 0, MEM_RELEASE);
}

/* A message that does not fit gives its first bytes and ERROR_MORE_DATA, as ReadFile does */
static void TestMessage(void)
{
    WCHAR Name[64];
    HANDLE Server, Client;
    UCHAR Data[4] = { 0 };
    DWORD Written, Mode = PIPE_READMODE_MESSAGE;
    HIORING Ring;
    HRESULT Result;

    StringCchPrintfW(Name, ARRAYSIZE(Name), L"\\\\.\\pipe\\kernel32_apitest_ioring_message_%lu", GetCurrentProcessId());
    Server = CreateNamedPipeW(Name, PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
                              PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE, 1, 512, 512, 0, NULL);
    ok(Server != INVALID_HANDLE_VALUE, "CreateNamedPipeW failed with %lu\n", GetLastError());
    if (Server == INVALID_HANDLE_VALUE)
        return;
    Client = CreateFileW(Name, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    ok(Client != INVALID_HANDLE_VALUE, "CreateFileW failed with %lu\n", GetLastError());
    Ring = CreateRing(IORING_VERSION_3, 4, 8);
    if (Client != INVALID_HANDLE_VALUE && Ring)
    {
        ok(SetNamedPipeHandleState(Client, &Mode, NULL, NULL), "SetNamedPipeHandleState failed with %lu\n", GetLastError());
        ok(WriteFile(Client, "message", 7, &Written, NULL), "WriteFile failed with %lu\n", GetLastError());

        Result = pBuildIoRingReadFile(Ring, RawFile(Server), RawBuffer(Data), sizeof(Data), 0, 1, IOSQE_FLAGS_NONE);
        ok(Result == S_OK, "got %lx\n", Result);
        Result = pSubmitIoRing(Ring, 1, 10000, NULL);
        ok(Result == S_OK, "got %lx\n", Result);
        EXPECT(Ring, 1, HRESULT_FROM_WIN32(ERROR_MORE_DATA), 4);
        ok(!memcmp(Data, "mess", 4), "the first part differs\n");

        Result = pBuildIoRingReadFile(Ring, RawFile(Server), RawBuffer(Data), sizeof(Data), 0, 2, IOSQE_FLAGS_NONE);
        ok(Result == S_OK, "got %lx\n", Result);
        Result = pSubmitIoRing(Ring, 1, 10000, NULL);
        ok(Result == S_OK, "got %lx\n", Result);
        EXPECT(Ring, 2, S_OK, 3);
        ok(!memcmp(Data, "age", 3), "the second part differs\n");
    }
    if (Ring)
        pCloseIoRing(Ring);
    if (Client != INVALID_HANDLE_VALUE)
        CloseHandle(Client);
    CloseHandle(Server);
}

static void TestCancel(void)
{
    WCHAR Name[64];
    HANDLE Server, Client;
    UCHAR Data[4] = { 0 };
    UINT32 Submitted = 0;
    IORING_CQE Entry;
    HIORING Ring;
    HRESULT Result;
    DWORD Written;

    StringCchPrintfW(Name, ARRAYSIZE(Name), L"\\\\.\\pipe\\kernel32_apitest_ioring_%lu", GetCurrentProcessId());
    Server = CreateNamedPipeW(Name, PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE, PIPE_TYPE_BYTE, 1, 512, 512, 0, NULL);
    ok(Server != INVALID_HANDLE_VALUE, "CreateNamedPipeW failed with %lu\n", GetLastError());
    Client = CreateFileW(Name, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    ok(Client != INVALID_HANDLE_VALUE, "CreateFileW failed with %lu\n", GetLastError());
    Ring = CreateRing(IORING_VERSION_3, 4, 8);
    if (Server == INVALID_HANDLE_VALUE || Client == INVALID_HANDLE_VALUE || !Ring)
        return;

    Result = pBuildIoRingReadFile(Ring, RawFile(Server), RawBuffer(Data), sizeof(Data), 0, 1, IOSQE_FLAGS_NONE);
    ok(Result == S_OK, "got %lx\n", Result);
    Result = pSubmitIoRing(Ring, 1, 50, &Submitted);
    ok(FAILED(Result), "the wait for a read of an empty pipe gives %lx\n", Result);
    if (Result != HRESULT_FROM_WIN32(ERROR_TIMEOUT))
        trace("a wait that ends without a completion gives %lx\n", Result);
    ok(Submitted == 1, "submitted %u\n", Submitted);
    ok(pPopIoRingCompletion(Ring, &Entry) == S_FALSE, "the read completed\n");

    Result = pBuildIoRingCancelRequest(Ring, RawFile(Server), 99, 2);
    ok(Result == S_OK, "got %lx\n", Result);
    Result = pSubmitIoRing(Ring, 1, 10000, NULL);
    ok(Result == S_OK, "got %lx\n", Result);
    EXPECT(Ring, 2, HRESULT_FROM_WIN32(ERROR_NOT_FOUND), 0);

    Result = pBuildIoRingReadFile(Ring, RawFile(Server), RawBuffer(Data), sizeof(Data), 0, 3, IOSQE_FLAGS_NONE);
    ok(Result == S_OK, "got %lx\n", Result);
    Result = pBuildIoRingCancelRequest(Ring, RawFile(Server), 1, 4);
    ok(Result == S_OK, "got %lx\n", Result);
    Result = pSubmitIoRing(Ring, 2, 10000, NULL);
    ok(Result == S_OK, "got %lx\n", Result);
    Result = pPopIoRingCompletion(Ring, &Entry);
    ok(Result == S_OK, "got %lx\n", Result);
    if (Entry.UserData == 1)
    {
        ok(Entry.ResultCode == HRESULT_FROM_WIN32(ERROR_OPERATION_ABORTED), "result %lx\n", Entry.ResultCode);
        EXPECT(Ring, 4, S_OK, 0);
    }
    else
    {
        ok(Entry.UserData == 4 && Entry.ResultCode == S_OK, "%Ix: result %lx\n", Entry.UserData, Entry.ResultCode);
        EXPECT(Ring, 1, HRESULT_FROM_WIN32(ERROR_OPERATION_ABORTED), 0);
    }

    ok(WriteFile(Client, "ring", 4, &Written, NULL), "WriteFile failed with %lu\n", GetLastError());
    Result = pSubmitIoRing(Ring, 1, 10000, &Submitted);
    ok(Result == S_OK, "got %lx\n", Result);
    ok(Submitted == 0, "submitted %u\n", Submitted);
    EXPECT(Ring, 3, S_OK, 4);
    ok(!memcmp(Data, "ring", 4), "the data differs\n");

    pCloseIoRing(Ring);
    CloseHandle(Client);
    CloseHandle(Server);
}

START_TEST(IoRing)
{
    WCHAR Directory[MAX_PATH], Path[MAX_PATH];
    IORING_CAPABILITIES Capabilities = { 0 };
    HRESULT Result;
    DWORD Length;
    HANDLE File;

    if (!LoadFunctions())
        return;
    Result = pQueryIoRingCapabilities(&Capabilities);
    ok(Result == S_OK, "got %lx\n", Result);
    ok(Capabilities.MaxSubmissionQueueSize == 0x10000, "submission queue %x\n", Capabilities.MaxSubmissionQueueSize);
    ok(Capabilities.MaxCompletionQueueSize == 0x20000, "completion queue %x\n", Capabilities.MaxCompletionQueueSize);
    if (Capabilities.MaxVersion < IORING_VERSION_3)
    {
        skip("I/O ring version %d is too old\n", Capabilities.MaxVersion);
        return;
    }
    TestCreate(&Capabilities);

    TestMessage();
    TestCancel();

    Length = GetTempPathW(ARRAYSIZE(Directory), Directory);
    if (Length == 0 || Length >= ARRAYSIZE(Directory) || !GetTempFileNameW(Directory, L"ior", 0, Path))
    {
        skip("No temporary file: %lu\n", GetLastError());
        return;
    }
    /* GetTempFileNameW has created the file */
    File = CreateFileW(Path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                       OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
    ok(File != INVALID_HANDLE_VALUE, "CreateFileW failed with %lu\n", GetLastError());
    if (File != INVALID_HANDLE_VALUE)
    {
        TestTransfers(File);
        CloseHandle(File);
        if (Capabilities.MaxVersion >= IORING_VERSION_4)
            TestSegments(Path);
    }
    DeleteFileW(Path);
}
