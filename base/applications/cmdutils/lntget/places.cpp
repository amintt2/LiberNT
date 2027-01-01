/*
 * PROJECT:     LiberNT package manager
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     The steps of the ownership rules on the file system and the registry
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define NOMINMAX
#include <windows.h>
#include <aclapi.h>
#include <sddl.h>
#include <shlobj.h>
#include <winternl.h>

#include "places.hpp"
#include "hash.hpp"
#include "portable.hpp"
#include "protected.hpp"

#include <cstdio>
#include <cstring>

extern "C" NTSTATUS NTAPI NtDeleteKey(HANDLE KeyHandle);

namespace lntget
{

namespace
{

constexpr std::size_t CopyBytes = 64 * 1024;
constexpr DWORD ShareAll = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;

class OpenFile
{
public:
    /* Nobody may write to a file between the comparison and the removal. Folders and links have nothing to write to. */
    OpenFile(const std::wstring &path, DWORD access, DWORD creation, DWORD share = FILE_SHARE_READ) :
        handle_(CreateFileW(path.c_str(), access, share, nullptr, creation, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr)),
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

Found KindOf(DWORD attributes)
{
    return (attributes & FILE_ATTRIBUTE_REPARSE_POINT) ? Found::Link : (attributes & FILE_ATTRIBUTE_DIRECTORY) ? Found::Folder : Found::File;
}

Found KindOf(Kind kind)
{
    return kind == Kind::Link ? Found::Link : kind == Kind::Folder ? Found::Folder : Found::File;
}

/* Volume, file number and time of creation. Empty if the file system does not tell two files apart. */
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

/* The record of an open file, or nothing if it is of another kind */
DWORD ReadRecord(HANDLE file, Kind kind, std::wstring &record)
{
    BY_HANDLE_FILE_INFORMATION information{};
    std::wstring contents;
    record.clear();
    if (!GetFileInformationByHandle(file, &information))
        return GetLastError();
    if (KindOf(information.dwFileAttributes) != KindOf(kind))
        return ERROR_SUCCESS;
    if (kind == Kind::File)
    {
        const unsigned long long size = (static_cast<unsigned long long>(information.nFileSizeHigh) << 32) | information.nFileSizeLow;
        uint8_t digest[32]{};
        const Status status = HashFileSha256(file, digest);
        if (!status) return status.code;
        contents = DecimalWideString(size) + L":" + WideFromUtf8(HexLower(digest, sizeof(digest)));
    }
    else if (kind == Kind::Link)
    {
        struct
        {
            DWORD tag;
            WORD length, reserved, targetOffset, targetLength, printOffset, printLength;
            DWORD flags;
        } link{};
        std::vector<uint8_t> buffer(MAXIMUM_REPARSE_DATA_BUFFER_SIZE);
        DWORD read = 0;
        if (!DeviceIoControl(file, FSCTL_GET_REPARSE_POINT, nullptr, 0, buffer.data(), static_cast<DWORD>(buffer.size()), &read, nullptr))
            return GetLastError();
        if (read >= sizeof(link))
            std::memcpy(&link, buffer.data(), sizeof(link));
        if (link.tag != IO_REPARSE_TAG_SYMLINK || sizeof(link) + link.targetOffset + link.targetLength > read)
            return ERROR_SUCCESS;
        contents.resize(link.targetLength / sizeof(wchar_t));
        std::memcpy(&contents[0], buffer.data() + sizeof(link) + link.targetOffset, contents.size() * sizeof(wchar_t));
        contents.insert(0, L"link:");
    }
    else
        contents = kind == Kind::Folder ? L"folder" : L"made";
    record = MakeRecord(contents, IdentityOf(file));
    return ERROR_SUCCESS;
}

/* The one deletion. The handle is that of the object whose record was compared, or of a file that was just made with it. */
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

DWORD WriteAll(HANDLE file, const void *data, DWORD size)
{
    DWORD written = 0;
    if (!WriteFile(file, data, size, &written, nullptr))
        return GetLastError();
    return written == size ? ERROR_SUCCESS : ERROR_DISK_FULL;
}

DWORD CopyContents(HANDLE source, HANDLE target)
{
    std::vector<uint8_t> bytes(CopyBytes);
    FILETIME written{};
    DWORD read = 0, error = ERROR_SUCCESS;
    if (SetFilePointer(source, 0, nullptr, FILE_BEGIN) == INVALID_SET_FILE_POINTER)
        return GetLastError();
    do
    {
        error = Result(ReadFile(source, bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr));
        if (!error && read)
            error = WriteAll(target, bytes.data(), read);
    } while (!error && read);
    if (!error && GetFileTime(source, nullptr, nullptr, &written))
        SetFileTime(target, nullptr, nullptr, &written);
    return error ? error : Result(FlushFileBuffers(target));
}

