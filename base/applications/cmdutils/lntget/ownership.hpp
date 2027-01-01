/*
 * PROJECT:     LiberNT package manager
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Rules that tell the files of a program from those of the user: what is not proven to be the program's stays
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#include <algorithm>
#include <cwctype>
#include <string>
#include <vector>

namespace lntget
{

/* The record of a file without an identity: it never proves anything. The registry cannot hold an empty one in a list. */
inline constexpr wchar_t NoProof[] = L"-";

struct OwnedFiles
{
    std::wstring location;
    std::vector<std::wstring> files;
    std::vector<std::wstring> fileRecords;
    std::vector<std::wstring> folders;
    std::wstring startLink;
    std::wstring startLinkRecord;
    bool installDirectoryCreated = false;
};

enum class Found
{
    Nothing,
    File,
    Folder,
    Link,
};

/* A Win32 error, or zero, and the place where it happened */
struct Outcome
{
    unsigned long error = 0;
    std::wstring path;
    unsigned long cleanupError = 0;

    explicit operator bool() const { return error == 0; }
};

/* The file system and the registry, each step returning a Win32 error. The host tests have them in memory. */
class Places
{
public:
    virtual ~Places() = default;
    virtual unsigned long Look(const std::wstring &path, Found &found) = 0;
    /* One handle for the check and the removal. A file that the record does not prove stays, which is no error. */
    virtual unsigned long RemoveFile(const std::wstring &path, const std::wstring &record) = 0;
    /* Only an empty one */
    virtual unsigned long RemoveFolder(const std::wstring &path) = 0;
    virtual unsigned long RemoveTree(const std::wstring &path) = 0;
    /* These never replace anything; the record gets the identity that the moved file has in its new place */
    virtual unsigned long MakeFolder(const std::wstring &path) = 0;
    virtual unsigned long Move(const std::wstring &source, const std::wstring &target) = 0;
    virtual unsigned long MoveFile(const std::wstring &source, const std::wstring &target, std::wstring &record) = 0;
    virtual unsigned long MakeStartLink(const std::wstring &link, const std::wstring &target, std::wstring &record) = 0;
    virtual unsigned long MakeCommandLink(const std::wstring &link, const std::wstring &target) = 0;
    /* One handle for the check and the removal. A link that does not lead into the folder stays, which is no error. */
    virtual unsigned long RemoveCommandLink(const std::wstring &link, const std::wstring &folder) = 0;
    /* Fails if the registration exists */
    virtual unsigned long Register(const OwnedFiles &owned) = 0;
    virtual unsigned long SaveRecords(const OwnedFiles &owned) = 0;
    virtual unsigned long Unregister() = 0;
    virtual void Kept(const std::wstring &path) = 0;
    virtual void Renamed(const std::wstring &path, const std::wstring &kept) = 0;
};

inline bool IsInside(const std::wstring &path, const std::wstring &folder)
{
    if (folder.empty() || path.size() <= folder.size() + 1 || path[folder.size()] != L'\\' || path.find(L'/') != std::wstring::npos ||
        (path + L"\\").find(L"\\..\\", folder.size()) != std::wstring::npos)
        return false;
    return std::equal(folder.begin(), folder.end(), path.begin(),
                      [](wchar_t left, wchar_t right) { return std::towlower(left) == std::towlower(right); });
}

inline bool IsSamePath(const std::wstring &left, const std::wstring &right)
{
    return left.size() == right.size() && std::equal(left.begin(), left.end(), right.begin(), [](wchar_t one, wchar_t other) {
        return std::towlower(one) == std::towlower(other);
    });
}

inline bool Proves(const std::wstring &record, const std::wstring &current)
{
    return !record.empty() && record != NoProof && record == current;
}

/* The contents are "size:hash"; the identity tells two files with the same contents apart */
inline std::wstring MakeRecord(const std::wstring &contents, const std::wstring &identity)
{
    return identity.empty() ? std::wstring(NoProof) : contents + L":" + identity;
}

inline std::wstring WithIdentity(const std::wstring &record, const std::wstring &identity)
{
    const std::size_t size = record.find(L':');
    const std::size_t end = size == std::wstring::npos ? size : record.find(L':', size + 1);
    return end == std::wstring::npos ? std::wstring(NoProof) : MakeRecord(record.substr(0, end), identity);
}

/* A parent that is a link or cannot be read: what is behind it is not the program's */
inline bool IsBehindLink(Places &places, const std::wstring &path, const std::wstring &folder)
{
    for (std::size_t slash = path.find(L'\\', folder.size() + 1); slash != std::wstring::npos; slash = path.find(L'\\', slash + 1))
    {
        Found found = Found::Nothing;
        if (places.Look(path.substr(0, slash), found) || found == Found::Link)
            return true;
    }
    return false;
}

