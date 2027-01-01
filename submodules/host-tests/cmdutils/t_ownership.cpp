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
static const std::wstring Programs = L"C:\\P", Location = L"C:\\P\\App", Menu = L"C:\\M", Shortcut = L"C:\\M\\App.lnk", Links = L"C:\\L",
                          Command = L"C:\\L\\a.exe", Work = L"C:\\P\\.work", Key = L"Uninstall\\App";
constexpr unsigned long NotFound = 2, Denied = 5, InUse = 32, Exists = 183;
constexpr std::size_t BaseNodes = 4;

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

struct Registered
{
    std::wstring token;
    std::vector<std::wstring> lines;
    bool named = false;
    bool finished = false;
};

class Memory : public Places
{
public:
    std::map<std::wstring, Node> nodes;
    std::vector<std::pair<std::wstring, bool>> variable; /* Each directory, and whether it is the user's */
    std::vector<std::wstring> kept, renamed;
    std::vector<Registered> keys; /* None or one */
    bool identities = true;
    bool moveChangesIdentity = false;
    std::wstring locked, unreadable;
    bool unsavable = false, undescribable = false, unfinishable = false, variableLocked = false;
    unsigned steps = 0, crashAt = 0, hookAt = 0, next = 1;
    std::function<void()> hook;

    Memory()
    {
        for (const std::wstring &path : {std::wstring(L"C:"), Programs, Menu, Links})
            Put(path, Found::Folder);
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
            node = node->first == path || IsInside(node->first, path) ? nodes.erase(node) : std::next(node);
    }
    bool Has(const std::wstring &path) const { return nodes.count(path) != 0; }
    bool IsUser(const std::wstring &path) const { return Has(path) && nodes.at(path).user; }
    bool InVariable(const std::wstring &directory) const
    {
        return std::any_of(variable.begin(), variable.end(), [&](const auto &entry) { return IsSamePath(entry.first, directory); });
    }
    std::wstring Identity(const std::wstring &path) const
    {
        return identities ? L"1:" + std::to_wstring(nodes.at(path).id) + L":0" : std::wstring();
    }
    std::wstring Record(const std::wstring &path, Kind kind) const
    {
        const Node &node = nodes.at(path);
        return MakeRecord(kind == Kind::Staged ? L"made" : kind == Kind::Folder ? L"folder" : kind == Kind::Link ? L"link:" + node.contents :
                          std::to_wstring(node.contents.size()) + L":" + node.contents, Identity(path));
    }
    /* All that is the user's: what it is, where it is not */
    std::vector<unsigned> UserIds() const
    {
        std::vector<unsigned> ids;
        for (const auto &node : nodes)
        {
            if (node.second.user)
                ids.push_back(node.second.id);
        }
        std::sort(ids.begin(), ids.end());
        for (const auto &entry : variable)
        {
            if (entry.second)
                ids.push_back(0);
        }
        return ids;
    }
    /* What is left of lntget's */
    std::size_t Ours() const
    {
        std::size_t count = keys.size();
        for (const auto &node : nodes)
            count += !node.second.user;
        for (const auto &entry : variable)
            count += !entry.second;
        return count - BaseNodes;
    }
    Owned Saved() const
    {
        Owned owned;
        owned.location = Location;
        owned.shared = {Menu, Links};
        owned.registration = {Kind::Registration, Key, keys.at(0).token};
        for (const std::wstring &line : keys.at(0).lines)
        {
            Object object;
            if (DecodeObject(line, object))
                owned.objects.push_back(object);
        }
        return owned;
    }