/* For a Start menu on another volume */
DWORD MoveAcross(HANDLE source, const std::wstring &target, std::wstring &record)
{
    const OpenFile copy(target, GENERIC_READ | GENERIC_WRITE | DELETE, CREATE_NEW);
    std::wstring copied;
    if (copy.Error())
        return copy.Error();
    DWORD error = CopyContents(source, copy.Handle());
    if (!error && SetFilePointer(copy.Handle(), 0, nullptr, FILE_BEGIN) == INVALID_SET_FILE_POINTER)
        error = GetLastError();
    if (!error)
        error = ReadRecord(copy.Handle(), Kind::File, copied);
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

/* A file system may give a new file the time of an old one of the same name, and the record would not fit after a crash */
DWORD KeepCreationTime(HANDLE file, const FILE_BASIC_INFO &before)
{
    FILE_BASIC_INFO basic{};
    if (!GetFileInformationByHandleEx(file, FileBasicInfo, &basic, sizeof(basic)))
        return GetLastError();
    if (basic.CreationTime.QuadPart == before.CreationTime.QuadPart)
        return ERROR_SUCCESS;
    basic = FILE_BASIC_INFO{};
    basic.CreationTime = before.CreationTime;
    return Result(SetFileInformationByHandle(file, FileBasicInfo, &basic, sizeof(basic)));
}

/* As bytes, because IPersistFile would replace a file that is there */
HRESULT ShortcutBytes(const std::wstring &target, std::vector<uint8_t> &bytes)
{
    const HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    IShellLinkW *link = nullptr;
    IPersistStream *persist = nullptr;
    IStream *stream = nullptr;
    HGLOBAL memory = nullptr;
    STATSTG information{};
    HRESULT result = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, reinterpret_cast<void **>(&link));
    if (SUCCEEDED(result))
        result = link->QueryInterface(IID_IPersistStream, reinterpret_cast<void **>(&persist));
    if (SUCCEEDED(result))
        result = link->SetPath(target.c_str());
    if (SUCCEEDED(result))
        result = link->SetWorkingDirectory(ParentPath(target).c_str());
    if (SUCCEEDED(result))
        result = CreateStreamOnHGlobal(nullptr, TRUE, &stream);
    if (SUCCEEDED(result))
        result = persist->Save(stream, TRUE);
    if (SUCCEEDED(result))
        result = stream->Stat(&information, STATFLAG_NONAME);
    if (SUCCEEDED(result))
        result = GetHGlobalFromStream(stream, &memory);
    if (SUCCEEDED(result))
    {
        const auto *const data = static_cast<const uint8_t *>(GlobalLock(memory));
        if (data)
            bytes.assign(data, data + information.cbSize.LowPart);
        else
            result = E_OUTOFMEMORY;
        GlobalUnlock(memory);
    }
    if (stream) stream->Release();
    if (persist) persist->Release();
    if (link) link->Release();
    if (SUCCEEDED(initialized)) CoUninitialize();
    return result;
}

std::wstring NewToken()
{
    GUID guid{};
    wchar_t text[40]{};
    return SUCCEEDED(CoCreateGuid(&guid)) && StringFromGUID2(guid, text, ARRAYSIZE(text)) ? text : std::wstring();
}

/* The handle comes from the creation, so the record is that of the new folder */
DWORD CreateFolder(const std::wstring &path, PSECURITY_DESCRIPTOR security, Object &made)
{
    std::wstring name = path.compare(0, 2, L"\\\\") == 0 ? L"\\??\\UNC" + path.substr(1) : L"\\??\\" + path;
    UNICODE_STRING text{};
    OBJECT_ATTRIBUTES attributes{};
    IO_STATUS_BLOCK block{};
    HANDLE folder = nullptr;
    if (name.size() * sizeof(wchar_t) > MAXWORD - sizeof(wchar_t))
        return ERROR_FILENAME_EXCED_RANGE;
    text.Buffer = &name[0];
    text.Length = static_cast<USHORT>(name.size() * sizeof(wchar_t));
    text.MaximumLength = text.Length;
    InitializeObjectAttributes(&attributes, &text, OBJ_CASE_INSENSITIVE, nullptr, security);
    const NTSTATUS status = NtCreateFile(&folder, FILE_READ_ATTRIBUTES | SYNCHRONIZE, &attributes, &block, nullptr, FILE_ATTRIBUTE_NORMAL,
                                         ShareAll, FILE_CREATE, FILE_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT | FILE_OPEN_REPARSE_POINT,
                                         nullptr, 0);
    if (!NT_SUCCESS(status))
        return RtlNtStatusToDosError(status);
    made = {Kind::Folder, path, std::wstring()};
    const DWORD error = ReadRecord(folder, Kind::Folder, made.record);
    CloseHandle(folder);
    return error;
}

std::wstring SidText(PSID sid)
{
    wchar_t *text = nullptr;
    if (!sid || !ConvertSidToStringSidW(sid, &text))
        return std::wstring();
    const std::wstring result(text);
    LocalFree(text);
    return result;
}

/* An entry of a kind that is not known here counts as one that lets everybody write */
bool IsProtected(PSID owner, PACL entries)
{
    std::vector<Grant> grants;
    if (!entries)
        return false;
    for (DWORD index = 0; index < entries->AceCount; ++index)
    {
        ACE_HEADER *header = nullptr;
        if (!GetAce(entries, index, reinterpret_cast<void **>(&header)))
            return false;
        if (header->AceType == ACCESS_DENIED_ACE_TYPE)
            continue;
        if (header->AceType != ACCESS_ALLOWED_ACE_TYPE)
            return false;
        auto *const allowed = reinterpret_cast<ACCESS_ALLOWED_ACE *>(header);
        grants.push_back({SidText(&allowed->SidStart), allowed->Mask});
    }
    return OnlyAdministratorsWrite(SidText(owner), grants);
}