/* After an error the rest stays recorded, so that the removal can be tried again */
inline Outcome RemoveOwnedFiles(Places &places, const OwnedFiles &owned)
{
    Found found = Found::Nothing;
    Outcome outcome;
    if (owned.location.empty())
        return outcome;
    outcome = {places.Look(owned.location, found), owned.location};
    if (!outcome || found == Found::Nothing)
        return outcome;
    if (found != Found::Folder || owned.files.size() != owned.fileRecords.size())
    {
        places.Kept(owned.location);
        return outcome;
    }
    for (std::size_t index = 0; index < owned.files.size(); ++index)
    {
        const std::wstring &file = owned.files[index];
        if (!IsInside(file, owned.location) || IsBehindLink(places, file, owned.location))
        {
            places.Kept(file);
            continue;
        }
        outcome = {places.Look(file, found), file};
        if (outcome && found == Found::File)
            outcome.error = places.RemoveFile(file, owned.fileRecords[index]);
        else if (outcome && found != Found::Nothing)
            places.Kept(file);
        if (!outcome)
            return outcome;
    }
    std::vector<std::wstring> folders = owned.folders;
    std::sort(folders.begin(), folders.end(),
              [](const std::wstring &left, const std::wstring &right) { return left.size() > right.size(); });
    for (const std::wstring &folder : folders)
    {
        if (IsInside(folder, owned.location) && !IsBehindLink(places, folder, owned.location) && !places.Look(folder, found) &&
            found == Found::Folder)
            places.RemoveFolder(folder);
    }
    return Outcome();
}

/* The files, the Start menu link and the folder itself, but not the registration */
inline Outcome RemoveOwned(Places &places, const OwnedFiles &owned)
{
    Found found = Found::Nothing;
    Outcome outcome = RemoveOwnedFiles(places, owned);
    if (outcome && !owned.startLink.empty())
    {
        outcome = {places.Look(owned.startLink, found), owned.startLink};
        if (outcome && found == Found::File)
            outcome.error = places.RemoveFile(owned.startLink, owned.startLinkRecord);
        else if (outcome && found != Found::Nothing)
            places.Kept(owned.startLink);
    }
    if (outcome && owned.installDirectoryCreated && !owned.location.empty() && !places.Look(owned.location, found) &&
        found == Found::Folder)
        places.RemoveFolder(owned.location);
    return outcome;
}

/* A folder of this run alone. What is made in it is ours until it is moved away. */
struct WorkFolder
{
    std::wstring path;
    std::wstring tree;
    std::wstring link;
    std::wstring linkRecord;
    bool ownsFolder = false;
    bool ownsTree = false;
};

inline Outcome OpenWork(Places &places, const std::wstring &path, WorkFolder &work)
{
    work.path = path;
    work.tree = path + L"\\p";
    work.link = path + L"\\program.lnk";
    Outcome outcome{places.MakeFolder(path), path};
    work.ownsFolder = static_cast<bool>(outcome);
    if (outcome)
        outcome = {places.MakeFolder(work.tree), work.tree};
    work.ownsTree = static_cast<bool>(outcome);
    return outcome;
}

inline void CloseWork(Places &places, WorkFolder &work)
{
    if (work.ownsTree)
        places.RemoveTree(work.tree);
    if (!work.linkRecord.empty())
        places.RemoveFile(work.link, work.linkRecord);
    if (work.ownsFolder)
        places.RemoveFolder(work.path);
    work.ownsTree = work.ownsFolder = false;
    work.linkRecord.clear();
}

/* The records are in the registry before each step, so that a removal after a crash knows what is ours */
inline Outcome PublishNew(Places &places, OwnedFiles &owned, WorkFolder &work)
{
    Outcome outcome{places.Register(owned), owned.location};
    if (!outcome)
        return outcome;
    outcome = {places.Move(work.tree, owned.location), owned.location};
    if (!outcome)
    {
        outcome.cleanupError = places.Unregister();
        return outcome;
    }
    work.ownsTree = false;

    outcome = {places.MakeStartLink(work.link, owned.files[0], work.linkRecord), work.link};
    if (outcome)
    {
        owned.startLinkRecord = work.linkRecord;
        outcome = {places.SaveRecords(owned), owned.startLink};
    }
    if (outcome)
        outcome = {places.MoveFile(work.link, owned.startLink, owned.startLinkRecord), owned.startLink};
    if (outcome)
    {
        const bool changed = owned.startLinkRecord != work.linkRecord;
        work.linkRecord.clear();
        if (changed)
            outcome = {places.SaveRecords(owned), owned.startLink};
    }
    if (!outcome)
    {
        outcome.cleanupError = RemoveOwned(places, owned).error;
        if (!outcome.cleanupError)
            outcome.cleanupError = places.Unregister();
    }
    return outcome;
}

/* What the user changed or added gets a free name beside the new file */
inline Outcome SetAside(Places &places, const std::wstring &path)
{
    constexpr unsigned MaximumKeptVersions = 1000;
    constexpr unsigned long NameTaken = 183; /* ERROR_ALREADY_EXISTS */
    for (unsigned number = 1; number <= MaximumKeptVersions; ++number)
    {
        const std::wstring kept = path + L".old" + (number == 1 ? std::wstring() : std::to_wstring(number));
        Found there = Found::Nothing;
        Outcome outcome{places.Look(kept, there), kept};
        if (!outcome)
            return outcome;
        if (there != Found::Nothing)
            continue;
        outcome = {places.Move(path, kept), path};
        if (outcome)
            places.Renamed(path, kept);
        return outcome;
    }
    return {NameTaken, path};
}

