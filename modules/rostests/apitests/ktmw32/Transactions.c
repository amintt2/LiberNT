/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Transactions, resource managers and enlistments through ktmw32
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#define WIN32_NO_STATUS
#include <ndk/rtlfuncs.h>
#include <xdk/nttmapi.h>
#include <ktmw32.h>

#define RM_KEY ((ULONG_PTR)0x1234)
#define TWO_PHASE (TRANSACTION_NOTIFY_PREPARE | TRANSACTION_NOTIFY_COMMIT | TRANSACTION_NOTIFY_ROLLBACK)

static const GUID RmGuid = {0x5d1c2f60, 0x2f0f, 0x4c1a, {0x91, 0x33, 0x1b, 0x52, 0x7e, 0x09, 0xaa, 0x01}};

static BOOL CreateManagers(HANDLE *Tm, HANDLE *Rm)
{
    *Rm = INVALID_HANDLE_VALUE;
    *Tm = CreateTransactionManager(NULL, NULL, TRANSACTION_MANAGER_VOLATILE, 0);
    ok(*Tm != INVALID_HANDLE_VALUE, "CreateTransactionManager failed, error %lu\n", GetLastError());
    if (*Tm == INVALID_HANDLE_VALUE)
        return FALSE;

    *Rm = CreateResourceManager(NULL, (LPGUID)&RmGuid, RESOURCE_MANAGER_VOLATILE, *Tm, L"rm");
    ok(*Rm != INVALID_HANDLE_VALUE, "CreateResourceManager failed, error %lu\n", GetLastError());
    if (*Rm == INVALID_HANDLE_VALUE)
    {
        CloseHandle(*Tm);
        return FALSE;
    }
    return TRUE;
}

static void DrainNotifications(HANDLE Rm)
{
    TRANSACTION_NOTIFICATION Buffer[8];
    ULONG Length;

    while (GetNotificationResourceManager(Rm, Buffer, sizeof(Buffer), 0, &Length))
        ;
}

static void ExpectNotification(int Line, HANDLE Rm, ULONG Expected, PVOID Key)
{
    TRANSACTION_NOTIFICATION Buffer[8];
    ULONG Length = 0;
    BOOL Ret;

    ZeroMemory(Buffer, sizeof(Buffer));
    Ret = GetNotificationResourceManager(Rm, Buffer, sizeof(Buffer), 0, &Length);
    ok_(__FILE__, Line)(Ret, "no notification, error %lu\n", GetLastError());
    ok_(__FILE__, Line)(Buffer[0].TransactionNotification == Expected, "got notification %#lx, expected %#lx\n",
                        Buffer[0].TransactionNotification, Expected);
    ok_(__FILE__, Line)(Buffer[0].TransactionKey == Key, "got key %p\n", Buffer[0].TransactionKey);
    ok_(__FILE__, Line)(Length >= sizeof(TRANSACTION_NOTIFICATION), "got length %lu\n", Length);
}

