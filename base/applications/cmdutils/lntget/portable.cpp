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
#include "dropped.hpp"
#include "hash.hpp"
#include "installer.hpp"
#include "manifest.hpp"
#include "places.hpp"
#include "util.hpp"

#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <iterator>

namespace lntget
{

namespace
{

constexpr std::size_t MaximumPackageFiles = 200000;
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

Status CannotRemove(const Outcome &outcome)
{
    return Status::Fail(outcome.error, "cannot remove " + Utf8FromWide(outcome.path) + "; close the application and retry: " +
                                       WindowsErrorMessage(outcome.error));
}

Status CannotInstall(const Outcome &outcome)
{
    Status status = Status::Fail(outcome.error, "cannot install " + Utf8FromWide(outcome.path) + ": " + WindowsErrorMessage(outcome.error));
    if (outcome.cleanupError)
        status.message += "; the cleanup failed too: " + WindowsErrorMessage(outcome.cleanupError);
    return status;
}

/* The version is written last: until then the package counts as not upgraded */
class PackagePlaces : public FilePlaces
{
public:
    PackagePlaces(const PackageRecord &package, const ArpEntry &entry) : package_(package), entry_(entry) {}

    unsigned long Register(const OwnedFiles &owned) override
    {
        HKEY key = nullptr;
        DWORD disposition = 0;
        const LONG result = RegCreateKeyExW(Root(), SubKey().c_str(), 0, nullptr, 0, Access(), nullptr, &key, &disposition);
        if (result != ERROR_SUCCESS)
            return static_cast<DWORD>(result);
        if (disposition != REG_CREATED_NEW_KEY)
        {
            RegCloseKey(key);
            return ERROR_ALREADY_EXISTS;
        }
        const std::wstring uninstall = L"\"" + JoinPath(KnownFolder(CSIDL_SYSTEM), L"lntget.exe") +
                                       L"\" uninstall --product-code " + entry_.keyName;
        Status status = SetString(key, L"DisplayName", WideFromUtf8(package_.name));
        if (status) status = SetString(key, L"WinGetInstallerType", L"portable");
        if (status) status = SetString(key, L"WinGetPackageIdentifier", WideFromUtf8(package_.id));
        if (status) status = SetString(key, L"WinGetSourceIdentifier", WideFromUtf8(WinGetSourceIdentifier));
        if (status) status = SetString(key, L"UninstallString", uninstall);
        if (status) status = SetString(key, L"InstallLocation", owned.location);
        if (status) status = SetDword(key, L"InstallDirectoryCreated", owned.installDirectoryCreated ? 1 : 0);
        if (status) status = WriteRecords(key, owned);
        RegCloseKey(key);
        if (!status)
            Unregister();
        return status.code;
    }

    unsigned long SaveRecords(const OwnedFiles &owned) override
    {
        return Write([&owned](HKEY key) { return WriteRecords(key, owned); }).code;
    }

    unsigned long Unregister() override
    {
        return RemoveRegistration(entry_).code;
    }

    Status SaveCommands()
    {
        return Write([this](HKEY key) {
            const Status status = SetMultiString(key, L"LntGetSymlinks", entry_.symlinks);
            return status ? SetMultiString(key, L"LntGetPathEntries", entry_.pathEntries) : status;
        });
    }

    Status Complete(const std::wstring &target)
    {
        return Write([this, &target](HKEY key) {
            Status status = SetString(key, L"DisplayName", WideFromUtf8(package_.name));
            if (status) status = SetString(key, L"InstallDate", InstallDate());
            if (status) status = SetString(key, L"TargetFullPath", target);
            if (status && !entry_.symlinks.empty()) status = SetString(key, L"SymlinkFullPath", entry_.symlinks[0]);
            if (status) status = SetDword(key, L"InstallDirectoryCreated", entry_.installDirectoryCreated ? 1 : 0);
            if (status) status = SetDword(key, L"InstallDirectoryAddedToPath", entry_.pathEntries.empty() ? 0 : 1);
            if (status) status = SetString(key, L"DisplayVersion", WideFromUtf8(package_.version));
            return status;
        });
    }

private:
    template <typename Writer> Status Write(const Writer &writer)
    {
        HKEY key = nullptr;
        const LONG result = RegOpenKeyExW(Root(), SubKey().c_str(), 0, Access(), &key);
        if (result != ERROR_SUCCESS)
            return Status::Fail(static_cast<DWORD>(result), "cannot open the portable registration: " +
                                                            WindowsErrorMessage(static_cast<DWORD>(result)));
        const Status status = writer(key);
        RegCloseKey(key);
        return status;
    }
    HKEY Root() const { return entry_.machine ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER; }
    REGSAM Access() const { return KEY_SET_VALUE | (entry_.machine ? KEY_WOW64_64KEY : 0); }
    std::wstring SubKey() const { return std::wstring(ArpUninstallKey) + L"\\" + entry_.keyName; }

