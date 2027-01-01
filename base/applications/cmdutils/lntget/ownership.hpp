/*
 * PROJECT:     LiberNT package manager
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     One rule for all that a program has: only what lntget made, recorded and finds unchanged is ever removed
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#include <algorithm>
#include <cwctype>
#include <string>
#include <vector>

namespace lntget
{

/* The record of something without an identity: it never proves anything */
inline constexpr wchar_t NoProof[] = L"-";
inline constexpr wchar_t AddedRecord[] = L"added";
inline constexpr unsigned long NameTaken = 183; /* ERROR_ALREADY_EXISTS */

enum class Kind
{
    File,
    Folder,
    Link,
    PathEntry,
    Registration,
    Staged, /* A file of the work folder, whose contents do not count */
};

/* What lntget made, and how to recognize it */
struct Object
{
    Kind kind = Kind::File;
    std::wstring path;
    std::wstring record;
};

struct Owned
{
    std::wstring location;
    /* Folders of many programs. Only what lies directly in them counts. */
    std::vector<std::wstring> shared;
    std::vector<Object> objects;
    Object registration{Kind::Registration, std::wstring(), std::wstring()};
};

enum class Found
{
    Nothing,
    File,
    Folder,
    Link,
};

enum class Removal
{
    Removed,
    Absent,
    NotOurs,
    NotEmpty,
};

enum class KeyState
{
    Absent,
    Unfinished, /* Made by lntget, which was stopped before the program got any file */
    Other,
};

/* A Win32 error, or zero, and the place where it happened */
struct Outcome
{
    unsigned long error = 0;
    std::wstring path;
    unsigned long cleanupError = 0;
    std::wstring cleanupPath;

    explicit operator bool() const { return error == 0; }
};

/* The file system and the registry, each step returning a Win32 error. The host tests have them in memory. */
class Places
{
public:
    virtual ~Places() = default;
    virtual unsigned long Look(const std::wstring &path, Found &found) = 0;

    /* The only step that deletes. It compares the record and deletes through one handle. */
    virtual unsigned long Remove(const Object &object, Removal &removal) = 0;

    /* Each of these makes something new, never replaces, and returns the record of what it made */
    virtual unsigned long MakeFolder(const std::wstring &path, Object &made) = 0;
    virtual unsigned long MakeShortcut(const std::wstring &path, const std::wstring &target, Object &made) = 0;
    virtual unsigned long MakeLink(const std::wstring &path, const std::wstring &target, Object &made) = 0;
    /* A directory that is in the variable already is not ours */
    virtual unsigned long MakePathEntry(const std::wstring &directory, Object &made, bool &added) = 0;
    virtual unsigned long LookKey(KeyState &state, Object &registration) = 0;
    virtual unsigned long MakeKey(Object &registration) = 0;

    /* Moves the recorded object and no other, without replacing. The record gets the identity of the new place. */
    virtual unsigned long Move(const Object &source, const std::wstring &target, std::wstring &record) = 0;
    /* For what is not ours: it only gets another name */
    virtual unsigned long Rename(const std::wstring &path, const std::wstring &target) = 0;

    /* All records at once */
    virtual unsigned long Save(const Owned &owned) = 0;
    /* The rest of the registration. The name comes last, and only with it the program is in the list. */
    virtual unsigned long Describe(const Owned &owned) = 0;
    /* What tells that this version is complete */
    virtual unsigned long Finish(const Owned &owned) = 0;

    virtual void Kept(const std::wstring &path) = 0;
    virtual void Renamed(const std::wstring &path, const std::wstring &kept) = 0;
};

inline bool IsSamePath(const std::wstring &left, const std::wstring &right)
{
    return left.size() == right.size() && std::equal(left.begin(), left.end(), right.begin(), [](wchar_t one, wchar_t other) {
        return std::towlower(one) == std::towlower(other);
    });
}

