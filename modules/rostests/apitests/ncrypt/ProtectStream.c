/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for protected streams and named protection descriptors
 * COPYRIGHT:   Copyright 2026 Ahmed ARIF <arif.ing@outlook.com>
 */

#include <apitest.h>
#include <stdio.h>
#include <ncrypt.h>
#include <ncryptprotect.h>

typedef struct _OUTPUT
{
    BYTE Data[70000];
    SIZE_T Size;
    ULONG Calls;
    ULONG FinalCalls;
    BOOL HasDescriptor;
    SECURITY_STATUS Result;
} OUTPUT;

static
SECURITY_STATUS
Collect(
    _Inout_ OUTPUT *Output,
    _In_ const BYTE *Data,
    _In_ SIZE_T Size,
    _In_ BOOL Final)
{
    Output->Calls++;
    Output->FinalCalls += !!Final;
    if (Size > sizeof(Output->Data) - Output->Size)
        return NTE_BAD_LEN;
    memcpy(Output->Data + Output->Size, Data, Size);
    Output->Size += Size;
    return Output->Result;
}

static
SECURITY_STATUS
WINAPI
StreamOutput(
    _In_ void *Context,
    _In_ const BYTE *Data,
    _In_ SIZE_T Size,
    _In_ BOOL Final)
{
    return Collect(Context, Data, Size, Final);
}

static
SECURITY_STATUS
WINAPI
StreamOutputEx(
    _In_ void *Context,
    _In_ const BYTE *Data,
    _In_ SIZE_T Size,
    _In_ NCRYPT_DESCRIPTOR_HANDLE Descriptor,
    _In_ BOOL Final)
{
    OUTPUT *Output = Context;
    PWSTR Text = NULL;

    if (NCryptGetProtectionDescriptorInfo(Descriptor, NULL, NCRYPT_PROTECTION_INFO_TYPE_DESCRIPTOR_STRING,
                                          (void **)&Text) == ERROR_SUCCESS)
    {
        Output->HasDescriptor = !wcscmp(Text, L"LOCAL=user");
        LocalFree(Text);
    }
    return Collect(Context, Data, Size, Final);
}

static
SECURITY_STATUS
Feed(
    _In_ NCRYPT_STREAM_HANDLE Stream,
    _In_ const BYTE *Data,
    _In_ SIZE_T Size,
    _In_ SIZE_T Step)
{
    SECURITY_STATUS Status = ERROR_SUCCESS;
    SIZE_T Offset, Part;

    for (Offset = 0; Status == ERROR_SUCCESS && Offset < Size; Offset += Part)
    {
        Part = min(Step, Size - Offset);
        Status = NCryptStreamUpdate(Stream, Data + Offset, Part, Offset + Part == Size);
    }
    return Status;
}

