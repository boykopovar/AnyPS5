#ifndef CORE_LIBS_PRX_LIBC_INCLUDE_FILESYSTEMERROR_HPP
#define CORE_LIBS_PRX_LIBC_INCLUDE_FILESYSTEMERROR_HPP

#include <string_view>
#include <system_error>
#ifdef _WIN32
#include <windows.h>
#include "prx/libkernel/File/include/WindowsSymbolicLink.hpp"
#endif
#include "General.hpp"

inline int FilesystemError(const std::error_code& error) {
    if (error == std::errc::no_such_file_or_directory) return 2;
    if (error == std::errc::permission_denied) return 13;
    if (error == std::errc::operation_not_permitted) return 1;
    if (error == std::errc::not_a_directory) return 20;
    if (error == std::errc::is_a_directory) return 21;
    if (error == std::errc::directory_not_empty) return 66;
    if (error == std::errc::device_or_resource_busy) return 16;
    if (error == std::errc::read_only_file_system) return 30;
    if (error == std::errc::filename_too_long) return 63;
    if (error == std::errc::too_many_symbolic_link_levels) return 62;
    if (error == std::errc::not_enough_memory) return 12;
    if (error == std::errc::invalid_argument) return 22;
    if (error == std::errc::cross_device_link) return 18;
    if (error == std::errc::file_exists) return 17;
    if (error == std::errc::no_space_on_device) return 28;
    return 5;
}

enum class LinkPrefix_nid_no_patch { Resolves, Missing, BlockedByFile, TooManyLinks };

inline int PrefixError_nid_no_patch(const std::filesystem::path& native);
inline bool HasNonDirectoryPrefix_nid_no_patch(const std::filesystem::path& native);

inline bool DirectoryIsEmpty_nid_no_patch(const std::filesystem::path& directory, std::error_code& error) {
#ifdef _WIN32
    WIN32_FIND_DATAW entry{};
    const HANDLE find = ::FindFirstFileW((directory.wstring() + L"\\*").c_str(), &entry);
    if (find == INVALID_HANDLE_VALUE) {
        error.assign(static_cast<int>(::GetLastError()), std::system_category());
        return false;
    }
    for (;;) {
        const std::wstring_view name(entry.cFileName);
        if (name != L"." && name != L"..") break;
        if (::FindNextFileW(find, &entry)) continue;
        const DWORD ended = ::GetLastError();
        ::FindClose(find);
        if (ended == ERROR_NO_MORE_FILES) return true;
        error.assign(static_cast<int>(ended), std::system_category());
        return false;
    }
    ::FindClose(find);
    return false;
#else
    return std::filesystem::is_empty(directory, error);
#endif
}