inline bool IsInside(const std::wstring &path, const std::wstring &folder)
{
    return !folder.empty() && path.size() > folder.size() + 1 && path[folder.size()] == L'\\' && path.find(L'/') == std::wstring::npos &&
           (path + L"\\").find(L"\\..\\", folder.size()) == std::wstring::npos && IsSamePath(path.substr(0, folder.size()), folder);
}

inline bool IsDirectlyIn(const std::wstring &path, const std::wstring &folder)
{
    return IsInside(path, folder) && path.find(L'\\', folder.size() + 1) == std::wstring::npos;
}

inline bool Holds(const std::vector<std::wstring> &paths, const std::wstring &path)
{
    return std::any_of(paths.begin(), paths.end(), [&path](const std::wstring &other) { return IsSamePath(other, path); });
}

inline bool Proves(const std::wstring &record, const std::wstring &current)
{
    return !record.empty() && record != NoProof && record == current;
}

/* The identity is "volume:number:created". What comes before it differs by kind, for a file it is "size:hash". */
inline std::wstring MakeRecord(const std::wstring &contents, const std::wstring &identity)
{
    return identity.empty() ? std::wstring(NoProof) : contents + L":" + identity;
}

inline std::size_t IdentityStart(const std::wstring &record)
{
    std::size_t colon = record.size();
    for (int part = 0; part < 3; ++part)
    {
        colon = colon ? record.rfind(L':', colon - 1) : std::wstring::npos;
        if (colon == std::wstring::npos)
            return colon;
    }
    return colon;
}

inline bool HasIdentity(const std::wstring &record, const std::wstring &identity)
{
    const std::size_t start = IdentityStart(record);
    return identity.empty() ? record == NoProof : start != std::wstring::npos && record.compare(start + 1, std::wstring::npos, identity) == 0;
}

inline std::wstring WithIdentity(const std::wstring &record, const std::wstring &identity)
{
    const std::size_t start = IdentityStart(record);
    return start == std::wstring::npos ? std::wstring(NoProof) : MakeRecord(record.substr(0, start), identity);
}

/* One line for each object, so that the registry gets all of them in one write */
inline std::wstring EncodeObject(const Object &object)
{
    const wchar_t *const letter = object.kind == Kind::File ? L"F|" : object.kind == Kind::Folder ? L"D|" : object.kind == Kind::Link ? L"L|" : L"P|";
    return letter + object.record + L"|" + object.path;
}

inline bool DecodeObject(const std::wstring &line, Object &object)
{
    const std::size_t end = line.rfind(L'|');
    if (line.size() < 2 || line[1] != L'|' || end < 2 || end == std::wstring::npos || end + 1 == line.size())
        return false;
    switch (line[0])
    {
        case L'F': object.kind = Kind::File; break;
        case L'D': object.kind = Kind::Folder; break;
        case L'L': object.kind = Kind::Link; break;
        case L'P': object.kind = Kind::PathEntry; break;
        default: return false;
    }
    object.record = line.substr(2, end - 2);
    object.path = line.substr(end + 1);
    return true;
}

/* Everything else in the variable stays as it is, character by character */
inline bool AddToPathText(std::wstring &text, const std::wstring &directory)
{
    const auto trimmed = [](std::wstring entry) {
        while (entry.size() > 3 && (entry.back() == L'\\' || entry.back() == L'/'))
            entry.pop_back();
        return entry;
    };
    for (std::size_t start = 0, end = 0; end != std::wstring::npos; start = end + 1)
    {
        end = text.find(L';', start);
        if (IsSamePath(trimmed(text.substr(start, end == std::wstring::npos ? end : end - start)), trimmed(directory)))
            return false;
    }
    if (!text.empty() && text.back() != L';')
        text.push_back(L';');
    text += directory;
    return true;
}

/* Only the very text that was added, and only once: a second one is not ours */
inline bool CutFromPathText(std::wstring &text, const std::wstring &directory)
{
    const std::size_t start = (L";" + text + L";").rfind(L";" + directory + L";");
    if (directory.empty() || start == std::wstring::npos)
        return false;
    if (start)
        text.erase(start - 1, directory.size() + 1);
    else
        text.erase(0, directory.size() + 1);
    return true;
}

