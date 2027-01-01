/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests the Winsock 1.1 name space functions and WSARecvEx of mswsock.dll
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "ws2_32.h"

#include <nspapi.h>
#include <svcguid.h>

static INT (WINAPI *pEnumProtocolsA)(LPINT, LPVOID, LPDWORD);
static INT (WINAPI *pEnumProtocolsW)(LPINT, LPVOID, LPDWORD);
static INT (WINAPI *pGetAddressByNameW)(DWORD, LPGUID, LPWSTR, LPINT, DWORD, PVOID, LPVOID, LPDWORD, LPWSTR, LPDWORD);
static INT (WINAPI *pGetTypeByNameA)(LPSTR, LPGUID);
static INT (WINAPI *pGetTypeByNameW)(LPWSTR, LPGUID);
static INT (WINAPI *pGetNameByTypeA)(LPGUID, LPSTR, DWORD);
static INT (WINAPI *pWSARecvEx)(SOCKET, char *, int, int *);

static
VOID
TestProtocols(VOID)
{
    INT List[] = {IPPROTO_TCP, 0};
    PPROTOCOL_INFOW Info;
    PPROTOCOL_INFOA InfoA;
    DWORD Length = 0, LengthA;
    INT Count, i;

    SetLastError(0);
    ok_dec(pEnumProtocolsW(List, NULL, &Length), SOCKET_ERROR);
    ok_dec(GetLastError(), ERROR_INSUFFICIENT_BUFFER);
    ok(Length >= sizeof(*Info), "Length %lu\n", Length);

    Info = HeapAlloc(GetProcessHeap(), 0, Length);
    Count = pEnumProtocolsW(List, Info, &Length);
    ok(Count > 0, "Count %d, error %lu\n", Count, GetLastError());
    for (i = 0; i < Count; i++)
    {
        ok_dec(Info[i].iProtocol, IPPROTO_TCP);
        ok_dec(Info[i].iSocketType, SOCK_STREAM);
        ok(!(Info[i].dwServiceFlags & XP_CONNECTIONLESS), "Flags 0x%lx\n", Info[i].dwServiceFlags);
        ok(Info[i].dwServiceFlags & XP_GUARANTEED_DELIVERY, "Flags 0x%lx\n", Info[i].dwServiceFlags);
        ok((PBYTE)Info[i].lpProtocol >= (PBYTE)(Info + Count) &&
           (PBYTE)Info[i].lpProtocol < (PBYTE)Info + Length, "The name is outside the buffer\n");
    }

    LengthA = Length;
    InfoA = HeapAlloc(GetProcessHeap(), 0, LengthA);
    ok_dec(pEnumProtocolsA(List, InfoA, &LengthA), Count);
    ok(LengthA < Length, "LengthA %lu, Length %lu\n", LengthA, Length);
    HeapFree(GetProcessHeap(), 0, InfoA);
    HeapFree(GetProcessHeap(), 0, Info);
}

static
VOID
TestTypes(VOID)
{
    GUID Http = SVCID_TCP(80), Type;
    CHAR Name[32];

    ZeroMemory(&Type, sizeof(Type));
    ok_dec(pGetTypeByNameA("http", &Type), 0);
    ok(IsEqualGUID(&Type, &Http), "Wrong type\n");
    ZeroMemory(&Type, sizeof(Type));
    ok_dec(pGetTypeByNameW(L"http", &Type), 0);
    ok(IsEqualGUID(&Type, &Http), "Wrong type\n");

    SetLastError(0);
    ok_dec(pGetTypeByNameA("no such service", &Type), SOCKET_ERROR);
    ok_dec(GetLastError(), ERROR_SERVICE_DOES_NOT_EXIST);

    ok(pGetNameByTypeA(&Http, Name, sizeof(Name)) != SOCKET_ERROR, "Error %lu\n", GetLastError());
    ok_str(Name, "http");
    ok_dec(pGetNameByTypeA(&Http, Name, 4), SOCKET_ERROR);
}

