/*
 * PROJECT:     LiberNT package manager
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Adds a program that comes as one file or one archive, without an installer
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define NOMINMAX
#include <windows.h>
#include <shlobj.h>

#include "dropped.hpp"
#include "addcodes.h"
#include "archive.hpp"
#include "installer.hpp"
#include "portable.hpp"
#include "util.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace lntget
{

namespace
{

constexpr std::size_t MaximumNameLength = 64;
constexpr std::size_t MaximumFiles = 20000;
constexpr std::size_t MaximumMarkBytes = 64 * 1024;
constexpr std::size_t ScanBytes = 1024 * 1024;
constexpr std::size_t NsisAlignment = 512;
constexpr std::size_t NsisSignatureOffset = 4;
constexpr char NsisSignature[] = "\xEF\xBE\xAD\xDENullsoftInst";
constexpr char InnoSignature[] = "Inno Setup Setup Data (";
constexpr char SevenZipSignature[] = ";!@Install@!UTF-8!";

enum class ImageKind
{
    Other,
    Program,
    Installer,
};

struct ProgramTree
{
    std::vector<std::wstring> files;
    std::vector<std::wstring> folders;
    unsigned long long bytes = 0;
};

Status LastError(const std::string &what)
{
    const DWORD error = GetLastError();
    return Status::Fail(error ? error : ERROR_GEN_FAILURE, what + ": " + WindowsErrorMessage(error));
}

bool HasExtension(const std::wstring &path, const wchar_t *extension)
{
    const std::size_t length = wcslen(extension);
    return path.size() > length && _wcsicmp(path.c_str() + path.size() - length, extension) == 0;
}

std::wstring FileNameOf(const std::wstring &path)
{
    return path.substr(path.find_last_of(L"\\/") + 1);
}

std::wstring StemOf(const std::wstring &path)
{
    const std::wstring name = FileNameOf(path);
    return name.substr(0, name.rfind(L'.'));
}

/* The name becomes a folder, a link and a registry key, and the user reads it */
std::wstring CleanName(const std::wstring &text)
{
    std::wstring name;
    for (const wchar_t character : text)
    {
        const bool direction = character == 0x200E || character == 0x200F || (character >= 0x202A && character <= 0x202E) ||
                               (character >= 0x2066 && character <= 0x2069);
        if (character >= 0x20 && !direction && !wcschr(L"\\/:*?\"<>|", character))
            name.push_back(character);
    }
    name.erase(0, name.find_first_not_of(L' '));
    name.erase(name.find_last_not_of(L" .") + 1);
    return name.size() > MaximumNameLength || IsReservedName(name) ? std::wstring() : name;
}

class ImageFile
{
public:
    explicit ImageFile(const std::wstring &path) :
        handle_(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr))
    {
    }
    ImageFile(const ImageFile &) = delete;
    ImageFile &operator=(const ImageFile &) = delete;
    ~ImageFile()
    {
        if (handle_ != INVALID_HANDLE_VALUE)
            CloseHandle(handle_);
    }

    DWORD Read(unsigned long long offset, void *buffer, DWORD size) const
    {
        OVERLAPPED position{};
        DWORD read = 0;
        position.Offset = static_cast<DWORD>(offset);
        position.OffsetHigh = static_cast<DWORD>(offset >> 32);
        return handle_ != INVALID_HANDLE_VALUE && ReadFile(handle_, buffer, size, &read, &position) ? read : 0;
    }

private:
    HANDLE handle_;
};

bool HoldsInstallerData(const std::vector<char> &bytes, std::size_t size, unsigned long long offset)
{
    const char *const begin = bytes.data();
    const char *const end = begin + size;
    for (const char *signature : {InnoSignature, SevenZipSignature})
    {
        if (std::search(begin, end, signature, signature + std::strlen(signature)) != end)
            return true;
    }
    const std::size_t length = sizeof(NsisSignature) - 1;
    for (const char *found = begin; (found = std::search(found, end, NsisSignature, NsisSignature + length)) != end; ++found)
    {
        if ((offset + static_cast<std::size_t>(found - begin)) % NsisAlignment == NsisSignatureOffset)
            return true;
    }
    return false;
}