/* Removed means that the way to the object is free. What lies behind a link or outside the places of the program is not ours. */
inline Outcome CheckWay(Places &places, const Owned &owned, const Object &object, Removal &state)
{
    state = Removal::Removed;
    if (object.kind == Kind::PathEntry || object.kind == Kind::Registration)
        return Outcome();
    if (object.kind != Kind::Folder && std::any_of(owned.shared.begin(), owned.shared.end(), [&object](const std::wstring &folder) {
            return IsDirectlyIn(object.path, folder);
        }))
        return Outcome();
    if (object.kind == Kind::Folder && IsSamePath(object.path, owned.location))
        return Outcome();
    if (!IsInside(object.path, owned.location))
    {
        state = Removal::NotOurs;
        return Outcome();
    }
    for (std::size_t slash = owned.location.size(); slash != std::wstring::npos; slash = object.path.find(L'\\', slash + 1))
    {
        Found found = Found::Nothing;
        const std::wstring parent = object.path.substr(0, slash);
        const Outcome outcome{places.Look(parent, found), parent, 0, std::wstring()};
        if (!outcome)
            return outcome;
        if (found != Found::Folder)
        {
            state = found == Found::Nothing ? Removal::Absent : Removal::NotOurs;
            return outcome;
        }
    }
    return Outcome();
}

/* The one rule: what lntget made and recorded, and what is still the same, may go. All else stays. */
inline Outcome RemoveObject(Places &places, const Owned &owned, const Object &object, Removal &removal)
{
    Outcome outcome = CheckWay(places, owned, object, removal);
    if (outcome && removal == Removal::Removed)
        outcome = {places.Remove(object, removal), object.path, 0, std::wstring()};
    return outcome;
}

/* After an error the rest stays recorded, so that the removal can be tried again. Left are folders of ours that are not empty. */
inline Outcome RemoveObjects(Places &places, const Owned &owned, std::vector<Object> *left = nullptr)
{
    const auto rank = [](const Object &object) { return object.kind == Kind::Folder ? 1 : object.kind == Kind::PathEntry ? 2 : 0; };
    std::vector<Object> objects = owned.objects;
    std::vector<std::wstring> kept;
    std::stable_sort(objects.begin(), objects.end(), [&rank](const Object &one, const Object &other) {
        return rank(one) != rank(other) ? rank(one) < rank(other) : rank(one) == 1 && one.path.size() > other.path.size();
    });
    Outcome outcome;
    for (const Object &object : objects)
    {
        Removal removal = Removal::Removed;
        outcome = RemoveObject(places, owned, object, removal);
        if (!outcome)
            break;
        if (removal == Removal::NotEmpty && left)
            left->push_back(object);
        if (removal == Removal::NotEmpty || removal == Removal::NotOurs)
            kept.push_back(object.path);
    }
    for (const std::wstring &path : kept)
    {
        Found found = Found::Nothing;
        if (places.Look(path, found) || found != Found::Nothing)
            places.Kept(path);
    }
    return outcome;
}

/* The registration goes last, and only if nothing failed before */
inline Outcome Uninstall(Places &places, const Owned &owned)
{
    Removal removal = Removal::Removed;
    Outcome outcome = RemoveObjects(places, owned);
    if (outcome)
        outcome = RemoveObject(places, owned, owned.registration, removal);
    if (outcome && removal == Removal::NotOurs)
        outcome = {NameTaken, owned.registration.path, 0, std::wstring()};
    return outcome;
}

inline void Undo(Places &places, const Owned &owned, Outcome &outcome)
{
    const Outcome undone = Uninstall(places, owned);
    outcome.cleanupError = undone.error;
    outcome.cleanupPath = undone.path;
}

/* A folder of this run alone. All that is made in it is recorded at once and goes the same way as all else. */
struct WorkFolder
{
    Owned owned;
    std::wstring tree;
    std::wstring parts;
    unsigned count = 0;
};

