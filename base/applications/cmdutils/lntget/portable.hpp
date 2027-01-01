/*
 * PROJECT:     LiberNT package manager
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Portable package installation in the WinGet layout
 * COPYRIGHT:   Copyright 2026 Ahmed Arif
 */

#pragma once

#include "arp.hpp"

namespace lntget
{

inline constexpr wchar_t AddedKeyPrefix[] = L"LntGetAdd_";

Status InstallPortable(const PackageRecord &package, const InstallerEntry &installer, const std::wstring &downloadPath,
                       bool machineScope);
Status UninstallPortable(const ArpEntry &entry);
Status RemoveRegistration(const ArpEntry &entry);
Status ReadFileRecord(HANDLE file, std::wstring &record);
Status CreateStartLink(const std::wstring &link, const std::wstring &target);
std::wstring KnownFolder(int folder);
std::wstring InstallDate();
Status SetString(HKEY key, const wchar_t *name, const std::wstring &value);
Status SetDword(HKEY key, const wchar_t *name, DWORD value);
Status SetMultiString(HKEY key, const wchar_t *name, const std::vector<std::wstring> &values);
std::string PortableProductCode(const std::string &packageId);
Status RunPortableSelfTests();

} // namespace lntget