bool AsksForAdministrator(const std::wstring &path)
{
    static constexpr char Level[] = "requireAdministrator";
    HMODULE module = LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (!module)
        return false;
    bool found = false;
    HRSRC resource = FindResourceW(module, MAKEINTRESOURCEW(1), MAKEINTRESOURCEW(24));
    HGLOBAL loaded = resource ? LoadResource(module, resource) : nullptr;
    const char *text = loaded ? static_cast<const char *>(LockResource(loaded)) : nullptr;
    if (text)
    {
        const char *const end = text + SizeofResource(module, resource);
        found = std::search(text, end, Level, Level + sizeof(Level) - 1) != end;
    }
    FreeLibrary(module);
    return found;
}

ImageKind InspectImage(const std::wstring &path, bool contents)
{
    ImageFile file(path);
    IMAGE_DOS_HEADER dos{};
    struct
    {
        DWORD signature;
        IMAGE_FILE_HEADER header;
        IMAGE_OPTIONAL_HEADER32 optional;
    } image{};
    constexpr DWORD smallest = sizeof(DWORD) + sizeof(IMAGE_FILE_HEADER) +
                               FIELD_OFFSET(IMAGE_OPTIONAL_HEADER32, Subsystem) + sizeof(WORD);
    if (file.Read(0, &dos, sizeof(dos)) != sizeof(dos) || dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew <= 0 ||
        file.Read(static_cast<DWORD>(dos.e_lfanew), &image, sizeof(image)) < smallest ||
        image.signature != IMAGE_NT_SIGNATURE || !(image.header.Characteristics & IMAGE_FILE_EXECUTABLE_IMAGE) ||
        (image.header.Characteristics & IMAGE_FILE_DLL) ||
        (image.optional.Subsystem != IMAGE_SUBSYSTEM_WINDOWS_GUI && image.optional.Subsystem != IMAGE_SUBSYSTEM_WINDOWS_CUI))
        return ImageKind::Other;
    if (!contents)
        return ImageKind::Program;

    const unsigned long long sections = static_cast<unsigned long long>(dos.e_lfanew) + sizeof(DWORD) +
                                        sizeof(IMAGE_FILE_HEADER) + image.header.SizeOfOptionalHeader;
    for (WORD index = 0; index < image.header.NumberOfSections; ++index)
    {
        IMAGE_SECTION_HEADER section{};
        if (file.Read(sections + index * sizeof(section), &section, sizeof(section)) != sizeof(section))
            break;
        if (std::memcmp(section.Name, ".wixburn", IMAGE_SIZEOF_SHORT_NAME) == 0)
            return ImageKind::Installer;
    }
    std::vector<char> bytes(ScanBytes + NsisAlignment);
    unsigned long long offset = 0;
    DWORD read = 0;
    while ((read = file.Read(offset, bytes.data(), static_cast<DWORD>(bytes.size()))) != 0)
    {
        if (HoldsInstallerData(bytes, read, offset))
            return ImageKind::Installer;
        offset += ScanBytes;
    }
    return AsksForAdministrator(path) ? ImageKind::Installer : ImageKind::Program;
}

std::wstring VersionText(const std::wstring &path, const wchar_t *field)
{
    DWORD ignored = 0;
    const DWORD size = GetFileVersionInfoSizeW(path.c_str(), &ignored);
    std::vector<uint8_t> data(size);
    if (!size || !GetFileVersionInfoW(path.c_str(), 0, size, data.data()))
        return std::wstring();
    struct Translation
    {
        WORD language;
        WORD codePage;
    } *translation = nullptr;
    UINT length = 0;
    wchar_t query[64]{};
    if (!VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void **>(&translation), &length) ||
        length < sizeof(*translation))
        return std::wstring();
    swprintf(query, ARRAYSIZE(query), L"\\StringFileInfo\\%04x%04x\\%ls", translation->language, translation->codePage, field);
    wchar_t *text = nullptr;
    if (!VerQueryValueW(data.data(), query, reinterpret_cast<void **>(&text), &length) || !text)
        return std::wstring();
    return std::wstring(text, wcsnlen(text, length));
}

