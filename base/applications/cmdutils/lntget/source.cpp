/*
 * PROJECT:     ReactOS package manager
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     WinGet community source access
 * COPYRIGHT:   Copyright 2026 Ahmed Arif
 */

#define NOMINMAX
#include <windows.h>
#include <wininet.h>

#include "source.hpp"
#include "hash.hpp"
#include "places.hpp"
#include "source_trust.hpp"
#include "source_version.hpp"
#include "util.hpp"
#include "yaml.hpp"

#include "minizip/ioapi.h"
#include "minizip/iowin32.h"
#include "minizip/unzip.h"
#include "zlib.h"

#include <algorithm>
#include <ctype.h>
#include <cstdio>
#include <cstring>
#include <memory>
#include <utility>

namespace lntget
{

namespace
{

inline constexpr wchar_t CommunitySourceBase[] = L"https://cdn.winget.microsoft.com/cache/";
inline constexpr unsigned long long MaximumSourcePackageSize = 512ull * 1024 * 1024;
inline constexpr ULONGLONG SourceAutoUpdateInterval = 15ull * 60 * 10000000;

class CacheLock
{
public:
    Status Acquire()
    {
        handle_ = CreateMutexW(nullptr, FALSE, L"Local\\lntget-winget-source-cache-v1");
        if (!handle_)
        {
            const DWORD error = GetLastError();
            return Status::Fail(error, "cannot create source cache lock: " + WindowsErrorMessage(error));
        }
        const DWORD result = WaitForSingleObject(handle_, 30000);
        if (result != WAIT_OBJECT_0 && result != WAIT_ABANDONED)
        {
            const DWORD error = result == WAIT_TIMEOUT ? ERROR_TIMEOUT : GetLastError();
            CloseHandle(handle_);
            handle_ = nullptr;
            return Status::Fail(error, "timed out waiting for the source cache lock");
        }
        acquired_ = true;
        return Status::Ok();
    }

    ~CacheLock()
    {
        if (acquired_) ReleaseMutex(handle_);
        if (handle_) CloseHandle(handle_);
    }

private:
    HANDLE handle_ = nullptr;
    bool acquired_ = false;
};

class ZipArchive
{
public:
    explicit ZipArchive(unzFile archive) : archive_(archive) {}
    ~ZipArchive() { if (archive_) unzClose(archive_); }
    unzFile Get() const { return archive_; }

private:
    unzFile archive_ = nullptr;
};

std::wstring UniquePath(const std::wstring &base, const std::wstring &suffix)
{
    static LONG sequence = 0;
    std::wstring result(base);
    result += suffix;
    result.push_back(L'.');
    result += DecimalWideString(GetCurrentProcessId());
    result.push_back(L'.');
    result += DecimalWideString(static_cast<unsigned long>(InterlockedIncrement(&sequence)));
    return result;
}

ULONGLONG FileTimeValue(const FILETIME &time)
{
    ULARGE_INTEGER value{};
    value.LowPart = time.dwLowDateTime;
    value.HighPart = time.dwHighDateTime;
    return value.QuadPart;
}

bool SourceUpdateDue(ULONGLONG lastUpdate, ULONGLONG now)
{
    return now > lastUpdate && now - lastUpdate > SourceAutoUpdateInterval;
}

bool CachedSourceUpdateDue(const std::wstring &path)
{
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data))
        return true;
    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    return SourceUpdateDue(FileTimeValue(data.ftLastWriteTime), FileTimeValue(now));
}

