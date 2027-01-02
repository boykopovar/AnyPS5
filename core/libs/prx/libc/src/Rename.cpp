#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/FilesystemError.hpp"
#include "prx/libc/include/RenameDot.hpp"
#include "prx/libc/include/General.hpp"
#include <cerrno>
#include <filesystem>
#include <new>
#ifdef __APPLE__
#include <string>
#include <sys/stat.h>
#endif
#ifdef _WIN32
#include "prx/libc/include/WindowsHeldFile.hpp"
#include "prx/libc/include/WindowsVerbatimPath.hpp"
#include <cstddef>
#include <cstring>
#include <vector>
#include <windows.h>
#endif

#ifdef _WIN32
static bool IsWindowsLink(const std::filesystem::path& path) {
    WIN32_FIND_DATAW data{};
    const HANDLE search = FindFirstFileW(path.c_str(), &data);
    if (search == INVALID_HANDLE_VALUE) return false;
    FindClose(search);
    return (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 &&
        (data.dwReserved0 == IO_REPARSE_TAG_SYMLINK || data.dwReserved0 == IO_REPARSE_TAG_MOUNT_POINT);
}

static bool SupportsPosixRename(HANDLE file) {
    FILE_REMOTE_PROTOCOL_INFO remote{};
    if (GetFileInformationByHandleEx(file, FileRemoteProtocolInfo, &remote, sizeof(remote))) return false;
    DWORD flags = 0;
    constexpr DWORD posixUnlinkRename = 0x00000400;
    return !GetVolumeInformationByHandleW(file, nullptr, 0, nullptr, nullptr, &flags, nullptr, 0) || (flags & posixUnlinkRename) != 0;
}
#else
static bool IsWindowsLink(const std::filesystem::path&) {
    return false;
}
#endif

static std::error_code RenameOnce(const std::filesystem::path& source, const std::filesystem::path& destination, [[maybe_unused]] bool replacesExisting) {
    namespace fs = std::filesystem;
    std::error_code error;
#ifdef _WIN32
    if (replacesExisting) {
        const auto target = NativeVerbatimPath_nid_no_patch(destination, error);
        if (error) return error;
        struct RenameInfo { DWORD flags; HANDLE root; DWORD nameBytes; WCHAR name[1]; };
        static_assert(sizeof(RenameInfo) == sizeof(FILE_RENAME_INFO) && offsetof(RenameInfo, name) == offsetof(FILE_RENAME_INFO, FileName));
        if (target.native().size() > (MAXDWORD - sizeof(RenameInfo)) / sizeof(wchar_t)) return std::make_error_code(std::errc::filename_too_long);
        const auto nameBytes = target.native().size() * sizeof(wchar_t);
        std::vector<std::byte> buffer(sizeof(RenameInfo) + nameBytes);
        auto* info = reinterpret_cast<RenameInfo*>(buffer.data());
        info->nameBytes = static_cast<DWORD>(nameBytes);
        std::memcpy(info->name, target.c_str(), nameBytes);
        std::error_code sourceError;
        const auto sourcePath = NativeVerbatimPath_nid_no_patch(source, sourceError);
        const auto& openSource = sourceError ? source : sourcePath;
        const auto handle = CreateFileW(openSource.c_str(), DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if (handle == INVALID_HANDLE_VALUE) return std::error_code(static_cast<int>(GetLastError()), std::system_category());
        const bool posixRename = SupportsPosixRename(handle);
        const auto attributes = GetFileAttributesW(target.c_str());
        const bool readOnly = attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_READONLY) != 0;
        constexpr DWORD replaceExisting = 0x00000001, posixSemantics = 0x00000002, ignoreReadOnly = 0x00000040;
        info->flags = replaceExisting | (posixRename ? posixSemantics | (readOnly ? ignoreReadOnly : 0) : 0);
        const bool madeWritable = !posixRename && readOnly && SetFileAttributesW(target.c_str(), attributes & ~FILE_ATTRIBUTE_READONLY);
        std::error_code compared;
        const bool sameFile = madeWritable && fs::equivalent(openSource, target, compared);
        constexpr auto renameInfoEx = static_cast<FILE_INFO_BY_HANDLE_CLASS>(22);
        if (!SetFileInformationByHandle(handle, posixRename ? renameInfoEx : FileRenameInfo, info, static_cast<DWORD>(buffer.size())))
            error = std::error_code(static_cast<int>(GetLastError()), std::system_category());
        if (madeWritable && (error || sameFile)) SetFileAttributesW(target.c_str(), attributes);
        CloseHandle(handle);
        return error;
    }
    const auto verbatimSource = NativeVerbatimPath_nid_no_patch(source, error);
    if (error) return error;
    const auto verbatimDest = NativeVerbatimPath_nid_no_patch(destination, error);
    if (error) return error;
    if (!MoveFileExW(verbatimSource.c_str(), verbatimDest.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED))
        error = std::error_code(static_cast<int>(GetLastError()), std::system_category());
    return error;
#else
    fs::rename(source, destination, error);
#ifdef __APPLE__
    if (error == std::errc::permission_denied && replacesExisting) {
        struct stat from{};
        struct stat to{};
        if (::lstat(source.c_str(), &from) == 0 && ::lstat(destination.c_str(), &to) == 0 && S_ISDIR(from.st_mode) && S_ISDIR(to.st_mode) && (to.st_mode & S_IWUSR) == 0) {
            const auto target = "/.vol/" + std::to_string(to.st_dev) + "/" + std::to_string(to.st_ino);
            const mode_t mode = to.st_mode & 07777;
            if (::chmod(target.c_str(), mode | S_IWUSR) == 0) {
                error.clear();
                fs::rename(source, destination, error);
                struct stat left{};
                if (::stat(target.c_str(), &left) == 0 && left.st_ino == to.st_ino) ::chmod(target.c_str(), mode);
            }
        }
    }
#endif
    if (error == std::errc::file_exists) return std::make_error_code(std::errc::directory_not_empty);
    return error;
#endif
}

#ifdef _WIN32
static bool RegularFile(const std::filesystem::path& path) {
    std::error_code error;
    const auto verbatim = NativeVerbatimPath_nid_no_patch(path, error);
    const auto attributes = GetFileAttributesW((error ? path : verbatim).c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) == 0;
}

static bool FileHeld(const std::error_code& error, const std::filesystem::path& source, const std::filesystem::path& destination) {
    if (error.category() != std::system_category()) return false;
    if (error.value() == ERROR_SHARING_VIOLATION) return true;
    return error.value() == ERROR_ACCESS_DENIED && RegularFile(source) && RegularFile(destination);
}
#endif

std::error_code RenameNative_nid_no_patch(const std::filesystem::path& source, const std::filesystem::path& destination, bool replacesExisting) {
#ifdef _WIN32
    return File::RetryWhileHeld([&] { return RenameOnce(source, destination, replacesExisting); },
        [&](const std::error_code& error) { return FileHeld(error, source, destination); });
#else
    return RenameOnce(source, destination, replacesExisting);
#endif
}

#ifdef _WIN32
static bool BelowSymbolicLinkLoop(const std::filesystem::path& directory) {
    std::error_code error;
    const auto verbatim = NativeVerbatimPath_nid_no_patch(directory, error);
    const auto& checkDir = error ? directory : verbatim;
    const auto handle = CreateFileW(checkDir.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_CANT_RESOLVE_FILENAME;
    CloseHandle(handle);
    return false;
}
#endif

static std::filesystem::file_status LinkStatus(const std::filesystem::path& path, std::error_code& error) {
    const auto status = std::filesystem::symlink_status(path, error);
#ifdef _WIN32
    if (status.type() == std::filesystem::file_type::not_found) {
        WIN32_FIND_DATAW entry{};
        const HANDLE find = FindFirstFileW(path.c_str(), &entry);
        if (find != INVALID_HANDLE_VALUE) {
            FindClose(find);
            if ((entry.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 &&
                (entry.dwReserved0 == IO_REPARSE_TAG_SYMLINK || entry.dwReserved0 == IO_REPARSE_TAG_MOUNT_POINT)) {
                error.clear();
                return std::filesystem::file_status(std::filesystem::file_type::symlink);
            }
        }
    }
#endif
    return status;
}

static int RenamePath_nid_no_patch(const std::filesystem::path& source, const std::filesystem::path& destination, bool guestDestination) {
    constexpr int GuestEnoent = 2;
    constexpr int GuestEnotdir = 20;
    constexpr int GuestEisdir = 21;
    constexpr int GuestEinval = 22;
    constexpr int GuestEnotempty = 66;
    namespace fs = std::filesystem;
    std::error_code error;
#ifdef _WIN32
    std::error_code sourceVerbatimError;
    const auto verbatimSource = NativeVerbatimPath_nid_no_patch(source, sourceVerbatimError);
    const auto& actualSource = sourceVerbatimError ? source : verbatimSource;
    std::error_code destVerbatimError;
    const auto verbatimDest = NativeVerbatimPath_nid_no_patch(destination, destVerbatimError);
    const auto& actualDest = destVerbatimError ? destination : verbatimDest;
#else
    const auto& actualSource = source;
    const auto& actualDest = destination;
#endif
    const auto sourceStatus = LinkStatus(actualSource, error);
    if (error && error != std::errc::no_such_file_or_directory) return FilesystemError(error);
    if (sourceStatus.type() == fs::file_type::not_found) return GuestEnoent;

    const bool sourceIsDirectory = fs::is_directory(sourceStatus) && !IsWindowsLink(actualSource);
    fs::path strippedDest = actualDest;
    if (sourceIsDirectory) {
        while (!strippedDest.has_filename() && strippedDest != strippedDest.parent_path()) strippedDest = strippedDest.parent_path();
    }
    const auto& checkedDest = strippedDest;

    const auto parent = checkedDest.parent_path().empty() ? fs::path(".") : checkedDest.parent_path();
    error.clear();
    const auto parentStatus = fs::status(parent, error);
    if (error) return FilesystemError(error);
    if (!fs::exists(parentStatus)) return GuestEnoent;
    if (!fs::is_directory(parentStatus)) return GuestEnotdir;

    error.clear();
    const auto destinationStatus = LinkStatus(checkedDest, error);
    if (error && error != std::errc::no_such_file_or_directory) return FilesystemError(error);
    const bool destinationExists = destinationStatus.type() != fs::file_type::not_found;
    const bool destinationIsDirectory = destinationExists && fs::is_directory(destinationStatus) && !IsWindowsLink(checkedDest);
    bool sameFile = false;
    if (destinationExists) {
        error.clear();
        sameFile = fs::equivalent(actualSource, checkedDest, error);
        if (error == std::errc::no_such_file_or_directory) error.clear();
#ifdef __APPLE__
        if (error == std::errc::not_supported) error.clear();
#endif
        if (error) return FilesystemError(error);
        if (!sameFile && sourceIsDirectory && !destinationIsDirectory) return GuestEnotdir;
        if (!sameFile && !sourceIsDirectory && destinationIsDirectory) return GuestEisdir;
    }
    if (sourceIsDirectory && !sameFile) {
        error.clear();
        const auto canonicalSource = fs::weakly_canonical(actualSource, error);
        if (error) return FilesystemError(error);
        const auto canonicalDestination = fs::weakly_canonical(checkedDest, error);
        if (error) return FilesystemError(error);
        const auto relative = canonicalDestination.lexically_relative(canonicalSource);
        if (!relative.empty() && *relative.begin() != "..") return GuestEinval;
    }
#ifdef _WIN32
    if (destinationExists && IsOtherHardLink_nid_no_patch(actualSource, checkedDest)) return 0;
    if (destinationExists && !sameFile && destinationIsDirectory) {
        error.clear();
        if (!fs::is_empty(checkedDest, error)) {
            return error ? FilesystemError(error) : GuestEnotempty;
        }
    }
#endif
    if (guestDestination && (!sameFile || fs::is_symlink(sourceStatus) || IsWindowsLink(actualSource) || fs::is_symlink(destinationStatus) || IsWindowsLink(checkedDest)))
        if (const int linkError = MovedLinksError_nid_no_patch(actualSource, checkedDest)) return linkError;
    error = RenameNative_nid_no_patch(actualSource, checkedDest, destinationExists && (!sourceIsDirectory || !sameFile));
    return error ? FilesystemError(error) : 0;
}

static int SourceLookupError_nid_no_patch(const std::filesystem::path& source) {
    std::error_code status;
#ifdef _WIN32
    std::error_code verbatimError;
    const auto verbatim = NativeVerbatimPath_nid_no_patch(source, verbatimError);
    const auto& actualSource = verbatimError ? source : verbatim;
#else
    const auto& actualSource = source;
#endif
    const auto sourceStatus = LinkStatus(actualSource, status);
    if (HasNonDirectoryPrefix_nid_no_patch(source)) return 20;
    if (status && status != std::errc::no_such_file_or_directory) return FilesystemError(status);
    return sourceStatus.type() == std::filesystem::file_type::not_found ? 2 : 0;
}

extern "C" int RenameGuestPath_nid_no_patch(const char* from, const char* to) {
    std::string fromCopy;
    if (const int error = CopyGuestPath_nid_no_patch(from, fromCopy)) { errno = error; return -1; }
    from = fromCopy.c_str();
    if (fromCopy.empty()) { errno = 2; return -1; }
    if (const int dot = RenameDotError_nid_no_patch(from)) { errno = dot; return -1; }
    std::string toCopy;
    int destinationError = CopyGuestPath_nid_no_patch(to, toCopy);
    if (destinationError == 0) {
        to = toCopy.c_str();
        destinationError = toCopy.empty() ? 2 : RenameDotError_nid_no_patch(to);
    }
    try {
        const auto source = ResolveLinkPath_nid_no_patch(from, false, false);
        if (destinationError) {
            const int sourceError = SourceLookupError_nid_no_patch(source);
            errno = sourceError ? sourceError : destinationError;
            return -1;
        }
        std::filesystem::path destination;
        if (const int error = ResolvePathError_nid_no_patch(to, destination, false, false, false)) {
            constexpr int GuestEnametoolong = 63;
            const int sourceError = error == GuestEnametoolong ? 0 : SourceLookupError_nid_no_patch(source);
            errno = sourceError ? sourceError : error;
            return -1;
        }
        int error = RenamePath_nid_no_patch(source, destination, !std::filesystem::path(to).has_root_name());
        if (error == 2) {
            std::error_code status;
#ifdef _WIN32
            std::error_code verbatimError;
            const auto verbatim = NativeVerbatimPath_nid_no_patch(source, verbatimError);
            const auto& actualSource = verbatimError ? source : verbatim;
#else
            const auto& actualSource = source;
#endif
            if (HasNonDirectoryPrefix_nid_no_patch(source) || (std::filesystem::exists(actualSource, status) && HasNonDirectoryPrefix_nid_no_patch(destination))) error = 20;
        }
#ifdef _WIN32
        constexpr int GuestEloop = 62;
        if (error == 2 || error == 20) {
            if (BelowSymbolicLinkLoop(source.parent_path())) error = GuestEloop;
            else if (SourceLookupError_nid_no_patch(source) == 0 && BelowSymbolicLinkLoop(destination.parent_path())) error = GuestEloop;
        }
#endif
        if (error) { errno = error; return -1; }
        InvalidateLinkCache_nid_no_patch();
        RecordWrittenPath_nid_no_patch(source);
        RecordWrittenPath_nid_no_patch(destination);
        return 0;
    } catch (const std::bad_alloc&) { errno = 12; return -1; }
      catch (const GuestPathAmbiguityError&) { errno = 2; return -1; }
      catch (const std::filesystem::filesystem_error& error) {
        errno = FilesystemError(error.code());
        return -1;
    }
}

extern "C" int APS5_VABI rename_nid_postfix(const char* from, const char* to) {
    return RenameGuestPath_nid_no_patch(from, to);
}
