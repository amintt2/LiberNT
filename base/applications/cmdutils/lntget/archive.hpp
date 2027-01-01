/*
 * PROJECT:     LiberNT package manager
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Rules for the names and sizes that an archive claims
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#include <string>

namespace lntget
{

/* A name that opens a device in every folder, whatever its extension */
inline bool IsReservedName(const std::wstring &name)
{
    std::wstring base = name.substr(0, name.find(L'.'));
    base.erase(base.find_last_not_of(L' ') + 1);
    for (wchar_t &character : base)
    {
        if (character >= L'a' && character <= L'z')
            character = static_cast<wchar_t>(character - L'a' + L'A');
    }
    for (const wchar_t *device : {L"CON", L"PRN", L"AUX", L"NUL", L"CONIN$", L"CONOUT$"})
    {
        if (base == device)
            return true;
    }
    return base.size() == 4 && (base.compare(0, 3, L"COM") == 0 || base.compare(0, 3, L"LPT") == 0) &&
           std::wstring(L"0123456789\x00B9\x00B2\x00B3").find(base[3]) != std::wstring::npos;
}

/* The sizes come from the archive, so their sum may not fit in 64 bits */
inline bool AddWithinLimit(unsigned long long &total, unsigned long long size, unsigned long long limit)
{
    if (total > limit || size > limit - total)
        return false;
    total += size;
    return true;
}

} // namespace lntget