static
VOID
TestStreams(VOID)
{
    static OUTPUT Sealed, Opened;
    static BYTE Plain[60000];
    NCRYPT_PROTECT_STREAM_INFO Info = { StreamOutput, &Sealed }, NoCallback = { NULL, NULL };
    NCRYPT_PROTECT_STREAM_INFO_EX InfoEx = { StreamOutputEx, &Opened };
    NCRYPT_DESCRIPTOR_HANDLE Descriptor;
    NCRYPT_STREAM_HANDLE Stream;
    SECURITY_STATUS Status;
    BYTE *Secret = NULL;
    ULONG i, Size = 0;

    for (i = 0; i < sizeof(Plain); i++)
        Plain[i] = (BYTE)(i * 7 + (i >> 8));
    Status = NCryptCreateProtectionDescriptor(L"LOCAL=user", 0, &Descriptor);
    ok(Status == ERROR_SUCCESS, "descriptor: %lx\n", Status);
    if (Status != ERROR_SUCCESS)
        return;

    Status = NCryptStreamOpenToProtect(Descriptor, 0x80000000, NULL, &Info, &Stream);
    ok(Status == NTE_BAD_FLAGS, "flags: %lx\n", Status);
    Status = NCryptStreamOpenToProtect(NULL, 0, NULL, &Info, &Stream);
    ok(Status == NTE_INVALID_HANDLE, "no descriptor: %lx\n", Status);
    Status = NCryptStreamOpenToProtect(Descriptor, 0, NULL, NULL, &Stream);
    ok(Status == NTE_INVALID_PARAMETER, "no information: %lx\n", Status);
    Status = NCryptStreamOpenToProtect(Descriptor, 0, NULL, &NoCallback, &Stream);
    ok(Status == NTE_INVALID_PARAMETER, "no callback: %lx\n", Status);
    Status = NCryptStreamOpenToProtect(Descriptor, 0, NULL, &Info, NULL);
    ok(Status == NTE_INVALID_PARAMETER, "no stream: %lx\n", Status);

    Status = NCryptStreamOpenToProtect(Descriptor, NCRYPT_SILENT_FLAG, NULL, &Info, &Stream);
    ok(Status == ERROR_SUCCESS, "open: %lx\n", Status);
    ok(NCryptCloseProtectionDescriptor(Descriptor) == ERROR_SUCCESS, "close failed\n");
    if (Status != ERROR_SUCCESS)
        return;
    Status = Feed(Stream, Plain, sizeof(Plain), 1000);
    ok(Status == ERROR_SUCCESS, "protect: %lx\n", Status);
    ok(Sealed.FinalCalls == 1, "%lu final calls\n", Sealed.FinalCalls);
    ok(Sealed.Size > sizeof(Plain), "%Iu bytes\n", Sealed.Size);
    ok(NCryptStreamClose(Stream) == ERROR_SUCCESS, "close failed\n");

    /* Back with the descriptor, in small and uneven pieces */
    Status = NCryptStreamOpenToUnprotectEx(&InfoEx, 0, NULL, &Stream);
    ok(Status == ERROR_SUCCESS, "open: %lx\n", Status);
    Status = Feed(Stream, Sealed.Data, Sealed.Size, 777);
    ok(Status == ERROR_SUCCESS, "unprotect: %lx\n", Status);
    ok(Opened.FinalCalls == 1 && Opened.HasDescriptor, "%lu final calls, descriptor %d\n", Opened.FinalCalls,
       Opened.HasDescriptor);
    ok(Opened.Size == sizeof(Plain) && !memcmp(Opened.Data, Plain, sizeof(Plain)), "the content changed\n");
    NCryptStreamClose(Stream);

    /* A changed stream fails and gives nothing away */
    Sealed.Data[Sealed.Size - 20] ^= 1;
    ZeroMemory(&Opened, sizeof(Opened));
    Info.pvCallbackCtxt = &Opened;
    Status = NCryptStreamOpenToUnprotect(&Info, 0, NULL, &Stream);
    ok(Status == ERROR_SUCCESS, "open: %lx\n", Status);
    Status = Feed(Stream, Sealed.Data, Sealed.Size, 4096);
    ok(Status != ERROR_SUCCESS, "a changed stream was accepted\n");
    ok(Opened.FinalCalls == 0, "a changed stream was finished\n");
    NCryptStreamClose(Stream);
    Sealed.Data[Sealed.Size - 20] ^= 1;

    /* So does a short one */
    ZeroMemory(&Opened, sizeof(Opened));
    Status = NCryptStreamOpenToUnprotect(&Info, 0, NULL, &Stream);
    ok(Status == ERROR_SUCCESS, "open: %lx\n", Status);
    Status = Feed(Stream, Sealed.Data, Sealed.Size - 1, 4096);
    ok(Status != ERROR_SUCCESS, "a short stream was accepted\n");
    ok(Opened.FinalCalls == 0, "a short stream was finished\n");
    NCryptStreamClose(Stream);

    /* The callback can stop the operation */
    ZeroMemory(&Opened, sizeof(Opened));
    Opened.Result = NTE_USER_CANCELLED;
    Status = NCryptStreamOpenToUnprotect(&Info, 0, NULL, &Stream);
    ok(Status == ERROR_SUCCESS, "open: %lx\n", Status);
    Status = Feed(Stream, Sealed.Data, Sealed.Size, 4096);
    ok(Status != ERROR_SUCCESS, "the error of the callback was lost\n");
    NCryptStreamClose(Stream);

    ok(NCryptStreamUpdate(NULL, Plain, 1, TRUE) == NTE_INVALID_HANDLE, "update without a stream\n");
    ok(NCryptStreamClose(NULL) == NTE_INVALID_HANDLE, "close without a stream\n");

    /* INFO_NEEDED: whether Windows writes streams in the form of NCryptProtectSecret too */
    Status = NCryptUnprotectSecret(NULL, 0, Sealed.Data, (ULONG)Sealed.Size, NULL, NULL, &Secret, &Size);
    if (Status == ERROR_SUCCESS)
    {
        ok(Size == sizeof(Plain) && !memcmp(Secret, Plain, sizeof(Plain)), "the content changed\n");
        LocalFree(Secret);
    }
    else
    {
        skip("streams have a form of their own: %lx\n", Status);
    }
}

