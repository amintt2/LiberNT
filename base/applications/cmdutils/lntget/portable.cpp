/*
 * PROJECT:     LiberNT package manager
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Portable package installation in the WinGet layout
 * COPYRIGHT:   Copyright 2026 Ahmed Arif
 */

#define NOMINMAX
#include <windows.h>
#include <shlobj.h>

#include "portable.hpp"
#include "hash.hpp"
#include "installer.hpp"
#include "manifest.hpp"
#include "places.hpp"
#include "util.hpp"

#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstring>

namespace lntget
{

namespace
{

constexpr char WinGetSourceIdentifier[] = "Microsoft.Winget.Source_8wekyb3d8bbwe";

void TracePortable(const std::string &message)
{
    const std::string line = "[LNTGET:PORTABLE] " + message + "\n";
    OutputDebugStringA(line.c_str());
}

} // namespace

std::wstring KnownFolder(int folder)
{
    wchar_t path[MAX_PATH]{};
    if (FAILED(SHGetFolderPathW(nullptr, folder, nullptr, SHGFP_TYPE_CURRENT, path)))
        return std::wstring();
    return path;
}

namespace
{

std::wstring PortableRoot(bool machineScope)
{
    if (machineScope)
        return JoinPath(JoinPath(KnownFolder(CSIDL_PROGRAM_FILES), L"WinGet"), L"Packages");
    return JoinPath(JoinPath(JoinPath(KnownFolder(CSIDL_LOCAL_APPDATA), L"Microsoft"), L"WinGet"), L"Packages");
}

std::wstring LinksDirectory(bool machineScope)
{
    if (machineScope)
        return JoinPath(JoinPath(KnownFolder(CSIDL_PROGRAM_FILES), L"WinGet"), L"Links");
    return JoinPath(JoinPath(JoinPath(KnownFolder(CSIDL_LOCAL_APPDATA), L"Microsoft"), L"WinGet"), L"Links");
}

std::wstring WithExecutableExtension(std::wstring name)
{
    const std::size_t dot = name.rfind(L'.');
    if (dot == std::wstring::npos || _wcsicmp(name.c_str() + dot, L".exe") != 0)
        name += L".exe";
    return name;
}

std::wstring FileNamePart(const std::wstring &path)
{
    const std::size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? path : path.substr(slash + 1);
}

bool SafeAlias(const std::wstring &alias)
{
    return !alias.empty() && alias.find_first_of(L"\\/:*?\"<>|") == std::wstring::npos && alias != L"." && alias != L"..";
}

Status EnsureDirectoryPath(const std::wstring &path)
{
    if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES)
        return Status::Ok();
    const int result = SHCreateDirectoryExW(nullptr, path.c_str(), nullptr);
    if (result != ERROR_SUCCESS && result != ERROR_ALREADY_EXISTS && result != ERROR_FILE_EXISTS)
        return Status::Fail(static_cast<DWORD>(result), "cannot create " + Utf8FromWide(path) + ": " +
                            WindowsErrorMessage(static_cast<DWORD>(result)));
    return Status::Ok();
}

std::wstring RelativeNestedPath(const std::string &relativePath)
{
    std::wstring path = WideFromUtf8(relativePath);
    for (wchar_t &character : path)
    {
        if (character == L'/')
            character = L'\\';
    }
    while (path.size() >= 2 && path[0] == L'.' && path[1] == L'\\')
        path.erase(0, 2);
    if (path.empty() || path[0] == L'\\' || path.find(L':') != std::wstring::npos || path.find(L"..") != std::wstring::npos)
        return std::wstring();
    return path;
}

struct PortableLink
{
    std::wstring target;
    std::wstring alias;
};

} // namespace

Status SetString(HKEY key, const wchar_t *name, const std::wstring &value)
{
    const LONG result = RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE *>(value.c_str()),
                                       static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
    return result == ERROR_SUCCESS ? Status::Ok() :
           Status::Fail(static_cast<DWORD>(result), "cannot write the portable registration: " + WindowsErrorMessage(static_cast<DWORD>(result)));
}

