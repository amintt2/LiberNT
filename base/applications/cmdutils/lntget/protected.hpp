/*
 * PROJECT:     LiberNT package manager
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Rule for a folder that only administrators can change
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#include <string>
#include <vector>

namespace lntget
{

/* Who gets which access. Only entries that allow something count, because one that denies can only take away. */
struct Grant
{
    std::wstring sid;
    unsigned long access;
};

inline bool IsAdministratorSid(const std::wstring &sid)
{
    return sid == L"S-1-5-32-544" || sid == L"S-1-5-18";
}

/* An owner may always change the permissions, so it must be an administrator too */
inline bool OnlyAdministratorsWrite(const std::wstring &owner, const std::vector<Grant> &grants)
{
    constexpr unsigned long ReadAndExecute = 0x001200A9, GenericReadAndExecute = 0xA0000000;
    if (!IsAdministratorSid(owner))
        return false;
    for (const Grant &grant : grants)
    {
        if ((grant.access & ~(ReadAndExecute | GenericReadAndExecute)) && !IsAdministratorSid(grant.sid))
            return false;
    }
    return true;
}

} // namespace lntget
