/*
 * PROJECT:     LiberNT Explorer
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Work with files that Start hands to threads which may wait for them
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include <errhandlingapi.h>
#include "startqueue.h"

struct START_QUEUE
{
    LONG References;
    CRITICAL_SECTION Lock;
    HANDLE hFinished;
    HWND hwnd;
    UINT Message;
    BOOL bAbandoned;
    START_JOB *First[StartLaneCount];
    UINT Count[StartLaneCount];
    BOOL bRunning[StartLaneCount];
    START_JOB *Done;
};

struct START_THREAD
{
    START_QUEUE *pQueue;
    START_LANE Lane;
};

VOID
StartQueue_FreeJobs(START_JOB *pJob)
{
    while (pJob)
    {
        START_JOB *pNext = pJob->Next;

        delete pJob;
        pJob = pNext;
    }
}

static VOID
StartQueueDereference(START_QUEUE *pQueue)
{
    if (InterlockedDecrement(&pQueue->References))
        return;
    for (UINT i = 0; i < StartLaneCount; i++)
        StartQueue_FreeJobs(pQueue->First[i]);
    StartQueue_FreeJobs(pQueue->Done);
    CloseHandle(pQueue->hFinished);
    DeleteCriticalSection(&pQueue->Lock);
    delete pQueue;
}

static VOID
StartQueueAppend(START_JOB **ppList, START_JOB *pJob)
{
    while (*ppList)
        ppList = &(*ppList)->Next;
    pJob->Next = NULL;
    *ppList = pJob;
}

START_QUEUE *
StartQueue_Create(VOID)
{
    START_QUEUE *pQueue = new START_QUEUE();

    if (!pQueue)
        return NULL;
    pQueue->hFinished = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (!pQueue->hFinished)
    {
        delete pQueue;
        return NULL;
    }
    pQueue->References = 1;
    InitializeCriticalSection(&pQueue->Lock);
    return pQueue;
}

VOID
StartQueue_Release(START_QUEUE *pQueue)
{
    EnterCriticalSection(&pQueue->Lock);
    pQueue->hwnd = NULL;
    pQueue->bAbandoned = TRUE;
    LeaveCriticalSection(&pQueue->Lock);
    StartQueueDereference(pQueue);
}

VOID
StartQueue_Attach(START_QUEUE *pQueue, HWND hwnd, UINT Message)
{
    EnterCriticalSection(&pQueue->Lock);
    pQueue->hwnd = hwnd;
    pQueue->Message = Message;
    LeaveCriticalSection(&pQueue->Lock);
}

static DWORD WINAPI
StartQueueThread(PVOID pParameter)
{
    START_THREAD Thread = *(START_THREAD *)pParameter;
    START_JOB *pJob;
    BOOL bLoaded = FALSE;
    HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);

    delete (START_THREAD *)pParameter;
    SetThreadErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX, NULL);
    for (;;)
    {
        EnterCriticalSection(&Thread.pQueue->Lock);
        Thread.pQueue->Count[Thread.Lane] -= bLoaded;
        pJob = Thread.pQueue->bAbandoned ? NULL : Thread.pQueue->First[Thread.Lane];
        if (pJob)
            Thread.pQueue->First[Thread.Lane] = pJob->Next;
        else
            Thread.pQueue->bRunning[Thread.Lane] = FALSE;
        LeaveCriticalSection(&Thread.pQueue->Lock);
        if (!pJob)
            break;
        pJob->Next = NULL;
        pJob->Load(Thread.pQueue, Thread.Lane);
        bLoaded = TRUE;
    }
    StartQueueDereference(Thread.pQueue);
    if (SUCCEEDED(hr))
        CoUninitialize();
    return 0;
}

/* The thread of a lane lives as long as there is something to do */
BOOL
StartQueue_Add(START_QUEUE *pQueue, START_LANE Lane, START_JOB *pJob, UINT cMax)
{
    START_THREAD *pThread;
    HANDLE hThread;
    BOOL bQueued;

    EnterCriticalSection(&pQueue->Lock);
    bQueued = pQueue->bRunning[Lane] && pQueue->Count[Lane] < cMax;
    if (!pQueue->bRunning[Lane] && cMax)
    {
        pThread = new START_THREAD;
        if (pThread)
        {
            pThread->pQueue = pQueue;
            pThread->Lane = Lane;
            InterlockedIncrement(&pQueue->References);
            hThread = CreateThread(NULL, 0, StartQueueThread, pThread, 0, NULL);
            bQueued = hThread != NULL;
            if (bQueued)
            {
                CloseHandle(hThread);
            }
            else
            {
                InterlockedDecrement(&pQueue->References);
                delete pThread;
            }
        }
        pQueue->bRunning[Lane] = bQueued;
    }
    if (bQueued)
    {
        StartQueueAppend(&pQueue->First[Lane], pJob);
        pQueue->Count[Lane]++;
    }
    LeaveCriticalSection(&pQueue->Lock);
    return bQueued;
}

VOID
StartQueue_Finish(START_QUEUE *pQueue, START_JOB *pJob)
{
    EnterCriticalSection(&pQueue->Lock);
    if (!pQueue->Done && pQueue->hwnd)
        PostMessageW(pQueue->hwnd, pQueue->Message, 0, 0);
    StartQueueAppend(&pQueue->Done, pJob);
    SetEvent(pQueue->hFinished);
    LeaveCriticalSection(&pQueue->Lock);
}

START_JOB *
StartQueue_Take(START_QUEUE *pQueue)
{
    START_JOB *pJobs;

    EnterCriticalSection(&pQueue->Lock);
    pJobs = pQueue->Done;
    pQueue->Done = NULL;
    LeaveCriticalSection(&pQueue->Lock);
    return pJobs;
}

BOOL
StartQueue_Wait(START_QUEUE *pQueue, DWORD Milliseconds)
{
    return WaitForSingleObject(pQueue->hFinished, Milliseconds) == WAIT_OBJECT_0;
}
