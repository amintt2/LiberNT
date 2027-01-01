/*
 * PROJECT:     LiberNT package manager
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     The steps of the ownership rules on the file system and the registry
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define NOMINMAX
#include <windows.h>
#include <shlobj.h>
#include <winioctl.h>

#include "places.hpp"
#include "hash.hpp"
#include "installer.hpp"
#include "portable.hpp"

#include <cstdio>
#include <cstring>
#include <cwchar>

namespace lntget
{

namespace
{

constexpr std::size_t CopyBytes = 64 * 1024;
constexpr wchar_t NtPathPrefix[] = L"\\??\\";

/* The head of a symbolic link, which the names follow */
struct SymbolicLinkData
{
    ULONG tag;
    USHORT length;
    USHORT reserved;
    USHORT targetOffset;
    USHORT targetLength;
    USHORT shownOffset;
    USHORT shownLength;
    ULONG flags;
};

class OpenFile
{
public:
    OpenFile(const std::wstring &path, DWORD access, DWORD creation, DWORD flags = 0) :
        handle_(CreateFileW(path.c_str(), access, FILE_SHARE_READ, nullptr, creation, FILE_FLAG_OPEN_REPARSE_POINT | flags, nullptr)),
        error_(handle_ == INVALID_HANDLE_VALUE ? GetLastError() : ERROR_SUCCESS)
    {
    }
    OpenFile(const OpenFile &) = delete;
    OpenFile &operator=(const OpenFile &) = delete;
    ~OpenFile()
    {
        if (handle_ != INVALID_HANDLE_VALUE)
            CloseHandle(handle_);
    }
    HANDLE Handle() const { return handle_; }
    DWORD Error() const { return error_; }

private:
    HANDLE handle_;
    DWORD error_;
};

bool IsAbsent(DWORD error)
{
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
}

DWORD Result(BOOL done)
{
    return done ? ERROR_SUCCESS : GetLastError();
}

/* Empty if the file system does not tell two files apart */
std::wstring IdentityOf(HANDLE file)
{
    BY_HANDLE_FILE_INFORMATION information{};
    if (!GetFileInformationByHandle(file, &information) || (!information.nFileIndexHigh && !information.nFileIndexLow))
        return std::wstring();
    const unsigned long long number = (static_cast<unsigned long long>(information.nFileIndexHigh) << 32) | information.nFileIndexLow;
    const unsigned long long created =
        (static_cast<unsigned long long>(information.ftCreationTime.dwHighDateTime) << 32) | information.ftCreationTime.dwLowDateTime;
    return DecimalWideString(information.dwVolumeSerialNumber) + L":" + DecimalWideString(number) + L":" + DecimalWideString(created);
}

DWORD DeleteByHandle(HANDLE file)
{
    FILE_BASIC_INFO basic{};
    if (!GetFileInformationByHandleEx(file, FileBasicInfo, &basic, sizeof(basic)))
        return GetLastError();
    const DWORD attributes = basic.FileAttributes;
    const bool readOnly = (attributes & FILE_ATTRIBUTE_READONLY) != 0;
    basic = FILE_BASIC_INFO{};
    basic.FileAttributes = FILE_ATTRIBUTE_NORMAL;
    if (readOnly && !SetFileInformationByHandle(file, FileBasicInfo, &basic, sizeof(basic)))
        return GetLastError();
    FILE_DISPOSITION_INFO disposition{};
    disposition.DeleteFile = TRUE;
    const DWORD error = Result(SetFileInformationByHandle(file, FileDispositionInfo, &disposition, sizeof(disposition)));
    basic.FileAttributes = attributes;
    if (error && readOnly)
        SetFileInformationByHandle(file, FileBasicInfo, &basic, sizeof(basic));
    return error;
}

