/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     A small LDAP server for the wldap32 tests and a text form for BER data
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#include <apitest.h>
#include <stdio.h>
#include <winsock2.h>
#include <windef.h>
#include <winbase.h>
#include <winldap.h>
#include <winber.h>

/* The tags and the layout of the messages are those of RFC 4511; page controls are those of RFC 2696 */
#define PAGE_OID "1.2.840.113556.1.4.319"

static char LastRequest[2048];
static HANDLE RequestEvent;
static USHORT ServerPort;
static LONG Connections;

/* Reads the head of an element; returns the size of the head or 0 */
static __inline ULONG ReadHead(const BYTE *Data, ULONG Size, ULONG *Length)
{
    ULONG Count, Index;

    if (Size < 2)
        return 0;
    *Length = Data[1];
    if (Data[1] < 0x80)
        return *Length <= Size - 2 ? 2 : 0;
    Count = Data[1] & 0x7f;
    if (!Count || Count > 4 || Size < 2 + Count)
        return 0;
    for (*Length = 0, Index = 0; Index < Count; Index++)
        *Length = *Length << 8 | Data[2 + Index];
    return *Length <= Size - 2 - Count ? 2 + Count : 0;
}

/* 30(02=0504'ab') is a sequence of the integer 5 and the string "ab" */
static __inline char *Describe(char *Out, char *End, const BYTE *Data, ULONG Size)
{
    ULONG Head, Length, Index;
    BOOL Text;

    *Out = 0;
    while (Size && End - Out > 16)
    {
        Head = ReadHead(Data, Size, &Length);
        if (!Head)
            return Out + sprintf(Out, "?");
        Out += sprintf(Out, "%02x", Data[0]);
        if (Data[0] & 0x20)
        {
            *Out++ = '(';
            Out = Describe(Out, End - 2, Data + Head, Length);
            *Out++ = ')';
        }
        else
        {
            Text = Data[0] != 0x01 && Data[0] != 0x02 && Data[0] != 0x0a;
            for (Index = 0; Index < Length; Index++)
                Text = Text && Data[Head + Index] >= 0x20 && Data[Head + Index] < 0x7f;
            if (End - Out < (LONG)Length * 2 + 8)
                return Out + sprintf(Out, "...");
            if (Text)
                Out += sprintf(Out, "'%.*s'", (int)Length, (const char *)Data + Head);
            else
                for (*Out++ = '=', Index = 0; Index < Length; Index++)
                    Out += sprintf(Out, "%02x", Data[Head + Index]);
        }
        *Out = 0;
        Data += Head + Length;
        Size -= Head + Length;
    }
    return Out;
}

static __inline ULONG Put(BYTE *Out, BYTE Tag, const void *Data, ULONG Length)
{
    MoveMemory(Out + 4, Data, Length);
    Out[0] = Tag;
    Out[1] = 0x82;
    Out[2] = (BYTE)(Length >> 8);
    Out[3] = (BYTE)Length;
    return Length + 4;
}

static __inline ULONG PutText(BYTE *Out, BYTE Tag, const char *Text)
{
    return Put(Out, Tag, Text, (ULONG)strlen(Text));
}

static __inline void SendReply(SOCKET Socket, BYTE Id, BYTE Tag, const BYTE *Body, ULONG Length, const BYTE *Controls, ULONG ControlsLength)
{
    BYTE Reply[1024], Inner[1024];
    ULONG Used = Put(Inner, 0x02, &Id, 1);

    Used += Put(Inner + Used, Tag, Body, Length);
    if (ControlsLength)
        Used += Put(Inner + Used, 0xa0, Controls, ControlsLength);
    Used = Put(Reply, 0x30, Inner, Used);
    send(Socket, (const char *)Reply, Used, 0);
}

