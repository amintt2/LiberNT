/*
 * PROJECT:     LiberNT Unix tools
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Build the getopt of the tree with the Universal CRT, so that its messages start with the name of the tool
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdlib.h>

extern const char *applet_name;

#undef __argv
#define __argv ((char **)&applet_name)

#include "../../../sdk/lib/crt/misc/getopt.c"
