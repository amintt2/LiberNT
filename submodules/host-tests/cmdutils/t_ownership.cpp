/*
 * PROJECT:     LiberNT Host Tests
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Tests that lntget never removes or replaces what is not proven to be its own, also after a crash at any step
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <cstdio>
#include <functional>
#include <map>
#include "base/applications/cmdutils/lntget/ownership.hpp"

using namespace lntget;

static int g_Failures;

#define CHECK(Condition) \
    do { if (!(Condition)) { std::printf("%s:%d: %ls: %s\n", __FILE__, __LINE__, g_Case.c_str(), #Condition); g_Failures++; } } while (0)

static std::wstring g_Case;
static const std::wstring Programs = L"C:\\P", Location = L"C:\\P\\App", Menu = L"C:\\M", Link = L"C:\\M\\App.lnk", Work = L"C:\\P\\.work";
constexpr unsigned long NotFound = 2, Denied = 5, InUse = 32, Exists = 183, NotEmpty = 145;

struct Crash
{
};

struct Node
{
    Found kind;
    std::wstring contents;
    unsigned id;
    bool user;
};

class Memory : public Places
{
public:
    std::map<std::wstring, Node> nodes;
    std::vector<std::wstring> kept;
    OwnedFiles saved;
    bool registered = false;
    bool identities = true;
    bool renameChangesIdentity = false;
    std::wstring locked, unreadable, unsavable;
    unsigned steps = 0, crashAt = 0, hookAt = 0, next = 1;
    std::function<void()> hook;

    Memory()
    {
        Put(L"C:", Found::Folder);
        Put(Programs, Found::Folder);
        Put(Menu, Found::Folder);
    }
    void Put(const std::wstring &path, Found kind, const std::wstring &contents = L"", bool user = false)
    {
        nodes[path] = {kind, contents, next++, user};
    }
    void User(const std::wstring &path, Found kind, const std::wstring &contents = L"")
    {
        Drop(path);
        Put(path, kind, contents, true);
    }
    void Drop(const std::wstring &path)
    {
        for (auto node = nodes.begin(); node != nodes.end();)
            node = node->first == path || node->first.compare(0, path.size() + 1, path + L"\\") == 0 ? nodes.erase(node) : std::next(node);
    }
    bool Has(const std::wstring &path) const { return nodes.count(path) != 0; }
    bool IsUser(const std::wstring &path) const { return Has(path) && nodes.at(path).user; }
    std::wstring Record(const std::wstring &path) const
    {
        const Node &node = nodes.at(path);
        return MakeRecord(std::to_wstring(node.contents.size()) + L":" + node.contents, identities ? std::to_wstring(node.id) : L"");
    }
    std::vector<unsigned> UserIds() const
    {
        std::vector<unsigned> ids;
        for (const auto &node : nodes)
        {
            if (node.second.user)
                ids.push_back(node.second.id);
        }
        std::sort(ids.begin(), ids.end());
        return ids;
    }

    unsigned long Look(const std::wstring &path, Found &found) override
    {
        const auto node = nodes.find(path);
        found = node == nodes.end() ? Found::Nothing : node->second.kind;
        return !unreadable.empty() && path == unreadable ? Denied : 0;
    }
    unsigned long RemoveFile(const std::wstring &path, const std::wstring &record) override
    {
        Step();
        if (path == locked)
            return InUse;
        if (!Has(path) || nodes[path].kind != Found::File)
            return 0;
        if (Proves(record, Record(path)))
            nodes.erase(path);
        else
            Kept(path);
        return 0;
    }
    unsigned long RemoveFolder(const std::wstring &path) override
    {
        Step();
        if (!Has(path) || nodes[path].kind != Found::Folder)
            return NotFound;
        if (!IsEmpty(path))
            return NotEmpty;
        nodes.erase(path);
        return 0;
    }
    unsigned long RemoveTree(const std::wstring &path) override
    {
        Step();
        Drop(path);
        return 0;
    }
    unsigned long MakeFolder(const std::wstring &path) override
    {
        Step();
        if (Has(path))
            return Exists;
        Put(path, Found::Folder);
        return 0;
    }
    unsigned long Move(const std::wstring &source, const std::wstring &target) override
    {
        Step();
        if (!Has(source))
            return NotFound;
        if (Has(target))
            return Exists;
        std::map<std::wstring, Node> moved;
        for (const auto &node : nodes)
        {
            if (node.first == source || node.first.compare(0, source.size() + 1, source + L"\\") == 0)
                moved[target + node.first.substr(source.size())] = node.second;
        }
        Drop(source);
        nodes.insert(moved.begin(), moved.end());
        return 0;
    }
    unsigned long MoveFile(const std::wstring &source, const std::wstring &target, std::wstring &record) override
    {
        const unsigned long error = Move(source, target);
        if (error)
            return error;
        if (renameChangesIdentity)
            nodes[target].id = next++;
        record = WithIdentity(record, identities ? std::to_wstring(nodes[target].id) : L"");
        return 0;
    }
    unsigned long MakeStartLink(const std::wstring &link, const std::wstring &target, std::wstring &record) override
    {
        Step();
        if (Has(link) || !Has(link.substr(0, link.rfind(L'\\'))))
            return Exists;
        Put(link, Found::File, L"to " + target.substr(2));
        record = Record(link);
        return 0;
    }
    unsigned long MakeCommandLink(const std::wstring &link, const std::wstring &target) override
    {
        Step();
        if (Has(link))
            return Exists;
        Put(link, Found::Link, target);
        return 0;
    }
    unsigned long RemoveCommandLink(const std::wstring &link, const std::wstring &folder) override
    {
        Step();
        if (link == locked)
            return InUse;
        if (Has(link) && nodes[link].kind == Found::Link && IsInside(nodes[link].contents, folder))
            nodes.erase(link);
        else
            Kept(link);
        return 0;
    }
    unsigned long Register(const OwnedFiles &owned) override
    {
        Step();
        if (registered)
            return Exists;
        registered = true;
        saved = owned;
        return 0;
    }
    unsigned long SaveRecords(const OwnedFiles &owned) override
    {
        Step();
        if (unsavable == L"all")
            return Denied;
        saved = owned;
        return 0;
    }
    unsigned long Unregister() override
    {
        Step();
        registered = false;
        return 0;
    }
    void Kept(const std::wstring &path) override { kept.push_back(path); }
    void Renamed(const std::wstring &path, const std::wstring &) override { kept.push_back(path); }

    bool IsEmpty(const std::wstring &path) const
    {
        const auto node = nodes.lower_bound(path + L"\\");
        return node == nodes.end() || node->first.compare(0, path.size() + 1, path + L"\\") != 0;
    }

private:
    void Step()
    {
        ++steps;
        if (steps == hookAt)
            hook();
        if (steps == crashAt)
            throw Crash();
    }
};

static std::wstring
At(const wchar_t *name)
{
    return Location + L"\\" + name;
}

/* A version with the files a.exe, b.txt and sub\c.txt */
static OwnedFiles
Stage(Memory &memory, const WorkFolder &work, const std::wstring &contents)
{
    OwnedFiles owned;
    owned.location = Location;
    owned.installDirectoryCreated = true;
    memory.Put(work.tree + L"\\sub", Found::Folder);
    owned.folders.push_back(At(L"sub"));
    for (const wchar_t *name : {L"a.exe", L"b.txt", L"sub\\c.txt"})
    {
        memory.Put(work.tree + L"\\" + name, Found::File, contents);
        owned.files.push_back(At(name));
        owned.fileRecords.push_back(memory.Record(work.tree + L"\\" + name));
    }
    return owned;
}

