/*
 * PROJECT:     LiberNT package manager
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Rules for the names and sizes that an archive claims
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#include <algorithm>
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

/* Win32 takes dots and blanks at the end of a name away, NT does not, so that such a name would be two different ones */
inline bool IsPlainName(const std::wstring &name)
{
    return !name.empty() && name.back() != L'.' && name.back() != L' ' && name.find(L':') == std::wstring::npos && !IsReservedName(name);
}

/* A path below a folder, without "." in it. That of a folder ends with a backslash. */
inline bool CleanArchivePath(const std::wstring &path, std::wstring &relative)
{
    std::size_t start = 0;
    relative.clear();
    while (start < path.size())
    {
        const std::size_t end = std::min(path.find_first_of(L"\\/", start), path.size());
        const std::wstring name = path.substr(start, end - start);
        if (name != L".")
        {
            if (!IsPlainName(name))
                return false;
            relative += name;
            if (end < path.size())
                relative += L'\\';
        }
        start = end + 1;
    }
    return !relative.empty();
}

/* One name for a file or a folder, made of a text that comes from elsewhere */
inline std::wstring CleanFileName(std::wstring name)
{
    for (wchar_t &character : name)
    {
        if (character < L' ' || std::wstring(L"<>:\"/\\|?*").find(character) != std::wstring::npos)
            character = L'_';
    }
    for (std::size_t index = name.size(); index && (name[index - 1] == L'.' || name[index - 1] == L' '); --index)
        name[index - 1] = L'_';
    return IsReservedName(name) ? L"_" + name : name;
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
