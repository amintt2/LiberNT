/*
 * PROJECT:     LiberNT Wine DMO compatibility layer
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Native FFmpeg backend declarations
 * COPYRIGHT:   Copyright 2026 Ahmed Arif <arif.ing@outlook.com>
 */

#pragma once

#include "unixlib.h"

extern NTSTATUS process_attach(void *params);
extern NTSTATUS demuxer_check(void *params);
extern NTSTATUS demuxer_create(void *params);
extern NTSTATUS demuxer_destroy(void *params);
extern NTSTATUS demuxer_read(void *params);
extern NTSTATUS demuxer_seek(void *params);
extern NTSTATUS demuxer_stream_lang(void *params);
extern NTSTATUS demuxer_stream_name(void *params);
extern NTSTATUS demuxer_stream_type(void *params);

extern NTSTATUS wave_demuxer_check(void *params);
extern NTSTATUS wave_demuxer_create(void *params);
extern NTSTATUS wave_demuxer_destroy(void *params);
extern NTSTATUS wave_demuxer_read(void *params);
extern NTSTATUS wave_demuxer_seek(void *params);
extern NTSTATUS wave_demuxer_stream_lang(void *params);
extern NTSTATUS wave_demuxer_stream_name(void *params);
extern NTSTATUS wave_demuxer_stream_type(void *params);

extern BOOL winedmo_load_ffmpeg(VOID);

#undef UNIX_CALL
#define UNIX_CALL(func, params) (winedmo_load_ffmpeg() ? func(params) : wave_##func(params))