Status ListTree(const std::wstring &root, const std::wstring &relative, ProgramTree &tree)
{
    WIN32_FIND_DATAW data{};
    HANDLE find = FindFirstFileW(JoinPath(JoinPath(root, relative), L"*").c_str(), &data);
    if (find == INVALID_HANDLE_VALUE)
        return LastError("cannot list the program");
    Status status = Status::Ok();
    do
    {
        const std::wstring name = data.cFileName;
        if (name == L"." || name == L"..")
            continue;
        const std::wstring child = relative.empty() ? name : JoinPath(relative, name);
        if (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)
            status = Status::Fail(ERROR_BAD_FORMAT, "the program contains a link: " + Utf8FromWide(child));
        else if (tree.files.size() + tree.folders.size() >= MaximumFiles)
            status = Status::Fail(ERROR_FILE_TOO_LARGE, "the archive has too many files");
        else if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        {
            tree.folders.push_back(child);
            status = ListTree(root, child, tree);
        }
        else
        {
            tree.files.push_back(child);
            tree.bytes += (static_cast<unsigned long long>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
        }
    } while (status && FindNextFileW(find, &data));
    if (status && GetLastError() != ERROR_NO_MORE_FILES)
        status = LastError("cannot list the program");
    FindClose(find);
    return status;
}

/* The files keep the Internet mark of what they come from, or nothing is added */
Status CopyMark(const std::wstring &source, const std::wstring &root, const ProgramTree &tree)
{
    static constexpr wchar_t Mark[] = L":Zone.Identifier";
    std::vector<uint8_t> bytes;
    Status status = ReadFileBytes(source + Mark, bytes, MaximumMarkBytes);
    if (!status)
    {
        const bool unmarked = status.code == ERROR_FILE_NOT_FOUND || status.code == ERROR_PATH_NOT_FOUND ||
                              status.code == ERROR_INVALID_NAME;
        return unmarked ? Status::Ok() : status;
    }
    for (const std::wstring &file : tree.files)
    {
        status = WriteFileBytes(JoinPath(root, file) + Mark, bytes);
        if (!status)
            return status;
    }
    return Status::Ok();
}

Status ChooseProgram(const std::wstring &root, const ProgramTree &tree, const std::wstring &wanted, std::wstring &program)
{
    std::vector<std::wstring> programs;
    for (const std::wstring &file : tree.files)
    {
        if (HasExtension(file, L".exe") && InspectImage(JoinPath(root, file), false) == ImageKind::Program)
            programs.push_back(file);
    }
    if (programs.empty())
        return Status::Fail(ERROR_BAD_EXE_FORMAT, "no program was found");
    if (wanted.empty() && programs.size() > 1)
    {
        for (const std::wstring &file : programs)
            std::printf(LNTGET_ADD_PROGRAM_LINE "%s\n", Utf8FromWide(file).c_str());
        return Status::Fail(LNTGET_ADD_CHOOSE, "the archive has several programs; choose one with --program");
    }
    const auto chosen = wanted.empty() ? programs.begin() :
        std::find_if(programs.begin(), programs.end(),
                     [&wanted](const std::wstring &file) { return _wcsicmp(file.c_str(), wanted.c_str()) == 0; });
    if (chosen == programs.end())
        return Status::Fail(ERROR_FILE_NOT_FOUND, "the archive does not contain this program");
    program = *chosen;
    return Status::Ok();
}

/* What each file is now, so that the removal can tell it from what the user made of it */
Status RecordFiles(const std::wstring &staging, const std::wstring &program, const ProgramTree &tree, ArpEntry &entry)
{
    std::vector<std::wstring> files(1, program);
    for (const std::wstring &file : tree.files)
    {
        if (file != program)
            files.push_back(file);
    }
    for (const std::wstring &file : files)
    {
        std::wstring record;
        HANDLE handle = CreateFileW(JoinPath(staging, file).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                    FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (handle == INVALID_HANDLE_VALUE)
            return LastError("cannot read a file of the program");
        const Status status = ReadFileRecord(handle, record);
        CloseHandle(handle);
        if (!status) return status;
        entry.files.push_back(JoinPath(entry.location, file));
        entry.fileRecords.push_back(record);
    }
    for (const std::wstring &folder : tree.folders)
        entry.folders.push_back(JoinPath(entry.location, folder));
    return Status::Ok();
}

Status AlreadyThere(const std::wstring &name)
{
    return Status::Fail(LNTGET_ADD_PRESENT, Utf8FromWide(name) + " is already there");
}

/* A cleanup that fails leaves the program in the list, where it can be removed again */
Status Undone(const Status &failure, const Status &cleanup)
{
    return cleanup ? failure : Status::Fail(failure.code, failure.message + "; the cleanup failed too: " + cleanup.message);
}

/* Only a key that did not exist is written, and only that one is taken back */
Status RegisterProgram(const ArpEntry &entry, unsigned long long bytes)
{
    HKEY key = nullptr;
    DWORD disposition = 0;
    const std::wstring subKey = std::wstring(ArpUninstallKey) + L"\\" + entry.keyName;
    const std::wstring uninstall = L"\"" + JoinPath(KnownFolder(CSIDL_SYSTEM), L"lntget.exe") +
                                   L"\" uninstall --product-code \"" + entry.keyName + L"\"";
    const LONG result = RegCreateKeyExW(HKEY_CURRENT_USER, subKey.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, &disposition);
    if (result != ERROR_SUCCESS)
        return Status::Fail(static_cast<DWORD>(result), "cannot register the program: " + WindowsErrorMessage(static_cast<DWORD>(result)));
    if (disposition != REG_CREATED_NEW_KEY)
    {
        RegCloseKey(key);
        return AlreadyThere(entry.name);
    }
    Status status = SetString(key, L"DisplayName", entry.name);
    if (status && !entry.version.empty()) status = SetString(key, L"DisplayVersion", entry.version);
    if (status) status = SetString(key, L"DisplayIcon", entry.files[0]);
    if (status) status = SetString(key, L"InstallDate", InstallDate());
    if (status) status = SetString(key, L"InstallLocation", entry.location);
    if (status) status = SetString(key, L"TargetFullPath", entry.files[0]);
    if (status) status = SetString(key, L"UninstallString", uninstall);
    if (status) status = SetString(key, L"WinGetInstallerType", L"portable");
    if (status) status = SetString(key, L"LntGetStartLink", entry.startLink);
    if (status) status = SetMultiString(key, L"LntGetFiles", entry.files);
    if (status) status = SetMultiString(key, L"LntGetFileRecords", entry.fileRecords);
    if (status) status = SetMultiString(key, L"LntGetFolders", entry.folders);
    if (status) status = SetDword(key, L"InstallDirectoryCreated", 1);
    if (status) status = SetDword(key, L"EstimatedSize", static_cast<DWORD>(std::min<unsigned long long>(bytes / 1024 + 1, MAXDWORD)));
    RegCloseKey(key);
    return status ? status : Undone(status, RemoveRegistration(entry));
}

/* Nothing that is there is replaced, and a place that cannot be read counts as an error and not as free */
Status RequireFree(const std::wstring &path, const std::wstring &name)
{
    if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES)
        return AlreadyThere(name);
    const DWORD error = GetLastError();
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? Status::Ok() :
           Status::Fail(error, "cannot look for " + Utf8FromWide(path) + ": " + WindowsErrorMessage(error));
}

Status MoveNew(const std::wstring &source, const std::wstring &target, DWORD flags, const std::wstring &name)
{
    if (MoveFileExW(source.c_str(), target.c_str(), flags))
        return Status::Ok();
    const DWORD error = GetLastError();
    return error == ERROR_ALREADY_EXISTS || error == ERROR_FILE_EXISTS ? AlreadyThere(name) :
           Status::Fail(error, "cannot create " + Utf8FromWide(target) + ": " + WindowsErrorMessage(error));
}

Status PublishProgram(const ArpEntry &entry, const std::wstring &staging, unsigned long long bytes)
{
    Status status = RegisterProgram(entry, bytes);
    if (!status) return status;
    status = MoveNew(staging, entry.location, 0, entry.name);
    if (!status)
        return Undone(status, RemoveRegistration(entry));

    const std::wstring link = JoinPath(staging, L"program.lnk");
    if (!CreateDirectoryW(staging.c_str(), nullptr))
        status = LastError("cannot create a folder for the Start menu link");
    if (status) status = CreateStartLink(link, entry.files[0]);
    if (status) status = MoveNew(link, entry.startLink, MOVEFILE_COPY_ALLOWED, entry.name);
    if (status) return status;
    ArpEntry added = entry;
    added.startLink.clear();
    return Undone(status, UninstallPortable(added));
}

Status AddFromStaging(const std::wstring &file, const std::wstring &wanted, const std::wstring &programs, const std::wstring &staging)
{
    Status status = Status::Ok();
    if (HasExtension(file, L".zip"))
        status = ExtractArchiveInto(file, staging, true);
    else
    {
        const std::wstring copy = JoinPath(staging, FileNameOf(file));
        if (!CopyFileW(file.c_str(), copy.c_str(), TRUE) || !SetFileAttributesW(copy.c_str(), FILE_ATTRIBUTE_NORMAL))
            status = LastError("cannot copy the program");
    }
    if (!status) return status;

    ProgramTree tree;
    std::wstring program;
    status = ListTree(staging, std::wstring(), tree);
    if (status) status = ChooseProgram(staging, tree, wanted, program);
    if (!status) return status;
    const std::wstring staged = JoinPath(staging, program);
    if (InspectImage(staged, true) == ImageKind::Installer)
        return Status::Fail(LNTGET_ADD_INSTALLER, "this is an installer; start it instead");

    std::wstring name = CleanName(VersionText(staged, L"FileDescription"));
    if (name.empty()) name = CleanName(StemOf(program));
    if (name.empty())
        return Status::Fail(ERROR_INVALID_NAME, "the program has no usable name");
    ArpEntry entry;
    entry.portable = true;
    entry.name = name;
    entry.version = VersionText(staged, L"ProductVersion");
    entry.keyName = AddedKeyPrefix + name;
    entry.location = JoinPath(programs, name);
    entry.startLink = JoinPath(KnownFolder(CSIDL_PROGRAMS), name + L".lnk");
    status = RequireFree(entry.location, name);
    if (status) status = RequireFree(entry.startLink, name);
    if (!status) return status;
    for (const std::wstring &path : tree.files)
    {
        if (JoinPath(entry.location, path).size() >= MAX_PATH)
            return Status::Fail(ERROR_FILENAME_EXCED_RANGE, "a file of the archive has a path that is too long");
    }
    status = CopyMark(file, staging, tree);
    if (status) status = RecordFiles(staging, program, tree, entry);
    if (status) status = PublishProgram(entry, staging, tree.bytes);
    if (!status) return status;
    std::printf("Added %s to %s\n", Utf8FromWide(name).c_str(), Utf8FromWide(entry.location).c_str());
    std::printf("LNTGET_ADD_DONE product=%s\n", Utf8FromWide(entry.keyName).c_str());
    return Status::Ok();
}

} // namespace

