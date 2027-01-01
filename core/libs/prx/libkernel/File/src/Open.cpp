#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/File/include/FileFlags.hpp"
#include "prx/libkernel/File/include/NativeStat.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/FilesystemError.hpp"
#include "prx/libc/include/RenameDot.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/AppArchive.hpp"
#include "prx/libc/include/FileStream.hpp"
#include "prx/libkernel/DirectMemory/DirectMemory.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "prx/libkernel/File/include/PipeTransfer.hpp"
#include "prx/libkernel/File/include/SharedMemory.hpp"
#include "prx/libkernel/File/include/DirectoryDescriptor.hpp"
#include "prx/libkernel/File/include/DescriptorControl.hpp"
#include "prx/libkernel/File/include/FileLock.hpp"
#include "prx/libkernel/Socket/include/SocketRuntime.hpp"
#include "prx/libkernel/Socket/include/SocketPoll.hpp"
#include "prx/libkernel/File/include/RandomDevice.hpp"
#include "prx/libkernel/File/include/HostStreams.hpp"
#include "prx/libkernel/File/include/ArchivedFile.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/Equeue/Equeue.hpp"
#include "prx/libkernel/Semaphore/include/Ksem.hpp"
#include "SceTypes.hpp"

#include <cerrno>
#include <cstdarg>
#include <limits>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <sys/stat.h>
#include <windows.h>
#include "prx/libc/include/WindowsDescriptor.hpp"
#include "prx/libc/include/WindowsHeldFile.hpp"
#include "prx/libc/include/WindowsVerbatimPath.hpp"
#include "prx/libkernel/File/include/WindowsSymbolicLink.hpp"
#include "prx/libkernel/File/include/WindowsPermissions.hpp"
#include "prx/libc/include/CreationMask.hpp"
#include "prx/libkernel/System/include/FaultSignals.hpp"
#include "prx/libkernel/Equeue/include/EdgeWatch.hpp"
#include <utility>
static bool LeadsElsewhere(HANDLE handle, bool& reparsed) {
    FILE_ATTRIBUTE_TAG_INFO information{};
    if (!GetFileInformationByHandleEx(handle, FileAttributeTagInfo, &information, sizeof(information))) return true;
    reparsed = (information.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
    return reparsed && IsReparseTagNameSurrogate(information.ReparseTag);
}
static HANDLE OpenUnfollowed(const std::filesystem::path& p, bool truncate, DWORD desired, DWORD share, SECURITY_ATTRIBUTES& security) {
    auto handle = CreateFileW(p.c_str(), desired | FILE_READ_ATTRIBUTES, share, &security, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return handle;
    bool reparsed = false;
    if (LeadsElsewhere(handle, reparsed)) {
        CloseHandle(handle);
        SetLastError(ERROR_ACCESS_DENIED);
        return INVALID_HANDLE_VALUE;
    }
    if (reparsed) {
        CloseHandle(handle);
        handle = CreateFileW(p.c_str(), desired, share, &security, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle == INVALID_HANDLE_VALUE) return handle;
    }
    if (truncate && !SetEndOfFile(handle)) {
        const DWORD error = GetLastError();
        CloseHandle(handle);
        SetLastError(error);
        return INVALID_HANDLE_VALUE;
    }
    return handle;
}
static HANDLE OpenNativeHandle(const std::filesystem::path& p, int nativeFlags, DWORD desired, SECURITY_ATTRIBUTES& security,
    DWORD attributes, bool noFollow, bool& created) {
    constexpr DWORD share = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
    const DWORD existing = (nativeFlags & _O_TRUNC) ? TRUNCATE_EXISTING : OPEN_EXISTING;
    for (int attempt = 0; attempt < 8; ++attempt) {
        if (nativeFlags & _O_CREAT) {
            const auto handle = CreateFileW(p.c_str(), desired, share, &security, CREATE_NEW, attributes, nullptr);
            if (handle != INVALID_HANDLE_VALUE) {
                created = true;
                return handle;
            }
            if (GetLastError() != ERROR_FILE_EXISTS || (nativeFlags & _O_EXCL)) return INVALID_HANDLE_VALUE;
        }
        const auto handle = noFollow ? OpenUnfollowed(p, (nativeFlags & _O_TRUNC) != 0, desired, share, security)
                                     : CreateFileW(p.c_str(), desired, share, &security, existing, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle != INVALID_HANDLE_VALUE || !(nativeFlags & _O_CREAT) || GetLastError() != ERROR_FILE_NOT_FOUND) return handle;
    }
    return INVALID_HANDLE_VALUE;
}
static void DeleteCreatedFile(HANDLE handle) {
    const HANDLE deleter = File::WindowsPermissions::Reopen(handle, DELETE | FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES);
    if (deleter == INVALID_HANDLE_VALUE) return;
    FILE_BASIC_INFO basic{};
    if (GetFileInformationByHandleEx(deleter, FileBasicInfo, &basic, sizeof(basic)) && (basic.FileAttributes & FILE_ATTRIBUTE_READONLY) != 0) {
        basic.FileAttributes &= ~static_cast<DWORD>(FILE_ATTRIBUTE_READONLY);
        if (basic.FileAttributes == 0) basic.FileAttributes = FILE_ATTRIBUTE_NORMAL;
        SetFileInformationByHandle(deleter, FileBasicInfo, &basic, sizeof(basic));
    }
    FILE_DISPOSITION_INFO disposition{TRUE};
    SetFileInformationByHandle(deleter, FileDispositionInfo, &disposition, sizeof(disposition));
    CloseHandle(deleter);
}
static int NativeOpen(const std::filesystem::path& p, int nativeFlags, std::uint16_t mode, bool noFollow = false) {
    const int access = nativeFlags & (_O_RDONLY | _O_WRONLY | _O_RDWR);
    const DWORD desired = access == _O_RDONLY ? GENERIC_READ : access == _O_WRONLY ? GENERIC_WRITE : GENERIC_READ | GENERIC_WRITE;
    const auto requested = static_cast<std::uint16_t>((mode & ~File::GetCreationMask_nid_no_patch()) & 06777);
    const DWORD attributes = (requested & _S_IWRITE) ? FILE_ATTRIBUTE_NORMAL : FILE_ATTRIBUTE_READONLY;
    SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), nullptr, (nativeFlags & _O_NOINHERIT) == 0};
    bool created = false;
    const bool truncatesForReading = access == _O_RDONLY && (nativeFlags & _O_TRUNC) != 0;
    if (truncatesForReading) nativeFlags &= ~_O_TRUNC;
    const auto handle = File::RetryWhileHeld([&] { return OpenNativeHandle(p, nativeFlags, desired, security, attributes, noFollow, created); },
        [](HANDLE opened) { return opened == INVALID_HANDLE_VALUE && GetLastError() == ERROR_SHARING_VIOLATION; });
    if (handle == INVALID_HANDLE_VALUE) {
        errno = WindowsOpenError_nid_no_patch(GetLastError());
        return -1;
    }
    if (created) {
        if (const DWORD error = File::WindowsPermissions::Store(handle, requested); error != ERROR_SUCCESS) {
            DeleteCreatedFile(handle);
            CloseHandle(handle);
            errno = WindowsOpenError_nid_no_patch(error);
            return -1;
        }
    }
    const int descriptor = ::_open_osfhandle(reinterpret_cast<std::intptr_t>(handle), nativeFlags & (_O_APPEND | _O_RDONLY | _O_BINARY | _O_NOINHERIT));
    if (descriptor < 0) {
        CloseHandle(handle);
    } else if (truncatesForReading && !created) {
        if (const int error = File::TruncateOpenedFile(descriptor); error != 0) {
            ::_close(descriptor);
            errno = error;
            return -1;
        }
    }
    return descriptor;
}
static std::int64_t NativeLseek(int fd, std::int64_t offset, int whence) {
    const auto positioned = File::LockPositionedTransfer(fd);
    const auto result = File::SeekSharedMemory_nid_no_patch(fd, offset, whence);
    if (result != -2) return result;
    const auto handle = WindowsDescriptorHandle_nid_no_patch(fd);
    if (handle == INVALID_HANDLE_VALUE) {
        errno = EBADF;
        return -1;
    }
    if (GetFileType(handle) == FILE_TYPE_PIPE) {
        errno = ESPIPE;
        return -1;
    }
    return ::_lseeki64(fd, offset, whence);
}
static std::int64_t NativeSeekRegion(int fd, std::int64_t offset, int whence) {
    const auto positioned = File::LockPositionedTransfer(fd);
    const auto shared = File::SeekSharedMemory_nid_no_patch(fd, offset, whence);
    if (shared != -2) return shared;
    const auto handle = WindowsDescriptorHandle_nid_no_patch(fd);
    LARGE_INTEGER size{};
    if (GetFileType(handle) != FILE_TYPE_DISK || File::DirectoryDescriptorPath(fd) || !GetFileSizeEx(handle, &size)) {
        errno = ENOTTY;
        return -1;
    }
    if (offset < 0 || offset >= size.QuadPart) {
        errno = ENXIO;
        return -1;
    }
    const bool hole = whence == File::SeekHole;
    while (offset < size.QuadPart) {
        FILE_ALLOCATED_RANGE_BUFFER asked{};
        FILE_ALLOCATED_RANGE_BUFFER found{};
        asked.FileOffset.QuadPart = offset;
        asked.Length.QuadPart = size.QuadPart - offset;
        DWORD returned = 0;
        if (!DeviceIoControl(handle, FSCTL_QUERY_ALLOCATED_RANGES, &asked, sizeof(asked), &found, sizeof(found), &returned, nullptr) && GetLastError() != ERROR_MORE_DATA) {
            if (hole) offset = size.QuadPart;
            break;
        }
        const bool allocated = returned != 0 && found.FileOffset.QuadPart <= offset;
        if (allocated != hole) break;
        if (hole) offset = found.FileOffset.QuadPart + found.Length.QuadPart;
        else offset = returned != 0 ? found.FileOffset.QuadPart : size.QuadPart;
    }
    if (offset >= size.QuadPart) {
        if (!hole) {
            errno = ENXIO;
            return -1;
        }
        offset = size.QuadPart;
    }
    return ::_lseeki64(fd, offset, SEEK_SET);
}
static bool NativeTransfersInParts(HANDLE handle, std::size_t n, const char* function) {
    if (File::TransferPartBytes(n, 0) == n) return false;
    if (::GetFileType(handle) == FILE_TYPE_DISK) return true;
    if (n > static_cast<std::size_t>(std::numeric_limits<unsigned int>::max())) {
        throw std::runtime_error(std::string(function) + ": nbytes exceeds platform limit");
    }
    return false;
}
static std::int64_t NativeRead(int fd, void* buf, std::size_t n) {
    if (File::IsDirectoryDescriptor(fd)) {
        errno = EISDIR;
        return -1;
    }
    auto positioned = File::LockPositionedTransfer(fd);
    if (File::OpenPipe pipe(fd, positioned); pipe) return pipe.Read(buf, n);
    const auto handle = WindowsDescriptorHandle_nid_no_patch(fd);
    if (handle == INVALID_HANDLE_VALUE) {
        errno = EBADF;
        return -1;
    }
    const bool parts = NativeTransfersInParts(handle, n, "sceKernelRead");
    std::size_t done = 0;
    do {
        const auto part = parts ? File::TransferPartBytes(n, done) : n;
        EdgeWatch::PipeRead read(handle);
        const int result = File::TransferDescriptor(handle, [&] { return ::_read(fd, static_cast<char*>(buf) + done, static_cast<unsigned int>(part)); });
        read.Took(result);
        if (result < 0) {
            if (done != 0) break;
            if (_doserrno == ERROR_NO_DATA) errno = EAGAIN;
            return -1;
        }
        done += static_cast<std::size_t>(result);
        if (static_cast<std::size_t>(result) < part) break;
    } while (done < n);
    return static_cast<std::int64_t>(done);
}
static thread_local bool brokenPipeWrite = false;
void File::NoteBrokenPipeWrite() {
    brokenPipeWrite = true;
}
void File::RaiseBrokenPipeAfterWrite(bool failed) {
    if (std::exchange(brokenPipeWrite, false) && failed) RaiseBrokenPipeSignal_nid_no_patch();
}
static std::int64_t NativeWrite(int fd, const void* buf, std::size_t n) {
    auto positioned = File::LockPositionedTransfer(fd);
    const File::WriteSync sync(fd);
    if (File::OpenPipe pipe(fd, positioned); pipe) return pipe.Write(buf, n);
    if (File::HasFixedSizeWrites(fd)) {
        const auto position = ::_lseeki64(fd, 0, SEEK_CUR);
        if (position < 0 || !File::LimitSharedMemoryWrite_nid_no_patch(fd, n, position)) return -1;
        if (n == 0) return 0;
    }
    const auto shared = File::WriteSharedMemory_nid_no_patch(fd, buf, n);
    if (shared != -2) return shared;
    if (File::Appends(fd)) {
        const auto appended = File::WriteAtEnd(fd, buf, n);
        if (appended != -2) return appended;
    }
    const auto handle = WindowsDescriptorHandle_nid_no_patch(fd);
    if (handle == INVALID_HANDLE_VALUE) {
        errno = EBADF;
        return -1;
    }
    const bool parts = NativeTransfersInParts(handle, n, "sceKernelWrite");
    if (File::RefusesConsoleSource(fd, handle, buf, n)) return -1;
    std::size_t done = 0;
    do {
        const auto part = parts ? File::TransferPartBytes(n, done) : n;
        const int result = File::TransferDescriptor(handle, [&] { return ::_write(fd, static_cast<const char*>(buf) + done, static_cast<unsigned int>(part)); });
        if (result < 0) {
            if (done != 0) break;
            if (errno == ENOSPC && _doserrno == 0 && ::GetFileType(handle) == FILE_TYPE_PIPE) errno = EAGAIN;
            if ((_doserrno == ERROR_NO_DATA || _doserrno == ERROR_BROKEN_PIPE) && ::GetFileType(handle) == FILE_TYPE_PIPE) {
                errno = EPIPE;
                File::NoteBrokenPipeWrite();
            }
            return -1;
        }
        done += static_cast<std::size_t>(result);
        if (static_cast<std::size_t>(result) < part) break;
    } while (done < n);
    return static_cast<std::int64_t>(done);
}
extern "C" _invalid_parameter_handler _set_thread_local_invalid_parameter_handler(_invalid_parameter_handler);
static void IgnoreInvalidParameter(const wchar_t*, const wchar_t*, const wchar_t*, unsigned int, std::uintptr_t) {}
static int NativeClose(int fd) {
    const int shared = File::CloseSharedMemoryDescriptor_nid_no_patch(fd);
    if (shared != -2) return shared;
    const auto previous = _set_thread_local_invalid_parameter_handler(IgnoreInvalidParameter);
    const int result = ::_close(fd);
    _set_thread_local_invalid_parameter_handler(previous);
    return result;
}
static int NativeUnlink(const std::filesystem::path& p) {
    const auto path = p.wstring();
    struct _stat64 status{};
    const bool unlocked = ::_wstat64(path.c_str(), &status) == 0 && (status.st_mode & _S_IFMT) == _S_IFREG &&
        !(status.st_mode & _S_IWRITE) && ::_wchmod(path.c_str(), _S_IREAD | _S_IWRITE) == 0;
    const int removed = File::RetryWhileHeld([&] { return ::_wunlink(path.c_str()); },
        [](int result) { return result != 0 && GetLastError() == ERROR_SHARING_VIOLATION; });
    if (removed == 0) return 0;
    const int error = errno;
    if (unlocked) ::_wchmod(path.c_str(), _S_IREAD);
    errno = error;
    return -1;
}
static std::filesystem::path NativeMetadataPath(const std::filesystem::path& path, std::error_code& error) {
    return NativeVerbatimPath_nid_no_patch(path, error);
}
static bool NativeSymbolicLinkLoop(const std::filesystem::path& path) {
    return File::WindowsSymbolicLinkLoop(path);
}
static int MapFlags(int sceFlags) {
    int f = 0;
    const int acc = sceFlags & SCE_KERNEL_O_ACCMODE;
    if (acc == SCE_KERNEL_O_RDONLY) f |= _O_RDONLY;
    else if (acc == SCE_KERNEL_O_WRONLY) f |= _O_WRONLY;
    else if (acc == SCE_KERNEL_O_RDWR) f |= _O_RDWR;
    else throw std::invalid_argument("sceKernelOpen: invalid access mode");
    if (sceFlags & SCE_KERNEL_O_APPEND) f |= _O_APPEND;
    if (sceFlags & SCE_KERNEL_O_CREAT) f |= _O_CREAT;
    if (sceFlags & SCE_KERNEL_O_TRUNC) f |= _O_TRUNC;
    if (sceFlags & SCE_KERNEL_O_EXCL) f |= _O_EXCL;
    if (sceFlags & SCE_KERNEL_O_CLOEXEC) f |= _O_NOINHERIT;
    f |= _O_BINARY;
    return f;
}
#else
#include <fcntl.h>
#include <unistd.h>
#ifdef __APPLE__
#include <sys/stat.h>
#endif
static int NativeOpen(const std::filesystem::path& p, int nativeFlags, std::uint16_t mode) {
    return ::open(p.c_str(), nativeFlags, static_cast<mode_t>(mode));
}
static std::int64_t NativeLseek(int fd, std::int64_t offset, int whence) {
    const auto result = File::SeekSharedMemory_nid_no_patch(fd, offset, whence);
    if (result != -2) return result;
#ifdef __APPLE__
    const auto appending = File::LockAppendingTransfer(fd);
#endif
    return ::lseek(fd, static_cast<off_t>(offset), whence);
}
static std::int64_t NativeSeekRegion(int fd, std::int64_t offset, int whence) {
    const auto shared = File::SeekSharedMemory_nid_no_patch(fd, offset, whence);
    if (shared != -2) return shared;
    struct stat status{};
    if (::fstat(fd, &status) != 0) return -1;
    if (!S_ISREG(status.st_mode)) {
        errno = ENOTTY;
        return -1;
    }
    if (offset < 0 || offset >= status.st_size) {
        errno = ENXIO;
        return -1;
    }
    const bool hole = whence == File::SeekHole;
    const auto result = NativeLseek(fd, offset, hole ? SEEK_HOLE : SEEK_DATA);
    if (result >= 0 || (errno != EINVAL && errno != ENOTTY)) return result;
    return NativeLseek(fd, hole ? static_cast<std::int64_t>(status.st_size) : offset, SEEK_SET);
}
static std::int64_t NativeRead(int fd, void* buf, std::size_t n) {
#ifdef __APPLE__
    const auto appending = File::LockAppendingTransfer(fd);
#endif
    const iovec whole{buf, n};
    const auto parts = File::TransferInParts(fd, &whole, 1, nullptr, false);
    return parts == -2 ? ::read(fd, buf, n) : parts;
}
static std::int64_t NativeWrite(int fd, const void* buf, std::size_t n) {
    const File::WriteSync sync(fd);
    const auto result = File::WriteSharedMemory_nid_no_patch(fd, buf, n);
    if (result != -2) return result;
#ifdef __APPLE__
    const auto appending = File::LockAppendingTransfer(fd);
#endif
    const iovec whole{const_cast<void*>(buf), n};
    const auto parts = File::TransferInParts(fd, &whole, 1, nullptr, true);
    return parts == -2 ? ::write(fd, buf, n) : parts;
}
static int NativeClose(int fd) { return ::close(fd); }
static int NativeUnlink(const std::filesystem::path& p) {
    return ::unlink(p.c_str());
}
static int MapFlags(int sceFlags) {
    int f = 0;
    const int acc = sceFlags & SCE_KERNEL_O_ACCMODE;
    if (acc == SCE_KERNEL_O_RDONLY) f |= O_RDONLY;
    else if (acc == SCE_KERNEL_O_WRONLY) f |= O_WRONLY;
    else if (acc == SCE_KERNEL_O_RDWR) f |= O_RDWR;
    else throw std::invalid_argument("sceKernelOpen: invalid access mode");
    if (sceFlags & SCE_KERNEL_O_APPEND) f |= O_APPEND;
    if (sceFlags & SCE_KERNEL_O_NONBLOCK) f |= O_NONBLOCK;
    if (sceFlags & SCE_KERNEL_O_CREAT) f |= O_CREAT;
    if (sceFlags & SCE_KERNEL_O_TRUNC) f |= O_TRUNC;
    if (sceFlags & SCE_KERNEL_O_EXCL) f |= O_EXCL;
    if (sceFlags & SCE_KERNEL_O_SYNC) f |= O_SYNC;
    if (sceFlags & SCE_KERNEL_O_DIRECTORY) f |= O_DIRECTORY;
    if (sceFlags & SCE_KERNEL_O_CLOEXEC) f |= O_CLOEXEC;
#ifdef __APPLE__
    if (sceFlags & (SCE_KERNEL_O_SHLOCK | SCE_KERNEL_O_EXLOCK))
        f |= (sceFlags & SCE_KERNEL_O_EXLOCK) ? O_EXLOCK : O_SHLOCK;
#endif
    return f;
}
#endif

