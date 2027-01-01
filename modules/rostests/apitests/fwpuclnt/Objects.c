/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test lookup and enumeration of WFP sublayers, callouts, providers, provider contexts and sessions
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <winsock2.h>
#include <rpc.h>
#include <fwpmu.h>

static GUID ProviderKey = { 0x4c0e51f7, 0x1a35, 0x4d0a, { 0x90, 0x11, 0x5e, 0x9d, 0x2b, 0x7a, 0x61, 0x01 } };
static const GUID SubLayerKey = { 0x4c0e51f7, 0x1a35, 0x4d0a, { 0x90, 0x11, 0x5e, 0x9d, 0x2b, 0x7a, 0x61, 0x02 } };
static const GUID CalloutKey = { 0x4c0e51f7, 0x1a35, 0x4d0a, { 0x90, 0x11, 0x5e, 0x9d, 0x2b, 0x7a, 0x61, 0x03 } };
static const GUID ContextKey = { 0x4c0e51f7, 0x1a35, 0x4d0a, { 0x90, 0x11, 0x5e, 0x9d, 0x2b, 0x7a, 0x61, 0x04 } };
static const GUID SessionKey = { 0x4c0e51f7, 0x1a35, 0x4d0a, { 0x90, 0x11, 0x5e, 0x9d, 0x2b, 0x7a, 0x61, 0x05 } };
static BYTE Data[] = { 9, 8, 7, 6, 5 };

static void TestSubLayer(HANDLE Engine)
{
    FWPM_SUBLAYER_ENUM_TEMPLATE0 Template = { &ProviderKey };
    FWPM_SUBLAYER0 SubLayer = { { 0 } }, *Copy, **Entries;
    HANDLE Enum, Other;
    UINT32 Count;
    DWORD Error;

    Copy = (void *)1;
    Error = FwpmSubLayerGetByKey0(Engine, &SubLayerKey, &Copy);
    ok(Error == FWP_E_SUBLAYER_NOT_FOUND, "missing: %lx\n", Error);
    SubLayer.subLayerKey = SubLayerKey;
    SubLayer.displayData.name = L"Test sublayer";
    SubLayer.displayData.description = L"Its description";
    SubLayer.providerKey = &ProviderKey;
    SubLayer.providerData.size = sizeof(Data);
    SubLayer.providerData.data = Data;
    SubLayer.weight = 0x1234;
    Error = FwpmSubLayerAdd0(Engine, &SubLayer, NULL);
    ok(!Error, "add: %lx\n", Error);
    Copy = NULL;
    Error = FwpmSubLayerGetByKey0(Engine, &SubLayerKey, &Copy);
    ok(!Error && Copy, "get: %lx\n", Error);
    if (!Error && Copy)
    {
        ok(IsEqualGUID(&Copy->subLayerKey, &SubLayerKey), "wrong key\n");
        ok(Copy->displayData.name && !wcscmp(Copy->displayData.name, L"Test sublayer"), "name\n");
        ok(Copy->displayData.description && !wcscmp(Copy->displayData.description, L"Its description"), "description\n");
        ok(Copy->providerKey && IsEqualGUID(Copy->providerKey, &ProviderKey), "provider\n");
        ok(Copy->providerData.size == sizeof(Data) && !memcmp(Copy->providerData.data, Data, sizeof(Data)), "data\n");
        ok(Copy->weight == 0x1234, "weight %x\n", Copy->weight);
        FwpmFreeMemory0((void **)&Copy);
    }

    Error = FwpmSubLayerCreateEnumHandle0(Engine, &Template, &Enum);
    ok(!Error, "create enumeration: %lx\n", Error);
    if (Error)
        return;
    Error = FwpmSubLayerEnum0(Engine, Enum, 10, &Entries, &Count);
    ok(!Error && Count == 1, "enumerate: %lx, %u\n", Error, Count);
    if (!Error && Count)
    {
        ok(IsEqualGUID(&Entries[0]->subLayerKey, &SubLayerKey), "wrong entry\n");
        FwpmFreeMemory0((void **)&Entries);
    }
    Error = FwpmSubLayerEnum0(Engine, Enum, 10, &Entries, &Count);
    ok(!Error && !Count, "second page: %lx, %u\n", Error, Count);
    ok(!FwpmSubLayerDestroyEnumHandle0(Engine, Enum), "destroy enumeration\n");
    Error = FwpmSubLayerEnum0(Engine, Enum, 10, &Entries, &Count);
    ok(Error != ERROR_SUCCESS, "a destroyed enumeration works\n");

    Error = FwpmSubLayerCreateEnumHandle0(Engine, NULL, &Other);
    ok(!Error, "create enumeration of all: %lx\n", Error);
    if (Error)
        return;
    Error = FwpmSubLayerEnum0(Engine, Other, 1, &Entries, &Count);
    ok(!Error && Count == 1, "page of one: %lx, %u\n", Error, Count);
    if (!Error && Count)
        FwpmFreeMemory0((void **)&Entries);
    Error = FwpmSubLayerEnum0(Engine, Other, 1000, &Entries, &Count);
    ok(!Error && Count >= 1, "rest: %lx, %u\n", Error, Count);
    if (!Error && Count)
        FwpmFreeMemory0((void **)&Entries);
    FwpmSubLayerDestroyEnumHandle0(Engine, Other);
}

