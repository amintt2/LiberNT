/*
 * PROJECT:     LiberNT Configuration Manager
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     Range lists
 * COPYRIGHT:   Copyright 2005, 2006 Eric Kohl
 *              Copyright 2026 LiberNT
 */

#include "rpc_private.h"

#include <pseh/pseh2.h>

WINE_DEFAULT_DEBUG_CHANNEL(cfgmgr32);

typedef struct _INTERNAL_RANGE_LIST
{
    ULONG ulMagic;
    LIST_ENTRY ListHead;
} INTERNAL_RANGE_LIST, *PINTERNAL_RANGE_LIST;

typedef struct _INTERNAL_RANGE
{
    ULONG ulMagic;
    LIST_ENTRY ListEntry;
    PINTERNAL_RANGE_LIST pRangeList;
    DWORDLONG ullStart;
    DWORDLONG ullEnd;
} INTERNAL_RANGE, *PINTERNAL_RANGE;

#define RANGE_LIST_MAGIC 0x33445566
#define RANGE_MAGIC      0x474E4152  /* "RANG" */

static SRWLOCK RangeLock = SRWLOCK_INIT;

static BOOL
IsValidRangeList(
    _In_opt_ PINTERNAL_RANGE_LIST pRangeList)
{
    BOOL bValid = FALSE;

    if (pRangeList == NULL)
        return FALSE;

    _SEH2_TRY
    {
        bValid = (pRangeList->ulMagic == RANGE_LIST_MAGIC);
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        bValid = FALSE;
    }
    _SEH2_END;

    return bValid;
}

static BOOL
IsValidRange(
    _In_opt_ PINTERNAL_RANGE pRange)
{
    BOOL bValid = FALSE;

    if (pRange == NULL)
        return FALSE;

    _SEH2_TRY
    {
        bValid = (pRange->ulMagic == RANGE_MAGIC && IsValidRangeList(pRange->pRangeList));
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        bValid = FALSE;
    }
    _SEH2_END;

    return bValid;
}

static PINTERNAL_RANGE
RangeFromEntry(
    _In_ PLIST_ENTRY ListEntry)
{
    return CONTAINING_RECORD(ListEntry, INTERNAL_RANGE, ListEntry);
}

static PINTERNAL_RANGE
AllocRange(
    _In_ PINTERNAL_RANGE_LIST pRangeList,
    _In_ DWORDLONG ullStart,
    _In_ DWORDLONG ullEnd)
{
    PINTERNAL_RANGE pRange;

    pRange = HeapAlloc(GetProcessHeap(), 0, sizeof(*pRange));
    if (pRange == NULL)
        return NULL;

    pRange->ulMagic = RANGE_MAGIC;
    pRange->pRangeList = pRangeList;
    pRange->ullStart = ullStart;
    pRange->ullEnd = ullEnd;

    return pRange;
}

static VOID
FreeRange(
    _In_ PINTERNAL_RANGE pRange)
{
    RemoveEntryList(&pRange->ListEntry);
    pRange->ulMagic = 0;
    HeapFree(GetProcessHeap(), 0, pRange);
}

static VOID
FreeRanges(
    _Inout_ PLIST_ENTRY ListHead)
{
    while (!IsListEmpty(ListHead))
        FreeRange(RangeFromEntry(ListHead->Flink));
}

static VOID
ReplaceRanges(
    _Inout_ PINTERNAL_RANGE_LIST pRangeList,
    _Inout_ PLIST_ENTRY NewHead)
{
    PLIST_ENTRY ListEntry;

    FreeRanges(&pRangeList->ListHead);
    while (!IsListEmpty(NewHead))
    {
        ListEntry = RemoveHeadList(NewHead);
        InsertTailList(&pRangeList->ListHead, ListEntry);
    }
}

/* The ranges must be appended in the order of their start values */
static BOOL
AppendRange(
    _Inout_ PLIST_ENTRY ListHead,
    _In_ PINTERNAL_RANGE_LIST pRangeList,
    _In_ DWORDLONG ullStart,
    _In_ DWORDLONG ullEnd)
{
    PINTERNAL_RANGE pRange;

    if (!IsListEmpty(ListHead))
    {
        pRange = RangeFromEntry(ListHead->Blink);
        if (ullStart <= pRange->ullEnd)
        {
            pRange->ullEnd = max(pRange->ullEnd, ullEnd);
            return TRUE;
        }
    }

    pRange = AllocRange(pRangeList, ullStart, ullEnd);
    if (pRange == NULL)
        return FALSE;

    InsertTailList(ListHead, &pRange->ListEntry);
    return TRUE;
}

