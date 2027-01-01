/*
 * PROJECT:     LiberNT curl
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Included before every curl source: the LiberNT headers cover what curl asks a recent mingw-w64 for
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#include <_mingw.h>
#include <io.h>
#include <stdlib.h>
#include <corecrt_startup.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <netioapi.h>

#undef __MINGW64_VERSION_MAJOR
#define __MINGW64_VERSION_MAJOR 12

#define ftruncate(_file, _length) _chsize_s(_file, _length)
#define atexit _crt_atexit