DWORD CheckProtected(const std::wstring &path, bool &isProtected)
{
    const OpenFile folder(path, READ_CONTROL | FILE_READ_ATTRIBUTES, OPEN_EXISTING, ShareAll);
    BY_HANDLE_FILE_INFORMATION information{};
    DWORD flags = 0;
    isProtected = false;
    if (folder.Error())
        return folder.Error();
    if (!GetFileInformationByHandle(folder.Handle(), &information) ||
        !GetVolumeInformationByHandleW(folder.Handle(), nullptr, 0, nullptr, nullptr, &flags, nullptr, 0))
        return GetLastError();
    if (KindOf(information.dwFileAttributes) != Found::Folder)
        return ERROR_SUCCESS;
    if (!(flags & FILE_PERSISTENT_ACLS))
    {
        static LONG warned = 0;
        if (!InterlockedExchange(&warned, 1))
            std::fprintf(stderr, "lntget: this volume has no permissions, so other users can change the installer and Windows itself\n");
        isProtected = true;
        return ERROR_SUCCESS;
    }
    PSID owner = nullptr;
    PACL entries = nullptr;
    PSECURITY_DESCRIPTOR security = nullptr;
    const DWORD error = GetSecurityInfo(folder.Handle(), SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, &owner, nullptr,
                                        &entries, nullptr, &security);
    if (error)
        return error;
    isProtected = IsProtected(owner, entries);
    LocalFree(security);
    return ERROR_SUCCESS;
}

/* Others may read, because an installer can go on without the rights of an administrator. OWNER RIGHTS keeps a user who owns a file out. */
DWORD MakeProtected(const std::wstring &path, Object &made)
{
    PSECURITY_DESCRIPTOR security = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
            L"O:BAD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;0x1200a9;;;BU)(A;OICI;RC;;;S-1-3-4)", SDDL_REVISION_1, &security, nullptr))
        return GetLastError();
    const DWORD error = CreateFolder(path, security, made);
    LocalFree(security);
    return error;
}

} // namespace

bool IsAdministrator()
{
    static const bool administrator = [] {
        SID_IDENTIFIER_AUTHORITY authority = SECURITY_NT_AUTHORITY;
        PSID administrators = nullptr;
        BOOL member = FALSE;
        if (!AllocateAndInitializeSid(&authority, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0, 0, 0, 0, &administrators))
            return true;
        const BOOL known = CheckTokenMembership(nullptr, administrators, &member);
        FreeSid(administrators);
        return !known || member;
    }();
    return administrator;
}

std::wstring ProtectedFolderPath()
{
    std::wstring windows(GetSystemWindowsDirectoryW(nullptr, 0), L'\0');
    windows.resize(windows.empty() ? 0 : GetSystemWindowsDirectoryW(&windows[0], static_cast<UINT>(windows.size())));
    return windows.empty() ? std::wstring() : JoinPath(windows, L"LntGetCache");
}

Status MakeProtectedFolder()
{
    const std::wstring path = ProtectedFolderPath();
    Object made;
    bool isProtected = false;
    DWORD error = path.empty() ? ERROR_PATH_NOT_FOUND : MakeProtected(path, made);
    if (!error || error == ERROR_ALREADY_EXISTS)
        error = CheckProtected(path, isProtected);
    if (error)
        return Status::Fail(error, "cannot prepare " + Utf8FromWide(path) + ": " + WindowsErrorMessage(error));
    return isProtected ? Status::Ok() :
           Status::Fail(ERROR_ACCESS_DENIED, Utf8FromWide(path) + " is a link or can be changed by users who are not administrators; remove it and retry");
}

HKEY SystemPlaces::Root() const
{
    return machine_ ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
}

REGSAM SystemPlaces::View() const
{
    return !machine_ ? 0 : wow64View_ ? KEY_WOW64_32KEY : KEY_WOW64_64KEY;
}

unsigned long SystemPlaces::Look(const std::wstring &path, Found &found)
{
    const DWORD attributes = GetFileAttributesW(path.c_str());
    found = Found::Nothing;
    if (attributes == INVALID_FILE_ATTRIBUTES)
    {
        const DWORD error = GetLastError();
        return IsAbsent(error) ? ERROR_SUCCESS : error;
    }
    found = KindOf(attributes);
    return ERROR_SUCCESS;
}

