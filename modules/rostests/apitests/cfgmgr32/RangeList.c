/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the range lists of the configuration manager
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <winreg.h>
#include <cfgmgr32.h>

static void CheckList_(int Line, RANGE_LIST List, const DWORDLONG (*Expected)[2], UINT Count)
{
    DWORDLONG Start, End;
    RANGE_ELEMENT Element;
    CONFIGRET ret;
    UINT i;

    ret = CM_First_Range(List, &Start, &End, &Element, 0);
    for (i = 0; i < Count && ret == CR_SUCCESS; i++)
    {
        ok_(__FILE__, Line)(Start == Expected[i][0] && End == Expected[i][1],
                            "Range %u is %I64x-%I64x, expected %I64x-%I64x\n",
                            i, Start, End, Expected[i][0], Expected[i][1]);
        ret = CM_Next_Range(&Element, &Start, &End, 0);
    }
    ok_(__FILE__, Line)(i == Count, "Got %u ranges, expected %u\n", i, Count);
    ok_(__FILE__, Line)(ret == CR_FAILURE, "The end of the list gave %lu\n", ret);
}
#define CheckList(List, ...) do { \
    static const DWORDLONG Expected_[][2] = { __VA_ARGS__ }; \
    CheckList_(__LINE__, List, Expected_, ARRAYSIZE(Expected_)); } while (0)

static void TestParameters(RANGE_LIST List)
{
    DWORDLONG Start, End;
    RANGE_ELEMENT Element;
    RANGE_LIST Other;

    ok_long(CM_Create_Range_List(NULL, 0), CR_INVALID_POINTER);
    ok_long(CM_Create_Range_List(&Other, 1), CR_INVALID_FLAG);
    ok_long(CM_Add_Range(0, 1, 0, 0), CR_INVALID_RANGE_LIST);
    ok_long(CM_Add_Range(0, 1, List, 2), CR_INVALID_FLAG);
    ok_long(CM_Add_Range(2, 1, List, 0), CR_INVALID_RANGE);
    ok_long(CM_Delete_Range(2, 1, List, 0), CR_INVALID_RANGE);
    ok_long(CM_Test_Range_Available(2, 1, List, 0), CR_INVALID_RANGE);
    ok_long(CM_First_Range(List, NULL, &End, &Element, 0), CR_INVALID_POINTER);
    ok_long(CM_First_Range(List, &Start, &End, &Element, 0), CR_FAILURE);
    ok_long(CM_Merge_Range_List(List, 0, List, 0), CR_INVALID_RANGE_LIST);
    ok_long(CM_Free_Range_List(0, 0), CR_INVALID_RANGE_LIST);
}

static void TestAddDelete(RANGE_LIST List)
{
    ok_long(CM_Add_Range(0x300, 0x3FF, List, 0), CR_SUCCESS);
    ok_long(CM_Add_Range(0x100, 0x1FF, List, 0), CR_SUCCESS);
    ok_long(CM_Add_Range(0x500, 0x5FF, List, CM_ADD_RANGE_DONOTADDIFCONFLICT), CR_SUCCESS);
    CheckList(List, { 0x100, 0x1FF }, { 0x300, 0x3FF }, { 0x500, 0x5FF });

    ok_long(CM_Add_Range(0x3FF, 0x450, List, CM_ADD_RANGE_DONOTADDIFCONFLICT), CR_FAILURE);
    CheckList(List, { 0x100, 0x1FF }, { 0x300, 0x3FF }, { 0x500, 0x5FF });

    ok_long(CM_Test_Range_Available(0x200, 0x2FF, List, 0), CR_SUCCESS);
    ok_long(CM_Test_Range_Available(0x200, 0x300, List, 0), CR_FAILURE);
    ok_long(CM_Test_Range_Available(0x1FF, 0x200, List, 0), CR_FAILURE);
    ok_long(CM_Test_Range_Available(0x200, 0x4FF, List, 0), CR_FAILURE);

    ok_long(CM_Delete_Range(0x340, 0x34F, List, 0), CR_SUCCESS);
    CheckList(List, { 0x100, 0x1FF }, { 0x300, 0x33F }, { 0x350, 0x3FF }, { 0x500, 0x5FF });

    ok_long(CM_Delete_Range(0x180, 0x37F, List, 0), CR_SUCCESS);
    CheckList(List, { 0x100, 0x17F }, { 0x380, 0x3FF }, { 0x500, 0x5FF });

    ok_long(CM_Add_Range(0x390, 0x57F, List, 0), CR_SUCCESS);
    ok_long(CM_Test_Range_Available(0x400, 0x4FF, List, 0), CR_FAILURE);
    ok_long(CM_Delete_Range(0, ~(DWORDLONG)0, List, 0), CR_SUCCESS);
    ok_long(CM_Test_Range_Available(0, ~(DWORDLONG)0, List, 0), CR_SUCCESS);
}

