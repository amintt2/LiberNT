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
#include "util.hpp"

#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstring>

namespace lntget
{

namespace
{

constexpr unsigned MaximumKeptVersions = 1000;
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

bool InsidePackage(const std::wstring &path, const std::wstring &directory)
{
    return !directory.empty() && path.size() > directory.size() + 1 &&
           _wcsnicmp(path.c_str(), directory.c_str(), directory.size()) == 0 && path[directory.size()] == L'\\' &&
           (path + L"\\").find(L"\\..\\", directory.size()) == std::wstring::npos && path.find(L'/') == std::wstring::npos;
}

/* The user may have put a link in place of a folder of the program: what is behind it is not the program's */
bool BehindLink(const std::wstring &path, const std::wstring &directory)
{
    for (std::size_t slash = path.find(L'\\', directory.size() + 1); slash != std::wstring::npos; slash = path.find(L'\\', slash + 1))
    {
        const DWORD attributes = GetFileAttributesW(path.substr(0, slash).c_str());
        if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
            return true;
    }
    return false;
}

void RemoveEmptyFolders(std::vector<std::wstring> folders, const std::wstring &directory)
{
    std::sort(folders.begin(), folders.end(),
              [](const std::wstring &left, const std::wstring &right) { return left.size() > right.size(); });
    for (const std::wstring &folder : folders)
    {
        const DWORD attributes = GetFileAttributesW(folder.c_str());
        if (attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
            InsidePackage(folder, directory) && !BehindLink(folder, directory))
            RemoveDirectoryW(folder.c_str());
    }
}

/* A null target reads the link, any other one writes it */
HRESULT UseStartLink(const std::wstring &link, const std::wstring *target, std::wstring &current)
{
    const HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    IShellLinkW *shellLink = nullptr;
    IPersistFile *file = nullptr;
    wchar_t path[MAX_PATH]{};
    HRESULT result = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW,
                                      reinterpret_cast<void **>(&shellLink));
    if (SUCCEEDED(result))
        result = shellLink->QueryInterface(IID_IPersistFile, reinterpret_cast<void **>(&file));
    if (SUCCEEDED(result) && target)
    {
        result = shellLink->SetPath(target->c_str());
        if (SUCCEEDED(result))
            result = shellLink->SetWorkingDirectory(ParentPath(*target).c_str());
        if (SUCCEEDED(result))
            result = file->Save(link.c_str(), TRUE);
    }
    else if (SUCCEEDED(result))
    {
        result = file->Load(link.c_str(), STGM_READ);
        if (SUCCEEDED(result))
            result = shellLink->GetPath(path, ARRAYSIZE(path), nullptr, SLGP_RAWPATH);
        current = path;
    }
    if (file) file->Release();
    if (shellLink) shellLink->Release();
    if (SUCCEEDED(initialized)) CoUninitialize();
    return result;
}

/* Another target means that the user made it a link of their own */
Status RemoveStartLink(const ArpEntry &entry)
{
    std::wstring target;
    if (entry.startLink.empty() || entry.files.empty() || !PathExists(entry.startLink))
        return Status::Ok();
    if (!InsidePackage(entry.startLink, KnownFolder(CSIDL_PROGRAMS)) ||
        FAILED(UseStartLink(entry.startLink, nullptr, target)) || _wcsicmp(target.c_str(), entry.files[0].c_str()) != 0)
    {
        TracePortable("keeping " + Utf8FromWide(entry.startLink) + ", which does not open this program");
        return Status::Ok();
    }
    if (!DeleteFileW(entry.startLink.c_str()))
    {
        const DWORD error = GetLastError();
        return Status::Fail(error, "cannot remove " + Utf8FromWide(entry.startLink) + ": " + WindowsErrorMessage(error));
    }
    return Status::Ok();
}

Status CannotRemove(const std::wstring &path, DWORD error)
{
    return Status::Fail(error, "cannot remove " + Utf8FromWide(path) + "; close the application and retry: " + WindowsErrorMessage(error));
}

/* One handle for the check and the removal: no other file can take the place of the checked one */
Status RemoveIfUnchanged(HANDLE file, const std::wstring &path, const std::wstring &record)
{
    BY_HANDLE_FILE_INFORMATION information{};
    std::wstring current;
    if (!GetFileInformationByHandle(file, &information))
        return CannotRemove(path, GetLastError());
    if (information.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
        return Status::Ok();
    const Status status = ReadFileRecord(file, current);
    if (!status) return status;
    if (current != record)
    {
        TracePortable("keeping " + Utf8FromWide(path) + ", which was changed");
        return Status::Ok();
    }

    FILE_BASIC_INFO attributes{};
    const bool readOnly = (information.dwFileAttributes & FILE_ATTRIBUTE_READONLY) != 0;
    attributes.FileAttributes = FILE_ATTRIBUTE_NORMAL;
    if (readOnly && !SetFileInformationByHandle(file, FileBasicInfo, &attributes, sizeof(attributes)))
        return CannotRemove(path, GetLastError());
    FILE_DISPOSITION_INFO disposition{};
    disposition.DeleteFile = TRUE;
    if (SetFileInformationByHandle(file, FileDispositionInfo, &disposition, sizeof(disposition)))
        return Status::Ok();
    const DWORD error = GetLastError();
    attributes.FileAttributes = information.dwFileAttributes;
    if (readOnly)
        SetFileInformationByHandle(file, FileBasicInfo, &attributes, sizeof(attributes));
    return CannotRemove(path, error);
}

bool IsAbsent(DWORD error)
{
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
}

Status RemoveAddedFile(const std::wstring &path, const std::wstring &record)
{
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES)
    {
        const DWORD error = GetLastError();
        return IsAbsent(error) ? Status::Ok() : CannotRemove(path, error);
    }
    if (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
    {
        TracePortable("keeping " + Utf8FromWide(path) + ", which took the place of a file");
        return Status::Ok();
    }
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ | DELETE | FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                              FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE)
    {
        const DWORD error = GetLastError();
        return IsAbsent(error) ? Status::Ok() : CannotRemove(path, error);
    }
    const Status status = RemoveIfUnchanged(file, path, record);
    CloseHandle(file);
    return status;
}

/* Only files that lntget wrote and that are unchanged go, and only folders that are empty then */
Status RemoveRecordedFiles(const ArpEntry &entry)
{
    if (entry.location.empty())
        return Status::Ok();
    const DWORD attributes = GetFileAttributesW(entry.location.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES)
    {
        const DWORD error = GetLastError();
        return IsAbsent(error) ? Status::Ok() : CannotRemove(entry.location, error);
    }
    if (!(attributes & FILE_ATTRIBUTE_DIRECTORY) || (attributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
        entry.files.size() != entry.fileRecords.size())
    {
        TracePortable("keeping everything in " + Utf8FromWide(entry.location) + ": its files have no record");
        return Status::Ok();
    }
    for (std::size_t index = 0; index < entry.files.size(); ++index)
    {
        if (!InsidePackage(entry.files[index], entry.location) || BehindLink(entry.files[index], entry.location))
        {
            TracePortable("keeping the recorded file " + Utf8FromWide(entry.files[index]) + " outside the program");
            continue;
        }
        const Status status = RemoveAddedFile(entry.files[index], entry.fileRecords[index]);
        if (!status) return status;
    }
    RemoveEmptyFolders(entry.folders, entry.location);
    return Status::Ok();
}

bool PreviousInstallation(bool machineScope, const std::string &productCode, ArpEntry &previous)
{
    const std::wstring keyName = WideFromUtf8(productCode);
    for (const ArpEntry &entry : EnumerateArpEntries())
    {
        if (entry.portable && entry.machine == machineScope && _wcsicmp(entry.keyName.c_str(), keyName.c_str()) == 0)
        {
            previous = entry;
            return true;
        }
    }
    return false;
}

Status RecordOf(const std::wstring &path, std::wstring &record)
{
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE)
    {
        const DWORD error = GetLastError();
        return Status::Fail(error, "cannot read " + Utf8FromWide(path) + ": " + WindowsErrorMessage(error));
    }
    const Status status = ReadFileRecord(file, record);
    CloseHandle(file);
    return status;
}

bool HasRecord(const std::wstring &path, const std::wstring &record)
{
    std::wstring current;
    const DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) &&
           RecordOf(path, current) && current == record;
}