static Outcome
Add(Memory &memory)
{
    WorkFolder work;
    Outcome outcome = OpenWork(memory, Work, work);
    if (outcome)
    {
        OwnedFiles owned = Stage(memory, work, L"one");
        owned.startLink = Link;
        outcome = PublishNew(memory, owned, work);
    }
    CloseWork(memory, work);
    return outcome;
}

static Outcome
Remove(Memory &memory)
{
    const Outcome outcome = RemoveOwned(memory, memory.saved);
    if (outcome)
        memory.Unregister();
    return outcome;
}

static bool
IsClean(const Memory &memory)
{
    return memory.nodes.size() == 3 && !memory.registered;
}

static void
TestPaths(void)
{
    g_Case = L"paths";
    CHECK(IsInside(L"C:\\P\\App\\a", Location) && IsInside(L"c:\\p\\APP\\a\\b", Location) && IsInside(L"C:\\P\\App\\..x", Location));
    CHECK(!IsInside(Location, Location) && !IsInside(L"C:\\P\\App\\", Location) && !IsInside(L"C:\\P\\App2\\a", Location));
    CHECK(!IsInside(L"C:\\P\\App\\..\\x", Location) && !IsInside(L"C:\\P\\App\\a\\..", Location) && !IsInside(L"C:\\P\\App\\a/b", Location));
    CHECK(!IsInside(L"C:\\a", L""));
    CHECK(Proves(L"1:a:7", L"1:a:7") && !Proves(L"1:a:7", L"1:a:8") && !Proves(L"1:a", L"1:a:7") && !Proves(L"", L"") &&
          !Proves(NoProof, NoProof));
    CHECK(WithIdentity(L"1:a:7", L"8") == L"1:a:8" && WithIdentity(L"1:a:7", L"") == NoProof && WithIdentity(NoProof, L"8") == NoProof);
}