Status SetDword(HKEY key, const wchar_t *name, DWORD value)
{
    const LONG result = RegSetValueExW(key, name, 0, REG_DWORD, reinterpret_cast<const BYTE *>(&value), sizeof(value));
    return result == ERROR_SUCCESS ? Status::Ok() :
           Status::Fail(static_cast<DWORD>(result), "cannot write the portable registration: " + WindowsErrorMessage(static_cast<DWORD>(result)));
}

Status SetMultiString(HKEY key, const wchar_t *name, const std::vector<std::wstring> &values)
{
    std::wstring data;
    for (const std::wstring &value : values)
    {
        data += value;
        data.push_back(L'\0');
    }
    data.push_back(L'\0');
    const LONG result = RegSetValueExW(key, name, 0, REG_MULTI_SZ, reinterpret_cast<const BYTE *>(data.data()),
                                       static_cast<DWORD>(data.size() * sizeof(wchar_t)));
    return result == ERROR_SUCCESS ? Status::Ok() :
           Status::Fail(static_cast<DWORD>(result), "cannot write the portable registration: " + WindowsErrorMessage(static_cast<DWORD>(result)));
}

std::wstring InstallDate()
{
    SYSTEMTIME now{};
    GetLocalTime(&now);
    wchar_t text[16]{};
    swprintf(text, ARRAYSIZE(text), L"%04u%02u%02u", now.wYear, now.wMonth, now.wDay);
    return text;
}