/* Returns the first range that ends at or after the value */
static PLIST_ENTRY
FindEntry(
    _In_ PINTERNAL_RANGE_LIST pRangeList,
    _In_ DWORDLONG ullValue)
{
    PLIST_ENTRY ListEntry;

    for (ListEntry = pRangeList->ListHead.Flink;
         ListEntry != &pRangeList->ListHead;
         ListEntry = ListEntry->Flink)
    {
        if (RangeFromEntry(ListEntry)->ullEnd >= ullValue)
            break;
    }

    return ListEntry;
}

static BOOL
IsRangeFree(
    _In_ PINTERNAL_RANGE_LIST pRangeList,
    _In_ DWORDLONG ullStart,
    _In_ DWORDLONG ullEnd)
{
    PLIST_ENTRY ListEntry = FindEntry(pRangeList, ullStart);

    return ListEntry == &pRangeList->ListHead || RangeFromEntry(ListEntry)->ullStart > ullEnd;
}


/***********************************************************************
 * CM_Add_Range [CFGMGR32.@]
 */
CONFIGRET
WINAPI
CM_Add_Range(
    _In_ DWORDLONG ullStartValue,
    _In_ DWORDLONG ullEndValue,
    _In_ RANGE_LIST rlh,
    _In_ ULONG ulFlags)
{
    PINTERNAL_RANGE_LIST pRangeList = (PINTERNAL_RANGE_LIST)rlh;
    PINTERNAL_RANGE pRange, pOther;
    PLIST_ENTRY ListEntry;
    CONFIGRET ret = CR_SUCCESS;

    TRACE("CM_Add_Range(%I64u %I64u %p %lx)\n",
          ullStartValue, ullEndValue, (PVOID)rlh, ulFlags);

    if (!IsValidRangeList(pRangeList))
        return CR_INVALID_RANGE_LIST;

    if (ulFlags & ~CM_ADD_RANGE_BITS)
        return CR_INVALID_FLAG;

    if (ullEndValue < ullStartValue)
        return CR_INVALID_RANGE;

    pRange = AllocRange(pRangeList, ullStartValue, ullEndValue);
    if (pRange == NULL)
        return CR_OUT_OF_MEMORY;

    AcquireSRWLockExclusive(&RangeLock);

    if ((ulFlags & CM_ADD_RANGE_DONOTADDIFCONFLICT) &&
        !IsRangeFree(pRangeList, ullStartValue, ullEndValue))
    {
        HeapFree(GetProcessHeap(), 0, pRange);
        ret = CR_FAILURE;
        goto done;
    }

    ListEntry = FindEntry(pRangeList, ullStartValue);
    while (ListEntry != &pRangeList->ListHead)
    {
        pOther = RangeFromEntry(ListEntry);
        if (pOther->ullStart > ullEndValue)
            break;

        ListEntry = ListEntry->Flink;
        pRange->ullStart = min(pRange->ullStart, pOther->ullStart);
        pRange->ullEnd = max(pRange->ullEnd, pOther->ullEnd);
        FreeRange(pOther);
    }

    InsertTailList(ListEntry, &pRange->ListEntry);

done:
    ReleaseSRWLockExclusive(&RangeLock);

    return ret;
}


/***********************************************************************
 * CM_Create_Range_List [CFGMGR32.@]
 */
CONFIGRET
WINAPI
CM_Create_Range_List(
    _Out_ PRANGE_LIST prlh,
    _In_ ULONG ulFlags)
{
    PINTERNAL_RANGE_LIST pRangeList;

    TRACE("CM_Create_Range_List(%p %lx)\n",
          prlh, ulFlags);

    if (ulFlags != 0)
        return CR_INVALID_FLAG;

    if (prlh == NULL)
        return CR_INVALID_POINTER;

    pRangeList = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*pRangeList));
    if (pRangeList == NULL)
        return CR_OUT_OF_MEMORY;

    pRangeList->ulMagic = RANGE_LIST_MAGIC;
    InitializeListHead(&pRangeList->ListHead);

    *prlh = (RANGE_LIST)pRangeList;

    return CR_SUCCESS;
}


/***********************************************************************
 * CM_Delete_Range [CFGMGR32.@]
 */