Status ReadArchiveEntry(unzFile archive, const char *name, std::size_t maximumSize, std::vector<uint8_t> &bytes)
{
    if (unzLocateFile(archive, name, 1) != UNZ_OK)
        return Status::Fail(ERROR_FILE_NOT_FOUND, "source MSIX does not contain " + std::string(name));
    unz_file_info64 information{};
    if (unzGetCurrentFileInfo64(archive, &information, nullptr, 0, nullptr, 0, nullptr, 0) != UNZ_OK ||
        information.uncompressed_size > maximumSize)
        return Status::Fail(ERROR_BAD_FORMAT, "source MSIX entry has an invalid size: " + std::string(name));
    if (unzOpenCurrentFile(archive) != UNZ_OK)
        return Status::Fail(ERROR_BAD_COMPRESSION_BUFFER, "cannot decompress source MSIX entry: " + std::string(name));

    bytes.clear();
    bytes.reserve(static_cast<std::size_t>(information.uncompressed_size));
    uint8_t buffer[64 * 1024]{};
    int result = UNZ_OK;
    for (;;)
    {
        result = unzReadCurrentFile(archive, buffer, static_cast<unsigned>(sizeof(buffer)));
        if (result < 0) break;
        if (!result) break;
        if (bytes.size() > maximumSize - static_cast<std::size_t>(result))
        {
            result = UNZ_BADZIPFILE;
            break;
        }
        bytes.insert(bytes.end(), buffer, buffer + result);
    }
    const int closeResult = unzCloseCurrentFile(archive);
    if (result < 0 || closeResult != UNZ_OK || bytes.size() != information.uncompressed_size)
        return Status::Fail(ERROR_CRC, "source MSIX entry failed decompression or CRC validation: " + std::string(name));
    return Status::Ok();
}

Status LoadSourcePackage(const std::wstring &packagePath, SourcePackageContents &contents)
{
    WIN32_FILE_ATTRIBUTE_DATA attributes{};
    if (!GetFileAttributesExW(packagePath.c_str(), GetFileExInfoStandard, &attributes))
    {
        const DWORD error = GetLastError();
        return Status::Fail(error, "cannot inspect the WinGet source package: " + WindowsErrorMessage(error));
    }
    const unsigned long long packageSize = (static_cast<unsigned long long>(attributes.nFileSizeHigh) << 32) |
                                           attributes.nFileSizeLow;
    if (attributes.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY || packageSize > MaximumSourcePackageSize)
        return Status::Fail(ERROR_FILE_TOO_LARGE, "the WinGet source package exceeds the 512 MiB limit");
    zlib_filefunc64_def functions{};
    fill_win32_filefunc64W(&functions);
    ZipArchive archive(unzOpen2_64(packagePath.c_str(), &functions));
    if (!archive.Get())
        return Status::Fail(ERROR_BAD_FORMAT, "the WinGet source is not a readable MSIX package");
    Status status = ReadArchiveEntry(archive.Get(), "AppxSignature.p7x", 1024 * 1024, contents.signature);
    if (!status) return status;
    status = ReadArchiveEntry(archive.Get(), "AppxBlockMap.xml", 8 * 1024 * 1024, contents.blockMap);
    if (!status) return status;
    status = ReadArchiveEntry(archive.Get(), "AppxManifest.xml", 4 * 1024 * 1024, contents.manifest);
    if (!status) return status;
    return ReadArchiveEntry(archive.Get(), "Public/index.db", 256 * 1024 * 1024, contents.index);
}

Status WriteTemporaryBytes(const std::wstring &destination, const std::vector<uint8_t> &bytes, std::wstring &temporary)
{
    Status status = EnsureDirectory(ParentPath(destination));
    if (!status) return status;
    temporary = UniquePath(destination, L".partial");
    HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
    {
        const DWORD error = GetLastError();
        return Status::Fail(error, "cannot create source cache file: " + WindowsErrorMessage(error));
    }
    std::size_t offset = 0;
    while (offset < bytes.size())
    {
        const DWORD amount = static_cast<DWORD>(std::min<std::size_t>(bytes.size() - offset, 1024 * 1024));
        DWORD written = 0;
        if (!WriteFile(file, bytes.data() + offset, amount, &written, nullptr) || written != amount)
        {
            const DWORD error = GetLastError();
            CloseHandle(file);
            DeleteFileW(temporary.c_str());
            return Status::Fail(error, "cannot write source cache file: " + WindowsErrorMessage(error));
        }
        offset += written;
    }
    if (!FlushFileBuffers(file))
    {
        const DWORD error = GetLastError();
        CloseHandle(file);
        DeleteFileW(temporary.c_str());
        return Status::Fail(error, "cannot flush source cache file: " + WindowsErrorMessage(error));
    }
    CloseHandle(file);
    return Status::Ok();
}