#ifdef _WIN32
inline std::filesystem::path FinalDirectory_nid_no_patch(const std::filesystem::path& directory) {
    const HANDLE handle = CreateFileW(directory.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return directory;
    std::wstring name(MAX_PATH, L'\0');
    DWORD length = GetFinalPathNameByHandleW(handle, name.data(), static_cast<DWORD>(name.size()), VOLUME_NAME_DOS);
    if (length >= name.size()) {
        name.resize(length + 1);
        length = GetFinalPathNameByHandleW(handle, name.data(), static_cast<DWORD>(name.size()), VOLUME_NAME_DOS);
    }
    CloseHandle(handle);
    if (length == 0 || length >= name.size()) return directory;
    name.resize(length);
    if (name.rfind(L"\\\\?\\UNC\\", 0) == 0) name.replace(0, 7, L"\\");
    else if (name.rfind(L"\\\\?\\", 0) == 0) name.erase(0, 4);
    return name;
}

inline bool IsWindowsLink_nid_no_patch(const std::filesystem::path& path) {
    WIN32_FIND_DATAW data{};
    const HANDLE search = FindFirstFileW(path.c_str(), &data);
    if (search == INVALID_HANDLE_VALUE) return false;
    FindClose(search);
    return (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 &&
        (data.dwReserved0 == IO_REPARSE_TAG_SYMLINK || data.dwReserved0 == IO_REPARSE_TAG_MOUNT_POINT);
}

inline std::filesystem::path PhysicalPath_nid_no_patch(std::filesystem::path path, std::error_code&) {
    while (!path.has_filename() && path != path.parent_path()) path = path.parent_path();
    if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) return FinalDirectory_nid_no_patch(path);
    return FinalDirectory_nid_no_patch(path.parent_path()) / path.filename();
}

inline bool IsOtherHardLink_nid_no_patch(const std::filesystem::path& left, const std::filesystem::path& right) {
    const auto identify = [](const std::filesystem::path& path, BY_HANDLE_FILE_INFORMATION& information, std::wstring& name) {
        const HANDLE handle = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
            OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if (handle == INVALID_HANDLE_VALUE) return false;
        name.resize(32768);
        const DWORD length = GetFinalPathNameByHandleW(handle, name.data(), static_cast<DWORD>(name.size()), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
        const bool read = length != 0 && length < name.size() && GetFileInformationByHandle(handle, &information) != 0;
        CloseHandle(handle);
        name.resize(read ? length : 0);
        return read;
    };
    BY_HANDLE_FILE_INFORMATION leftInformation{}, rightInformation{};
    std::wstring leftName, rightName;
    return identify(left, leftInformation, leftName) && leftInformation.nNumberOfLinks > 1 &&
        identify(right, rightInformation, rightName) &&
        leftInformation.dwVolumeSerialNumber == rightInformation.dwVolumeSerialNumber &&
        leftInformation.nFileIndexHigh == rightInformation.nFileIndexHigh &&
        leftInformation.nFileIndexLow == rightInformation.nFileIndexLow && leftName != rightName;
}
#else
inline bool IsWindowsLink_nid_no_patch(const std::filesystem::path&) {
    return false;
}

inline std::filesystem::path PhysicalPath_nid_no_patch(const std::filesystem::path& path, std::error_code& error) {
    return std::filesystem::weakly_canonical(path, error);
}
#endif

inline LinkPrefix_nid_no_patch LinkPrefixState_nid_no_patch(const std::filesystem::path& prefix) {
#ifdef _WIN32
    constexpr unsigned MaxDepth = 32;
    thread_local unsigned depth = 0;
    const DWORD attributes = GetFileAttributesW(prefix.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0) return LinkPrefix_nid_no_patch::Resolves;
    const HANDLE handle = CreateFileW(prefix.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle != INVALID_HANDLE_VALUE) {
        CloseHandle(handle);
        return LinkPrefix_nid_no_patch::Resolves;
    }
    const DWORD code = GetLastError();
    if (code == ERROR_CANT_RESOLVE_FILENAME) return LinkPrefix_nid_no_patch::TooManyLinks;
    if (code != ERROR_FILE_NOT_FOUND && code != ERROR_PATH_NOT_FOUND && code != ERROR_DIRECTORY) return LinkPrefix_nid_no_patch::Resolves;
    std::string text;
    try {
        if (!File::WindowsSymbolicLink::Read(prefix, text, "lookup")) return LinkPrefix_nid_no_patch::Resolves;
    } catch (const std::system_error&) {
        return LinkPrefix_nid_no_patch::Resolves;
    }
    if (depth >= MaxDepth) return LinkPrefix_nid_no_patch::TooManyLinks;
    const std::filesystem::path target(text);
    struct DepthGuard {
        explicit DepthGuard(unsigned& value) : value(value) { ++value; }
        ~DepthGuard() { --value; }
        unsigned& value;
    } guard(depth);
    const int nested = PrefixError_nid_no_patch((target.is_absolute() ? target : FinalDirectory_nid_no_patch(prefix.parent_path()) / target) / ".");
    if (nested == 62) return LinkPrefix_nid_no_patch::TooManyLinks;
    return nested == 20 ? LinkPrefix_nid_no_patch::BlockedByFile : LinkPrefix_nid_no_patch::Missing;
#else
    (void)prefix;
    return LinkPrefix_nid_no_patch::Resolves;
#endif
}

inline int PrefixError_nid_no_patch(const std::filesystem::path& native) {
    std::error_code error;
    const auto trimmed = native.has_filename() ? native : native.parent_path();
    for (auto prefix = trimmed.parent_path(); prefix.has_relative_path(); prefix = prefix.parent_path()) {
        const auto link = LinkPrefixState_nid_no_patch(prefix);
        if (link == LinkPrefix_nid_no_patch::TooManyLinks) return 62;
        if (link == LinkPrefix_nid_no_patch::BlockedByFile) return 20;
        if (link == LinkPrefix_nid_no_patch::Missing) return 2;
        error.clear();
        const auto status = std::filesystem::status(prefix, error);
        if (error == std::errc::too_many_symbolic_link_levels) return 62;
        if (std::filesystem::exists(status)) return std::filesystem::is_directory(status) ? 0 : 20;
    }
    return 0;
}

inline bool HasNonDirectoryPrefix_nid_no_patch(const std::filesystem::path& native) {
    return PrefixError_nid_no_patch(native) == 20;
}

inline int NotFoundError_nid_no_patch(const std::filesystem::path& native) {
    const int error = PrefixError_nid_no_patch(native);
    return error != 0 ? error : 2;
}

std::error_code RenameNative_nid_no_patch(const std::filesystem::path& source, const std::filesystem::path& destination, bool replacesExisting);

extern "C" bool ExecutePermission_nid_no_patch(const std::filesystem::path& native);

inline int ResolvePathError_nid_no_patch(const char* path, std::filesystem::path& resolved, bool module = false, bool archived = false) {
    try {
        resolved = archived ? ResolveArchivedPath_nid_no_patch(path, module) : module ? ResolvePathOrRelinkedModule_nid_no_patch(path) : ResolvePath_nid_no_patch(path);
        return 0;
    } catch (const GuestPathAmbiguityError&) {
        return 2;
    } catch (const std::filesystem::filesystem_error& error) {
        if (error.code() == std::errc::illegal_byte_sequence) return 2;
        return FilesystemError(error.code());
    }
}

#endif
