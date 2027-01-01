/*
 * PROJECT:     LiberNT PSDK
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Resource language tags
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

STDAPI GetDistanceOfClosestLanguageInList(PCWSTR pszLanguage, PCWSTR pszLanguagesList, wchar_t wchListDelimiter, double *pClosestDistance);