/* Each row: what the user did to the added program, and what stays after the removal */
struct Row
{
    const wchar_t *name;
    std::function<void(Memory &)> change;
    std::vector<std::wstring> stays;
};

static const std::vector<Row> Rows = {
    {L"1 nothing", [](Memory &memory) { memory.Drop(At(L"b.txt")); }, {}},
    {L"2 unchanged", [](Memory &) {}, {}},
    {L"3 edited", [](Memory &memory) { memory.nodes[At(L"b.txt")].contents = L"own"; memory.nodes[At(L"b.txt")].user = true; }, {At(L"b.txt")}},
    {L"4 same contents", [](Memory &memory) { memory.User(At(L"b.txt"), Found::File, L"one"); }, {At(L"b.txt")}},
    {L"5 other contents", [](Memory &memory) { memory.User(At(L"b.txt"), Found::File, L"own"); }, {At(L"b.txt")}},
    {L"6 folder for file", [](Memory &memory) { memory.User(At(L"b.txt"), Found::Folder); memory.User(At(L"b.txt\\mine"), Found::File); },
     {At(L"b.txt"), At(L"b.txt\\mine")}},
    {L"7 link for file", [](Memory &memory) { memory.User(At(L"b.txt"), Found::Link); }, {At(L"b.txt")}},
    {L"7 link for folder", [](Memory &memory) { memory.User(At(L"sub"), Found::Link); memory.User(At(L"sub\\c.txt"), Found::File, L"one"); },
     {At(L"sub"), At(L"sub\\c.txt")}},
    {L"7 folder moved behind a link", [](Memory &memory) { memory.nodes[At(L"sub")] = {Found::Link, L"", memory.next++, true};
                                                        memory.nodes[At(L"sub\\c.txt")].user = true; },
     {At(L"sub"), At(L"sub\\c.txt")}},
    {L"8 user file", [](Memory &memory) { memory.User(At(L"sub\\mine"), Found::File); }, {At(L"sub\\mine"), At(L"sub"), Location}},
    {L"9 user folder", [](Memory &memory) { memory.User(At(L"own"), Found::Folder); }, {At(L"own")}},
    {L"12 link with arguments", [](Memory &memory) { memory.nodes[Link].contents += L" /x"; memory.nodes[Link].user = true; }, {Link}},
    {L"13 link replaced", [](Memory &memory) { memory.User(Link, Found::File, L"to " + At(L"a.exe").substr(2)); }, {Link}},
    {L"13 folder for link", [](Memory &memory) { memory.User(Link, Found::Folder); }, {Link}},
    {L"17 no records", [](Memory &memory) { memory.saved.fileRecords.clear(); }, {At(L"a.exe"), At(L"b.txt"), At(L"sub\\c.txt")}},
    {L"17 no proof", [](Memory &memory) { memory.saved.fileRecords[1] = NoProof; }, {At(L"b.txt")}},
    {L"18 outside", [](Memory &memory) { memory.User(L"C:\\P\\other", Found::File, L"one"); memory.saved.files[1] = L"C:\\P\\other";
                                         memory.saved.fileRecords[1] = memory.Record(L"C:\\P\\other"); },
     {L"C:\\P\\other", At(L"b.txt")}},
};