namespace
{

bool PathExists(const std::wstring &path)
{
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

bool PreviousInstallation(const Owned &owned, bool machineScope, ArpEntry &previous)
{
    for (const ArpEntry &entry : EnumerateArpEntries())
    {
        if (entry.portable && entry.machine == machineScope && !entry.wow64View && IsSamePath(entry.registration.path, owned.registration.path))
        {
            previous = entry;
            previous.shared = owned.shared;
            return true;
        }
    }
    return false;
}

} // namespace

std::string PortableProductCode(const std::string &packageId)
{
    std::string code = packageId + "_" + WinGetSourceIdentifier;
    for (char &character : code)
    {
        if (static_cast<unsigned char>(character) < 0x20 || std::strchr("\\/:*?\"<>|", character))
            character = '_';
    }
    return code;
}

namespace
{

Status StagePackage(const InstallerEntry &installer, const std::wstring &downloadPath, WorkFolder &work, std::vector<PortableLink> &links)
{
    if (AsciiEquals(installer.type, "zip"))
    {
        std::printf("Extracting archive...\n");
        const Status status = ExtractArchiveInto(downloadPath, work.tree, work.owned.objects);
        if (!status) return status;
        const std::vector<std::wstring> files = StagedFiles(work);
        for (const NestedInstallerFile &file : installer.nestedFiles)
        {
            PortableLink link;
            link.target = RelativeNestedPath(file.relativePath);
            if (link.target.empty())
                return Status::Fail(ERROR_BAD_FORMAT, "the manifest names an invalid portable file: " + file.relativePath);
            if (!Holds(files, link.target))
                return Status::Fail(ERROR_FILE_NOT_FOUND, "the archive does not contain " + file.relativePath);
            link.alias = WithExecutableExtension(file.portableCommandAlias.empty() ? FileNamePart(link.target) :
                                                 WideFromUtf8(file.portableCommandAlias));
            links.push_back(link);
        }
        return Status::Ok();
    }

    PortableLink link;
    link.target = WithExecutableExtension(FileNamePart(downloadPath));
    link.alias = WithExecutableExtension(installer.commands.empty() ? link.target : WideFromUtf8(installer.commands[0]));
    links.push_back(link);
    return CopyIntoWork(downloadPath, JoinPath(work.tree, link.target), work);
}

/* A package may have another file with the name of the alias, which gives way */
Status StageAlias(Places &places, WorkFolder &work, const PortableLink &link)
{
    if (!SafeAlias(link.alias))
        return Status::Fail(ERROR_BAD_FORMAT, "the manifest names an invalid command alias: " + Utf8FromWide(link.alias));
    const std::wstring target = JoinPath(work.tree, link.target);
    const std::wstring alias = JoinPath(ParentPath(target), link.alias);
    if (IsSamePath(alias, target))
        return Status::Ok();
    for (std::size_t index = 0; index < work.owned.objects.size(); ++index)
    {
        Removal removal = Removal::Removed;
        if (!IsSamePath(work.owned.objects[index].path, alias))
            continue;
        const Outcome outcome = RemoveObject(places, work.owned, work.owned.objects[index], removal);
        if (!outcome)
            return FailedOutcome("cannot replace", outcome);
        if (removal == Removal::Removed)
            work.owned.objects.erase(work.owned.objects.begin() + static_cast<std::ptrdiff_t>(index));
        break;
    }
    return LinkIntoWork(target, alias, work);
}

/* Without the right to make links, the folder of the command gets into PATH */
void PlanCommands(Places &places, WorkFolder &work, const std::vector<PortableLink> &links, const Owned &owned, const std::wstring &linksDirectory,
                  std::vector<Part> &plan, std::vector<std::wstring> &commands, std::vector<std::wstring> &pathEntries)
{
    for (const PortableLink &link : links)
    {
        const std::wstring target = JoinPath(owned.location, link.target), symlink = JoinPath(linksDirectory, link.alias);
        if (Holds(commands, symlink))
            continue;
        const Outcome outcome = AddLinkPart(places, work, symlink, target, plan);
        if (outcome)
        {
            commands.push_back(symlink);
            continue;
        }
        TracePortable("symbolic link " + Utf8FromWide(symlink) + " failed with " + DecimalString(outcome.error) +
                      "; adding the package directory to PATH");
        if (!Holds(pathEntries, ParentPath(target)))
            pathEntries.push_back(ParentPath(target));
    }
}

Status DescribePackage(HKEY key, const Owned &owned, const PackageRecord &package)
{
    const std::wstring uninstall = L"\"" + JoinPath(KnownFolder(CSIDL_SYSTEM), L"lntget.exe") + L"\" uninstall --product-code " +
                                   WideFromUtf8(PortableProductCode(package.id));
    Status status = SetString(key, L"WinGetInstallerType", L"portable");
    if (status) status = SetString(key, L"WinGetPackageIdentifier", WideFromUtf8(package.id));
    if (status) status = SetString(key, L"WinGetSourceIdentifier", WideFromUtf8(WinGetSourceIdentifier));
    if (status) status = SetString(key, L"UninstallString", uninstall);
    if (status) status = SetString(key, L"InstallLocation", owned.location);
    return status ? SetString(key, L"DisplayName", WideFromUtf8(package.name)) : status;
}

/* The version is written last: until then the package counts as not upgraded. The values of WinGet are for other programs only. */
Status FinishPackage(HKEY key, const Owned &owned, const PackageRecord &package, const std::wstring &target)
{
    const auto first = [&owned](Kind kind) {
        return std::find_if(owned.objects.begin(), owned.objects.end(), [kind](const Object &object) { return object.kind == kind; });
    };
    const bool created = std::any_of(owned.objects.begin(), owned.objects.end(), [&owned](const Object &object) {
        return object.kind == Kind::Folder && IsSamePath(object.path, owned.location);
    });
    Status status = SetString(key, L"DisplayName", WideFromUtf8(package.name));
    if (status) status = SetString(key, L"InstallDate", InstallDate());
    if (status) status = SetString(key, L"TargetFullPath", target);
    if (status && first(Kind::Link) != owned.objects.end()) status = SetString(key, L"SymlinkFullPath", first(Kind::Link)->path);
    if (status) status = SetDword(key, L"InstallDirectoryCreated", created ? 1 : 0);
    if (status) status = SetDword(key, L"InstallDirectoryAddedToPath", first(Kind::PathEntry) == owned.objects.end() ? 0 : 1);
    return status ? SetString(key, L"DisplayVersion", WideFromUtf8(package.version)) : status;
}

Status InstallFromStaging(const PackageRecord &package, const InstallerEntry &installer, const std::wstring &downloadPath, bool machineScope,
                          const std::wstring &linksDirectory, WorkFolder &work, Owned &owned)
{
    std::vector<PortableLink> links;
    std::vector<Part> plan;
    std::vector<std::wstring> commands, pathEntries;
    std::wstring target;
    unsigned long long bytes = 0;
    SystemPlaces places(machineScope, false, [&package](HKEY key, const Owned &described) { return DescribePackage(key, described, package); },
                        [&package, &target](HKEY key, const Owned &finished) { return FinishPackage(key, finished, package, target); });
    Status status = StagePackage(installer, downloadPath, work, links);
    for (std::size_t index = 0; status && index < links.size(); ++index)
        status = StageAlias(places, work, links[index]);
    if (status && links.empty())
        status = Status::Fail(ERROR_BAD_FORMAT, "the package has no program");
    if (status) status = PlanTree(places, work, owned.location, plan, bytes);
    if (!status) return status;
    target = JoinPath(owned.location, links[0].target);
    PlanCommands(places, work, links, owned, linksDirectory, plan, commands, pathEntries);
    ArpEntry previous;
    const bool installed = PreviousInstallation(owned, machineScope, previous);
    Outcome outcome = CheckInstall(places, installed ? &previous : nullptr, owned, plan, false);
    if (!outcome)
        return FailedOutcome("nothing was changed; cannot install", outcome);
    /* All packages share this entry, so it is not recorded for one of them and stays */
    if (!commands.empty())
        status = AppendPathVariable(machineScope, linksDirectory);
    if (!status) return status;

    outcome = InstallPackage(places, installed ? &previous : nullptr, owned, plan, pathEntries);
    if (!outcome)
        return FailedOutcome("close the application and retry; cannot install", outcome);
    for (const std::wstring &symlink : commands)
        std::printf("Command alias:  %s\n", Utf8FromWide(FileNamePart(symlink)).c_str());
    std::printf("PATH was updated; restart the shell to use the new command.\n");
    return Status::Ok();
}

} // namespace

Status InstallPortable(const PackageRecord &package, const InstallerEntry &installer, const std::wstring &downloadPath,
                       bool machineScope)
{
    const std::wstring packages = PortableRoot(machineScope);
    const std::wstring linksDirectory = LinksDirectory(machineScope);
    const std::wstring productCode = WideFromUtf8(PortableProductCode(package.id));
    Status status = EnsureDirectoryPath(packages);
    if (status) status = EnsureDirectoryPath(linksDirectory);
    if (!status) return status;

    Owned owned;
    owned.location = JoinPath(packages, productCode);
    owned.shared = {KnownFolder(CSIDL_PROGRAMS), linksDirectory};
    owned.registration.path = std::wstring(ArpUninstallKey) + L"\\" + productCode;
    SystemPlaces places;
    WorkFolder work;
    const Outcome opened = OpenWorkIn(places, packages, work);
    status = opened ? InstallFromStaging(package, installer, downloadPath, machineScope, linksDirectory, work, owned) :
                      FailedOutcome("cannot create", opened);
    CloseWorkFolder(places, work);
    if (status)
        TracePortable("installed " + package.id + " into " + Utf8FromWide(owned.location));
    return status;
}

/* A package of an older version has no records, so all but its registration stays */
Status UninstallPortable(const ArpEntry &entry)
{
    assert(entry.portable);
    SystemPlaces places(entry.machine, entry.wow64View);
    Owned owned = entry;
    owned.shared = {KnownFolder(CSIDL_PROGRAMS), LinksDirectory(entry.machine)};
    const Outcome outcome = Uninstall(places, owned);
    if (!outcome)
        return FailedOutcome("close the application and retry; cannot remove", outcome);
    if (!owned.location.empty() && PathExists(owned.location))
        std::printf("Kept the folder %s: %s.\n", Utf8FromWide(owned.location).c_str(),
                    owned.objects.empty() ? "an older version did not record which files, commands and PATH entries it made" :
                                            "it holds files that were added or changed later");
    for (const Object &object : owned.objects)
    {
        if (object.kind != Kind::PathEntry && !IsInside(object.path, owned.location) && !IsSamePath(object.path, owned.location) &&
            PathExists(object.path))
            std::printf("Kept the link %s: it was changed.\n", Utf8FromWide(object.path).c_str());
    }
    TracePortable("uninstalled " + entry.Identity());
    return Status::Ok();
}

namespace
{

bool WriteText(const std::wstring &path, const std::string &text)
{
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
    DWORD written = 0;
    if (file == INVALID_HANDLE_VALUE)
        return false;
    const bool done = WriteFile(file, text.data(), static_cast<DWORD>(text.size()), &written, nullptr) && written == text.size();
    CloseHandle(file);
    return done;
}

bool HoldsText(const std::wstring &path, const std::string &text)
{
    std::vector<uint8_t> bytes;
    return ReadFileBytes(path, bytes, 64) && std::string(bytes.begin(), bytes.end()) == text;
}

/* The disk is full after some of the moves */
class StoppedPlaces : public SystemPlaces
{
public:
    unsigned moves = ~0u;

