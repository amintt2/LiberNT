/*
 * PROJECT:     LiberNT Immersive Shell API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Class of the virtual desktops
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#pragma once

/* Objects and locks of all classes */
extern LONG g_ModuleRefs;

HRESULT VirtualDesktopFactory_QueryInterface(REFIID riid, void **ppv);