Status AtomicWriteBytes(const std::wstring &destination, const std::vector<uint8_t> &bytes)
{
    std::wstring temporary;
    Status status = WriteTemporaryBytes(destination, bytes, temporary);
    return status ? AtomicReplaceFile(temporary, destination, "source cache file") : status;
}

/* The signature of an old package stays valid, so only the record of the last accepted one tells that it is old */
Status CheckSourceVersion(const std::wstring &record, const SourceVersion &version)
{
    constexpr std::size_t MaximumRecord = 64;
    std::vector<uint8_t> bytes;
    SourceVersion accepted{};
    const Status status = ReadFileBytes(record, bytes, MaximumRecord);
    if (!status && (status.code == ERROR_FILE_NOT_FOUND || status.code == ERROR_PATH_NOT_FOUND))
        return Status::Ok();
    if (!status)
        return Status::Fail(status.code, "cannot read the version of the last source in " + Utf8FromWide(record) + ": " + status.message);
    if (!ParseSourceVersion(std::string(bytes.begin(), bytes.end()), accepted))
        return Status::Fail(ERROR_BAD_FORMAT, "the version of the last source in " + Utf8FromWide(record) + " is damaged; delete this file to go on");
    if (version < accepted)
        return Status::Fail(ERROR_REVISION_MISMATCH, "the package source " + SourceVersionText(version) + " is older than " + SourceVersionText(accepted) +
                            ", which was accepted before, and is not used. To go back on purpose, delete " + Utf8FromWide(record));
    return Status::Ok();
}

Status AcceptSourceVersion(const std::wstring &record, const SourceVersion &version)
{
    const std::string text = SourceVersionText(version);
    std::vector<uint8_t> bytes;
    if (ReadFileBytes(record, bytes, text.size()) && std::string(bytes.begin(), bytes.end()) == text)
        return Status::Ok();
    return AtomicWriteBytes(record, std::vector<uint8_t>(text.begin(), text.end()));
}

/* In a new folder, which goes again */
const char *TestSourceVersion()
{
    SystemPlaces places;
    WorkFolder work;
    if (!OpenWorkIn(places, TemporaryDirectory(), work))
        return "no folder";
    const std::wstring record = JoinPath(work.tree, L"version");
    const SourceVersion old{2026, 1231, 2359, 9}, current{2027, 101, 5, 0}, next{2027, 101, 5, 1};
    const char *failure = nullptr;
    if (!CheckSourceVersion(record, old) || !AcceptSourceVersion(record, current) || !CheckSourceVersion(record, current) ||
        !AcceptSourceVersion(record, current) || !CheckSourceVersion(record, next))
        failure = "a new source is refused";
    else if (CheckSourceVersion(record, old).code != ERROR_REVISION_MISMATCH)
        failure = "an old source is accepted";
    else if (!AcceptSourceVersion(record, next) || CheckSourceVersion(record, current).code != ERROR_REVISION_MISMATCH)
        failure = "the last source is not recorded";
    else if (!AtomicWriteBytes(record, {'2', '.', 'x'}) || CheckSourceVersion(record, next).code != ERROR_BAD_FORMAT)
        failure = "a damaged record is used";
    DeleteFileW(record.c_str());
    CloseWorkFolder(places, work);
    return failure;
}

uint32_t ReadLe32(const uint8_t *value)
{
    return static_cast<uint32_t>(value[0]) | (static_cast<uint32_t>(value[1]) << 8) |
           (static_cast<uint32_t>(value[2]) << 16) | (static_cast<uint32_t>(value[3]) << 24);
}

uint64_t ReadLe64(const uint8_t *value)
{
    return static_cast<uint64_t>(ReadLe32(value)) | (static_cast<uint64_t>(ReadLe32(value + 4)) << 32);
}

