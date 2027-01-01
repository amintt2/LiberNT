/*
 * PROJECT:     ReactOS package manager
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Verified installer download and execution
 * COPYRIGHT:   Copyright 2026 Ahmed Arif
 */

#define NOMINMAX
#include <windows.h>

#include "installer.hpp"
#include "archive.hpp"
#include "hash.hpp"
#include "manifest.hpp"
#include "places.hpp"
#include "portable.hpp"
#include "util.hpp"

#include "minizip/ioapi.h"
#include "minizip/iowin32.h"
#include "minizip/unzip.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace lntget
{

namespace
{

constexpr unsigned VerifiedDownloadAttempts = 2;
constexpr unsigned long long MaximumExtractedBytes = 8ull * 1024 * 1024 * 1024;
constexpr unsigned long MaximumArchiveEntries = 200000;

void TraceInstaller(const std::string &message)
{
    const std::string line = "[LNTGET:INSTALLER] " + message + "\n";
    OutputDebugStringA(line.c_str());
}

std::wstring SafePathComponent(const std::string &value)
{
    const std::wstring result = CleanFileName(WideFromUtf8(value));
    return result.empty() ? L"package" : result;
}

std::string InstallerArguments(const InstallerEntry &installer, InstallMode mode)
{
    if (mode == InstallMode::Interactive)
        return installer.switches.interactive;
    if (mode == InstallMode::Silent)
    {
        if (!installer.switches.silent.empty())
            return installer.switches.silent;
    }
    else
    {
        if (!installer.switches.silentWithProgress.empty())
            return installer.switches.silentWithProgress;
        if (!installer.switches.silent.empty())
            return installer.switches.silent;
    }
    const bool progress = mode == InstallMode::Default;
    if (AsciiEquals(installer.type, "inno"))
        return progress ? "/SILENT /SUPPRESSMSGBOXES /NORESTART /SP-" : "/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /SP-";
    if (AsciiEquals(installer.type, "nullsoft")) return "/S";
    if (AsciiEquals(installer.type, "burn") || AsciiEquals(installer.type, "wix") || AsciiEquals(installer.type, "msi"))
        return progress ? "/passive /norestart" : "/quiet /norestart";
    return std::string();
}

std::string InstallerCommandArguments(const InstallerEntry &installer, InstallMode mode)
{
    std::string arguments = InstallerArguments(installer, mode);
    if (!installer.switches.custom.empty())
    {
        if (!arguments.empty()) arguments.push_back(' ');
        arguments += installer.switches.custom;
    }
    return arguments;
}

void TrackInstalledPackage(const PackageRecord &package, const InstallerEntry &installer, const ArpSnapshot &before,
                           TrackedPackage *tracked)
{
    TrackedPackage record;
    record.id = package.id;
    record.version = package.version;
    record.installerType = installer.type;
    record.arpIdentities = ChangedArpIdentities(before, TakeArpSnapshot());
    if (record.arpIdentities.empty())
    {
        for (const TrackedPackage &previous : LoadTrackedPackages())
        {
            if (AsciiEquals(previous.id, package.id))
                record.arpIdentities = previous.arpIdentities;
        }
    }
    if (record.arpIdentities.empty())
    {
        TraceInstaller("the installer registered no installed application for " + package.id);
        return;
    }
    for (const std::string &identity : record.arpIdentities)
        TraceInstaller("installed " + package.id + " as " + identity);
    const Status status = RecordTrackedPackage(record);
    if (!status)
    {
        std::fprintf(stderr, "lntget: %s\n", status.message.c_str());
        return;
    }
    if (tracked)
        *tracked = record;
}

/* Only what is new is recorded as made */
Status EnsureDirectoryTree(const std::wstring &root, const std::wstring &relativeDirectory, std::vector<Object> &made)
{
    SystemPlaces places;
    std::wstring current = root;
    std::size_t start = 0;
    while (start < relativeDirectory.size())
    {
        const std::size_t end = relativeDirectory.find(L'\\', start);
        const std::wstring component = relativeDirectory.substr(start, end == std::wstring::npos ? std::wstring::npos : end - start);
        if (!component.empty())
        {
            current = JoinPath(current, component);
            Object folder;
            const DWORD error = places.MakeFolder(current, folder);
            const DWORD attributes = error == ERROR_ALREADY_EXISTS ? GetFileAttributesW(current.c_str()) : 0;
            if (!error)
                made.push_back(folder);
            else if (error != ERROR_ALREADY_EXISTS || !(attributes & FILE_ATTRIBUTE_DIRECTORY) || (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
                return Status::Fail(error, "cannot create a folder of the archive: " + WindowsErrorMessage(error));
        }
        if (end == std::wstring::npos) break;
        start = end + 1;
    }
    return Status::Ok();
}

bool IsArchiveLink(const unz_file_info64 &information)
{
    constexpr unsigned long UnixHost = 3, UnixTypeMask = 0170000, UnixLink = 0120000;
    if ((information.version >> 8) == UnixHost)
        return ((information.external_fa >> 16) & UnixTypeMask) == UnixLink;
    return (information.external_fa & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
}

/* The size in the archive is only a claim, so no byte beyond it is written */
Status ExtractEntry(unzFile archive, const std::string &name, unsigned long long size, const std::wstring &path, std::vector<Object> &made)
{
    if (unzOpenCurrentFile(archive) != UNZ_OK)
        return Status::Fail(ERROR_BAD_COMPRESSION_BUFFER, "cannot decompress " + name);
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
    {
        const DWORD error = GetLastError();
        unzCloseCurrentFile(archive);
        return Status::Fail(error, "cannot create " + name + ": " + WindowsErrorMessage(error));
    }
    made.push_back(StagedObject(file, path));
    std::vector<uint8_t> buffer(64 * 1024);
    unsigned long long total = 0;
    DWORD error = ERROR_SUCCESS;
    int read = 0;
    while (error == ERROR_SUCCESS && (read = unzReadCurrentFile(archive, buffer.data(), static_cast<unsigned>(buffer.size()))) > 0)
    {
        DWORD written = 0;
        total += static_cast<unsigned>(read);
        if (total > size)
            error = ERROR_CRC;
        else if (!WriteFile(file, buffer.data(), static_cast<DWORD>(read), &written, nullptr))
            error = GetLastError();
        else if (written != static_cast<DWORD>(read))
            error = ERROR_DISK_FULL;
    }
    CloseHandle(file);
    const int closed = unzCloseCurrentFile(archive);
    if (error == ERROR_SUCCESS && (read < 0 || closed != UNZ_OK || total != size))
        error = ERROR_CRC;
    if (error == ERROR_CRC)
        return Status::Fail(error, "archive entry failed decompression or CRC validation: " + name);
    return error == ERROR_SUCCESS ? Status::Ok() : Status::Fail(error, "cannot write " + name + ": " + WindowsErrorMessage(error));
}

Status ExtractArchive(const std::wstring &archivePath, const std::wstring &destination, std::vector<Object> &made, bool refuseLinks)
{
    Status status = Status::Ok();
    zlib_filefunc64_def functions{};
    fill_win32_filefunc64W(&functions);
    unzFile archive = unzOpen2_64(archivePath.c_str(), &functions);
    if (!archive)
        return Status::Fail(ERROR_BAD_FORMAT, "the downloaded archive is not a valid zip file");

    unsigned long long total = 0;
    unsigned long entries = 0;
    int result = unzGoToFirstFile(archive);
    while (result == UNZ_OK)
    {
        char name[1024]{};
        unz_file_info64 information{};
        if (unzGetCurrentFileInfo64(archive, &information, name, sizeof(name) - 1, nullptr, 0, nullptr, 0) != UNZ_OK ||
            ++entries > MaximumArchiveEntries)
        {
            unzClose(archive);
            return Status::Fail(ERROR_BAD_FORMAT, "the downloaded archive has an invalid entry");
        }
        std::wstring relative;
        if (!CleanArchivePath(WideFromUtf8(name), relative))
        {
            unzClose(archive);
            return Status::Fail(ERROR_BAD_FORMAT, std::string("the downloaded archive contains an unsafe path: ") + name);
        }
        if (refuseLinks && IsArchiveLink(information))
        {
            unzClose(archive);
            return Status::Fail(ERROR_BAD_FORMAT, std::string("the archive contains a link: ") + name);
        }
        if (!AddWithinLimit(total, information.uncompressed_size, MaximumExtractedBytes))
        {
            unzClose(archive);
            return Status::Fail(ERROR_FILE_TOO_LARGE, "the downloaded archive expands beyond 8 GiB");
        }
        if (relative[relative.size() - 1] == L'\\')
        {
            status = EnsureDirectoryTree(destination, relative, made);
        }
        else
        {
            const std::size_t slash = relative.rfind(L'\\');
            status = slash == std::wstring::npos ? Status::Ok() : EnsureDirectoryTree(destination, relative.substr(0, slash), made);
            if (status)
                status = ExtractEntry(archive, name, information.uncompressed_size, JoinPath(destination, relative), made);
        }
        if (!status)
        {
            unzClose(archive);
            return status;
        }
        result = unzGoToNextFile(archive);
    }
    unzClose(archive);
    if (result != UNZ_END_OF_LIST_OF_FILE)
        return Status::Fail(ERROR_BAD_FORMAT, "the downloaded archive directory is corrupt");
    TraceInstaller("extracted " + DecimalString(entries) + " archive entries, " + DecimalString(total) + " bytes");
    return Status::Ok();
}

std::wstring FullPath(const std::wstring &path)
{
    std::wstring full(GetFullPathNameW(path.c_str(), 0, nullptr, nullptr), L'\0');
    full.resize(GetFullPathNameW(path.c_str(), static_cast<DWORD>(full.size()), full.empty() ? nullptr : &full[0], nullptr));
    return full;
}

/* The folder that the program of an archive runs in. Only what this run puts there goes again. */
struct UnpackFolder
{
    SystemPlaces places;
    WorkFolder work;

    UnpackFolder() = default;
    UnpackFolder(const UnpackFolder &) = delete;
    UnpackFolder &operator=(const UnpackFolder &) = delete;
    ~UnpackFolder() { CloseWorkFolder(places, work); }
};

/* Beside the archive */
Status UnpackInstaller(const std::wstring &archive, const InstallerEntry &installer, UnpackFolder &folder, std::wstring &program)
{
    std::wstring relative;
    if (installer.nestedFiles.size() != 1 || !CleanArchivePath(WideFromUtf8(installer.nestedFiles[0].relativePath), relative) ||
        relative.back() == L'\\')
        return Status::Fail(ERROR_BAD_FORMAT, "the manifest names an invalid nested installer");
    const std::wstring full = FullPath(archive);
    if (full.empty())
        return Status::Fail(ERROR_INVALID_NAME, "cannot find the folder of the archive");
    const Outcome opened = OpenWorkIn(folder.places, ParentPath(full), folder.work);
    if (!opened)
        return FailedOutcome("cannot create", opened);
    const Status status = ExtractArchive(full, folder.work.tree, folder.work.owned.objects, false);
    if (!status)
        return status;
    program = JoinPath(folder.work.tree, relative);
    if (GetFileAttributesW(program.c_str()) == INVALID_FILE_ATTRIBUTES)
        return Status::Fail(ERROR_FILE_NOT_FOUND, "the archive does not contain " + installer.nestedFiles[0].relativePath);
    return Status::Ok();
}

bool SamePath(const std::wstring &left, const std::wstring &right)
{
    return _wcsicmp(left.c_str(), right.c_str()) == 0;
}

} // namespace

Status ExtractArchiveInto(const std::wstring &archivePath, const std::wstring &destination, std::vector<Object> &made, bool refuseLinks)
{
    return ExtractArchive(archivePath, destination, made, refuseLinks);
}

namespace
{

/* An installer of an administrator lies where no other program of the user can exchange it */
std::wstring CacheDirectory(const PackageRecord &package)
{
    const std::wstring root = IsAdministrator() ? ProtectedFolderPath() : JoinPath(TemporaryDirectory(), L"lntget");
    return JoinPath(JoinPath(root, SafePathComponent(package.id)), SafePathComponent(package.version));
}

std::wstring CachedInstaller(const PackageRecord &package, const InstallerEntry &installer)
{
    return JoinPath(CacheDirectory(package), FileNameFromUrl(installer.url));
}

void RemoveInstaller(const PackageRecord &package, const std::wstring &path)
{
    const std::wstring versionDirectory = CacheDirectory(package);
    if (!SamePath(ParentPath(path), versionDirectory))
        return;
    if (!DeleteFileW(path.c_str()))
        TraceInstaller("cannot remove the installer " + Utf8FromWide(path) + ": " + WindowsErrorMessage(GetLastError()));
    if (RemoveDirectoryW(versionDirectory.c_str()))
        RemoveDirectoryW(ParentPath(versionDirectory).c_str());
}

} // namespace

Status FindDownloadTarget(const InstallerEntry &installer, const std::wstring &directory, std::wstring &target, bool &present)
{
    const std::wstring full = FullPath(directory.empty() ? L"." : directory);
    present = false;
    if (full.empty())
        return Status::Fail(ERROR_INVALID_NAME, "the download directory is not valid");
    target = JoinPath(full, FileNameFromUrl(installer.url));
    if (GetFileAttributesW(target.c_str()) == INVALID_FILE_ATTRIBUTES)
    {
        const DWORD error = GetLastError();
        return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? Status::Ok() :
               Status::Fail(error, "cannot look at " + Utf8FromWide(target) + ": " + WindowsErrorMessage(error));
    }
    present = static_cast<bool>(VerifyFileSha256(target, installer.sha256));
    return present ? Status::Ok() :
           Status::Fail(ERROR_FILE_EXISTS, Utf8FromWide(target) + " exists and is not this installer. It was not changed; move it away or choose another directory");
}

Status InstallerService::Download(const PackageRecord &package, const InstallerEntry &installer, std::wstring &cached,
                                  DownloadProgressCallback *progress, InstallerStageCallback *stage, const std::wstring *same)
{
    Status status = IsAdministrator() ? MakeProtectedFolder() : Status::Ok();
    if (status) status = EnsureDirectory(CacheDirectory(package));
    if (!status)
        return status;
    cached = CachedInstaller(package, installer);
    bool ready = GetFileAttributesW(cached.c_str()) != INVALID_FILE_ATTRIBUTES && VerifyFileSha256(cached, installer.sha256);
    if (!ready && same)
    {
        DeleteFileW(cached.c_str());
        const Status copied = PublishFile(*same, cached, installer.sha256);
        ready = static_cast<bool>(copied);
        if (!ready)
            TraceInstaller("the installer in the download directory is not used: " + copied.message);
    }
    if (ready)
    {
        std::printf("Using the verified installer already downloaded for %s %s.\n", package.name.c_str(), package.version.c_str());
        if (stage) stage->Stage(InstallerDownloadStage::Verified);
        return Status::Ok();
    }
    for (unsigned attempt = 0; attempt < VerifiedDownloadAttempts; ++attempt)
    {
        std::printf("Downloading %s %s [%s]\n", package.name.c_str(), package.version.c_str(), installer.architecture.c_str());
        if (stage) stage->Stage(InstallerDownloadStage::Downloading);
        status = http_.Download(WideFromUtf8(installer.url), cached, std::wstring(), ~0ull, progress);
        if (!status)
            return status;
        std::printf("Verifying installer SHA-256...\n");
        if (stage) stage->Stage(InstallerDownloadStage::Verifying);
        status = VerifyFileSha256(cached, installer.sha256);
        if (status)
            break;
        DeleteFileW(cached.c_str());
        TraceInstaller("verification attempt " + DecimalString(attempt + 1) + "/" + DecimalString(VerifiedDownloadAttempts) + " failed: " + status.message);
        if (status.code != ERROR_CRC || attempt + 1 == VerifiedDownloadAttempts)
            return status;
        TraceInstaller("discarded untrusted download and retrying from the vendor URL");
    }
    std::printf("Installer hash verified.\n");
    if (stage) stage->Stage(InstallerDownloadStage::Verified);
    return Status::Ok();
}

Status InstallerService::DownloadTo(const PackageRecord &package, const InstallerEntry &installer, const std::wstring &directory, bool start,
                                    std::wstring &cached, std::wstring &target)
{
    bool present = false;
    Status status = FindDownloadTarget(installer, directory, target, present);
    if (!status || (present && !start))
        return status;
    const bool kept = GetFileAttributesW(CachedInstaller(package, installer).c_str()) != INVALID_FILE_ATTRIBUTES;
    status = Download(package, installer, cached, nullptr, nullptr, present ? &target : nullptr);
    if (!status || SamePath(cached, target))
        return status;
    if (!present)
    {
        status = EnsureDirectory(ParentPath(target));
        if (status) status = PublishFile(cached, target, installer.sha256);
    }
    if (status && !start && !kept)
        RemoveInstaller(package, cached);
    return status;
}

Status InstallerService::Execute(const std::wstring &commandLine, const std::wstring &workingDirectory, DWORD &exitCode) const
{
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    std::vector<wchar_t> mutableCommand(commandLine.begin(), commandLine.end());
    mutableCommand.push_back(L'\0');
    if (!CreateProcessW(nullptr, mutableCommand.data(), nullptr, nullptr, FALSE, 0, nullptr, workingDirectory.empty() ? nullptr : workingDirectory.c_str(), &startup, &process))
    {
        const DWORD error = GetLastError();
        return Status::Fail(error, "cannot launch installer: " + WindowsErrorMessage(error));
    }
    CloseHandle(process.hThread);
    const DWORD waitResult = WaitForSingleObject(process.hProcess, INFINITE);
    if (waitResult != WAIT_OBJECT_0 || !GetExitCodeProcess(process.hProcess, &exitCode))
    {
        const DWORD error = GetLastError();
        CloseHandle(process.hProcess);
        return Status::Fail(error, "cannot wait for installer: " + WindowsErrorMessage(error));
    }
    CloseHandle(process.hProcess);
    return Status::Ok();
}

Status InstallerService::Install(const PackageRecord &package, const InstallerEntry &installer, const std::wstring &path,
                                 InstallMode mode, DWORD &exitCode, TrackedPackage *tracked, InstallLockWait *wait)
{
    if (IsAdministrator() && !IsInside(path, ProtectedFolderPath()))
        return Status::Fail(ERROR_ACCESS_DENIED, "an administrator starts installers from the protected cache only");
    const std::wstring ownedPath(path);
    HANDLE lockedInstaller = CreateFileW(ownedPath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                         FILE_ATTRIBUTE_NORMAL, nullptr);
    if (lockedInstaller == INVALID_HANDLE_VALUE)
    {
        const DWORD error = GetLastError();
        return Status::Fail(error, "cannot lock installer for execution: " + WindowsErrorMessage(error));
    }
    Status status = VerifyFileSha256(lockedInstaller, installer.sha256);
    if (!status)
    {
        CloseHandle(lockedInstaller);
        return Status::Fail(status.code, "installer changed after download verification: " + status.message);
    }
    InstallLock lock;
    status = lock.Acquire(wait);
    if (!status)
    {
        CloseHandle(lockedInstaller);
        return status;
    }

    if (AsciiEquals(EffectiveInstallerType(installer), "portable"))
    {
        /* FIXME: portable packages always install for the current user; --scope machine is not honored */
        std::printf("Installing portable package...\n");
        const ArpSnapshot before = TakeArpSnapshot();
        status = InstallPortable(package, installer, path, false);
        CloseHandle(lockedInstaller);
        if (!status)
            return status;
        TrackInstalledPackage(package, installer, before, tracked);
        RemoveInstaller(package, path);
        return Status::Ok();
    }

    InstallerEntry effective(installer);
    std::wstring installerPath(path);
    UnpackFolder unpacked;
    if (AsciiEquals(installer.type, "zip"))
    {
        std::printf("Extracting archive...\n");
        status = UnpackInstaller(path, installer, unpacked, installerPath);
        if (!status)
        {
            CloseHandle(lockedInstaller);
            return status;
        }
        effective.type = installer.nestedType;
    }

    std::wstring commandLine;
    const std::string arguments = InstallerCommandArguments(effective, mode);

    if (AsciiEquals(effective.type, "wix") || AsciiEquals(effective.type, "msi"))
    {
        commandLine = L"msiexec.exe /i ";
        commandLine += QuoteCommandArgument(installerPath);
    }
    else
    {
        commandLine = QuoteCommandArgument(installerPath);
    }
    if (!arguments.empty())
    {
        commandLine.push_back(L' ');
        commandLine += WideFromUtf8(arguments);
    }

    std::printf("Starting installer (%s, %s)...\n", effective.type.c_str(), installer.architecture.c_str());
    const ArpSnapshot before = TakeArpSnapshot();
    status = Execute(commandLine, ParentPath(installerPath), exitCode);
    CloseHandle(lockedInstaller);
    if (!status)
        return status;
    const bool manifestSuccess = std::find(installer.successCodes.begin(), installer.successCodes.end(), exitCode) != installer.successCodes.end();
    if (exitCode != ERROR_SUCCESS && exitCode != ERROR_SUCCESS_REBOOT_INITIATED && exitCode != ERROR_SUCCESS_REBOOT_REQUIRED && !manifestSuccess)
    {
        const auto expected = installer.expectedReturnCodes.find(exitCode);
        const std::string response = expected == installer.expectedReturnCodes.end() ? std::string() : " (" + expected->second + ")";
        return Status::Fail(exitCode, "installer returned exit code " + DecimalString(exitCode) + response);
    }
    TrackInstalledPackage(package, effective, before, tracked);
    RemoveInstaller(package, path);
    return Status::Ok();
}

namespace
{

bool WriteBytes(const std::wstring &path, const void *data, DWORD size)
{
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
    DWORD written = 0;
    if (file == INVALID_HANDLE_VALUE)
        return false;
    const bool done = WriteFile(file, data, size, &written, nullptr) && written == size;
    CloseHandle(file);
    return done;
}

bool HasUnpackFolder(const std::wstring &folder)
{
    WIN32_FIND_DATAW data{};
    HANDLE find = FindFirstFileW(JoinPath(folder, L".lntget-add-*").c_str(), &data);
    if (find == INVALID_HANDLE_VALUE)
        return GetLastError() != ERROR_FILE_NOT_FOUND;
    FindClose(find);
    return true;
}

/* A folder of the user beside the archive stays, whether the archive is good or not */
const char *TestUnpacking(const std::wstring &folder)
{
    /* A stored file bin/setup.exe with the contents "one" */
    static const uint8_t Zip[] = {
        0x50, 0x4b, 0x03, 0x04, 0x14, 0, 0, 0, 0, 0, 0, 0, 0x21, 0, 0xf1, 0x86, 0x6c, 0x7a, 3, 0, 0, 0, 3, 0, 0, 0, 13, 0, 0, 0,
        'b', 'i', 'n', '/', 's', 'e', 't', 'u', 'p', '.', 'e', 'x', 'e', 'o', 'n', 'e',
        0x50, 0x4b, 0x01, 0x02, 0x14, 0, 0x14, 0, 0, 0, 0, 0, 0, 0, 0x21, 0, 0xf1, 0x86, 0x6c, 0x7a, 3, 0, 0, 0, 3, 0, 0, 0, 13, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 'b', 'i', 'n', '/', 's', 'e', 't', 'u', 'p', '.', 'e', 'x', 'e',
        0x50, 0x4b, 0x05, 0x06, 0, 0, 0, 0, 1, 0, 1, 0, 0x3b, 0, 0, 0, 0x2e, 0, 0, 0, 0, 0};
    constexpr std::size_t Contents = 43;
    const std::wstring archive = JoinPath(folder, L"tool.zip"), own = archive + L".extracted", letter = JoinPath(own, L"letter.txt");
    InstallerEntry installer;
    installer.nestedFiles.resize(1);
    installer.nestedFiles[0].relativePath = "bin\\setup.exe";
    if (!CreateDirectoryW(own.c_str(), nullptr) || !WriteBytes(letter, "mine", 4))
        return "the folder of the user is not made";
    const char *failure = nullptr;
    for (const bool damaged : {false, true})
    {
        std::vector<uint8_t> bytes(Zip, Zip + sizeof(Zip)), contents;
        bytes[Contents] = static_cast<uint8_t>(bytes[Contents] + damaged);
        if (!WriteBytes(archive, bytes.data(), static_cast<DWORD>(bytes.size())))
            return "the archive is not made";
        {
            UnpackFolder unpacked;
            std::wstring program;
            const Status status = UnpackInstaller(archive, installer, unpacked, program);
            if (static_cast<bool>(status) == damaged ||
                (status && (!ReadFileBytes(program, contents, 16) || std::string(contents.begin(), contents.end()) != "one")))
                failure = "the archive is not unpacked as it should be";
        }
        if (HasUnpackFolder(folder))
            failure = "the unpacked files are left";
        if (!ReadFileBytes(letter, contents, 16) || std::string(contents.begin(), contents.end()) != "mine")
            failure = "a file of the user is gone";
        DeleteFileW(archive.c_str());
    }
    DeleteFileW(letter.c_str());
    RemoveDirectoryW(own.c_str());
    return failure;
}

bool Holds(const std::wstring &path, const std::string &text)
{
    std::vector<uint8_t> bytes;
    return ReadFileBytes(path, bytes, 64) && std::string(bytes.begin(), bytes.end()) == text;
}

/* The folder of the user for downloads: nothing in it is replaced, and the cache has the work in progress. No network is used. */
const char *TestDownloadTarget(const std::wstring &folder, const std::wstring &name)
{
    const std::wstring out = JoinPath(folder, L"out"), file = JoinPath(out, L"tool.bin"), partial = file + L".partial", length = partial + L".length";
    uint8_t digest[32]{};
    PackageRecord package;
    InstallerEntry installer;
    InstallerService service;
    std::wstring cached, target;
    package.id = Utf8FromWide(name);
    package.version = "1";
    installer.url = "invalid:/tool.bin";
    if (!HashBytesSha256(reinterpret_cast<const uint8_t *>("one"), 3, digest))
        return "no hash";
    installer.sha256 = HexLower(digest, sizeof(digest));
    const std::wstring cache = CachedInstaller(package, installer);
    const auto put = [](const std::wstring &path, const char *text) { return WriteBytes(path, text, static_cast<DWORD>(std::strlen(text))); };
    const auto absent = [](const std::wstring &path) { return GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES; };
    const auto run = [&]() -> const char * {
        if (!CreateDirectoryW(out.c_str(), nullptr) || !put(partial, "mine") || !put(length, "4"))
            return "the files of the user are not made";
        if (service.DownloadTo(package, installer, out, false, cached, target) || !absent(file))
            return "a failed download is stored";
        if (!put(cache, "one") || !service.DownloadTo(package, installer, out, false, cached, target) || target != file || !Holds(file, "one") ||
            !Holds(cache, "one"))
            return "the installer is not stored";
        if (!DeleteFileW(cache.c_str()) || !service.DownloadTo(package, installer, out, false, cached, target) || !absent(cache) || !Holds(file, "one"))
            return "the stored installer is not recognized";
        if (!service.DownloadTo(package, installer, out, true, cached, target) || cached != cache || !Holds(cache, "one") || !Holds(file, "one"))
            return "the stored installer is not used again";
        if (!DeleteFileW(file.c_str()) || !put(file, "mine"))
            return "the file of the user is not made";
        for (const bool start : {false, true})
        {
            if (service.DownloadTo(package, installer, out, start, cached, target).code != ERROR_FILE_EXISTS || !Holds(file, "mine"))
                return "a file of the user is replaced";
        }
        if (PublishFile(cache, file, installer.sha256) || !Holds(file, "mine"))
            return "a file that came in the meantime is replaced";
        if (!DeleteFileW(cache.c_str()) || service.Download(package, installer, cached, nullptr, nullptr, &file) || !absent(cache) ||
            HasUnpackFolder(ParentPath(cache)) || !Holds(file, "mine"))
            return "a file that was exchanged after the check gets into the cache";
        if (!put(cache, "bad") || service.Download(package, installer, cached, nullptr, nullptr, &file) || Holds(cache, "mine"))
            return "a file that was exchanged after the check replaces the one in the cache";
        if (!DeleteFileW(file.c_str()) || PublishFile(partial, file, installer.sha256) || !absent(file))
            return "a damaged installer is stored";
        if (!CreateDirectoryW(file.c_str(), nullptr) || service.DownloadTo(package, installer, out, false, cached, target) ||
            !RemoveDirectoryW(file.c_str()))
            return "a folder of the user is replaced";
        return Holds(partial, "mine") && Holds(length, "4") && !HasUnpackFolder(out) ? nullptr : "something else in the folder changed";
    };
    const char *const failure = run();
    for (const std::wstring &path : {file, partial, length})
        DeleteFileW(path.c_str());
    RemoveDirectoryW(out.c_str());
    RemoveInstaller(package, cache);
    return failure;
}

} // namespace

Status RunInstallerSelfTests()
{
    {
        UnpackFolder folder;
        const Outcome outcome = OpenWorkIn(folder.places, TemporaryDirectory(), folder.work);
        const std::wstring &location = folder.work.owned.location;
        const char *failure = outcome ? TestUnpacking(folder.work.tree) : "no folder";
        if (!failure)
            failure = TestDownloadTarget(folder.work.tree, location.substr(ParentPath(location).size() + 1));
        if (failure)
            return Status::Fail(ERROR_ASSERTION_FAILURE, std::string("installer file self-test failed: ") + failure);
    }
    InstallerEntry installer;
    installer.type = "exe";
    installer.switches.silent = "/quiet";
    installer.switches.silentWithProgress = "/passive";
    if (InstallerArguments(installer, InstallMode::Silent) != "/quiet" ||
        InstallerArguments(installer, InstallMode::Default) != "/passive")
        return Status::Fail(ERROR_ASSERTION_FAILURE, "silent installer mode self-test failed");
    installer.switches.interactive = "/interactive";
    if (InstallerArguments(installer, InstallMode::Interactive) != "/interactive")
        return Status::Fail(ERROR_ASSERTION_FAILURE, "interactive installer mode self-test failed");
    InstallerEntry msi;
    msi.type = "wix";
    msi.switches.custom = "ADD_CMAKE_TO_PATH=System";
    if (InstallerCommandArguments(msi, InstallMode::Silent) != "/quiet /norestart ADD_CMAKE_TO_PATH=System" ||
        InstallerCommandArguments(msi, InstallMode::Default) != "/passive /norestart ADD_CMAKE_TO_PATH=System" ||
        InstallerCommandArguments(msi, InstallMode::Interactive) != "ADD_CMAKE_TO_PATH=System")
        return Status::Fail(ERROR_ASSERTION_FAILURE, "MSI custom switch self-test failed");
    InstallerEntry typed;
    typed.type = "inno";
    if (InstallerArguments(typed, InstallMode::Silent) != "/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /SP-" ||
        InstallerArguments(typed, InstallMode::Default) != "/SILENT /SUPPRESSMSGBOXES /NORESTART /SP-")
        return Status::Fail(ERROR_ASSERTION_FAILURE, "Inno default switch self-test failed");
    typed.type = "burn";
    if (InstallerArguments(typed, InstallMode::Silent) != "/quiet /norestart" ||
        InstallerArguments(typed, InstallMode::Default) != "/passive /norestart")
        return Status::Fail(ERROR_ASSERTION_FAILURE, "Burn default switch self-test failed");
    typed.type = "nullsoft";
    if (InstallerArguments(typed, InstallMode::Silent) != "/S" || InstallerArguments(typed, InstallMode::Default) != "/S")
        return Status::Fail(ERROR_ASSERTION_FAILURE, "Nullsoft default switch self-test failed");
    return Status::Ok();
}

} // namespace lntget
