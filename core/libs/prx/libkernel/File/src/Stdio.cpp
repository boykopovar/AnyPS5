#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Pthread/include/Cancel.hpp"
#include "prx/libc/include/Api.hpp"
#include <algorithm>
#include <cstdint>
#include <cstddef>
#include <limits>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/FilesystemError.hpp"
#include "prx/libc/include/RenameDot.hpp"
#include "prx/libc/include/WindowsVerbatimPath.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libkernel/DirectMemory/DirectMemory.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "prx/libkernel/File/include/PipeTransfer.hpp"
#include "prx/libkernel/File/include/SharedMemory.hpp"
#include "prx/libkernel/File/include/FileFlags.hpp"
#include "prx/libkernel/File/include/NativeStat.hpp"
#include "prx/libkernel/File/include/KernelStatfs.hpp"
#include "prx/libkernel/File/include/DirectoryDescriptor.hpp"
#include "prx/libkernel/File/include/DescriptorControl.hpp"
#include "prx/libkernel/File/include/FileLock.hpp"
#include "prx/libkernel/File/include/RandomDevice.hpp"
#include "prx/libkernel/File/include/HostStreams.hpp"
#include "prx/libkernel/File/include/ArchivedFile.hpp"
#include "prx/libc/include/AppArchive.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/Equeue/Equeue.hpp"
#include "prx/libkernel/Equeue/include/VnodeSetattr.hpp"
#include "prx/libkernel/Semaphore/include/Ksem.hpp"
#include "prx/libkernel/Socket/include/SocketRuntime.hpp"
#include "prx/libkernel/Equeue/include/EdgeWatch.hpp"
#include "prx/libkernel/Socket/include/SocketPoll.hpp"
#include <atomic>
#include <cerrno>
#include <condition_variable>
#include <cstring>
#include <cstdarg>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
#ifdef __APPLE__
#include <mach/mach.h>
#include <mach/mach_vm.h>
#endif

static_assert(sizeof(KernelIovec) == sizeof(GuestSockets::Iovec));
static_assert(sizeof(KernelIovec) == sizeof(AppArchiveBuffer) && offsetof(KernelIovec, length) == offsetof(AppArchiveBuffer, Length));

static constexpr int KERNEL_IOV_MAX = 1024;

static constexpr std::uint32_t KERNEL_STATFS_VERSION = 0x20030518;
static constexpr std::uint64_t KERNEL_MNT_RDONLY = 0x1;
static constexpr std::uint64_t KERNEL_MNT_NOEXEC = 0x4;
static constexpr std::uint64_t KERNEL_MNT_NOSUID = 0x8;

#if defined(_WIN32) || defined(__APPLE__)
struct File::PositionedTransferState {
    std::mutex mutex;
    std::condition_variable changed;
    bool held = false;
};

File::PositionedTransferLock::~PositionedTransferLock() {
    if (owns && state) unlock();
}

void File::PositionedTransferLock::unlock() {
    if (!owns || !state) return;
    owns = false;
    {
        std::lock_guard lock(state->mutex);
        state->held = false;
    }
    state->changed.notify_all();
}

void File::PositionedTransferLock::lock() {
    std::unique_lock lock(state->mutex);
    state->changed.wait(lock, [this] { return !state->held; });
    state->held = true;
    owns = true;
}

