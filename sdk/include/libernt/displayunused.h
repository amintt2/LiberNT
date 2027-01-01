/*
 * PROJECT:     LiberNT Kernel and Winlogon
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     How long no program has asked for the display
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#pragma once

/* Far from the levels of Windows. The output is a ULONG with milliseconds, 0 while a program keeps the display on. */
#define LiberNTDisplayUnusedTime ((POWER_INFORMATION_LEVEL)0x4C4E0001)