static __inline void SendResult(SOCKET Socket, BYTE Id, BYTE Tag, BYTE Code, const BYTE *Controls, ULONG ControlsLength)
{
    BYTE Body[256];
    ULONG Used = Put(Body, 0x0a, &Code, 1);

    Used += PutText(Body + Used, 0x04, Code == LDAP_NO_SUCH_OBJECT ? "dc=test" : "");
    Used += PutText(Body + Used, 0x04, Code == LDAP_NO_SUCH_OBJECT ? "not there" : "");
    if (Tag == LDAP_RES_EXTENDED && !Code)
    {
        if (!strstr(LastRequest, "'no name'"))
            Used += PutText(Body + Used, 0x8a, "1.2.3.4");
        if (!strstr(LastRequest, "'no data'"))
            Used += PutText(Body + Used, 0x8b, "pong");
    }
    if (Tag == LDAP_RES_BIND && Code == LDAP_SASL_BIND_IN_PROGRESS)
        Used += PutText(Body + Used, 0x87, "challenge");
    SendReply(Socket, Id, Tag, Body, Used, Controls, ControlsLength);
}

static __inline ULONG PutAttribute(BYTE *Out, const char *Name, const char *First, const char *Second)
{
    BYTE Values[128], Both[256];
    ULONG Size = PutText(Values, 0x04, First), Used = PutText(Both, 0x04, Name);

    if (Second)
        Size += PutText(Values + Size, 0x04, Second);
    Used += Put(Both + Used, 0x31, Values, Size);
    return Put(Out, 0x30, Both, Used);
}

static __inline void SendEntry(SOCKET Socket, BYTE Id, BOOL Second)
{
    BYTE Attributes[512], Body[512];
    ULONG Used, Size;

    Size = PutAttribute(Attributes, "cn", Second ? "two" : "one", NULL);
    if (!Second)
        Size += PutAttribute(Attributes + Size, "sn", "A", "Beta");
    Used = PutText(Body, 0x04, Second ? "cn=\xc3\xa4,dc=test" : "cn=one,dc=test");
    Used += Put(Body + Used, 0x30, Attributes, Size);
    SendReply(Socket, Id, LDAP_RES_SEARCH_ENTRY, Body, Used, NULL, 0);
}

static __inline void AnswerSearch(SOCKET Socket, BYTE Id)
{
    BYTE Value[128], Control[128], Buffer[256], Total = 2;
    BOOL Paged = strstr(LastRequest, PAGE_OID) != NULL, Last = strstr(LastRequest, "6e657874") != NULL;
    ULONG Used;

    if (!Paged || !Last)
        SendEntry(Socket, Id, FALSE);
    if (!Paged || Last)
        SendEntry(Socket, Id, TRUE);
    if (!Paged)
    {
        Used = PutText(Buffer, 0x04, "ldap://other/dc=x");
        SendReply(Socket, Id, LDAP_RES_REFERRAL, Buffer, Used, NULL, 0);
        if (strstr(LastRequest, "'references'"))
        {
            Used = PutText(Buffer, 0x04, "ldap://second/dc=y");
            SendReply(Socket, Id, LDAP_RES_REFERRAL, Buffer, Used, NULL, 0);
        }
        SendResult(Socket, Id, LDAP_RES_SEARCH_RESULT, LDAP_SUCCESS, NULL, 0);
        return;
    }
    Used = Put(Buffer, 0x02, &Total, 1);
    Used += PutText(Buffer + Used, 0x04, Last ? "" : "next");
    Used = Put(Value, 0x30, Buffer, Used);
    Total = (BYTE)PutText(Buffer, 0x04, PAGE_OID);
    Used = Total + Put(Buffer + Total, 0x04, Value, Used);
    Used = Put(Control, 0x30, Buffer, Used);
    SendResult(Socket, Id, LDAP_RES_SEARCH_RESULT, LDAP_SUCCESS, Control, Used);
}

