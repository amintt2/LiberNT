/*
 * PROJECT:     LiberNT PnP manager
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The stored value behind DEVPKEY_Device_Parent of a device that is not present
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#include <devpropdef.h>

/* DEVPROP_TYPE_STRING, the instance ID of the parent. The PnP manager writes it each time it enumerates the device, so
 * it is also known for a device that was unplugged while the computer was off. The device tree tells the parent of a
 * present device. The key is private to LiberNT: other code reads DEVPKEY_Device_Parent, which Windows documents. */
static const DEVPROPKEY LiberntDeviceLastParentKey =
{
    { 0xf62086ec, 0xead3, 0x4cc0, { 0x86, 0x83, 0xe4, 0xb6, 0x40, 0xf6, 0x44, 0x6b } }, 2
};