    const PackageRecord &package_;
    const ArpEntry &entry_;
};

bool PreviousInstallation(const ArpEntry &package, ArpEntry &previous)
{
    for (const ArpEntry &entry : EnumerateArpEntries())
    {
        if (entry.portable && entry.machine == package.machine && _wcsicmp(entry.keyName.c_str(), package.keyName.c_str()) == 0)
        {
            previous = entry;
            return true;
        }
    }
    return false;
}

} // namespace

Status CreateStartLink(const std::wstring &link, const std::wstring &target)
{
    const HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    IShellLinkW *shellLink = nullptr;
    IPersistFile *file = nullptr;
    HRESULT result = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW,
                                      reinterpret_cast<void **>(&shellLink));
    if (SUCCEEDED(result))
        result = shellLink->QueryInterface(IID_IPersistFile, reinterpret_cast<void **>(&file));
    if (SUCCEEDED(result))
        result = shellLink->SetPath(target.c_str());
    if (SUCCEEDED(result))
        result = shellLink->SetWorkingDirectory(ParentPath(target).c_str());
    if (SUCCEEDED(result))
        result = file->Save(link.c_str(), TRUE);
    if (file) file->Release();
    if (shellLink) shellLink->Release();
    if (SUCCEEDED(initialized)) CoUninitialize();
    return SUCCEEDED(result) ? Status::Ok() :
           Status::Fail(static_cast<DWORD>(result), "cannot create the Start menu link: " + WindowsErrorMessage(static_cast<DWORD>(result)));
}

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