    unsigned long Move(const Object &source, const std::wstring &target, std::wstring &record) override
    {
        return moves-- ? SystemPlaces::Move(source, target, record) : ERROR_DISK_FULL;
    }
};

/* All of it lies in one folder with a random name, and the registration has a random name too */
struct TestPackage
{
    std::wstring root, location, links, key;

    Owned Saved() const
    {
        Owned owned;
        HKEY opened = nullptr;
        owned.location = location;
        owned.shared = {links};
        owned.registration = {Kind::Registration, key, std::wstring()};
        if (RegOpenKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, KEY_READ, &opened) != ERROR_SUCCESS)
            return owned;
        owned.registration.record = ReadRegistration(opened);
        owned.objects = ReadObjects(opened);
        RegCloseKey(opened);
        return owned;
    }
};

/* A version with the files a.txt, b.txt, sub\c.txt and its alias sub\d.txt, and a command if this user may make links */
bool InstallTestVersion(const TestPackage &package, const std::string &version, bool upgrade, unsigned moves = ~0u)
{
    StoppedPlaces places;
    WorkFolder work;
    Owned owned = package.Saved();
    const Owned previous = owned;
    std::vector<Part> plan;
    std::vector<std::wstring> commands, pathEntries;
    unsigned long long bytes = 0;
    Object made;
    const std::wstring text = JoinPath(package.root, L"version.txt");
    bool done = WriteText(text, version) && OpenWorkIn(places, package.root, work) && !places.MakeFolder(JoinPath(work.tree, L"sub"), made);
    if (done)
        work.owned.objects.push_back(made);
    for (const wchar_t *name : {L"a.txt", L"b.txt", L"sub\\c.txt"})
        done = done && CopyIntoWork(text, JoinPath(work.tree, name), work);
    done = done && StageAlias(places, work, {L"sub\\c.txt", L"d.txt"}) && PlanTree(places, work, package.location, plan, bytes);
    if (done)
        PlanCommands(places, work, {{L"a.txt", L"a.exe"}}, owned, package.links, plan, commands, pathEntries);
    places.moves = moves;
    done = done && InstallPackage(places, upgrade ? &previous : nullptr, owned, plan, {});
    places.moves = ~0u;
    CloseWorkFolder(places, work);
    DeleteFileW(text.c_str());
    return done;
}

/* An upgrade and a removal over files that the user changed, replaced or added, also with the contents of the new version */
const char *TestUserFiles(const TestPackage &package, unsigned moves)
{
    SystemPlaces places;
    const std::wstring &root = package.location;
    const std::wstring changed = JoinPath(root, L"a.txt"), folder = JoinPath(root, L"b.txt"), inner = JoinPath(root, L"sub\\c.txt");
    const std::wstring alias = JoinPath(root, L"sub\\d.txt"), added = JoinPath(root, L"sub\\letter.txt"), command = JoinPath(package.links, L"a.exe");
    const std::wstring other = command + L".new";
    const auto replace = [](const std::wstring &path, const char *text) { return DeleteFileW(path.c_str()) && WriteText(path, text); };
    if (!InstallTestVersion(package, "one", false) || !HoldsText(changed, "one") || !HoldsText(alias, "one"))
        return "the first version is not installed";
    const bool linked = PathExists(command);
    if (!replace(changed, "two") || !DeleteFileW(folder.c_str()) || !CreateDirectoryW(folder.c_str(), nullptr) ||
        !WriteText(JoinPath(folder, L"letter.txt"), "mine") || !WriteText(added, "mine") || !WriteText(changed + L".old", "mine") ||
        (linked && (!CreateSymbolicLinkW(other.c_str(), changed.c_str(), SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE) ||
                    !DeleteFileW(command.c_str()) || !MoveFileW(other.c_str(), command.c_str()))))
        return "the files of the user are not made";

    const bool upgraded = InstallTestVersion(package, "two", true, moves);
    if (upgraded != (moves == ~0u) || (upgraded && (!HoldsText(folder, "two") || !HoldsText(inner, "two") || !HoldsText(alias, "two"))))
        return "the second version is not installed";
    if (!Uninstall(places, package.Saved()))
        return "the removal failed";
    const bool aside = PathExists(changed + L".old2"), folderAside = PathExists(folder + L".old"), linkAside = PathExists(command + L".old");
    if (!HoldsText(aside ? changed + L".old2" : changed, "two") || !HoldsText(changed + L".old", "mine") || !HoldsText(added, "mine") ||
        !HoldsText(JoinPath(folderAside ? folder + L".old" : folder, L"letter.txt"), "mine") || (linked && !PathExists(linkAside ? command + L".old" : command)))
        return "something of the user is gone";
    if (PathExists(inner) || PathExists(alias) || (aside && PathExists(changed)) || (folderAside && PathExists(folder)) ||
        (linkAside && PathExists(command)) || !package.Saved().registration.record.empty())
        return "something of the package is left";

    for (const std::wstring &path : {changed, changed + L".old", changed + L".old2", folder + L"\\letter.txt", folder + L".old\\letter.txt", added,
                                     command, command + L".old"})
        DeleteFileW(path.c_str());
    for (const std::wstring &path : {folder, folder + L".old", JoinPath(root, L"sub"), root})
        RemoveDirectoryW(path.c_str());
    return PathExists(root) ? "a folder of the package has something else in it" : nullptr;
}

/* The user moved the package and left a link. The upgrade is refused, and the command still works. */
const char *TestRelocated(const TestPackage &package)
{
    SystemPlaces places;
    const std::wstring moved = package.location + L"2", command = JoinPath(package.links, L"a.exe");
    const auto lines = [&package]() {
        const Owned saved = package.Saved();
        std::wstring text = saved.registration.record;
        for (const Object &object : saved.objects)
            text += L"\n" + EncodeObject(object);
        return text;
    };
    if (!InstallTestVersion(package, "one", false))
        return "the version to move is not installed";
    const bool linked = PathExists(command);
    const std::wstring before = lines();
    if (!MoveFileW(package.location.c_str(), moved.c_str()))
        return "the package is not moved";
    const bool link = CreateSymbolicLinkW(package.location.c_str(), moved.c_str(),
                                          SYMBOLIC_LINK_FLAG_DIRECTORY | SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE);
    if (!link && !WriteText(package.location, "mine"))
        return "there is nothing in the place of the package";
    const bool upgraded = InstallTestVersion(package, "two", true);
    const bool same = lines() == before && PathExists(command) == linked && HoldsText(JoinPath(moved, L"a.txt"), "one") &&
                      (!link || !linked || HoldsText(command, "one"));
    if (!(link ? RemoveDirectoryW(package.location.c_str()) : DeleteFileW(package.location.c_str())) ||
        !MoveFileW(moved.c_str(), package.location.c_str()))
        return "the package is not moved back";
    if (upgraded || !same)
        return "a refused upgrade changed something";
    if (!Uninstall(places, package.Saved()) || PathExists(command) || PathExists(package.location))
        return "the records do not fit after a refused upgrade";
    return nullptr;
}

Status TestPackages()
{
    SystemPlaces places;
    WorkFolder work;
    const Outcome outcome = OpenWorkIn(places, TemporaryDirectory(), work);
    const char *failure = outcome ? nullptr : "no folder";
    if (outcome)
    {
        TestPackage package;
        package.root = work.tree;
        package.location = JoinPath(work.tree, L"package");
        package.links = work.parts;
        package.key = L"Software\\lntget-test" + work.owned.location.substr(work.owned.location.rfind(L'-'));
        for (const unsigned moves : {~0u, 0u, 1u, 3u})
            failure = failure ? failure : TestUserFiles(package, moves);
        failure = failure ? failure : TestRelocated(package);
    }
    CloseWorkFolder(places, work);
    return failure ? Status::Fail(ERROR_ASSERTION_FAILURE, std::string("portable package self-test failed: ") + failure) : Status::Ok();
}

} // namespace