static void
TestRemoval(void)
{
    for (const Row &row : Rows)
    {
        for (unsigned crash = 0; ; ++crash)
        {
            Memory memory;
            g_Case = std::wstring(row.name) + L", remove, crash " + std::to_wstring(crash);
            CHECK(Add(memory) && memory.registered && memory.Has(Link) && !memory.Has(Work));
            row.change(memory);
            const std::vector<unsigned> ids = memory.UserIds();
            memory.steps = 0;
            memory.crashAt = crash;
            bool crashed = false;
            try
            {
                CHECK(Remove(memory));
            }
            catch (const Crash &)
            {
                crashed = true;
                CHECK(memory.registered && memory.UserIds() == ids);
                CHECK(Remove(memory));
            }
            CHECK(memory.UserIds() == ids && !memory.registered);
            for (const std::wstring &path : row.stays)
                CHECK(memory.Has(path));
            if (row.stays.empty())
                CHECK(IsClean(memory));
            if (crash && !crashed)
                break;
        }
    }
}

static void
TestErrors(void)
{
    Memory memory;
    g_Case = L"19 in use";
    CHECK(Add(memory));
    memory.locked = At(L"b.txt");
    CHECK(Remove(memory).error == InUse && memory.registered);
    memory.locked.clear();
    CHECK(Remove(memory) && IsClean(memory));

    g_Case = L"16 unreadable";
    for (const std::wstring &path : {Location, At(L"b.txt"), Link})
    {
        CHECK(Add(memory));
        memory.unreadable = path;
        CHECK(Remove(memory).error == Denied && memory.registered);
        memory.unreadable.clear();
        CHECK(Remove(memory) && IsClean(memory));
    }

    g_Case = L"no identity";
    memory.identities = false;
    CHECK(Add(memory) && Remove(memory) && memory.Has(At(L"a.exe")) && memory.Has(Link));
}

static void
TestCollisions(void)
{
    for (const std::wstring &path : {Location, Link, Work})
    {
        for (const Found kind : {Found::File, Found::Folder, Found::Link})
        {
            Memory memory;
            g_Case = L"4-7, 9, 12-14 at " + path;
            memory.User(path, kind, L"one");
            CHECK(Add(memory).error == Exists);
            CHECK(memory.IsUser(path) && memory.nodes.size() == 4 && !memory.registered);
        }
    }
    Memory memory;
    g_Case = L"15 registration of another";
    memory.registered = true;
    CHECK(Add(memory).error == Exists && memory.registered && memory.nodes.size() == 3);
    g_Case = L"16 registration cannot be written";
    memory.registered = false;
    memory.unsavable = L"all";
    CHECK(Add(memory).error == Denied && IsClean(memory));
}

/* At every step of adding, another program takes a name of ours, or the machine stops */
static void
TestAddSteps(bool changing)
{
    for (const std::wstring &path : {std::wstring(), Location, Link, Work, Work + L"\\p", Work + L"\\program.lnk", At(L"b.txt"), At(L"mine")})
    {
        bool reached = true;
        for (unsigned step = 1; reached; ++step)
        {
            Memory memory;
            g_Case = (path.empty() ? std::wstring(L"crash") : L"taken: " + path) + L", add step " + std::to_wstring(step);
            memory.renameChangesIdentity = changing;
            std::vector<unsigned> ids;
            reached = false;
            memory.hookAt = step;
            memory.hook = [&]() {
                const std::wstring parent = path.substr(0, path.rfind(L'\\'));
                reached = true;
                if (!path.empty() && !memory.Has(path) && memory.Has(parent))
                    memory.User(path, path == Work || path == Location ? Found::Folder : Found::File, L"one");
                ids = memory.UserIds();
                if (path.empty())
                    throw Crash();
            };
            try
            {
                const Outcome outcome = Add(memory);
                memory.hookAt = 0;
                CHECK(memory.UserIds() == ids && !outcome.cleanupError);
                CHECK(static_cast<bool>(outcome) == memory.registered);
                if (!outcome && ids.empty())
                    CHECK(IsClean(memory));
            }
            catch (const Crash &)
            {
                memory.hookAt = 0;
                if (memory.registered)
                    CHECK(Remove(memory));
                CHECK(!memory.Has(At(L"a.exe")) && !memory.Has(Location));
                CHECK(!memory.Has(Link) || (changing && memory.saved.startLinkRecord != memory.Record(Link)));
            }
            if (memory.registered)
                CHECK(Remove(memory));
            CHECK(memory.UserIds() == ids && !memory.Has(At(L"a.exe")));
        }
    }
}