Status DecompressMsZip(const std::vector<uint8_t> &input, std::string &output)
{
    if (input.size() >= 3 && input[0] == 's' && input[1] == 'V' && input[2] == ':')
    {
        output.assign(reinterpret_cast<const char *>(input.data()), input.size());
        return Status::Ok();
    }
    if (input.size() < 30 || input[28] != 'C' || input[29] != 'K')
        return Status::Fail(ERROR_BAD_FORMAT, "WinGet version metadata is not MSZIP YAML");
    const uint64_t expectedSize = ReadLe64(input.data() + 8);
    if (!expectedSize || expectedSize != ReadLe64(input.data() + 16) || expectedSize > 16 * 1024 * 1024)
        return Status::Fail(ERROR_BAD_FORMAT, "WinGet version metadata has an invalid expanded size");

    std::vector<uint8_t> expanded;
    expanded.reserve(static_cast<std::size_t>(expectedSize));
    std::size_t offset = 24;
    while (offset < input.size())
    {
        if (input.size() - offset < 6)
            return Status::Fail(ERROR_BAD_FORMAT, "WinGet MSZIP chunk header is truncated");
        const uint32_t chunkSize = ReadLe32(input.data() + offset);
        if (chunkSize < 2 || chunkSize > input.size() - offset - 4 || input[offset + 4] != 'C' || input[offset + 5] != 'K')
            return Status::Fail(ERROR_BAD_FORMAT, "WinGet MSZIP chunk has an invalid CK header or size");

        z_stream stream{};
        stream.next_in = const_cast<Bytef *>(input.data() + offset + 6);
        stream.avail_in = chunkSize - 2;
        if (inflateInit2(&stream, -MAX_WBITS) != Z_OK)
            return Status::Fail(ERROR_BAD_COMPRESSION_BUFFER, "cannot initialize MSZIP decompression");
        if (!expanded.empty())
        {
            const uInt dictionarySize = static_cast<uInt>(std::min<std::size_t>(32768, expanded.size()));
            inflateSetDictionary(&stream, expanded.data() + expanded.size() - dictionarySize, dictionarySize);
        }
        int result = Z_OK;
        uint8_t buffer[64 * 1024]{};
        while (result == Z_OK)
        {
            stream.next_out = buffer;
            stream.avail_out = static_cast<uInt>(sizeof(buffer));
            result = inflate(&stream, Z_FINISH);
            const std::size_t produced = sizeof(buffer) - stream.avail_out;
            if (expanded.size() > static_cast<std::size_t>(expectedSize) - std::min<std::size_t>(produced, expectedSize))
            {
                inflateEnd(&stream);
                return Status::Fail(ERROR_BAD_COMPRESSION_BUFFER, "WinGet MSZIP output exceeds its declared size");
            }
            expanded.insert(expanded.end(), buffer, buffer + produced);
        }
        const bool valid = result == Z_STREAM_END && stream.avail_in == 0;
        inflateEnd(&stream);
        if (!valid)
            return Status::Fail(ERROR_BAD_COMPRESSION_BUFFER, "WinGet MSZIP chunk decompression failed");
        offset += 4 + chunkSize;
    }
    if (expanded.size() != expectedSize)
        return Status::Fail(ERROR_BAD_COMPRESSION_BUFFER, "WinGet MSZIP expanded size does not match its header");
    output.assign(reinterpret_cast<const char *>(expanded.data()), expanded.size());
    return Status::Ok();
}

struct VersionDataRecord
{
    std::string version;
    std::string relativePath;
    std::string sha256;
};

Status ParseVersionData(const std::string &yaml, const std::string &wantedVersion, VersionDataRecord &wanted)
{
    YamlNode root;
    Status status = ParseYaml(yaml, root);
    if (!status)
        return Status::Fail(status.code, "source version metadata is invalid: " + status.message);
    const YamlNode *versions = root.Find("vD");
    if (!root.IsMapping() || !versions || !versions->IsSequence())
        return Status::Fail(ERROR_BAD_FORMAT, "source version metadata has no version list");
    std::vector<VersionDataRecord> records;
    for (const YamlNode &entry : versions->items)
    {
        VersionDataRecord record;
        const YamlNode *version = entry.Find("v");
        const YamlNode *relativePath = entry.Find("rP");
        const YamlNode *sha256 = entry.Find("s256H");
        if (version) record.version = version->Text();
        if (relativePath) record.relativePath = relativePath->Text();
        if (sha256) record.sha256 = sha256->Text();
        records.push_back(record);
    }
    const auto match = std::find_if(records.begin(), records.end(), [&wantedVersion](const VersionDataRecord &record) {
        return record.version == wantedVersion;
    });
    if (match == records.end())
        return Status::Fail(ERROR_NOT_FOUND, "source version metadata does not contain package version " + wantedVersion);
    wanted = *match;
    uint8_t hash[32]{};
    if (!ParseHex256(wanted.sha256, hash) || wanted.relativePath.rfind("manifests/", 0) != 0 ||
        wanted.relativePath.find("..") != std::string::npos || wanted.relativePath.find('\\') != std::string::npos ||
        wanted.relativePath.find(':') != std::string::npos || wanted.relativePath.find('?') != std::string::npos)
        return Status::Fail(ERROR_BAD_FORMAT, "source version metadata contains an invalid manifest path or hash");
    return Status::Ok();
}

