/*
 * PROJECT:     LiberNT package manager
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Adds a program that comes as one file or one archive, without an installer
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#include "model.hpp"

namespace lntget
{

Status AddProgram(const std::wstring &file, const std::wstring &program);
Status RunDroppedSelfTests();

} // namespace lntget