static Outcome
Install(Memory &memory, const std::wstring &version)
{
    const OwnedFiles previous = memory.saved;
    const bool installed = memory.registered;
    WorkFolder work;
    Outcome outcome = OpenWork(memory, Work, work);
    if (outcome)
    {
        OwnedFiles owned = Stage(memory, work, version);
        owned.installDirectoryCreated = installed ? previous.installDirectoryCreated : !memory.Has(Location);
        if (!memory.Has(Location))
            outcome = {memory.MakeFolder(Location), Location};
        if (outcome)
            outcome = ReplaceFiles(memory, installed ? &previous : nullptr, owned, work);
    }
    CloseWork(memory, work);
    return outcome;
}

static bool
IsVersion(const Memory &memory, const std::wstring &version)
{
    for (const wchar_t *name : {L"a.exe", L"b.txt", L"sub\\c.txt"})
    {
        const auto node = memory.nodes.find(At(name));
        if (node == memory.nodes.end() || node->second.user || node->second.kind != Found::File || node->second.contents != version)
            return false;
    }
    return true;
}

/* The same rows for an upgrade, with a crash at each step, then an upgrade that finishes it and a removal */
static void
TestUpgrade(bool changing)
{
    for (const Row &row : Rows)
    {
        for (unsigned crash = 0; ; ++crash)
        {
            Memory memory;
            g_Case = std::wstring(row.name) + L", upgrade, crash " + std::to_wstring(crash);
            memory.renameChangesIdentity = changing;
            CHECK(Install(memory, L"one") && IsVersion(memory, L"one") && !memory.Has(Work));
            memory.Put(Link, Found::File);
            row.change(memory);
            const std::vector<unsigned> ids = memory.UserIds();
            memory.steps = 0;
            memory.crashAt = crash;
            bool crashed = false;
            try
            {
                CHECK(Install(memory, L"two"));
            }
            catch (const Crash &)
            {
                crashed = true;
                CHECK(memory.registered && memory.UserIds() == ids);
                memory.Drop(Work);
                CHECK(Install(memory, L"two"));
            }
            memory.crashAt = 0;
            CHECK(IsVersion(memory, L"two") && memory.UserIds() == ids);
            CHECK(Remove(memory) && memory.UserIds() == ids && !memory.Has(At(L"a.exe")) && !memory.registered);
            if (row.stays.empty() && !changing)
                CHECK(!memory.Has(Location));
            if (crash && !crashed)
                break;
        }
    }
}

static void
TestAside(void)
{
    Memory memory;
    g_Case = L"10 old names taken";
    memory.User(Location, Found::Folder);
    memory.User(At(L"b.txt"), Found::File, L"one");
    memory.User(At(L"b.txt.old"), Found::File, L"one");
    memory.User(At(L"b.txt.old2"), Found::Folder);
    memory.User(At(L"sub"), Found::Folder);
    CHECK(Install(memory, L"one") && IsVersion(memory, L"one"));
    CHECK(memory.IsUser(At(L"b.txt.old")) && memory.IsUser(At(L"b.txt.old2")) && memory.IsUser(At(L"b.txt.old3")));
    CHECK(memory.UserIds().size() == 5);
    CHECK(Remove(memory) && memory.UserIds().size() == 5 && !memory.Has(At(L"b.txt")));
    CHECK(memory.IsUser(At(L"sub")) && memory.IsUser(Location));

    g_Case = L"15 registration of another, upgrade";
    memory.registered = true;
    OwnedFiles owned;
    WorkFolder work;
    CHECK(OpenWork(memory, Work, work));
    owned = Stage(memory, work, L"one");
    CHECK(ReplaceFiles(memory, nullptr, owned, work).error == Exists && memory.registered);
    CloseWork(memory, work);
    CHECK(memory.UserIds().size() == 5 && !memory.Has(At(L"b.txt")) && !memory.Has(Work));

    Memory locked;
    g_Case = L"19 in use, upgrade";
    CHECK(Install(locked, L"one"));
    locked.locked = At(L"b.txt");
    CHECK(Install(locked, L"two").error == InUse && locked.registered && locked.Has(At(L"b.txt")) && !locked.Has(Work));
    locked.locked.clear();
    CHECK(Install(locked, L"two") && IsVersion(locked, L"two") && Remove(locked) && locked.nodes.size() == 3);

    g_Case = L"16 registration cannot be written, upgrade";
    CHECK(Install(locked, L"one"));
    locked.unsavable = L"all";
    CHECK(Install(locked, L"two").error == Denied && IsVersion(locked, L"one"));
    locked.unsavable.clear();
    CHECK(Remove(locked) && locked.nodes.size() == 3);

    g_Case = L"rollback of a first install";
    locked.unreadable = At(L"sub\\c.txt");
    CHECK(Install(locked, L"one").error == Denied && locked.registered);
    locked.unreadable.clear();
    CHECK(Remove(locked) && locked.nodes.size() == 3);
}

