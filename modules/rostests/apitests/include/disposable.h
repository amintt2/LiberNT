/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Opt-in for tests that change settings of the machine
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

/*
 * A test that can lose settings of the user or of the machine runs only in a virtual machine that is thrown away.
 * The tester says so with the environment variable LIBERNT_DISPOSABLE_VM=1.
 */
static __inline BOOL IsDisposableMachine(void)
{
    WCHAR Value[2];

    if (GetEnvironmentVariableW(L"LIBERNT_DISPOSABLE_VM", Value, ARRAYSIZE(Value)) == 1 && Value[0] == L'1')
        return TRUE;
    skip("This changes settings of the machine: set LIBERNT_DISPOSABLE_VM=1 in a disposable virtual machine\n");
    return FALSE;
}