static int SceErrorFromErrno(int error) {
    const int guest = error > 0 && error <= 34 ? error : FilesystemError(std::error_code(error, std::generic_category()));
    return static_cast<int>(0x80020000u | static_cast<unsigned>(guest));
}

static int SceStatErrorFromErrno(int error) {
#ifdef ELOOP
    if (error == ELOOP) return SCE_KERNEL_ERROR_ELOOP;
#endif
    return SceErrorFromErrno(error);
}

static int SceIoErrorFromErrno(int error) {
    int guest = SceErrorFromErrno(error) & 0xffff;
    if (error == EAGAIN) guest = 35;
#ifdef EDEADLK
    else if (error == EDEADLK) guest = 11;
#endif
#ifdef EDQUOT
    else if (error == EDQUOT) guest = 69;
#endif
#ifdef EOVERFLOW
    else if (error == EOVERFLOW) guest = 84;
#endif
    return static_cast<int>(0x80020000u | static_cast<unsigned>(guest));
}

static int TrailingSlashCreationError(const std::filesystem::path& native, int flags) {
    if ((flags & SCE_KERNEL_O_CREAT) == 0 || native.has_filename() || !native.has_relative_path()) return 0;
    std::error_code error;
    const auto status = std::filesystem::status(native, error);
    if (error) return FilesystemError(error);
    return status.type() == std::filesystem::file_type::not_found ? 2 : 0;
}