static void TestFind(RANGE_LIST List)
{
    DWORDLONG Start;

    ok_long(CM_Add_Range(0x1000, 0x1FFF, List, 0), CR_SUCCESS);
    ok_long(CM_Add_Range(0x2100, 0x2FFF, List, 0), CR_SUCCESS);

    Start = 0;
    ok_long(CM_Find_Range(&Start, 0x1000, 0x100, 1, 0xFFFF, List, 0), CR_SUCCESS);
    ok(Start == 0x2000, "Start is %I64x\n", Start);
    ok_long(CM_Find_Range(&Start, 0x1000, 0x101, 1, 0xFFFF, List, 0), CR_SUCCESS);
    ok(Start == 0x3000, "Start is %I64x\n", Start);
    ok_long(CM_Find_Range(&Start, 0x1000, 0x101, 1, 0x30FF, List, 0), CR_FAILURE);
    ok_long(CM_Find_Range(&Start, 0x1000, 0x101, 1, 0x3100, List, 0), CR_SUCCESS);

    ok_long(CM_Delete_Range(0, ~(DWORDLONG)0, List, 0), CR_SUCCESS);
}

static void TestSets(RANGE_LIST List)
{
    RANGE_LIST Other, Result;

    ok_long(CM_Create_Range_List(&Other, 0), CR_SUCCESS);
    ok_long(CM_Create_Range_List(&Result, 0), CR_SUCCESS);

    CM_Add_Range(0x10, 0x1F, List, 0);
    CM_Add_Range(0x40, 0x5F, List, 0);
    CM_Add_Range(0x18, 0x47, Other, 0);
    CM_Add_Range(0x80, 0x8F, Other, 0);

    ok_long(CM_Merge_Range_List(List, Other, Result, 0), CR_SUCCESS);
    CheckList(Result, { 0x10, 0x5F }, { 0x80, 0x8F });
    ok_long(CM_Intersect_Range_List(List, Other, Result, 0), CR_SUCCESS);
    CheckList(Result, { 0x18, 0x1F }, { 0x40, 0x47 });
    ok_long(CM_Invert_Range_List(List, Result, 0xFF, 0), CR_SUCCESS);
    CheckList(Result, { 0, 0xF }, { 0x20, 0x3F }, { 0x60, 0xFF });
    ok_long(CM_Dup_Range_List(List, Result, 0), CR_SUCCESS);
    CheckList(Result, { 0x10, 0x1F }, { 0x40, 0x5F });
    CheckList(List, { 0x10, 0x1F }, { 0x40, 0x5F });

    ok_long(CM_Free_Range_List(Other, 0), CR_SUCCESS);
    ok_long(CM_Free_Range_List(Result, 0), CR_SUCCESS);
}

START_TEST(RangeList)
{
    RANGE_LIST List;
    CONFIGRET ret;

    ret = CM_Create_Range_List(&List, 0);
    ok_long(ret, CR_SUCCESS);
    if (ret != CR_SUCCESS)
        return;

    TestParameters(List);
    TestAddDelete(List);
    TestFind(List);
    TestSets(List);
    ok_long(CM_Free_Range_List(List, 0), CR_SUCCESS);
}