    unsigned long Look(const std::wstring &path, Found &found) override
    {
        const auto node = nodes.find(path);
        found = node == nodes.end() ? Found::Nothing : node->second.kind;
        return !unreadable.empty() && path == unreadable ? Denied : 0;
    }
    unsigned long Remove(const Object &object, Removal &removal) override
    {
        Step();
        removal = Removal::Absent;
        if (object.path == locked || (object.kind == Kind::PathEntry && variableLocked))
            return InUse;
        if (object.kind == Kind::Registration)
        {
            if (keys.empty())
                return 0;
            removal = Proves(object.record, keys[0].token) ? Removal::Removed : Removal::NotOurs;
            if (removal == Removal::Removed)
                keys.clear();
            return 0;
        }
        if (object.kind == Kind::PathEntry)
        {
            for (auto entry = variable.begin(); entry != variable.end(); ++entry)
            {
                if (!IsSamePath(entry->first, object.path))
                    continue;
                removal = Proves(object.record, AddedRecord) ? Removal::Removed : Removal::NotOurs;
                if (removal == Removal::Removed)
                    variable.erase(entry);
                return 0;
            }
            return 0;
        }
        if (!Has(object.path))
            return 0;
        const Found kind = object.kind == Kind::Folder ? Found::Folder : object.kind == Kind::Link ? Found::Link : Found::File;
        removal = Removal::NotOurs;
        if (nodes[object.path].kind != kind || !Proves(object.record, Record(object.path, object.kind)))
            return 0;
        removal = IsEmpty(object.path) ? Removal::Removed : Removal::NotEmpty;
        if (removal == Removal::Removed)
            nodes.erase(object.path);
        return 0;
    }
    unsigned long MakeFolder(const std::wstring &path, Object &made) override { return Make(path, Kind::Folder, Found::Folder, L"", made); }
    unsigned long MakeShortcut(const std::wstring &path, const std::wstring &target, Object &made) override
    {
        return Make(path, Kind::File, Found::File, L"to " + target, made);
    }
    unsigned long MakeLink(const std::wstring &path, const std::wstring &target, Object &made) override
    {
        return Make(path, Kind::Link, Found::Link, target, made);
    }
    unsigned long MakePathEntry(const std::wstring &directory, Object &made, bool &added) override
    {
        Step();
        added = false;
        made = {Kind::PathEntry, directory, AddedRecord};
        if (variableLocked)
            return Denied;
        if (InVariable(directory))
            return 0;
        variable.push_back({directory, false});
        added = true;
        return 0;
    }
    unsigned long LookKey(KeyState &state, Object &registration) override
    {
        state = keys.empty() ? KeyState::Absent : keys[0].token.empty() || keys[0].named ? KeyState::Other : KeyState::Unfinished;
        if (state == KeyState::Unfinished)
            registration.record = keys[0].token;
        return 0;
    }
    unsigned long MakeKey(Object &registration) override
    {
        Step();
        if (!keys.empty())
            return Exists;
        keys.emplace_back();
        keys[0].token = registration.record = L"token" + std::to_wstring(next++);
        return 0;
    }
    unsigned long Move(const Object &source, const std::wstring &target, std::wstring &record) override
    {
        Step();
        if (!Has(source.path))
            return NotFound;
        if (!Proves(source.record, Record(source.path, source.kind)) && identities)
            return Denied;
        const unsigned long error = MoveAll(source.path, target);
        if (error)
            return error;
        if (moveChangesIdentity)
            nodes[target].id = next++;
        record = WithIdentity(record, Identity(target));
        return 0;
    }
    unsigned long Rename(const std::wstring &path, const std::wstring &target) override
    {
        Step();
        return MoveAll(path, target);
    }
    unsigned long Save(const Owned &owned) override
    {
        Step();
        if (unsavable || keys.empty() || keys[0].token != owned.registration.record)
            return Denied;
        keys[0].lines.clear();
        for (const Object &object : owned.objects)
            keys[0].lines.push_back(EncodeObject(object));
        return 0;
    }
    unsigned long Describe(const Owned &) override
    {
        Step();
        if (undescribable)
            return Denied;
        Step(); /* Between two values: the name comes last */
        keys.at(0).named = true;
        return 0;
    }
    unsigned long Finish(const Owned &) override
    {
        Step();
        if (unfinishable)
            return Denied;
        keys.at(0).finished = true;
        return 0;
    }
    void Kept(const std::wstring &path) override { kept.push_back(path); }
    void Renamed(const std::wstring &path, const std::wstring &) override { renamed.push_back(path); }