#ifdef _WIN32
static int CreationThroughSeparatorError(const std::filesystem::path& native, int flags) {
    if ((flags & SCE_KERNEL_O_CREAT) == 0 || native.has_filename() || !native.has_relative_path()) return 0;
    auto target = native;
    while (!target.has_filename() && target.has_relative_path()) target = target.parent_path();
    std::error_code error;
    const auto status = std::filesystem::status(target, error);
    if (status.type() == std::filesystem::file_type::not_found) return 2;
    if (error) return FilesystemError(error);
    return std::filesystem::is_directory(status) ? 0 : 20;
}
#endif

static bool FollowsFinalLink(int flags) {
    constexpr int exclusive = SCE_KERNEL_O_CREAT | SCE_KERNEL_O_EXCL;
    return (flags & SCE_KERNEL_O_NOFOLLOW) == 0 && (flags & exclusive) != exclusive;
}

#ifdef _WIN32
static int UnfollowedLinkError(const std::filesystem::path& path) {
    constexpr int GuestEmlink = 31;
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0) return 0;
    const HANDLE handle = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return SceErrorFromErrno(WindowsOpenError_nid_no_patch(GetLastError()));
    FILE_ATTRIBUTE_TAG_INFO information{};
    const BOOL read = GetFileInformationByHandleEx(handle, FileAttributeTagInfo, &information, sizeof(information));
    CloseHandle(handle);
    if (!read) return SceErrorFromErrno(EACCES);
    if ((information.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0 || !IsReparseTagNameSurrogate(information.ReparseTag)) return 0;
    if (information.ReparseTag == IO_REPARSE_TAG_SYMLINK) return SceErrorFromErrno(GuestEmlink);
    std::string target;
    if (information.ReparseTag == IO_REPARSE_TAG_MOUNT_POINT && File::WindowsSymbolicLink::ReadJunction(path, target, "open")) return SceErrorFromErrno(GuestEmlink);
    return SceErrorFromErrno(EACCES);
}
#endif