CONFIGRET
WINAPI
CM_Delete_Range(
    _In_ DWORDLONG ullStartValue,
    _In_ DWORDLONG ullEndValue,
    _In_ RANGE_LIST rlh,
    _In_ ULONG ulFlags)
{
    PINTERNAL_RANGE_LIST pRangeList = (PINTERNAL_RANGE_LIST)rlh;
    PINTERNAL_RANGE pRange, pTail;
    PLIST_ENTRY ListEntry;
    CONFIGRET ret = CR_SUCCESS;

    TRACE("CM_Delete_Range(%I64u %I64u %p %lx)\n",
          ullStartValue, ullEndValue, (PVOID)rlh, ulFlags);

    if (!IsValidRangeList(pRangeList))
        return CR_INVALID_RANGE_LIST;

    if (ulFlags != 0)
        return CR_INVALID_FLAG;

    if (ullEndValue < ullStartValue)
        return CR_INVALID_RANGE;

    AcquireSRWLockExclusive(&RangeLock);

    ListEntry = FindEntry(pRangeList, ullStartValue);
    while (ListEntry != &pRangeList->ListHead)
    {
        pRange = RangeFromEntry(ListEntry);
        if (pRange->ullStart > ullEndValue)
            break;

        ListEntry = ListEntry->Flink;
        if (pRange->ullStart < ullStartValue && pRange->ullEnd > ullEndValue)
        {
            pTail = AllocRange(pRangeList, ullEndValue + 1, pRange->ullEnd);
            if (pTail == NULL)
            {
                ret = CR_OUT_OF_MEMORY;
                break;
            }

            pRange->ullEnd = ullStartValue - 1;
            InsertTailList(ListEntry, &pTail->ListEntry);
            break;
        }

        if (pRange->ullStart < ullStartValue)
            pRange->ullEnd = ullStartValue - 1;
        else if (pRange->ullEnd > ullEndValue)
            pRange->ullStart = ullEndValue + 1;
        else
            FreeRange(pRange);
    }

    ReleaseSRWLockExclusive(&RangeLock);

    return ret;
}


/***********************************************************************
 * CM_Dup_Range_List [CFGMGR32.@]
 */
CONFIGRET
WINAPI
CM_Dup_Range_List(
    _In_ RANGE_LIST rlhOld,
    _In_ RANGE_LIST rlhNew,
    _In_ ULONG ulFlags)
{
    TRACE("CM_Dup_Range_List(%p %p %lx)\n",
          (PVOID)rlhOld, (PVOID)rlhNew, ulFlags);

    return CM_Merge_Range_List(rlhOld, rlhOld, rlhNew, ulFlags);
}


/***********************************************************************
 * CM_Find_Range [CFGMGR32.@]
 */
CONFIGRET
WINAPI
CM_Find_Range(
    _Out_ PDWORDLONG pullStart,
    _In_ DWORDLONG ullStart,
    _In_ ULONG ulLength,
    _In_ DWORDLONG ullAlignment,
    _In_ DWORDLONG ullEnd,
    _In_ RANGE_LIST rlh,
    _In_ ULONG ulFlags)
{
    PINTERNAL_RANGE_LIST pRangeList = (PINTERNAL_RANGE_LIST)rlh;
    DWORDLONG ullBoundary, ullSum, ullCandidate;
    PLIST_ENTRY ListEntry;
    CONFIGRET ret = CR_FAILURE;

    TRACE("CM_Find_Range(%p %I64u %lu %I64u %I64u %p %lx)\n",
          pullStart, ullStart, ulLength, ullAlignment, ullEnd, (PVOID)rlh, ulFlags);

    if (!IsValidRangeList(pRangeList))
        return CR_INVALID_RANGE_LIST;

    if (pullStart == NULL)
        return CR_INVALID_POINTER;

    if (ulFlags != 0)
        return CR_INVALID_FLAG;

    if (ulLength == 0 || ullEnd < ullStart)
        return CR_INVALID_RANGE;

    /* Accept a boundary (0x1000) as well as a mask (0xFFFFF000) */
    ullBoundary = ullAlignment ? (ullAlignment & (0 - ullAlignment)) : 1;
    ullSum = ullAlignment + ullBoundary;
    if (ullAlignment != ullBoundary && ullAlignment != 0 && (ullSum & (ullSum - 1)) != 0)
        return CR_INVALID_DATA;

    AcquireSRWLockShared(&RangeLock);

    ullCandidate = ullStart;
    ListEntry = FindEntry(pRangeList, ullStart);
    for (;;)
    {
        if (ullCandidate > ~(DWORDLONG)0 - (ullBoundary - 1))
            break;
        ullCandidate = (ullCandidate + ullBoundary - 1) & ~(ullBoundary - 1);

        if (ullCandidate > ullEnd || ullEnd - ullCandidate < ulLength - 1)
            break;

        while (ListEntry != &pRangeList->ListHead && RangeFromEntry(ListEntry)->ullEnd < ullCandidate)
            ListEntry = ListEntry->Flink;

        if (ListEntry == &pRangeList->ListHead ||
            RangeFromEntry(ListEntry)->ullStart > ullCandidate + (ulLength - 1))
        {
            *pullStart = ullCandidate;
            ret = CR_SUCCESS;
            break;
        }

        if (RangeFromEntry(ListEntry)->ullEnd == ~(DWORDLONG)0)
            break;
        ullCandidate = RangeFromEntry(ListEntry)->ullEnd + 1;
    }

    ReleaseSRWLockShared(&RangeLock);

    return ret;
}