/* Empty if the file is no symbolic link */
DWORD ReadSymbolicLink(HANDLE file, std::wstring &target)
{
    std::vector<uint8_t> buffer(MAXIMUM_REPARSE_DATA_BUFFER_SIZE);
    SymbolicLinkData link{};
    DWORD read = 0;
    target.clear();
    if (!DeviceIoControl(file, FSCTL_GET_REPARSE_POINT, nullptr, 0, buffer.data(), static_cast<DWORD>(buffer.size()), &read, nullptr))
        return GetLastError() == ERROR_NOT_A_REPARSE_POINT ? ERROR_SUCCESS : GetLastError();
    if (read < sizeof(link))
        return ERROR_SUCCESS;
    std::memcpy(&link, buffer.data(), sizeof(link));
    if (link.tag != IO_REPARSE_TAG_SYMLINK || sizeof(link) + link.targetOffset + link.targetLength > read)
        return ERROR_SUCCESS;
    target.resize(link.targetLength / sizeof(wchar_t));
    std::memcpy(target.data(), buffer.data() + sizeof(link) + link.targetOffset, target.size() * sizeof(wchar_t));
    if (target.compare(0, std::wcslen(NtPathPrefix), NtPathPrefix) == 0)
        target.erase(0, std::wcslen(NtPathPrefix));
    return ERROR_SUCCESS;
}

/* For a Start menu on another volume */
DWORD CopyAcross(HANDLE source, const std::wstring &target, std::wstring &record)
{
    const OpenFile copy(target, GENERIC_READ | GENERIC_WRITE | DELETE, CREATE_NEW);
    std::vector<uint8_t> bytes(CopyBytes);
    DWORD read = 0, written = 0, error = copy.Error();
    if (error)
        return error;
    if (SetFilePointer(source, 0, nullptr, FILE_BEGIN) == INVALID_SET_FILE_POINTER)
        error = GetLastError();
    do
    {
        if (!error)
            error = Result(ReadFile(source, bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr));
        if (!error && read && (!WriteFile(copy.Handle(), bytes.data(), read, &written, nullptr) || written != read))
            error = written == read ? GetLastError() : ERROR_DISK_FULL;
    } while (!error && read);
    std::wstring copied;
    if (!error)
        error = Result(FlushFileBuffers(copy.Handle()));
    if (!error && SetFilePointer(copy.Handle(), 0, nullptr, FILE_BEGIN) == INVALID_SET_FILE_POINTER)
        error = GetLastError();
    if (!error)
        error = ReadFileRecord(copy.Handle(), copied).code;
    if (!error && copied != WithIdentity(record, IdentityOf(copy.Handle())))
        error = ERROR_FILE_INVALID;
    if (!error)
        error = DeleteByHandle(source);
    if (error)
        DeleteByHandle(copy.Handle());
    else
        record = copied;
    return error;
}

} // namespace

unsigned long FilePlaces::Look(const std::wstring &path, Found &found)
{
    const DWORD attributes = GetFileAttributesW(path.c_str());
    found = Found::Nothing;
    if (attributes == INVALID_FILE_ATTRIBUTES)
    {
        const DWORD error = GetLastError();
        return IsAbsent(error) ? ERROR_SUCCESS : error;
    }
    found = (attributes & FILE_ATTRIBUTE_REPARSE_POINT) ? Found::Link : (attributes & FILE_ATTRIBUTE_DIRECTORY) ? Found::Folder : Found::File;
    return ERROR_SUCCESS;
}