inline Outcome OpenWork(Places &places, const std::wstring &path, WorkFolder &work)
{
    work.owned.location = path;
    work.tree = path + L"\\p";
    work.parts = path + L"\\n";
    for (const std::wstring &folder : {path, work.tree, work.parts})
    {
        Object made;
        const Outcome outcome{places.MakeFolder(folder, made), folder, 0, std::wstring()};
        if (!outcome)
            return outcome;
        work.owned.objects.push_back(made);
    }
    return Outcome();
}

inline Outcome CloseWork(Places &places, WorkFolder &work)
{
    const Outcome outcome = RemoveObjects(places, work.owned);
    work.owned.objects.clear();
    return outcome;
}

/* Something that is ready in the work folder, and the object that it becomes */
struct Part
{
    Object source;
    Object object;
};

inline std::wstring NextPart(WorkFolder &work)
{
    return work.parts + L"\\" + std::to_wstring(work.count++);
}

inline void AddPart(WorkFolder &work, const Object &made, const std::wstring &path, std::vector<Part> &plan)
{
    work.owned.objects.push_back(made);
    plan.push_back({made, {made.kind, path, made.record}});
}

/* Folders come before what lies in them */
inline Outcome AddFolderPart(Places &places, WorkFolder &work, const std::wstring &path, std::vector<Part> &plan)
{
    Object made;
    const Outcome outcome{places.MakeFolder(NextPart(work), made), path, 0, std::wstring()};
    if (outcome)
        AddPart(work, made, path, plan);
    return outcome;
}

inline Outcome AddLinkPart(Places &places, WorkFolder &work, const std::wstring &path, const std::wstring &target, std::vector<Part> &plan)
{
    Object made;
    const Outcome outcome{places.MakeLink(NextPart(work), target, made), path, 0, std::wstring()};
    if (outcome)
        AddPart(work, made, path, plan);
    return outcome;
}

/* A free name for what is there, or none if nothing is there */
inline Outcome FindFreeName(Places &places, const std::wstring &path, std::wstring &kept)
{
    constexpr unsigned MaximumKeptVersions = 1000;
    Found found = Found::Nothing;
    Outcome outcome{places.Look(path, found), path, 0, std::wstring()};
    kept.clear();
    if (!outcome || found == Found::Nothing)
        return outcome;
    for (unsigned number = 1; number <= MaximumKeptVersions; ++number)
    {
        const std::wstring name = path + L".old" + (number == 1 ? std::wstring() : std::to_wstring(number));
        outcome = {places.Look(name, found), name, 0, std::wstring()};
        if (!outcome)
            return outcome;
        if (found != Found::Nothing)
            continue;
        kept = name;
        return outcome;
    }
    return {NameTaken, path, 0, std::wstring()};
}

/* What is there and not ours gets a free name beside the new file */
inline Outcome MakeFree(Places &places, const std::wstring &path)
{
    std::wstring kept;
    Outcome outcome = FindFreeName(places, path, kept);
    if (!outcome || kept.empty())
        return outcome;
    outcome = {places.Rename(path, kept), path, 0, std::wstring()};
    if (outcome)
        places.Renamed(path, kept);
    return outcome;
}

/* The folder of a program is never a link or a file, and that of a new program is not there yet */
inline bool IsRootTaken(Found found, bool newFolder)
{
    return found == Found::File || found == Found::Link || (newFolder && found == Found::Folder);
}

/* All that can refuse the program is asked before the first change, so that a refusal leaves everything as it was */
inline Outcome CheckInstall(Places &places, const Owned *previous, const Owned &owned, const std::vector<Part> &plan, bool newFolder)
{
    Outcome outcome;
    for (const std::wstring &root : {owned.location, previous ? previous->location : owned.location})
    {
        Found found = Found::Nothing;
        outcome = {places.Look(root, found), root, 0, std::wstring()};
        if (outcome && IsRootTaken(found, newFolder))
            outcome.error = NameTaken;
        if (!outcome)
            return outcome;
    }
    if (!previous)
    {
        KeyState state = KeyState::Other;
        Object registration = owned.registration;
        outcome = {places.LookKey(state, registration), registration.path, 0, std::wstring()};
        if (outcome && state == KeyState::Other)
            outcome.error = NameTaken;
    }
    for (std::size_t index = 0; outcome && index < plan.size(); ++index)
    {
        const Object &object = plan[index].object;
        std::wstring kept;
        const bool ours = previous && std::any_of(previous->objects.begin(), previous->objects.end(),
                                                  [&object](const Object &old) { return IsSamePath(old.path, object.path); });
        if (object.kind != Kind::Folder && !ours)
            outcome = FindFreeName(places, object.path, kept);
    }
    return outcome;
}