static int OpenNative(const std::filesystem::path& native, int requestedFlags, std::uint16_t mode, bool* lockedAtOpen = nullptr) {
    if ((requestedFlags & SCE_KERNEL_O_DIRECTORY) != 0) requestedFlags &= ~SCE_KERNEL_O_CREAT;
    if (AppArchiveHasDirectory_nid_no_patch(native)) {
        std::error_code error;
        const auto status = std::filesystem::status(native, error);
        const bool hostDirectory = !error && std::filesystem::is_directory(status);
        if (hostDirectory || AppArchiveOnly_nid_no_patch(native)) {
            if ((requestedFlags & SCE_KERNEL_O_ACCMODE) != SCE_KERNEL_O_RDONLY ||
                (requestedFlags & (SCE_KERNEL_O_CREAT | SCE_KERNEL_O_TRUNC)) != 0) return SceErrorFromErrno(EISDIR);
            const int fd = File::OpenDirectoryDescriptor(native);
            if (fd < 0) return SceErrorFromErrno(errno);
            File::RememberDescriptor(fd, requestedFlags);
            return fd;
        }
    }
    if (const auto archived = File::OpenArchivedFile(native, requestedFlags)) {
        if (*archived < 0) return SceErrorFromErrno(-*archived);
        File::RememberDescriptor(*archived, requestedFlags);
        return *archived;
    }
    int flags = lockedAtOpen ? requestedFlags & ~SCE_KERNEL_O_TRUNC : requestedFlags;
    if ((flags & SCE_KERNEL_O_CREAT) != 0)
        if (const int error = AppArchiveCreateError_nid_no_patch(native)) return SceErrorFromErrno(error);
#ifdef _WIN32
    std::error_code pathError;
    const auto metadataOpenPath = NativeMetadataPath(native, pathError);
    const auto& openNative = pathError ? native : metadataOpenPath;
    if ((flags & (SCE_KERNEL_O_CREAT | SCE_KERNEL_O_EXCL)) == (SCE_KERNEL_O_CREAT | SCE_KERNEL_O_EXCL)) {
        if (openNative.has_filename()) {
            const DWORD attributes = GetFileAttributesW(openNative.c_str());
            if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) return SceErrorFromErrno(EEXIST);
        }
    } else if ((flags & SCE_KERNEL_O_NOFOLLOW) != 0) {
        if (const int error = UnfollowedLinkError(openNative)) return error;
    }
    if ((flags & (SCE_KERNEL_O_DIRECTORY | SCE_KERNEL_O_CREAT)) == SCE_KERNEL_O_DIRECTORY) {
        std::error_code error;
        const auto status = std::filesystem::status(openNative, error);
        if (std::filesystem::exists(status) && !std::filesystem::is_directory(status)) return SceErrorFromErrno(ENOTDIR);
    }
#else
    if ((flags & SCE_KERNEL_O_NOFOLLOW) != 0 && (flags & (SCE_KERNEL_O_CREAT | SCE_KERNEL_O_EXCL)) != (SCE_KERNEL_O_CREAT | SCE_KERNEL_O_EXCL)) {
        constexpr int GuestEmlink = 31;
        std::error_code error;
        if (std::filesystem::is_symlink(native, error)) return SceErrorFromErrno(GuestEmlink);
    }
