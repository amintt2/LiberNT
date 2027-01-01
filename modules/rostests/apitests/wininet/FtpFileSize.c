/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test FtpGetFileSize against a local server, and the functions that report the connection
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <winsock2.h>
#include <wininet.h>
#include <stdio.h>

static SOCKET Listener, DataListener;
static USHORT Port, DataPort;

static SOCKET
Listen(USHORT *BoundPort)
{
    SOCKET Socket = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in Address = { 0 };
    int Length = sizeof(Address);

    Address.sin_family = AF_INET;
    Address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (Socket == INVALID_SOCKET || bind(Socket, (struct sockaddr *)&Address, sizeof(Address))
        || listen(Socket, 5) || getsockname(Socket, (struct sockaddr *)&Address, &Length))
        return INVALID_SOCKET;
    *BoundPort = ntohs(Address.sin_port);
    return Socket;
}

static void
Reply(SOCKET Client, const char *Text)
{
    send(Client, Text, (int)strlen(Text), 0);
}

static DWORD WINAPI
ServerThread(void *Parameter)
{
    char Line[512], Text[128];
    int Length = 0;
    SOCKET Client, Data;

    Client = accept(Listener, NULL, NULL);
    if (Client == INVALID_SOCKET)
        return 0;
    Reply(Client, "220 ready\r\n");
    while (Length < (int)sizeof(Line) - 1 && recv(Client, Line + Length, 1, 0) == 1)
    {
        if (Line[Length++] != '\n')
            continue;
        Line[Length] = 0;
        Length = 0;
        if (!strncmp(Line, "USER", 4))
            Reply(Client, "331 password\r\n");
        else if (!strncmp(Line, "PASS", 4))
            Reply(Client, "230 welcome\r\n");
        else if (!strncmp(Line, "TYPE", 4))
            Reply(Client, "200 type set\r\n");
        else if (!strncmp(Line, "SIZE big", 8))
            Reply(Client, "213 5000000123\r\n");
        else if (!strncmp(Line, "PASV", 4))
        {
            sprintf(Text, "227 passive (127,0,0,1,%u,%u)\r\n", DataPort >> 8, DataPort & 0xff);
            Reply(Client, Text);
        }
        else if (!strncmp(Line, "RETR", 4))
        {
            Data = accept(DataListener, NULL, NULL);
            if (!strncmp(Line, "RETR listed", 11))
                Reply(Client, "150 Opening data connection for listed (321 bytes)\r\n");
            else
                Reply(Client, "150 Opening data connection\r\n");
            send(Data, "data", 4, 0);
            closesocket(Data);
            Reply(Client, "226 done\r\n");
        }
        else if (!strncmp(Line, "QUIT", 4))
        {
            Reply(Client, "221 bye\r\n");
            break;
        }
        else
            Reply(Client, "502 not implemented\r\n");
    }
    closesocket(Client);
    return 0;
}

static void
TestFile(HINTERNET Connection, const char *Name, DWORD Low, DWORD High, DWORD Error)
{
    char Buffer[16];
    DWORD Size, SizeHigh = 0xdead, Read = 0;
    HINTERNET File;

    File = FtpOpenFileA(Connection, Name, GENERIC_READ, FTP_TRANSFER_TYPE_BINARY | INTERNET_FLAG_RELOAD, 0);
    ok(File != NULL, "%s: error %lu\n", Name, GetLastError());
    if (!File)
        return;
    SetLastError(0xdead);
    Size = FtpGetFileSize(File, &SizeHigh);
    ok(GetLastError() == Error, "%s: error %lu\n", Name, GetLastError());
    ok(Size == Low && SizeHigh == High, "%s: size %lu:%lu\n", Name, SizeHigh, Size);
    ok(InternetReadFile(File, Buffer, sizeof(Buffer), &Read), "%s: error %lu\n", Name, GetLastError());
    ok(Read == 4 && !memcmp(Buffer, "data", 4), "%s: %lu bytes read\n", Name, Read);
    InternetCloseHandle(File);
}

static void
TestServer(void)
{
    HINTERNET Session, Connection;
    HANDLE Thread;

    Listener = Listen(&Port);
    DataListener = Listen(&DataPort);
    ok(Listener != INVALID_SOCKET && DataListener != INVALID_SOCKET, "No server socket\n");
    Thread = CreateThread(NULL, 0, ServerThread, NULL, 0, NULL);

    Session = InternetOpenA("test", INTERNET_OPEN_TYPE_DIRECT, NULL, NULL, 0);
    ok(Session != NULL, "error %lu\n", GetLastError());
    Connection = InternetConnectA(Session, "127.0.0.1", Port, "user", "password", INTERNET_SERVICE_FTP,
                                  INTERNET_FLAG_PASSIVE, 0);
    ok(Connection != NULL, "error %lu\n", GetLastError());
    if (Connection)
    {
        TestFile(Connection, "big", 705032827, 1, ERROR_SUCCESS);
        TestFile(Connection, "listed", 321, 0, ERROR_SUCCESS);

        SetLastError(0xdead);
        ok_dec(FtpGetFileSize(Connection, NULL), 0);
        ok_dec(GetLastError(), ERROR_INTERNET_INCORRECT_HANDLE_TYPE);
        InternetCloseHandle(Connection);
    }
    InternetCloseHandle(Session);
    closesocket(Listener);
    closesocket(DataListener);
    WaitForSingleObject(Thread, INFINITE);
    CloseHandle(Thread);
}

static void
TestConnection(void)
{
    BOOL Connected = InternetGetConnectedState(NULL, 0);
    DWORD_PTR Connection = 0;

    ok((InternetAttemptConnect(0) == ERROR_SUCCESS) == Connected, "Another state than InternetGetConnectedState\n");
    ok(!!InternetGoOnlineA((char *)"http://example.com/", NULL, 0) == !!Connected, "Another state\n");
    SetLastError(0xdead);
    ok(!InternetGoOnlineA((char *)"http://example.com/", NULL, 0x80), "Unknown flags are accepted\n");
    ok_dec(GetLastError(), ERROR_INVALID_PARAMETER);
    if (Connected)
        ok(InternetAutodial(0, NULL), "error %lu\n", GetLastError());
    ok_dec(InternetDialA(NULL, NULL, INTERNET_AUTODIAL_FORCE_UNATTENDED, NULL, 0), ERROR_INVALID_PARAMETER);
    ok(InternetDialA(NULL, (char *)"no such connection", INTERNET_AUTODIAL_FORCE_UNATTENDED, &Connection, 0)
       != ERROR_SUCCESS, "A connection that does not exist was dialed\n");
}

START_TEST(FtpFileSize)
{
    WSADATA Data;

    if (WSAStartup(MAKEWORD(2, 2), &Data))
    {
        skip("No Winsock\n");
        return;
    }
    TestServer();
    TestConnection();
    WSACleanup();
}