/***********************************************************************
 * CM_First_Range [CFGMGR32.@]
 */
CONFIGRET
WINAPI
CM_First_Range(
    _In_ RANGE_LIST rlh,
    _Out_ PDWORDLONG pullStart,
    _Out_ PDWORDLONG pullEnd,
    _Out_ PRANGE_ELEMENT preElement,
    _In_ ULONG ulFlags)
{
    PINTERNAL_RANGE_LIST pRangeList = (PINTERNAL_RANGE_LIST)rlh;
    PINTERNAL_RANGE pRange;
    CONFIGRET ret = CR_FAILURE;

    TRACE("CM_First_Range(%p %p %p %p %lx)\n",
          (PVOID)rlh, pullStart, pullEnd, preElement, ulFlags);

    if (!IsValidRangeList(pRangeList))
        return CR_INVALID_RANGE_LIST;

    if (pullStart == NULL || pullEnd == NULL || preElement == NULL)
        return CR_INVALID_POINTER;

    if (ulFlags != 0)
        return CR_INVALID_FLAG;

    AcquireSRWLockShared(&RangeLock);

    if (!IsListEmpty(&pRangeList->ListHead))
    {
        pRange = RangeFromEntry(pRangeList->ListHead.Flink);
        *pullStart = pRange->ullStart;
        *pullEnd = pRange->ullEnd;
        *preElement = (RANGE_ELEMENT)pRange;
        ret = CR_SUCCESS;
    }

    ReleaseSRWLockShared(&RangeLock);

    return ret;
}


/***********************************************************************
 * CM_Free_Range_List [CFGMGR32.@]
 */
CONFIGRET
WINAPI
CM_Free_Range_List(
    _In_ RANGE_LIST rlh,
    _In_ ULONG ulFlags)
{
    PINTERNAL_RANGE_LIST pRangeList = (PINTERNAL_RANGE_LIST)rlh;

    TRACE("CM_Free_Range_List(%p %lx)\n",
          (PVOID)rlh, ulFlags);

    if (!IsValidRangeList(pRangeList))
        return CR_INVALID_RANGE_LIST;

    if (ulFlags != 0)
        return CR_INVALID_FLAG;

    AcquireSRWLockExclusive(&RangeLock);
    FreeRanges(&pRangeList->ListHead);
    pRangeList->ulMagic = 0;
    ReleaseSRWLockExclusive(&RangeLock);

    HeapFree(GetProcessHeap(), 0, pRangeList);

    return CR_SUCCESS;
}


/***********************************************************************
 * CM_Intersect_Range_List [CFGMGR32.@]
 */