static void TestIdentifiers(void)
{
    HANDLE Tm, Rm, Tx, En, Other;
    GUID TmId, TxId, EnId, OtherId;
    LARGE_INTEGER Clock;
    BOOL Ret;

    if (!CreateManagers(&Tm, &Rm))
        return;

    Ret = GetTransactionManagerId(Tm, &TmId);
    ok(Ret, "GetTransactionManagerId failed, error %lu\n", GetLastError());
    Clock.QuadPart = -1;
    Ret = GetCurrentClockTransactionManager(Tm, &Clock);
    ok(Ret, "GetCurrentClockTransactionManager failed, error %lu\n", GetLastError());
    ok(Clock.QuadPart >= 0, "got clock %I64d\n", Clock.QuadPart);

    Other = OpenTransactionManagerById(&TmId, TRANSACTIONMANAGER_ALL_ACCESS, 0);
    ok(Other != INVALID_HANDLE_VALUE, "OpenTransactionManagerById failed, error %lu\n", GetLastError());
    if (Other != INVALID_HANDLE_VALUE)
    {
        ZeroMemory(&OtherId, sizeof(OtherId));
        ok(GetTransactionManagerId(Other, &OtherId), "error %lu\n", GetLastError());
        ok(IsEqualGUID(&TmId, &OtherId), "another transaction manager was opened\n");
        CloseHandle(Other);
    }

    Other = OpenResourceManager(RESOURCEMANAGER_ALL_ACCESS, Tm, (LPGUID)&RmGuid);
    ok(Other != INVALID_HANDLE_VALUE, "OpenResourceManager failed, error %lu\n", GetLastError());
    if (Other != INVALID_HANDLE_VALUE)
        CloseHandle(Other);

    Tx = CreateTransaction(NULL, NULL, 0, 0, 0, 0, NULL);
    ok(Tx != INVALID_HANDLE_VALUE, "CreateTransaction failed, error %lu\n", GetLastError());
    ok(GetTransactionId(Tx, &TxId), "GetTransactionId failed, error %lu\n", GetLastError());
    Other = OpenTransaction(TRANSACTION_ALL_ACCESS, &TxId);
    ok(Other != INVALID_HANDLE_VALUE, "OpenTransaction failed, error %lu\n", GetLastError());
    if (Other != INVALID_HANDLE_VALUE)
    {
        ZeroMemory(&OtherId, sizeof(OtherId));
        ok(GetTransactionId(Other, &OtherId), "error %lu\n", GetLastError());
        ok(IsEqualGUID(&TxId, &OtherId), "another transaction was opened\n");
        CloseHandle(Other);
    }

    SetLastError(0xdeadbeef);
    Other = OpenTransaction(TRANSACTION_ALL_ACCESS, (LPGUID)&RmGuid);
    ok(Other == INVALID_HANDLE_VALUE, "opened a transaction that does not exist\n");
    ok(GetLastError() == ERROR_TRANSACTION_NOT_FOUND, "got error %lu\n", GetLastError());

    En = CreateEnlistment(NULL, Rm, Tx, TWO_PHASE, 0, NULL);
    ok(En != INVALID_HANDLE_VALUE, "CreateEnlistment failed, error %lu\n", GetLastError());
    if (En != INVALID_HANDLE_VALUE)
    {
        ok(GetEnlistmentId(En, &EnId), "GetEnlistmentId failed, error %lu\n", GetLastError());
        Other = OpenEnlistment(ENLISTMENT_ALL_ACCESS, Rm, &EnId);
        ok(Other != INVALID_HANDLE_VALUE, "OpenEnlistment failed, error %lu\n", GetLastError());
        if (Other != INVALID_HANDLE_VALUE)
            CloseHandle(Other);

        SetLastError(0xdeadbeef);
        ok(!PrepareComplete(En, NULL), "PrepareComplete succeeded without a request\n");
        ok(GetLastError() == ERROR_TRANSACTION_NOT_REQUESTED, "got error %lu\n", GetLastError());
        ok(!PrePrepareEnlistment(En, NULL), "a subordinate enlistment requested the pre-prepare phase\n");
        ok(GetLastError() == ERROR_ENLISTMENT_NOT_SUPERIOR, "got error %lu\n", GetLastError());
        CloseHandle(En);
    }

    CloseHandle(Tx);
    CloseHandle(Rm);
    CloseHandle(Tm);
}

static void TestInformation(void)
{
    DWORD Outcome = 0, Level = ~0u, Flags = ~0u, Timeout = 0;
    WCHAR Description[MAX_TRANSACTION_DESCRIPTION_LENGTH + 1];
    HANDLE Tx;

    Tx = CreateTransaction(NULL, NULL, 0, 0, 0, 3600000, L"first");
    ok(Tx != INVALID_HANDLE_VALUE, "CreateTransaction failed, error %lu\n", GetLastError());

    ZeroMemory(Description, sizeof(Description));
    ok(GetTransactionInformation(Tx, &Outcome, &Level, &Flags, &Timeout,
                                 MAX_TRANSACTION_DESCRIPTION_LENGTH, Description),
       "GetTransactionInformation failed, error %lu\n", GetLastError());
    ok(Outcome == TransactionOutcomeUndetermined, "got outcome %lu\n", Outcome);
    ok(Level == 0, "got level %lu\n", Level);
    ok(Flags == 0, "got flags %lu\n", Flags);
    ok(Timeout == 3600000, "got timeout %lu\n", Timeout);
    ok(!wcscmp(Description, L"first"), "got description %ls\n", Description);

    ok(SetTransactionInformation(Tx, 0, 0, 3600000, L"another"),
       "SetTransactionInformation failed, error %lu\n", GetLastError());
    ZeroMemory(Description, sizeof(Description));
    ok(GetTransactionInformation(Tx, NULL, NULL, NULL, NULL,
                                 MAX_TRANSACTION_DESCRIPTION_LENGTH, Description),
       "GetTransactionInformation failed, error %lu\n", GetLastError());
    ok(!wcscmp(Description, L"another"), "got description %ls\n", Description);

    ok(RollbackTransaction(Tx), "RollbackTransaction failed, error %lu\n", GetLastError());
    ok(GetTransactionInformation(Tx, &Outcome, NULL, NULL, NULL, 0, NULL),
       "GetTransactionInformation failed, error %lu\n", GetLastError());
    ok(Outcome == TransactionOutcomeAborted, "got outcome %lu\n", Outcome);
    CloseHandle(Tx);
}