unsigned long FilePlaces::RemoveFile(const std::wstring &path, const std::wstring &record)
{
    const OpenFile file(path, GENERIC_READ | DELETE | FILE_WRITE_ATTRIBUTES, OPEN_EXISTING);
    BY_HANDLE_FILE_INFORMATION information{};
    if (file.Error())
        return IsAbsent(file.Error()) ? ERROR_SUCCESS : file.Error();
    if (!GetFileInformationByHandle(file.Handle(), &information))
        return GetLastError();
    std::wstring current;
    if (!(information.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
    {
        const Status status = ReadFileRecord(file.Handle(), current);
        if (!status) return status.code;
    }
    if (Proves(record, current))
        return DeleteByHandle(file.Handle());
    Kept(path);
    return ERROR_SUCCESS;
}

unsigned long FilePlaces::RemoveFolder(const std::wstring &path)
{
    return Result(RemoveDirectoryW(path.c_str()));
}

unsigned long FilePlaces::RemoveTree(const std::wstring &path)
{
    DeleteDirectoryTree(path);
    return ERROR_SUCCESS;
}

unsigned long FilePlaces::MakeFolder(const std::wstring &path)
{
    return Result(CreateDirectoryW(path.c_str(), nullptr));
}

unsigned long FilePlaces::Move(const std::wstring &source, const std::wstring &target)
{
    return Result(MoveFileExW(source.c_str(), target.c_str(), 0));
}

/* The handle stays on the file, so the identity is that of the moved file and of no other */
unsigned long FilePlaces::MoveFile(const std::wstring &source, const std::wstring &target, std::wstring &record)
{
    const OpenFile file(source, GENERIC_READ | DELETE | FILE_WRITE_ATTRIBUTES, OPEN_EXISTING);
    if (file.Error())
        return file.Error();
    const std::size_t length = target.size() * sizeof(wchar_t);
    std::vector<uint8_t> buffer(sizeof(FILE_RENAME_INFO) + length);
    auto *const rename = reinterpret_cast<FILE_RENAME_INFO *>(buffer.data());
    rename->FileNameLength = static_cast<DWORD>(length);
    std::memcpy(rename->FileName, target.data(), length);
    const DWORD error =
        Result(SetFileInformationByHandle(file.Handle(), FileRenameInfo, rename, static_cast<DWORD>(buffer.size())));
    if (error == ERROR_NOT_SAME_DEVICE)
        return CopyAcross(file.Handle(), target, record);
    if (!error)
        record = WithIdentity(record, IdentityOf(file.Handle()));
    return error;
}

unsigned long FilePlaces::MakeStartLink(const std::wstring &link, const std::wstring &target, std::wstring &record)
{
    const Status status = CreateStartLink(link, target);
    if (!status) return status.code;
    const OpenFile file(link, GENERIC_READ, OPEN_EXISTING);
    return file.Error() ? file.Error() : ReadFileRecord(file.Handle(), record).code;
}

unsigned long FilePlaces::MakeCommandLink(const std::wstring &link, const std::wstring &target)
{
    return Result(CreateSymbolicLinkW(link.c_str(), target.c_str(), SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE));
}

unsigned long FilePlaces::RemoveCommandLink(const std::wstring &link, const std::wstring &folder)
{
    const OpenFile file(link, FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES | DELETE, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS);
    if (file.Error())
        return IsAbsent(file.Error()) ? ERROR_SUCCESS : file.Error();
    std::wstring target;
    const DWORD error = ReadSymbolicLink(file.Handle(), target);
    if (error)
        return error;
    if (IsInside(target, folder))
        return DeleteByHandle(file.Handle());
    Kept(link);
    return ERROR_SUCCESS;
}

unsigned long FilePlaces::Register(const OwnedFiles &)
{
    return ERROR_NOT_SUPPORTED;
}

unsigned long FilePlaces::SaveRecords(const OwnedFiles &)
{
    return ERROR_NOT_SUPPORTED;
}

unsigned long FilePlaces::Unregister()
{
    return ERROR_NOT_SUPPORTED;
}

void FilePlaces::Kept(const std::wstring &path)
{
    OutputDebugStringA(("[LNTGET:PORTABLE] keeping " + Utf8FromWide(path) + ", which is not proven to be the program's\n").c_str());
}

void FilePlaces::Renamed(const std::wstring &path, const std::wstring &kept)
{
    std::printf("Kept %s as %s\n", Utf8FromWide(path).c_str(), Utf8FromWide(kept).c_str());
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
        record = MakeRecord(DecimalWideString(static_cast<unsigned long long>(size.QuadPart)) + L":" +
                            WideFromUtf8(HexLower(digest, sizeof(digest))), IdentityOf(file));
    return status;
}

Status WriteRecords(HKEY key, const OwnedFiles &owned)
{
    Status status = SetMultiString(key, L"LntGetFiles", owned.files);
    if (status) status = SetMultiString(key, L"LntGetFileRecords", owned.fileRecords);
    if (status) status = SetMultiString(key, L"LntGetFolders", owned.folders);
    if (status) status = SetString(key, L"LntGetStartLink", owned.startLink);
    if (status) status = SetString(key, L"LntGetStartLinkRecord", owned.startLinkRecord);
    return status;
}

std::wstring WorkPath(const std::wstring &folder)
{
    return JoinPath(folder, L".lntget-add-" + DecimalWideString(GetCurrentProcessId()) + L"-" + DecimalWideString(GetTickCount64()));
}

} // namespace lntget