#endif
#ifdef _WIN32
    const int separatorError = CreationThroughSeparatorError(native, flags);
    if (separatorError != 0 && separatorError != 2) return SceKernelError(separatorError);
    int fd = -1;
    if (separatorError == 2) errno = ENOENT;
    else fd = NativeOpen(openNative, MapFlags(flags), mode, (flags & SCE_KERNEL_O_NOFOLLOW) != 0);
#else
#ifdef __APPLE__
    if (lockedAtOpen) {
        flags = requestedFlags;
        *lockedAtOpen = true;
    }
#endif
    int fd = NativeOpen(native, MapFlags(flags), mode);
#endif
#ifdef __APPLE__
    if (fd < 0 && lockedAtOpen && errno == EWOULDBLOCK) return SCE_KERNEL_ERROR_EWOULDBLOCK;
    if (fd >= 0 && (flags & (SCE_KERNEL_O_CREAT | SCE_KERNEL_O_EXCL)) == SCE_KERNEL_O_CREAT) {
        struct stat opened{};
        if (::fstat(fd, &opened) == 0 && S_ISDIR(opened.st_mode)) {
            ::close(fd);
            fd = -1;
            errno = EISDIR;
        }
    }
#endif
#ifdef _WIN32
    if (fd < 0 && (errno != ENOENT || !native.has_filename())) {
        const int openError = errno;
        auto directory = native;
        while (!directory.has_filename() && directory.has_relative_path()) directory = directory.parent_path();
        std::error_code error;
        std::error_code directoryPathError;
        const auto directoryOpenPath = NativeMetadataPath(directory, directoryPathError);
        if (std::filesystem::is_directory(directoryPathError ? directory : directoryOpenPath, error)) {
            if ((flags & (SCE_KERNEL_O_CREAT | SCE_KERNEL_O_EXCL)) == (SCE_KERNEL_O_CREAT | SCE_KERNEL_O_EXCL)) errno = EEXIST;
            else if ((flags & SCE_KERNEL_O_ACCMODE) != SCE_KERNEL_O_RDONLY || (flags & (SCE_KERNEL_O_CREAT | SCE_KERNEL_O_TRUNC))) errno = EISDIR;
            else fd = File::OpenDirectoryDescriptor(directory);
        } else {
            errno = openError;
        }
    }
#endif
    if (fd < 0 && (errno == EISDIR || errno == EINVAL)) {
        const int openError = errno;
        const int lookupError = TrailingSlashCreationError(native, flags);
        errno = lookupError == 2 ? ENOENT : openError;
        if (lookupError != 0 && lookupError != 2) return SceKernelError(lookupError);
    }
#ifdef _WIN32
    if (fd < 0 && (errno == ENOENT || errno == ENOTDIR)) {
        std::error_code metadataError;
        const auto metadataPath = NativeMetadataPath(native, metadataError);
        if (!metadataError && NativeSymbolicLinkLoop(metadataPath)) return SCE_KERNEL_ERROR_ELOOP;
    }
#endif
    if (fd < 0) {
        return SceErrorFromErrno(errno == ENOENT ? NotFoundError_nid_no_patch(native) : errno);
    }
    if ((flags & SCE_KERNEL_O_ACCMODE) != SCE_KERNEL_O_RDONLY || (flags & (SCE_KERNEL_O_CREAT | SCE_KERNEL_O_TRUNC)))
        RecordWrittenPath_nid_no_patch(native);
    File::RememberDescriptor(fd, flags);
    return fd;
}

static int LockOperation(int flags) {
    return ((flags & SCE_KERNEL_O_EXLOCK) != 0 ? 2 : 1) | ((flags & SCE_KERNEL_O_NONBLOCK) != 0 ? 4 : 0);
}

static int OpenNativeLocked(const std::filesystem::path& native, int flags, std::uint16_t mode) {
    if ((flags & (SCE_KERNEL_O_SHLOCK | SCE_KERNEL_O_EXLOCK)) == 0) return OpenNative(native, flags, mode);
    constexpr int GuestEisdir = 21;
    const bool truncate = (flags & SCE_KERNEL_O_TRUNC) != 0;
    bool lockedAtOpen = false;
    const int fd = OpenNative(native, flags, mode, &lockedAtOpen);
    if (fd < 0 || lockedAtOpen) return fd;
    const int operation = LockOperation(flags);
    int error = 0;
    int hostError = 0;
    try {
        if (truncate && (flags & SCE_KERNEL_O_ACCMODE) == SCE_KERNEL_O_RDONLY) {
            FileStat opened{};
            if (File::IsDirectoryDescriptor(fd) || (sceKernelFstat(fd, &opened) == 0 && (opened.st_mode & 0170000) == 0040000))
                error = GuestEisdir;
            else if (flock_nid_postfix(fd, operation) != 0)
                error = *__error_nid_postfix();
            else if ((hostError = File::TruncateOpenedFile(fd)) == 0)
                RecordWrittenPath_nid_no_patch(native);
        } else if (flock_nid_postfix(fd, operation) != 0 || (truncate && File::TruncateLockedOpen(fd) != 0)) {
            error = *__error_nid_postfix();
        }
    } catch (...) {
        sceKernelClose(fd);
        throw;
    }
    if (error == 0 && hostError == 0) return fd;
    sceKernelClose(fd);
    return hostError != 0 ? SceErrorFromErrno(hostError) : SceKernelError(error);
}

void File::ForgetClosedDescriptor(int descriptor) {
    File::ForgetRandomDevice(descriptor);
    File::ForgetDescriptor(descriptor);
    ForgetJitSharedMemory(descriptor);
#ifdef _WIN32
    File::ForgetFileLock(descriptor);
#endif
    File::ForgetDirectoryDescriptor(descriptor);
}

namespace {

#ifdef _WIN32
struct ClosingStream {
    explicit ClosingStream(int descriptor) : positioned(File::LockPositionedTransfer(descriptor)), notice(descriptor) {}
    File::PositionedTransferLock positioned;
    File::ClosedPipeNotice notice;
};
#endif

void* BeginClosingStreamDescriptor(int descriptor) {
    EqueueDescriptorClosed(descriptor);
#ifdef _WIN32
    auto closing = std::make_unique<ClosingStream>(descriptor);
    File::ForgetClosedDescriptor(descriptor);
    return closing.release();
#else
    File::ForgetClosedDescriptor(descriptor);
    return nullptr;
#endif
}

void EndClosingStreamDescriptor([[maybe_unused]] void* closing) {
#ifdef _WIN32
    delete static_cast<ClosingStream*>(closing);
#endif
}

struct ClosedDescriptorRegistration {
    ClosedDescriptorRegistration() { LibcRegisterClosedDescriptors_nid_no_patch(&BeginClosingStreamDescriptor, &EndClosingStreamDescriptor); }
    ~ClosedDescriptorRegistration() { LibcRegisterClosedDescriptors_nid_no_patch(nullptr, nullptr); }
    ClosedDescriptorRegistration(const ClosedDescriptorRegistration&) = delete;
    ClosedDescriptorRegistration& operator=(const ClosedDescriptorRegistration&) = delete;
};

const ClosedDescriptorRegistration g_closedDescriptorRegistration;

}

