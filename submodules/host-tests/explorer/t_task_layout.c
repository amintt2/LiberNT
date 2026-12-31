/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Alignment and overflow of the taskbar group
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdio.h>
#include <base/shell/explorer/tasklayout.h>

static unsigned Checks, Failures;

static void
Check(int Value, int Expected, const char *Name, int Line)
{
    Checks++;
    if (Value == Expected)
        return;
    Failures++;
    fprintf(stderr, "line %d: %s is %d, expected %d\n", Line, Name, Value, Expected);
}
#define CHECK_EQ(Value, Expected) Check((Value), (Expected), #Value, __LINE__)

static TASKBAR_PLACES
Place(int Tasks, int Centered, int Bar, int Room)
{
    TASKBAR_GROUP Group = { 44, 106, 44, 0, 44 };
    TASKBAR_PLACES Places;

    Group.TasksWidth = Tasks * 44;
    TaskbarPlaceGroup(&Group, Centered, Bar, Room, &Places);
    return Places;
}

static void
TestInvariants(void)
{
    int Centered, Bar, Tray, Tasks, Broken = 0;

    for (Centered = 0; Centered <= 1; Centered++)
        for (Bar = 640; Bar <= 1920; Bar += 97)
            for (Tray = 0; Tray <= Bar; Tray += 61)
                for (Tasks = 0; Tasks <= 60; Tasks++)
                {
                    int Room = Bar - Tray;
                    TASKBAR_PLACES Places = Place(Tasks, Centered, Bar, Room);

                    if (Places.StartLeft < 0 || Places.SearchLeft != Places.StartLeft + 44 ||
                        Places.TasksLeft != Places.SearchLeft + Places.SearchWidth || Places.TasksWidth < 0 ||
                        Places.TasksWidth > Tasks * 44 ||
                        (Room >= 44 && Places.TasksLeft + Places.TasksWidth > Room))
                        Broken++;
                }
    CHECK_EQ(Broken, 0);
}

int
main(void)
{
    static const int Even[] = { 44, 44, 44, 44, 44 };
    static const int Mixed[] = { 44, 160, 160, 44 };
    TASKBAR_PLACES Places;

    Places = Place(5, 1, 1920, 1700);
    CHECK_EQ(Places.StartLeft, (1920 - 44 - 106 - 220) / 2);
    CHECK_EQ(Places.TasksLeft + Places.TasksWidth, 1920 - Places.StartLeft);
    CHECK_EQ(Places.SearchWidth, 106);

    Places = Place(6, 1, 1920, 1700);
    CHECK_EQ(Places.StartLeft, (1920 - 44 - 106 - 264) / 2);

    Places = Place(5, 0, 1920, 1700);
    CHECK_EQ(Places.StartLeft, 0);
    CHECK_EQ(Places.TasksLeft, 150);

    Places = Place(31, 1, 1920, 1700);
    CHECK_EQ(Places.StartLeft, 1700 - 150 - 1364);
    CHECK_EQ(Places.TasksLeft + Places.TasksWidth, 1700);

    Places = Place(36, 1, 1920, 1700);
    CHECK_EQ(Places.SearchWidth, 44);
    CHECK_EQ(Places.TasksWidth, 36 * 44);

    Places = Place(60, 1, 1920, 1700);
    CHECK_EQ(Places.StartLeft, 0);
    CHECK_EQ(Places.TasksLeft + Places.TasksWidth, 1700);

    Places = Place(5, 1, 640, 100);
    CHECK_EQ(Places.SearchWidth, 0);
    CHECK_EQ(Places.TasksLeft + Places.TasksWidth, 100);

    CHECK_EQ(TaskbarFittingButtons(Even, 5, 220, 44), 5);
    CHECK_EQ(TaskbarFittingButtons(Even, 5, 219, 44), 3);
    CHECK_EQ(TaskbarFittingButtons(Even, 5, 88, 44), 1);
    CHECK_EQ(TaskbarFittingButtons(Even, 5, 43, 44), 0);
    CHECK_EQ(TaskbarFittingButtons(Even, 0, 0, 44), 0);
    CHECK_EQ(TaskbarFittingButtons(Mixed, 4, 407, 44), 2);
    CHECK_EQ(TaskbarFittingButtons(Mixed, 4, 408, 44), 4);

    CHECK_EQ(TaskbarLabelWidth(2, 3, 44, 1000, 160), 160);
    CHECK_EQ(TaskbarLabelWidth(4, 1, 44, 444, 160), 100);
    CHECK_EQ(TaskbarLabelWidth(40, 1, 44, 444, 160), 44);
    CHECK_EQ(TaskbarLabelWidth(0, 1, 44, 444, 160), 44);
    TestInvariants();
    printf("%u checks, %u failures\n", Checks, Failures);
    return Failures != 0;
}