bool ValidPackageIdentifier(const std::string &id)
{
    if (id.empty() || id.size() > 128)
        return false;
    std::size_t segments = 1;
    std::size_t segmentLength = 0;
    for (const unsigned char character : id)
    {
        if (character == '.')
        {
            if (!segmentLength)
                return false;
            ++segments;
            segmentLength = 0;
            continue;
        }
        if (character <= 0x20 || character == 0x7f || std::strchr("\\/:*?\"<>|", character))
            return false;
        ++segmentLength;
    }
    return segmentLength && segments >= 2 && segments <= 8;
}

} // namespace

SourceManager::SourceManager()
{
    InitializeCriticalSection(&lock_);
    cacheDirectory_ = IsAdministrator() ? JoinPath(ProtectedFolderPath(), L"source") : LocalCacheDirectory();
    packagePath_ = JoinPath(cacheDirectory_, L"source2.msix");
    versionPath_ = JoinPath(cacheDirectory_, L"source2.version");
}

SourceManager::~SourceManager()
{
    DeleteCriticalSection(&lock_);
}

/* Programs of the same user without the rights of an administrator must not choose what an administrator installs */
Status SourceManager::PrepareCache() const
{
    const Status status = IsAdministrator() ? MakeProtectedFolder() : Status::Ok();
    return status ? EnsureDirectory(cacheDirectory_) : status;
}

Status SourceManager::ActivateSource(const std::wstring &sourcePackage, bool copyPackage)
{
    /* Nobody can write to the package between the check and the copy */
    const std::unique_ptr<void, decltype(&CloseHandle)> held(
        CreateFileW(sourcePackage.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr), &CloseHandle);
    if (held.get() == INVALID_HANDLE_VALUE)
    {
        const DWORD error = GetLastError();
        return Status::Fail(error, "cannot open the WinGet source package: " + WindowsErrorMessage(error));
    }
    SourcePackageContents contents;
    Status status = LoadSourcePackage(sourcePackage, contents);
    if (!status) return status;
    status = VerifySourcePackageTrust(contents, !copyPackage);
    if (!status) return status;

    SourceVersion version{};
    if (!ReadManifestVersion(std::string(contents.manifest.begin(), contents.manifest.end()), version))
        return Status::Fail(ERROR_BAD_FORMAT, "the WinGet source package has no valid version");
    status = CheckSourceVersion(versionPath_, version);
    if (!status) return status;
    SQLiteIndex validatedIndex;
    status = validatedIndex.Open(std::move(contents.index));
    if (!status) return status;

    if (copyPackage)
    {
        std::vector<uint8_t> packageBytes;
        status = ReadFileBytes(sourcePackage, packageBytes, static_cast<std::size_t>(MaximumSourcePackageSize));
        if (status) status = AtomicWriteBytes(packagePath_, packageBytes);
        if (!status) return status;
    }
    /* After the package: a stop in between must not leave a package that is older than its record */
    status = AcceptSourceVersion(versionPath_, version);
    if (!status) return status;
    index_.Swap(validatedIndex);
    ready_ = true;
    return Status::Ok();
}

Status SourceManager::UpdateUnlocked()
{
    ready_ = false;
    Status status = PrepareCache();
    if (!status) return status;
    const std::wstring downloaded = packagePath_ + L".download";
    std::printf("Updating source: winget\n");
    status = http_.Download(CommunitySourceUrl, downloaded, std::wstring(), MaximumSourcePackageSize);
    if (!status) return status;
    status = ActivateSource(downloaded, true);
    DeleteFileW(downloaded.c_str());
    if (!status) return status;
    std::printf("Source signature, block map, and index verified.\n");
    std::printf("Source updated successfully.\n");
    return Status::Ok();
}