unsigned long SystemPlaces::Remove(const Object &object, Removal &removal)
{
    removal = Removal::NotOurs;
    if (object.kind == Kind::Registration)
    {
        HKEY key = nullptr;
        LONG result = RegOpenKeyExW(Root(), object.path.c_str(), 0, KEY_QUERY_VALUE | DELETE | View(), &key);
        if (result == ERROR_FILE_NOT_FOUND)
            removal = Removal::Absent;
        if (result != ERROR_SUCCESS)
            return result == ERROR_FILE_NOT_FOUND ? ERROR_SUCCESS : static_cast<DWORD>(result);
        if (Proves(object.record, ReadRegistration(key)))
        {
            removal = Removal::Removed;
            result = static_cast<LONG>(RtlNtStatusToDosError(NtDeleteKey(key)));
        }
        RegCloseKey(key);
        return static_cast<DWORD>(result);
    }
    if (object.kind == Kind::PathEntry)
    {
        bool changed = false;
        if (object.record != AddedRecord)
            return ERROR_SUCCESS;
        const Status status = RemovePathVariable(machine_, object.path, &changed);
        removal = changed ? Removal::Removed : Removal::Absent;
        return status.code;
    }

    Found found = Found::Nothing;
    DWORD error = Look(object.path, found);
    if (error || found != KindOf(object.kind))
    {
        removal = found == Found::Nothing ? Removal::Absent : Removal::NotOurs;
        return error;
    }
    const OpenFile file(object.path, DELETE | FILE_WRITE_ATTRIBUTES | (object.kind == Kind::File ? GENERIC_READ : FILE_READ_ATTRIBUTES),
                        OPEN_EXISTING, object.kind == Kind::File ? FILE_SHARE_READ : ShareAll);
    std::wstring current;
    if (file.Error())
    {
        removal = Removal::Absent;
        return IsAbsent(file.Error()) ? ERROR_SUCCESS : file.Error();
    }
    error = ReadRecord(file.Handle(), object.kind, current);
    if (error || !Proves(object.record, current))
        return error;
    error = DeleteByHandle(file.Handle());
    removal = error == ERROR_DIR_NOT_EMPTY ? Removal::NotEmpty : Removal::Removed;
    return error == ERROR_DIR_NOT_EMPTY ? ERROR_SUCCESS : error;
}

unsigned long SystemPlaces::MakeFolder(const std::wstring &path, Object &made)
{
    return CreateFolder(path, nullptr, made);
}

unsigned long SystemPlaces::MakeShortcut(const std::wstring &path, const std::wstring &target, Object &made)
{
    std::vector<uint8_t> bytes;
    const HRESULT result = ShortcutBytes(target, bytes);
    if (FAILED(result))
        return static_cast<DWORD>(result);
    const OpenFile file(path, GENERIC_READ | GENERIC_WRITE | DELETE, CREATE_NEW);
    if (file.Error())
        return file.Error();
    made = {Kind::File, path, std::wstring()};
    DWORD error = WriteAll(file.Handle(), bytes.data(), static_cast<DWORD>(bytes.size()));
    if (!error && SetFilePointer(file.Handle(), 0, nullptr, FILE_BEGIN) == INVALID_SET_FILE_POINTER)
        error = GetLastError();
    if (!error)
        error = ReadRecord(file.Handle(), Kind::File, made.record);
    if (error)
        DeleteByHandle(file.Handle());
    return error;
}

/* No call makes a link and returns its handle, so the link must open what was asked for. Only the work folder gets one. */
unsigned long SystemPlaces::MakeLink(const std::wstring &path, const std::wstring &target, Object &made)
{
    if (!CreateSymbolicLinkW(path.c_str(), target.c_str(), SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE))
        return GetLastError();
    const OpenFile link(path, FILE_READ_ATTRIBUTES, OPEN_EXISTING, ShareAll);
    made = {Kind::Link, path, std::wstring()};
    const DWORD error = link.Error() ? link.Error() : ReadRecord(link.Handle(), Kind::Link, made.record);
    if (error)
        return error;
    const std::wstring wanted = target + L":" + IdentityOf(link.Handle());
    return made.record == NoProof || made.record == L"link:" + wanted || made.record == L"link:\\??\\" + wanted ? ERROR_SUCCESS : ERROR_FILE_INVALID;
}

unsigned long SystemPlaces::MakePathEntry(const std::wstring &directory, Object &made, bool &added)
{
    made = {Kind::PathEntry, directory, AddedRecord};
    added = false;
    return AppendPathVariable(machine_, directory, &added).code;
}

unsigned long SystemPlaces::LookKey(KeyState &state, Object &registration)
{
    HKEY key = nullptr;
    const LONG result = RegOpenKeyExW(Root(), registration.path.c_str(), 0, KEY_QUERY_VALUE | View(), &key);
    state = KeyState::Absent;
    if (result != ERROR_SUCCESS)
        return result == ERROR_FILE_NOT_FOUND ? ERROR_SUCCESS : static_cast<DWORD>(result);
    std::wstring token;
    state = KeyState::Other;
    if (ReadArpString(key, RegistrationValue, token) && RegQueryValueExW(key, L"DisplayName", nullptr, nullptr, nullptr, nullptr) == ERROR_FILE_NOT_FOUND)
    {
        state = KeyState::Unfinished;
        registration.record = token;
    }
    RegCloseKey(key);
    return ERROR_SUCCESS;
}

unsigned long SystemPlaces::MakeKey(Object &registration)
{
    HKEY key = nullptr;
    DWORD disposition = 0;
    registration.record = NewToken();
    if (registration.record.empty())
        return ERROR_GEN_FAILURE;
    const LONG result = RegCreateKeyExW(Root(), registration.path.c_str(), 0, nullptr, 0, KEY_SET_VALUE | DELETE | View(), nullptr, &key, &disposition);
    if (result != ERROR_SUCCESS)
        return static_cast<DWORD>(result);
    Status status = Status::Ok();
    if (disposition != REG_CREATED_NEW_KEY)
        status.code = ERROR_ALREADY_EXISTS;
    else
    {
        status = SetString(key, RegistrationValue, registration.record);
        if (!status)
            NtDeleteKey(key);
    }
    RegCloseKey(key);
    return status.code;
}

