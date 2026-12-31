/*
 * PROJECT:     LiberNT Explorer
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Work with files that Start hands to threads which may wait for them
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

/* A share that does not answer holds up the files on the network alone */
enum START_LANE
{
    StartLaneLocal,
    StartLaneNetwork,
    StartLaneCount
};

struct START_QUEUE;

struct START_JOB
{
    START_JOB *Next;

    START_JOB() : Next(NULL) {}
    virtual ~START_JOB() {}
    /* Runs on the thread of the lane and gives the job to StartQueue_Finish */
    virtual VOID Load(START_QUEUE *pQueue, START_LANE Lane) = 0;
};

START_QUEUE *StartQueue_Create(VOID);
/* What still runs keeps the queue until it is done */
VOID StartQueue_Release(START_QUEUE *pQueue);
/* Message is posted to hwnd when StartQueue_Take has something to return */
VOID StartQueue_Attach(START_QUEUE *pQueue, HWND hwnd, UINT Message);
/* FALSE when the lane has cMax jobs already. The caller then keeps the job */
BOOL StartQueue_Add(START_QUEUE *pQueue, START_LANE Lane, START_JOB *pJob, UINT cMax);
VOID StartQueue_Finish(START_QUEUE *pQueue, START_JOB *pJob);
/* The finished jobs in their order */
START_JOB *StartQueue_Take(START_QUEUE *pQueue);
/* Waits until a job is finished */
BOOL StartQueue_Wait(START_QUEUE *pQueue, DWORD Milliseconds);
VOID StartQueue_FreeJobs(START_JOB *pJob);
