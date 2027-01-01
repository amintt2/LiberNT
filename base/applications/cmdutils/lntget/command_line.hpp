/*
 * PROJECT:     LiberNT package manager
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Which program a command line starts
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#include <functional>
#include <string>
#include <vector>

namespace lntget
{

/* PowerShell lies in a folder of its own in system32, which Windows finds through PATH only */
inline bool IsPowerShell(const std::wstring &name)
{
    static constexpr wchar_t PowerShell[] = L"powershell.exe";
    std::size_t index = 0;
    for (; index < name.size() && PowerShell[index]; ++index)
    {
        const wchar_t character = name[index] >= L'A' && name[index] <= L'Z' ? static_cast<wchar_t>(name[index] - L'A' + L'a') : name[index];
        if (character != PowerShell[index])
            return false;
    }
    return index == name.size() && !PowerShell[index];
}

/* CreateProcess looks for a program without a folder beside lntget and in the current folder first, where anybody can have put one.
   So such a program gets the first of these folders that has it, of which the first is system32. False if none has it, or if its path depends on the current folder. */
inline bool CompleteCommand(const std::wstring &command, const std::vector<std::wstring> &folders,
                            const std::function<bool(const std::wstring &)> &isFile, std::wstring &complete)
{
    static constexpr wchar_t Blanks[] = L" \t", Separators[] = L"\\/";
    const std::size_t start = command.find_first_not_of(Blanks);
    if (start == std::wstring::npos)
        return false;
    const bool quoted = command[start] == L'"';
    const std::size_t first = start + quoted, end = quoted ? command.find(L'"', first) : command.find_first_of(Blanks, first);
    std::wstring name = command.substr(first, end == std::wstring::npos ? end : end - first);
    const auto separator = [&name](std::size_t index) { return index < name.size() && (name[index] == L'\\' || name[index] == L'/'); };
    if ((separator(0) && separator(1)) || (name.size() > 2 && name[1] == L':' && separator(2)))
    {
        complete = command;
        return true;
    }
    if (name.empty() || name.find_first_of(Separators) != std::wstring::npos || name.find(L':') != std::wstring::npos)
        return false;
    if (name.find(L'.') == std::wstring::npos)
        name += L".exe";
    const std::vector<std::wstring> own = IsPowerShell(name) && !folders.empty() && !folders[0].empty() ?
        std::vector<std::wstring>{folders[0] + L"\\WindowsPowerShell\\v1.0"} : folders;
    for (const std::wstring &folder : own)
    {
        if (folder.empty() || !isFile(folder + L"\\" + name))
            continue;
        complete = L"\"" + folder + L"\\" + name + L"\"" + (end == std::wstring::npos ? std::wstring() : command.substr(end + quoted));
        return true;
    }
    return false;
}

} // namespace lntget