extern "C" {

int APS5_VABI sceKernelOpen(const char* path, int flags, std::uint16_t mode) {
    const int savedErrno = *__error_nid_postfix();
    if (File::InvalidOpenFlags(flags)) return File::KernelFileResult(savedErrno, SCE_KERNEL_ERROR_EINVAL);
    std::string copy;
    if (const int error = CopyGuestPath_nid_no_patch(path, copy)) return File::KernelFileResult(savedErrno, SceKernelError(error));
    path = copy.c_str();
    if (copy.empty()) return File::KernelFileResult(savedErrno, SCE_KERNEL_ERROR_ENOENT);
    APS5_LOG_OUT("path=%s flags=0x%X nativeFlags=0x%X mode=0%o", path, flags, MapFlags(flags), mode);
    if (File::IsDevicePath(copy)) {
        const bool random = File::IsRandomDevicePath(copy);
        if ((flags & SCE_KERNEL_O_DIRECTORY) != 0) return File::KernelFileResult(savedErrno, SceErrorFromErrno(ENOTDIR));
        if ((flags & (SCE_KERNEL_O_CREAT | SCE_KERNEL_O_EXCL)) == (SCE_KERNEL_O_CREAT | SCE_KERNEL_O_EXCL)) return File::KernelFileResult(savedErrno, SceErrorFromErrno(EEXIST));
        if (random && (flags & SCE_KERNEL_O_ACCMODE) != SCE_KERNEL_O_RDONLY) throw std::runtime_error(std::string(__func__) + ": writing to " + path + " is not implemented");
        const int fd = random ? File::OpenRandomDevice(flags) : File::OpenNullDevice(flags);
        if (fd < 0) return File::KernelFileResult(savedErrno, SceErrorFromErrno(errno));
        File::RememberDescriptor(fd, flags);
        if ((flags & (SCE_KERNEL_O_SHLOCK | SCE_KERNEL_O_EXLOCK)) != 0 && flock_nid_postfix(fd, LockOperation(flags)) != 0) {
            const int error = *__error_nid_postfix();
            sceKernelClose(fd);
            return File::KernelFileResult(savedErrno, SceKernelError(error));
        }
        return File::KernelFileResult(savedErrno, fd);
    }
    std::filesystem::path native;
    const bool module = (flags & (SCE_KERNEL_O_ACCMODE | SCE_KERNEL_O_CREAT)) == SCE_KERNEL_O_RDONLY;
    if (const int error = ResolvePathError_nid_no_patch(path, native, module, true, FollowsFinalLink(flags))) {
        const int result = SceKernelError(error);
        APS5_LOG_ERR("open failed path=%s resolveError=%d result=0x%08X", path != nullptr ? path : "<null>", error, static_cast<unsigned>(result));
        return File::KernelFileResult(savedErrno, result);
    }
    const int result = OpenNativeLocked(native, flags, mode);
    if (result < 0) {
        const auto resolved = native.u8string();
        APS5_LOG_ERR("open failed path=%s resolvedPath=%s result=0x%08X", path != nullptr ? path : "<null>", reinterpret_cast<const char*>(resolved.c_str()), static_cast<unsigned>(result));
    }
    return File::KernelFileResult(savedErrno, result);
}

int OpenInDirectory_nid_no_patch(int directory, const char* path, int flags, std::uint16_t mode) {
    if (File::InvalidOpenFlags(flags)) return SCE_KERNEL_ERROR_EINVAL;
    int error = 0;
    const char* base = GetDirectoryDescriptorPath_nid_no_patch(directory, &error);
    if (base == nullptr) return SceErrorFromErrno(error);
    std::filesystem::path native;
    if (const int resolveError = ResolvePathInDirectory_nid_no_patch(std::filesystem::path(reinterpret_cast<const char8_t*>(base)), path, native, FollowsFinalLink(flags))) return SceKernelError(resolveError);
    return OpenNativeLocked(native, flags, mode);
}

int APS5_VABI sceKernelClose(int d) {
    return File::RunKernelFileCall([&]() -> int {
        if (File::IsHostStream(d)) return SCE_KERNEL_ERROR_EPERM;
        int socketError = 0;
        if (KernelCloseSocket_nid_no_patch(d, &socketError)) return socketError == 0 ? 0 : SceKernelError(socketError);
        if (GuestSockets::IsOpen(d)) return GuestSockets::Close(d) == 0 ? 0 : SceKernelError(*__error_nid_postfix());
        EqueueDescriptorClosed(d);
#ifdef _WIN32
        const auto positioned = File::LockPositionedTransfer(d);
        const File::ClosedPipeNotice notice(d);
#endif
        File::ForgetClosedDescriptor(d);
        if (NativeClose(d) != 0) {
            if (errno == EBADF) return SCE_KERNEL_ERROR_EBADF;
            throw std::runtime_error(std::string("sceKernelClose") + ": close failed, fd=" + std::to_string(d) + ", errno=" + std::to_string(errno));
        }
        return 0;
    });
}

static std::int64_t KernelRead(int d, void* buf, std::size_t nbytes) {
    if (File::IsDirectoryDescriptor(d)) return SceErrorFromErrno(EISDIR);
    if (IsKqueueDescriptor_nid_no_patch(d) || IsKsemDescriptor(d)) return nbytes == 0 ? 0 : SCE_KERNEL_ERROR_EOPNOTSUPP;
    if (GuestSockets::Transfers(d)) {
        const auto n = GuestSockets::Read(d, buf, nbytes);
        return n < 0 ? SceKernelError(*__error_nid_postfix()) : n;
    }
    if (buf == nullptr) {
        if (nbytes != 0) return SceIoErrorFromErrno(DescriptorIsOpen_nid_no_patch(d) ? EFAULT : EBADF);
        char empty = 0;
        return KernelRead(d, &empty, 0);
    }
    const GuestArena::HostWrite destination(buf, nbytes);
    if (!destination.Open()) errno = EFAULT;
    else if (const auto random = File::ReadRandomDevice(d, buf, nbytes)) return *random < 0 ? SceErrorFromErrno(static_cast<int>(-*random)) : *random;
    else if (const auto archived = File::ReadArchivedFile(d, buf, nbytes, nullptr)) return *archived < 0 ? SceIoErrorFromErrno(static_cast<int>(-*archived)) : *archived;
    auto n = destination.Open() ? NativeRead(d, buf, nbytes) : -1;
    if (n < 0) return SceIoErrorFromErrno(errno);
    return static_cast<std::int64_t>(n);
}

std::int64_t APS5_VABI sceKernelRead(int d, void* buf, std::size_t nbytes) {
    QueueReadyNotesOfWatchedKqueues(static_cast<std::uintptr_t>(d));
    return File::RunKernelFileCall([&] { return File::ExceedsTransferLimit(nbytes) ? SceErrorFromErrno(EINVAL) : KernelRead(d, buf, nbytes); });
}

static std::int64_t KernelWrite(int d, const void* buf, std::size_t nbytes) {
    if (File::IsVirtualDirectoryDescriptor(d)) return SceErrorFromErrno(EISDIR);
    if (IsKqueueDescriptor_nid_no_patch(d) || IsKsemDescriptor(d)) return SCE_KERNEL_ERROR_EOPNOTSUPP;
    if (GuestSockets::Transfers(d)) {
        const auto n = GuestSockets::Write(d, buf, nbytes);
        return n < 0 ? SceKernelError(*__error_nid_postfix()) : n;
    }
    if (buf == nullptr) {
        if (nbytes != 0) return SceIoErrorFromErrno(DescriptorIsOpen_nid_no_patch(d) ? EFAULT : EBADF);
        const char empty = 0;
        return KernelWrite(d, &empty, 0);
    }
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(buf, nbytes);
    auto n = NativeWrite(d, buf, nbytes);
    if (n < 0) return SceIoErrorFromErrno(errno);
    return static_cast<std::int64_t>(n);
}

std::int64_t APS5_VABI sceKernelWrite(int d, const void* buf, std::size_t nbytes) {
    return File::RunKernelFileCall([&] { return File::ExceedsTransferLimit(nbytes) ? SceErrorFromErrno(EINVAL) : KernelWrite(d, buf, nbytes); });
}

static bool SeekOverflows(int d, std::int64_t offset, int whence) {
    const std::int64_t current = NativeLseek(d, 0, 1);
    if (current < 0) return false;
    std::int64_t base = current;
    if (whence == 2) {
        base = NativeLseek(d, 0, 2);
        NativeLseek(d, current, 0);
        if (base < 0) return false;
    }
    return base > std::numeric_limits<std::int64_t>::max() - offset;
}

static std::int64_t LseekDescriptorError(int d) {
    if (GuestSockets::Transfers(d) || IsKqueueDescriptor_nid_no_patch(d) || IsKsemDescriptor(d)) return SCE_KERNEL_ERROR_ESPIPE;
    if (File::IsArchivedFile(d)) return 0;
#ifdef _WIN32
    if (File::DirectoryDescriptorPath(d)) return 0;
    const auto handle = WindowsDescriptorHandle_nid_no_patch(d);
    if (handle == INVALID_HANDLE_VALUE) return SceIoErrorFromErrno(EBADF);
    return GetFileType(handle) == FILE_TYPE_PIPE ? SCE_KERNEL_ERROR_ESPIPE : 0;
#else
    struct stat status{};
    if (::fstat(d, &status) != 0) return SceIoErrorFromErrno(errno);
    return S_ISFIFO(status.st_mode) || S_ISSOCK(status.st_mode) ? SCE_KERNEL_ERROR_ESPIPE : 0;
#endif
}

std::int64_t APS5_VABI sceKernelLseek(int d, std::int64_t offset, int whence) {
    return File::RunKernelFileCall([&]() -> std::int64_t {
        if (GuestSockets::Transfers(d) || IsKqueueDescriptor_nid_no_patch(d) || IsKsemDescriptor(d)) return SCE_KERNEL_ERROR_ESPIPE;
        if (whence < 0 || whence > 2) {
            if (const std::int64_t error = LseekDescriptorError(d)) return error;
            if (whence != File::SeekData && whence != File::SeekHole) return SCE_KERNEL_ERROR_EINVAL;
        }
        if (const auto archived = File::SeekArchivedFile(d, offset, whence)) return *archived < 0 ? SceIoErrorFromErrno(-*archived) : *archived;
        if (whence == File::SeekData || whence == File::SeekHole) {
            const std::int64_t region = NativeSeekRegion(d, offset, whence);
            return region < 0 ? SceIoErrorFromErrno(errno) : region;
        }
        if (const auto directory = File::SeekDirectoryDescriptor(d, offset, whence)) {
            if (*directory < 0) return SceIoErrorFromErrno(errno);
            return *directory;
        }
        std::int64_t result = NativeLseek(d, offset, whence);
        if (result < 0) {
            const int error = errno;
            if (error == EINVAL && offset > 0 && (whence == 1 || whence == 2) && SeekOverflows(d, offset, whence)) return SceIoErrorFromErrno(EOVERFLOW);
            return SceIoErrorFromErrno(error);
        }
        return result;
    });
}

constexpr int GuestEfault = 14;
constexpr int GuestEperm = 1;
constexpr int GuestEinval = 22;

static int StatNative(const std::filesystem::path& native, bool directory, FileStat* sb) {
    std::error_code error;
    constexpr int GuestEnotdir = 20;
    FileStat archived{};
    if (File::FillArchivedStat(native, &archived)) {
        if (directory && (archived.st_mode & 0170000) != 0040000) return SceErrorFromErrno(GuestEnotdir);
        if (sb == nullptr || !GuestCopyOut_nid_no_patch(sb, &archived, sizeof(archived))) return SceErrorFromErrno(GuestEfault);
        return 0;
    }
    auto metadataPath = native;
#ifdef _WIN32
    metadataPath = NativeMetadataPath(native, error);
    if (error) return SceErrorFromErrno(FilesystemError(error));
#endif
    const auto status = std::filesystem::status(metadataPath, error);
    if (error == std::errc::not_a_directory) return SceErrorFromErrno(GuestEnotdir);
    if (error == std::errc::filename_too_long || error == std::errc::too_many_symbolic_link_levels) return SceKernelError(FilesystemError(error));
    if (!std::filesystem::exists(status)) {
#ifdef _WIN32
        if (NativeSymbolicLinkLoop(metadataPath)) return SCE_KERNEL_ERROR_ELOOP;
#endif
        return SceErrorFromErrno(NotFoundError_nid_no_patch(native));
    }
    if (directory && !std::filesystem::is_directory(status)) return SceErrorFromErrno(GuestEnotdir);
    if (sb == nullptr) return SceErrorFromErrno(GuestEfault);
    FileStat result{};
    if (!File::TryFillFileStat(metadataPath, &result)) return SceStatErrorFromErrno(errno);
    if (!GuestCopyOut_nid_no_patch(sb, &result, sizeof(result))) return SceErrorFromErrno(GuestEfault);
    return 0;
}

int APS5_VABI sceKernelStat(const char* path, FileStat* sb) {
    return File::RunKernelFileCall([&] {
        std::string copy;
        if (const int error = CopyGuestPath_nid_no_patch(path, copy)) return SceKernelError(error);
        path = copy.c_str();
        if (copy.empty()) return SceErrorFromErrno(2);
        if (File::IsDevicePath(copy)) {
            FileStat device{};
            if (!File::FillDeviceStat(&device)) return SceErrorFromErrno(errno);
            return sb != nullptr && GuestCopyOut_nid_no_patch(sb, &device, sizeof(device)) ? 0 : SceErrorFromErrno(GuestEfault);
        }
        std::filesystem::path native;
        if (const int error = ResolvePathError_nid_no_patch(path, native, true, true)) return SceKernelError(error);
        return StatNative(native, std::string_view(path).back() == '/', sb);
    });
}

bool GuestPathIdentity_nid_no_patch(const char* path, File::FileIdentity* identity) {
    std::string copy;
    if (CopyGuestPath_nid_no_patch(path, copy) != 0 || copy.empty()) return false;
    std::filesystem::path native;
    if (ResolvePathError_nid_no_patch(copy.c_str(), native, true, true) != 0) return false;
    if (AppArchiveOnly_nid_no_patch(native)) {
        AppArchiveNode node{};
        if (!AppArchiveLookup_nid_no_patch(native, &node)) throw std::logic_error("GuestPathIdentity: " + native.string() + " left app0.zar while reading its identity");
        *identity = File::FileIdentity{0, node.Handle, true};
        return true;
    }
#ifdef _WIN32
    std::error_code error;
    const auto metadataPath = NativeMetadataPath(native, error);
    if (error) return false;
    return File::TryReadFileIdentity(metadataPath, identity);
#else
    return File::TryReadFileIdentity(native, identity);
#endif
}

int StatInDirectory_nid_no_patch(int directory, const char* path, FileStat* sb, bool follow) {
    int error = 0;
    const char* base = GetDirectoryDescriptorPath_nid_no_patch(directory, &error);
    if (base == nullptr) return SceErrorFromErrno(error);
    std::filesystem::path native;
    if (const int resolveError = ResolvePathInDirectory_nid_no_patch(std::filesystem::path(reinterpret_cast<const char8_t*>(base)), path, native, follow)) return SceKernelError(resolveError);
    if (follow) return StatNative(native, std::string_view(path).back() == '/', sb);
    FileStat result{};
    if (!File::FillArchivedStat(native, &result) && !File::FillLinkStat(native, &result))
        return SceErrorFromErrno(errno == ENOENT ? NotFoundError_nid_no_patch(native) : errno);
    if (!GuestCopyOut_nid_no_patch(sb, &result, sizeof(result))) return SceErrorFromErrno(GuestEfault);
    return 0;
}

static int KernelUnlink(const char* path) {
    std::string copy;
    if (const int error = CopyGuestPath_nid_no_patch(path, copy)) return SceKernelError(error);
    path = copy.c_str();
    if (copy.empty()) return SceErrorFromErrno(2);
    if (const int dot = RenameDotError_nid_no_patch(path)) return SceKernelError(dot == GuestEinval ? GuestEperm : dot);
    std::filesystem::path native;
    if (const int error = ResolvePathError_nid_no_patch(path, native, false, false, false)) return SceKernelError(error);
#ifdef _WIN32
    std::error_code unlinkPathError;
    const auto metadataUnlinkPath = NativeMetadataPath(native, unlinkPathError);
    const auto& unlinkNative = unlinkPathError ? native : metadataUnlinkPath;
#else
    const auto& unlinkNative = native;
#endif
    constexpr int GuestEperm = 1;
    std::error_code error;
    bool directory = std::filesystem::is_directory(std::filesystem::symlink_status(unlinkNative, error));
#ifdef _WIN32
    constexpr DWORD DirectoryLink = FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT;
    const DWORD linkAttributes = GetFileAttributesW(unlinkNative.c_str());
    if (linkAttributes != INVALID_FILE_ATTRIBUTES && (linkAttributes & DirectoryLink) == DirectoryLink) directory = true;
#endif
#ifdef _WIN32
    if (unlinkNative.has_filename() && unlinkNative.filename().native().find_first_of(L"*?<>\"") == std::wstring::npos) {
        WIN32_FIND_DATAW found{};
        if (const HANDLE find = FindFirstFileW(unlinkNative.c_str(), &found); find != INVALID_HANDLE_VALUE) {
            FindClose(find);
            constexpr DWORD DirectoryLink = FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY;
            if ((found.dwFileAttributes & DirectoryLink) == DirectoryLink && found.dwReserved0 == IO_REPARSE_TAG_SYMLINK) {
                if (!RemoveDirectoryW(unlinkNative.c_str())) return SceErrorFromErrno(GetLastError() == ERROR_ACCESS_DENIED ? 13 : 5);
                InvalidateLinkCache_nid_no_patch();
                RecordWrittenPath_nid_no_patch(native);
                return 0;
            }
        }
    }
#endif
    if (directory) {
#ifdef _WIN32
        const DWORD attributes = GetFileAttributesW(unlinkNative.c_str());
        if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
            std::string junctionTarget;
            if (File::WindowsSymbolicLink::ReadJunction(unlinkNative, junctionTarget, "unlink")) {
                if (RemoveDirectoryW(unlinkNative.c_str()) == 0) return SceErrorFromErrno(GuestEperm);
                InvalidateLinkCache_nid_no_patch();
                RecordWrittenPath_nid_no_patch(native);
                return 0;
            }
        }
#endif
        return SceErrorFromErrno(GuestEperm);
    }
    if (NativeUnlink(unlinkNative) != 0) {
#ifdef _WIN32
        if (NativeSymbolicLinkLoop(unlinkNative.parent_path())) return SCE_KERNEL_ERROR_ELOOP;
#endif
        return SceErrorFromErrno(errno == ENOENT ? NotFoundError_nid_no_patch(native) : errno);
    }
    InvalidateLinkCache_nid_no_patch();
    RecordWrittenPath_nid_no_patch(native);
    return 0;
}