static void TestCallout(HANDLE Engine)
{
    FWPM_CALLOUT_ENUM_TEMPLATE0 Template = { &ProviderKey };
    FWPM_CALLOUT0 Callout = { { 0 } }, *Copy, **Entries;
    UINT32 Id = 0, Count;
    HANDLE Enum;
    DWORD Error;

    Callout.calloutKey = CalloutKey;
    Callout.displayData.name = L"Test callout";
    Callout.providerKey = &ProviderKey;
    Callout.applicableLayer = FWPM_LAYER_ALE_AUTH_CONNECT_V4;
    Error = FwpmCalloutAdd0(Engine, &Callout, NULL, &Id);
    ok(!Error && Id, "add: %lx, %u\n", Error, Id);
    Copy = NULL;
    Error = FwpmCalloutGetById0(Engine, Id, &Copy);
    ok(!Error && Copy, "get by number: %lx\n", Error);
    if (!Error && Copy)
    {
        ok(IsEqualGUID(&Copy->calloutKey, &CalloutKey), "wrong key\n");
        ok(Copy->displayData.name && !wcscmp(Copy->displayData.name, L"Test callout"), "name\n");
        ok(!Copy->displayData.description, "description\n");
        ok(IsEqualGUID(&Copy->applicableLayer, &FWPM_LAYER_ALE_AUTH_CONNECT_V4), "layer\n");
        ok(!(Copy->flags & FWPM_CALLOUT_FLAG_REGISTERED), "flags %x\n", Copy->flags);
        FwpmFreeMemory0((void **)&Copy);
    }
    Copy = NULL;
    Error = FwpmCalloutGetByKey0(Engine, &CalloutKey, &Copy);
    ok(!Error && Copy && Copy->calloutId == Id, "get by key: %lx\n", Error);
    if (!Error && Copy)
        FwpmFreeMemory0((void **)&Copy);

    Template.layerKey = FWPM_LAYER_ALE_AUTH_CONNECT_V6;
    Error = FwpmCalloutCreateEnumHandle0(Engine, &Template, &Enum);
    ok(!Error, "create enumeration: %lx\n", Error);
    if (!Error)
    {
        Error = FwpmCalloutEnum0(Engine, Enum, 10, &Entries, &Count);
        ok(!Error && !Count, "other layer: %lx, %u\n", Error, Count);
        FwpmCalloutDestroyEnumHandle0(Engine, Enum);
    }
    Template.layerKey = FWPM_LAYER_ALE_AUTH_CONNECT_V4;
    Error = FwpmCalloutCreateEnumHandle0(Engine, &Template, &Enum);
    ok(!Error, "create enumeration: %lx\n", Error);
    if (!Error)
    {
        Error = FwpmCalloutEnum0(Engine, Enum, 10, &Entries, &Count);
        ok(!Error && Count == 1 && Entries[0]->calloutId == Id, "same layer: %lx, %u\n", Error, Count);
        if (!Error && Count)
            FwpmFreeMemory0((void **)&Entries);
        FwpmCalloutDestroyEnumHandle0(Engine, Enum);
    }
    ok(!FwpmCalloutDeleteById0(Engine, Id), "delete\n");
    Error = FwpmCalloutGetById0(Engine, Id, &Copy);
    ok(Error == FWP_E_CALLOUT_NOT_FOUND, "deleted: %lx\n", Error);
}