Status StagePackage(const InstallerEntry &installer, const std::wstring &downloadPath, const std::wstring &staging,
                    std::vector<PortableLink> &links)
{
    if (AsciiEquals(installer.type, "zip"))
    {
        std::printf("Extracting archive...\n");
        const Status status = ExtractArchiveInto(downloadPath, staging);
        if (!status) return status;
        for (const NestedInstallerFile &file : installer.nestedFiles)
        {
            PortableLink link;
            link.target = RelativeNestedPath(file.relativePath);
            if (link.target.empty())
                return Status::Fail(ERROR_BAD_FORMAT, "the manifest names an invalid portable file: " + file.relativePath);
            if (!PathExists(JoinPath(staging, link.target)))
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
    if (!CopyFileW(downloadPath.c_str(), JoinPath(staging, link.target).c_str(), TRUE))
    {
        const DWORD error = GetLastError();
        return Status::Fail(error, "cannot copy " + Utf8FromWide(link.target) + " into the package: " + WindowsErrorMessage(error));
    }
    return Status::Ok();
}

/* A package may have another file with the name of the alias, which gives way as long as the package is not installed */
Status StageAlias(const std::wstring &staging, const PortableLink &link)
{
    if (!SafeAlias(link.alias))
        return Status::Fail(ERROR_BAD_FORMAT, "the manifest names an invalid command alias: " + Utf8FromWide(link.alias));
    const std::wstring target = JoinPath(staging, link.target);
    const std::wstring alias = JoinPath(ParentPath(target), link.alias);
    if (IsSamePath(alias, target))
        return Status::Ok();
    SetFileAttributesW(alias.c_str(), FILE_ATTRIBUTE_NORMAL);
    DeleteFileW(alias.c_str());
    if (CreateHardLinkW(alias.c_str(), target.c_str(), nullptr))
        return Status::Ok();
    TracePortable("hard link " + Utf8FromWide(alias) + " failed with " + DecimalString(GetLastError()) + "; copying instead");
    if (CopyFileW(target.c_str(), alias.c_str(), TRUE))
        return Status::Ok();
    const DWORD error = GetLastError();
    return Status::Fail(error, "cannot copy " + Utf8FromWide(link.alias) + " into the package: " + WindowsErrorMessage(error));
}

/* Each link is recorded before it is made and after its name is free */
Status InstallCommands(PackagePlaces &places, const std::vector<PortableLink> &links, const std::wstring &linksDirectory, ArpEntry &entry)
{
    const std::vector<std::wstring> previous = entry.symlinks;
    std::vector<std::wstring> made;
    for (const PortableLink &link : links)
    {
        const std::wstring target = JoinPath(entry.location, link.target);
        const std::wstring symlink = JoinPath(linksDirectory, link.alias);
        const Outcome outcome = FreeCommandName(places, symlink, entry.symlinks, entry.location);
        if (!outcome) return CannotInstall(outcome);
        if (!Holds(entry.symlinks, symlink))
            entry.symlinks.push_back(symlink);
        Status status = places.SaveCommands();
        if (!status) return status;
        const DWORD error = places.MakeCommandLink(symlink, target);
        if (!error)
        {
            if (!Holds(made, symlink))
                made.push_back(symlink);
            continue;
        }
        TracePortable("symbolic link " + Utf8FromWide(symlink) + " failed with " + DecimalString(error) +
                      "; adding the package directory to PATH");
        const std::wstring directory = ParentPath(target);
        if (!Holds(entry.pathEntries, directory))
            entry.pathEntries.push_back(directory);
        status = places.SaveCommands();
        if (status) status = AppendPathVariable(entry.machine, directory);
        if (!status) return status;
    }

    std::vector<std::wstring> unused;
    std::copy_if(previous.begin(), previous.end(), std::back_inserter(unused),
                 [&made](const std::wstring &symlink) { return !Holds(made, symlink); });
    const Outcome outcome = RemoveCommandLinks(places, unused, entry.location);
    if (!outcome) return CannotRemove(outcome);
    entry.symlinks = made;
    const Status status = places.SaveCommands();
    return status && !made.empty() ? AppendPathVariable(entry.machine, linksDirectory) : status;
}

Status InstallFromStaging(const PackageRecord &package, const InstallerEntry &installer, const std::wstring &downloadPath,
                          const std::wstring &linksDirectory, WorkFolder &work, ArpEntry &entry)
{
    std::vector<PortableLink> links;
    ProgramTree tree;
    tree.maximum = MaximumPackageFiles;
    Status status = StagePackage(installer, downloadPath, work.tree, links);
    for (std::size_t index = 0; status && index < links.size(); ++index)
        status = StageAlias(work.tree, links[index]);
    if (status) status = ListTree(work.tree, std::wstring(), tree);
    if (status && (tree.files.empty() || links.empty()))
        status = Status::Fail(ERROR_BAD_FORMAT, "the package has no program");
    if (status) status = RecordFiles(work.tree, tree.files[0], tree, entry);
    if (!status) return status;

    ArpEntry previous;
    PackagePlaces places(package, entry);
    const bool installed = PreviousInstallation(entry, previous);
    Found found = Found::Nothing;
    Outcome outcome{places.Look(entry.location, found), entry.location};
    if (outcome && found != Found::Nothing && found != Found::Folder)
        outcome.error = ERROR_ALREADY_EXISTS;
    if (outcome && found == Found::Nothing)
        outcome.error = places.MakeFolder(entry.location);
    if (!outcome) return CannotInstall(outcome);
    entry.installDirectoryCreated = found == Found::Nothing || (installed && previous.installDirectoryCreated);
    if (installed)
    {
        entry.symlinks = previous.symlinks;
        entry.pathEntries = previous.pathEntries;
        entry.startLink = previous.startLink;
        entry.startLinkRecord = previous.startLinkRecord;
    }
    outcome = ReplaceFiles(places, installed ? &previous : nullptr, entry, work);
    if (!outcome)
    {
        if (found == Found::Nothing)
            places.RemoveFolder(entry.location);
        return CannotInstall(outcome);
    }

    status = InstallCommands(places, links, linksDirectory, entry);
    if (status) status = places.Complete(JoinPath(entry.location, links[0].target));
    if (!status && !installed)
    {
        const Status undone = UninstallPortable(entry);
        if (!undone)
            status.message += "; the cleanup failed too: " + undone.message;
    }
    return status;
}

} // namespace

Status InstallPortable(const PackageRecord &package, const InstallerEntry &installer, const std::wstring &downloadPath,
                       bool machineScope)
{
    const std::wstring packages = PortableRoot(machineScope);
    const std::wstring linksDirectory = LinksDirectory(machineScope);
    Status status = EnsureDirectoryPath(packages);
    if (status) status = EnsureDirectoryPath(linksDirectory);
    if (!status) return status;

    ArpEntry entry;
    entry.portable = true;
    entry.machine = machineScope;
    entry.name = WideFromUtf8(package.name);
    entry.keyName = WideFromUtf8(PortableProductCode(package.id));
    entry.location = JoinPath(packages, entry.keyName);

    FilePlaces places;
    WorkFolder work;
    const Outcome opened = OpenWork(places, WorkPath(packages), work);
    status = opened ? InstallFromStaging(package, installer, downloadPath, linksDirectory, work, entry) : CannotInstall(opened);
    CloseWork(places, work);
    if (!status) return status;

    for (const std::wstring &symlink : entry.symlinks)
        std::printf("Command alias:  %s\n", Utf8FromWide(FileNamePart(symlink)).c_str());
    if (!entry.symlinks.empty() || !entry.pathEntries.empty())
        std::printf("PATH was updated; restart the shell to use the new command.\n");
    TracePortable("installed " + package.id + " into " + Utf8FromWide(entry.location));
    return Status::Ok();
}

Status RemoveRegistration(const ArpEntry &entry)
{
    const std::wstring subKey = std::wstring(ArpUninstallKey) + L"\\" + entry.keyName;
    const LONG result = RegDeleteKeyExW(entry.machine ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER, subKey.c_str(),
                                        entry.machine ? (entry.wow64View ? KEY_WOW64_32KEY : KEY_WOW64_64KEY) : 0, 0);
    if (result != ERROR_SUCCESS && result != ERROR_FILE_NOT_FOUND)
        return Status::Fail(static_cast<DWORD>(result), "cannot remove the portable registration: " + WindowsErrorMessage(static_cast<DWORD>(result)));
    return Status::Ok();
}

Status UninstallPortable(const ArpEntry &entry)
{
    assert(entry.portable);
    FilePlaces places;
    OwnedFiles owned = entry;
    if (_wcsnicmp(entry.keyName.c_str(), AddedKeyPrefix, wcslen(AddedKeyPrefix)) == 0)
        owned.installDirectoryCreated = true;
    if (!IsInside(owned.startLink, KnownFolder(CSIDL_PROGRAMS)))
        owned.startLink.clear();
    Outcome outcome = RemoveOwned(places, owned);
    if (outcome)
        outcome = RemoveCommandLinks(places, entry.symlinks, entry.location);
    if (!outcome) return CannotRemove(outcome);

    for (const std::wstring &directory : entry.pathEntries)
    {
        const Status status = RemovePathVariable(entry.machine, directory);
        if (!status) return status;
    }
    if (entry.installDirectoryAddedToPath && entry.pathEntries.empty() && !entry.location.empty())
    {
        const Status status = RemovePathVariable(entry.machine, entry.location);
        if (!status) return status;
    }
    if (!owned.location.empty() && PathExists(owned.location))
        std::printf("Kept the folder %s: it holds files that are changed or that lntget did not write.\n",
                    Utf8FromWide(owned.location).c_str());
    if (!owned.startLink.empty() && PathExists(owned.startLink))
        std::printf("Kept the link %s: it was changed.\n", Utf8FromWide(owned.startLink).c_str());
    for (const std::wstring &symlink : entry.symlinks)
    {
        if (PathExists(symlink))
            std::printf("Kept %s: it does not open this program.\n", Utf8FromWide(symlink).c_str());
    }
    const Status status = RemoveRegistration(entry);
    if (!status) return status;
    TracePortable("uninstalled " + entry.Identity());
    return Status::Ok();
}

namespace
{

bool HoldsText(const std::wstring &path, const std::string &text)
{
    std::vector<uint8_t> bytes;
    return ReadFileBytes(path, bytes, 64) && std::string(bytes.begin(), bytes.end()) == text;
}

bool WriteText(const std::wstring &path, const std::string &text)
{
    return static_cast<bool>(WriteFileBytes(path, std::vector<uint8_t>(text.begin(), text.end())));
}

/* The real file system without a registration */
class TestPlaces : public FilePlaces
{
public:
    unsigned long Register(const OwnedFiles &) override { return ERROR_SUCCESS; }
    unsigned long SaveRecords(const OwnedFiles &) override { return ERROR_SUCCESS; }
    unsigned long Unregister() override { return ERROR_SUCCESS; }
};

/* A version with the files a.txt, b.txt, sub\c.txt and its alias sub\d.txt */
bool InstallTestVersion(const std::wstring &root, const std::string &version, const ArpEntry *previous, ArpEntry &entry)
{
    TestPlaces places;
    WorkFolder work;
    ProgramTree tree;
    entry.location = JoinPath(root, L"package");
    const bool done = OpenWork(places, JoinPath(root, L"work"), work) &&
                      CreateDirectoryW(JoinPath(work.tree, L"sub").c_str(), nullptr) &&
                      WriteText(JoinPath(work.tree, L"a.txt"), version) && WriteText(JoinPath(work.tree, L"b.txt"), version) &&
                      WriteText(JoinPath(work.tree, L"sub\\c.txt"), version) && StageAlias(work.tree, {L"sub\\c.txt", L"d.txt"}) &&
                      ListTree(work.tree, std::wstring(), tree) && RecordFiles(work.tree, L"a.txt", tree, entry) &&
                      ReplaceFiles(places, previous, entry, work);
    CloseWork(places, work);
    return done && !PathExists(work.path);
}

/* An upgrade and a removal over files that the user changed, replaced or added, also with the contents of the new version */
bool TestUserFiles(const std::wstring &root)
{
    TestPlaces places;
    ArpEntry first, second;
    const std::wstring package = JoinPath(root, L"package");
    const std::wstring changed = JoinPath(package, L"a.txt"), folder = JoinPath(package, L"b.txt");
    const std::wstring inner = JoinPath(package, L"sub\\c.txt"), alias = JoinPath(package, L"sub\\d.txt");
    const std::wstring added = JoinPath(package, L"sub\\letter.txt");
    if (!CreateDirectoryW(package.c_str(), nullptr) || !WriteText(alias + L".txt", "mine") || !InstallTestVersion(root, "one", nullptr, first) ||
        !HoldsText(alias, "one") || !WriteText(changed, "own") || !DeleteFileW(folder.c_str()) ||
        !CreateDirectoryW(folder.c_str(), nullptr) || !WriteText(JoinPath(folder, L"letter.txt"), "mine") || !WriteText(added, "mine") ||
        !DeleteFileW(alias.c_str()) || !WriteText(alias, "two") || !WriteText(alias + L".old", "two") || !WriteText(alias + L".old2", "two"))
        return false;

    const auto kept = [&]() {
        return HoldsText(changed + L".old", "own") && HoldsText(JoinPath(folder + L".old", L"letter.txt"), "mine") &&
               HoldsText(added, "mine") && HoldsText(alias + L".old", "two") && HoldsText(alias + L".old2", "two") &&
               HoldsText(alias + L".old3", "two") && HoldsText(alias + L".txt", "mine");
    };
    if (!InstallTestVersion(root, "two", &first, second) || !HoldsText(changed, "two") || !HoldsText(folder, "two") ||
        !HoldsText(inner, "two") || !HoldsText(alias, "two") || !kept())
        return false;

    ArpEntry unknown = second;
    unknown.fileRecords.clear();
    if (!RemoveOwned(places, unknown) || !HoldsText(inner, "two"))
        return false;
    return RemoveOwned(places, second) && !PathExists(changed) && !PathExists(folder) && !PathExists(inner) && !PathExists(alias) && kept();
}

/* Without the right to make links, a package uses PATH and has none */
bool TestCommandLinks(const std::wstring &root)
{
    TestPlaces places;
    const std::wstring package = JoinPath(root, L"package"), own = JoinPath(root, L"own.exe"), other = JoinPath(root, L"other.exe");
    const DWORD error = places.MakeCommandLink(own, JoinPath(package, L"gone.exe"));
    if (error)
    {
        TracePortable("command links not tested: " + WindowsErrorMessage(error));
        return true;
    }
    if (places.MakeCommandLink(other, JoinPath(root, L"package2\\tool.exe")) || !places.MakeCommandLink(own, other))
        return false;
    return RemoveCommandLinks(places, {own, other}, package) && !PathExists(own) && PathExists(other);
}

} // namespace

Status RunPortableSelfTests()
{
    const std::wstring root = JoinPath(TemporaryDirectory(), L"lntget-selftest-" + DecimalWideString(GetCurrentProcessId()) + L"-" +
                                                             DecimalWideString(GetTickCount64()));
    if (!CreateDirectoryW(root.c_str(), nullptr))
        return Status::Fail(GetLastError(), "cannot create a folder for the portable package self-test");
    const bool kept = TestUserFiles(root);
    const bool linked = TestCommandLinks(root);
    DeleteDirectoryTree(root);
    if (!kept)
        return Status::Fail(ERROR_ASSERTION_FAILURE, "portable package user file self-test failed");
    if (!linked)
        return Status::Fail(ERROR_ASSERTION_FAILURE, "portable command link self-test failed");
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
    return Status::Ok();
}

} // namespace lntget