std::mutex g_positionedTableLock;
std::unordered_map<int, std::shared_ptr<File::PositionedTransferState>> g_positionedLocks;
static std::shared_ptr<File::PositionedTransferState> PositionedMutex(int descriptor) {
    std::lock_guard table(g_positionedTableLock);
    auto& slot = g_positionedLocks[descriptor];
    if (!slot) slot = std::make_shared<File::PositionedTransferState>();
    return slot;
}
File::PositionedTransferLock File::LockPositionedTransfer(int descriptor) {
    for (;;) {
        const auto entry = PositionedMutex(descriptor);
        std::unique_lock lock(entry->mutex);
        if (entry->held && FileStreamCloseHookActive_nid_no_patch()) {
            lock.unlock();
            FileStreamCloseEventForTest_nid_no_patch(descriptor, 1);
            lock.lock();
        }
        entry->changed.wait(lock, [&] { return !entry->held; });
        if (PositionedMutex(descriptor) != entry) continue;
        entry->held = true;
        return PositionedTransferLock(entry);
    }
}
std::optional<File::PositionedTransferLock> File::IoPositionedTransfer(int descriptor) {
    if (!ThreadCancel::IoActive()) return LockPositionedTransfer(descriptor);
    for (;;) {
        const auto entry = PositionedMutex(descriptor);
        ThreadCancel::IoWait wait([](void* argument) noexcept {
            auto& entry = *static_cast<File::PositionedTransferState*>(argument);
            std::lock_guard lock(entry.mutex);
            entry.changed.notify_all();
        }, entry.get());
        std::unique_lock lock(entry->mutex);
        if (entry->held) FileStreamCloseEventForTest_nid_no_patch(descriptor, 1);
        entry->changed.wait(lock, [&] { return !entry->held || ThreadCancel::IoInterrupted(); });
        if (ThreadCancel::IoInterrupted()) {
            errno = EINTR;
            return std::nullopt;
        }
        if (PositionedMutex(descriptor) != entry) continue;
        entry->held = true;
        return PositionedTransferLock(entry);
    }
}
void File::SharePositionedTransfer(int from, int to) {
    std::lock_guard table(g_positionedTableLock);
    auto& source = g_positionedLocks[from];
    if (!source) source = std::make_shared<File::PositionedTransferState>();
    g_positionedLocks[to] = source;
}
#endif
#ifdef __APPLE__
std::optional<File::PositionedTransferLock> File::LockAppendingTransfer(int descriptor) {
    if (!File::Appends(descriptor)) return std::nullopt;
    return LockPositionedTransfer(descriptor);
}
#endif
#ifdef _WIN32
#include <windows.h>
#include "prx/libkernel/File/include/WindowsSymbolicLink.hpp"
#include <io.h>
#include <cstdio>
#include <fcntl.h>
#include <direct.h>
#include <sys/stat.h>
#include "prx/libkernel/File/include/WindowsFileTime.hpp"
#include "prx/libkernel/File/include/WindowsPermissions.hpp"
#include "prx/libc/include/CreationMask.hpp"
#include "prx/libc/include/PipeSize.hpp"
#include "prx/libc/include/WindowsDescriptor.hpp"
#include "prx/libc/include/WindowsHeldFile.hpp"
extern "C" _invalid_parameter_handler _set_thread_local_invalid_parameter_handler(_invalid_parameter_handler);
static void IgnoreDescriptorParameter(const wchar_t*, const wchar_t*, const wchar_t*, unsigned int, std::uintptr_t) {}
template <typename TCall> static auto WithoutParameterHandler(TCall call) {
    const auto previous = _set_thread_local_invalid_parameter_handler(IgnoreDescriptorParameter);
    const auto result = call();
    _set_thread_local_invalid_parameter_handler(previous);
    return result;
}
static int NativeRmdir(const std::filesystem::path& path) {
    std::error_code error;
    const auto verbatim = NativeVerbatimPath_nid_no_patch(path, error, WindowsMaxDirectoryPathLength);
    const auto& target = error ? path : verbatim;
    if (::RemoveDirectoryW(target.c_str())) return 0;
    errno = WindowsOpenError_nid_no_patch(GetLastError());
    return -1;
}
static bool IsDirectoryEmpty(const std::filesystem::path& path) {
    if (path.empty()) return true;
    const auto search = (path.native().back() == L'\\' || path.native().back() == L'/') ? (path.native() + L"*") : (path.native() + L"\\*");
    WIN32_FIND_DATAW data{};
    const HANDLE handle = ::FindFirstFileW(search.c_str(), &data);
    if (handle == INVALID_HANDLE_VALUE) return true;
    bool empty = true;
    do {
        const auto* name = data.cFileName;
        if (name[0] == L'.' && (name[1] == L'\0' || (name[1] == L'.' && name[2] == L'\0'))) continue;
        empty = false;
        break;
    } while (::FindNextFileW(handle, &data));
    ::FindClose(handle);
    return empty;
}
static DWORD RemoveEmptyDirectory(const std::filesystem::path& path) {
    std::error_code pathError;
    const auto verbatim = NativeVerbatimPath_nid_no_patch(path, pathError, WindowsMaxDirectoryPathLength);
    const auto& target = pathError ? path : verbatim;
    const DWORD attributes = ::GetFileAttributesW(target.c_str());
    const bool unlocked = attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_READONLY) &&
        ::SetFileAttributesW(target.c_str(), attributes & ~FILE_ATTRIBUTE_READONLY);
    const auto remove = [&]() -> DWORD { return ::RemoveDirectoryW(target.c_str()) != 0 ? ERROR_SUCCESS : ::GetLastError(); };
    const DWORD error = File::RetryWhileHeld(remove, [&](DWORD result) {
        return result == ERROR_SHARING_VIOLATION || result == ERROR_ACCESS_DENIED || (result == ERROR_DIR_NOT_EMPTY && IsDirectoryEmpty(target));
    });
    if (error == ERROR_SUCCESS || error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) return error;
    std::error_code ignored;
    if (error != ERROR_DIR_NOT_EMPTY && std::filesystem::remove(target, ignored)) return ERROR_SUCCESS;
    if (unlocked) ::SetFileAttributesW(target.c_str(), attributes);
    return error;
}
static int StoreCreatedDirectoryMode(const std::filesystem::path& target, std::uint16_t mode) {
    const auto permissions = static_cast<std::uint16_t>((mode & 0777) & ~File::GetCreationMask_nid_no_patch());
    const DWORD error = File::WindowsPermissions::Store(target, permissions);
    if (error == ERROR_SUCCESS) return 0;
    ::RemoveDirectoryW(target.c_str());
    return WindowsOpenError_nid_no_patch(error);
}
static int NativeMkdir(const std::filesystem::path& path, std::uint16_t mode) {
    std::error_code error;
    const auto verbatim = NativeVerbatimPath_nid_no_patch(path, error, WindowsMaxDirectoryPathLength);
    const auto& target = error ? path : verbatim;
    if (!::CreateDirectoryW(target.c_str(), nullptr)) {
        errno = WindowsOpenError_nid_no_patch(GetLastError());
        return -1;
    }
    if (const int failure = StoreCreatedDirectoryMode(target, mode)) {
        errno = failure;
        return -1;
    }
    return 0;
}
static std::optional<std::filesystem::path> HandlePath(HANDLE handle) {
    std::wstring path(MAX_PATH, L'\0');
    auto length = ::GetFinalPathNameByHandleW(handle, path.data(), static_cast<DWORD>(path.size()), FILE_NAME_NORMALIZED);
    if (length >= path.size()) {
        path.resize(length);
        length = ::GetFinalPathNameByHandleW(handle, path.data(), length, FILE_NAME_NORMALIZED);
    }
    if (length == 0) {
        errno = WindowsOpenError_nid_no_patch(GetLastError());
        return std::nullopt;
    }
    if (length >= path.size()) {
        errno = EINVAL;
        return std::nullopt;
    }
    path.resize(length);
    if (path.starts_with(LR"(\\?\UNC\)")) path.replace(0, 8, LR"(\\)");
    else if (path.starts_with(LR"(\\?\)") && path.size() > 6 && path[5] == L':' && path[6] == L'\\') path.erase(0, 4);
    return path;
}
std::optional<std::filesystem::path> File::WindowsDescriptorPath_nid_no_patch(int descriptor) {
    const auto handle = WindowsDescriptorHandle_nid_no_patch(descriptor);
    if (handle == INVALID_HANDLE_VALUE) {
        errno = EBADF;
        return std::nullopt;
    }
    return HandlePath(handle);
}
static int ChangeWindowsMode(const std::filesystem::path& target, int mode) {
    if (::_wchmod(target.wstring().c_str(), mode) != 0) return -1;
    const DWORD error = File::WindowsPermissions::Store(target, static_cast<std::uint16_t>(mode & 07777));
    if (error == ERROR_SUCCESS) return 0;
    errno = WindowsOpenError_nid_no_patch(error);
    return -1;
}
static int NativeChmod(const std::filesystem::path& path, int mode) {
    std::error_code pathError;
    const auto verbatim = NativeVerbatimPath_nid_no_patch(path, pathError);
    const auto& checkPath = pathError ? path : verbatim;
    const DWORD attributes = GetFileAttributesW(checkPath.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0) {
        RecordWrittenPath_nid_no_patch(path);
        return ChangeWindowsMode(checkPath, mode);
    }
    const HANDLE handle = CreateFileW(checkPath.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        errno = WindowsOpenError_nid_no_patch(GetLastError());
        return -1;
    }
    const auto target = HandlePath(handle);
    CloseHandle(handle);
    if (!target) return -1;
    RecordWrittenPath_nid_no_patch(*target);
    const auto verbatimTarget = NativeVerbatimPath_nid_no_patch(*target, pathError);
    const auto& finalTarget = pathError ? *target : verbatimTarget;
    return ChangeWindowsMode(finalTarget, mode);
}
static DWORD SetReadOnlyAttribute(HANDLE handle, bool readOnly) {
    FILE_BASIC_INFO basic{};
    if (!GetFileInformationByHandleEx(handle, FileBasicInfo, &basic, sizeof(basic))) return GetLastError();
    DWORD attributes = readOnly ? basic.FileAttributes | FILE_ATTRIBUTE_READONLY : basic.FileAttributes & ~FILE_ATTRIBUTE_READONLY;
    if (attributes == basic.FileAttributes) return ERROR_SUCCESS;
    FILE_BASIC_INFO change{};
    change.FileAttributes = attributes == 0 ? FILE_ATTRIBUTE_NORMAL : attributes;
    const HANDLE writer = File::WindowsPermissions::Reopen(handle, FILE_WRITE_ATTRIBUTES);
    if (writer == INVALID_HANDLE_VALUE) return GetLastError();
    const bool changed = SetFileInformationByHandle(writer, FileBasicInfo, &change, sizeof(change));
    const DWORD error = changed ? ERROR_SUCCESS : GetLastError();
    CloseHandle(writer);
    return error;
}
static int NativeFchmod(int descriptor, int mode) {
    const auto handle = WindowsDescriptorHandle_nid_no_patch(descriptor);
    if (handle == INVALID_HANDLE_VALUE) {
        errno = EBADF;
        return -1;
    }
    DWORD error = SetReadOnlyAttribute(handle, (mode & _S_IWRITE) == 0);
    if (error == ERROR_SUCCESS) error = File::WindowsPermissions::Store(handle, static_cast<std::uint16_t>(mode & 07777));
    if (error != ERROR_SUCCESS) {
        errno = WindowsOpenError_nid_no_patch(error);
        return -1;
    }
    if (const auto path = HandlePath(handle)) RecordWrittenPath_nid_no_patch(*path);
    return 0;
}
static bool PrepareSparseExtension(HANDLE handle, std::int64_t length) {
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(handle, &size)) return true;
    if (length <= size.QuadPart) return true;
    DWORD flags = 0;
    if (!GetVolumeInformationByHandleW(handle, nullptr, 0, nullptr, nullptr, &flags, nullptr, 0)) return true;
    if ((flags & FILE_SUPPORTS_SPARSE_FILES) == 0) return true;
    DWORD returned = 0;
    return DeviceIoControl(handle, FSCTL_SET_SPARSE, nullptr, 0, nullptr, 0, &returned, nullptr);
}
static int TruncateThroughWriter(HANDLE handle, std::int64_t length) {
    const auto writer = ReOpenFile(handle, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, 0);
    if (writer == INVALID_HANDLE_VALUE) return WindowsOpenError_nid_no_patch(GetLastError());
    FILE_END_OF_FILE_INFO end{};
    end.EndOfFile.QuadPart = length;
    const bool truncated = PrepareSparseExtension(writer, length) && SetFileInformationByHandle(writer, FileEndOfFileInfo, &end, sizeof(end));
    const DWORD error = GetLastError();
    CloseHandle(writer);
    return truncated ? 0 : WindowsOpenError_nid_no_patch(error);
}
static int NativeFtruncate(int descriptor, std::int64_t length) {
    const int result = File::TruncateSharedMemory_nid_no_patch(descriptor, length);
    if (result != -2) return result;
    if (File::IsDirectoryDescriptor(descriptor)) return EINVAL;
    const auto positioned = File::LockPositionedTransfer(descriptor);
    const auto handle = reinterpret_cast<HANDLE>(WithoutParameterHandler([descriptor] { return ::_get_osfhandle(descriptor); }));
    if (handle == INVALID_HANDLE_VALUE) return EBADF;
    if (::GetFileType(handle) != FILE_TYPE_DISK) return EINVAL;
    if (WindowsHandleOnlyAppends_nid_no_patch(WindowsHandleAccess_nid_no_patch(handle, descriptor, "ftruncate"))) return TruncateThroughWriter(handle, length);
    FILE_END_OF_FILE_INFO end{};
    end.EndOfFile.QuadPart = length;
    if (PrepareSparseExtension(handle, length) && ::SetFileInformationByHandle(handle, FileEndOfFileInfo, &end, sizeof(end))) return 0;
    switch (::GetLastError()) {
        case ERROR_ACCESS_DENIED: return EACCES;
        case ERROR_DISK_FULL:
        case ERROR_HANDLE_DISK_FULL: return ENOSPC;
        case ERROR_FILE_TOO_LARGE:
        case ERROR_INVALID_PARAMETER: return EFBIG;
        default: return EINVAL;
    }
}
static int NativeTruncate(const std::filesystem::path& path, std::int64_t length) {
    std::error_code error;
    const auto verbatim = NativeVerbatimPath_nid_no_patch(path, error);
    const auto& target = error ? path : verbatim;
    const int descriptor = File::RetryWhileHeld([&] { return ::_wopen(target.c_str(), _O_WRONLY | _O_BINARY); },
        [](int opened) { return opened < 0 && ::GetLastError() == ERROR_SHARING_VIOLATION; });
    if (descriptor < 0) return errno;
    const int err = NativeFtruncate(descriptor, length);
    ::_close(descriptor);
    return err;
}
int File::TruncateOpenedFile(int descriptor) {
    const auto handle = reinterpret_cast<HANDLE>(WithoutParameterHandler([descriptor] { return ::_get_osfhandle(descriptor); }));
    return handle == INVALID_HANDLE_VALUE ? EBADF : TruncateThroughWriter(handle, 0);
}
static int SetTimes(HANDLE handle, const KernelTimeval* times) {
    FILETIME access{}, modified{};
    if (times == nullptr) {
        GetSystemTimePreciseAsFileTime(&access);
        modified = access;
    } else if (!File::WindowsFileTime::Encode(times[0], access) || !File::WindowsFileTime::Encode(times[1], modified)) {
        const FILETIME unchanged{0xFFFFFFFF, 0xFFFFFFFF};
        SetFileTime(handle, nullptr, &unchanged, &unchanged);
        errno = EINVAL;
        return -1;
    }
    FILETIME creation{};
    if (!GetFileTime(handle, &creation, nullptr, nullptr)) return File::WindowsFileTime::Failure(GetLastError());
    const auto birth = CompareFileTime(&modified, &creation) < 0 ? &modified : nullptr;
    return SetFileTime(handle, birth, &access, &modified) ? 0 : File::WindowsFileTime::Failure(GetLastError());
}
static int NativeUtimes(const std::filesystem::path& path, const KernelTimeval* times, bool followLink = true) {
    std::error_code error;
    const auto verbatim = NativeVerbatimPath_nid_no_patch(path, error);
    const auto& target = error ? path : verbatim;
    const auto handle = CreateFileW(target.c_str(), FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | (followLink ? 0 : FILE_FLAG_OPEN_REPARSE_POINT), nullptr);
    if (handle == INVALID_HANDLE_VALUE) return File::WindowsFileTime::Failure(GetLastError());
    const int result = SetTimes(handle, times);
    CloseHandle(handle);
    if (result == 0) RecordWrittenPath_nid_no_patch(path);
    return result;
}
static int NativeFutimes(int descriptor, const KernelTimeval* times) {
    if (const auto directory = File::DirectoryDescriptorPath(descriptor)) return NativeUtimes(*directory, times);

    const auto original = WindowsDescriptorHandle_nid_no_patch(descriptor);
    if (original == INVALID_HANDLE_VALUE) { errno = EBADF; return -1; }
    if (GetFileType(original) != FILE_TYPE_DISK) { errno = EINVAL; return -1; }
    const auto handle = ReOpenFile(original, FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, 0);
    if (handle == INVALID_HANDLE_VALUE) return File::WindowsFileTime::Failure(GetLastError());
    const int result = SetTimes(handle, times);
    CloseHandle(handle);
    if (result == 0) {
        if (const auto path = File::WindowsDescriptorPath_nid_no_patch(descriptor)) RecordWrittenPath_nid_no_patch(*path);
    }
    return result;
}
static int NativeSync(int descriptor) {
    constexpr DWORD share = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
    HANDLE handle = INVALID_HANDLE_VALUE;
    if (const auto directory = File::DirectoryDescriptorPath(descriptor)) {
        handle = CreateFileW(directory->c_str(), GENERIC_WRITE, share, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    } else {
        const int previous = errno;
        const auto pipe = reinterpret_cast<HANDLE>(WithoutParameterHandler([descriptor] { return ::_get_osfhandle(descriptor); }));
        if (pipe == INVALID_HANDLE_VALUE) { errno = EBADF; return -1; }
        if (GetFileType(pipe) == FILE_TYPE_PIPE) { errno = EINVAL; return -1; }
        if (::_commit(descriptor) == 0) return 0;
        const auto original = reinterpret_cast<HANDLE>(::_get_osfhandle(descriptor));
        if (original == INVALID_HANDLE_VALUE || GetFileType(original) != FILE_TYPE_DISK) { errno = EBADF; return -1; }
        handle = ReOpenFile(original, GENERIC_WRITE, share, 0);
        errno = previous;
    }
    if (handle == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_ACCESS_DENIED ? 0 : File::WindowsFileTime::Failure(GetLastError());
    const int result = FlushFileBuffers(handle) ? 0 : File::WindowsFileTime::Failure(GetLastError());
    CloseHandle(handle);
    return result;
}
static int NativeFlock(int descriptor, int operation) {
    return File::Flock(descriptor, operation);
}
bool File::LimitSharedMemoryWrite_nid_no_patch(int descriptor, std::size_t& size, std::int64_t offset) {
    if (offset < 0) { errno = EINVAL; return false; }
    const auto length = WithoutParameterHandler([descriptor] { return ::_filelengthi64(descriptor); });
    if (length < 0) return false;
    size = offset >= length ? 0 : static_cast<std::size_t>(std::min<std::uint64_t>(size, static_cast<std::uint64_t>(length - offset)));
    return true;
}

static int NativeWriteErrno(DWORD error) {
    if (GuestArena::HostRefusedBuffer(error)) return EFAULT;
    switch (error) {
        case ERROR_ACCESS_DENIED: return EBADF;
        case ERROR_DISK_FULL:
        case ERROR_HANDLE_DISK_FULL: return ENOSPC;
        case ERROR_FILE_TOO_LARGE:
        case ERROR_INVALID_PARAMETER: return EFBIG;
        default: return EIO;
    }
}

static std::int64_t NativePositionedTransfer(int descriptor, void* buf, std::size_t nbytes, std::int64_t offset, bool write) {
    if (write) {
        if (File::HasFixedSizeWrites(descriptor)) {
            if (!File::LimitSharedMemoryWrite_nid_no_patch(descriptor, nbytes, offset)) return -1;
            if (nbytes == 0) return 0;
        }
        const auto result = File::PwriteSharedMemory_nid_no_patch(descriptor, buf, nbytes, offset);
        if (result != -2) return result;
    }
    const auto handle = reinterpret_cast<HANDLE>(WithoutParameterHandler([descriptor] { return ::_get_osfhandle(descriptor); }));
    if (handle == INVALID_HANDLE_VALUE) {
        errno = EBADF;
        return -1;
    }
    if (File::IsDirectoryDescriptor(descriptor)) {
        errno = write ? EBADF : EISDIR;
        return -1;
    }
    if (File::IsNullDevice(descriptor)) return write ? static_cast<std::int64_t>(nbytes) : 0;
    LARGE_INTEGER position{};
    if (::GetFileType(handle) != FILE_TYPE_DISK || !::SetFilePointerEx(handle, LARGE_INTEGER{}, &position, FILE_CURRENT)) {
        errno = ESPIPE;
        return -1;
    }
    const bool appends = write && File::Appends(descriptor);
    std::size_t done = 0;
    DWORD error = ERROR_SUCCESS;
    do {
        const auto part = File::TransferPartBytes(nbytes, done);
        const auto at = appends ? ~std::uint64_t{} : static_cast<std::uint64_t>(offset) + done;
        OVERLAPPED overlapped{};
        overlapped.Offset = static_cast<DWORD>(at);
        overlapped.OffsetHigh = static_cast<DWORD>(at >> 32u);
        DWORD moved = 0;
        auto* const data = static_cast<char*>(buf) + done;
        GuestArena::RetryWhileReplaced([&] {
            const BOOL succeeded = write ? ::WriteFile(handle, data, static_cast<DWORD>(part), &moved, &overlapped)
                                         : ThreadCancel::Native([&] { return ::ReadFile(handle, data, static_cast<DWORD>(part), &moved, &overlapped) ? 0 : -1; }) == 0;
            error = succeeded ? ERROR_SUCCESS : ::GetLastError();
            return GuestArena::HostRefusedBuffer(error);
        });
        if (error != ERROR_SUCCESS) break;
        done += moved;
        if (moved < part) break;
    } while (done < nbytes);
    if (!::SetFilePointerEx(handle, position, nullptr, FILE_BEGIN)) {
        throw std::runtime_error("NativePositioned: cannot restore the file offset");
    }
    if (error != ERROR_SUCCESS && done == 0) {
        const bool pastLimit = error == ERROR_INVALID_PARAMETER && nbytes > static_cast<std::size_t>(std::numeric_limits<std::int64_t>::max() - offset);
        if (!write && (error == ERROR_HANDLE_EOF || pastLimit)) return 0;
        errno = write ? NativeWriteErrno(error) : ThreadCancel::IoInterrupted() ? EINTR : GuestArena::HostRefusedBuffer(error) ? EFAULT : error == ERROR_ACCESS_DENIED ? EBADF : EIO;
        return -1;
    }
    return static_cast<std::int64_t>(done);
}
std::int64_t NativePositioned_nid_no_patch(int descriptor, void* buf, std::size_t nbytes, std::int64_t offset, bool write) {
    const auto positioned = File::IoPositionedTransfer(descriptor);
    if (!positioned) return -1;
    if (write) FileStreamCloseEventForTest_nid_no_patch(descriptor, 0);
    return NativePositionedTransfer(descriptor, buf, nbytes, offset, write);
}
bool File::IsDiskHandle(void* handle) {
    return ::GetFileType(handle) == FILE_TYPE_DISK;
}
bool File::RefusesConsoleSource(int descriptor, void* handle, const void* buf, std::size_t nbytes) {
    if ((descriptor > 2 && IsDiskHandle(handle)) || nbytes == 0 || File::IsNullDevice(descriptor) || ReadableForHostTransfer_nid_no_patch(buf, nbytes)) return false;
    errno = EFAULT;
    return true;
}
std::int64_t File::WriteAtEnd(int descriptor, const void* buf, std::size_t nbytes) {
    const auto handle = reinterpret_cast<HANDLE>(WithoutParameterHandler([descriptor] { return ::_get_osfhandle(descriptor); }));
    if (handle == INVALID_HANDLE_VALUE) {
        errno = EBADF;
        return -1;
    }
    if (::GetFileType(handle) != FILE_TYPE_DISK) return -2;
    std::size_t done = 0;
    do {
        const auto part = File::TransferPartBytes(nbytes, done);
        OVERLAPPED end{};
        end.Offset = 0xFFFFFFFF;
        end.OffsetHigh = 0xFFFFFFFF;
        DWORD moved = 0;
        DWORD error = ERROR_SUCCESS;
        GuestArena::RetryWhileReplaced([&] {
            error = ::WriteFile(handle, static_cast<const char*>(buf) + done, static_cast<DWORD>(part), &moved, &end) ? ERROR_SUCCESS : ::GetLastError();
            return GuestArena::HostRefusedBuffer(error);
        });
        if (error != ERROR_SUCCESS) {
            if (done != 0) break;
            errno = NativeWriteErrno(error);
            return -1;
        }
        done += moved;
        if (moved < part) break;
    } while (done < nbytes);
    return static_cast<std::int64_t>(done);
}
static std::int64_t NativeTransferBuffer(int descriptor, void* buf, std::size_t nbytes, bool write, File::OpenPipe& pipe) {
    if (nbytes > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        throw std::runtime_error("NativeTransfer: nbytes exceeds platform limit");
    }
    if (pipe) return write ? pipe.Write(buf, nbytes) : pipe.Read(buf, nbytes);
    if (write) {
        if (File::HasFixedSizeWrites(descriptor)) {
            const auto position = WithoutParameterHandler([descriptor] { return ::_lseeki64(descriptor, 0, SEEK_CUR); });
            if (position < 0 || !File::LimitSharedMemoryWrite_nid_no_patch(descriptor, nbytes, position)) return -1;
            if (nbytes == 0) return 0;
        }
        const auto result = File::WriteSharedMemory_nid_no_patch(descriptor, buf, nbytes);
        if (result != -2) return result;
        if (File::Appends(descriptor)) {
            const auto appended = File::WriteAtEnd(descriptor, buf, nbytes);
            if (appended != -2) return appended;
        }
    }
    const auto handle = WindowsDescriptorHandle_nid_no_patch(descriptor);
    if (handle == INVALID_HANDLE_VALUE) {
        errno = EBADF;
        return -1;
    }
    if (!write) {
        EdgeWatch::PipeRead read(handle);
        const int result = File::TransferDescriptor(handle, [&] {
            return ThreadCancel::Native([&] { return ::_read(descriptor, buf, static_cast<unsigned int>(nbytes)); });
        });
        if (result < 0 && _doserrno == ERROR_OPERATION_ABORTED) errno = EINTR;
        read.Took(result);
        return result;
    }
    if (File::RefusesConsoleSource(descriptor, handle, buf, nbytes)) return -1;
    const int result = File::TransferDescriptor(handle, [&] { return ::_write(descriptor, buf, static_cast<unsigned int>(nbytes)); });
    if (result < 0 && (_doserrno == ERROR_NO_DATA || _doserrno == ERROR_BROKEN_PIPE) && ::GetFileType(reinterpret_cast<HANDLE>(::_get_osfhandle(descriptor))) == FILE_TYPE_PIPE) {
        errno = EPIPE;
        File::NoteBrokenPipeWrite();
    }
    return result;
}
static std::int64_t NativeTransfer(int descriptor, void* buf, std::size_t nbytes, bool write) {
    if (write) {
        auto positioned = File::LockPositionedTransfer(descriptor);
        File::OpenPipe pipe(descriptor, positioned);
        return NativeTransferBuffer(descriptor, buf, nbytes, write, pipe);
    }
    auto positioned = File::IoPositionedTransfer(descriptor);
    if (!positioned) return -1;
    File::OpenPipe pipe(descriptor, *positioned);
    return NativeTransferBuffer(descriptor, buf, nbytes, write, pipe);
}
static bool NativeIsDisk(int descriptor) {
    const auto handle = WindowsDescriptorHandle_nid_no_patch(descriptor);
    return handle != INVALID_HANDLE_VALUE && ::GetFileType(handle) == FILE_TYPE_DISK;
}
static bool NativePipeHasData(int descriptor) {
    const auto handle = reinterpret_cast<HANDLE>(::_get_osfhandle(descriptor));
    DWORD available = 0;
    return handle != INVALID_HANDLE_VALUE && ::GetFileType(handle) == FILE_TYPE_PIPE
        && ::PeekNamedPipe(handle, nullptr, 0, nullptr, &available, nullptr) && available != 0;
}
static std::int64_t NativePread(int descriptor, void* buf, std::size_t nbytes, std::int64_t offset) {
    return NativePositioned_nid_no_patch(descriptor, buf, nbytes, offset, false);
}
static std::int64_t NativePwrite(int descriptor, const void* buf, std::size_t nbytes, std::int64_t offset) {
    const auto positioned = File::LockPositionedTransfer(descriptor);
    const File::WriteSync sync(descriptor);
    return NativePositionedTransfer(descriptor, const_cast<void*>(buf), nbytes, offset, true);
}
#else
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/file.h>
#include <sys/time.h>
#include <dirent.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#ifdef __APPLE__
extern "C" ssize_t __getdirentries64(int fd, void* buffer, size_t bytes, off_t* base);
#endif
static int NativeRmdir(const std::filesystem::path& path) {
    return ::rmdir(path.c_str());
}
static int NativeMkdir(const std::filesystem::path& path, std::uint16_t mode) {
    return ::mkdir(path.c_str(), static_cast<mode_t>(mode));
}
static int NativeChmod(const std::filesystem::path& path, int mode) {
    return ::chmod(path.c_str(), static_cast<mode_t>(mode));
}
static int NativeFchmod(int descriptor, int mode) {
    return ::fchmod(descriptor, static_cast<mode_t>(mode));
}
static int NativeFtruncate(int descriptor, std::int64_t length) {
    const int result = File::TruncateSharedMemory_nid_no_patch(descriptor, length);
    return result == -2 ? ::ftruncate(descriptor, static_cast<off_t>(length)) : result;
}
static int NativeTruncate(const std::filesystem::path& path, std::int64_t length) {
    return ::truncate(path.c_str(), static_cast<off_t>(length)) == 0 ? 0 : errno;
}
int File::TruncateOpenedFile(int descriptor) {
#ifdef __APPLE__
    char path[PATH_MAX];
    return ::fcntl(descriptor, F_GETPATH, path) == 0 ? NativeTruncate(path, 0) : errno;
#else
    return NativeTruncate("/proc/self/fd/" + std::to_string(descriptor), 0);
#endif
}
static int NativeUtimes(const std::filesystem::path& path, const KernelTimeval* times, bool followLink = true) {
    if (times == nullptr) return followLink ? ::utimes(path.c_str(), nullptr) : ::lutimes(path.c_str(), nullptr);
    struct timeval values[2]{{static_cast<time_t>(times[0].tv_sec), static_cast<suseconds_t>(times[0].tv_usec)},
        {static_cast<time_t>(times[1].tv_sec), static_cast<suseconds_t>(times[1].tv_usec)}};
    return followLink ? ::utimes(path.c_str(), values) : ::lutimes(path.c_str(), values);
}
static int NativeFutimes(int descriptor, const KernelTimeval* times) {
    if (times == nullptr) return ::futimes(descriptor, nullptr);
    struct timeval values[2]{{static_cast<time_t>(times[0].tv_sec), static_cast<suseconds_t>(times[0].tv_usec)},
        {static_cast<time_t>(times[1].tv_sec), static_cast<suseconds_t>(times[1].tv_usec)}};
    return ::futimes(descriptor, values);
}
static int NativeFlock(int descriptor, int operation) {
    return ::flock(descriptor, operation);
}
std::int64_t File::TransferInParts(int descriptor, const iovec* iov, int iovcnt, const std::int64_t* offset, bool write) {
    constexpr std::uint64_t singleCallBytes = 0x7ffff000;
    constexpr std::size_t partBytes = std::size_t{1} << 30;
    constexpr auto maxBytes = static_cast<std::uint64_t>(std::numeric_limits<ssize_t>::max());
    std::uint64_t total = 0;
    for (int i = 0; i < iovcnt; ++i) {
        if (iov[i].iov_len > maxBytes - total) return -2;
        total += iov[i].iov_len;
    }
    if (total <= singleCallBytes) return -2;
    if (offset != nullptr && (*offset < 0 || total > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max() - *offset))) return -2;
    struct stat status{};
    const auto statResult = write ? ::fstat(descriptor, &status)
                                  : ThreadCancel::Native([&] { return ::fstat(descriptor, &status); });
    if (statResult != 0 || !S_ISREG(status.st_mode)) return -2;
    std::vector<iovec> part;
    std::int64_t done = 0;
    int index = 0;
    std::size_t skip = 0;
    while (static_cast<std::uint64_t>(done) < total) {
        part.clear();
        std::size_t bytes = 0;
        while (index < iovcnt && bytes < partBytes) {
            const auto take = std::min(iov[index].iov_len - skip, partBytes - bytes);
            part.push_back({static_cast<char*>(iov[index].iov_base) + skip, take});
            bytes += take;
            skip += take;
            if (skip == iov[index].iov_len) {
                ++index;
                skip = 0;
            }
        }
        const auto count = static_cast<int>(part.size());
        const auto at = static_cast<off_t>(offset != nullptr ? *offset + done : 0);
        const auto moved = write ? (offset == nullptr ? ::writev(descriptor, part.data(), count)
                                                       : ::pwritev(descriptor, part.data(), count, at))
                                 : ThreadCancel::Native([&] {
                                       return offset == nullptr ? ::readv(descriptor, part.data(), count)
                                                                : ::preadv(descriptor, part.data(), count, at);
                                   });
        if (moved < 0) return done != 0 ? done : -1;
        done += moved;
        if (static_cast<std::size_t>(moved) < bytes) break;
    }
    return done;
}
static std::int64_t NativePread(int descriptor, void* buf, std::size_t nbytes, std::int64_t offset) {
    const iovec whole{buf, nbytes};
    const auto parts = File::TransferInParts(descriptor, &whole, 1, &offset, false);
    return parts == -2 ? ThreadCancel::Native([&] { return ::pread(descriptor, buf, nbytes, static_cast<off_t>(offset)); }) : parts;
}
#ifdef __APPLE__
std::int64_t File::WritevAtEnd(int descriptor, const iovec* iov, int iovcnt) {
    struct stat status{};
    if (!File::Appends(descriptor) || ::fstat(descriptor, &status) != 0 || !S_ISREG(status.st_mode)) return -2;
    const auto positioned = LockPositionedTransfer(descriptor);
    const off_t position = ::lseek(descriptor, 0, SEEK_CUR);
    if (position < 0) return -1;
    const auto result = static_cast<std::int64_t>(::writev(descriptor, iov, iovcnt));
    const int error = errno;
    if (::lseek(descriptor, position, SEEK_SET) < 0) throw std::runtime_error("WritevAtEnd: cannot restore the file offset");
    errno = error;
    return result;
}
#endif
static std::int64_t NativePwrite(int descriptor, const void* buf, std::size_t nbytes, std::int64_t offset) {
    const File::WriteSync sync(descriptor);
    const auto result = File::PwriteSharedMemory_nid_no_patch(descriptor, buf, nbytes, offset);
    if (result != -2) return result;
    const iovec whole{const_cast<void*>(buf), nbytes};
#ifdef __APPLE__
    if (const auto appended = File::WritevAtEnd(descriptor, &whole, 1); appended != -2) return appended;
#endif
    const auto parts = File::TransferInParts(descriptor, &whole, 1, &offset, true);
    return parts == -2 ? static_cast<std::int64_t>(::pwrite(descriptor, buf, nbytes, static_cast<off_t>(offset))) : parts;
}
static_assert(sizeof(KernelIovec) == sizeof(struct iovec));
static_assert(offsetof(KernelIovec, base) == offsetof(struct iovec, iov_base));
static_assert(offsetof(KernelIovec, length) == offsetof(struct iovec, iov_len));
static const struct iovec* NativeIovecs(const KernelIovec* iov) {
    return reinterpret_cast<const struct iovec*>(iov);
}
#endif

static constexpr int GUEST_EPERM = 1;
static constexpr int GUEST_ENOENT = 2;
static constexpr int GUEST_EIO = 5;
static constexpr int GUEST_EBADF = 9;
static constexpr int GUEST_EFAULT = 14;
static constexpr int GUEST_EEXIST = 17;
static constexpr int GUEST_EINVAL = 22;
static constexpr int GUEST_ESPIPE = 29;
static constexpr int GUEST_ENAMETOOLONG = 63;
static constexpr int GUEST_ENOTDIR = 20;
static constexpr int GUEST_EISDIR = 21;
static constexpr int GUEST_EWOULDBLOCK = 35;
static constexpr int GUEST_EOPNOTSUPP = 45;
static constexpr int GUEST_EINTR = 4;
static constexpr int GUEST_ENOTEMPTY = 66;
static constexpr int GUEST_EDEADLK = 11;
static constexpr int GUEST_ELOOP = 62;
static constexpr int GUEST_EDQUOT = 69;
static constexpr int GUEST_EOVERFLOW = 84;

static int SceErrorFromErrno(int error);

static std::int64_t PositionedGuestSocketError(int descriptor) {
    return GuestSockets::IsOpen(descriptor) ? SceErrorFromErrno(GUEST_ESPIPE) : 0;
}

static bool FailPosixPositionedGuestSocket(int descriptor) {
    if (!GuestSockets::IsOpen(descriptor)) return false;
    errno = GUEST_ESPIPE;
    return true;
}

static bool IsPipeDescriptor(int descriptor) {
#ifdef _WIN32
    if (GuestSockets::IsOpen(descriptor)) return false;
    const auto handle = reinterpret_cast<HANDLE>(WithoutParameterHandler([descriptor] { return ::_get_osfhandle(descriptor); }));
    return handle != INVALID_HANDLE_VALUE && ::GetFileType(handle) == FILE_TYPE_PIPE;
#else
    struct stat status;
    return ::fstat(descriptor, &status) == 0 && S_ISFIFO(status.st_mode);
#endif
}

static bool IsSeekableDescriptor(int descriptor) {
    if (GuestSockets::IsOpen(descriptor)) return false;
    return File::IsVnode(descriptor) || File::IsCharacterDevice(descriptor) || File::IsRandomDevice(descriptor);
}

static int PositionedArgumentError(int descriptor, bool write, bool nullBuffer, std::int64_t offset) {
    if (IsKqueueDescriptor_nid_no_patch(descriptor) || IsKsemDescriptor(descriptor)) return GUEST_ESPIPE;
    if (!nullBuffer && offset >= 0) return 0;
    if (!GuestSockets::IsOpen(descriptor) && !DescriptorIsOpen_nid_no_patch(descriptor)) return GUEST_EBADF;
    if (!IsSeekableDescriptor(descriptor)) return GUEST_ESPIPE;
    if (!File::GrantsAccess(descriptor, write)) return GUEST_EBADF;
    if (offset < 0 && !File::IsRandomDevice(descriptor)) return GUEST_EINVAL;
    return nullBuffer ? GUEST_EFAULT : 0;
}

static int TransferArgumentError(int descriptor, bool nullBuffer) {
    if (!nullBuffer || IsKqueueDescriptor_nid_no_patch(descriptor) || IsKsemDescriptor(descriptor)) return 0;
    return (GuestSockets::IsOpen(descriptor) || DescriptorIsOpen_nid_no_patch(descriptor)) ? GUEST_EFAULT : GUEST_EBADF;
}

static int SceErrorFromErrno(int error) {
    int guest = error > 0 && error <= 34 ? error : error == GUEST_ENOTEMPTY ? error : GUEST_EIO;
    if (error == EAGAIN) guest = GUEST_EWOULDBLOCK;
#ifdef EDEADLK
    else if (error == EDEADLK) guest = GUEST_EDEADLK;
#endif
    else if (error == ENAMETOOLONG) guest = GUEST_ENAMETOOLONG;
    else if (error == ENOTEMPTY) guest = GUEST_ENOTEMPTY;
#ifdef ELOOP
    else if (error == ELOOP) guest = GUEST_ELOOP;
#endif
#ifdef EDQUOT
    else if (error == EDQUOT) guest = GUEST_EDQUOT;
#endif
#ifdef EOVERFLOW
    else if (error == EOVERFLOW) guest = GUEST_EOVERFLOW;
#endif
    return static_cast<int>(0x80020000u | static_cast<unsigned>(guest));
}

static int PathLookupFailure(const std::error_code& error) {
    const bool lookup = error == std::errc::filename_too_long || error == std::errc::too_many_symbolic_link_levels;
    return lookup ? SceErrorFromErrno(error.default_error_condition().value()) : 0;
}

static int PosixFailure(int error) {
    *__error_nid_postfix() = error;
    return -1;
}

using File::ExceedsTransferLimit;

static int PosixResult(int result) {
    return result < 0 ? PosixFailure(result & 0xffff) : result;
}

static std::int64_t PosixResult(std::int64_t result) {
    return result < 0 ? PosixFailure(static_cast<int>(result) & 0xffff) : result;
}

static int DeviceFilesystem(KernelStatfs* fs) {
    fs->f_bsize = 512;
    fs->f_iosize = 512;
    fs->f_blocks = 2;
    fs->f_namemax = 255;
    return 0;
}

#ifdef _WIN32
static std::filesystem::path VerbatimLookupPath(const std::filesystem::path& path) {
    std::error_code error;
    const auto verbatim = NativeVerbatimPath_nid_no_patch(path, error);
    return error ? path : verbatim;
}

static std::wstring VolumeLookupPath(const std::filesystem::path& path) {
    const auto openPath = VerbatimLookupPath(path);
    const HANDLE handle = ::CreateFileW(openPath.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return openPath.native();
    std::wstring final(MAX_PATH, L'\0');
    auto length = ::GetFinalPathNameByHandleW(handle, final.data(), static_cast<DWORD>(final.size()), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (length >= final.size()) {
        final.resize(length);
        length = ::GetFinalPathNameByHandleW(handle, final.data(), length, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    }
    ::CloseHandle(handle);
    if (length == 0 || length >= final.size()) return openPath.native();
    final.resize(length);
    return final;
}

static int NativeStatfs(const std::filesystem::path& path, KernelStatfs* fs) {
    const auto lookup = VolumeLookupPath(path);
    std::wstring root(lookup.size() + 2, L'\0');
    if (!::GetVolumePathNameW(lookup.c_str(), root.data(), static_cast<DWORD>(root.size())))
        throw std::runtime_error("_fstatfs: GetVolumePathNameW failed for " + path.string() + ", error=" + std::to_string(::GetLastError()));
    DWORD sectorsPerCluster = 0, bytesPerSector = 0, freeClusters = 0, totalClusters = 0;
    ULARGE_INTEGER available{}, total{}, totalFree{};
    DWORD nameMax = 0, volumeFlags = 0;
    if (!::GetDiskFreeSpaceW(root.c_str(), &sectorsPerCluster, &bytesPerSector, &freeClusters, &totalClusters) ||
        !::GetDiskFreeSpaceExW(root.c_str(), &available, &total, &totalFree) ||
        !::GetVolumeInformationW(root.c_str(), nullptr, 0, nullptr, &nameMax, &volumeFlags, nullptr, 0))
        throw std::runtime_error("_fstatfs: volume query failed for " + path.string() + ", error=" + std::to_string(::GetLastError()));
    const std::uint64_t cluster = static_cast<std::uint64_t>(sectorsPerCluster) * bytesPerSector;
    if (cluster == 0) throw std::runtime_error("_fstatfs: volume of " + path.string() + " reports no cluster size");
    fs->f_flags = (volumeFlags & FILE_READ_ONLY_VOLUME) ? KERNEL_MNT_RDONLY : 0;
    fs->f_bsize = cluster;
    fs->f_iosize = cluster;
    fs->f_blocks = total.QuadPart / cluster;
    fs->f_bfree = totalFree.QuadPart / cluster;
    fs->f_bavail = static_cast<std::int64_t>(available.QuadPart / cluster);
    fs->f_namemax = nameMax;
    return 0;
}

static int NativeFstatfs(int descriptor, KernelStatfs* fs) {
    if (!File::IsDirectoryDescriptor(descriptor)) {
        const auto handle = reinterpret_cast<HANDLE>(::_get_osfhandle(descriptor));
        if (handle == INVALID_HANDLE_VALUE) return GUEST_EBADF;
        const DWORD type = ::GetFileType(handle);
        if (type == FILE_TYPE_PIPE) return GUEST_EINVAL;
        if (type == FILE_TYPE_CHAR) return DeviceFilesystem(fs);
        if (type != FILE_TYPE_DISK)
            throw std::runtime_error("_fstatfs: descriptor " + std::to_string(descriptor) + " is not a file on a Windows volume");
    }
    const auto path = File::WindowsDescriptorPath_nid_no_patch(descriptor);
    if (!path) throw std::runtime_error("_fstatfs: no path for descriptor " + std::to_string(descriptor) + ", errno=" + std::to_string(errno));
    return NativeStatfs(*path, fs);
}

static bool NativeIsPipe(int descriptor) {
    const auto handle = reinterpret_cast<HANDLE>(WithoutParameterHandler([descriptor] { return ::_get_osfhandle(descriptor); }));
    return handle != INVALID_HANDLE_VALUE && ::GetFileType(handle) == FILE_TYPE_PIPE;
}
#else
#include <sys/statvfs.h>
#ifdef __APPLE__
#include <sys/mount.h>
#else
#include <sys/vfs.h>
#endif
static bool NativeIsPipe(int descriptor) {
#ifdef __APPLE__
    struct stat file{};
    struct statfs kind{};
    return ::fstat(descriptor, &file) == 0 && S_ISFIFO(file.st_mode) && ::fstatfs(descriptor, &kind) != 0;
#else
    constexpr long PipeFilesystem = 0x50495045;
    struct stat file{};
    struct statfs kind{};
    return ::fstat(descriptor, &file) == 0 && S_ISFIFO(file.st_mode) && ::fstatfs(descriptor, &kind) == 0
        && static_cast<long>(kind.f_type) == PipeFilesystem;
#endif
}

#ifdef __APPLE__
static int NativeSync(int descriptor) {
    if (::fsync(descriptor) == 0) return 0;
    const int error = errno;
    errno = error == ENOTSUP && NativeIsPipe(descriptor) ? EINVAL : error;
    return -1;
}
#endif

static int FillStatfs(const struct statvfs& host, bool noexec, KernelStatfs* fs);

static int NativeFstatfs(int descriptor, KernelStatfs* fs) {
    struct stat file{};
    if (::fstat(descriptor, &file) != 0) return SceErrorFromErrno(errno) & 0xffff;
#ifdef __APPLE__
    if (S_ISSOCK(file.st_mode)) return GUEST_EINVAL;
    if (NativeIsPipe(descriptor)) return GUEST_EINVAL;
#else
    if (S_ISSOCK(file.st_mode) && (::fcntl(descriptor, F_GETFL) & O_PATH) == 0) return GUEST_EINVAL;
    if (NativeIsPipe(descriptor)) return GUEST_EINVAL;
#endif
    if (S_ISCHR(file.st_mode)) return DeviceFilesystem(fs);
    struct statvfs host{};
    if (::fstatvfs(descriptor, &host) != 0) return SceErrorFromErrno(errno) & 0xffff;
#ifdef __APPLE__
    struct statfs mount{};
    const bool noexec = ::fstatfs(descriptor, &mount) == 0 && (mount.f_flags & MNT_NOEXEC);
#else
    const bool noexec = (host.f_flag & ST_NOEXEC) != 0;
#endif
    return FillStatfs(host, noexec, fs);
}

static int FillStatfs(const struct statvfs& host, bool noexec, KernelStatfs* fs) {
    if (host.f_flag & ST_RDONLY) fs->f_flags |= KERNEL_MNT_RDONLY;
    if (host.f_flag & ST_NOSUID) fs->f_flags |= KERNEL_MNT_NOSUID;
    if (noexec) fs->f_flags |= KERNEL_MNT_NOEXEC;
    fs->f_bsize = host.f_frsize != 0 ? host.f_frsize : host.f_bsize;
    fs->f_iosize = host.f_bsize;
    fs->f_blocks = host.f_blocks;
    fs->f_bfree = host.f_bfree;
    fs->f_bavail = static_cast<std::int64_t>(host.f_bavail);
    fs->f_files = host.f_files;
    fs->f_ffree = static_cast<std::int64_t>(host.f_favail);
    fs->f_namemax = static_cast<std::uint32_t>(host.f_namemax);
    return 0;
}

static int NativeStatfs(const std::filesystem::path& path, KernelStatfs* fs) {
    struct statvfs host{};
    if (::statvfs(path.c_str(), &host) != 0) return SceErrorFromErrno(errno == ENOENT ? NotFoundError_nid_no_patch(path) : errno) & 0xffff;
#ifdef __APPLE__
    struct statfs mount{};
    const bool noexec = ::statfs(path.c_str(), &mount) == 0 && (mount.f_flags & MNT_NOEXEC);
#else
    const bool noexec = (host.f_flag & ST_NOEXEC) != 0;
#endif
    return FillStatfs(host, noexec, fs);
}


#endif

extern "C" int APS5_VABI pipe2_nid_postfix(int* descriptors, int flags) {
    if ((flags & ~(SCE_KERNEL_O_NONBLOCK | SCE_KERNEL_O_CLOEXEC)) != 0) return PosixFailure(GUEST_EINVAL);
    int native[2];
#ifdef _WIN32
    int mode = _O_BINARY;
    if ((flags & SCE_KERNEL_O_CLOEXEC) != 0) mode |= _O_NOINHERIT;
    const int result = ::_pipe(native, GuestPipeBytes, mode);
#elif defined(__APPLE__)
    int result = ::pipe(native);
    if (result == 0) {
        for (const int descriptor : native) {
            if (((flags & SCE_KERNEL_O_CLOEXEC) != 0 && ::fcntl(descriptor, F_SETFD, FD_CLOEXEC) != 0) ||
                ((flags & SCE_KERNEL_O_NONBLOCK) != 0 && ::fcntl(descriptor, F_SETFL, ::fcntl(descriptor, F_GETFL) | O_NONBLOCK) != 0)) {
                const int saved = errno;
                ::close(native[0]);
                ::close(native[1]);
                errno = saved;
                result = -1;
                break;
            }
        }
    }
#else
    int hostFlags = 0;
#ifdef O_CLOEXEC
    if ((flags & SCE_KERNEL_O_CLOEXEC) != 0) hostFlags |= O_CLOEXEC;
#endif
#ifdef O_NONBLOCK
    if ((flags & SCE_KERNEL_O_NONBLOCK) != 0) hostFlags |= O_NONBLOCK;
#endif
    const int result = ::pipe2(native, hostFlags);
#endif
    if (result != 0) return PosixFailure(SceErrorFromErrno(errno) & 0xffff);
#ifdef _WIN32
    if ((flags & SCE_KERNEL_O_NONBLOCK) != 0) {
        DWORD pipeMode = PIPE_NOWAIT;
        ::SetNamedPipeHandleState(WindowsDescriptorHandle_nid_no_patch(native[0]), &pipeMode, nullptr, nullptr);
        ::SetNamedPipeHandleState(WindowsDescriptorHandle_nid_no_patch(native[1]), &pipeMode, nullptr, nullptr);
    }
#endif
    File::RememberPipe(native[0], native[1], flags);
    if (!GuestCopyOut_nid_no_patch(descriptors, native, sizeof(native))) {
        close_nid_postfix(native[0]);
        close_nid_postfix(native[1]);
        return PosixFailure(GUEST_EFAULT);
    }
    return 0;
}

extern "C" int APS5_VABI pipe_nid_postfix(int* descriptors) {
    return pipe2_nid_postfix(descriptors, 0);
}

static int PathError(const char* path, std::string& copy) {
    if (const int error = CopyGuestPath_nid_no_patch(path, copy)) return error;
    return copy.empty() ? GUEST_ENOENT : 0;
}

#ifdef _WIN32
bool DescriptorIsOpen_nid_no_patch(int descriptor) {
    return descriptor >= 0 && !GuestSockets::Releasing(descriptor) && WithoutParameterHandler([descriptor] {
        const auto handle = ::_get_osfhandle(descriptor);
        if (handle == -1) return -1;
        DWORD flags = 0;
        return handle == -2 || GetHandleInformation(reinterpret_cast<HANDLE>(handle), &flags) ? 0 : -1;
    }) == 0;
}
#else
bool DescriptorIsOpen_nid_no_patch(int descriptor) {
    return descriptor >= 0 && !GuestSockets::Releasing(descriptor) && ::fcntl(descriptor, F_GETFD) >= 0;
}
#endif

static std::filesystem::path WithoutTrailingSeparator(const std::filesystem::path& native) {
    return native.has_filename() ? native : native.parent_path();
}

static bool HasNonDirectoryPrefix(const std::filesystem::path& native) {
    std::error_code error;
    for (auto prefix = WithoutTrailingSeparator(native).parent_path(); prefix.has_relative_path(); prefix = prefix.parent_path()) {
        const auto link = LinkPrefixState_nid_no_patch(prefix);
        if (link != LinkPrefix_nid_no_patch::Resolves) return link == LinkPrefix_nid_no_patch::BlockedByFile;
        const auto status = std::filesystem::status(prefix, error);
        if (std::filesystem::exists(status)) return !std::filesystem::is_directory(status);
    }
    return false;
}

int File::DuplicateFrom(int fd, int start) {
#ifdef _WIN32
    GuestResourceLimit openFileLimit{};
    if (getrlimit_nid_postfix(8, &openFileLimit) == 0 && start >= openFileLimit.rlim_cur) return PosixFailure(GUEST_EINVAL);
    std::vector<int> below;
    int duplicate;
    while ((duplicate = dup_nid_postfix(fd)) >= 0 && duplicate < start) below.push_back(duplicate);
    const int error = *__error_nid_postfix();
    for (const int descriptor : below) close_nid_postfix(descriptor);
    return duplicate < 0 ? PosixFailure(error) : duplicate;
#else
    const int duplicate = ::fcntl(fd, F_DUPFD, start);
    if (duplicate < 0) return PosixFailure(SceErrorFromErrno(errno) & 0xffff);
    DuplicateKsemDescriptor(fd, duplicate);
    DuplicateMessageQueueDescriptor(fd, duplicate);
    File::DuplicateDirectoryDescriptor(fd, duplicate);
    if (File::IsRandomDevice(fd)) File::RememberRandomDevice(duplicate, fd);
    if (File::IsNullDevice(fd)) File::RememberNullDevice(duplicate, fd);
    File::ShareDescriptor(fd, duplicate);
    return duplicate;
#endif
}

static int LookupError(const std::filesystem::path& native) {
#ifdef _WIN32
    std::error_code pathError;
    const auto verbatim = NativeVerbatimPath_nid_no_patch(native, pathError);
    const auto& checkNative = pathError ? native : verbatim;
    const auto named = checkNative.has_filename() ? checkNative : WithoutTrailingSeparator(checkNative);
    const DWORD attributes = GetFileAttributesW(named.c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        FileStat target{};
        if (!File::TryFillFileStat(named, &target)) return SceErrorFromErrno(errno) & 0xffff;
        return checkNative.has_filename() || (target.st_mode & 0170000) == 0040000 ? 0 : GUEST_ENOTDIR;
    }
    const auto& statusNative = checkNative;
#else
    const auto& statusNative = native;
#endif
    std::error_code error;
    const auto status = std::filesystem::status(statusNative, error);
    if (std::filesystem::exists(status)) return statusNative.has_filename() || std::filesystem::is_directory(status) ? 0 : GUEST_ENOTDIR;
    if (status.type() != std::filesystem::file_type::not_found) return SceErrorFromErrno(error.default_error_condition().value()) & 0xffff;
    const bool fileWithSeparator = !statusNative.has_filename() && std::filesystem::exists(WithoutTrailingSeparator(statusNative), error);
    return fileWithSeparator || HasNonDirectoryPrefix(statusNative) ? GUEST_ENOTDIR : GUEST_ENOENT;
}

static constexpr std::pair<std::uint64_t, const char*> GUEST_FILE_FLAGS[] = {
    {0x00000001, "UF_NODUMP"}, {0x00000002, "UF_IMMUTABLE"}, {0x00000004, "UF_APPEND"}, {0x00000008, "UF_OPAQUE"},
    {0x00000010, "UF_NOUNLINK"}, {0x00000080, "UF_SYSTEM"}, {0x00000100, "UF_SPARSE"}, {0x00000200, "UF_OFFLINE"},
    {0x00000400, "UF_REPARSE"}, {0x00000800, "UF_ARCHIVE"}, {0x00001000, "UF_READONLY"}, {0x00008000, "UF_HIDDEN"},
    {0x00010000, "SF_ARCHIVED"}, {0x00020000, "SF_IMMUTABLE"}, {0x00040000, "SF_APPEND"}, {0x00100000, "SF_NOUNLINK"},
    {0x00200000, "SF_SNAPSHOT"}};
static constexpr std::uint64_t GUEST_SF_SETTABLE = 0xffff0000;
static constexpr std::uint64_t GUEST_UNSUPPORTED_USER_FLAGS[] = {0x00000001, 0x00000008};

static std::string FileFlagNames(std::uint64_t flags) {
    std::string names;
    for (const auto& [flag, name] : GUEST_FILE_FLAGS) {
        if ((flags & flag) == 0) continue;
        if (!names.empty()) names += '|';
        names += name;
    }
    return names;
}

static int SetFileFlags(const char* function, const std::string& target, std::uint64_t flags) {
    std::uint64_t known = 0;
    for (const auto& entry : GUEST_FILE_FLAGS) known |= entry.first;
    if ((flags & ~known) != 0) return GUEST_EOPNOTSUPP;
    if ((flags & GUEST_SF_SETTABLE) != 0) return GUEST_EPERM;
    for (const std::uint64_t unsupported : GUEST_UNSUPPORTED_USER_FLAGS)
        if (flags == unsupported) return GUEST_EOPNOTSUPP;
    if (flags != 0)
        throw std::runtime_error(std::string(function) + ": setting " + FileFlagNames(flags) + " on " + target + " is not supported, the host keeps no BSD file flags");
    return 0;
}

extern "C" {

int APS5_VABI chmod_nid_postfix(const char* path, int mode) {
    std::string copy;
    if (const int error = PathError(path, copy)) return PosixFailure(error);
    path = copy.c_str();
    std::filesystem::path native;
    if (const int error = ResolvePathError_nid_no_patch(path, native)) return PosixFailure(error);
    if (ChangeWatchedAttributes(native, std::nullopt, [&] { return NativeChmod(native, mode & 07777); }, true) != 0) return PosixResult(SceErrorFromErrno(errno == ENOENT ? NotFoundError_nid_no_patch(native) : errno));
    return 0;
}

int ChmodNative_nid_no_patch(const std::filesystem::path& native, int mode) {
    return ChangeWatchedAttributes(native, std::nullopt, [&] { return NativeChmod(native, mode); }, true);
}

int ChmodNativeLink_nid_no_patch(const std::filesystem::path& native, int mode) {
    FileStat status{};
    if (!File::FillLinkStat(native, &status)) return -1;
    if ((status.st_mode & 0170000) != 0120000) return ChmodNative_nid_no_patch(native, mode);
#ifdef __APPLE__
    return ::fchmodat(AT_FDCWD, native.c_str(), static_cast<mode_t>(mode), AT_SYMLINK_NOFOLLOW);
#else
    return File::SetLinkMode(native, static_cast<std::uint16_t>(mode)) ? 0 : -1;
#endif
}

int ChangeFileFlags_nid_no_patch(const char* function, const char* path, std::uint64_t flags, bool follow) {
    std::string copy;
    if (const int error = PathError(path, copy)) return PosixFailure(error);
    path = copy.c_str();
    std::filesystem::path native;
    if (const int error = ResolvePathError_nid_no_patch(path, native)) return PosixFailure(error);
    FileStat linkStatus{};
    const bool link = !follow && native.has_filename() && File::FillLinkStat(native, &linkStatus) && (linkStatus.st_mode & 0170000) == 0120000;
    if (const int error = link ? 0 : LookupError(native)) return PosixFailure(error);
    if (const int error = SetFileFlags(function, path, flags)) return PosixFailure(error);
    return 0;
}

int APS5_VABI chflags_nid_postfix(const char* path, std::uint64_t flags) {
    return ChangeFileFlags_nid_no_patch("chflags", path, flags, true);
}

int APS5_VABI fchflags_nid_postfix(int d, std::uint64_t flags) {
    if (File::IsVirtualDirectoryDescriptor(d)) return PosixFailure(GUEST_EISDIR);
    if (GuestSockets::Transfers(d) || IsKqueueDescriptor_nid_no_patch(d) || IsKsemDescriptor(d) || File::IsSharedMemoryDescriptor_nid_no_patch(d)) return PosixFailure(GUEST_EINVAL);
    File::RefuseArchivedFile(d, "fchflags");
    if (!File::IsVnode(d)) {
        if (!DescriptorIsOpen_nid_no_patch(d)) return PosixFailure(GUEST_EBADF);
        if (NativeIsPipe(d)) return PosixFailure(GUEST_EINVAL);
        throw std::runtime_error("fchflags: descriptor " + std::to_string(d) + " is neither a file, a directory, a pipe, a socket nor shared memory");
    }
    if (const int error = SetFileFlags("fchflags", "descriptor " + std::to_string(d), flags)) return PosixFailure(error);
    return 0;
}

static int CopyIovecs(const KernelIovec* iov, int iovcnt, std::vector<KernelIovec>& vectors);

static constexpr std::size_t MOUNT_OPTION_OVERHEAD = 48;
static constexpr std::size_t MOUNT_ARGUMENT_MAX = 1024 * 64;
static constexpr std::size_t MOUNT_TYPE_NAME_MAX = 16;
static constexpr std::size_t MOUNT_PATH_NAME_MAX = 88;

struct MountOption {
    std::string name;
    std::vector<char> value;
    std::size_t position = 0;
};

/* Derived from FreeBSD sys/kern/vfs_mount.c (8c639945a445) */
/*-
 * Copyright (c) 1999-2004 Poul-Henning Kamp
 * Copyright (c) 1999 Michael Smith
 * Copyright (c) 1989, 1993
 *	The Regents of the University of California.  All rights reserved.
 * (c) UNIX System Laboratories, Inc.
 * All or some portions of this file are derived from material licensed
 * to the University of California by American Telephone and Telegraph
 * Co. or Unix System Laboratories, Inc. and are reproduced herein with
 * the permission of UNIX System Laboratories, Inc.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 * 4. Neither the name of the University nor the names of its contributors
 *    may be used to endorse or promote products derived from this software
 *    without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE AUTHOR AND CONTRIBUTORS ``AS IS'' AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE AUTHOR OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
 * OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
 * OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
 * SUCH DAMAGE.
 */
static bool MountOptionIsReadOnly(const char* name) {
    return std::strcmp(name, "ro") == 0 || std::strcmp(name, "rdonly") == 0 || std::strcmp(name, "norw") == 0;
}

static bool MountOptionIsReadWrite(const char* name) {
    return std::strcmp(name, "rw") == 0 || std::strcmp(name, "noro") == 0;
}

static bool MountOptionsEqual(const char* first, const char* second) {
    if (std::strcmp(first, second) == 0) return true;
    if (std::strncmp(first, "no", 2) == 0 && std::strcmp(first + 2, second) == 0) return true;
    if (std::strncmp(second, "no", 2) == 0 && std::strcmp(first, second + 2) == 0) return true;
    while (const char* dot = std::strchr(first, '.')) {
        ++dot;
        if (std::strncmp(first, second, static_cast<std::size_t>(dot - first)) != 0) break;
        second += dot - first;
        first = dot;
        if (std::strncmp(first, "no", 2) == 0 && std::strcmp(first + 2, second) == 0) return true;
        if (std::strncmp(second, "no", 2) == 0 && std::strcmp(first, second + 2) == 0) return true;
    }
    return (MountOptionIsReadOnly(first) || MountOptionIsReadWrite(first)) && (MountOptionIsReadOnly(second) || MountOptionIsReadWrite(second));
}

static void SanitizeMountOptions(std::vector<MountOption>& options) {
    for (std::size_t i = options.size(); i-- > 0;) {
        for (std::size_t j = i; j-- > 0;) {
            if (MountOptionsEqual(options[i].name.c_str(), options[j].name.c_str())) {
                options.erase(options.begin() + static_cast<std::ptrdiff_t>(j));
                --i;
            }
        }
    }
}

static const MountOption* FindMountOption(const std::vector<MountOption>& options, const char* name) {
    for (const auto& option : options) {
        if (option.name == name) return &option;
    }
    return nullptr;
}

int APS5_VABI nmount_nid_postfix(const KernelIovec* iov, unsigned int niov, int flags) {
    (void)flags;
    if ((niov & 1) != 0 || niov < 4 || niov > static_cast<unsigned int>(KERNEL_IOV_MAX)) return PosixFailure(GUEST_EINVAL);
    std::vector<KernelIovec> vectors;
    if (const int error = CopyIovecs(iov, static_cast<int>(niov), vectors)) return PosixFailure(error & 0xffff);
    std::vector<MountOption> options;
    std::size_t used = 0;
    for (std::size_t i = 0; i < vectors.size(); i += 2) {
        const std::size_t nameLength = vectors[i].length;
        const std::size_t valueLength = vectors[i + 1].length;
        used += MOUNT_OPTION_OVERHEAD + valueLength + nameLength;
        if (used > MOUNT_ARGUMENT_MAX || valueLength > MOUNT_ARGUMENT_MAX || nameLength > MOUNT_ARGUMENT_MAX) return PosixFailure(GUEST_EINVAL);
        std::vector<char> name(nameLength);
        if (nameLength != 0 && !GuestCopyIn_nid_no_patch(name.data(), vectors[i].base, nameLength)) return PosixFailure(GUEST_EFAULT);
        if (nameLength == 0 || name.back() != '\0') return PosixFailure(GUEST_EINVAL);
        MountOption option;
        option.name = name.data();
        option.position = i / 2;
        option.value.resize(valueLength);
        if (valueLength != 0 && !GuestCopyIn_nid_no_patch(option.value.data(), vectors[i + 1].base, valueLength)) return PosixFailure(GUEST_EFAULT);
        options.push_back(std::move(option));
    }
    SanitizeMountOptions(options);
    const MountOption* message = FindMountOption(options, "errmsg");
    const auto invalid = [&](const char* text) {
        if (message != nullptr && !message->value.empty()) {
            std::vector<char> reply(message->value.size(), '\0');
            std::strncpy(reply.data(), text, reply.size());
            GuestCopyOut_nid_no_patch(vectors[2 * message->position + 1].base, reply.data(), reply.size());
        }
        return PosixFailure(GUEST_EINVAL);
    };
    const MountOption* type = FindMountOption(options, "fstype");
    if (type == nullptr || type->value.empty() || type->value.back() != '\0') return invalid("Invalid fstype");
    const MountOption* path = FindMountOption(options, "fspath");
    if (path == nullptr || path->value.empty() || path->value.back() != '\0') return invalid("Invalid fspath");
    if (type->value.size() > MOUNT_TYPE_NAME_MAX || path->value.size() > MOUNT_PATH_NAME_MAX) return PosixFailure(GUEST_ENAMETOOLONG);
    return PosixFailure(GUEST_EPERM);
}

}

File::IoDescriptor::IoDescriptor(int descriptor)
    : value(descriptor), access(descriptor, GuestDescriptorAccess::Mode::Read, std::defer_lock) {
    if (descriptor < 0) {
        *__error_nid_postfix() = GUEST_EBADF;
        return;
    }
    if (!ThreadCancel::TrackIoDescriptor(descriptor)) {
        value = -1;
        *__error_nid_postfix() = GUEST_EINTR;
        return;
    }
    if (access.TryLock()) {
        if (!ThreadCancel::TrackIoDescriptor(descriptor)) {
            value = -1;
            *__error_nid_postfix() = GUEST_EINTR;
            return;
        }
        if (!DescriptorIsOpen_nid_no_patch(descriptor)) {
            value = -1;
            *__error_nid_postfix() = GUEST_EBADF;
        } else operation.emplace(access);
        return;
    }
    ThreadCancel::IoWait wait([](void* argument) noexcept {
        static_cast<GuestDescriptorAccess*>(argument)->Wake();
    }, &access);
    for (;;) {
        if (ThreadCancel::IoInterrupted()) {
            value = -1;
            *__error_nid_postfix() = GUEST_EINTR;
            return;
        }
        if (access.ReadOrWait()) {
            if (!ThreadCancel::TrackIoDescriptor(descriptor)) {
                value = -1;
                *__error_nid_postfix() = GUEST_EINTR;
                return;
            }
            if (!DescriptorIsOpen_nid_no_patch(descriptor)) {
                value = -1;
                *__error_nid_postfix() = GUEST_EBADF;
            } else operation.emplace(access);
            return;
        }
    }
}

File::IoDescriptor::~IoDescriptor() {
    if (operation && operation->Interrupted()) ThreadCancel::IoNoRestart();
}

extern "C" {

int APS5_VABI close_nid_postfix(int d) {
    if (File::IsHostStream(d)) return PosixFailure(GUEST_EPERM);
    const GuestDescriptorAccess descriptorLock(d, GuestDescriptorAccess::Mode::Close);
    int socketError = 0;
    if (KernelCloseSocket_nid_no_patch(d, &socketError)) {
        if (socketError == 0) return 0;
        *__error_nid_postfix() = socketError;
        return -1;
    }
    if (GuestSockets::IsOpen(d)) return GuestSockets::Close(d);
    EqueueDescriptorClosed(d);
#ifdef _WIN32
    const auto positioned = File::LockPositionedTransfer(d);
    const File::ClosedPipeNotice notice(d);
#endif
    File::ForgetClosedDescriptor(d);
#ifdef _WIN32
    const int shared = File::CloseSharedMemoryDescriptor_nid_no_patch(d);
    if (shared != -2) return shared;
    return WithoutParameterHandler([d] { return ::_close(d); });
#else
    return ::close(d);
#endif
}

int APS5_VABI _close_nid_postfix(int descriptor) {
    return close_nid_postfix(descriptor);
}

}

namespace {
std::atomic<int> g_hostStandardError{-1};
std::atomic<int> g_hostStandardOutput{-1};

void PreserveHostStream(int standard, std::atomic<int>& slot) {
    if (slot.load() >= 0) return;
    const int saved = standard == 1 ? KeepHostStandardOutput_nid_no_patch() : KeepHostStandardError_nid_no_patch();
    if (saved < 0) throw std::runtime_error(standard == 1 ? "dup2: cannot keep the host standard output" : "dup2: cannot keep the host standard error");
    slot.store(saved);
}

void PreserveHostStandardError() { PreserveHostStream(2, g_hostStandardError); }
void PreserveHostStandardOutput() { PreserveHostStream(1, g_hostStandardOutput); }
}

int File::HostStandardError() {
    return g_hostStandardError.load();
}

extern "C" {

int APS5_VABI dup_nid_postfix(int d) {
    const GuestDescriptorAccess descriptorLock(d, GuestDescriptorAccess::Mode::Read);
    if (GuestSockets::IsOpen(d)) return GuestSockets::Duplicate(d);
    if (d < 0) return PosixFailure(GUEST_EBADF);
    if (IsKqueueDescriptor_nid_no_patch(d)) throw std::runtime_error(std::string(__func__) + ": duplicating a kqueue descriptor is not supported");
#ifdef _WIN32
    const int duplicate = WithoutParameterHandler([d] { return ::_dup(d); });
    if (duplicate >= 0) File::DuplicateSharedMemoryDescriptor_nid_no_patch(d, duplicate);
#else
    const int duplicate = ::dup(d);
#endif
    if (duplicate < 0) return PosixFailure(SceErrorFromErrno(errno) & 0xffff);
    DuplicateKsemDescriptor(d, duplicate);
    DuplicateMessageQueueDescriptor(d, duplicate);
    File::DuplicateDirectoryDescriptor(d, duplicate);
    if (File::IsRandomDevice(d)) File::RememberRandomDevice(duplicate, d);
    if (File::IsNullDevice(d)) File::RememberNullDevice(duplicate, d);
    File::ShareDescriptor(d, duplicate);
    DuplicateJitSharedMemory(d, duplicate);
    return duplicate;
}

int APS5_VABI sceKernelRdup(int pid, int fd) {
    if (pid != 0 && pid != getpid_nid_postfix())
        NotImplemented_nid_no_patch("sceKernelRdup: a pid other than the caller's and 0");
    return File::RunKernelFileCall([&] {
        if (fd < 0) return SCE_KERNEL_ERROR_EBADF;
        const int duplicate = dup_nid_postfix(fd);
        return duplicate < 0 ? SceErrorFromErrno(*__error_nid_postfix()) : duplicate;
    });
}

int APS5_VABI dup2_nid_postfix(int from, int to) {
    if (from < 0 || to < 0) return PosixFailure(GUEST_EBADF);
    {
        const GuestDescriptorAccess validation(from, GuestDescriptorAccess::Mode::Read);
        const bool socket = GuestSockets::IsOpen(from);
        if (socket && from != to && to <= 2)
            throw std::runtime_error(std::string(__func__) + ": moving a guest socket onto standard descriptor " + std::to_string(to) + " is not supported");
        if (!socket && from != to && IsKqueueDescriptor_nid_no_patch(from))
            throw std::runtime_error(std::string(__func__) + ": duplicating a kqueue descriptor is not supported");
        if (!socket && !DescriptorIsOpen_nid_no_patch(from)) return PosixFailure(GUEST_EBADF);
    }
    GuestDescriptorAccess source(from, GuestDescriptorAccess::Mode::Read, std::defer_lock);
    GuestDescriptorAccess target(to, GuestDescriptorAccess::Mode::Change, std::defer_lock);
    if (from == to) source.Lock();
    else GuestDescriptorAccess::LockTogether(source, target);
    if (GuestSockets::IsOpen(from)) {
        if (from != to && to <= 2)
            throw std::runtime_error(std::string(__func__) + ": moving a guest socket onto standard descriptor " + std::to_string(to) + " is not supported");
        if (GuestSockets::DuplicateTo(from, to) < 0) return -1;
        if (from == to) return to;
        File::ForgetRandomDevice(to);
        File::ForgetArchivedFile(to);
        File::ForgetDirectoryDescriptor(to);
#ifdef _WIN32
        File::ForgetFileLock(to);
#endif
        return to;
    }
    const bool sourceIsRandom = File::IsRandomDevice(from);
    const bool sourceIsNull = File::IsNullDevice(from);
    if (from != to && IsKqueueDescriptor_nid_no_patch(from)) throw std::runtime_error(std::string(__func__) + ": duplicating a kqueue descriptor is not supported");
#ifdef _WIN32
    if (WithoutParameterHandler([from] { return ::_get_osfhandle(from) == -1 ? -1 : 0; }) != 0) return PosixFailure(GUEST_EBADF);
    if (from == to) return to;
    if (to == 1) PreserveHostStandardOutput();
    if (to == 2) PreserveHostStandardError();
    EqueueDescriptorClosed(to);
    auto positioned = File::LockPositionedTransfer(to);
    auto* const standard = HostStandardHandle_nid_no_patch(to);
    int duplicated = File::ReplaceSharedMemoryDescriptor_nid_no_patch(from, to);
    if (duplicated == -2) duplicated = WithoutParameterHandler([from, to] { return ::_dup2(from, to); });
    KeepStandardHandle_nid_no_patch(to, standard);
    if (duplicated != 0) return PosixFailure(SceErrorFromErrno(errno) & 0xffff);
    GuestSockets::Forget(to);
    File::ForgetDirectoryDescriptor(to);
    File::DuplicateDirectoryDescriptor(from, to);
    File::ForgetFileLock(to);
    File::ForgetRandomDevice(to);
    File::ForgetSharedMemoryDescriptor_nid_no_patch(to);
    File::DuplicateSharedMemoryDescriptor_nid_no_patch(from, to);
    if (sourceIsRandom) File::RememberRandomDevice(to, from);
    if (sourceIsNull) File::RememberNullDevice(to, from);
    File::ShareDescriptor(from, to);
    positioned.unlock();
    DuplicateJitSharedMemory(from, to);
    DuplicateKsemDescriptor(from, to);
    DuplicateMessageQueueDescriptor(from, to);
    return to;
#else
    if (from == to) {
        if (::fcntl(from, F_GETFL) < 0) return PosixFailure(GUEST_EBADF);
        return to;
    }
    if (to == 1) PreserveHostStandardOutput();
    if (to == 2) PreserveHostStandardError();
    const int result = ::dup2(from, to);
    if (result < 0) return PosixFailure(SceErrorFromErrno(errno) & 0xffff);
    File::ForgetDirectoryDescriptor(to);
    File::DuplicateDirectoryDescriptor(from, to);
    EqueueDescriptorClosed(to);
    GuestSockets::Forget(to);
    File::ForgetRandomDevice(to);
    if (sourceIsRandom) File::RememberRandomDevice(to, from);
    if (sourceIsNull) File::RememberNullDevice(to, from);
    File::ShareDescriptor(from, to);
    DuplicateJitSharedMemory(from, to);
    DuplicateKsemDescriptor(from, to);
    DuplicateMessageQueueDescriptor(from, to);
    return result;
#endif
}

#ifdef __linux__
static std::mutex g_flockTransitions;

static bool HoldsSharedFlock(int descriptor) {
    std::FILE* info = std::fopen(("/proc/self/fdinfo/" + std::to_string(descriptor)).c_str(), "re");
    if (info == nullptr) throw std::runtime_error("flock: cannot read the lock state of fd=" + std::to_string(descriptor) + ", errno=" + std::to_string(errno));
    char line[256];
    bool shared = false;
    while (std::fgets(line, sizeof(line), info) != nullptr)
        if (std::strncmp(line, "lock:", 5) == 0 && std::strstr(line, " FLOCK ") != nullptr && std::strstr(line, " READ ") != nullptr) shared = true;
    std::fclose(info);
    return shared;
}
#endif

int APS5_VABI flock_nid_postfix(int d, int operation) {
    const int type = operation & 8 ? 8 : operation & 2 ? 2 : operation & 1 ? 1 : 0;
    if (File::IsVirtualDirectoryDescriptor(d) || File::IsArchivedFile(d)) {
        const int error = type == 0 ? GUEST_EBADF : File::LockAppArchiveEntry(d, type | (operation & 4));
        return error == 0 ? 0 : PosixFailure(error);
    }
    if (File::IsRandomDevice(d) || File::IsNullDevice(d)) {
        const int error = type == 0 ? GUEST_EBADF : File::LockDevice(d, type | (operation & 4));
        return error == 0 ? 0 : PosixFailure(error);
    }
    if (GuestSockets::Transfers(d) || IsKqueueDescriptor_nid_no_patch(d) || IsKsemDescriptor(d) || File::IsSharedMemoryDescriptor_nid_no_patch(d)) return PosixFailure(GUEST_EOPNOTSUPP);
    File::RefuseArchivedFile(d, "flock");
#ifdef _WIN32
    const auto handle = reinterpret_cast<HANDLE>(WithoutParameterHandler([d] { return ::_get_osfhandle(d); }));
    if (handle == INVALID_HANDLE_VALUE) return PosixFailure(GUEST_EBADF);
    if (::GetFileType(handle) == FILE_TYPE_PIPE) return PosixFailure(GUEST_EOPNOTSUPP);
#else
    struct stat status;
    if (::fstat(d, &status) != 0) return PosixFailure(GUEST_EBADF);
    if (S_ISFIFO(status.st_mode)) return PosixFailure(GUEST_EOPNOTSUPP);
#endif
    if (type == 0) return PosixFailure(GUEST_EBADF);
#ifdef __linux__
    std::unique_lock serial(g_flockTransitions, std::defer_lock);
    if ((operation & 4) || type == 8) serial.lock();
    const bool keepShared = type == 2 && (operation & 4) && HoldsSharedFlock(d);
#endif
    if (NativeFlock(d, type | (operation & 4)) != 0) {
#ifdef _WIN32
        const auto error = ::GetLastError();
        if ((operation & 4) && error == ERROR_LOCK_VIOLATION) return PosixFailure(GUEST_EWOULDBLOCK);
        throw std::runtime_error(std::string(__func__) + ": flock failed, fd=" + std::to_string(d) + ", error=" + std::to_string(error));
#else
        const int error = errno;
        if ((operation & 4) && error == EWOULDBLOCK) {
#ifdef __linux__
            if (keepShared && ::flock(d, LOCK_SH | LOCK_NB) != 0)
                throw std::runtime_error(std::string(__func__) + ": cannot take back the shared lock the host dropped in a failed upgrade, fd=" + std::to_string(d) + ", errno=" + std::to_string(errno));
#endif
            return PosixFailure(GUEST_EWOULDBLOCK);
        }
        throw std::runtime_error(std::string(__func__) + ": flock failed, fd=" + std::to_string(d) + ", errno=" + std::to_string(error));
#endif
    }
    return 0;
}

static int ArchiveStatfs(KernelStatfs* fs) {
    if (const int error = NativeStatfs(AppArchivePath_nid_no_patch(), fs)) return error;
    fs->f_version = KERNEL_STATFS_VERSION;
    fs->f_flags |= KERNEL_MNT_RDONLY;
    return 0;
}

bool ArchivePathStatfs_nid_no_patch(const std::filesystem::path& path, KernelStatfs* fs, int* error) {
    if (AppArchivePath_nid_no_patch().empty()) return false;
    if (AppArchiveOnly_nid_no_patch(path)) {
        *error = !path.has_filename() && !AppArchiveHasDirectory_nid_no_patch(path) ? GUEST_ENOTDIR : ArchiveStatfs(fs);
        return true;
    }
    if (!AppArchiveHasFilePrefix_nid_no_patch(path.parent_path())) return false;
    *error = GUEST_ENOTDIR;
    return true;
}

int APS5_VABI _fstatfs_nid_postfix(int d, KernelStatfs* buf) {
    if (GuestSockets::Transfers(d) || IsKqueueDescriptor_nid_no_patch(d) || IsKsemDescriptor(d) || File::IsSharedMemoryDescriptor_nid_no_patch(d)) return PosixFailure(GUEST_EINVAL);
    if (d < 0) return PosixFailure(GUEST_EBADF);
    KernelStatfs result{};
    result.f_version = KERNEL_STATFS_VERSION;
    if (File::IsArchivedFile(d) || AppArchiveMaterializedDescriptor_nid_no_patch(d, nullptr) || File::IsArchiveOnlyDirectoryDescriptor(d)) {
        if (const int error = ArchiveStatfs(&result)) return PosixFailure(error);
    } else if (File::IsVirtualDirectoryDescriptor(d)) {
        const auto directory = File::DirectoryDescriptorPath(d);
        if (!directory) return PosixFailure(GUEST_EBADF);
        if (const int error = NativeStatfs(*directory, &result)) return PosixFailure(error);
    } else if (const int error = NativeFstatfs(d, &result)) return PosixFailure(error);
    if (!GuestCopyOut_nid_no_patch(buf, &result, sizeof(result))) return PosixFailure(GUEST_EFAULT);
    return 0;
}


int PosixStatfs_nid_no_patch(const char* path, KernelStatfs* buf) {
    std::string copy;
    if (const int error = PathError(path, copy)) return PosixFailure(error);
    path = copy.c_str();
    std::filesystem::path native;
    if (const int error = ResolvePathError_nid_no_patch(path, native, false, true)) return PosixFailure(error);
    KernelStatfs result{};
    int archiveError = 0;
    if (ArchivePathStatfs_nid_no_patch(native, &result, &archiveError)) {
        if (archiveError) return PosixFailure(archiveError);
        return GuestCopyOut_nid_no_patch(buf, &result, sizeof(result)) ? 0 : PosixFailure(GUEST_EFAULT);
    }
#ifdef _WIN32
    const auto lookupPath = VerbatimLookupPath(native);
    std::error_code error;
    const auto status = std::filesystem::status(lookupPath, error);
    if (const int failure = PathLookupFailure(error)) return PosixResult(failure);
    if (!std::filesystem::exists(status)) return PosixFailure(NotFoundError_nid_no_patch(lookupPath));
    if ((!lookupPath.has_filename() || FinalPathComponentIsDot_nid_no_patch(path)) && !std::filesystem::is_directory(status)) {
        return PosixFailure(GUEST_ENOTDIR);
    }
#endif
    result.f_version = KERNEL_STATFS_VERSION;
    if (const int error = NativeStatfs(native, &result)) return PosixFailure(error);
    return GuestCopyOut_nid_no_patch(buf, &result, sizeof(result)) ? 0 : PosixFailure(GUEST_EFAULT);
}

int64_t APS5_VABI fstat_nid_disambig1_nid_postfix(int d, FileStat* sb) {
    if (sb == nullptr) {
        FileStat ignored{};
        if (fstat_nid_disambig1_nid_postfix(d, &ignored) != 0) return -1;
        return PosixFailure(GUEST_EFAULT);
    }
    FileStat result{};
    if (KsemStat(d, result)) {
        if (!GuestCopyOut_nid_no_patch(sb, &result, sizeof(result))) return PosixFailure(GUEST_EFAULT);
        return 0;
    }
    if (IsKqueueDescriptor_nid_no_patch(d)) {
        result.st_mode = 0010000;
        if (!GuestCopyOut_nid_no_patch(sb, &result, sizeof(result))) return PosixFailure(GUEST_EFAULT);
        return 0;
    }
    if (GuestSockets::Transfers(d)) {
        if (const int error = GuestSockets::Stat(d, &result)) return PosixFailure(error);
    } else if (!File::FillFileStatFromDescriptor(d, &result)) {
        return PosixFailure(SceErrorFromErrno(errno) & 0xffff);
    }
    if (!GuestCopyOut_nid_no_patch(sb, &result, sizeof(result))) return PosixFailure(GUEST_EFAULT);
    return 0;
}

int64_t APS5_VABI _fstat_nid_postfix(int d, FileStat* sb) {
    return fstat_nid_disambig1_nid_postfix(d, sb);
}

static int GuestFtruncate(int d, int64_t length, bool watched) {
    if (File::IsDirectoryDescriptor(d)) return PosixFailure(GUEST_EINVAL);
    if (length < 0 || GuestSockets::Transfers(d)) {
        return PosixFailure(GUEST_EINVAL);
    }
    if (File::IsArchivedFile(d)) return PosixFailure(GUEST_EINVAL);
    const auto change = [&] { return NativeFtruncate(d, length); };
    const auto truncate = [&] {
        const int shared = File::TruncateSharedMemory_nid_no_patch(d, length);
        if (shared != -2) return shared;
        return watched ? ChangeWatchedAttributes(d, length, change) : change();
    };
#ifdef _WIN32
    int error = truncate();
    if (error != 0) {
        if (error == EACCES) error = GUEST_EINVAL;
        return PosixFailure(SceErrorFromErrno(error) & 0xffff);
    }
#else
    if (truncate() != 0) {
        return PosixFailure(SceErrorFromErrno(errno) & 0xffff);
    }
#endif
    return 0;
}

int APS5_VABI ftruncate_nid_postfix(int d, int64_t length) {
    return GuestFtruncate(d, length, true);
}

int APS5_VABI sceKernelFtruncate(int d, int64_t length) {
    return File::RunKernelFileCall([&] {
        return ftruncate_nid_postfix(d, length) == 0 ? 0 : SceErrorFromErrno(*__error_nid_postfix());
    });
}

int64_t APS5_VABI lseek_nid_postfix(int d, int64_t offset, int whence) {
    if (!GuestSockets::IsOpen(d) && !DescriptorIsOpen_nid_no_patch(d)) return PosixFailure(GUEST_EBADF);
    return PosixResult(sceKernelLseek(d, offset, whence));
}

static int ArchivedMkdirError(const std::filesystem::path& native) {
    const auto target = WithoutTrailingSeparator(native);
    if (AppArchiveOnly_nid_no_patch(target)) return GUEST_EEXIST;
    return AppArchiveCreateError_nid_no_patch(target);
}

int APS5_VABI mkdir_nid_postfix(const char* path, uint16_t mode) {
    std::string copy;
    if (const int error = PathError(path, copy)) return PosixFailure(error);
    path = copy.c_str();
    std::filesystem::path native;
    if (const int error = ResolvePathError_nid_no_patch(path, native, false, true)) return PosixFailure(error);
    if (const int archived = ArchivedMkdirError(native)) return PosixFailure(archived);
    if (NativeMkdir(native, mode) != 0) {
        const int nativeError = errno;
#ifdef _WIN32
        if (File::WindowsSymbolicLinkLoop(WithoutTrailingSeparator(native).parent_path())) return PosixFailure(GUEST_ELOOP);
#endif
        const bool blockedByFile = (nativeError == ENOENT || nativeError == EINVAL) && HasNonDirectoryPrefix(native);
        return PosixResult(SceErrorFromErrno(blockedByFile ? GUEST_ENOTDIR : nativeError));
    }
    RecordWrittenPath_nid_no_patch(native);
    return 0;
}

int APS5_VABI mkfifo_nid_postfix(const char* path, uint16_t mode) {
#ifdef _WIN32
    (void)path;
    (void)mode;
    NotImplemented_nid_no_patch(__func__);
#else
    std::string copy;
    if (const int error = PathError(path, copy)) return PosixFailure(error);
    path = copy.c_str();
    std::filesystem::path native;
    if (const int error = ResolvePathError_nid_no_patch(path, native)) return PosixFailure(error);
    if (::mkfifo(native.c_str(), static_cast<mode_t>(mode)) != 0) return PosixResult(SceErrorFromErrno(errno));
    RecordWrittenPath_nid_no_patch(native);
    return 0;
#endif
}

int APS5_VABI open_nid_postfix(const char* path, int flags, int mode) {
    if (File::InvalidOpenFlags(flags)) return PosixFailure(GUEST_EINVAL);
    std::string copy;
    if (const int error = PathError(path, copy)) return PosixFailure(error);
    path = copy.c_str();
    return PosixResult(sceKernelOpen(path, flags, static_cast<std::uint16_t>(mode)));
}

int APS5_VABI creat_nid_postfix(const char* path, int mode) {
    return open_nid_postfix(path, SCE_KERNEL_O_WRONLY | SCE_KERNEL_O_CREAT | SCE_KERNEL_O_TRUNC, mode);
}

int APS5_VABI _open_nid_postfix(const char* path, int flags, ...) {
    int mode = 0;
    if (flags & SCE_KERNEL_O_CREAT) {
#ifdef _WIN32
        __builtin_sysv_va_list arguments;
        __builtin_sysv_va_start(arguments, flags);
        mode = __builtin_va_arg(arguments, int);
        __builtin_sysv_va_end(arguments);
#else
        std::va_list arguments;
        va_start(arguments, flags);
        mode = va_arg(arguments, int);
        va_end(arguments);
#endif
    }
    return open_nid_postfix(path, flags, mode);
}

int64_t APS5_VABI pread_nid_postfix(int d, void* buf, size_t nbytes, int64_t offset) {
    return ThreadCancel::Io([&]() -> std::int64_t {
        if (File::IsDirectoryDescriptor(d)) return PosixFailure(GUEST_EISDIR);
        if (ExceedsTransferLimit(nbytes)) return PosixFailure(GUEST_EINVAL);
        return File::WithIoDescriptor(d, [&](int d) -> std::int64_t {
            if (const int error = PositionedArgumentError(d, false, buf == nullptr && nbytes != 0, offset)) return PosixFailure(error);
            if (FailPosixPositionedGuestSocket(d)) return -1;
            const GuestArena::HostWrite destination(buf, nbytes);
            if (!destination.Open()) return PosixFailure(GUEST_EFAULT);
            if (const auto random = File::ReadRandomDevice(d, buf, nbytes)) return *random < 0 ? PosixFailure(static_cast<int>(-*random)) : *random;
            if (const auto archived = File::ReadArchivedFile(d, buf, nbytes, &offset)) return *archived < 0 ? PosixFailure(SceErrorFromErrno(static_cast<int>(-*archived)) & 0xffff) : *archived;
            char empty = 0;
            const auto result = NativePread(d, buf == nullptr ? &empty : buf, nbytes, offset);
            return result < 0 ? PosixFailure(SceErrorFromErrno(errno) & 0xffff) : result;
        });
    });
}

int64_t APS5_VABI pwrite_nid_disambig1_nid_postfix(int d, const void* buf, size_t nbytes, int64_t offset) {
    return PosixPwrite_nid_no_patch(d, buf, nbytes, offset);
}

std::int64_t PosixPwrite_nid_no_patch(int d, const void* buf, std::size_t nbytes, std::int64_t offset) {
    if (File::IsVirtualDirectoryDescriptor(d)) return PosixFailure(GUEST_EISDIR);
    if (ExceedsTransferLimit(nbytes)) return PosixFailure(GUEST_EINVAL);
    if (const int error = PositionedArgumentError(d, true, buf == nullptr && nbytes != 0, offset)) return PosixFailure(error);
    if (FailPosixPositionedGuestSocket(d)) return -1;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(buf, nbytes);
    char empty = 0;
    const auto result = NativePwrite(d, buf == nullptr ? &empty : buf, nbytes, offset);
    return result < 0 ? PosixFailure(SceErrorFromErrno(errno) & 0xffff) : result;
}

int64_t APS5_VABI read_nid_postfix(int d, void* buf, uint64_t nbytes) {
    return ThreadCancel::Io([&]() -> std::int64_t {
        if (ExceedsTransferLimit(nbytes)) return PosixFailure(GUEST_EINVAL);
        return File::WithIoDescriptor(d, [&](int d) -> std::int64_t {
            if (GuestSockets::Transfers(d)) return GuestSockets::Read(d, buf, static_cast<size_t>(nbytes));
            if (const int error = TransferArgumentError(d, buf == nullptr && nbytes != 0)) return PosixFailure(error);
            char emptyBuffer = 0;
            return PosixResult(sceKernelRead(d, buf == nullptr ? &emptyBuffer : buf, static_cast<size_t>(nbytes)));
        });
    });
}

std::int64_t APS5_VABI _read_nid_postfix(int descriptor, void* buffer, std::size_t count) {
    return ThreadCancel::Io([&]() -> std::int64_t {
        if (ExceedsTransferLimit(count)) return PosixFailure(GUEST_EINVAL);
        return File::WithIoDescriptor(descriptor, [&](int descriptor) -> std::int64_t {
            if (GuestSockets::Transfers(descriptor)) return GuestSockets::Read(descriptor, buffer, count);
            if (const int error = TransferArgumentError(descriptor, buffer == nullptr && count != 0)) return PosixFailure(error);
            char emptyBuffer = 0;
            return PosixResult(sceKernelRead(descriptor, buffer == nullptr ? &emptyBuffer : buffer, count));
        });
    });
}

int64_t APS5_VABI write_nid_postfix(int d, const char* str, int64_t size) {
    if (size < 0) return PosixFailure(GUEST_EINVAL);
    if (GuestSockets::Transfers(d)) return GuestSockets::Write(d, str, static_cast<std::size_t>(size));
    if (const int error = TransferArgumentError(d, str == nullptr && size != 0)) return PosixFailure(error);
    const char emptyBuffer = 0;
    return PosixResult(sceKernelWrite(d, str == nullptr ? &emptyBuffer : str, static_cast<size_t>(size)));
}

std::int64_t APS5_VABI _write_nid_postfix(int descriptor, const void* buffer, std::size_t count) {
    if (ExceedsTransferLimit(count)) return PosixFailure(GUEST_EINVAL);
    if (GuestSockets::Transfers(descriptor)) return GuestSockets::Write(descriptor, buffer, count);
    if (const int error = TransferArgumentError(descriptor, buffer == nullptr && count != 0)) return PosixFailure(error);
    const char emptyBuffer = 0;
    return PosixResult(sceKernelWrite(descriptor, buffer == nullptr ? &emptyBuffer : buffer, count));
}

const bool g_libcWriteHookRegistered = (LibcSetGuestWriteHook_nid_no_patch(&_write_nid_postfix), true);

int APS5_VABI stat_nid_postfix(const char* path, FileStat* sb) {
    std::string copy;
    if (const int error = PathError(path, copy)) return PosixFailure(error);
    path = copy.c_str();
    return PosixResult(sceKernelStat(path, sb));
}

int APS5_VABI lstat_nid_postfix(const char* path, FileStat* sb) {
    const int savedErrno = *__error_nid_postfix();
    std::string copy;
    if (const int error = PathError(path, copy)) return PosixFailure(error);
    path = copy.c_str();
    if (File::IsDevicePath(copy)) return stat_nid_postfix(path, sb);
    std::filesystem::path native;
    if (const int error = ResolvePathError_nid_no_patch(path, native, true, true)) return PosixFailure(error);
    FileStat result{};
    if (!File::FillArchivedStat(native, &result) && !File::FillLinkStat(native, &result))
        return PosixResult(SceErrorFromErrno(errno == ENOENT ? NotFoundError_nid_no_patch(native) : errno));
    if (!GuestCopyOut_nid_no_patch(sb, &result, sizeof(result))) return PosixFailure(GUEST_EFAULT);
    *__error_nid_postfix() = savedErrno;
    return 0;
}

int APS5_VABI unlink_nid_postfix(const char* path) {
    std::string copy;
    if (const int error = PathError(path, copy)) return PosixFailure(error);
    path = copy.c_str();
    return PosixResult(sceKernelUnlink(path));
}

int APS5_VABI sceKernelCheckReachability(const char* path) {
    if (path == nullptr) return SCE_KERNEL_ERROR_EINVAL;
    std::string copy;
    if (const int error = CopyGuestPath_nid_no_patch(path, copy)) return SceKernelError(error);
    if (copy.empty()) return SCE_KERNEL_ERROR_ENOENT;
    if (copy.size() > 255) return SCE_KERNEL_ERROR_ENAMETOOLONG;
    if (File::IsDevicePath(copy)) return 0;
    std::filesystem::path native;
    if (const int error = ResolvePathError_nid_no_patch(copy.c_str(), native, true, true)) return SceKernelError(error);
    if (AppArchiveOnly_nid_no_patch(native)) return 0;
#ifdef _WIN32
    std::error_code pathError;
    const auto verbatim = NativeVerbatimPath_nid_no_patch(native, pathError);
    const auto& checkNative = pathError ? native : verbatim;
#else
    const auto& checkNative = native;
#endif
    std::error_code error;
    return std::filesystem::exists(checkNative, error) ? 0 : SCE_KERNEL_ERROR_ENOENT;
}

static int KernelFstat(int d, FileStat* sb) {
    if (sb == nullptr) {
        FileStat ignored{};
        if (const int error = KernelFstat(d, &ignored)) return error;
        return SceErrorFromErrno(GUEST_EFAULT);
    }
    FileStat result{};
    if (KsemStat(d, result)) {
        if (!GuestCopyOut_nid_no_patch(sb, &result, sizeof(result))) return SceErrorFromErrno(GUEST_EFAULT);
        return 0;
    }
    if (IsKqueueDescriptor_nid_no_patch(d)) {
        result.st_mode = 0010000;
        if (!GuestCopyOut_nid_no_patch(sb, &result, sizeof(result))) return SceErrorFromErrno(GUEST_EFAULT);
        return 0;
    }
    if (GuestSockets::Transfers(d)) {
        const int error = GuestSockets::Stat(d, &result);
        if (error != 0) return SceErrorFromErrno(error);
    } else if (!File::FillFileStatFromDescriptor(d, &result)) {
        return SceErrorFromErrno(errno);
    }
    if (!GuestCopyOut_nid_no_patch(sb, &result, sizeof(result))) return SceErrorFromErrno(GUEST_EFAULT);
    return 0;
}

int APS5_VABI sceKernelFstat(int d, FileStat* sb) {
    return File::RunKernelFileCall([&] { return KernelFstat(d, sb); });
}

static int KernelFsync(int fd) {
    if (File::IsVirtualDirectoryDescriptor(fd)) return SceErrorFromErrno(GUEST_EISDIR);
    if (GuestSockets::Transfers(fd) || IsKqueueDescriptor_nid_no_patch(fd) || IsKsemDescriptor(fd) || File::IsSharedMemoryDescriptor_nid_no_patch(fd)) return SceErrorFromErrno(GUEST_EINVAL);
    if (File::IsArchivedFile(fd) || AppArchiveMaterializedDescriptor_nid_no_patch(fd, nullptr)) return 0;
#if defined(_WIN32) || defined(__APPLE__)
    if (NativeSync(fd) != 0) return SceErrorFromErrno(errno);
#else
    if (::fsync(fd) != 0) return SceErrorFromErrno(errno);
#endif
    return 0;
}

int APS5_VABI sceKernelFsync(int fd) {
    return File::RunKernelFileCall([&] { return KernelFsync(fd); });
}

static int KernelFdatasync(int fd) {
    if (File::IsVirtualDirectoryDescriptor(fd)) return SceErrorFromErrno(GUEST_EISDIR);
    if (GuestSockets::Transfers(fd) || IsKqueueDescriptor_nid_no_patch(fd) || IsKsemDescriptor(fd) || File::IsSharedMemoryDescriptor_nid_no_patch(fd)) return SceErrorFromErrno(GUEST_EINVAL);
    if (File::IsArchivedFile(fd) || AppArchiveMaterializedDescriptor_nid_no_patch(fd, nullptr)) return 0;
#if defined(_WIN32) || defined(__APPLE__)
    if (NativeSync(fd) != 0) return SceErrorFromErrno(errno);
#else
    if (::fdatasync(fd) != 0) return SceErrorFromErrno(errno);
#endif
    return 0;
}

int APS5_VABI sceKernelFdatasync(int fd) {
    return File::RunKernelFileCall([&] { return KernelFdatasync(fd); });
}

int APS5_VABI sceKernelWriteThrottlingStatus(std::uint64_t* status) {
    if (status == nullptr) return SceErrorFromErrno(GUEST_EINVAL);
    struct ErrnoRestorer {
        int saved = errno;
        ~ErrnoRestorer() { errno = saved; }
    } errnoRestorer;
    const GuestArena::HostWrite writeGuard(status, 4 * sizeof(*status));
    if (!writeGuard.Open() || !GuestWritable_nid_no_patch(status, 4 * sizeof(*status))) return SceErrorFromErrno(GUEST_EFAULT);
    return SCE_KERNEL_ERROR_ESRCH;
}

#ifdef _WIN32

static int KernelGetdirentries(int fd, char* buf, int nbytes, int64_t* basep) {
    if (GuestSockets::Transfers(fd) || File::IsArchivedFile(fd)) return SceErrorFromErrno(GUEST_EINVAL);
    if (!File::DirectoryDescriptorPath(fd)) {
        if (WithoutParameterHandler([fd] { return ::_get_osfhandle(fd); }) == -1) return SceErrorFromErrno(GUEST_EBADF);
        return SceErrorFromErrno(GUEST_EINVAL);
    }
    if (buf == nullptr) return SceErrorFromErrno(GUEST_EFAULT);
    if (nbytes <= 0) return SceErrorFromErrno(GUEST_EINVAL);
    return File::ReadDirectoryDescriptor(fd, buf, nbytes, basep);
}

#else

static bool InsideApp0(int fd) {
    const int savedErrno = errno;
    const auto directory = File::DirectoryDescriptorPath(fd);
    const bool inside = directory && InsideApp0_nid_no_patch(*directory);
    errno = savedErrno;
    return inside;
}

#ifdef __APPLE__
static unsigned char GuestEntryType(int fd, const struct dirent& entry, bool followLinks) {
    if (entry.d_type != DT_LNK && entry.d_type != DT_UNKNOWN) return entry.d_type;
    if (entry.d_type == DT_LNK && !followLinks) return DT_LNK;
    const int savedErrno = errno;
    struct stat target{};
    const bool found = ::fstatat(fd, entry.d_name, &target, followLinks ? 0 : AT_SYMLINK_NOFOLLOW) == 0;
    errno = savedErrno;
    if (!found) return entry.d_type;
    if (S_ISDIR(target.st_mode)) return DT_DIR;
    if (S_ISREG(target.st_mode)) return DT_REG;
    if (S_ISLNK(target.st_mode)) return DT_LNK;
    return entry.d_type;
}

static int KernelGetdirentries(int fd, char* buf, int nbytes, int64_t* basep) {
    if (GuestSockets::Transfers(fd) || File::IsArchivedFile(fd)) return SceErrorFromErrno(GUEST_EINVAL);
    constexpr std::size_t GuestHeaderBytes = 8;
    constexpr std::size_t GuestMaxName = 255;
    const bool tracked = File::IsDirectoryDescriptor(fd);
    struct stat status{};
    if (!tracked && ::fstat(fd, &status) != 0) return SceErrorFromErrno(errno);
    if (!tracked && !S_ISDIR(status.st_mode)) return SceErrorFromErrno(GUEST_EINVAL);
    if (buf == nullptr) return SceErrorFromErrno(GUEST_EFAULT);
    if (nbytes <= 0) return SceErrorFromErrno(GUEST_EINVAL);
    if (tracked) return File::ReadDirectoryDescriptor(fd, buf, nbytes, basep);
    const off_t base = ::lseek(fd, 0, SEEK_CUR);
    if (base < 0) return SceErrorFromErrno(errno);
    if (::lseek(fd, 0, SEEK_SET) < 0) return SceErrorFromErrno(errno);
    std::vector<char> listing;
    for (;;) {
        constexpr std::size_t Chunk = 64 * 1024;
        const auto start = listing.size();
        listing.resize(start + Chunk);
        off_t position = 0;
        const auto read = ::__getdirentries64(fd, listing.data() + start, Chunk, &position);
        if (read < 0) {
            const int error = errno;
            ::lseek(fd, base, SEEK_SET);
            return SceErrorFromErrno(error);
        }
        listing.resize(start + static_cast<std::size_t>(read));
        if (read == 0) break;
    }
    const bool followLinks = InsideApp0(fd);
    std::string staged;
    std::size_t written = 0;
    const auto finish = [&](off_t resumeAt, int result) {
        const auto guestBase = static_cast<int64_t>(base);
        if ((written != 0 && !GuestCopyOut_nid_no_patch(buf, staged.data(), written)) ||
            (basep != nullptr && !GuestCopyOut_nid_no_patch(basep, &guestBase, sizeof(guestBase)))) {
            ::lseek(fd, base, SEEK_SET);
            return SceErrorFromErrno(GUEST_EFAULT);
        }
        if (::lseek(fd, resumeAt, SEEK_SET) < 0) return SceErrorFromErrno(errno);
        return result;
    };
    off_t index = 0;
    for (std::size_t offset = 0; offset < listing.size(); ++index) {
        const auto* entry = reinterpret_cast<const struct dirent*>(listing.data() + offset);
        if (entry->d_reclen == 0) break;
        offset += entry->d_reclen;
        if (index < base) continue;
        const auto nameLength = std::strlen(entry->d_name);
        const auto record = (GuestHeaderBytes + nameLength + 1 + 3) & ~std::size_t{3};
        if (nameLength > GuestMaxName || written + record > static_cast<std::size_t>(nbytes)) {
            if (written != 0) return finish(index, static_cast<int>(written));
            return finish(index, nameLength > GuestMaxName ? static_cast<int>(0x80020000u | GUEST_ENAMETOOLONG) : SceErrorFromErrno(GUEST_EINVAL));
        }
        staged.resize(written + record);
        char* out = staged.data() + written;
        const auto fileNumber = static_cast<std::uint32_t>(entry->d_ino);
        const auto recordLength = static_cast<std::uint16_t>(record);
        const auto nameBytes = static_cast<std::uint8_t>(nameLength);
        std::memcpy(out, &fileNumber, sizeof(fileNumber));
        std::memcpy(out + 4, &recordLength, sizeof(recordLength));
        out[6] = static_cast<char>(GuestEntryType(fd, *entry, followLinks));
        out[7] = static_cast<char>(nameBytes);
        std::memcpy(out + GuestHeaderBytes, entry->d_name, nameLength);
        written += record;
    }
    return finish(index, static_cast<int>(written));
}
#else
static unsigned char GuestEntryType(int fd, const struct dirent64& entry, bool followLinks) {
    if (entry.d_type != DT_LNK && entry.d_type != DT_UNKNOWN) return entry.d_type;
    if (entry.d_type == DT_LNK && !followLinks) return DT_LNK;
    const int savedErrno = errno;
    struct stat target{};
    const bool found = ::fstatat(fd, entry.d_name, &target, followLinks ? 0 : AT_SYMLINK_NOFOLLOW) == 0;
    errno = savedErrno;
    if (!found) return entry.d_type;
    if (S_ISDIR(target.st_mode)) return DT_DIR;
    if (S_ISREG(target.st_mode)) return DT_REG;
    if (S_ISLNK(target.st_mode)) return DT_LNK;
    return entry.d_type;
}

static int KernelGetdirentries(int fd, char* buf, int nbytes, int64_t* basep) {
    if (GuestSockets::Transfers(fd) || File::IsArchivedFile(fd)) return SceErrorFromErrno(GUEST_EINVAL);
    constexpr std::size_t GuestHeaderBytes = 8;
    constexpr std::size_t GuestMaxName = 255;
    const bool tracked = File::IsDirectoryDescriptor(fd);
    struct stat status{};
    if (!tracked && ::fstat(fd, &status) != 0) return SceErrorFromErrno(errno);
    if (!tracked && !S_ISDIR(status.st_mode)) return SceErrorFromErrno(GUEST_EINVAL);
    if (buf == nullptr) return SceErrorFromErrno(GUEST_EFAULT);
    if (nbytes <= 0) return SceErrorFromErrno(GUEST_EINVAL);
    if (tracked) return File::ReadDirectoryDescriptor(fd, buf, nbytes, basep);
    const off_t base = ::lseek(fd, 0, SEEK_CUR);
    if (base < 0) return SceErrorFromErrno(errno);
    constexpr std::size_t MaxHostChunk = 64 * 1024;
    std::vector<char> host(std::min(std::max(static_cast<std::size_t>(nbytes), std::size_t{4096}), MaxHostChunk));
#ifdef __EMSCRIPTEN__
    const auto read = ::getdents(fd, reinterpret_cast<struct dirent*>(host.data()), host.size());
#else
    const auto read = ::syscall(SYS_getdents64, fd, host.data(), host.size());
#endif
    if (read < 0) return SceErrorFromErrno(errno);
    off_t resume = base;
    const bool followLinks = InsideApp0(fd);
    std::string staged;
    std::size_t written = 0;
    const auto finish = [&](off_t resumeAt, int result) {
        const auto guestBase = static_cast<int64_t>(base);
        if ((written != 0 && !GuestCopyOut_nid_no_patch(buf, staged.data(), written)) ||
            (basep != nullptr && !GuestCopyOut_nid_no_patch(basep, &guestBase, sizeof(guestBase)))) {
            ::lseek(fd, base, SEEK_SET);
            return SceErrorFromErrno(GUEST_EFAULT);
        }
        if (::lseek(fd, resumeAt, SEEK_SET) < 0) return SceErrorFromErrno(errno);
        return result;
    };
    for (long offset = 0; offset < read;) {
        const auto* entry = reinterpret_cast<const struct dirent64*>(host.data() + offset);
        const auto nameLength = std::strlen(entry->d_name);
        const auto record = (GuestHeaderBytes + nameLength + 1 + 3) & ~std::size_t{3};
        if (nameLength > GuestMaxName || written + record > static_cast<std::size_t>(nbytes)) {
            if (written != 0) return finish(resume, static_cast<int>(written));
            return finish(resume, nameLength > GuestMaxName ? static_cast<int>(0x80020000u | GUEST_ENAMETOOLONG) : SceErrorFromErrno(GUEST_EINVAL));
        }
        staged.resize(written + record);
        char* out = staged.data() + written;
        const auto fileNumber = static_cast<std::uint32_t>(entry->d_ino);
        const auto recordLength = static_cast<std::uint16_t>(record);
        const auto nameBytes = static_cast<std::uint8_t>(nameLength);
        std::memcpy(out, &fileNumber, sizeof(fileNumber));
        std::memcpy(out + 4, &recordLength, sizeof(recordLength));
        out[6] = static_cast<char>(GuestEntryType(fd, *entry, followLinks));
        out[7] = static_cast<char>(nameBytes);
        std::memcpy(out + GuestHeaderBytes, entry->d_name, nameLength);
        written += record;
        resume = entry->d_off;
        offset += entry->d_reclen;
    }
    return finish(resume, static_cast<int>(written));
}
#endif

#endif

int APS5_VABI sceKernelGetdirentries(int fd, char* buf, int nbytes, int64_t* basep) {
    return File::RunKernelFileCall([&] { return KernelGetdirentries(fd, buf, nbytes, basep); });
}

int APS5_VABI sceKernelGetdents(int fd, char* buf, int nbytes) {
    return sceKernelGetdirentries(fd, buf, nbytes, nullptr);
}

int APS5_VABI getdirentries_nid_postfix(int fd, char* buf, int nbytes, int64_t* basep) {
    return PosixResult(sceKernelGetdirentries(fd, buf, nbytes, basep));
}

int APS5_VABI _getdirentries_nid_postfix(int fd, char* buf, int nbytes, int64_t* basep) {
    return getdirentries_nid_postfix(fd, buf, nbytes, basep);
}

int APS5_VABI getdents_nid_postfix(int fd, char* buf, int nbytes) {
    return PosixResult(sceKernelGetdents(fd, buf, nbytes));
}

static int KernelMkdir(const char* path, uint16_t mode) {
    (void)mode;
    std::string copy;
    if (const int error = CopyGuestPath_nid_no_patch(path, copy)) return SceKernelError(error);
    path = copy.c_str();
    if (copy.empty()) return SceErrorFromErrno(GUEST_ENOENT);
    std::filesystem::path native;
    if (const int error = ResolvePathError_nid_no_patch(path, native, false, true)) return SceKernelError(error);
    while (!native.has_filename() && native.has_relative_path()) native = native.parent_path();
    if (const int archived = ArchivedMkdirError(native)) return SceErrorFromErrno(archived);
#ifdef _WIN32
    std::error_code pathError;
    const auto verbatimNative = NativeVerbatimPath_nid_no_patch(native, pathError, WindowsMaxDirectoryPathLength);
    const auto& targetNative = pathError ? native : verbatimNative;
#else
    const auto& targetNative = native;
#endif
    std::error_code error;
    if (std::filesystem::exists(targetNative, error)) return SceErrorFromErrno(GUEST_EEXIST);
    if (const int failure = PathLookupFailure(error)) return failure;
    if (!std::filesystem::is_directory(WithoutTrailingSeparator(targetNative).parent_path(), error)) {
#ifdef _WIN32
        if (File::WindowsSymbolicLinkLoop(WithoutTrailingSeparator(targetNative).parent_path())) return SceKernelError(GUEST_ELOOP);
#endif
        return SceErrorFromErrno(HasNonDirectoryPrefix(targetNative) ? GUEST_ENOTDIR : GUEST_ENOENT);
    }
    if (!std::filesystem::create_directory(targetNative, error)) return SceErrorFromErrno(error.value() ? error.value() : GUEST_EEXIST);
#ifdef _WIN32
    if (const int failure = StoreCreatedDirectoryMode(targetNative, mode)) return SceErrorFromErrno(failure);
#endif
    RecordWrittenPath_nid_no_patch(native);
    return 0;
}

int APS5_VABI sceKernelMkdir(const char* path, uint16_t mode) {
    return File::RunKernelFileCall([&] { return KernelMkdir(path, mode); });
}

static int CopyIovecs(const KernelIovec* iov, int iovcnt, std::vector<KernelIovec>& vectors) {
    if (iovcnt < 0 || iovcnt > KERNEL_IOV_MAX) return SceErrorFromErrno(GUEST_EINVAL);
    if (iovcnt == 0) return 0;
    const auto bytes = static_cast<std::size_t>(iovcnt) * sizeof(KernelIovec);
    const auto address = reinterpret_cast<std::uintptr_t>(iov);
    if (address == 0 || bytes > UINTPTR_MAX - address) return SceErrorFromErrno(GUEST_EFAULT);
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(iov, bytes);
    vectors.resize(static_cast<std::size_t>(iovcnt));
#ifdef _WIN32
    SIZE_T copied = 0;
    if (!ReadProcessMemory(GetCurrentProcess(), iov, vectors.data(), bytes, &copied) || copied != bytes) return SceErrorFromErrno(GUEST_EFAULT);
#elif defined(__linux__)
    iovec local{vectors.data(), bytes};
    iovec remote{const_cast<KernelIovec*>(iov), bytes};
    const int saved = errno;
    const auto copied = ::process_vm_readv(::getpid(), &local, 1, &remote, 1, 0);
    if (copied < 0 && errno != EFAULT) throw std::runtime_error("iovec: process_vm_readv failed with errno " + std::to_string(errno));
    errno = saved;
    if (copied < 0 || static_cast<std::size_t>(copied) != bytes) return SceErrorFromErrno(GUEST_EFAULT);
#elif defined(__APPLE__)
    mach_vm_size_t copied = 0;
    if (::mach_vm_read_overwrite(::mach_task_self(), reinterpret_cast<mach_vm_address_t>(iov), bytes,
            reinterpret_cast<mach_vm_address_t>(vectors.data()), &copied) != KERN_SUCCESS || copied != bytes) return SceErrorFromErrno(GUEST_EFAULT);
#else
    throw std::runtime_error("iovec: checked guest copies are not implemented on this host");
#endif
    std::size_t total = 0;
    for (const auto& vector : vectors) {
        if (vector.length > static_cast<std::size_t>(std::numeric_limits<std::int64_t>::max()) - total) return SceErrorFromErrno(GUEST_EINVAL);
        total += vector.length;
    }
    return 0;
}

static std::int64_t ReadRandomIovecs(int d, const KernelIovec* iov, int iovcnt) {
    std::int64_t total = 0;
    for (int i = 0; i < iovcnt; ++i) {
        const auto random = File::ReadRandomDevice(d, iov[i].base, iov[i].length);
        if (!random) return SceErrorFromErrno(GUEST_EBADF);
        if (*random < 0) return SceErrorFromErrno(static_cast<int>(-*random));
        total += *random;
    }
    return total;
}

static bool OpenIovecs(const KernelIovec* iov, int iovcnt, std::deque<GuestArena::HostWrite>& destinations) {
    for (int i = 0; i < iovcnt; ++i) {
        if (!destinations.emplace_back(iov[i].base, iov[i].length).Open()) return false;
    }
    return true;
}

static std::int64_t KqueueIovecsResult(const KernelIovec* iov, int iovcnt, bool write) {
    const bool empty = std::none_of(iov, iov + iovcnt, [](const KernelIovec& vector) { return vector.length != 0; });
    return write || !empty ? SCE_KERNEL_ERROR_EOPNOTSUPP : 0;
}

static void PrepareWriteIovecs(const KernelIovec* iov, int iovcnt) {
    for (int i = 0; i < iovcnt; ++i) GuestArena::GuestArenaPrepareHostRead_nid_no_patch(iov[i].base, iov[i].length);
}

#ifdef _WIN32

static int64_t KernelPread(int d, void* buf, size_t nbytes, int64_t offset) {
    if (File::IsDirectoryDescriptor(d)) return SceErrorFromErrno(GUEST_EISDIR);
    if (const int error = PositionedArgumentError(d, false, buf == nullptr && nbytes != 0, offset)) return SceErrorFromErrno(error);
    if (const auto error = PositionedGuestSocketError(d); error != 0) return error;
    const GuestArena::HostWrite destination(buf, nbytes);
    if (!destination.Open()) return SceErrorFromErrno(GUEST_EFAULT);
    if (const auto random = File::ReadRandomDevice(d, buf, nbytes)) return *random < 0 ? SceErrorFromErrno(static_cast<int>(-*random)) : *random;
    if (const auto archived = File::ReadArchivedFile(d, buf, nbytes, &offset)) return *archived < 0 ? SceErrorFromErrno(static_cast<int>(-*archived)) : *archived;
    char empty = 0;
    const auto result = NativePread(d, nbytes == 0 && buf == nullptr ? &empty : buf, nbytes, offset);
    return result < 0 ? SceErrorFromErrno(errno) : result;
}

static int64_t KernelPwrite(int d, const void* buf, size_t nbytes, int64_t offset) {
    if (File::IsVirtualDirectoryDescriptor(d)) return SceErrorFromErrno(GUEST_EISDIR);
    if (const int error = PositionedArgumentError(d, true, buf == nullptr && nbytes != 0, offset)) return SceErrorFromErrno(error);
    if (const auto error = PositionedGuestSocketError(d); error != 0) return error;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(buf, nbytes);
    char empty = 0;
    const auto result = NativePwrite(d, nbytes == 0 && buf == nullptr ? &empty : buf, nbytes, offset);
    return result < 0 ? SceErrorFromErrno(errno) : result;
}

static std::int64_t TransferIovecs(int d, const KernelIovec* guestIov, int iovcnt, const std::int64_t* offset, bool write) {
    if (write ? File::IsVirtualDirectoryDescriptor(d) : File::IsDirectoryDescriptor(d)) return SceErrorFromErrno(GUEST_EISDIR);
    std::vector<KernelIovec> vectors;
    if (const int error = CopyIovecs(guestIov, iovcnt, vectors)) return error;
    const auto* iov = vectors.data();
    if (offset != nullptr) {
        if (const int error = PositionedArgumentError(d, write, false, *offset)) return SceErrorFromErrno(error);
    }
    if (offset == nullptr && (IsKqueueDescriptor_nid_no_patch(d) || IsKsemDescriptor(d))) return KqueueIovecsResult(iov, iovcnt, write);
    std::size_t total = 0;
    for (int i = 0; i < iovcnt; ++i) {
        if (iov[i].base == nullptr && iov[i].length != 0) return SceErrorFromErrno(GUEST_EFAULT);
        total += iov[i].length;
    }
    if (offset != nullptr) {
        if (const auto error = PositionedGuestSocketError(d); error != 0) return error;
    }
    std::deque<GuestArena::HostWrite> destinations;
    if (!write && !OpenIovecs(iov, iovcnt, destinations)) return SceErrorFromErrno(GUEST_EFAULT);
    if (offset == nullptr && GuestSockets::Transfers(d)) {
        const auto result = write ? GuestSockets::Writev(d, reinterpret_cast<const GuestSockets::Iovec*>(iov), iovcnt)
                                  : GuestSockets::Readv(d, reinterpret_cast<const GuestSockets::Iovec*>(iov), iovcnt);
        return result < 0 ? SceKernelError(*__error_nid_postfix()) : result;
    }
    if (write) PrepareWriteIovecs(iov, iovcnt);
    if (!write && File::IsRandomDevice(d)) return ReadRandomIovecs(d, iov, iovcnt);
    if (!write) {
        if (const auto archived = File::ReadArchivedIovecs(d, iov, iovcnt, offset)) return *archived < 0 ? SceErrorFromErrno(static_cast<int>(-*archived)) : *archived;
    }
    auto positioned = File::IoPositionedTransfer(d);
    if (!positioned) return SceErrorFromErrno(errno);
    const File::WriteSync sync(write ? d : -1);
    File::OpenPipe pipe(d, *positioned);
    if (total == 0) {
        char none = 0;
        const auto result = offset != nullptr ? NativePositionedTransfer(d, &none, 0, *offset, write) : NativeTransferBuffer(d, &none, 0, write, pipe);
        return result < 0 ? SceErrorFromErrno(errno) : 0;
    }
    if (!write && offset == nullptr && File::IsDirectoryDescriptor(d)) return SceErrorFromErrno(GUEST_EISDIR);
    if (write && iovcnt > 1 && total <= static_cast<std::size_t>(std::numeric_limits<int>::max()) && (File::Appends(d) || (pipe && total <= File::PipeAtomicBytes))) {
        std::vector<char> gathered(total);
        std::size_t gatheredOffset = 0;
        for (int i = 0; i < iovcnt; ++i) {
            if (iov[i].length == 0) continue;
            SIZE_T copied = 0;
            if (!ReadProcessMemory(GetCurrentProcess(), iov[i].base, gathered.data() + gatheredOffset, iov[i].length, &copied) || copied != iov[i].length) {
                return SceErrorFromErrno(GUEST_EFAULT);
            }
            gatheredOffset += iov[i].length;
        }
        const auto result = offset != nullptr ? NativePositionedTransfer(d, gathered.data(), gathered.size(), *offset, true)
                                              : NativeTransferBuffer(d, gathered.data(), gathered.size(), true, pipe);
        return result < 0 ? SceErrorFromErrno(errno) : result;
    }
    const bool whole = write || offset != nullptr || NativeIsDisk(d);
    std::int64_t done = 0;
    for (int i = 0; i < iovcnt; ++i) {
        auto* base = static_cast<char*>(iov[i].base);
        for (std::size_t position = 0; position < iov[i].length;) {
            const auto chunk = std::min<std::size_t>(iov[i].length - position, std::numeric_limits<int>::max());
            const auto result = offset != nullptr ? NativePositionedTransfer(d, base + position, chunk, static_cast<std::int64_t>(static_cast<std::uint64_t>(*offset) + static_cast<std::uint64_t>(done)), write) : NativeTransferBuffer(d, base + position, chunk, write, pipe);
            if (result < 0) return done != 0 ? done : SceErrorFromErrno(errno);
            done += result;
            position += static_cast<std::size_t>(result);
            if (static_cast<std::size_t>(result) < chunk || (!whole && !(pipe ? pipe.HasData() : NativePipeHasData(d)))) return done;
        }
    }
    return done;
}

static int64_t KernelReadv(int d, const KernelIovec* iov, int iovcnt) {
    if (File::IsDirectoryDescriptor(d)) return SceErrorFromErrno(GUEST_EISDIR);
    return TransferIovecs(d, iov, iovcnt, nullptr, false);
}

static int64_t KernelWritev(int d, const KernelIovec* iov, int iovcnt) {
    if (File::IsVirtualDirectoryDescriptor(d)) return SceErrorFromErrno(GUEST_EISDIR);
    return TransferIovecs(d, iov, iovcnt, nullptr, true);
}

static int64_t KernelPreadv(int d, const KernelIovec* iov, int iovcnt, int64_t offset) {
    if (File::IsDirectoryDescriptor(d)) return SceErrorFromErrno(GUEST_EISDIR);
    return TransferIovecs(d, iov, iovcnt, &offset, false);
}

static int64_t KernelPwritev(int d, const KernelIovec* iov, int iovcnt, int64_t offset) {
    if (File::IsVirtualDirectoryDescriptor(d)) return SceErrorFromErrno(GUEST_EISDIR);
    return TransferIovecs(d, iov, iovcnt, &offset, true);
}

#else

static int64_t KernelPread(int d, void* buf, size_t nbytes, int64_t offset) {
    if (File::IsDirectoryDescriptor(d)) return SceErrorFromErrno(GUEST_EISDIR);
    if (const int error = PositionedArgumentError(d, false, buf == nullptr && nbytes != 0, offset)) return SceErrorFromErrno(error);
    if (const auto error = PositionedGuestSocketError(d); error != 0) return error;
    const GuestArena::HostWrite destination(buf, nbytes);
    if (!destination.Open()) return SceErrorFromErrno(GUEST_EFAULT);
    if (const auto random = File::ReadRandomDevice(d, buf, nbytes)) return *random < 0 ? SceErrorFromErrno(static_cast<int>(-*random)) : *random;
    if (const auto archived = File::ReadArchivedFile(d, buf, nbytes, &offset)) return *archived < 0 ? SceErrorFromErrno(static_cast<int>(-*archived)) : *archived;
    const auto result = NativePread(d, buf, nbytes, offset);
    return result < 0 ? SceErrorFromErrno(errno) : result;
}

static int64_t KernelPwrite(int d, const void* buf, size_t nbytes, int64_t offset) {
    if (File::IsVirtualDirectoryDescriptor(d)) return SceErrorFromErrno(GUEST_EISDIR);
    if (const int error = PositionedArgumentError(d, true, buf == nullptr && nbytes != 0, offset)) return SceErrorFromErrno(error);
    if (const auto error = PositionedGuestSocketError(d); error != 0) return error;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(buf, nbytes);
    const auto result = NativePwrite(d, buf, nbytes, offset);
    return result < 0 ? SceErrorFromErrno(errno) : result;
}

#ifdef __APPLE__
static std::int64_t EmptyIovecsResult(int d, bool write, bool positioned) {
    const int flags = ::fcntl(d, F_GETFL);
    if (flags < 0) return SceErrorFromErrno(errno);
    if ((flags & O_ACCMODE) == (write ? O_RDONLY : O_WRONLY)) return SceErrorFromErrno(EBADF);
    if (positioned && ::lseek(d, 0, SEEK_CUR) < 0) return SceErrorFromErrno(errno);
    return 0;
}
#endif

static int64_t KernelReadv(int d, const KernelIovec* guestIov, int iovcnt) {
    if (File::IsDirectoryDescriptor(d)) return SceErrorFromErrno(GUEST_EISDIR);
    std::vector<KernelIovec> vectors;
    if (const int error = CopyIovecs(guestIov, iovcnt, vectors)) return error;
    const auto* iov = vectors.data();
    if (IsKqueueDescriptor_nid_no_patch(d) || IsKsemDescriptor(d)) return KqueueIovecsResult(iov, iovcnt, false);
    std::deque<GuestArena::HostWrite> destinations;
    if (!OpenIovecs(iov, iovcnt, destinations)) return SceErrorFromErrno(GUEST_EFAULT);
    if (GuestSockets::Transfers(d)) {
        const auto result = GuestSockets::Readv(d, reinterpret_cast<const GuestSockets::Iovec*>(iov), iovcnt);
        return result < 0 ? SceKernelError(*__error_nid_postfix()) : result;
    }
    if (File::IsRandomDevice(d)) return ReadRandomIovecs(d, iov, iovcnt);
    if (const auto archived = File::ReadArchivedIovecs(d, iov, iovcnt, nullptr)) return *archived < 0 ? SceErrorFromErrno(static_cast<int>(-*archived)) : *archived;
#ifdef __APPLE__
    if (iovcnt == 0) return EmptyIovecsResult(d, false, false);
    const auto appending = File::LockAppendingTransfer(d);
#endif
    const auto parts = File::TransferInParts(d, NativeIovecs(iov), iovcnt, nullptr, false);
    const auto result = parts == -2 ? ThreadCancel::Native([&] { return ::readv(d, NativeIovecs(iov), iovcnt); }) : parts;
    return result < 0 ? SceErrorFromErrno(errno) : result;
}

static int64_t KernelWritev(int d, const KernelIovec* guestIov, int iovcnt) {
    if (File::IsVirtualDirectoryDescriptor(d)) return SceErrorFromErrno(GUEST_EISDIR);
    std::vector<KernelIovec> vectors;
    if (const int error = CopyIovecs(guestIov, iovcnt, vectors)) return error;
    const auto* iov = vectors.data();
    if (IsKqueueDescriptor_nid_no_patch(d) || IsKsemDescriptor(d)) return KqueueIovecsResult(iov, iovcnt, true);
    if (GuestSockets::Transfers(d)) {
        const auto result = GuestSockets::Writev(d, reinterpret_cast<const GuestSockets::Iovec*>(iov), iovcnt);
        return result < 0 ? SceKernelError(*__error_nid_postfix()) : result;
    }
    const File::WriteSync sync(d);
    PrepareWriteIovecs(iov, iovcnt);
    const auto sharedResult = File::WritevSharedMemory_nid_no_patch(d, NativeIovecs(iov), iovcnt);
    if (sharedResult != -2) return sharedResult < 0 ? SceErrorFromErrno(errno) : sharedResult;
#ifdef __APPLE__
    if (iovcnt == 0) return EmptyIovecsResult(d, true, false);
    const auto appending = File::LockAppendingTransfer(d);
#endif
    const auto parts = File::TransferInParts(d, NativeIovecs(iov), iovcnt, nullptr, true);
    const auto result = parts == -2 ? static_cast<std::int64_t>(::writev(d, NativeIovecs(iov), iovcnt)) : parts;
    return result < 0 ? SceErrorFromErrno(errno) : result;
}

static int64_t KernelPreadv(int d, const KernelIovec* guestIov, int iovcnt, int64_t offset) {
    if (File::IsDirectoryDescriptor(d)) return SceErrorFromErrno(GUEST_EISDIR);
    std::vector<KernelIovec> vectors;
    if (const int error = CopyIovecs(guestIov, iovcnt, vectors)) return error;
    const auto* iov = vectors.data();
    if (const int error = PositionedArgumentError(d, false, false, offset)) return SceErrorFromErrno(error);
    if (const auto error = PositionedGuestSocketError(d); error != 0) return error;
    std::deque<GuestArena::HostWrite> destinations;
    if (!OpenIovecs(iov, iovcnt, destinations)) return SceErrorFromErrno(GUEST_EFAULT);
    if (File::IsRandomDevice(d)) return ReadRandomIovecs(d, iov, iovcnt);
    if (const auto archived = File::ReadArchivedIovecs(d, iov, iovcnt, &offset)) return *archived < 0 ? SceErrorFromErrno(static_cast<int>(-*archived)) : *archived;
#ifdef __APPLE__
    if (iovcnt == 0) return EmptyIovecsResult(d, false, true);
#endif
    const auto parts = File::TransferInParts(d, NativeIovecs(iov), iovcnt, &offset, false);
    const auto result = parts == -2 ? ThreadCancel::Native([&] { return ::preadv(d, NativeIovecs(iov), iovcnt, static_cast<off_t>(offset)); }) : parts;
    return result < 0 ? SceErrorFromErrno(errno) : result;
}

static int64_t KernelPwritev(int d, const KernelIovec* guestIov, int iovcnt, int64_t offset) {
    if (File::IsVirtualDirectoryDescriptor(d)) return SceErrorFromErrno(GUEST_EISDIR);
    std::vector<KernelIovec> vectors;
    if (const int error = CopyIovecs(guestIov, iovcnt, vectors)) return error;
    const auto* iov = vectors.data();
    if (const int error = PositionedArgumentError(d, true, false, offset)) return SceErrorFromErrno(error);
    if (const auto error = PositionedGuestSocketError(d); error != 0) return error;
    const File::WriteSync sync(d);
    PrepareWriteIovecs(iov, iovcnt);
    const auto sharedResult = File::PwritevSharedMemory_nid_no_patch(d, NativeIovecs(iov), iovcnt, offset);
    if (sharedResult != -2) return sharedResult < 0 ? SceErrorFromErrno(errno) : sharedResult;
#ifdef __APPLE__
    if (iovcnt == 0) return EmptyIovecsResult(d, true, true);
    if (const auto appended = File::WritevAtEnd(d, NativeIovecs(iov), iovcnt); appended != -2) return appended < 0 ? SceErrorFromErrno(errno) : appended;
#endif
    const auto parts = File::TransferInParts(d, NativeIovecs(iov), iovcnt, &offset, true);
    const auto result = parts == -2 ? static_cast<std::int64_t>(::pwritev(d, NativeIovecs(iov), iovcnt, static_cast<off_t>(offset))) : parts;
    return result < 0 ? SceErrorFromErrno(errno) : result;
}

#endif

int64_t APS5_VABI sceKernelPread(int d, void* buf, size_t nbytes, int64_t offset) {
    return File::RunKernelFileCall([&] { return ExceedsTransferLimit(nbytes) ? SceErrorFromErrno(GUEST_EINVAL) : KernelPread(d, buf, nbytes, offset); });
}

int64_t APS5_VABI sceKernelPwrite(int d, const void* buf, size_t nbytes, int64_t offset) {
    return File::RunKernelFileCall([&] { return ExceedsTransferLimit(nbytes) ? SceErrorFromErrno(GUEST_EINVAL) : KernelPwrite(d, buf, nbytes, offset); });
}

int64_t APS5_VABI sceKernelReadv(int d, const KernelIovec* iov, int iovcnt) {
    QueueReadyNotesOfWatchedKqueues(static_cast<std::uintptr_t>(d));
    return File::RunKernelFileCall([&] { return KernelReadv(d, iov, iovcnt); });
}

int64_t APS5_VABI sceKernelWritev(int d, const KernelIovec* iov, int iovcnt) {
    return File::RunKernelFileCall([&] { return KernelWritev(d, iov, iovcnt); });
}

int64_t APS5_VABI sceKernelPreadv(int d, const KernelIovec* iov, int iovcnt, int64_t offset) {
    return File::RunKernelFileCall([&] { return KernelPreadv(d, iov, iovcnt, offset); });
}

int64_t APS5_VABI sceKernelPwritev(int d, const KernelIovec* iov, int iovcnt, int64_t offset) {
    return File::RunKernelFileCall([&] { return KernelPwritev(d, iov, iovcnt, offset); });
}

int64_t APS5_VABI preadv_nid_postfix(int d, const KernelIovec* iov, int iovcnt, int64_t offset) {
    return ThreadCancel::Io([&]() -> std::int64_t {
        if (File::IsDirectoryDescriptor(d)) return PosixFailure(GUEST_EISDIR);
        std::vector<KernelIovec> vectors;
        if (const int error = CopyIovecs(iov, iovcnt, vectors)) return PosixFailure(error & 0xffff);
        if (IsKqueueDescriptor_nid_no_patch(d)) return PosixFailure(GUEST_ESPIPE);
        return File::WithIoDescriptor(d, [&](int d) -> std::int64_t {
            const auto result = sceKernelPreadv(d, vectors.data(), iovcnt, offset);
            return result < 0 ? PosixFailure(static_cast<int>(result) & 0xffff) : result;
        });
    });
}

int64_t APS5_VABI pwritev_nid_postfix(int d, const KernelIovec* iov, int iovcnt, int64_t offset) {
    const auto result = sceKernelPwritev(d, iov, iovcnt, offset);
    return result < 0 ? PosixFailure(static_cast<int>(result) & 0xffff) : result;
}

int APS5_VABI sceKernelRename(const char* from, const char* to) {
    return File::RunKernelFileCall([&] {
        if (!from) return SceErrorFromErrno(GUEST_EFAULT);
        const int result = RenameGuestPath_nid_no_patch(from, to);
        return result == 0 ? 0 : SceKernelError(errno);
    });
}

static int KernelRmdir(const char* path) {
    std::string copy;
    if (const int error = CopyGuestPath_nid_no_patch(path, copy)) return SceKernelError(error);
    path = copy.c_str();
    if (copy.empty()) return SceErrorFromErrno(GUEST_ENOENT);
    if (const int dot = RenameDotError_nid_no_patch(path)) return SceKernelError(dot);
    std::filesystem::path native;
    if (const int error = ResolvePathError_nid_no_patch(path, native)) return SceKernelError(error);
#ifdef _WIN32
    std::error_code pathError;
    const auto verbatimNative = NativeVerbatimPath_nid_no_patch(native, pathError, WindowsMaxDirectoryPathLength);
    const auto& targetNative = pathError ? native : verbatimNative;
#else
    const auto& targetNative = native;
#endif
    FileStat linkStatus{};
    if (targetNative.has_filename() && File::FillLinkStat(targetNative, &linkStatus) && (linkStatus.st_mode & 0170000) == 0120000) return SceErrorFromErrno(GUEST_ENOTDIR);
    std::error_code error;
    const auto status = std::filesystem::status(targetNative, error);
    if (const int failure = PathLookupFailure(error)) return failure;
#ifdef _WIN32
    const DWORD attributes = GetFileAttributesW(targetNative.c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        std::string junctionTarget;
        if (File::WindowsSymbolicLink::ReadJunction(targetNative, junctionTarget, "rmdir")) return SceErrorFromErrno(GUEST_ENOTDIR);
    }
#endif
    if (!std::filesystem::is_directory(status)) {
#ifdef _WIN32
        if (File::WindowsSymbolicLinkLoop(WithoutTrailingSeparator(targetNative).parent_path())) return SceKernelError(GUEST_ELOOP);
#endif
        const auto current = std::filesystem::status(WithoutTrailingSeparator(targetNative), error);
        const bool blockedByFile = HasNonDirectoryPrefix(targetNative) || (std::filesystem::exists(current) && !std::filesystem::is_directory(current));
        return SceErrorFromErrno(blockedByFile ? GUEST_ENOTDIR : GUEST_ENOENT);
    }
#ifdef _WIN32
    if (!IsDirectoryEmpty(targetNative)) return SceErrorFromErrno(GUEST_ENOTEMPTY);
    if (const DWORD failure = RemoveEmptyDirectory(targetNative)) {
        if (failure == ERROR_FILE_NOT_FOUND || failure == ERROR_PATH_NOT_FOUND) return SceErrorFromErrno(GUEST_ENOENT);
        return SceErrorFromErrno(failure == ERROR_DIR_NOT_EMPTY && !IsDirectoryEmpty(targetNative) ? GUEST_ENOTEMPTY : GUEST_EIO);
    }
#else
    if (NativeRmdir(targetNative) != 0) return SceErrorFromErrno(errno);
#endif
    RecordWrittenPath_nid_no_patch(native);
    return 0;
}

int APS5_VABI sceKernelRmdir(const char* path) {
    return File::RunKernelFileCall([&] { return KernelRmdir(path); });
}

int APS5_VABI rmdir_nid_postfix(const char* path) {
    std::string copy;
    if (const int error = PathError(path, copy)) return PosixFailure(error);
    path = copy.c_str();
    return PosixResult(sceKernelRmdir(path));
}

}

extern "C" {

static int KernelChmod(const char* path, std::uint16_t mode) {
    std::string copy;
    if (const int error = CopyGuestPath_nid_no_patch(path, copy)) return SceKernelError(error);
    path = copy.c_str();
    if (copy.empty()) return SceErrorFromErrno(GUEST_ENOENT);
    std::filesystem::path native;
    if (const int error = ResolvePathError_nid_no_patch(path, native)) return SceKernelError(error);
    if (ChangeWatchedAttributes(native, std::nullopt, [&] { return NativeChmod(native, mode & 07777); }, true) != 0) return SceErrorFromErrno(errno == ENOENT ? NotFoundError_nid_no_patch(native) : errno);
    return 0;
}

int APS5_VABI sceKernelChmod_nid_postfix(const char* path, std::uint16_t mode) {
    return File::RunKernelFileCall([&] { return KernelChmod(path, mode); });
}

static int KernelLchmod(const char* path, std::uint16_t mode) {
    std::string copy;
    if (const int error = CopyGuestPath_nid_no_patch(path, copy)) return SceKernelError(error);
    if (copy.empty()) return SceErrorFromErrno(GUEST_ENOENT);
    std::filesystem::path native;
    if (const int error = ResolvePathError_nid_no_patch(copy.c_str(), native)) return SceKernelError(error);
    if (ChmodNativeLink_nid_no_patch(native, mode & 0777) != 0) return SceErrorFromErrno(errno == ENOENT ? NotFoundError_nid_no_patch(native) : errno);
    return 0;
}

int APS5_VABI KernelLchmod_nid_no_patch(const char* path, std::uint16_t mode) {
    return File::RunKernelFileCall([&] { return KernelLchmod(path, mode); });
}

static int KernelFchmod(int d, std::uint16_t mode) {
    if (File::IsVirtualDirectoryDescriptor(d)) return SceErrorFromErrno(GUEST_EISDIR);
    if (GuestSockets::Transfers(d) || IsKqueueDescriptor_nid_no_patch(d)) return SceErrorFromErrno(GUEST_EINVAL);
    if (KsemChangeMode(d, mode)) return 0;
    if (IsPipeDescriptor(d)) return SceErrorFromErrno(GUEST_EINVAL);
    File::RefuseArchivedFile(d, "fchmod");
#ifdef _WIN32
    const int sharedMemoryResult = File::SetSharedMemoryMode_nid_no_patch(d, mode);
    if (sharedMemoryResult != -2) return sharedMemoryResult == 0 ? 0 : SceErrorFromErrno(errno);
#endif
    if (ChangeWatchedAttributes(d, std::nullopt, [&] { return NativeFchmod(d, mode & 07777); }, true) != 0) return SceErrorFromErrno(errno);
    return 0;
}

int APS5_VABI sceKernelFchmod(int d, std::uint16_t mode) {
    return File::RunKernelFileCall([&] { return KernelFchmod(d, mode); });
}

int APS5_VABI fchmod_nid_postfix(int d, int mode) {
    return PosixResult(sceKernelFchmod(d, static_cast<std::uint16_t>(mode)));
}

static bool InvalidTimes(const KernelTimeval* times) {
    return times != nullptr && (times[0].tv_usec < 0 || times[0].tv_usec >= 1000000 || times[1].tv_usec < 0 || times[1].tv_usec >= 1000000);
}

static bool CopyInTimes(const KernelTimeval*& times, KernelTimeval (&local)[2]) {
    if (times == nullptr) return true;
    if (!GuestCopyIn_nid_no_patch(local, times, sizeof(local))) return false;
    times = local;
    return true;
}

static int KernelTruncate(const char* path, std::int64_t length) {
    if (length < 0) return SceErrorFromErrno(GUEST_EINVAL);
    std::string copy;
    if (const int error = CopyGuestPath_nid_no_patch(path, copy)) return SceKernelError(error);
    path = copy.c_str();
    if (copy.empty()) return SceErrorFromErrno(GUEST_ENOENT);
    std::filesystem::path native;
    if (const int error = ResolvePathError_nid_no_patch(path, native)) return SceKernelError(error);
    std::error_code error;
    const auto verbatim = NativeVerbatimPath_nid_no_patch(native, error);
    const auto& target = error ? native : verbatim;
    const auto status = std::filesystem::status(target, error);
    if (const int failure = PathLookupFailure(error)) return failure;
    if (!std::filesystem::exists(status)) {
#ifdef _WIN32
        if (File::WindowsSymbolicLinkLoop(target)) return SceKernelError(GUEST_ELOOP);
#endif
        return SceErrorFromErrno(NotFoundError_nid_no_patch(native));
    }
    if (std::filesystem::is_directory(status)) return SceErrorFromErrno(GUEST_EISDIR);
    if (const int failure = ChangeWatchedAttributes(target, length, [&] { return NativeTruncate(target, length); })) {
#ifdef _WIN32
        if (File::WindowsSymbolicLinkLoop(target)) return SceKernelError(GUEST_ELOOP);
#endif
        return SceErrorFromErrno(failure);
    }
    RecordWrittenPath_nid_no_patch(native);
    return 0;
}

int APS5_VABI sceKernelTruncate_nid_postfix(const char* path, std::int64_t length) {
    return File::RunKernelFileCall([&] { return KernelTruncate(path, length); });
}

int APS5_VABI truncate_nid_postfix(const char* path, std::int64_t length) {
    if (length < 0) return PosixFailure(GUEST_EINVAL);
    std::string copy;
    if (const int error = PathError(path, copy)) return PosixFailure(error);
    path = copy.c_str();
    return PosixResult(sceKernelTruncate_nid_postfix(path, length));
}

static int KernelUtimes(const char* path, const KernelTimeval* times) {
    KernelTimeval local[2];
    if (!CopyInTimes(times, local)) return SCE_KERNEL_ERROR_EFAULT;
    if (InvalidTimes(times)) return SCE_KERNEL_ERROR_EINVAL;
    std::string copy;
    if (const int error = CopyGuestPath_nid_no_patch(path, copy)) return SceKernelError(error);
    path = copy.c_str();
    if (copy.empty()) return SceErrorFromErrno(GUEST_ENOENT);
    std::filesystem::path native;
    if (const int error = ResolvePathError_nid_no_patch(path, native)) return SceKernelError(error);
    if (ChangeWatchedAttributes(native, std::nullopt, [&] { return NativeUtimes(native, times); }) != 0) return SceErrorFromErrno(errno == ENOENT ? NotFoundError_nid_no_patch(native) : errno);
    return 0;
}

int APS5_VABI sceKernelUtimes_nid_postfix(const char* path, const KernelTimeval* times) {
    return File::RunKernelFileCall([&] { return KernelUtimes(path, times); });
}

int APS5_VABI utimes_nid_postfix(const char* path, const KernelTimeval* times) {
    KernelTimeval local[2];
    if (!CopyInTimes(times, local)) return PosixFailure(GUEST_EFAULT);
    if (InvalidTimes(times)) return PosixFailure(GUEST_EINVAL);
    std::string copy;
    if (const int error = PathError(path, copy)) return PosixFailure(error);
    path = copy.c_str();
    return PosixResult(sceKernelUtimes_nid_postfix(path, times));
}

int PosixUtimesAt_nid_no_patch(int directory, const char* path, const KernelTimeval* times) {
    KernelTimeval local[2];
    if (!CopyInTimes(times, local)) return PosixFailure(GUEST_EFAULT);
    if (InvalidTimes(times)) return PosixFailure(GUEST_EINVAL);
    std::string copy;
    if (const int error = PathError(path, copy)) return PosixFailure(error);
    path = copy.c_str();
    if (directory == -100 || *path == '/') return utimes_nid_postfix(path, times);
    int error = 0;
    const char* base = GetDirectoryDescriptorPath_nid_no_patch(directory, &error);
    if (!base) return PosixFailure(error);
    std::filesystem::path native;
    if (const int resolveError = ResolvePathInDirectory_nid_no_patch(std::filesystem::path(reinterpret_cast<const char8_t*>(base)), path, native)) return PosixFailure(resolveError);
    if (ChangeWatchedAttributes(native, std::nullopt, [&] { return NativeUtimes(native, times); }) != 0) return PosixFailure(SceErrorFromErrno(errno == ENOENT ? NotFoundError_nid_no_patch(native) : errno) & 0xffff);
    return 0;
}

int APS5_VABI lutimes_nid_postfix(const char* path, const KernelTimeval* times) {
    KernelTimeval local[2];
    if (!CopyInTimes(times, local)) return PosixFailure(GUEST_EFAULT);
    if (InvalidTimes(times)) return PosixFailure(GUEST_EINVAL);
    std::string copy;
    if (const int error = PathError(path, copy)) return PosixFailure(error);
    path = copy.c_str();
    std::filesystem::path native;
    if (const int error = ResolvePathError_nid_no_patch(path, native)) return PosixFailure(error);
    const auto change = [&] { return NativeUtimes(native, times, false); };
#if defined(_WIN32) || defined(__APPLE__)
    const int result = change();
#else
    const int result = File::KeepLinkMode(native, change);
#endif
    if (result != 0) return PosixResult(SceErrorFromErrno(errno == ENOENT ? NotFoundError_nid_no_patch(native) : errno));
    return 0;
}

static int KernelFutimes(int d, const KernelTimeval* times) {
    KernelTimeval local[2];
    if (!CopyInTimes(times, local)) return SCE_KERNEL_ERROR_EFAULT;
    if (File::IsVirtualDirectoryDescriptor(d)) return SceErrorFromErrno(GUEST_EISDIR);
    if (GuestSockets::Transfers(d) || IsKsemDescriptor(d) || File::IsSharedMemoryDescriptor_nid_no_patch(d)) return SceErrorFromErrno(GUEST_EINVAL);
    File::RefuseArchivedFile(d, "futimes");
    if (times != nullptr) {
        for (int i = 0; i < 2; ++i) {
            if (times[i].tv_usec < 0 || times[i].tv_usec >= 1000000) return SceErrorFromErrno(GUEST_EINVAL);
        }
    }
    if (IsKqueueDescriptor_nid_no_patch(d) || NativeIsPipe(d)) return SceErrorFromErrno(GUEST_EINVAL);
    if (ChangeWatchedAttributes(d, std::nullopt, [&] { return NativeFutimes(d, times); }) != 0) return SceErrorFromErrno(errno);
    return 0;
}

int APS5_VABI sceKernelFutimes(int d, const KernelTimeval* times) {
    return File::RunKernelFileCall([&] { return KernelFutimes(d, times); });
}

int APS5_VABI futimes_nid_postfix(int d, const KernelTimeval* times) {
    return PosixResult(sceKernelFutimes(d, times));
}

int APS5_VABI fsync_nid_postfix(int fd) {
    return PosixResult(sceKernelFsync(fd));
}

int APS5_VABI fdatasync_nid_postfix(int fd) {
    return PosixResult(sceKernelFdatasync(fd));
}

int64_t APS5_VABI readv_nid_postfix(int d, const KernelIovec* iov, int iovcnt) {
    return ThreadCancel::Io([&]() -> std::int64_t {
        if (File::IsDirectoryDescriptor(d)) return PosixFailure(GUEST_EISDIR);
        std::vector<KernelIovec> vectors;
        if (const int error = CopyIovecs(iov, iovcnt, vectors)) return PosixFailure(error & 0xffff);
        return File::WithIoDescriptor(d, [&](int d) -> std::int64_t {
            const auto result = sceKernelReadv(d, vectors.data(), iovcnt);
            return result < 0 ? PosixFailure(static_cast<int>(result) & 0xffff) : result;
        });
    });
}

int64_t APS5_VABI writev_nid_postfix(int d, const KernelIovec* iov, int iovcnt) {
    const auto result = sceKernelWritev(d, iov, iovcnt);
    return result < 0 ? PosixFailure(static_cast<int>(result) & 0xffff) : result;
}

int64_t APS5_VABI _readv_nid_postfix(int d, const KernelIovec* iov, int iovcnt) {
    return readv_nid_postfix(d, iov, iovcnt);
}

int64_t APS5_VABI _writev_nid_postfix(int d, const KernelIovec* iov, int iovcnt) {
    return writev_nid_postfix(d, iov, iovcnt);
}

}

int File::TruncateLockedOpen(int descriptor) {
    return GuestFtruncate(descriptor, 0, false);
}
