/*
 * PROJECT:     LiberNT tar
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     End tar.exe when bzip2 finds its own state damaged
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdio.h>
#include <stdlib.h>

void bz_internal_error(int errcode)
{
    fprintf(stderr, "tar: internal error %d in bzip2\n", errcode);
    exit(3);
}
