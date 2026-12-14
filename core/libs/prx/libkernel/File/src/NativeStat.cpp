#include "prx/libkernel/File/include/NativeStat.hpp"
#include "prx/libkernel/File/include/ArchivedFile.hpp"
#include "prx/libkernel/File/include/DirectoryDescriptor.hpp"
#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <cerrno>
#include <stdexcept>
#include <string>

#ifdef _WIN32
#include "prx/libkernel/File/include/WindowsFileTime.hpp"
#include "prx/libkernel/File/include/WindowsPermissions.hpp"
#include "prx/libkernel/File/include/WindowsSymbolicLink.hpp"
#include "prx/libc/include/WindowsDescriptor.hpp"
#include "prx/libc/include/FilesystemError.hpp"
#include "prx/libc/include/WindowsVerbatimPath.hpp"
#include <io.h>
#include <sys/stat.h>
#include <sys/types.h>
constexpr unsigned short SymbolicLinkMode = 0120777;
constexpr LONG DeletePendingStatus = static_cast<LONG>(0xC0000056u);
using LastNtStatusFunction = LONG(NTAPI*)();
static const auto lastNtStatus = reinterpret_cast<LastNtStatusFunction>(
    reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetLastNtStatus")));
static int OpenFailure() {
    const DWORD error = GetLastError();
    if (error == ERROR_ACCESS_DENIED && lastNtStatus != nullptr && lastNtStatus() == DeletePendingStatus) {
        errno = ENOENT;
        return -1;
    }
    return File::WindowsFileTime::Failure(error);
}
struct NativeStat : __stat64 {
    FILE_BASIC_INFO times{};
    BY_HANDLE_FILE_INFORMATION identity{};
    std::optional<std::uint16_t> permissions;
    bool hasTimes = false;
    bool hasIdentity = false;
    bool isSymbolicLink = false;
};
static bool NativeStatPath(const std::filesystem::path& path, std::filesystem::path& prepared) {
    const auto& input = path.native();
    if (input.starts_with(L"\\\\?\\") || input.starts_with(L"\\\\.\\")) {
        prepared = path;
        return true;
    }
    std::error_code error;
    prepared = WindowsAbsolutePath_nid_no_patch(path, error);
    if (error) {
        errno = FilesystemError(error);
        return false;
    }
    const auto& native = prepared.native();
    if (native.size() < MAX_PATH || native.starts_with(L"\\\\?\\") || native.starts_with(L"\\\\.\\")) return true;
    prepared = native.starts_with(L"\\\\") ? std::filesystem::path(L"\\\\?\\UNC\\" + native.substr(2))
                                               : std::filesystem::path(L"\\\\?\\" + native);
    return true;
}
static HANDLE OpenMetadata(const std::filesystem::path& path, DWORD flags) {
    constexpr DWORD share = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
    const auto handle = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES | FILE_READ_EA, share, nullptr, OPEN_EXISTING, flags, nullptr);
    if (handle != INVALID_HANDLE_VALUE || GetLastError() != ERROR_ACCESS_DENIED) return handle;
    return CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, share, nullptr, OPEN_EXISTING, flags, nullptr);
}
static int ReadHandleInfo(HANDLE handle, NativeStat* st) {
    if (GetFileType(handle) != FILE_TYPE_DISK) return 0;
    if (!GetFileInformationByHandleEx(handle, FileBasicInfo, &st->times, sizeof(st->times)))
        return File::WindowsFileTime::Failure(GetLastError());
    st->hasTimes = true;
    st->hasIdentity = GetFileInformationByHandle(handle, &st->identity) != 0;
    st->permissions = File::WindowsPermissions::Read(handle);
    return 0;
}
static void ApplyWindowsModeAttributes(NativeStat* st, DWORD attributes) {
    st->st_mode = static_cast<decltype(st->st_mode)>(
        ((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0 ? (_S_IFDIR | 0111) : _S_IFREG) |
        ((attributes & FILE_ATTRIBUTE_READONLY) != 0 ? 0444 : 0666));
}
static int DoStat(const std::filesystem::path& p, NativeStat* st) {
    std::filesystem::path prepared;
    if (!NativeStatPath(p, prepared)) return -1;
    if (_wstat64(prepared.c_str(), st) != 0) {
        if (_doserrno == ERROR_CANT_RESOLVE_FILENAME) File::WindowsFileTime::Failure(_doserrno);
        return -1;
    }
    const auto handle = OpenMetadata(prepared, FILE_FLAG_BACKUP_SEMANTICS);
    if (handle == INVALID_HANDLE_VALUE) return OpenFailure();
    const int result = ReadHandleInfo(handle, st);
    CloseHandle(handle);
    return result;
}
static int DoFstat(int fd, NativeStat* st) {
    if (WindowsDescriptorHandle_nid_no_patch(fd) == INVALID_HANDLE_VALUE) {
        errno = EBADF;
        return -1;
    }
    if (_fstat64(fd, st) != 0) return -1;
    if (ReadHandleInfo(reinterpret_cast<HANDLE>(::_get_osfhandle(fd)), st) != 0) return -1;
    if (st->hasTimes) ApplyWindowsModeAttributes(st, st->times.FileAttributes);
    return 0;
}
static int DoLstat(const std::filesystem::path& p, NativeStat* st) {
    std::filesystem::path prepared;
    if (!NativeStatPath(p, prepared)) return -1;
    const auto attributes = GetFileAttributesW(prepared.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0) return DoStat(p, st);
    if (!File::WindowsSymbolicLink::IsNameSurrogate(prepared, "lstat")) return DoStat(p, st);
    std::string target;
    const bool link = File::WindowsSymbolicLink::Read(prepared, target, "lstat") || File::WindowsSymbolicLink::ReadJunction(prepared, target, "lstat");
    const auto handle = OpenMetadata(prepared, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS);
    if (handle == INVALID_HANDLE_VALUE) return OpenFailure();
    const int result = ReadHandleInfo(handle, st);
    CloseHandle(handle);
    if (result != 0) return result;
    if (!link) {
        ApplyWindowsModeAttributes(st, attributes);
        return 0;
    }
    st->st_mode = SymbolicLinkMode;
    st->st_size = static_cast<__int64>(target.size());
    st->isSymbolicLink = true;
    return 0;
}
#elif defined(__APPLE__)
#include <fcntl.h>
#include <limits.h>
#include <sys/stat.h>
#include <unistd.h>
using NativeStat = struct stat;
static int StatAt(const std::filesystem::path& p, NativeStat* st, int flags) {
    std::string rest = p.native();
    int directory = AT_FDCWD;
    while (rest.size() >= PATH_MAX) {
        const std::size_t split = rest.rfind('/', PATH_MAX - 1);
        if (split == std::string::npos) {
            if (directory != AT_FDCWD) ::close(directory);
            errno = ENAMETOOLONG;
            return -1;
        }
        const std::string prefix = split == 0 ? std::string("/") : rest.substr(0, split);
        const int next = ::openat(directory, prefix.c_str(), O_SEARCH | O_CLOEXEC);
        const int error = errno;
        if (directory != AT_FDCWD) ::close(directory);
        if (next < 0) {
            errno = error;
            return -1;
        }
        directory = next;
        rest.erase(0, split + 1);
        rest.erase(0, rest.find_first_not_of('/'));
    }
    const int result = ::fstatat(directory, rest.empty() ? "." : rest.c_str(), st, flags);
    const int error = errno;
    if (directory != AT_FDCWD) ::close(directory);
    errno = error;
    return result;
}
static int DoStat(const std::filesystem::path& p, NativeStat* st) {
    return StatAt(p, st, 0);
}
static int DoFstat(int fd, NativeStat* st) {
    return ::fstat(fd, st);
}
static int DoLstat(const std::filesystem::path& p, NativeStat* st) {
    return StatAt(p, st, AT_SYMLINK_NOFOLLOW);
}
#else
#include <sys/stat.h>
using NativeStat = struct stat;
static int DoStat(const std::filesystem::path& p, NativeStat* st) {
    return ::stat(p.c_str(), st);
}
static int DoFstat(int fd, NativeStat* st) {
    return ::fstat(fd, st);
}
static int DoLstat(const std::filesystem::path& p, NativeStat* st) {
    return ::lstat(p.c_str(), st);
}
#endif

static void CopyNativeStat(const NativeStat& st, FileStat* sb) {
    *sb = FileStat{};
    sb->st_mode = static_cast<std::uint16_t>(st.st_mode);
    sb->st_size = static_cast<std::int64_t>(st.st_size);
#ifdef _WIN32
    if (st.hasIdentity && !st.isSymbolicLink) sb->st_size = static_cast<std::int64_t>((static_cast<std::uint64_t>(st.identity.nFileSizeHigh) << 32u) | st.identity.nFileSizeLow);
    sb->st_dev = static_cast<std::uint32_t>(st.st_dev);
    sb->st_ino = static_cast<std::uint32_t>(st.st_ino);
    sb->st_nlink = static_cast<std::uint16_t>(st.st_nlink);
    sb->st_rdev = static_cast<std::uint32_t>(st.st_rdev);
    sb->st_blksize = 512;
    sb->st_blocks = (sb->st_size + 511LL) / 512LL;
    sb->st_atim.tv_sec = static_cast<std::int64_t>(st.st_atime);
    sb->st_atim.tv_nsec = 0;
    sb->st_mtim.tv_sec = static_cast<std::int64_t>(st.st_mtime);
    sb->st_mtim.tv_nsec = 0;
    sb->st_ctim.tv_sec = static_cast<std::int64_t>(st.st_ctime);
    sb->st_ctim.tv_nsec = 0;
    sb->st_birthtim.tv_sec = static_cast<std::int64_t>(st.st_ctime);
    sb->st_birthtim.tv_nsec = 0;
    if (st.hasTimes) {
        sb->st_atim = File::WindowsFileTime::Decode(st.times.LastAccessTime.QuadPart);
        sb->st_mtim = File::WindowsFileTime::Decode(st.times.LastWriteTime.QuadPart);
        sb->st_ctim = File::WindowsFileTime::Decode(st.times.ChangeTime.QuadPart);
        sb->st_birthtim = File::WindowsFileTime::Decode(st.times.CreationTime.QuadPart);
    }
    if (st.hasIdentity) {
        sb->st_dev = st.identity.dwVolumeSerialNumber;
        sb->st_ino = WindowsFileNumber_nid_no_patch(st.identity);
        sb->st_nlink = static_cast<std::uint16_t>(std::min<DWORD>(st.identity.nNumberOfLinks, 0xffff));
    }
    if (st.permissions && !st.isSymbolicLink && ((sb->st_mode & 0170000) == 0040000 || (sb->st_mode & 0170000) == 0100000))
        sb->st_mode = static_cast<std::uint16_t>((sb->st_mode & 0170000) | *st.permissions);
#else
    sb->st_dev = static_cast<std::uint32_t>(st.st_dev);
    sb->st_ino = static_cast<std::uint32_t>(st.st_ino);
    sb->st_nlink = static_cast<std::uint16_t>(st.st_nlink);
    sb->st_rdev = static_cast<std::uint32_t>(st.st_rdev);
    sb->st_blksize = static_cast<std::uint32_t>(st.st_blksize);
    sb->st_blocks = static_cast<std::int64_t>(st.st_blocks);
#if defined(__APPLE__)
    sb->st_atim.tv_sec = static_cast<std::int64_t>(st.st_atimespec.tv_sec);
    sb->st_atim.tv_nsec = static_cast<std::int64_t>(st.st_atimespec.tv_nsec);
    sb->st_mtim.tv_sec = static_cast<std::int64_t>(st.st_mtimespec.tv_sec);
    sb->st_mtim.tv_nsec = static_cast<std::int64_t>(st.st_mtimespec.tv_nsec);
    sb->st_ctim.tv_sec = static_cast<std::int64_t>(st.st_ctimespec.tv_sec);
    sb->st_ctim.tv_nsec = static_cast<std::int64_t>(st.st_ctimespec.tv_nsec);
#else
    sb->st_atim.tv_sec = static_cast<std::int64_t>(st.st_atim.tv_sec);
    sb->st_atim.tv_nsec = static_cast<std::int64_t>(st.st_atim.tv_nsec);
    sb->st_mtim.tv_sec = static_cast<std::int64_t>(st.st_mtim.tv_sec);
    sb->st_mtim.tv_nsec = static_cast<std::int64_t>(st.st_mtim.tv_nsec);
    sb->st_ctim.tv_sec = static_cast<std::int64_t>(st.st_ctim.tv_sec);
    sb->st_ctim.tv_nsec = static_cast<std::int64_t>(st.st_ctim.tv_nsec);
#endif
#if defined(__APPLE__)
    sb->st_birthtim.tv_sec = static_cast<std::int64_t>(st.st_birthtimespec.tv_sec);
    sb->st_birthtim.tv_nsec = static_cast<std::int64_t>(st.st_birthtimespec.tv_nsec);
#elif defined(__linux__) || defined(__EMSCRIPTEN__)
    sb->st_birthtim = sb->st_ctim;
#else
    sb->st_birthtim.tv_sec = static_cast<std::int64_t>(st.st_birthtim.tv_sec);
    sb->st_birthtim.tv_nsec = static_cast<std::int64_t>(st.st_birthtim.tv_nsec);
#endif
#endif
    if ((sb->st_mode & 0170000) == 0040000) sb->st_blksize = 0x10000;
}

namespace File {

void FillFileStat(const std::filesystem::path& nativePath, FileStat* sb) {
    if (!TryFillFileStat(nativePath, sb)) {
        throw std::runtime_error(std::string("FillFileStat: stat failed for ") + nativePath.string());
    }
}

bool TryFillFileStat(const std::filesystem::path& nativePath, FileStat* sb) {
    NativeStat st{};
    if (DoStat(nativePath, &st) != 0) return false;
    CopyNativeStat(st, sb);
    return true;
}

void FillFileStat(int nativeDescriptor, FileStat* sb) {
    NativeStat st{};
    if (DoFstat(nativeDescriptor, &st) != 0) {
        throw std::runtime_error(std::string("FillFileStat: fstat failed for fd ") + std::to_string(nativeDescriptor));
    }
    CopyNativeStat(st, sb);
}

bool FillFileStatFromDescriptor(int fd, FileStat* sb) {
    if (FillArchivedStatFromDescriptor(fd, sb)) return true;
    if (File::IsDirectoryDescriptor(fd) && !File::IsNativeDirectoryDescriptor(fd)) {
        const auto directory = DirectoryDescriptorPath(fd);
        if (!directory) { errno = ENOENT; return false; }
        if (FillArchivedStat(*directory, sb)) return true;
        if (TryFillFileStat(*directory, sb)) return true;
        errno = ENOENT;
        return false;
    }
    NativeStat st{};
    if (DoFstat(fd, &st) != 0) return false;
    CopyNativeStat(st, sb);
    return true;
}

namespace {

bool TraversesArchivedNonDirectory(const std::filesystem::path& nativePath) {
    std::filesystem::path prefix;
    for (const auto& part : nativePath) {
        if (!prefix.empty()) {
            FileStat parentStat{};
            if (File::FillArchivedStat(prefix, &parentStat) && (parentStat.st_mode & 0170000) != 0040000) {
                return true;
            }
        }
        prefix /= part;
    }
    return false;
}

}

bool FillLinkStat(const std::filesystem::path& nativePath, FileStat* sb) {
    FileStat archived{};
    if (FillArchivedStat(nativePath, &archived)) {
        if ((!nativePath.has_filename() && (archived.st_mode & 0170000) != 0040000) ||
            TraversesArchivedNonDirectory(nativePath)) {
            errno = ENOTDIR;
            return false;
        }
        *sb = archived;
        return true;
    }
    NativeStat st{};
    if (DoLstat(nativePath, &st) != 0) return false;
    CopyNativeStat(st, sb);
    return true;
}

bool TryReadFileIdentity(const std::filesystem::path& nativePath, FileIdentity* identity) {
    NativeStat st{};
    if (DoStat(nativePath, &st) != 0) return false;
#ifdef _WIN32
    if (!st.hasIdentity) return false;
    *identity = FileIdentity{st.identity.dwVolumeSerialNumber, (static_cast<std::uint64_t>(st.identity.nFileIndexHigh) << 32) | st.identity.nFileIndexLow, false};
#else
    *identity = FileIdentity{static_cast<std::uint64_t>(st.st_dev), static_cast<std::uint64_t>(st.st_ino), false};
#endif
    return true;
}

}
