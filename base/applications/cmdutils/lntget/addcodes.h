/*
 * PROJECT:     LiberNT package manager
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Answers of "lntget add" that the Applications folder reads
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#define LNTGET_ADD_INSTALLER 0x20000001
#define LNTGET_ADD_CHOOSE    0x20000002
#define LNTGET_ADD_PRESENT   0x20000003

/* With LNTGET_ADD_CHOOSE, one line in UTF-8 for each program of the archive */
#define LNTGET_ADD_PROGRAM_LINE "LNTGET_ADD_PROGRAM "