Status SourceManager::Update()
{
    Guard guard(lock_);
    CacheLock lock;
    Status status = lock.Acquire();
    return status ? UpdateUnlocked() : status;
}

Status SourceManager::Import(const std::wstring &packagePath)
{
    Guard guard(lock_);
    CacheLock lock;
    Status status = lock.Acquire();
    if (status) status = PrepareCache();
    if (!status) return status;
    ready_ = false;
    const bool copy = _wcsicmp(packagePath.c_str(), packagePath_.c_str()) != 0;
    status = ActivateSource(packagePath, copy);
    if (!status) return status;
    std::printf("Source signature, block map, and index verified.\n");
    std::printf("Source imported successfully.\n");
    return Status::Ok();
}

Status SourceManager::EnsureReady()
{
    Guard guard(lock_);
    if (ready_) return Status::Ok();
    CacheLock lock;
    Status status = lock.Acquire();
    if (status) status = PrepareCache();
    if (!status) return status;
    if (GetFileAttributesW(packagePath_.c_str()) == INVALID_FILE_ATTRIBUTES)
        return UpdateUnlocked();
    const bool updateDue = CachedSourceUpdateDue(packagePath_);
    if (updateDue)
    {
        status = UpdateUnlocked();
        if (status) return status;
        std::fprintf(stderr, "lntget: failed in attempting to update the source: winget (%s)\n", status.message.c_str());
    }
    status = ActivateSource(packagePath_, false);
    if (!status)
    {
        if (updateDue) return status;
        std::fprintf(stderr, "lntget: the cached source is not used; refreshing it (%s)\n", status.message.c_str());
        return UpdateUnlocked();
    }
    return Status::Ok();
}

Status SourceManager::Search(const PackageQuery &query, std::vector<PackageRecord> &results)
{
    Guard guard(lock_);
    Status status = EnsureReady();
    return status ? index_.Search(query, results) : status;
}

Status SourceManager::Resolve(const PackageQuery &query, PackageRecord &package)
{
    Guard guard(lock_);
    Status status = EnsureReady();
    if (!status) return status;
    PackageQuery packageQuery = query;
    packageQuery.count = 2;
    std::vector<PackageRecord> results;
    status = index_.Search(packageQuery, results);
    if (!status) return status;
    if (results.empty())
        return Status::Fail(ERROR_NOT_FOUND, "no package found matching " + query.text);
    if (results.size() > 1 && query.field == SearchField::Any &&
        results[0].id != query.text && results[0].name != query.text && results[0].moniker != query.text)
        return Status::Fail(ERROR_MORE_DATA, "multiple packages match; use --id with an exact package identifier");
    package = results[0];
    return Status::Ok();
}

Status SourceManager::LoadArpCorrelation(std::map<std::string, PackageRecord> &productCodes,
                                         std::map<std::string, PackageRecord> &packages)
{
    Guard guard(lock_);
    Status status = EnsureReady();
    return status ? index_.LoadArpCorrelation(productCodes, packages) : status;
}

Status SourceManager::LoadCatalog(Catalog &catalog)
{
    Guard guard(lock_);
    Status status = EnsureReady();
    return status ? index_.LoadCatalog(catalog) : status;
}