static void TestContext(HANDLE Engine)
{
    FWPM_PROVIDER_CONTEXT_ENUM_TEMPLATE0 Template = { &ProviderKey, FWPM_GENERAL_CONTEXT };
    FWP_BYTE_BLOB Blob = { sizeof(Data), Data };
    FWPM_PROVIDER_CONTEXT0 Context = { { 0 } }, *Copy, **Entries;
    FWPM_PROVIDER_CONTEXT3 *Copy3;
    UINT64 Id = 0;
    UINT32 Count;
    HANDLE Enum;
    DWORD Error;

    Context.providerContextKey = ContextKey;
    Context.displayData.name = L"Test context";
    Context.providerKey = &ProviderKey;
    Context.type = FWPM_GENERAL_CONTEXT;
    Context.dataBuffer = &Blob;
    Error = FwpmProviderContextAdd0(Engine, &Context, NULL, &Id);
    ok(!Error && Id, "add: %lx\n", Error);
    Copy = NULL;
    Error = FwpmProviderContextGetById0(Engine, Id, &Copy);
    ok(!Error && Copy, "get by number: %lx\n", Error);
    if (!Error && Copy)
    {
        ok(IsEqualGUID(&Copy->providerContextKey, &ContextKey), "wrong key\n");
        ok(Copy->type == FWPM_GENERAL_CONTEXT && Copy->providerContextId == Id, "type %d\n", Copy->type);
        ok(Copy->dataBuffer && Copy->dataBuffer->size == sizeof(Data) &&
           !memcmp(Copy->dataBuffer->data, Data, sizeof(Data)), "data\n");
        FwpmFreeMemory0((void **)&Copy);
    }
    Copy3 = NULL;
    Error = FwpmProviderContextGetByKey3(Engine, &ContextKey, &Copy3);
    ok(!Error && Copy3 && Copy3->providerContextId == Id, "get by key: %lx\n", Error);
    if (!Error && Copy3)
        FwpmFreeMemory0((void **)&Copy3);

    Error = FwpmProviderContextCreateEnumHandle0(Engine, &Template, &Enum);
    ok(!Error, "create enumeration: %lx\n", Error);
    if (!Error)
    {
        Error = FwpmProviderContextEnum0(Engine, Enum, 10, &Entries, &Count);
        ok(!Error && Count == 1 && Entries[0]->providerContextId == Id, "enumerate: %lx, %u\n", Error, Count);
        if (!Error && Count)
            FwpmFreeMemory0((void **)&Entries);
        FwpmProviderContextDestroyEnumHandle0(Engine, Enum);
    }
    Template.providerContextType = FWPM_IPSEC_IKE_MM_CONTEXT;
    Error = FwpmProviderContextCreateEnumHandle0(Engine, &Template, &Enum);
    ok(!Error, "create enumeration of another type: %lx\n", Error);
    if (!Error)
    {
        Error = FwpmProviderContextEnum0(Engine, Enum, 10, &Entries, &Count);
        ok(!Error && !Count, "other type: %lx, %u\n", Error, Count);
        FwpmProviderContextDestroyEnumHandle0(Engine, Enum);
    }
    ok(!FwpmProviderContextDeleteById0(Engine, Id), "delete\n");
    Error = FwpmProviderContextDeleteById0(Engine, Id);
    ok(Error == FWP_E_PROVIDER_CONTEXT_NOT_FOUND, "delete twice: %lx\n", Error);
}

