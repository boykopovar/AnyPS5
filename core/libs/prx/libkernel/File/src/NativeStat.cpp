#include "prx/libkernel/File/include/NativeStat.hpp"
#include "prx/libkernel/File/include/ArchivedFile.hpp"
#include "prx/libkernel/File/include/DirectoryDescriptor.hpp"
#include "prx/libkernel/File/include/SharedMemory.hpp"
#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <compare>
#include <map>
#include <mutex>
#include <shared_mutex>
#include <stdexcept>
#include <string>
#include <utility>

#ifdef _WIN32
#include "prx/libkernel/File/include/WindowsFileTime.hpp"
#include "prx/libkernel/File/include/WindowsPermissions.hpp"
#include "prx/libkernel/File/include/WindowsSymbolicLink.hpp"
#include "prx/libc/include/WindowsDescriptor.hpp"
#include "prx/libc/include/FilesystemError.hpp"
#include "prx/libc/include/GuestFileName.hpp"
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
    st->st_size = static_cast<__int64>(GuestFileName::FromHost(target).size());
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
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>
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
    constexpr std::uint16_t TypeMask = 0170000;
    constexpr std::uint16_t DirectoryType = 0040000;
    constexpr std::uint16_t RegularType = 0100000;
    if ((sb->st_mode & TypeMask) == DirectoryType || (sb->st_mode & TypeMask) == RegularType) sb->st_blksize = File::GuestFilesystemBlockSize;
}

#ifndef __APPLE__
namespace {

constexpr std::uint16_t FileTypeMask = 0170000;
constexpr std::uint16_t SymbolicLinkType = 0120000;

struct LinkIdentity {
    std::uint64_t device;
    std::uint64_t file;
    std::int64_t createdSeconds;
    std::int64_t createdNanoseconds;
    auto operator<=>(const LinkIdentity&) const = default;
};

struct LinkMode {
    std::uint16_t permissions;
    KernelTimespec changed;
};

struct LinkModes {
    std::shared_mutex mutex;
    std::map<LinkIdentity, LinkMode> modes;
    std::atomic<bool> used{false};
};

LinkModes& ChangedLinks() {
    static auto& links = *new LinkModes;
    return links;
}

bool IdentifyLink(const std::filesystem::path& path, const NativeStat& st, LinkIdentity& identity) {
#ifdef _WIN32
    static_cast<void>(path);
    if (!st.hasIdentity) {
        errno = EIO;
        return false;
    }
    identity = {st.identity.dwVolumeSerialNumber, (static_cast<std::uint64_t>(st.identity.nFileIndexHigh) << 32) | st.identity.nFileIndexLow, 0, 0};
#else
    identity = {st.st_dev, st.st_ino, st.st_mtim.tv_sec, st.st_mtim.tv_nsec};
#ifdef STATX_BTIME
    struct statx link{};
    if (::statx(AT_FDCWD, path.c_str(), AT_SYMLINK_NOFOLLOW, STATX_INO | STATX_BTIME, &link) != 0) return errno == ENOSYS;
    if (link.stx_ino != st.st_ino || makedev(link.stx_dev_major, link.stx_dev_minor) != st.st_dev) {
        errno = ENOENT;
        return false;
    }
    if ((link.stx_mask & STATX_BTIME) != 0) {
        identity.createdSeconds = link.stx_btime.tv_sec;
        identity.createdNanoseconds = link.stx_btime.tv_nsec;
    }
#else
    static_cast<void>(path);
#endif
#endif
    return true;
}

void ApplyLinkMode(const std::filesystem::path& path, const NativeStat& st, FileStat* sb) {
    if ((sb->st_mode & FileTypeMask) != SymbolicLinkType) return;
    const int savedErrno = errno;
    LinkIdentity identity{};
    const bool identified = IdentifyLink(path, st, identity);
    errno = savedErrno;
    if (!identified) return;
    const auto& links = ChangedLinks();
    const auto found = links.modes.find(identity);
    if (found == links.modes.end()) return;
    const auto& changed = found->second.changed;
    sb->st_mode = static_cast<std::uint16_t>(SymbolicLinkType | found->second.permissions);
    if (std::pair(sb->st_ctim.tv_sec, sb->st_ctim.tv_nsec) < std::pair(changed.tv_sec, changed.tv_nsec)) sb->st_ctim = changed;
}

}
#endif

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
    if (File::IsPhysicalSharedMemoryDescriptor_nid_no_patch(fd)) {
        const auto permissions = sb->st_mode & 0777;
        const auto uid = sb->st_uid;
        const auto gid = sb->st_gid;
        const auto size = static_cast<std::uint64_t>(std::max<std::int64_t>(sb->st_size, 0));
        const auto pages = (size + 0x3fff) / 0x4000;
        *sb = FileStat{};
        sb->st_mode = static_cast<std::uint16_t>(0x9000 | permissions);
        sb->st_uid = uid;
        sb->st_gid = gid;
        sb->st_size = static_cast<std::int64_t>(pages * 0x4000);
        sb->st_blocks = static_cast<std::int64_t>(pages);
        sb->st_blksize = 0x4000;
    }
    return true;
}

bool FillLinkStat(const std::filesystem::path& nativePath, FileStat* sb) {
#ifndef __APPLE__
    auto& links = ChangedLinks();
    std::shared_lock lock(links.mutex, std::defer_lock);
    if (links.used.load(std::memory_order_acquire)) lock.lock();
#endif
    NativeStat st{};
    if (DoLstat(nativePath, &st) != 0) return false;
    CopyNativeStat(st, sb);
#ifndef __APPLE__
    if (lock) ApplyLinkMode(nativePath, st, sb);
#endif
    return true;
}

#ifndef __APPLE__
bool SetLinkMode(const std::filesystem::path& nativePath, std::uint16_t mode) {
    auto& links = ChangedLinks();
    const std::lock_guard lock(links.mutex);
    NativeStat st{};
    if (DoLstat(nativePath, &st) != 0) return false;
    if ((st.st_mode & FileTypeMask) != SymbolicLinkType) {
        errno = ENOENT;
        return false;
    }
#ifndef _WIN32
    if (const auto user = ::geteuid(); user != 0 && user != st.st_uid) {
        errno = EPERM;
        return false;
    }
#endif
    LinkIdentity identity{};
    if (!IdentifyLink(nativePath, st, identity)) return false;
    const auto now = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    links.modes.insert_or_assign(identity, LinkMode{mode, {now / 1000000000, now % 1000000000}});
    links.used.store(true, std::memory_order_release);
    return true;
}

#ifndef _WIN32
int KeepLinkMode(const std::filesystem::path& nativePath, const std::function<int()>& change) {
    auto& links = ChangedLinks();
    const std::lock_guard lock(links.mutex);
    if (links.modes.empty()) return change();
    NativeStat before{};
    LinkIdentity previous{};
    const bool identified = DoLstat(nativePath, &before) == 0 && (before.st_mode & FileTypeMask) == SymbolicLinkType &&
        IdentifyLink(nativePath, before, previous);
    const int result = change();
    if (result != 0 || !identified) return result;
    const int savedErrno = errno;
    NativeStat after{};
    LinkIdentity current{};
    if (DoLstat(nativePath, &after) == 0 && after.st_dev == before.st_dev && after.st_ino == before.st_ino &&
        IdentifyLink(nativePath, after, current) && current != previous) {
        links.modes.erase(current);
        if (auto entry = links.modes.extract(previous)) {
            entry.key() = current;
            links.modes.insert(std::move(entry));
        }
    }
    errno = savedErrno;
    return result;
}
#endif
#endif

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