Status SourceManager::FetchInstallerManifest(const PackageRecord &package, std::string &yaml)
{
    Guard guard(lock_);
    Status status = EnsureReady();
    if (!status) return status;
    if (!ValidPackageIdentifier(package.id))
        return Status::Fail(ERROR_BAD_FORMAT, "source index contains an invalid package identifier");
    bool emptyHash = true;
    for (const uint8_t value : package.manifestHash)
    {
        if (value != 0)
            emptyHash = false;
    }
    if (emptyHash)
        return Status::Fail(ERROR_BAD_FORMAT, "source index package record has no version-data hash");

    const std::string versionDataHash = HexLower(package.manifestHash, sizeof(package.manifestHash));
    const std::wstring versionDataUrl = std::wstring(CommunitySourceBase) + L"packages/" + UrlEncodePath(package.id) +
                                        L"/" + WideFromUtf8(versionDataHash.substr(0, 8)) + L"/versionData.mszyml";
    HttpResponse response;
    status = http_.Get(versionDataUrl, std::wstring(), response);
    if (!status) return status;
    if (response.statusCode != HTTP_STATUS_OK)
        return Status::Fail(ERROR_INVALID_DATA, "version metadata service returned status " + DecimalString(response.statusCode));
    uint8_t actualVersionDataHash[32]{};
    status = HashBytesSha256(response.body.data(), response.body.size(), actualVersionDataHash);
    if (!status) return status;
    if (std::memcmp(actualVersionDataHash, package.manifestHash, sizeof(actualVersionDataHash)) != 0)
        return Status::Fail(ERROR_CRC, "downloaded version metadata does not match the signed source index hash");

    std::string versionDataYaml;
    status = DecompressMsZip(response.body, versionDataYaml);
    if (!status) return status;
    VersionDataRecord version;
    status = ParseVersionData(versionDataYaml, package.version, version);
    if (!status) return status;

    const std::wstring manifestUrl = std::wstring(CommunitySourceBase) + UrlEncodePath(version.relativePath);
    response = HttpResponse();
    status = http_.Get(manifestUrl, std::wstring(), response);
    if (!status) return status;
    if (response.statusCode != HTTP_STATUS_OK)
        return Status::Fail(ERROR_INVALID_DATA, "manifest service returned status " + DecimalString(response.statusCode));
    uint8_t expectedManifestHash[32]{};
    uint8_t actualManifestHash[32]{};
    if (!ParseHex256(version.sha256, expectedManifestHash))
        return Status::Fail(ERROR_BAD_FORMAT, "version metadata manifest hash is invalid");
    status = HashBytesSha256(response.body.data(), response.body.size(), actualManifestHash);
    if (!status) return status;
    if (std::memcmp(actualManifestHash, expectedManifestHash, sizeof(actualManifestHash)) != 0)
        return Status::Fail(ERROR_CRC, "downloaded manifest does not match the signed version metadata hash");
    yaml.assign(reinterpret_cast<const char *>(response.body.data()), response.body.size());
    return Status::Ok();
}

Status RunSourceSelfTests()
{
    static const char *const Valid[] = {"7zip.7zip", "Notepad++.Notepad++", "Mozilla.Firefox.ESR", "Microsoft.VCRedist.2015+.x64"};
    static const char *const Invalid[] = {"", "Single", "a..b", "a.b.", ".a.b", "a/b.c", "a\\b.c", "a b.c", "a.b:c", "a.b.c.d.e.f.g.h.i"};
    for (const char *id : Valid)
    {
        if (!ValidPackageIdentifier(id))
            return Status::Fail(ERROR_ASSERTION_FAILURE, std::string("package identifier self-test rejected ") + id);
    }
    for (const char *id : Invalid)
    {
        if (ValidPackageIdentifier(id))
            return Status::Fail(ERROR_ASSERTION_FAILURE, std::string("package identifier self-test accepted ") + id);
    }
    static const struct
    {
        ULONGLONG lastUpdate;
        ULONGLONG now;
        bool due;
    } UpdateCases[] = {
        {1000, 1000, false},
        {1000, 1000 + SourceAutoUpdateInterval, false},
        {1000, 1001 + SourceAutoUpdateInterval, true},
        {1001 + SourceAutoUpdateInterval, 1000, false},
        {0, ~0ull, true},
    };
    for (const auto &test : UpdateCases)
    {
        if (SourceUpdateDue(test.lastUpdate, test.now) != test.due)
            return Status::Fail(ERROR_ASSERTION_FAILURE, "source auto-update interval self-test failed");
    }
    if (const char *const failure = TestSourceVersion())
        return Status::Fail(ERROR_ASSERTION_FAILURE, std::string("source version self-test failed: ") + failure);
    SQLiteIndex index;
    if (index.Open({}) || index.Open(std::vector<uint8_t>(4096, 'x')))
        return Status::Fail(ERROR_ASSERTION_FAILURE, "bytes that are no index are accepted");
    return Status::Ok();
}

} // namespace lntget