/* The handle stays on the object, so the identity is that of the moved object and of no other */
unsigned long SystemPlaces::Move(const Object &source, const std::wstring &target, std::wstring &record)
{
    const bool file = source.kind == Kind::File || source.kind == Kind::Staged;
    const OpenFile object(source.path, DELETE | FILE_WRITE_ATTRIBUTES | (file ? GENERIC_READ : FILE_READ_ATTRIBUTES), OPEN_EXISTING,
                          file ? FILE_SHARE_READ : ShareAll);
    FILE_BASIC_INFO basic{};
    if (object.Error())
        return object.Error();
    if (!HasIdentity(source.record, IdentityOf(object.Handle())))
        return ERROR_FILE_INVALID;
    if (!GetFileInformationByHandleEx(object.Handle(), FileBasicInfo, &basic, sizeof(basic)))
        return GetLastError();
    const std::size_t length = target.size() * sizeof(wchar_t);
    std::vector<uint8_t> buffer(sizeof(FILE_RENAME_INFO) + length);
    auto *const rename = reinterpret_cast<FILE_RENAME_INFO *>(buffer.data());
    rename->ReplaceIfExists = FALSE;
    rename->FileNameLength = static_cast<DWORD>(length);
    std::memcpy(rename->FileName, target.data(), length);
    DWORD error = Result(SetFileInformationByHandle(object.Handle(), FileRenameInfo, rename, static_cast<DWORD>(buffer.size())));
    if (error == ERROR_NOT_SAME_DEVICE && file)
        return MoveAcross(object.Handle(), target, record);
    if (error)
        return error;
    KeepCreationTime(object.Handle(), basic);
    record = WithIdentity(record, IdentityOf(object.Handle()));
    return ERROR_SUCCESS;
}

unsigned long SystemPlaces::Rename(const std::wstring &path, const std::wstring &target)
{
    return Result(MoveFileExW(path.c_str(), target.c_str(), 0));
}

/* A key that another program made in the meantime is not written to */
unsigned long SystemPlaces::Write(const Owned &owned, const Writer &writer)
{
    HKEY key = nullptr;
    if (!writer)
        return ERROR_SUCCESS;
    const LONG result = RegOpenKeyExW(Root(), owned.registration.path.c_str(), 0, KEY_QUERY_VALUE | KEY_SET_VALUE | View(), &key);
    if (result != ERROR_SUCCESS)
        return static_cast<DWORD>(result);
    Status status = Status::Ok();
    if (Proves(owned.registration.record, ReadRegistration(key)))
        status = writer(key, owned);
    else
        status.code = ERROR_ALREADY_EXISTS;
    RegCloseKey(key);
    return status.code;
}

unsigned long SystemPlaces::Save(const Owned &owned)
{
    return Write(owned, [](HKEY key, const Owned &saved) {
        std::vector<std::wstring> lines;
        for (const Object &object : saved.objects)
            lines.push_back(EncodeObject(object));
        return SetMultiString(key, ObjectsValue, lines);
    });
}

unsigned long SystemPlaces::Describe(const Owned &owned)
{
    return Write(owned, describe_);
}

unsigned long SystemPlaces::Finish(const Owned &owned)
{
    return Write(owned, finish_);
}

void SystemPlaces::Kept(const std::wstring &path)
{
    OutputDebugStringA(("[LNTGET:PLACES] keeping " + Utf8FromWide(path) + ", which is not proven to be the program's\n").c_str());
}

void SystemPlaces::Renamed(const std::wstring &path, const std::wstring &kept)
{
    std::printf("Kept %s as %s: it is not part of the package.\n", Utf8FromWide(path).c_str(), Utf8FromWide(kept).c_str());
}

Object StagedObject(HANDLE file, const std::wstring &path)
{
    Object object{Kind::Staged, path, std::wstring()};
    return ReadRecord(file, Kind::Staged, object.record) ? Object{Kind::Staged, path, NoProof} : object;
}

namespace
{

DWORD CopyOpenFile(HANDLE original, const std::wstring &target, WorkFolder &work)
{
    const OpenFile copy(target, GENERIC_WRITE, CREATE_NEW);
    if (copy.Error())
        return copy.Error();
    work.owned.objects.push_back(StagedObject(copy.Handle(), target));
    return CopyContents(original, copy.Handle());
}

} // namespace

Status CopyIntoWork(const std::wstring &source, const std::wstring &target, WorkFolder &work)
{
    const OpenFile original(source, GENERIC_READ, OPEN_EXISTING, ShareAll);
    const DWORD error = original.Error() ? original.Error() : CopyOpenFile(original.Handle(), target, work);
    return error ? Status::Fail(error, "cannot copy " + Utf8FromWide(source) + ": " + WindowsErrorMessage(error)) : Status::Ok();
}

