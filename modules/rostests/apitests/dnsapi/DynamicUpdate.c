/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests DnsModifyRecordsInSet and DnsReplaceRecordSet with a DNS server in this program
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windns.h>
#include <apitest.h>

#define ZONE_BYTES 4, 'z', 'o', 'n', 'e', 4, 't', 'e', 's', 't', 0

static SOCKET ServerSocket;
static UCHAR Update[1024];
static LONG UpdateLength, Updates;
static UCHAR UpdateStatus;

static DWORD WINAPI ServerThread(LPVOID context)
{
    static const UCHAR zone[] = { ZONE_BYTES, 0, 6, 0, 1 };
    static const UCHAR answer[] = { 0xC0, 12, 0, 6, 0, 1, 0, 0, 0, 60, 0, 24, 0xC0, 12, 0xC0, 12,
                                    0, 0, 0, 1, 0, 0, 0, 2, 0, 0, 0, 3, 0, 0, 0, 4, 0, 0, 0, 5 };
    UCHAR packet[1024];
    SOCKADDR_IN from;
    int length, fromLength;

    for (;;)
    {
        fromLength = sizeof(from);
        length = recvfrom(ServerSocket, (char *)packet, sizeof(packet) - sizeof(answer), 0, (SOCKADDR *)&from, &fromLength);
        if (length < 12)
            return 0;
        if ((packet[2] & 0x78) == 0x28)
        {
            memcpy(Update, packet, length);
            UpdateLength = length;
            InterlockedIncrement(&Updates);
            packet[2] |= 0x80;
            packet[3] = UpdateStatus;
            length = 12;
            memset(packet + 4, 0, 8);
        }
        else
        {
            packet[2] |= 0x84;
            packet[3] = 0x80;
            packet[10] = packet[11] = 0;
            length = 12;
            while (packet[length])
                length += packet[length] + 1;
            length += 5;
            if (length == 12 + sizeof(zone) && !memcmp(packet + 12, zone, sizeof(zone)))
            {
                packet[7] = 1;
                memcpy(packet + length, answer, sizeof(answer));
                length += sizeof(answer);
            }
            else
            {
                packet[3] |= 3;
            }
        }
        sendto(ServerSocket, (char *)packet, length, 0, (SOCKADDR *)&from, fromLength);
    }
}

static void CheckUpdate(const UCHAR *expected, int length, WORD count, int line)
{
    static const UCHAR header[] = { 0x28, 0, 0, 1, 0, 0 };

    ok_(__FILE__, line)(UpdateLength == length + 12, "Length %ld, expected %d\n", UpdateLength, length + 12);
    ok_(__FILE__, line)(!memcmp(Update + 2, header, sizeof(header)), "Wrong header\n");
    ok_(__FILE__, line)(Update[9] == count, "%u updates\n", Update[9]);
    ok_(__FILE__, line)(UpdateLength == length + 12 && !memcmp(Update + 12, expected, length), "Wrong update\n");
}

static void TestUpdates(PIP4_ARRAY servers)
{
    static const UCHAR modify[] = {
        ZONE_BYTES, 0, 6, 0, 1,
        1, 'h', ZONE_BYTES, 0, 1, 0, 254, 0, 0, 0, 0, 0, 4, 10, 0, 0, 1,
        1, 'h', ZONE_BYTES, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4, 10, 0, 0, 2 };
    static const UCHAR replace[] = {
        ZONE_BYTES, 0, 6, 0, 1,
        1, 'h', ZONE_BYTES, 0, 1, 0, 255, 0, 0, 0, 0, 0, 0,
        1, 'h', ZONE_BYTES, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4, 10, 0, 0, 2 };
    static const UCHAR erase[] = {
        ZONE_BYTES, 0, 6, 0, 1,
        1, 'h', ZONE_BYTES, 0, 1, 0, 255, 0, 0, 0, 0, 0, 0 };
    DNS_RECORDW add, delete;
    DNS_RECORDA ansi;

    memset(&add, 0, sizeof(add));
    add.pName = L"h.zone.test";
    add.wType = DNS_TYPE_A;
    add.wDataLength = sizeof(DNS_A_DATA);
    add.Flags.S.CharSet = DnsCharSetUnicode;
    add.dwTtl = 60;
    add.Data.A.IpAddress = htonl(0x0A000002);
    delete = add;
    delete.Data.A.IpAddress = htonl(0x0A000001);

    ok_long(DnsModifyRecordsInSet_W((PDNS_RECORD)&add, (PDNS_RECORD)&delete, DNS_UPDATE_SECURITY_OFF, NULL, servers, NULL), ERROR_SUCCESS);
    ok_long(Updates, 1);
    CheckUpdate(modify, sizeof(modify), 2, __LINE__);

    ok_long(DnsReplaceRecordSetW((PDNS_RECORD)&add, DNS_UPDATE_SECURITY_OFF, NULL, servers, NULL), ERROR_SUCCESS);
    ok_long(Updates, 2);
    CheckUpdate(replace, sizeof(replace), 2, __LINE__);

    memset(&ansi, 0, sizeof(ansi));
    ansi.pName = "h.zone.test";
    ansi.wType = DNS_TYPE_A;
    ansi.dwTtl = 60;
    ok_long(DnsReplaceRecordSetA((PDNS_RECORD)&ansi, DNS_UPDATE_SECURITY_OFF, NULL, servers, NULL), ERROR_SUCCESS);
    ok_long(Updates, 3);
    CheckUpdate(erase, sizeof(erase), 1, __LINE__);

    UpdateStatus = 5;
    ok_long(DnsModifyRecordsInSet_W((PDNS_RECORD)&add, NULL, DNS_UPDATE_SECURITY_OFF, NULL, servers, NULL), DNS_ERROR_RCODE_REFUSED);
    ok_long(Updates, 4);
    UpdateStatus = 0;

    delete.pName = L"other.zone.test";
    ok(DnsModifyRecordsInSet_W((PDNS_RECORD)&add, (PDNS_RECORD)&delete, DNS_UPDATE_SECURITY_OFF, NULL, servers, NULL) != ERROR_SUCCESS,
       "Different names were accepted\n");
    add.pName = L"h.missing";
    ok(DnsModifyRecordsInSet_W((PDNS_RECORD)&add, NULL, DNS_UPDATE_SECURITY_OFF, NULL, servers, NULL) != ERROR_SUCCESS,
       "A name outside of every zone was accepted\n");
    ok_long(Updates, 4);
}

START_TEST(DynamicUpdate)
{
    SOCKADDR_IN address = { AF_INET };
    IP4_ARRAY servers = { 1 };
    HANDLE thread;
    WSADATA data;

    ok_int(WSAStartup(MAKEWORD(2, 2), &data), 0);
    servers.AddrArray[0] = htonl(INADDR_LOOPBACK);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(53);
    ServerSocket = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (bind(ServerSocket, (SOCKADDR *)&address, sizeof(address)))
    {
        skip("Port 53 is in use, error %d\n", WSAGetLastError());
    }
    else
    {
        thread = CreateThread(NULL, 0, ServerThread, NULL, 0, NULL);
        TestUpdates(&servers);
        closesocket(ServerSocket);
        WaitForSingleObject(thread, INFINITE);
        CloseHandle(thread);
    }
    WSACleanup();
}