static __inline void AnswerRequest(SOCKET Socket, const BYTE *Data, ULONG Size)
{
    ULONG Length, Head = ReadHead(Data, Size, &Length);
    BYTE Id, Tag, Code = LDAP_SUCCESS;

    /* The identifiers stay below 128, one byte, in these tests */
    Id = Data[Head + 2];
    Tag = Data[Head + 3];
    Describe(LastRequest, LastRequest + sizeof(LastRequest), Data + Head + 3, Length - 3);
    if (strstr(LastRequest, "cn=missing"))
        Code = LDAP_NO_SUCH_OBJECT;
    if (strstr(LastRequest, "cn=wrong"))
        Code = LDAP_INVALID_CREDENTIALS;
    if (strstr(LastRequest, "'STEPS'04'first'"))
        Code = LDAP_SASL_BIND_IN_PROGRESS;

    if (Tag == 0x63 && !Code && !strstr(LastRequest, "cn=silent"))
        AnswerSearch(Socket, Id);
    else if (Tag == 0x63 && Code)
        SendResult(Socket, Id, LDAP_RES_SEARCH_RESULT, Code, NULL, 0);
    else if (Tag == 0x6e && !Code)
        SendResult(Socket, Id, LDAP_RES_COMPARE, strstr(LastRequest, "'yes'") ? LDAP_COMPARE_TRUE : LDAP_COMPARE_FALSE, NULL, 0);
    else if (Tag == 0x4a)
        SendResult(Socket, Id, LDAP_RES_DELETE, Code, NULL, 0);
    else if (Tag == 0x60 || Tag == 0x66 || Tag == 0x68 || Tag == 0x6c || Tag == 0x6e || Tag == 0x77)
        SendResult(Socket, Id, Tag + 1, Code, NULL, 0);
    SetEvent(RequestEvent);
}

static DWORD WINAPI ServeConnection(PVOID Context)
{
    SOCKET Socket = (SOCKET)Context;
    BYTE Data[4096];
    ULONG Used = 0, Head, Length;
    int Received;

    while (Used < sizeof(Data) && (Received = recv(Socket, (char *)Data + Used, sizeof(Data) - Used, 0)) > 0)
    {
        Used += Received;
        while ((Head = ReadHead(Data, Used, &Length)) != 0)
        {
            AnswerRequest(Socket, Data, Head + Length);
            Used -= Head + Length;
            MoveMemory(Data, Data + Head + Length, Used);
        }
    }
    closesocket(Socket);
    return 0;
}

static DWORD WINAPI AcceptConnections(PVOID Context)
{
    SOCKET Socket;
    HANDLE Thread;

    while ((Socket = accept((SOCKET)Context, NULL, NULL)) != INVALID_SOCKET)
    {
        InterlockedIncrement(&Connections);
        Thread = CreateThread(NULL, 0, ServeConnection, (PVOID)Socket, 0, NULL);
        if (Thread)
            CloseHandle(Thread);
        else
            closesocket(Socket); /* the client must not wait for an answer */
    }
    return 0;
}

static __inline SOCKET StartServer(void)
{
    struct sockaddr_in Address = { AF_INET };
    int Size = sizeof(Address);
    SOCKET Listener;
    HANDLE Thread;
    WSADATA Data;

    WSAStartup(MAKEWORD(2, 2), &Data);
    RequestEvent = CreateEventW(NULL, FALSE, FALSE, NULL);
    Listener = socket(AF_INET, SOCK_STREAM, 0);
    Address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(Listener, (struct sockaddr *)&Address, sizeof(Address)) || listen(Listener, 5) ||
        getsockname(Listener, (struct sockaddr *)&Address, &Size))
    {
        closesocket(Listener);
        return INVALID_SOCKET;
    }
    ServerPort = ntohs(Address.sin_port);
    Thread = CreateThread(NULL, 0, AcceptConnections, (PVOID)Listener, 0, NULL);
    if (!Thread)
    {
        closesocket(Listener);
        return INVALID_SOCKET;
    }
    CloseHandle(Thread);
    return Listener;
}

static __inline FARPROC GetLdap(const char *Name)
{
    FARPROC Function = GetProcAddress(GetModuleHandleW(L"wldap32.dll"), Name);

    ok(Function != NULL, "%s is not exported\n", Name);
    return Function;
}

/* The same text for the ANSI and the Unicode form of a function */
static __inline void *Str(BOOL Wide, const char *Text)
{
    static WCHAR Buffers[32][64];
    static ULONG Next;
    void *Buffer = Buffers[Next++ % 32];

    if (Wide)
        MultiByteToWideChar(CP_ACP, 0, Text, -1, Buffer, 64);
    else
        lstrcpynA(Buffer, Text, 64);
    return Buffer;
}

static __inline BOOL SameStr(BOOL Wide, const void *Actual, const char *Expected)
{
    return Actual && (Wide ? !lstrcmpW(Actual, Str(TRUE, Expected)) : !strcmp(Actual, Expected));
}