static void TestProviders(HANDLE Engine)
{
    FWPM_PROVIDER0 **Entries;
    UINT32 Count, Index, Found = 0;
    HANDLE Enum;
    DWORD Error;

    Error = FwpmProviderCreateEnumHandle0(Engine, NULL, &Enum);
    ok(!Error, "create enumeration: %lx\n", Error);
    if (Error)
        return;
    Error = FwpmProviderEnum0(Engine, Enum, 1000, &Entries, &Count);
    ok(!Error && Count, "enumerate: %lx, %u\n", Error, Count);
    if (!Error && Count)
    {
        for (Index = 0; Index < Count; Index++)
        {
            if (IsEqualGUID(&Entries[Index]->providerKey, &ProviderKey))
            {
                Found++;
                ok(!wcscmp(Entries[Index]->displayData.name, L"Test provider"), "name\n");
                ok(Entries[Index]->serviceName && !wcscmp(Entries[Index]->serviceName, L"BFE"), "service\n");
            }
        }
        FwpmFreeMemory0((void **)&Entries);
    }
    ok(Found == 1, "found %u times\n", Found);
    FwpmProviderDestroyEnumHandle0(Engine, Enum);
}

static void TestSessions(HANDLE Engine)
{
    FWPM_SESSION0 **Entries;
    UINT32 Count, Index, Found = 0;
    HANDLE Enum;
    DWORD Error;

    Error = FwpmSessionCreateEnumHandle0(Engine, NULL, &Enum);
    ok(!Error, "create enumeration: %lx\n", Error);
    if (Error)
        return;
    Error = FwpmSessionEnum0(Engine, Enum, 1000, &Entries, &Count);
    ok(!Error && Count, "enumerate: %lx, %u\n", Error, Count);
    if (!Error && Count)
    {
        for (Index = 0; Index < Count; Index++)
        {
            if (IsEqualGUID(&Entries[Index]->sessionKey, &SessionKey))
            {
                Found++;
                ok(Entries[Index]->processId == GetCurrentProcessId(), "process %lu\n", Entries[Index]->processId);
                ok(Entries[Index]->flags == FWPM_SESSION_FLAG_DYNAMIC, "flags %x\n", Entries[Index]->flags);
                ok(!Entries[Index]->kernelMode, "kernel mode\n");
                ok(Entries[Index]->sid && IsValidSid(Entries[Index]->sid), "SID\n");
                ok(Entries[Index]->username && Entries[Index]->username[0], "no user name\n");
                ok(!wcscmp(Entries[Index]->displayData.name, L"Test session"), "name\n");
            }
        }
        FwpmFreeMemory0((void **)&Entries);
    }
    ok(Found == 1, "found %u times\n", Found);
    FwpmSessionDestroyEnumHandle0(Engine, Enum);
}

START_TEST(Objects)
{
    FWPM_SESSION0 Session = { { 0 } };
    FWPM_PROVIDER0 Provider = { { 0 } };
    HANDLE Engine;
    DWORD Error;

    Session.sessionKey = SessionKey;
    Session.displayData.name = L"Test session";
    Session.flags = FWPM_SESSION_FLAG_DYNAMIC;
    Error = FwpmEngineOpen0(NULL, RPC_C_AUTHN_WINNT, NULL, &Session, &Engine);
    ok(!Error, "open: %lx\n", Error);
    if (Error)
        return;
    Provider.providerKey = ProviderKey;
    Provider.displayData.name = L"Test provider";
    Provider.serviceName = L"BFE";
    Error = FwpmProviderAdd0(Engine, &Provider, NULL);
    ok(!Error, "add provider: %lx\n", Error);

    TestSubLayer(Engine);
    TestCallout(Engine);
    TestContext(Engine);
    TestProviders(Engine);
    TestSessions(Engine);
    ok(!FwpmEngineClose0(Engine), "close\n");
}