static void TestTwoPhaseCommit(void)
{
    TRANSACTION_NOTIFICATION Buffer[8];
    CHAR Recovery[8] = "";
    HANDLE Tm, Rm, Tx, En;
    ULONG Length;
    DWORD Outcome = 0;
    int Key;

    if (!CreateManagers(&Tm, &Rm))
        return;

    ok(RecoverResourceManager(Rm), "RecoverResourceManager failed, error %lu\n", GetLastError());
    DrainNotifications(Rm);

    SetLastError(0xdeadbeef);
    ok(!GetNotificationResourceManager(Rm, Buffer, sizeof(Buffer), 0, &Length), "got a notification\n");
    ok(GetLastError() == ERROR_TIMEOUT || GetLastError() == WAIT_TIMEOUT, "got error %lu\n", GetLastError());

    Tx = CreateTransaction(NULL, NULL, 0, 0, 0, 0, NULL);
    En = CreateEnlistment(NULL, Rm, Tx, TWO_PHASE, 0, &Key);
    ok(En != INVALID_HANDLE_VALUE, "CreateEnlistment failed, error %lu\n", GetLastError());

    ok(SetEnlistmentRecoveryInformation(En, 5, "data"), "error %lu\n", GetLastError());
    Length = 0;
    ok(GetEnlistmentRecoveryInformation(En, sizeof(Recovery), Recovery, &Length), "error %lu\n", GetLastError());
    ok(Length == 5, "got length %lu\n", Length);
    ok(!strcmp(Recovery, "data"), "got %s\n", Recovery);

    SetLastError(0xdeadbeef);
    ok(!CommitTransactionAsync(Tx), "the commit did not wait for the resource manager\n");
    ok(GetLastError() == ERROR_IO_PENDING, "got error %lu\n", GetLastError());
    ExpectNotification(__LINE__, Rm, TRANSACTION_NOTIFY_PREPARE, &Key);
    ok(WaitForSingleObject(Tx, 0) == WAIT_TIMEOUT, "the transaction ended before it was prepared\n");
    ok(PrepareComplete(En, NULL), "PrepareComplete failed, error %lu\n", GetLastError());
    ExpectNotification(__LINE__, Rm, TRANSACTION_NOTIFY_COMMIT, &Key);
    ok(CommitComplete(En, NULL), "CommitComplete failed, error %lu\n", GetLastError());

    ok(WaitForSingleObject(Tx, 0) == WAIT_OBJECT_0, "the transaction did not end\n");
    ok(GetTransactionInformation(Tx, &Outcome, NULL, NULL, NULL, 0, NULL), "error %lu\n", GetLastError());
    ok(Outcome == TransactionOutcomeCommitted, "got outcome %lu\n", Outcome);

    CloseHandle(En);
    CloseHandle(Tx);
    CloseHandle(Rm);
    CloseHandle(Tm);
}