/* What the user changed or added gets a free name beside the new file */
Status SetAside(const std::wstring &path)
{
    for (unsigned number = 1; number <= MaximumKeptVersions; ++number)
    {
        const std::wstring kept = path + L".old" + (number == 1 ? std::wstring() : DecimalWideString(number));
        if (MoveFileExW(path.c_str(), kept.c_str(), 0))
        {
            std::printf("Kept %s as %s\n", Utf8FromWide(path).c_str(), Utf8FromWide(kept).c_str());
            return Status::Ok();
        }
        const DWORD error = GetLastError();
        if (error != ERROR_ALREADY_EXISTS && error != ERROR_FILE_EXISTS)
            return CannotRemove(path, error);
    }
    return CannotRemove(path, ERROR_ALREADY_EXISTS);
}

/* The records belong to the files of the tree in the order of the entry */
Status PlaceFiles(const std::wstring &staging, const ArpEntry &entry)
{
    for (const std::wstring &folder : entry.folders)
    {
        const DWORD attributes = GetFileAttributesW(folder.c_str());
        if (attributes != INVALID_FILE_ATTRIBUTES)
        {
            if ((attributes & FILE_ATTRIBUTE_DIRECTORY) && !(attributes & FILE_ATTRIBUTE_REPARSE_POINT))
                continue;
            const Status status = SetAside(folder);
            if (!status) return status;
        }
        if (!CreateDirectoryW(folder.c_str(), nullptr))
        {
            const DWORD error = GetLastError();
            return Status::Fail(error, "cannot create " + Utf8FromWide(folder) + ": " + WindowsErrorMessage(error));
        }
    }
    for (std::size_t index = 0; index < entry.files.size(); ++index)
    {
        const std::wstring &file = entry.files[index];
        if (HasRecord(file, entry.fileRecords[index]))
            continue;
        if (PathExists(file))
        {
            const Status status = SetAside(file);
            if (!status) return status;
        }
        if (!MoveFileExW(JoinPath(staging, file.substr(entry.location.size() + 1)).c_str(), file.c_str(), MOVEFILE_WRITE_THROUGH))
        {
            const DWORD error = GetLastError();
            return Status::Fail(error, "cannot move " + Utf8FromWide(FileNamePart(file)) + " into the package: " + WindowsErrorMessage(error));
        }
    }
    return Status::Ok();
}

