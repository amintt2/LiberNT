/*
 * PROJECT:     LiberNT package manager
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     The steps of the ownership rules on the file system and the registry
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#include "arp.hpp"
#include "ownership.hpp"
#include "util.hpp"

#include <functional>

namespace lntget
{

class SystemPlaces : public Places
{
public:
    using Writer = std::function<Status(HKEY, const Owned &)>;

    explicit SystemPlaces(bool machine = false, bool wow64View = false, Writer describe = nullptr, Writer finish = nullptr) :
        machine_(machine), wow64View_(wow64View), describe_(describe), finish_(finish)
    {
    }

    unsigned long Look(const std::wstring &path, Found &found) override;
    unsigned long Remove(const Object &object, Removal &removal) override;
    unsigned long MakeFolder(const std::wstring &path, Object &made) override;
    unsigned long MakeShortcut(const std::wstring &path, const std::wstring &target, Object &made) override;
    unsigned long MakeLink(const std::wstring &path, const std::wstring &target, Object &made) override;
    unsigned long MakePathEntry(const std::wstring &directory, Object &made, bool &added) override;
    unsigned long LookKey(KeyState &state, Object &registration) override;
    unsigned long MakeKey(Object &registration) override;
    unsigned long Move(const Object &source, const std::wstring &target, std::wstring &record) override;
    unsigned long Rename(const std::wstring &path, const std::wstring &target) override;
    unsigned long Save(const Owned &owned) override;
    unsigned long Describe(const Owned &owned) override;
    unsigned long Finish(const Owned &owned) override;
    void Kept(const std::wstring &path) override;
    void Renamed(const std::wstring &path, const std::wstring &kept) override;

private:
    HKEY Root() const;
    REGSAM View() const;
    unsigned long Write(const Owned &owned, const Writer &writer);

    bool machine_;
    bool wow64View_;
    Writer describe_;
    Writer finish_;
};

/* What the handle of a new file of the work folder is */
Object StagedObject(HANDLE file, const std::wstring &path);
/* A copy for the work folder, which never replaces */
Status CopyIntoWork(const std::wstring &source, const std::wstring &target, WorkFolder &work);
/* A second name for a file of the work folder, or a copy where the file system has no such names */
Status LinkIntoWork(const std::wstring &source, const std::wstring &target, WorkFolder &work);
/* The files that this run put into the tree, as paths in it. What others put there is not part of the program. */
std::vector<std::wstring> StagedFiles(const WorkFolder &work);
/* The folders and files of the tree as parts of the program in the location */
Status PlanTree(Places &places, WorkFolder &work, const std::wstring &location, std::vector<Part> &plan, unsigned long long &bytes);

/* A new folder that this run alone uses, beside the place of the program */
Outcome OpenWorkIn(Places &places, const std::wstring &folder, WorkFolder &work);
/* Tells the user what stays */
void CloseWorkFolder(Places &places, WorkFolder &work);
Status FailedOutcome(const std::string &what, const Outcome &outcome);
/* A copy under a name that is free, from the same handle as the check of the source. It gets the name when it is complete, and never replaces. */
Status PublishFile(const std::wstring &source, const std::wstring &target, const std::string &sha256);

/* Whether this process can do what ordinary programs of the same user cannot */
bool IsAdministrator();
/* In the Windows folder, where only administrators can make one */
std::wstring ProtectedFolderPath();
/* Makes it, or refuses one that others can change */
Status MakeProtectedFolder();

Status RunPlacesSelfTests();

} // namespace lntget