Status LinkIntoWork(const std::wstring &source, const std::wstring &target, WorkFolder &work)
{
    if (!CreateHardLinkW(target.c_str(), source.c_str(), nullptr))
        return CopyIntoWork(source, target, work);
    const OpenFile file(target, FILE_READ_ATTRIBUTES, OPEN_EXISTING);
    if (file.Error())
        return Status::Fail(file.Error(), "cannot open " + Utf8FromWide(target) + ": " + WindowsErrorMessage(file.Error()));
    work.owned.objects.push_back(StagedObject(file.Handle(), target));
    return Status::Ok();
}

std::vector<std::wstring> StagedFiles(const WorkFolder &work)
{
    std::vector<std::wstring> files;
    for (const Object &object : work.owned.objects)
    {
        if (object.kind == Kind::Staged && IsInside(object.path, work.tree))
            files.push_back(object.path.substr(work.tree.size() + 1));
    }
    return files;
}

Status PlanTree(Places &places, WorkFolder &work, const std::wstring &location, std::vector<Part> &plan, unsigned long long &bytes)
{
    const std::vector<Object> staged = work.owned.objects;
    Outcome outcome = AddFolderPart(places, work, location, plan);
    for (const Object &object : staged)
    {
        if (!outcome)
            break;
        if (!IsInside(object.path, work.tree))
            continue;
        const std::wstring path = location + object.path.substr(work.tree.size());
        if (object.kind == Kind::Folder)
        {
            outcome = AddFolderPart(places, work, path, plan);
            continue;
        }
        const OpenFile file(object.path, GENERIC_READ, OPEN_EXISTING);
        LARGE_INTEGER size{};
        std::wstring record;
        outcome = {file.Error(), object.path, 0, std::wstring()};
        if (outcome && !GetFileSizeEx(file.Handle(), &size))
            outcome.error = GetLastError();
        if (outcome)
            outcome.error = ReadRecord(file.Handle(), Kind::File, record);
        if (outcome && !HasIdentity(object.record, IdentityOf(file.Handle())))
            outcome.error = ERROR_FILE_INVALID;
        bytes += static_cast<unsigned long long>(size.QuadPart);
        plan.push_back({{Kind::File, object.path, record}, {Kind::File, path, record}});
    }
    return outcome ? Status::Ok() : FailedOutcome("cannot prepare", outcome);
}

Outcome OpenWorkIn(Places &places, const std::wstring &folder, WorkFolder &work)
{
    return OpenWork(places, JoinPath(folder, L".lntget-add-" + DecimalWideString(GetCurrentProcessId()) + L"-" + DecimalWideString(GetTickCount64())),
                    work);
}

void CloseWorkFolder(Places &places, WorkFolder &work)
{
    const std::wstring path = work.owned.location;
    const bool made = !work.owned.objects.empty();
    const Outcome outcome = CloseWork(places, work);
    Found found = Found::Nothing;
    if (!outcome)
        std::fprintf(stderr, "lntget: %s\n", FailedOutcome("cannot remove", outcome).message.c_str());
    if (made && !places.Look(path, found) && found != Found::Nothing)
        std::fprintf(stderr, "lntget: the work folder %s is not empty and stays\n", Utf8FromWide(path).c_str());
}

namespace
{

Status PublishOpenFile(HANDLE source, const std::wstring &target, const std::string &sha256)
{
    SystemPlaces places;
    WorkFolder work;
    const Outcome opened = OpenWorkIn(places, ParentPath(target), work);
    const std::wstring staged = NextPart(work);
    Status status = opened ? Status::Ok() : FailedOutcome("cannot create", opened);
    if (status)
    {
        const DWORD error = CopyOpenFile(source, staged, work);
        status = error ? Status::Fail(error, "cannot copy to " + Utf8FromWide(staged) + ": " + WindowsErrorMessage(error)) : VerifyFileSha256(staged, sha256);
    }
    if (status)
    {
        const Object made = work.owned.objects.back();
        std::wstring record = made.record;
        const DWORD error = places.Move(made, target, record);
        if (error)
            status = Status::Fail(error, "cannot store " + Utf8FromWide(target) + ": " + WindowsErrorMessage(error));
    }
    CloseWorkFolder(places, work);
    return status;
}

} // namespace

/* The path of the source is used once. It can lead to another file afterwards, which must not be copied to where others can read it. */
Status PublishFile(const std::wstring &source, const std::wstring &target, const std::string &sha256)
{
    const OpenFile original(source, GENERIC_READ, OPEN_EXISTING);
    if (original.Error())
        return Status::Fail(original.Error(), "cannot open " + Utf8FromWide(source) + ": " + WindowsErrorMessage(original.Error()));
    const Status status = VerifyFileSha256(original.Handle(), sha256);
    return status ? PublishOpenFile(original.Handle(), target, sha256) : status;
}

Status FailedOutcome(const std::string &what, const Outcome &outcome)
{
    Status status = Status::Fail(outcome.error, what + " " + Utf8FromWide(outcome.path) + ": " + WindowsErrorMessage(outcome.error));
    if (outcome.cleanupError)
        status.message += "; the cleanup of " + Utf8FromWide(outcome.cleanupPath) + " failed too: " + WindowsErrorMessage(outcome.cleanupError);
    return status;
}

