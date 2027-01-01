/*
 * PROJECT:     LiberNT PnP manager
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The property that names the last parent of a device that is not present
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#include <devpropdef.h>

/* DEVPROP_TYPE_STRING, the instance ID of the parent. The PnP manager writes it when the device leaves the device
 * tree and deletes it when the device arrives. The key is private to LiberNT: Windows publishes none for this. */
static const DEVPROPKEY LiberntDeviceLastParentKey =
{
    { 0xf62086ec, 0xead3, 0x4cc0, { 0x86, 0x83, 0xe4, 0xb6, 0x40, 0xf6, 0x44, 0x6b } }, 2
};
