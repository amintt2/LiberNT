/*
 * PROJECT:     LiberNT CRT
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Fill the narrow environment of the Universal CRT, which the startup code of msvcrt.dll leaves empty
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

int __cdecl _initialize_narrow_environment(void);

static void __attribute__((constructor)) InitializeNarrowEnvironment(void)
{
    _initialize_narrow_environment();
}