Status AddProgram(const std::wstring &file, const std::wstring &program)
{
    if (HasExtension(file, L".msi"))
        return Status::Fail(LNTGET_ADD_INSTALLER, "this is an installer; start it instead");
    if (!HasExtension(file, L".exe") && !HasExtension(file, L".zip"))
        return Status::Fail(ERROR_BAD_EXE_FORMAT, "only an .exe or a .zip file can be added");
    const std::wstring local = KnownFolder(CSIDL_LOCAL_APPDATA);
    if (local.empty())
        return Status::Fail(ERROR_PATH_NOT_FOUND, "the folder for programs was not found");

    InstallLock lock;
    Status status = lock.Acquire();
    if (!status) return status;
    const std::wstring programs = JoinPath(local, L"Programs");
    status = EnsureDirectory(programs);
    if (!status) return status;
    const std::wstring staging = JoinPath(programs, L".lntget-add-" + DecimalWideString(GetCurrentProcessId()) + L"-" +
                                                    DecimalWideString(GetTickCount64()));
    if (!CreateDirectoryW(staging.c_str(), nullptr))
        return LastError("cannot create a folder for the program");
    status = AddFromStaging(file, program, programs, staging);
    if (GetFileAttributesW(staging.c_str()) != INVALID_FILE_ATTRIBUTES)
        DeleteDirectoryTree(staging);
    return status;
}

Status RunDroppedSelfTests()
{
    if (CleanName(L" Tool: 2.0. ") != L"Tool 2.0" || CleanName(L"..\\..\\x") != L"....x" || !CleanName(L"...").empty() ||
        !CleanName(L"nul.txt").empty() || !CleanName(L"COM1").empty() || CleanName(L"Coma") != L"Coma" || CleanName(L"Console") != L"Console" ||
        CleanName(L"a\x202E" L"b") != L"ab" || !CleanName(std::wstring(MaximumNameLength + 1, L'a')).empty())
        return Status::Fail(ERROR_ASSERTION_FAILURE, "program name self-test failed");
    std::vector<char> bytes(NsisAlignment * 2);
    std::memcpy(bytes.data() + NsisAlignment + NsisSignatureOffset, NsisSignature, sizeof(NsisSignature) - 1);
    if (!HoldsInstallerData(bytes, bytes.size(), 0) || HoldsInstallerData(bytes, bytes.size(), 1))
        return Status::Fail(ERROR_ASSERTION_FAILURE, "installer signature self-test failed");
    return Status::Ok();
}

} // namespace lntget
