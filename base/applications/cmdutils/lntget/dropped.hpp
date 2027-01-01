/*
 * PROJECT:     LiberNT package manager
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Adds a program that comes as one file or one archive, without an installer
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#include "arp.hpp"

namespace lntget
{

struct ProgramTree
{
    std::vector<std::wstring> files;
    std::vector<std::wstring> folders;
    unsigned long long bytes = 0;
    std::size_t maximum = 20000;
};

Status ListTree(const std::wstring &root, const std::wstring &relative, ProgramTree &tree);
Status RecordFiles(const std::wstring &staging, const std::wstring &program, const ProgramTree &tree, ArpEntry &entry);
Status AddProgram(const std::wstring &file, const std::wstring &program);
Status RunDroppedSelfTests();

} // namespace lntget