int APS5_VABI sceKernelUnlink(const char* path) {
    return File::RunKernelFileCall([&] { return KernelUnlink(path); });
}

int APS5_VABI sceKernelFcntl(int d, int command, ...) {
    const auto type = File::FcntlArgumentOf(command);
    std::intptr_t argument = 0;
    if (type != File::FcntlArgument::None) {
#ifdef _WIN32
        __builtin_sysv_va_list arguments;
        __builtin_sysv_va_start(arguments, command);
        argument = type == File::FcntlArgument::Int ? __builtin_va_arg(arguments, int)
                                                    : reinterpret_cast<std::intptr_t>(__builtin_va_arg(arguments, void*));
        __builtin_sysv_va_end(arguments);
#else
        std::va_list arguments;
        va_start(arguments, command);
        argument = type == File::FcntlArgument::Int ? va_arg(arguments, int)
                                                    : reinterpret_cast<std::intptr_t>(va_arg(arguments, void*));
        va_end(arguments);
#endif
    }
    int result;
    if (GuestSockets::IsOpen(d)) {
        if (type == File::FcntlArgument::Int) result = fcntl_nid_postfix(d, command, static_cast<int>(argument));
        else if (type == File::FcntlArgument::Pointer) result = fcntl_nid_postfix(d, command, reinterpret_cast<void*>(argument));
        else result = fcntl_nid_postfix(d, command);
    } else {
        result = File::Fcntl(d, command, argument);
    }
    return result < 0 ? SceKernelError(*__error_nid_postfix()) : result;
}

}
