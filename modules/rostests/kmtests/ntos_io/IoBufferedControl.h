/*
 * PROJECT:     LiberNT kernel-mode tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Requests shared by the IoBufferedControl test driver and its caller
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#pragma once

#define IO_BUFFERED_DEVICE L"Kmtest-IoBufferedControlProbe"

/* Gives the system buffer back as the driver found it */
#define IOCTL_IO_BUFFERED_ECHO CTL_CODE(FILE_DEVICE_UNKNOWN, 0x920, METHOD_BUFFERED, FILE_ANY_ACCESS)
/* Fails with STATUS_DATA_ERROR when a byte of the system buffer is not zero */
#define IOCTL_IO_BUFFERED_ZERO CTL_CODE(FILE_DEVICE_UNKNOWN, 0x921, METHOD_BUFFERED, FILE_ANY_ACCESS)