/* At every step of an upgrade, another program takes a name of ours */
static void
TestUpgradeSteps(void)
{
    for (const std::wstring &path : {At(L"a.exe"), At(L"b.txt"), At(L"b.txt.old"), At(L"sub"), At(L"sub\\c.txt"), At(L"sub\\mine"), Work})
    {
        bool reached = true;
        for (unsigned step = 1; reached; ++step)
        {
            Memory memory;
            g_Case = L"taken: " + path + L", upgrade step " + std::to_wstring(step);
            CHECK(Install(memory, L"one"));
            memory.User(At(L"b.txt"), Found::File, L"one");
            std::vector<unsigned> ids = memory.UserIds();
            reached = false;
            memory.steps = 0;
            memory.hookAt = step;
            memory.hook = [&]() {
                reached = true;
                if (!memory.Has(path) && memory.Has(path.substr(0, path.rfind(L'\\'))))
                    memory.User(path, path == Work ? Found::Folder : Found::File, L"two");
                ids = memory.UserIds();
            };
            const Outcome outcome = Install(memory, L"two");
            memory.hookAt = 0;
            CHECK(memory.UserIds() == ids && memory.registered && (!outcome || IsVersion(memory, L"two")));
            CHECK(Remove(memory) && memory.UserIds() == ids && !memory.registered);
            CHECK(!memory.Has(At(L"a.exe")) || memory.IsUser(At(L"a.exe")));
        }
    }
}

/* The names of commands lie in a folder that all packages share */
static void
TestCommandLinks(void)
{
    const std::wstring command = L"C:\\L\\a.exe", kept = command + L".old";
    const std::vector<std::wstring> none, recorded = {command};
    Memory memory;
    const auto place = [&](Found kind, const std::wstring &contents) {
        memory.Drop(L"C:\\L");
        memory.Put(L"C:\\L", Found::Folder);
        memory.User(command, kind, contents);
    };
    g_Case = L"22 own command link";
    place(Found::Link, At(L"a.exe"));
    CHECK(FreeCommandName(memory, command, recorded, Location) && !memory.Has(command) && !memory.Has(kept));
    place(Found::Link, At(L"a.exe"));
    CHECK(RemoveCommandLinks(memory, recorded, Location) && !memory.Has(command));
    CHECK(RemoveCommandLinks(memory, recorded, Location));

    g_Case = L"23 command link without a record";
    place(Found::Link, At(L"a.exe"));
    CHECK(FreeCommandName(memory, command, none, Location) && !memory.Has(command) && memory.IsUser(kept));

    g_Case = L"24 name of the command taken";
    for (const Found kind : {Found::File, Found::Folder, Found::Link})
    {
        place(kind, L"C:\\P\\App2\\a.exe");
        CHECK(RemoveCommandLinks(memory, recorded, Location) && memory.IsUser(command));
        CHECK(FreeCommandName(memory, command, recorded, Location) && !memory.Has(command) && memory.IsUser(kept));
        CHECK(memory.MakeCommandLink(command, At(L"a.exe")) == 0 && memory.nodes[kept].kind == kind);
    }

    g_Case = L"25 command link that cannot be removed";
    place(Found::Link, At(L"a.exe"));
    memory.locked = command;
    CHECK(RemoveCommandLinks(memory, recorded, Location).error == InUse && memory.Has(command));
    CHECK(FreeCommandName(memory, command, recorded, Location).error == InUse && memory.Has(command) && !memory.Has(kept));
}

int
main(void)
{
    TestPaths();
    TestRemoval();
    TestErrors();
    TestCollisions();
    TestAddSteps(false);
    TestAddSteps(true);
    TestUpgrade(false);
    TestUpgrade(true);
    TestAside();
    TestUpgradeSteps();
    TestCommandLinks();
    std::printf("%d failures\n", g_Failures);
    return g_Failures != 0;
}