CONFIGRET
WINAPI
CM_Intersect_Range_List(
    _In_ RANGE_LIST rlhOld1,
    _In_ RANGE_LIST rlhOld2,
    _In_ RANGE_LIST rlhNew,
    _In_ ULONG ulFlags)
{
    PINTERNAL_RANGE_LIST pOld1 = (PINTERNAL_RANGE_LIST)rlhOld1;
    PINTERNAL_RANGE_LIST pOld2 = (PINTERNAL_RANGE_LIST)rlhOld2;
    PINTERNAL_RANGE_LIST pNew = (PINTERNAL_RANGE_LIST)rlhNew;
    PINTERNAL_RANGE pRange1, pRange2;
    PLIST_ENTRY Entry1, Entry2;
    LIST_ENTRY Result;
    DWORDLONG ullStart, ullEnd;
    CONFIGRET ret = CR_SUCCESS;

    TRACE("CM_Intersect_Range_List(%p %p %p %lx)\n",
          (PVOID)rlhOld1, (PVOID)rlhOld2, (PVOID)rlhNew, ulFlags);

    if (!IsValidRangeList(pOld1) || !IsValidRangeList(pOld2) || !IsValidRangeList(pNew))
        return CR_INVALID_RANGE_LIST;

    if (ulFlags != 0)
        return CR_INVALID_FLAG;

    InitializeListHead(&Result);

    AcquireSRWLockExclusive(&RangeLock);

    Entry1 = pOld1->ListHead.Flink;
    Entry2 = pOld2->ListHead.Flink;
    while (Entry1 != &pOld1->ListHead && Entry2 != &pOld2->ListHead)
    {
        pRange1 = RangeFromEntry(Entry1);
        pRange2 = RangeFromEntry(Entry2);
        ullStart = max(pRange1->ullStart, pRange2->ullStart);
        ullEnd = min(pRange1->ullEnd, pRange2->ullEnd);

        if (ullStart <= ullEnd && !AppendRange(&Result, pNew, ullStart, ullEnd))
        {
            ret = CR_OUT_OF_MEMORY;
            break;
        }

        if (pRange1->ullEnd < pRange2->ullEnd)
            Entry1 = Entry1->Flink;
        else
            Entry2 = Entry2->Flink;
    }

    if (ret == CR_SUCCESS)
        ReplaceRanges(pNew, &Result);
    else
        FreeRanges(&Result);

    ReleaseSRWLockExclusive(&RangeLock);

    return ret;
}


/***********************************************************************
 * CM_Invert_Range_List [CFGMGR32.@]
 */
CONFIGRET
WINAPI
CM_Invert_Range_List(
    _In_ RANGE_LIST rlhOld,
    _In_ RANGE_LIST rlhNew,
    _In_ DWORDLONG ullMaxValue,
    _In_ ULONG ulFlags)
{
    PINTERNAL_RANGE_LIST pOld = (PINTERNAL_RANGE_LIST)rlhOld;
    PINTERNAL_RANGE_LIST pNew = (PINTERNAL_RANGE_LIST)rlhNew;
    PINTERNAL_RANGE pRange;
    PLIST_ENTRY ListEntry;
    LIST_ENTRY Result;
    DWORDLONG ullNext = 0;
    BOOL bDone = FALSE;
    CONFIGRET ret = CR_SUCCESS;

    TRACE("CM_Invert_Range_List(%p %p %I64u %lx)\n",
          (PVOID)rlhOld, (PVOID)rlhNew, ullMaxValue, ulFlags);

    if (!IsValidRangeList(pOld) || !IsValidRangeList(pNew))
        return CR_INVALID_RANGE_LIST;

    if (ulFlags != 0)
        return CR_INVALID_FLAG;

    InitializeListHead(&Result);

    AcquireSRWLockExclusive(&RangeLock);

    for (ListEntry = pOld->ListHead.Flink;
         ListEntry != &pOld->ListHead && ret == CR_SUCCESS;
         ListEntry = ListEntry->Flink)
    {
        pRange = RangeFromEntry(ListEntry);
        if (pRange->ullStart > ullMaxValue)
            break;

        if (pRange->ullStart > ullNext && !AppendRange(&Result, pNew, ullNext, pRange->ullStart - 1))
            ret = CR_OUT_OF_MEMORY;

        if (pRange->ullEnd >= ullMaxValue)
        {
            bDone = TRUE;
            break;
        }
        ullNext = pRange->ullEnd + 1;
    }

    if (ret == CR_SUCCESS && !bDone && !AppendRange(&Result, pNew, ullNext, ullMaxValue))
        ret = CR_OUT_OF_MEMORY;

    if (ret == CR_SUCCESS)
        ReplaceRanges(pNew, &Result);
    else
        FreeRanges(&Result);

    ReleaseSRWLockExclusive(&RangeLock);

    return ret;
}


/***********************************************************************
 * CM_Merge_Range_List [CFGMGR32.@]
 */