static
VOID
TestAddress(VOID)
{
    GUID Http = SVCID_TCP(80), Host = SVCID_HOSTNAME;
    INT Udp[] = {IPPROTO_UDP, 0};
    BYTE Buffer[512];
    PCSADDR_INFO Info = (PCSADDR_INFO)Buffer;
    SOCKADDR_IN *Address;
    DWORD Length = 0, AliasLength;
    WCHAR Alias[64];

    SetLastError(0);
    ok_dec(pGetAddressByNameW(NS_DEFAULT, &Http, L"127.0.0.1", NULL, 0, NULL, NULL, &Length, NULL, NULL), SOCKET_ERROR);
    ok_dec(GetLastError(), ERROR_INSUFFICIENT_BUFFER);
    ok(Length > sizeof(*Info) && Length <= sizeof(Buffer), "Length %lu\n", Length);

    Length = sizeof(Buffer);
    AliasLength = ARRAYSIZE(Alias);
    FillMemory(Alias, sizeof(Alias), 0xCC);
    ok_dec(pGetAddressByNameW(NS_DEFAULT, &Http, L"127.0.0.1", NULL, 0, NULL, Buffer, &Length, Alias, &AliasLength), 1);
    Address = (SOCKADDR_IN *)Info->RemoteAddr.lpSockaddr;
    ok_dec(Info->iSocketType, SOCK_STREAM);
    ok_dec(Info->iProtocol, IPPROTO_TCP);
    ok_dec(ntohs(Address->sin_port), 80);
    ok_hex(ntohl(Address->sin_addr.s_addr), INADDR_LOOPBACK);
    ok(AliasLength >= 2 && AliasLength <= ARRAYSIZE(Alias), "AliasLength %lu\n", AliasLength);
    if (AliasLength >= 2 && AliasLength <= ARRAYSIZE(Alias))
    {
        ok_dec(Alias[AliasLength - 1], 0);
        ok_dec(Alias[AliasLength - 2], 0);
    }

    Length = sizeof(Buffer);
    ok_dec(pGetAddressByNameW(NS_DEFAULT, &Http, NULL, NULL, 0, NULL, Buffer, &Length, NULL, NULL), 1);
    Address = (SOCKADDR_IN *)Info->LocalAddr.lpSockaddr;
    ok_dec(ntohs(Address->sin_port), 80);
    ok_hex(ntohl(Address->sin_addr.s_addr), INADDR_ANY);

    Length = sizeof(Buffer);
    ok_dec(pGetAddressByNameW(NS_DEFAULT, &Host, L"127.0.0.1", Udp, 0, NULL, Buffer, &Length, NULL, NULL), 1);
    ok_dec(Info->iProtocol, IPPROTO_UDP);
}

static
VOID
TestReceive(VOID)
{
    SOCKADDR_IN Address = {0};
    INT Length = sizeof(Address), Flags;
    SOCKET Socket = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    CHAR Buffer[16];

    Address.sin_family = AF_INET;
    Address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    ok_dec(bind(Socket, (LPSOCKADDR)&Address, sizeof(Address)), 0);
    ok_dec(getsockname(Socket, (LPSOCKADDR)&Address, &Length), 0);
    ok_dec(connect(Socket, (LPSOCKADDR)&Address, sizeof(Address)), 0);

    ok_dec(send(Socket, "0123456789", 10, 0), 10);
    Flags = 0x5555;
    ok_dec(pWSARecvEx(Socket, Buffer, sizeof(Buffer), &Flags), 10);
    ok_hex(Flags & MSG_PARTIAL, 0);

    ok_dec(send(Socket, "0123456789", 10, 0), 10);
    Flags = 0;
    ok_dec(pWSARecvEx(Socket, Buffer, 4, &Flags), 4);
    ok_hex(Flags & MSG_PARTIAL, MSG_PARTIAL);
    ok(!memcmp(Buffer, "0123", 4), "Wrong data\n");
    closesocket(Socket);

    WSASetLastError(0);
    ok_dec(pWSARecvEx(INVALID_SOCKET, Buffer, sizeof(Buffer), &Flags), SOCKET_ERROR);
    ok_dec(WSAGetLastError(), WSAENOTSOCK);
}

START_TEST(NameSpaceApi)
{
    HMODULE Module = LoadLibraryW(L"mswsock.dll");
    WSADATA Data;

    ok(Module != NULL, "LoadLibraryW failed %lu\n", GetLastError());
    pEnumProtocolsA = (PVOID)GetProcAddress(Module, "EnumProtocolsA");
    pEnumProtocolsW = (PVOID)GetProcAddress(Module, "EnumProtocolsW");
    pGetAddressByNameW = (PVOID)GetProcAddress(Module, "GetAddressByNameW");
    pGetTypeByNameA = (PVOID)GetProcAddress(Module, "GetTypeByNameA");
    pGetTypeByNameW = (PVOID)GetProcAddress(Module, "GetTypeByNameW");
    pGetNameByTypeA = (PVOID)GetProcAddress(Module, "GetNameByTypeA");
    pWSARecvEx = (PVOID)GetProcAddress(Module, "WSARecvEx");
    if (!pEnumProtocolsA || !pEnumProtocolsW || !pGetAddressByNameW || !pGetTypeByNameA ||
        !pGetTypeByNameW || !pGetNameByTypeA || !pWSARecvEx)
    {
        skip("The functions are not exported\n");
        return;
    }

    ok(WSAStartup(MAKEWORD(2, 2), &Data) == 0, "WSAStartup failed\n");
    TestProtocols();
    TestTypes();
    TestAddress();
    TestReceive();
    WSACleanup();
}