static void ExpectPacket(int Line, HANDLE Port, LPOVERLAPPED Expected, const TRANSACTION_NOTIFICATION *Notification, PVOID Key)
{
    LPOVERLAPPED Overlapped = NULL;
    ULONG_PTR CompletionKey = 0;
    DWORD Bytes = 0;

    ok_(__FILE__, Line)(GetQueuedCompletionStatus(Port, &Bytes, &CompletionKey, &Overlapped, 0),
                        "no packet, error %lu\n", GetLastError());
    ok_(__FILE__, Line)(Overlapped == Expected, "got overlapped %p\n", Overlapped);
    ok_(__FILE__, Line)(CompletionKey == RM_KEY, "got key %#Ix\n", CompletionKey);
    ok_(__FILE__, Line)(Notification->TransactionNotification == TRANSACTION_NOTIFY_ROLLBACK,
                        "got notification %#lx\n", Notification->TransactionNotification);
    ok_(__FILE__, Line)(Notification->TransactionKey == Key, "got key %p\n", Notification->TransactionKey);
}

static void TestCompletionPort(void)
{
    TRANSACTION_NOTIFICATION First[8], Second[8];
    OVERLAPPED FirstOverlapped, SecondOverlapped, *Overlapped;
    HANDLE Tm, Rm, Tx[2], En[2], Port;
    ULONG_PTR CompletionKey;
    ULONG Length;
    DWORD Bytes;
    int Keys[2], i;

    if (!CreateManagers(&Tm, &Rm))
        return;
    ZeroMemory(First, sizeof(First));
    ZeroMemory(Second, sizeof(Second));
    ZeroMemory(&FirstOverlapped, sizeof(FirstOverlapped));
    ZeroMemory(&SecondOverlapped, sizeof(SecondOverlapped));

    ok(RecoverResourceManager(Rm), "RecoverResourceManager failed, error %lu\n", GetLastError());
    DrainNotifications(Rm);

    ok(!SetResourceManagerCompletionPort(Rm, Tm, RM_KEY), "a transaction manager was taken for a port\n");
    ok(GetLastError() == ERROR_INVALID_HANDLE, "got error %lu\n", GetLastError());

    ok(!GetNotificationResourceManagerAsync(Rm, First, sizeof(First), &Length, &FirstOverlapped),
       "an asynchronous request was accepted without a port\n");

    Port = CreateIoCompletionPort(INVALID_HANDLE_VALUE, NULL, 0, 0);
    ok(Port != NULL, "CreateIoCompletionPort failed, error %lu\n", GetLastError());
    ok(SetResourceManagerCompletionPort(Rm, Port, RM_KEY), "error %lu\n", GetLastError());

    for (i = 0; i < 2; i++)
    {
        Tx[i] = CreateTransaction(NULL, NULL, 0, 0, 0, 0, NULL);
        En[i] = CreateEnlistment(NULL, Rm, Tx[i], TWO_PHASE, 0, &Keys[i]);
        ok(En[i] != INVALID_HANDLE_VALUE, "CreateEnlistment failed, error %lu\n", GetLastError());
    }

    ok(GetNotificationResourceManagerAsync(Rm, First, sizeof(First), &Length, &FirstOverlapped) ||
       GetLastError() == ERROR_IO_PENDING, "error %lu\n", GetLastError());
    ok(!GetQueuedCompletionStatus(Port, &Bytes, &CompletionKey, &Overlapped, 0), "a packet came too early\n");
    ok(RollbackTransactionAsync(Tx[0]), "error %lu\n", GetLastError());
    ExpectPacket(__LINE__, Port, &FirstOverlapped, First, &Keys[0]);
    ok(RollbackComplete(En[0], NULL), "RollbackComplete failed, error %lu\n", GetLastError());

    ok(RollbackTransactionAsync(Tx[1]), "error %lu\n", GetLastError());
    ok(GetNotificationResourceManagerAsync(Rm, Second, sizeof(Second), &Length, &SecondOverlapped) ||
       GetLastError() == ERROR_IO_PENDING, "error %lu\n", GetLastError());
    ExpectPacket(__LINE__, Port, &SecondOverlapped, Second, &Keys[1]);
    ok(RollbackComplete(En[1], NULL), "RollbackComplete failed, error %lu\n", GetLastError());

    for (i = 0; i < 2; i++)
    {
        CloseHandle(En[i]);
        CloseHandle(Tx[i]);
    }
    CloseHandle(Rm);
    CloseHandle(Tm);
    CloseHandle(Port);
}

START_TEST(Transactions)
{
    TestIdentifiers();
    TestInformation();
    TestTwoPhaseCommit();
    TestCompletionPort();
}
