/*
 * PROJECT:     LiberNT package manager
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Version of a signed package source, which never goes back
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#include <array>
#include <string>

namespace lntget
{

using SourceVersion = std::array<unsigned, 4>;

/* Four numbers of 16 bits, as an app package has them */
inline bool ParseSourceVersion(const std::string &text, SourceVersion &version)
{
    constexpr unsigned Maximum = 65535;
    SourceVersion parsed{};
    std::size_t index = 0, digits = 0;
    for (const char character : text)
    {
        if (character == '.')
        {
            if (!digits || ++index == parsed.size())
                return false;
            digits = 0;
            continue;
        }
        if (character < '0' || character > '9')
            return false;
        parsed[index] = parsed[index] * 10 + static_cast<unsigned>(character - '0');
        ++digits;
        if (parsed[index] > Maximum)
            return false;
    }
    if (!digits || index + 1 != parsed.size())
        return false;
    version = parsed;
    return true;
}

inline std::string SourceVersionText(const SourceVersion &version)
{
    std::string text;
    for (const unsigned part : version)
        text += (text.empty() ? "" : ".") + std::to_string(part);
    return text;
}

/* The attribute Version of the element Identity in AppxManifest.xml */
inline bool ReadManifestVersion(const std::string &manifest, SourceVersion &version)
{
    static constexpr char Blanks[] = " \t\r\n";
    std::size_t position = manifest.find("<Identity");
    if (position == std::string::npos)
        return false;
    position += sizeof("<Identity") - 1;
    for (;;)
    {
        const std::size_t name = manifest.find_first_not_of(Blanks, position);
        const std::size_t equals = manifest.find('=', position);
        if (name == position || name == std::string::npos || equals == std::string::npos || manifest.find('>', position) < equals)
            return false;
        const std::size_t quote = manifest.find_first_not_of(Blanks, equals + 1);
        if (quote == std::string::npos || (manifest[quote] != '"' && manifest[quote] != '\''))
            return false;
        const std::size_t end = manifest.find(manifest[quote], quote + 1);
        if (end == std::string::npos)
            return false;
        if (manifest.substr(name, manifest.find_last_not_of(Blanks, equals - 1) + 1 - name) == "Version")
            return ParseSourceVersion(manifest.substr(quote + 1, end - quote - 1), version);
        position = end + 1;
    }
}

} // namespace lntget