Status LinkAlias(const std::wstring &target, const std::wstring &link, ArpEntry &entry)
{
    std::wstring record;
    if (_wcsicmp(link.c_str(), target.c_str()) == 0)
        return Status::Ok();
    Status status = RecordOf(target, record);
    if (!status) return status;
    std::size_t index = 0;
    while (index < entry.files.size() && _wcsicmp(entry.files[index].c_str(), link.c_str()) != 0)
        ++index;
    if (!HasRecord(link, record))
    {
        if (index < entry.files.size())
            status = RemoveAddedFile(link, entry.fileRecords[index]);
        if (status && PathExists(link))
            status = SetAside(link);
        if (!status) return status;
        if (!CreateHardLinkW(link.c_str(), target.c_str(), nullptr))
        {
            TracePortable("hard link " + Utf8FromWide(link) + " failed with " + DecimalString(GetLastError()) + "; copying instead");
            if (!CopyFileW(target.c_str(), link.c_str(), TRUE))
            {
                const DWORD error = GetLastError();
                return Status::Fail(error, "cannot copy " + Utf8FromWide(FileNamePart(link)) + " into the package: " + WindowsErrorMessage(error));
            }
        }
    }
    if (index == entry.files.size())
    {
        entry.files.push_back(link);
        entry.fileRecords.push_back(record);
    }
    entry.fileRecords[index] = record;
    return Status::Ok();
}