static
VOID
TestNames(VOID)
{
    NCRYPT_DESCRIPTOR_HANDLE Descriptor;
    WCHAR Name[64], Rule[64];
    SECURITY_STATUS Status;
    SIZE_T Count, Needed;
    PWSTR Text;

    swprintf(Name, ARRAYSIZE(Name), L"LiberNT ProtectStream %lu", GetCurrentProcessId());
    Status = NCryptRegisterProtectionDescriptorName(NULL, L"LOCAL=user", 0);
    ok(Status == NTE_INVALID_PARAMETER, "no name: %lx\n", Status);
    Status = NCryptRegisterProtectionDescriptorName(L"", L"LOCAL=user", 0);
    ok(Status == NTE_INVALID_PARAMETER, "empty name: %lx\n", Status);
    Status = NCryptRegisterProtectionDescriptorName(Name, L"LOCAL=user", 1);
    ok(Status == NTE_BAD_FLAGS, "flags: %lx\n", Status);
    Count = 0;
    Status = NCryptQueryProtectionDescriptorName(Name, NULL, &Count, 0);
    ok(Status != ERROR_SUCCESS, "an unknown name was found\n");

    Status = NCryptRegisterProtectionDescriptorName(Name, L"LOCAL=machine", 0);
    ok(Status == ERROR_SUCCESS, "register: %lx\n", Status);
    if (Status != ERROR_SUCCESS)
        return;
    Needed = 0;
    Status = NCryptQueryProtectionDescriptorName(Name, NULL, &Needed, 0);
    ok(Status == ERROR_SUCCESS, "size: %lx\n", Status);
    ok(Needed >= wcslen(L"LOCAL=machine") && Needed <= wcslen(L"LOCAL=machine") + 1, "%Iu characters\n", Needed);
    Count = ARRAYSIZE(Rule);
    Status = NCryptQueryProtectionDescriptorName(Name, Rule, &Count, 0);
    ok(Status == ERROR_SUCCESS, "query: %lx\n", Status);
    if (Status == ERROR_SUCCESS)
        ok(!wcscmp(Rule, L"LOCAL=machine"), "rule %ls\n", Rule);
    Count = 3;
    Rule[3] = 0x5555;
    Status = NCryptQueryProtectionDescriptorName(Name, Rule, &Count, 0);
    ok(Status != ERROR_SUCCESS && Rule[3] == 0x5555, "small buffer: %lx\n", Status);

    Status = NCryptCreateProtectionDescriptor(Name, NCRYPT_NAMED_DESCRIPTOR_FLAG, &Descriptor);
    ok(Status == ERROR_SUCCESS, "named descriptor: %lx\n", Status);
    if (Status == ERROR_SUCCESS)
    {
        Text = NULL;
        Status = NCryptGetProtectionDescriptorInfo(Descriptor, NULL, NCRYPT_PROTECTION_INFO_TYPE_DESCRIPTOR_STRING,
                                                   (void **)&Text);
        ok(Status == ERROR_SUCCESS && Text && !wcscmp(Text, L"LOCAL=machine"), "rule: %lx\n", Status);
        LocalFree(Text);
        NCryptCloseProtectionDescriptor(Descriptor);
    }

    Status = NCryptRegisterProtectionDescriptorName(Name, NULL, 0);
    ok(Status == ERROR_SUCCESS, "delete: %lx\n", Status);
    Status = NCryptCreateProtectionDescriptor(Name, NCRYPT_NAMED_DESCRIPTOR_FLAG, &Descriptor);
    ok(Status == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND), "deleted name: %lx\n", Status);
}

START_TEST(ProtectStream)
{
    TestStreams();
    TestNames();
}