Status RunPortableSelfTests()
{
    if (PortableProductCode("Rufus.Rufus") != "Rufus.Rufus_Microsoft.Winget.Source_8wekyb3d8bbwe")
        return Status::Fail(ERROR_ASSERTION_FAILURE, "portable product code self-test failed");
    if (WithExecutableExtension(L"tool") != L"tool.exe" || WithExecutableExtension(L"Tool.EXE") != L"Tool.EXE" ||
        WithExecutableExtension(L"tool-1.2") != L"tool-1.2.exe")
        return Status::Fail(ERROR_ASSERTION_FAILURE, "portable alias extension self-test failed");
    if (!IsInside(L"C:\\P\\pkg\\tool.exe", L"C:\\P\\pkg") || IsInside(L"C:\\P\\pkg", L"C:\\P\\pkg") ||
        IsInside(L"C:\\P\\pkg2\\tool.exe", L"C:\\P\\pkg") || IsInside(L"C:\\P\\pkg\\..\\x", L"C:\\P\\pkg") || IsInside(L"C:\\P\\pkg\\a\\..", L"C:\\P\\pkg") ||
        !IsInside(L"C:\\P\\pkg\\..x", L"C:\\P\\pkg") ||
        IsInside(L"C:\\Users", L""))
        return Status::Fail(ERROR_ASSERTION_FAILURE, "portable package containment self-test failed");
    if (RelativeNestedPath(".\\bin/tool.exe") != L"bin\\tool.exe" || !RelativeNestedPath("..\\tool.exe").empty() ||
        !RelativeNestedPath("C:\\tool.exe").empty() || SafeAlias(L"..\\x.exe") || !SafeAlias(L"tool.exe"))
        return Status::Fail(ERROR_ASSERTION_FAILURE, "portable path validation self-test failed");
    return TestPackages();
}

} // namespace lntget