namespace
{

bool WriteText(const std::wstring &path, const char *text, DWORD creation = CREATE_NEW)
{
    const OpenFile file(path, GENERIC_WRITE, creation);
    return !file.Error() && !WriteAll(file.Handle(), text, static_cast<DWORD>(std::strlen(text)));
}

/* A rollback while another program has put a file into the work folder */
const char *TestForeign(Places &places, const std::wstring &root)
{
    WorkFolder work;
    Found found = Found::Nothing;
    if (!OpenWorkIn(places, root, work))
        return "no second work folder";
    const std::wstring tree = work.tree, parts = work.parts, location = work.owned.location, mine = JoinPath(tree, L"mine");
    Object made;
    const bool taken = WriteText(NextPart(work) + L".lnk", "mine");
    work.count = 0;
    const DWORD error = places.MakeShortcut(NextPart(work) + L".lnk", mine, made);
    const bool closed = WriteText(mine, "mine") && CloseWork(places, work);
    const std::wstring shortcut = JoinPath(parts, L"0.lnk");
    const bool kept = !places.Look(mine, found) && found == Found::File && !places.Look(shortcut, found) && found == Found::File;
    DeleteFileW(mine.c_str());
    DeleteFileW(shortcut.c_str());
    for (const std::wstring &folder : {tree, parts, location})
        RemoveDirectoryW(folder.c_str());
    return taken && error == ERROR_FILE_EXISTS && closed && kept ? nullptr : "a file of another program in the work folder is lost";
}

/* A test that had to be skipped is not a failure, one that could not be prepared is */
bool CanMakeLinks(DWORD error)
{
    return error != ERROR_PRIVILEGE_NOT_HELD && error != ERROR_NOT_SUPPORTED && error != ERROR_INVALID_FUNCTION && error != ERROR_CALL_NOT_IMPLEMENTED;
}

bool IsRemoved(Places &places, const Object &object, Removal expected)
{
    Removal removal = Removal::Absent;
    return places.Remove(object, removal) == ERROR_SUCCESS && removal == expected;
}

/* Each kind of object: ours goes, and another one of the same name and contents stays */
const char *TestObjects(Places &places, WorkFolder &work)
{
    const std::wstring &root = work.tree;
    const std::wstring file = JoinPath(root, L"file"), other = JoinPath(root, L"other"), folder = JoinPath(root, L"folder");
    const std::wstring moved = JoinPath(root, L"moved"), link = JoinPath(root, L"link"), shortcut = JoinPath(root, L"shortcut.lnk");
    Found found = Found::Nothing;
    Object made, second, mine;
    std::wstring record;

    if (!WriteText(file, "text") || !CopyIntoWork(file, other, work) || CopyIntoWork(file, other, work).code != ERROR_FILE_EXISTS)
        return "a copy replaced a file";
    mine = {Kind::File, file, std::wstring()};
    {
        const OpenFile open(file, GENERIC_READ, OPEN_EXISTING);
        if (open.Error() || ReadRecord(open.Handle(), Kind::File, mine.record))
            return "no record of a file";
    }
    record = mine.record;
    if (!places.Move(mine, other, record) || places.Move(mine, moved, record) || record != mine.record)
        return "a file was moved wrongly";
    if (!WriteText(file, "text") || !IsRemoved(places, mine, Removal::NotOurs) || !IsRemoved(places, {Kind::File, moved, L"4:" + record}, Removal::NotOurs) ||
        !IsRemoved(places, {Kind::File, moved, NoProof}, Removal::NotOurs) || !IsRemoved(places, {Kind::File, moved, record}, Removal::Removed) ||
        !IsRemoved(places, {Kind::File, moved, record}, Removal::Absent))
        return "a file is not told apart";

    if (places.MakeFolder(folder, made) || places.MakeFolder(folder, second) != ERROR_ALREADY_EXISTS || !WriteText(JoinPath(folder, L"mine"), "x") ||
        !IsRemoved(places, made, Removal::NotEmpty) || places.Rename(folder, moved) || places.MakeFolder(folder, second) ||
        !IsRemoved(places, made, Removal::NotOurs))
        return "a folder is not told apart";
    {
        Removal removal = Removal::Removed;
        const OpenFile held(folder, GENERIC_READ, OPEN_EXISTING);
        if (held.Error() || places.Remove(second, removal) != ERROR_SHARING_VIOLATION)
            return "the error of a folder in use is lost";
    }
    if (!IsRemoved(places, second, Removal::Removed))
        return "a folder is not removed after an error";

    if (places.MakeShortcut(shortcut, file, made) || places.MakeShortcut(shortcut, file, second) != ERROR_FILE_EXISTS ||
        !IsRemoved(places, made, Removal::Removed))
        return "a shortcut is not told apart";

    const DWORD error = places.MakeLink(link, file, made);
    if (error && !CanMakeLinks(error))
        OutputDebugStringA("[LNTGET:PLACES] links are not tested, because this user cannot make any\n");
    else if (error || !places.MakeLink(link, file, second) || places.Rename(link, link + L"2") || places.MakeLink(link, file, second) ||
             !IsRemoved(places, made, Removal::NotOurs) || !IsRemoved(places, second, Removal::Removed) ||
             places.Look(file, found) || found != Found::File)
        return "a link is not told apart";
    return nullptr;
}

/* The path leads to another file after the check */
const char *TestExchange(const std::wstring &root)
{
    const std::wstring first = JoinPath(root, L"first"), second = JoinPath(root, L"second"), door = JoinPath(root, L"door");
    const std::wstring target = JoinPath(root, L"published");
    constexpr DWORD Flags = SYMBOLIC_LINK_FLAG_DIRECTORY | SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE;
    uint8_t digest[32]{};
    const auto run = [&]() -> const char * {
        if (!CreateDirectoryW(first.c_str(), nullptr) || !CreateDirectoryW(second.c_str(), nullptr) || !WriteText(JoinPath(first, L"file"), "one") ||
            !WriteText(JoinPath(second, L"file"), "two") || !HashBytesSha256(reinterpret_cast<const uint8_t *>("one"), 3, digest))
            return "no files to exchange";
        const std::string sha256 = HexLower(digest, sizeof(digest));
        const bool links = CreateSymbolicLinkW(door.c_str(), first.c_str(), Flags) != FALSE;
        if (!links)
            OutputDebugStringA("[LNTGET:PLACES] the exchange of a link is not tested, because this user cannot make any\n");
        const std::wstring path = JoinPath(links ? door : first, L"file");
        {
            const OpenFile original(path, GENERIC_READ, OPEN_EXISTING);
            if (original.Error() || !VerifyFileSha256(original.Handle(), sha256))
                return "the file is not checked";
            if (WriteText(path, "two", OPEN_EXISTING) || DeleteFileW(path.c_str()))
                return "a checked file can be changed";
            if (links && (!RemoveDirectoryW(door.c_str()) || !CreateSymbolicLinkW(door.c_str(), second.c_str(), Flags)))
                return "the link is not exchanged";
            if (!PublishOpenFile(original.Handle(), target, sha256) || !VerifyFileSha256(target, sha256))
                return "the checked file is not the one that is copied";
        }
        if (!DeleteFileW(target.c_str()) || PublishFile(JoinPath(second, L"file"), target, sha256) ||
            GetFileAttributesW(target.c_str()) != INVALID_FILE_ATTRIBUTES)
            return "another file is copied";
        return nullptr;
    };
    const char *const failure = run();
    RemoveDirectoryW(door.c_str());
    for (const std::wstring &folder : {first, second})
    {
        DeleteFileW(JoinPath(folder, L"file").c_str());
        RemoveDirectoryW(folder.c_str());
    }
    DeleteFileW(target.c_str());
    return failure;
}

/* An ordinary folder of the user is refused, and so is a link. Only an administrator can make a protected one. */
const char *TestProtected(Places &places, WorkFolder &work)
{
    const std::wstring plain = JoinPath(work.tree, L"plain"), safe = JoinPath(work.tree, L"safe"), link = JoinPath(work.tree, L"safe link");
    Object made;
    bool isProtected = true;
    if (places.MakeFolder(plain, made))
        return "no folder to check";
    work.owned.objects.push_back(made);
    PSID owner = nullptr;
    PACL entries = nullptr;
    PSECURITY_DESCRIPTOR security = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"O:BAD:P(A;;FA;;;BA)(A;;FA;;;WD)", SDDL_REVISION_1, &security, nullptr))
        return "no permissions to check";
    BOOL present = FALSE, defaulted = FALSE;
    const bool open = GetSecurityDescriptorOwner(security, &owner, &defaulted) && GetSecurityDescriptorDacl(security, &present, &entries, &defaulted) &&
                      present && !IsProtected(owner, entries) && !IsProtected(owner, nullptr) && !IsProtected(nullptr, entries);
    LocalFree(security);
    if (!open)
        return "permissions for everybody count as protected";
    if (!IsAdministrator())
        return nullptr;
    if (MakeProtected(safe, made))
        return "no protected folder";
    work.owned.objects.push_back(made);
    if (CheckProtected(safe, isProtected) || !isProtected)
        return "the protected folder is refused";
    if (CreateSymbolicLinkW(link.c_str(), safe.c_str(), SYMBOLIC_LINK_FLAG_DIRECTORY | SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE))
    {
        const bool refused = !CheckProtected(link, isProtected) && !isProtected;
        RemoveDirectoryW(link.c_str());
        if (!refused)
            return "a link to a protected folder is used";
    }
    return nullptr;
}

} // namespace

/* The names are random, and what the test made by other ways than the helper lies in its own folder */
Status RunPlacesSelfTests()
{
    SystemPlaces places;
    WorkFolder work;
    Status status = Status::Ok();
    const Outcome outcome = OpenWorkIn(places, TemporaryDirectory(), work);
    if (!outcome)
        status = FailedOutcome("cannot prepare the self-test in", outcome);
    else
    {
        const char *failure = TestObjects(places, work);
        if (!failure)
            failure = TestForeign(places, work.tree);
        if (!failure)
            failure = TestProtected(places, work);
        if (!failure)
            failure = TestExchange(work.tree);
        if (failure)
            status = Status::Fail(ERROR_ASSERTION_FAILURE, std::string("ownership self-test failed: ") + failure);
        for (const wchar_t *name : {L"file", L"link2", L"moved\\mine"})
            DeleteFileW(JoinPath(work.tree, name).c_str());
        RemoveDirectoryW(JoinPath(work.tree, L"moved").c_str());
    }
    CloseWorkFolder(places, work);
    return status;
}

} // namespace lntget