/* A command link holds no data, but a file of the user may have its name */
Status RemoveCommandLink(const std::wstring &link, bool &there)
{
    const DWORD attributes = GetFileAttributesW(link.c_str());
    there = attributes != INVALID_FILE_ATTRIBUTES;
    if (!there || !(attributes & FILE_ATTRIBUTE_REPARSE_POINT) || (attributes & FILE_ATTRIBUTE_DIRECTORY))
        return Status::Ok();
    there = false;
    return DeleteFileW(link.c_str()) ? Status::Ok() : CannotRemove(link, GetLastError());
}

} // namespace

Status CreateStartLink(const std::wstring &link, const std::wstring &target)
{
    std::wstring ignored;
    const HRESULT result = UseStartLink(link, &target, ignored);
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

Status InstallPortable(const PackageRecord &package, const InstallerEntry &installer, const std::wstring &downloadPath,
                       bool machineScope)
{
    const std::string productCode = PortableProductCode(package.id);
    const std::wstring installDirectory = JoinPath(PortableRoot(machineScope), WideFromUtf8(productCode));
    const std::wstring linksDirectory = LinksDirectory(machineScope);
    const bool directoryExisted = GetFileAttributesW(installDirectory.c_str()) != INVALID_FILE_ATTRIBUTES;
    Status status = EnsureDirectoryPath(installDirectory);
    if (!status) return status;
    status = EnsureDirectoryPath(linksDirectory);
    if (!status) return status;

    ArpEntry previous;
    const bool previousInstalled = PreviousInstallation(machineScope, productCode, previous);
    const bool directoryCreated = !directoryExisted || (previousInstalled && previous.installDirectoryCreated);
    std::vector<PortableLink> links;
    ArpEntry entry;
    ProgramTree tree;
    tree.maximum = MaximumPackageFiles;
    entry.location = installDirectory;
    const std::wstring staging = installDirectory + L".lntget-new";
    if (AsciiEquals(installer.type, "zip"))
    {
        std::printf("Extracting archive...\n");
        status = ExtractArchiveInto(downloadPath, staging);
        for (std::size_t index = 0; status && index < installer.nestedFiles.size(); ++index)
        {
            const NestedInstallerFile &file = installer.nestedFiles[index];
            const std::wstring relative = RelativeNestedPath(file.relativePath);
            PortableLink link;
            link.target = JoinPath(installDirectory, relative);
            link.alias = WithExecutableExtension(file.portableCommandAlias.empty() ? FileNamePart(relative) :
                                                 WideFromUtf8(file.portableCommandAlias));
            links.push_back(link);
            if (relative.empty())
                status = Status::Fail(ERROR_BAD_FORMAT, "the manifest names an invalid portable file: " + file.relativePath);
            else if (!PathExists(JoinPath(staging, relative)))
                status = Status::Fail(ERROR_FILE_NOT_FOUND, "the archive does not contain " + file.relativePath);
        }
    }
    else
    {
        PortableLink link;
        const std::wstring fileName = WithExecutableExtension(FileNamePart(downloadPath));
        link.target = JoinPath(installDirectory, fileName);
        link.alias = WithExecutableExtension(installer.commands.empty() ? fileName : WideFromUtf8(installer.commands[0]));
        links.push_back(link);
        DeleteDirectoryTree(staging);
        if (!CreateDirectoryW(staging.c_str(), nullptr) || !CopyFileW(downloadPath.c_str(), JoinPath(staging, fileName).c_str(), TRUE))
        {
            const DWORD error = GetLastError();
            status = Status::Fail(error, "cannot copy " + Utf8FromWide(fileName) + " into the package: " + WindowsErrorMessage(error));
        }
    }
    for (std::size_t index = 0; status && index < links.size(); ++index)
    {
        if (!SafeAlias(links[index].alias))
            status = Status::Fail(ERROR_BAD_FORMAT, "the manifest names an invalid command alias: " + Utf8FromWide(links[index].alias));
    }
    if (status) status = ListTree(staging, std::wstring(), tree);
    if (status && tree.files.empty())
        status = Status::Fail(ERROR_BAD_FORMAT, "the package has no files");
    if (status) status = RecordFiles(staging, tree.files[0], tree, entry);
    /* Without a record, the files of the previous version stay under another name */
    if (status && previousInstalled) status = RemoveRecordedFiles(previous);
    if (status) status = EnsureDirectoryPath(installDirectory);
    if (status) status = PlaceFiles(staging, entry);
    DeleteDirectoryTree(staging);
    if (!status) return status;

    std::vector<std::wstring> pathEntries;
    std::vector<std::wstring> symlinks;
    std::wstring firstTarget;
    for (const PortableLink &link : links)
    {
        bool there = false;
        status = LinkAlias(link.target, JoinPath(ParentPath(link.target), link.alias), entry);
        if (!status) return status;
        if (firstTarget.empty()) firstTarget = link.target;
        const std::wstring symlink = JoinPath(linksDirectory, link.alias);
        status = RemoveCommandLink(symlink, there);
        if (status && there) status = SetAside(symlink);
        if (!status) return status;
        if (CreateSymbolicLinkW(symlink.c_str(), link.target.c_str(), SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE))
        {
            symlinks.push_back(symlink);
            continue;
        }
        TracePortable("symbolic link " + Utf8FromWide(symlink) + " failed with " + DecimalString(GetLastError()) +
                      "; adding the package directory to PATH");
        const std::wstring directory = ParentPath(link.target);
        status = AppendPathVariable(machineScope, directory);
        if (!status) return status;
        if (std::find_if(pathEntries.begin(), pathEntries.end(),
                         [&directory](const std::wstring &entry) { return _wcsicmp(entry.c_str(), directory.c_str()) == 0; }) == pathEntries.end())
            pathEntries.push_back(directory);
    }
    if (!symlinks.empty())
    {
        status = AppendPathVariable(machineScope, linksDirectory);
        if (!status) return status;
    }

    HKEY key = nullptr;
    const std::wstring subKey = std::wstring(ArpUninstallKey) + L"\\" + WideFromUtf8(productCode);
    const LONG result = RegCreateKeyExW(machineScope ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER, subKey.c_str(), 0, nullptr, 0,
                                        KEY_SET_VALUE | (machineScope ? KEY_WOW64_64KEY : 0), nullptr, &key, nullptr);
    if (result != ERROR_SUCCESS)
        return Status::Fail(static_cast<DWORD>(result), "cannot register the portable package: " + WindowsErrorMessage(static_cast<DWORD>(result)));
    const std::wstring uninstall = L"\"" + JoinPath(KnownFolder(CSIDL_SYSTEM), L"lntget.exe") +
                                   L"\" uninstall --product-code " + WideFromUtf8(productCode);
    status = SetString(key, L"DisplayName", WideFromUtf8(package.name));
    if (status) status = SetString(key, L"DisplayVersion", WideFromUtf8(package.version));
    if (status) status = SetString(key, L"InstallDate", InstallDate());
    if (status) status = SetString(key, L"UninstallString", uninstall);
    if (status) status = SetString(key, L"WinGetInstallerType", L"portable");
    if (status) status = SetString(key, L"WinGetPackageIdentifier", WideFromUtf8(package.id));
    if (status) status = SetString(key, L"WinGetSourceIdentifier", WideFromUtf8(WinGetSourceIdentifier));
    if (status) status = SetString(key, L"InstallLocation", installDirectory);
    if (status) status = SetString(key, L"TargetFullPath", firstTarget);
    if (status && !symlinks.empty()) status = SetString(key, L"SymlinkFullPath", symlinks[0]);
    if (status) status = SetMultiString(key, L"LntGetSymlinks", symlinks);
    if (status) status = SetMultiString(key, L"LntGetPathEntries", pathEntries);
    if (status) status = SetMultiString(key, L"LntGetFiles", entry.files);
    if (status) status = SetMultiString(key, L"LntGetFileRecords", entry.fileRecords);
    if (status) status = SetMultiString(key, L"LntGetFolders", entry.folders);
    if (status) status = SetDword(key, L"InstallDirectoryCreated", directoryCreated ? 1 : 0);
    if (status) status = SetDword(key, L"InstallDirectoryAddedToPath", pathEntries.empty() ? 0 : 1);
    RegCloseKey(key);
    if (!status) return status;
    for (const std::wstring &symlink : symlinks)
        std::printf("Command alias:  %s\n", Utf8FromWide(FileNamePart(symlink)).c_str());
    if (!symlinks.empty() || !pathEntries.empty())
        std::printf("PATH was updated; restart the shell to use the new command.\n");
    TracePortable("installed " + package.id + " into " + Utf8FromWide(installDirectory));
    return Status::Ok();
}

Status ReadFileRecord(HANDLE file, std::wstring &record)
{
    LARGE_INTEGER size{};
    uint8_t digest[32]{};
    if (!GetFileSizeEx(file, &size))
    {
        const DWORD error = GetLastError();
        return Status::Fail(error, "cannot read the size of a file: " + WindowsErrorMessage(error));
    }
    const Status status = HashFileSha256(file, digest);
    if (status)
        record = DecimalWideString(static_cast<unsigned long long>(size.QuadPart)) + L":" + WideFromUtf8(HexLower(digest, sizeof(digest)));
    return status;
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
    Status status = RemoveRecordedFiles(entry);
    if (status) status = RemoveStartLink(entry);
    if (!status) return status;
    for (const std::wstring &symlink : entry.symlinks)
    {
        bool there = false;
        status = RemoveCommandLink(symlink, there);
        if (!status) return status;
        if (there)
            TracePortable("keeping " + Utf8FromWide(symlink) + ", which is no link");
    }
    for (const std::wstring &directory : entry.pathEntries)
    {
        status = RemovePathVariable(entry.machine, directory);
        if (!status) return status;
    }
    if (entry.installDirectoryAddedToPath && entry.pathEntries.empty() && !entry.location.empty())
    {
        status = RemovePathVariable(entry.machine, entry.location);
        if (!status) return status;
    }
    const DWORD attributes = entry.location.empty() ? INVALID_FILE_ATTRIBUTES : GetFileAttributesW(entry.location.c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES && entry.installDirectoryCreated && !(attributes & FILE_ATTRIBUTE_REPARSE_POINT))
        RemoveDirectoryW(entry.location.c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES && PathExists(entry.location))
        std::printf("Kept the folder %s: it holds files that are changed or that lntget did not write.\n",
                    Utf8FromWide(entry.location).c_str());
    status = RemoveRegistration(entry);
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

/* A version with the files a.txt, b.txt, sub\c.txt and sub\d.txt */
bool StageVersion(const std::wstring &staging, const std::string &version, ArpEntry &entry)
{
    ProgramTree tree;
    return CreateDirectoryW(staging.c_str(), nullptr) && CreateDirectoryW(JoinPath(staging, L"sub").c_str(), nullptr) &&
           WriteText(JoinPath(staging, L"a.txt"), version) && WriteText(JoinPath(staging, L"b.txt"), version) &&
           WriteText(JoinPath(staging, L"sub\\c.txt"), version) && WriteText(JoinPath(staging, L"sub\\d.txt"), version) &&
           ListTree(staging, std::wstring(), tree) && RecordFiles(staging, L"a.txt", tree, entry) &&
           PlaceFiles(staging, entry);
}

/* An upgrade and a removal over files that the user changed, replaced by a folder or added */
bool TestUserFiles(const std::wstring &root)
{
    ArpEntry first, second;
    first.location = second.location = JoinPath(root, L"package");
    const std::wstring changed = JoinPath(first.location, L"a.txt"), folder = JoinPath(first.location, L"b.txt");
    const std::wstring inner = JoinPath(first.location, L"sub\\c.txt"), added = JoinPath(first.location, L"sub\\letter.txt");
    if (!CreateDirectoryW(first.location.c_str(), nullptr) || !StageVersion(JoinPath(root, L"one"), "one", first) ||
        !WriteText(changed, "own") || !DeleteFileW(folder.c_str()) || !CreateDirectoryW(folder.c_str(), nullptr) ||
        !WriteText(JoinPath(folder, L"letter.txt"), "mine") || !WriteText(added, "mine"))
        return false;

    if (!RemoveRecordedFiles(first) || !HoldsText(changed, "own") || !HoldsText(JoinPath(folder, L"letter.txt"), "mine") ||
        PathExists(inner) || !StageVersion(JoinPath(root, L"two"), "two", second))
        return false;
    if (!HoldsText(changed, "two") || !HoldsText(changed + L".old", "own") || !HoldsText(folder, "two") ||
        !HoldsText(JoinPath(folder + L".old", L"letter.txt"), "mine") || !HoldsText(inner, "two") || !HoldsText(added, "mine"))
        return false;

    /* The alias of the program is never taken from the user */
    const std::wstring alias = JoinPath(first.location, L"alias.txt");
    if (!WriteText(alias, "mine") || !LinkAlias(inner, alias, second) || !HoldsText(alias, "two") || !HoldsText(alias + L".old", "mine"))
        return false;

    ArpEntry unknown = second;
    unknown.fileRecords.clear();
    if (!RemoveRecordedFiles(unknown) || !HoldsText(inner, "two"))
        return false;
    return RemoveRecordedFiles(second) && !PathExists(changed) && !PathExists(folder) && !PathExists(inner) && !PathExists(alias) &&
           HoldsText(changed + L".old", "own") && HoldsText(alias + L".old", "mine") && HoldsText(added, "mine");
}

} // namespace

Status RunPortableSelfTests()
{
    const std::wstring root = JoinPath(TemporaryDirectory(), L"lntget-selftest-" + DecimalWideString(GetCurrentProcessId()) + L"-" +
                                                             DecimalWideString(GetTickCount64()));
    if (!CreateDirectoryW(root.c_str(), nullptr))
        return Status::Fail(GetLastError(), "cannot create a folder for the portable package self-test");
    const bool kept = TestUserFiles(root);
    DeleteDirectoryTree(root);
    if (!kept)
        return Status::Fail(ERROR_ASSERTION_FAILURE, "portable package user file self-test failed");
    if (PortableProductCode("Rufus.Rufus") != "Rufus.Rufus_Microsoft.Winget.Source_8wekyb3d8bbwe")
        return Status::Fail(ERROR_ASSERTION_FAILURE, "portable product code self-test failed");
    if (WithExecutableExtension(L"tool") != L"tool.exe" || WithExecutableExtension(L"Tool.EXE") != L"Tool.EXE" ||
        WithExecutableExtension(L"tool-1.2") != L"tool-1.2.exe")
        return Status::Fail(ERROR_ASSERTION_FAILURE, "portable alias extension self-test failed");
    if (!InsidePackage(L"C:\\P\\pkg\\tool.exe", L"C:\\P\\pkg") || InsidePackage(L"C:\\P\\pkg", L"C:\\P\\pkg") ||
        InsidePackage(L"C:\\P\\pkg2\\tool.exe", L"C:\\P\\pkg") || InsidePackage(L"C:\\P\\pkg\\..\\x", L"C:\\P\\pkg") || InsidePackage(L"C:\\P\\pkg\\a\\..", L"C:\\P\\pkg") ||
        !InsidePackage(L"C:\\P\\pkg\\..x", L"C:\\P\\pkg") ||
        InsidePackage(L"C:\\Users", L""))
        return Status::Fail(ERROR_ASSERTION_FAILURE, "portable package containment self-test failed");
    if (RelativeNestedPath(".\\bin/tool.exe") != L"bin\\tool.exe" || !RelativeNestedPath("..\\tool.exe").empty() ||
        !RelativeNestedPath("C:\\tool.exe").empty() || SafeAlias(L"..\\x.exe") || !SafeAlias(L"tool.exe"))
        return Status::Fail(ERROR_ASSERTION_FAILURE, "portable path validation self-test failed");
    return Status::Ok();
}

} // namespace lntget