    bool IsEmpty(const std::wstring &path) const
    {
        return std::none_of(nodes.begin(), nodes.end(), [&](const auto &node) { return IsInside(node.first, path); });
    }
    unsigned long Make(const std::wstring &path, Kind kind, Found found, const std::wstring &contents, Object &made)
    {
        Step();
        if (Has(path))
            return Exists;
        if (!Has(path.substr(0, path.rfind(L'\\'))))
            return NotFound;
        Put(path, found, contents);
        made = {kind, path, Record(path, kind)};
        return 0;
    }

private:
    unsigned long MoveAll(const std::wstring &source, const std::wstring &target)
    {
        if (Has(target))
            return Exists;
        if (!Has(target.substr(0, target.rfind(L'\\'))))
            return NotFound;
        std::map<std::wstring, Node> moved;
        for (const auto &node : nodes)
        {
            if (node.first == source || IsInside(node.first, source))
                moved[target + node.first.substr(source.size())] = node.second;
        }
        Drop(source);
        nodes.insert(moved.begin(), moved.end());
        return 0;
    }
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
static Outcome
Stage(Memory &memory, WorkFolder &work, const std::wstring &contents, Owned &owned, std::vector<Part> &plan)
{
    Object made;
    owned.location = Location;
    owned.shared = {Menu, Links};
    owned.registration.path = Key;
    Outcome outcome = OpenWork(memory, Work, work);
    if (outcome)
        outcome = AddFolderPart(memory, work, Location, plan);
    if (outcome)
        outcome = AddFolderPart(memory, work, At(L"sub"), plan);
    if (outcome)
        outcome.error = memory.MakeFolder(work.tree + L"\\sub", made);
    if (!outcome)
        return outcome;
    work.owned.objects.push_back(made);
    for (const wchar_t *name : {L"a.exe", L"b.txt", L"sub\\c.txt"})
    {
        const std::wstring path = work.tree + L"\\" + name;
        outcome.error = memory.Make(path, Kind::Staged, Found::File, contents, made);
        if (!outcome)
            return outcome;
        work.owned.objects.push_back(made);
        const std::wstring record = memory.Record(path, Kind::File);
        plan.push_back({{Kind::File, path, record}, {Kind::File, At(name), record}});
    }
    return outcome;
}

static Outcome
Close(Memory &memory, WorkFolder &work, Outcome outcome)
{
    const Outcome closed = CloseWork(memory, work);
    CHECK(closed);
    return outcome;
}

static Outcome
Add(Memory &memory, const std::wstring &)
{
    WorkFolder work;
    Owned owned;
    std::vector<Part> plan;
    Outcome outcome = Stage(memory, work, L"one", owned, plan);
    if (outcome)
        outcome = PublishProgram(memory, owned, work, plan, At(L"a.exe"), Shortcut);
    return Close(memory, work, outcome);
}

static Outcome
InstallWith(Memory &memory, const std::wstring &version, const wchar_t *more)
{
    WorkFolder work;
    Owned owned, previous;
    std::vector<Part> plan;
    const bool installed = !memory.keys.empty() && memory.keys[0].named && !memory.keys[0].token.empty();
    if (installed)
        previous = memory.Saved();
    Outcome outcome = Stage(memory, work, version, owned, plan);
    if (outcome)
        outcome = AddLinkPart(memory, work, Command, At(L"a.exe"), plan);
    if (outcome && more)
        outcome = AddLinkPart(memory, work, At(more), At(L"a.exe"), plan);
    if (outcome)
        outcome = InstallPackage(memory, installed ? &previous : nullptr, owned, plan, {Location});
    return Close(memory, work, outcome);
}

static Outcome
InstallVersion(Memory &memory, const std::wstring &version)
{
    return InstallWith(memory, version, nullptr);
}

static Outcome
Remove(Memory &memory)
{
    return Uninstall(memory, memory.Saved());
}

static void
TestRecords(void)
{
    g_Case = L"records";
    CHECK(IsInside(L"C:\\P\\App\\a", Location) && IsInside(L"c:\\p\\APP\\a\\b", Location) && IsInside(L"C:\\P\\App\\..x", Location));
    CHECK(!IsInside(Location, Location) && !IsInside(L"C:\\P\\App\\", Location) && !IsInside(L"C:\\P\\App2\\a", Location));
    CHECK(!IsInside(L"C:\\P\\App\\..\\x", Location) && !IsInside(L"C:\\P\\App\\a\\..", Location) && !IsInside(L"C:\\P\\App\\a/b", Location));
    CHECK(!IsInside(L"C:\\a", L"") && IsDirectlyIn(Shortcut, Menu) && !IsDirectlyIn(L"C:\\M\\a\\b", Menu));
    CHECK(Proves(L"3:a:1:7:0", L"3:a:1:7:0") && !Proves(L"3:a:1:7:0", L"3:a:1:8:0") && !Proves(L"", L"") && !Proves(NoProof, NoProof));
    CHECK(WithIdentity(L"3:a:1:7:0", L"1:8:0") == L"3:a:1:8:0" && WithIdentity(L"folder:1:7:0", L"1:8:0") == L"folder:1:8:0");
    CHECK(WithIdentity(L"3:a:1:7:0", L"") == NoProof && WithIdentity(NoProof, L"1:8:0") == NoProof && WithIdentity(L"3:a", L"1:8:0") == NoProof);
    CHECK(HasIdentity(L"folder:1:7:0", L"1:7:0") && !HasIdentity(L"folder:1:7:0", L"1:7:1") && !HasIdentity(L"folder:1:7:0", L"7:0") &&
          !HasIdentity(L"folder:1:7:0", L"") && HasIdentity(NoProof, L"") && !HasIdentity(NoProof, L"1:7:0"));
    for (const Object &object : {Object{Kind::File, L"C:\\a", L"3:a:1:7:0"}, Object{Kind::Folder, L"C:\\b", L"folder:1:7:0"},
                                 Object{Kind::Link, L"C:\\c", L"link:C:\\a:1:7:0"}, Object{Kind::PathEntry, L"C:\\d", AddedRecord}})
    {
        Object read;
        CHECK(DecodeObject(EncodeObject(object), read) && read.kind == object.kind && read.path == object.path && read.record == object.record);
    }
    for (const wchar_t *line : {L"", L"F", L"F|", L"F|a", L"F|a|", L"X|a|C:\\a", L"C:\\a", L"Fa|b|C:\\a"})
    {
        Object read;
        CHECK(!DecodeObject(line, read));
    }
}

static void
TestPathText(void)
{
    static const struct
    {
        const wchar_t *before, *after;
    } Rows[] = {
        {L"", L"C:\\a"}, {L"C:\\b", L"C:\\b;C:\\a"}, {L"C:\\b;", L"C:\\b;C:\\a"}, {L";;%X%;\"C:\\c d\"", L";;%X%;\"C:\\c d\";C:\\a"},
        {L"C:\\ab;C:\\a\\b", L"C:\\ab;C:\\a\\b;C:\\a"},
    };
    g_Case = L"PATH text";
    for (const auto &row : Rows)
    {
        std::wstring text = row.before;
        CHECK(AddToPathText(text, L"C:\\a") && text == row.after);
        CHECK(!AddToPathText(text, L"C:\\a") && text == row.after);
        CHECK(CutFromPathText(text, L"C:\\a") && (text == row.before || text + L";" == row.before));
        CHECK(!CutFromPathText(text, L"C:\\a"));
    }
    for (const wchar_t *present : {L"c:\\A", L"C:\\a\\", L"C:\\b;C:\\a/;C:\\c"})
    {
        std::wstring text = present;
        CHECK(!AddToPathText(text, L"C:\\a") && text == present && !CutFromPathText(text, L"C:\\a") && text == present);
    }
    std::wstring text = L"C:\\a;C:\\b;C:\\a;C:\\c";
    CHECK(CutFromPathText(text, L"C:\\a") && text == L"C:\\a;C:\\b;C:\\c" && CutFromPathText(text, L"C:\\a") && text == L"C:\\b;C:\\c");
}

enum Programs_
{
    Added = 1,
    Package = 2,
};

/* Each row: what the user did to the program, and what stays after the removal */
struct Row
{
    const wchar_t *name;
    int programs;
    std::function<void(Memory &)> change;
    std::vector<std::wstring> stays;
};

/* Takes the proof away from an object, or changes it */
static void
Rewrite(Memory &memory, const std::wstring &path, const std::function<void(Object &)> &change)
{
    Owned owned = memory.Saved();
    memory.keys[0].lines.clear();
    for (Object &object : owned.objects)
    {
        if (object.path == path)
            change(object);
        memory.keys[0].lines.push_back(EncodeObject(object));
    }
}

static void
Adopt(Memory &memory, const std::wstring &path)
{
    for (auto &node : memory.nodes)
        node.second.user = node.second.user || node.first == path || (path.empty() && (IsInside(node.first, Programs) || IsInside(node.first, Menu) ||
                                                                                  IsInside(node.first, Links)));
}

static const std::vector<Row> Rows = {
    {L"1 nothing", Added | Package, [](Memory &memory) { memory.Drop(At(L"b.txt")); }, {}},
    {L"2 unchanged", Added | Package, [](Memory &) {}, {}},
    {L"3 edited", Added | Package, [](Memory &memory) { memory.nodes[At(L"b.txt")].contents = L"own"; Adopt(memory, At(L"b.txt")); },
     {At(L"b.txt")}},
    {L"4 same contents", Added | Package, [](Memory &memory) { memory.User(At(L"b.txt"), Found::File, L"one"); }, {At(L"b.txt")}},
    {L"5 other contents", Added | Package, [](Memory &memory) { memory.User(At(L"b.txt"), Found::File, L"own"); }, {At(L"b.txt")}},
    {L"6 folder for file", Added | Package,
     [](Memory &memory) { memory.User(At(L"b.txt"), Found::Folder); memory.User(At(L"b.txt\\mine"), Found::File); },
     {At(L"b.txt"), At(L"b.txt\\mine")}},
    {L"7 link for file", Added | Package, [](Memory &memory) { memory.User(At(L"b.txt"), Found::Link); }, {At(L"b.txt")}},
    {L"7 link for folder", Added | Package,
     [](Memory &memory) { memory.User(At(L"sub"), Found::Link); memory.User(At(L"sub\\c.txt"), Found::File, L"one"); },
     {At(L"sub"), At(L"sub\\c.txt")}},
    {L"7 folder moved behind a link", Added | Package,
     [](Memory &memory) { memory.nodes[At(L"sub")] = {Found::Link, L"", memory.next++, true}; Adopt(memory, At(L"sub\\c.txt")); },
     {At(L"sub"), At(L"sub\\c.txt")}},
    {L"8 user file", Added | Package, [](Memory &memory) { memory.User(At(L"sub\\mine"), Found::File); },
     {At(L"sub\\mine"), At(L"sub"), Location}},
    {L"9 user folder", Added | Package, [](Memory &memory) { memory.User(At(L"own"), Found::Folder); }, {At(L"own"), Location}},
    {L"9 folder replaced by an empty one", Added | Package, [](Memory &memory) { memory.User(At(L"sub"), Found::Folder); },
     {At(L"sub"), Location}},
    {L"9 program folder replaced by an empty one", Added | Package, [](Memory &memory) { memory.User(Location, Found::Folder); }, {Location}},
    {L"12 shortcut with arguments", Added, [](Memory &memory) { memory.nodes[Shortcut].contents += L" /x"; Adopt(memory, Shortcut); },
     {Shortcut}},
    {L"13 same shortcut of the user", Added, [](Memory &memory) { memory.User(Shortcut, Found::File, L"to " + At(L"a.exe")); }, {Shortcut}},
    {L"13 folder for shortcut", Added, [](Memory &memory) { memory.User(Shortcut, Found::Folder); }, {Shortcut}},
    {L"17 no records", Added | Package, [](Memory &memory) { memory.keys[0].lines.clear(); Adopt(memory, L""); memory.keys[0].named = true;
                                                     for (auto &entry : memory.variable) entry.second = true; },
     {At(L"a.exe"), At(L"b.txt"), At(L"sub\\c.txt"), Location}},
    {L"17 no proof", Added | Package,
     [](Memory &memory) { Rewrite(memory, At(L"b.txt"), [](Object &object) { object.record = NoProof; }); Adopt(memory, At(L"b.txt")); },
     {At(L"b.txt")}},
    {L"18 outside", Added | Package,
     [](Memory &memory) { memory.User(L"C:\\P\\other", Found::File, L"one"); Adopt(memory, At(L"b.txt"));
                          Rewrite(memory, At(L"b.txt"), [&memory](Object &object) {
                              object = {Kind::File, L"C:\\P\\other", memory.Record(L"C:\\P\\other", Kind::File)}; }); },
     {L"C:\\P\\other", At(L"b.txt")}},
    {L"20 command link to a tool of the user in the folder", Package,
     [](Memory &memory) { memory.User(At(L"own.exe"), Found::File); memory.User(Command, Found::Link, At(L"own.exe")); },
     {Command, At(L"own.exe")}},
    {L"21 same command link of the user", Package, [](Memory &memory) { memory.User(Command, Found::Link, At(L"a.exe")); }, {Command}},
    {L"21 command link of another package", Package, [](Memory &memory) { memory.User(Command, Found::Link, L"C:\\P\\App2\\a.exe"); },
     {Command}},
    {L"21 file for command link", Package, [](Memory &memory) { memory.User(Command, Found::File, L"own"); }, {Command}},
    {L"22 PATH entry removed by the user", Package, [](Memory &memory) { memory.variable.clear(); }, {}},
};

static bool
IsVersion(const Memory &memory, const std::wstring &version)
{
    for (const wchar_t *name : {L"a.exe", L"b.txt", L"sub\\c.txt"})
    {
        const auto node = memory.nodes.find(At(name));
        if (node == memory.nodes.end() || node->second.user || node->second.kind != Found::File || node->second.contents != version)
            return false;
    }
    return memory.Has(Command) && !memory.IsUser(Command) && memory.nodes.at(Command).contents == At(L"a.exe") && memory.InVariable(Location) &&
           memory.keys.size() == 1 && memory.keys[0].finished;
}

/* After a removal only folders that hold something of the user may be left of ours */
static bool
IsRemoved(const Memory &memory)
{
    std::size_t folders = 0;
    for (const std::wstring &path : {Location, At(L"sub")})
        folders += memory.Has(path) && !memory.IsUser(path) && memory.nodes.at(path).kind == Found::Folder && !memory.IsEmpty(path);
    return memory.Ours() == folders && memory.keys.empty();
}

static void
TestRemoval(Programs_ program)
{
    for (const Row &row : Rows)
    {
        if (!(row.programs & program))
            continue;
        bool crashed = true;
        for (unsigned crash = 0; crashed; ++crash)
        {
            Memory memory;
            g_Case = std::wstring(row.name) + L", remove, crash " + std::to_wstring(crash);
            CHECK((program == Added ? Add : InstallVersion)(memory, L"one") && memory.keys.size() == 1 && !memory.Has(Work));
            CHECK(program == Added ? memory.Has(Shortcut) : IsVersion(memory, L"one"));
            row.change(memory);
            const std::vector<unsigned> ids = memory.UserIds();
            memory.steps = 0;
            memory.crashAt = crash;
            crashed = crash == 0;
            try
            {
                CHECK(Remove(memory));
            }
            catch (const Crash &)
            {
                crashed = true;
                CHECK(memory.keys.size() == 1 && memory.UserIds() == ids);
                CHECK(Remove(memory));
            }
            CHECK(memory.UserIds() == ids && IsRemoved(memory));
            for (const std::wstring &path : row.stays)
                CHECK(memory.Has(path));
        }
    }
}

static void
TestErrors(void)
{
    for (const Programs_ program : {Added, Package})
    {
        const auto install = program == Added ? Add : InstallVersion;
        Memory memory;
        for (const std::wstring &path : {Location, At(L"sub"), At(L"b.txt"), program == Added ? Shortcut : Command, Key})
        {
            g_Case = L"19 cannot be removed: " + path;
            CHECK(install(memory, L"one"));
            memory.locked = path;
            const Outcome outcome = Remove(memory);
            CHECK(outcome.error == InUse && outcome.path == path && memory.keys.size() == 1);
            memory.locked.clear();
            CHECK(Remove(memory) && !memory.Ours());
        }
        for (const std::wstring &path : {Location, At(L"sub")})
        {
            g_Case = L"16 parent cannot be read: " + path;
            CHECK(install(memory, L"one"));
            memory.unreadable = path;
            const Outcome outcome = Remove(memory);
            CHECK(outcome.error == Denied && outcome.path == path && memory.keys.size() == 1 && memory.Has(At(L"sub\\c.txt")));
            memory.unreadable.clear();
            CHECK(Remove(memory) && !memory.Ours());
        }
        g_Case = L"no identity";
        memory.identities = false;
        CHECK(install(memory, L"one"));
    }

    Memory memory;
    g_Case = L"19 PATH cannot be written";
    CHECK(InstallVersion(memory, L"one"));
    memory.variableLocked = true;
    CHECK(Remove(memory).error == InUse && memory.keys.size() == 1 && memory.InVariable(Location));
    memory.variableLocked = false;
    CHECK(Remove(memory) && !memory.Ours());

    g_Case = L"15 registration replaced";
    CHECK(Add(memory, L""));
    const Owned owned = memory.Saved();
    memory.keys[0].token = L"other";
    CHECK(Uninstall(memory, owned).error == Exists && memory.keys.size() == 1);
}

static void
TestCollisions(void)
{
    for (const std::wstring &path : {Location, Shortcut, Work})
    {
        for (const Found kind : {Found::File, Found::Folder, Found::Link})
        {
            Memory memory;
            g_Case = L"4-7, 9, 12-14 at " + path;
            memory.User(path, kind, L"one");
            const Outcome outcome = Add(memory, L"");
            CHECK(outcome.error == Exists && outcome.path == path && !outcome.cleanupError);
            CHECK(memory.IsUser(path) && !memory.Ours());
        }
    }
    Memory memory;
    g_Case = L"15 registration of another";
    memory.keys.emplace_back();
    CHECK(Add(memory, L"").error == Exists && InstallVersion(memory, L"one").error == Exists && memory.keys.size() == 1 && memory.Ours() == 1);
    memory.keys.clear();

    for (bool Memory::*const failing : {&Memory::unsavable, &Memory::undescribable, &Memory::unfinishable, &Memory::variableLocked})
    {
        g_Case = L"16 registration or PATH cannot be written";
        memory.*failing = true;
        if (failing == &Memory::unsavable || failing == &Memory::undescribable)
            CHECK(Add(memory, L"").error == Denied && !memory.Ours());
        CHECK(InstallVersion(memory, L"one").error == Denied && !memory.Ours());
        memory.*failing = false;
    }

    for (const Found kind : {Found::File, Found::Link})
    {
        g_Case = L"7 package folder is a link or a file";
        memory.User(Location, kind);
        CHECK(InstallVersion(memory, L"one").error == Exists && memory.IsUser(Location) && !memory.Ours());
        memory.Drop(Location);
    }
}

/* What is refused leaves every file, link and record and PATH as they were, also in an upgrade */
static void
TestRefusals(void)
{
    enum { Taken, Unreadable, UnreadableFile, NoFreeName, TakenKey, Cases };
    static const wchar_t *const Names[] = {L"package folder", L"unreadable package folder", L"unreadable file", L"no free name", L"registration"};
    const auto all = [](const Memory &memory) {
        std::wstring text;
        for (const auto &node : memory.nodes)
            text += node.first + L"|" + std::to_wstring(node.second.id) + L"|" + std::to_wstring(static_cast<int>(node.second.kind)) + L"\n";
        for (const auto &key : memory.keys)
        {
            text += key.token + (key.named ? L" named" : L"") + (key.finished ? L" finished\n" : L"\n");
            for (const std::wstring &line : key.lines)
                text += line + L"\n";
        }
        for (const auto &entry : memory.variable)
            text += entry.first + (entry.second ? L" user\n" : L"\n");
        return text;
    };
    for (const bool upgrade : {false, true})
    {
        for (const Found kind : {Found::File, Found::Link})
        {
            for (int refusal = Taken; refusal < Cases; ++refusal)
            {
                Memory memory;
                g_Case = std::wstring(L"24 refused, ") + Names[refusal] + (upgrade ? L", upgrade" : L"");
                if (upgrade)
                    CHECK(InstallVersion(memory, L"one") && (refusal != Taken || !memory.Rename(Location, L"C:\\P\\Moved")));
                if (refusal == Taken)
                    memory.User(Location, kind);
                else if (refusal == Unreadable)
                    memory.unreadable = Location;
                else if (refusal == UnreadableFile)
                    memory.unreadable = At(L"new.txt");
                else if (refusal == TakenKey && upgrade)
                    continue;
                else if (refusal == TakenKey)
                    memory.keys.emplace_back();
                else
                {
                    if (!upgrade)
                        memory.User(Location, Found::Folder);
                    for (unsigned number = 0; number <= 1000; ++number)
                        memory.User(At(L"new.txt") + (number ? L".old" : L"") + (number > 1 ? std::to_wstring(number) : L""), kind);
                }
                const std::wstring before = all(memory);
                CHECK(!InstallWith(memory, L"two", L"new.txt") && all(memory) == before && memory.renamed.empty());
            }
        }
    }
}

/* What is in PATH before is never recorded, so that nothing removes it */
static void
TestPathEntry(void)
{
    Memory memory;
    g_Case = L"23 PATH entry existed before";
    const auto only = [&memory]() { return memory.variable.size() == 1 && memory.variable[0].second; };
    memory.variable = {{L"c:\\p\\app", true}};
    CHECK(InstallVersion(memory, L"one") && only() && InstallVersion(memory, L"two") && only());
    CHECK(Remove(memory) && only() && !memory.Ours());

    memory.unfinishable = true;
    CHECK(InstallVersion(memory, L"one").error == Denied && only() && !memory.Ours());
    memory.unfinishable = false;

    for (const bool upgrade : {false, true})
    {
        bool crashed = true;
        for (unsigned crash = 1; crashed; ++crash)
        {
            Memory other;
            other.variable = {{Location, true}};
            if (upgrade)
                CHECK(InstallVersion(other, L"one"));
            other.steps = 0;
            other.crashAt = crash;
            crashed = false;
            try
            {
                CHECK(InstallVersion(other, L"two"));
            }
            catch (const Crash &)
            {
                crashed = true;
            }
            other.crashAt = 0;
            if (!other.keys.empty())
                CHECK(Remove(other));
            CHECK(other.variable.size() == 1 && other.variable[0].second);
        }
    }

    g_Case = L"PATH entry that is not needed any more";
    Memory other;
    CHECK(InstallVersion(other, L"one"));
    Owned owned = other.Saved();
    CHECK(SetPathEntries(other, owned, {L"C:\\P\\App\\sub"}) && !other.InVariable(Location) && other.InVariable(L"C:\\P\\App\\sub"));
    CHECK(Remove(other) && !other.Ours());
}

/* At every step another program takes a name of ours, or the machine stops. What is installed then can be removed at once. */
static void
TestSteps(Programs_ program, bool upgrade, bool changing)
{
    for (const std::wstring &path : {std::wstring(), Location, Shortcut, Command, Work, Work + L"\\p", Work + L"\\p\\mine", Work + L"\\n\\2",
                                     Work + L"\\n\\2.lnk", At(L"b.txt"), At(L"b.txt.old"), At(L"sub"), At(L"sub\\c.txt"), At(L"mine"),
                                     At(L"sub\\mine")})
    {
        bool reached = true;
        for (unsigned step = 1; reached; ++step)
        {
            Memory memory;
            g_Case = std::wstring(upgrade ? L"upgrade " : L"install ") + (path.empty() ? std::wstring(L"crash") : L"taken: " + path) +
                     L", step " + std::to_wstring(step);
            memory.moveChangesIdentity = changing;
            if (upgrade)
            {
                CHECK(InstallVersion(memory, L"one"));
                memory.User(At(L"b.txt"), Found::File, L"one");
            }
            std::vector<unsigned> ids = memory.UserIds();
            reached = false;
            memory.steps = 0;
            memory.hookAt = step;
            memory.hook = [&]() {
                reached = true;
                if (path.empty())
                    throw Crash();
                if (!memory.Has(path) && memory.Has(path.substr(0, path.rfind(L'\\'))))
                    memory.User(path, path == Work || path == Location ? Found::Folder : Found::File, L"two");
                ids = memory.UserIds();
            };
            try
            {
                const Outcome outcome = (program == Added ? Add : InstallVersion)(memory, L"two");
                memory.hookAt = 0;
                CHECK(memory.UserIds() == ids && !outcome.cleanupError);
                CHECK(upgrade || static_cast<bool>(outcome) == !memory.keys.empty());
                CHECK(!outcome || program == Added || IsVersion(memory, L"two"));
            }
            catch (const Crash &)
            {
                memory.hookAt = 0;
                memory.Drop(Work);
                const bool added = memory.InVariable(Location);
                const std::vector<std::wstring> lines = memory.keys.empty() ? std::vector<std::wstring>() : memory.keys[0].lines;
                const bool recorded = Holds(lines, L"P|added|" + Location);
                if (!memory.keys.empty())
                    CHECK(Remove(memory));
                if (added && !recorded)
                    memory.variable.clear();
            }
            if (!memory.keys.empty())
                CHECK(Remove(memory));
            CHECK(memory.UserIds() == ids);
            if (!changing || !path.empty())
            {
                for (const std::wstring &left : {Work, Work + L"\\p", Work + L"\\n"})
                {
                    if (memory.Has(left) && !memory.IsUser(left) && !memory.IsEmpty(left))
                        memory.nodes[left].user = true;
                }
                CHECK(IsRemoved(memory));
            }
        }
    }
}

/* The same rows for an upgrade with a crash at each step, and then a removal at once or an upgrade that finishes it */
static void
TestUpgrade(bool changing, bool finish)
{
    for (const Row &row : Rows)
    {
        if (!(row.programs & Package))
            continue;
        bool crashed = true;
        for (unsigned crash = 0; crashed; ++crash)
        {
            Memory memory;
            g_Case = std::wstring(row.name) + (finish ? L", upgrade, crash " : L", upgrade and removal, crash ") + std::to_wstring(crash);
            memory.moveChangesIdentity = changing;
            CHECK(InstallVersion(memory, L"one") && IsVersion(memory, L"one") && !memory.Has(Work));
            row.change(memory);
            const std::vector<unsigned> ids = memory.UserIds();
            memory.steps = 0;
            memory.crashAt = crash;
            crashed = crash == 0;
            bool unrecorded = false;
            try
            {
                CHECK(InstallVersion(memory, L"two") && IsVersion(memory, L"two"));
            }
            catch (const Crash &)
            {
                crashed = true;
                CHECK(memory.keys.size() == 1 && memory.UserIds() == ids);
                memory.Drop(Work);
                unrecorded = memory.InVariable(Location) && !Holds(memory.keys[0].lines, L"P|added|" + Location);
                memory.crashAt = 0;
                if (finish)
                    CHECK(InstallVersion(memory, L"two") && IsVersion(memory, L"two"));
            }
            memory.crashAt = 0;
            CHECK(memory.UserIds() == ids);
            CHECK(Remove(memory) && memory.UserIds() == ids && memory.keys.empty());
            if (unrecorded)
                memory.variable.erase(std::remove_if(memory.variable.begin(), memory.variable.end(), [](const auto &entry) { return !entry.second; }),
                                      memory.variable.end());
            CHECK(changing || IsRemoved(memory));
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
    memory.User(Command, Found::Link, At(L"a.exe"));
    const std::vector<unsigned> ids = memory.UserIds();
    CHECK(InstallVersion(memory, L"one") && IsVersion(memory, L"one"));
    CHECK(memory.IsUser(At(L"b.txt.old")) && memory.IsUser(At(L"b.txt.old2")) && memory.IsUser(At(L"b.txt.old3")) &&
          memory.IsUser(Command + L".old"));
    CHECK(memory.UserIds() == ids && memory.renamed.size() == 2 && Remove(memory) && memory.UserIds() == ids && !memory.Ours());

    for (const std::wstring &path : {At(L"b.txt"), At(L"sub"), Command})
    {
        Memory locked;
        g_Case = L"19 cannot be removed, upgrade: " + path;
        CHECK(InstallVersion(locked, L"one"));
        locked.locked = path;
        const Outcome outcome = InstallVersion(locked, L"two");
        CHECK(outcome.error == InUse && outcome.path == path && locked.keys.size() == 1 && locked.Has(path) && !locked.Has(Work));
        locked.locked.clear();
        CHECK(InstallVersion(locked, L"two") && IsVersion(locked, L"two") && Remove(locked) && !locked.Ours());
    }

    Memory shared;
    g_Case = L"8 folder of ours that held a user file during the upgrade";
    CHECK(InstallVersion(shared, L"one"));
    shared.User(At(L"sub\\mine"), Found::File);
    CHECK(InstallVersion(shared, L"two") && InstallVersion(shared, L"three") && shared.IsUser(At(L"sub\\mine")));
    shared.Drop(At(L"sub\\mine"));
    CHECK(Remove(shared) && !shared.Ours());

    Memory unsaved;
    g_Case = L"16 registration cannot be written, upgrade";
    CHECK(InstallVersion(unsaved, L"one"));
    unsaved.unsavable = true;
    CHECK(InstallVersion(unsaved, L"two").error == Denied && IsVersion(unsaved, L"one"));
    unsaved.unsavable = false;
    CHECK(Remove(unsaved) && !unsaved.Ours());

    g_Case = L"rollback that fails";
    unsaved.unfinishable = true;
    unsaved.locked = At(L"b.txt");
    const Outcome outcome = InstallVersion(unsaved, L"one");
    CHECK(outcome.error == Denied && outcome.cleanupError == InUse && outcome.cleanupPath == At(L"b.txt") && unsaved.keys.size() == 1);
    unsaved.locked.clear();
    CHECK(Remove(unsaved) && !unsaved.Ours());

    g_Case = L"14 foreign file in the work folder";
    WorkFolder work;
    CHECK(OpenWork(unsaved, Work, work));
    unsaved.User(Work + L"\\p\\mine", Found::File);
    unsaved.kept.clear();
    CHECK(CloseWork(unsaved, work) && unsaved.IsUser(Work + L"\\p\\mine") && !unsaved.Has(Work + L"\\n") && Holds(unsaved.kept, Work));
}

int
main(void)
{
    TestRecords();
    TestPathText();
    TestRemoval(Added);
    TestRemoval(Package);
    TestErrors();
    TestCollisions();
    TestRefusals();
    TestPathEntry();
    for (const bool changing : {false, true})
    {
        TestSteps(Added, false, changing);
        TestSteps(Package, false, changing);
        TestSteps(Package, true, changing);
        TestUpgrade(changing, false);
        TestUpgrade(changing, true);
    }
    TestAside();
    std::printf("%d failures\n", g_Failures);
    return g_Failures != 0;
}
