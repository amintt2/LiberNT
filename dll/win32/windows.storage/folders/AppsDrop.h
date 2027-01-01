/*
 * PROJECT:     LiberNT Windows Storage
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Programs dropped on the Applications folder
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

HRESULT AppsDropCreate(PCIDLIST_ABSOLUTE Folder, REFIID riid, LPVOID *ppvOut);