inline Outcome MakeFree(Places &places, const std::wstring &path)
{
    Found found = Found::Nothing;
    const Outcome outcome{places.Look(path, found), path};
    return outcome && found != Found::Nothing ? SetAside(places, path) : outcome;
}

/* The files of the new version come first in the list, and each keeps the record of the place it got */
inline Outcome PlaceFiles(Places &places, const std::vector<std::wstring> &folders, std::size_t count, const std::wstring &tree,
                          OwnedFiles &owned)
{
    for (const std::wstring &folder : folders)
    {
        Found found = Found::Nothing;
        Outcome outcome{places.Look(folder, found), folder};
        if (outcome && found == Found::Folder)
            continue;
        if (outcome && found != Found::Nothing)
            outcome = SetAside(places, folder);
        if (outcome)
            outcome = {places.MakeFolder(folder), folder};
        if (!outcome)
            return outcome;
    }
    for (std::size_t index = 0; index < count; ++index)
    {
        const std::wstring &file = owned.files[index];
        Outcome outcome = MakeFree(places, file);
        if (outcome)
            outcome = {places.MoveFile(tree + file.substr(owned.location.size()), file, owned.fileRecords[index]), file};
        if (!outcome)
            return outcome;
    }
    return Outcome();
}

inline bool Holds(const std::vector<std::wstring> &paths, const std::wstring &path)
{
    return std::any_of(paths.begin(), paths.end(), [&path](const std::wstring &other) { return IsSamePath(other, path); });
}

/*
 * Puts the files of a version in place of those of the previous one, if there is one. Until the end the registry has the records of
 * both, so that a removal after a crash or an error knows all that is ours.
 */
inline Outcome ReplaceFiles(Places &places, const OwnedFiles *previous, OwnedFiles &owned, WorkFolder &work)
{
    const std::vector<std::wstring> folders = owned.folders;
    const std::size_t count = owned.files.size();
    owned.folders.clear();
    for (const std::wstring &folder : folders)
    {
        Found found = Found::Nothing;
        const Outcome outcome{places.Look(folder, found), folder};
        if (!outcome)
            return outcome;
        if (found != Found::Folder || (previous && Holds(previous->folders, folder)))
            owned.folders.push_back(folder);
    }

    OwnedFiles both = owned;
    if (previous && previous->files.size() == previous->fileRecords.size() && IsSamePath(previous->location, owned.location))
    {
        both.files.insert(both.files.end(), previous->files.begin(), previous->files.end());
        both.fileRecords.insert(both.fileRecords.end(), previous->fileRecords.begin(), previous->fileRecords.end());
        for (const std::wstring &folder : previous->folders)
        {
            if (!Holds(both.folders, folder))
                both.folders.push_back(folder);
        }
    }
    Outcome outcome{previous ? places.SaveRecords(both) : places.Register(both), owned.location};
    if (!outcome)
        return outcome;
    if (previous)
        outcome = RemoveOwnedFiles(places, *previous);
    if (outcome)
        outcome = PlaceFiles(places, folders, count, work.tree, both);
    if (outcome)
    {
        std::copy(both.fileRecords.begin(), both.fileRecords.begin() + static_cast<std::ptrdiff_t>(count), owned.fileRecords.begin());
        outcome = {places.SaveRecords(owned), owned.location};
    }
    if (outcome)
        return outcome;
    if (previous)
        outcome.cleanupError = places.SaveRecords(both);
    else
    {
        outcome.cleanupError = RemoveOwned(places, both).error;
        if (!outcome.cleanupError)
            outcome.cleanupError = places.Unregister();
    }
    return outcome;
}

/* The recorded links from a common folder into that of the program */
inline Outcome RemoveCommandLinks(Places &places, const std::vector<std::wstring> &links, const std::wstring &folder)
{
    for (const std::wstring &link : links)
    {
        Found found = Found::Nothing;
        Outcome outcome{places.Look(link, found), link};
        if (outcome && found == Found::Link)
            outcome.error = places.RemoveCommandLink(link, folder);
        else if (outcome && found != Found::Nothing)
            places.Kept(link);
        if (!outcome)
            return outcome;
    }
    return Outcome();
}

/* Only a link that is recorded and leads into the folder is replaced, anything else gets another name */
inline Outcome FreeCommandName(Places &places, const std::wstring &link, const std::vector<std::wstring> &recorded, const std::wstring &folder)
{
    const Outcome outcome = Holds(recorded, link) ? RemoveCommandLinks(places, {link}, folder) : Outcome();
    return outcome ? MakeFree(places, link) : outcome;
}

} // namespace lntget