CONFIGRET
WINAPI
CM_Merge_Range_List(
    _In_ RANGE_LIST rlhOld1,
    _In_ RANGE_LIST rlhOld2,
    _In_ RANGE_LIST rlhNew,
    _In_ ULONG ulFlags)
{
    PINTERNAL_RANGE_LIST pOld1 = (PINTERNAL_RANGE_LIST)rlhOld1;
    PINTERNAL_RANGE_LIST pOld2 = (PINTERNAL_RANGE_LIST)rlhOld2;
    PINTERNAL_RANGE_LIST pNew = (PINTERNAL_RANGE_LIST)rlhNew;
    PINTERNAL_RANGE pRange;
    PLIST_ENTRY Entry1, Entry2;
    LIST_ENTRY Result;
    CONFIGRET ret = CR_SUCCESS;

    TRACE("CM_Merge_Range_List(%p %p %p %lx)\n",
          (PVOID)rlhOld1, (PVOID)rlhOld2, (PVOID)rlhNew, ulFlags);

    if (!IsValidRangeList(pOld1) || !IsValidRangeList(pOld2) || !IsValidRangeList(pNew))
        return CR_INVALID_RANGE_LIST;

    if (ulFlags != 0)
        return CR_INVALID_FLAG;

    InitializeListHead(&Result);

    AcquireSRWLockExclusive(&RangeLock);

    Entry1 = pOld1->ListHead.Flink;
    Entry2 = pOld2->ListHead.Flink;
    while (Entry1 != &pOld1->ListHead || Entry2 != &pOld2->ListHead)
    {
        if (Entry2 == &pOld2->ListHead ||
            (Entry1 != &pOld1->ListHead &&
             RangeFromEntry(Entry1)->ullStart <= RangeFromEntry(Entry2)->ullStart))
        {
            pRange = RangeFromEntry(Entry1);
            Entry1 = Entry1->Flink;
        }
        else
        {
            pRange = RangeFromEntry(Entry2);
            Entry2 = Entry2->Flink;
        }

        if (!AppendRange(&Result, pNew, pRange->ullStart, pRange->ullEnd))
        {
            ret = CR_OUT_OF_MEMORY;
            break;
        }
    }

    if (ret == CR_SUCCESS)
        ReplaceRanges(pNew, &Result);
    else
        FreeRanges(&Result);

    ReleaseSRWLockExclusive(&RangeLock);

    return ret;
}


/***********************************************************************
 * CM_Next_Range [CFGMGR32.@]
 */
CONFIGRET
WINAPI
CM_Next_Range(
    _Inout_ PRANGE_ELEMENT preElement,
    _Out_ PDWORDLONG pullStart,
    _Out_ PDWORDLONG pullEnd,
    _In_ ULONG ulFlags)
{
    PINTERNAL_RANGE pRange;
    CONFIGRET ret = CR_FAILURE;

    TRACE("CM_Next_Range(%p %p %p %lx)\n",
          preElement, pullStart, pullEnd, ulFlags);

    if (preElement == NULL || pullStart == NULL || pullEnd == NULL)
        return CR_INVALID_POINTER;

    if (ulFlags != 0)
        return CR_INVALID_FLAG;

    AcquireSRWLockShared(&RangeLock);

    pRange = (PINTERNAL_RANGE)*preElement;
    if (IsValidRange(pRange) && pRange->ListEntry.Flink != &pRange->pRangeList->ListHead)
    {
        pRange = RangeFromEntry(pRange->ListEntry.Flink);
        *pullStart = pRange->ullStart;
        *pullEnd = pRange->ullEnd;
        *preElement = (RANGE_ELEMENT)pRange;
        ret = CR_SUCCESS;
    }

    ReleaseSRWLockShared(&RangeLock);

    return ret;
}


/***********************************************************************
 * CM_Test_Range_Available [CFGMGR32.@]
 */
CONFIGRET
WINAPI
CM_Test_Range_Available(
    _In_ DWORDLONG ullStartValue,
    _In_ DWORDLONG ullEndValue,
    _In_ RANGE_LIST rlh,
    _In_ ULONG ulFlags)
{
    PINTERNAL_RANGE_LIST pRangeList = (PINTERNAL_RANGE_LIST)rlh;
    CONFIGRET ret;

    TRACE("CM_Test_Range_Available(%I64u %I64u %p %lx)\n",
          ullStartValue, ullEndValue, (PVOID)rlh, ulFlags);

    if (!IsValidRangeList(pRangeList))
        return CR_INVALID_RANGE_LIST;

    if (ulFlags != 0)
        return CR_INVALID_FLAG;

    if (ullStartValue > ullEndValue)
        return CR_INVALID_RANGE;

    AcquireSRWLockShared(&RangeLock);
    ret = IsRangeFree(pRangeList, ullStartValue, ullEndValue) ? CR_SUCCESS : CR_FAILURE;
    ReleaseSRWLockShared(&RangeLock);

    return ret;
}
