/*
 * PROJECT:     LiberNT package manager
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     The steps of the ownership rules on the file system and the registry
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#include "ownership.hpp"
#include "util.hpp"

namespace lntget
{

/* The file system alone. What registers a program adds the three steps of the registry. */
class FilePlaces : public Places
{
public:
    unsigned long Look(const std::wstring &path, Found &found) override;
    unsigned long RemoveFile(const std::wstring &path, const std::wstring &record) override;
    unsigned long RemoveFolder(const std::wstring &path) override;
    unsigned long RemoveTree(const std::wstring &path) override;
    unsigned long MakeFolder(const std::wstring &path) override;
    unsigned long Move(const std::wstring &source, const std::wstring &target) override;
    unsigned long MoveFile(const std::wstring &source, const std::wstring &target, std::wstring &record) override;
    unsigned long MakeStartLink(const std::wstring &link, const std::wstring &target, std::wstring &record) override;
    unsigned long MakeCommandLink(const std::wstring &link, const std::wstring &target) override;
    unsigned long RemoveCommandLink(const std::wstring &link, const std::wstring &folder) override;
    unsigned long Register(const OwnedFiles &owned) override;
    unsigned long SaveRecords(const OwnedFiles &owned) override;
    unsigned long Unregister() override;
    void Kept(const std::wstring &path) override;
    void Renamed(const std::wstring &path, const std::wstring &kept) override;
};

/* Size, hash and identity: volume, file number and time of creation. Two files with the same contents differ in the identity. */
Status ReadFileRecord(HANDLE file, std::wstring &record);
Status WriteRecords(HKEY key, const OwnedFiles &owned);

/* A name in the folder that this run alone uses */
std::wstring WorkPath(const std::wstring &folder);

} // namespace lntget