/* A registration that lntget began and did not finish belongs to no program yet */
inline Outcome Register(Places &places, Owned &owned)
{
    KeyState state = KeyState::Other;
    const std::wstring &path = owned.registration.path;
    Outcome outcome{places.LookKey(state, owned.registration), path, 0, std::wstring()};
    if (outcome && state == KeyState::Other)
        outcome.error = NameTaken;
    if (outcome && state == KeyState::Absent)
        outcome.error = places.MakeKey(owned.registration);
    if (!outcome)
        return outcome;
    outcome.error = places.Save(owned);
    if (outcome)
        outcome.error = places.Describe(owned);
    if (!outcome)
    {
        Removal removal = Removal::Removed;
        const Outcome undone = RemoveObject(places, owned, owned.registration, removal);
        outcome.cleanupError = undone.error;
        outcome.cleanupPath = undone.path;
    }
    return outcome;
}

/* A user may have made the folder of a package, but a program that is added needs a new one */
inline Outcome PlacePart(Places &places, const Owned &owned, const Part &part, bool newFolder, Object &object, bool &placed)
{
    Found found = Found::Nothing;
    const bool root = IsSamePath(object.path, owned.location);
    placed = false;
    if (object.kind == Kind::Folder)
    {
        Outcome outcome{places.Look(object.path, found), object.path, 0, std::wstring()};
        if (outcome && root && IsRootTaken(found, newFolder))
            outcome.error = NameTaken;
        if (!outcome || found == Found::Folder)
            return outcome;
    }
    if (!root)
    {
        const Outcome outcome = MakeFree(places, object.path);
        if (!outcome)
            return outcome;
    }
    const Outcome outcome{places.Move(part.source, object.path, object.record), object.path, 0, std::wstring()};
    placed = static_cast<bool>(outcome);
    return outcome;
}

/*
 * Puts the parts in place of those of the previous version, if there is one. Before the first step the registry has the records of
 * both, so that a removal after a crash or an error knows all that is ours. Everything that fails here is undone or stays recorded.
 */
inline Outcome Install(Places &places, const Owned *previous, Owned &owned, const std::vector<Part> &plan, bool newFolder)
{
    std::vector<Object> planned, kept;
    Owned old;
    Outcome outcome = CheckInstall(places, previous, owned, plan, newFolder);
    if (!outcome)
        return outcome;
    for (const Part &part : plan)
        planned.push_back(part.object);
    owned.objects = planned;
    if (previous)
    {
        owned.registration = previous->registration;
        owned.objects.insert(owned.objects.end(), previous->objects.begin(), previous->objects.end());
        old = *previous;
        old.objects.clear();
        for (const Object &object : previous->objects)
            (object.kind == Kind::PathEntry || (object.kind == Kind::File && !IsInside(object.path, previous->location)) ? kept : old.objects)
                .push_back(object);
    }
    outcome = previous ? Outcome{places.Save(owned), owned.registration.path, 0, std::wstring()} : Register(places, owned);
    if (!outcome)
        return outcome;

    if (previous)
        outcome = RemoveObjects(places, old, &kept);
    if (outcome)
    {
        std::vector<Object> placed;
        for (std::size_t index = 0; outcome && index < plan.size(); ++index)
        {
            bool done = false;
            outcome = PlacePart(places, owned, plan[index], newFolder, planned[index], done);
            if (done)
                placed.push_back(planned[index]);
        }
        owned.objects = outcome ? placed : planned;
        owned.objects.insert(owned.objects.end(), kept.begin(), kept.end());
    }
    if (outcome)
        outcome = {places.Save(owned), owned.registration.path, 0, std::wstring()};
    if (outcome)
        return outcome;
    if (previous)
    {
        outcome.cleanupError = places.Save(owned);
        outcome.cleanupPath = owned.registration.path;
    }
    else
        Undo(places, owned, outcome);
    return outcome;
}

/* The link is recorded before it gets its name in the Start menu */
inline Outcome AddShortcut(Places &places, Owned &owned, WorkFolder &work, const std::wstring &target, const std::wstring &path)
{
    Object made;
    Outcome outcome{places.MakeShortcut(NextPart(work) + L".lnk", target, made), path, 0, std::wstring()};
    if (outcome)
    {
        work.owned.objects.push_back(made);
        owned.objects.push_back({made.kind, path, made.record});
        outcome.error = places.Save(owned);
    }
    if (outcome)
        outcome.error = places.Move(made, path, owned.objects.back().record);
    if (outcome && owned.objects.back().record != made.record)
        outcome.error = places.Save(owned);
    return outcome;
}

/* Only a directory that was not in the variable before is recorded, and that after it was added */
inline Outcome SetPathEntries(Places &places, Owned &owned, const std::vector<std::wstring> &directories)
{
    const auto recorded = [&owned](const std::wstring &directory) {
        return std::any_of(owned.objects.begin(), owned.objects.end(), [&directory](const Object &object) {
            return object.kind == Kind::PathEntry && IsSamePath(object.path, directory);
        });
    };
    for (std::size_t index = owned.objects.size(); index--;)
    {
        const Object object = owned.objects[index];
        Removal removal = Removal::Removed;
        if (object.kind != Kind::PathEntry || Holds(directories, object.path))
            continue;
        const Outcome outcome = RemoveObject(places, owned, object, removal);
        if (!outcome)
            return outcome;
        owned.objects.erase(owned.objects.begin() + static_cast<std::ptrdiff_t>(index));
    }
    for (const std::wstring &directory : directories)
    {
        Object made;
        bool added = false;
        Outcome outcome{places.MakePathEntry(directory, made, added), directory, 0, std::wstring()};
        if (!outcome)
            return outcome;
        if (!added || recorded(directory))
            continue;
        owned.objects.push_back(made);
        outcome.error = places.Save(owned);
        if (!outcome)
        {
            Removal removal = Removal::Removed;
            const Outcome undone = RemoveObject(places, owned, made, removal);
            outcome.cleanupError = undone.error;
            outcome.cleanupPath = undone.path;
            if (undone)
                owned.objects.pop_back();
            return outcome;
        }
    }
    return {places.Save(owned), owned.registration.path, 0, std::wstring()};
}

/* A program that the user adds: a new folder, and a link in the Start menu if there is something to start */
inline Outcome PublishProgram(Places &places, Owned &owned, WorkFolder &work, const std::vector<Part> &plan, const std::wstring &target,
                              const std::wstring &shortcut)
{
    Outcome outcome = Install(places, nullptr, owned, plan, true);
    if (!outcome || shortcut.empty())
        return outcome;
    outcome = AddShortcut(places, owned, work, target, shortcut);
    if (!outcome)
        Undo(places, owned, outcome);
    return outcome;
}

/* A package, whose previous version is known or not. A failed upgrade is not undone: it can be tried again, or removed. */
inline Outcome InstallPackage(Places &places, const Owned *previous, Owned &owned, const std::vector<Part> &plan,
                              const std::vector<std::wstring> &pathEntries)
{
    Outcome outcome = Install(places, previous, owned, plan, false);
    if (!outcome)
        return outcome;
    outcome = SetPathEntries(places, owned, pathEntries);
    if (outcome)
        outcome = {places.Finish(owned), owned.registration.path, 0, std::wstring()};
    if (!outcome && !previous)
        Undo(places, owned, outcome);
    return outcome;
}

} // namespace lntget
