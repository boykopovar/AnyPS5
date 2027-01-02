#ifndef CORE_LIBS_PRX_LIBKERNEL_FILE_FILE_HPP
#define CORE_LIBS_PRX_LIBKERNEL_FILE_FILE_HPP

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#ifndef _WIN32
#include <sys/uio.h>
#include <unistd.h>
#endif

#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#ifdef _WIN32
#include "prx/libc/include/GuestArena.hpp"
#endif
#include "prx/libc/include/GuestErrno.hpp"

struct KernelStatfs;

extern "C" {

int APS5_VABI sceKernelOpen(const char* path, int flags, std::uint16_t mode);
int APS5_VABI sceKernelClose(int d);
std::int64_t APS5_VABI sceKernelRead(int d, void* buf, std::size_t nbytes);
std::int64_t APS5_VABI sceKernelWrite(int d, const void* buf, std::size_t nbytes);
std::int64_t APS5_VABI sceKernelLseek(int d, std::int64_t offset, int whence);
int PosixStatfs_nid_no_patch(const char* path, KernelStatfs* buf);
bool ArchivePathStatfs_nid_no_patch(const std::filesystem::path& path, KernelStatfs* fs, int* error);
int PosixUtimesAt_nid_no_patch(int directory, const char* path, const KernelTimeval* times);
int APS5_VABI sceKernelStat(const char* path, FileStat* sb);
int APS5_VABI sceKernelUnlink(const char* path);
int APS5_VABI KernelLchmod_nid_no_patch(const char* path, std::uint16_t mode);
int APS5_VABI sceKernelFcntl(int d, int command, ...);
std::int64_t PosixPwrite_nid_no_patch(int d, const void* buf, std::size_t nbytes, std::int64_t offset);
#ifdef _WIN32
std::int64_t NativePositioned_nid_no_patch(int descriptor, void* buf, std::size_t nbytes, std::int64_t offset, bool write);
#endif

}

extern "C" bool DescriptorIsOpen_nid_no_patch(int descriptor);

namespace File {
inline int KernelFileResult(int saved, int result) {
    *__error_nid_postfix() = result < 0 ? (result & 0xffff) : saved;
    return result;
}
inline std::int64_t KernelFileResult(int saved, std::int64_t result) {
    *__error_nid_postfix() = result < 0 ? (static_cast<int>(result) & 0xffff) : saved;
    return result;
}
#ifdef _WIN32
void NoteBrokenPipeWrite();
void RaiseBrokenPipeAfterWrite(bool failed);
#endif
template <typename TCall>
auto RunKernelFileCall(TCall call) {
    const int saved = *__error_nid_postfix();
    const auto result = call();
#ifdef _WIN32
    RaiseBrokenPipeAfterWrite(result < 0);
#endif
    return KernelFileResult(saved, result);
}
#ifdef _WIN32
std::optional<std::filesystem::path> WindowsDescriptorPath_nid_no_patch(int descriptor);
#endif
int HostStandardError();
void ForgetClosedDescriptor(int descriptor);
class PositionedTransferLock {
public:
    explicit PositionedTransferLock(std::shared_ptr<std::mutex> mutex) : _mutex(std::move(mutex)), _lock(*_mutex) {}
    PositionedTransferLock(PositionedTransferLock&&) = default;
    PositionedTransferLock& operator=(PositionedTransferLock&&) = delete;
    void lock() { _lock.lock(); }
    void unlock() { _lock.unlock(); }

private:
    std::shared_ptr<std::mutex> _mutex;
    std::unique_lock<std::mutex> _lock;
};
[[nodiscard]] PositionedTransferLock LockPositionedTransfer(int descriptor);
void SharePositionedTransfer(int from, int to);
#ifdef _WIN32
std::int64_t WriteAtEnd(int descriptor, const void* buf, std::size_t nbytes);
bool IsDiskHandle(void* handle);
bool RefusesConsoleSource(int descriptor, void* handle, const void* buf, std::size_t nbytes);
template <typename TTransfer>
int TransferDescriptor(void* handle, TTransfer transfer) {
    int result = 0;
    GuestArena::RetryWhileReplaced([&] {
        result = transfer();
        return result < 0 && GuestArena::HostRefusedBuffer(_doserrno) && IsDiskHandle(handle);
    });
    if (result < 0 && GuestArena::HostRefusedBuffer(_doserrno)) errno = EFAULT;
    return result;
}
inline std::size_t TransferPartBytes(std::size_t total, std::size_t done) {
    constexpr std::size_t singleCallBytes = 0x7ffff000;
    constexpr std::size_t partBytes = std::size_t{1} << 30;
    return total <= singleCallBytes ? total : total - done < partBytes ? total - done : partBytes;
}
#elif defined(__APPLE__)
std::int64_t WritevAtEnd(int descriptor, const iovec* iov, int iovcnt);
[[nodiscard]] std::optional<PositionedTransferLock> LockAppendingTransfer(int descriptor);
template <typename TWrite>
std::int64_t WriteLockedAppend(int descriptor, bool appending, TWrite write) {
    const off_t position = appending ? ::lseek(descriptor, 0, SEEK_CUR) : -1;
    const std::int64_t result = write();
    if (result >= 0 || position < 0) return result;
    const int error = errno;
    ::lseek(descriptor, position, SEEK_SET);
    errno = error;
    return result;
}
#endif
#ifndef _WIN32
std::int64_t TransferInParts(int descriptor, const iovec* iov, int iovcnt, const std::int64_t* offset, bool write);
#endif
inline bool ExceedsTransferLimit(std::uint64_t bytes) {
    return bytes > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
}
int TruncateOpenedFile(int descriptor);
int TruncateLockedOpen(int descriptor);
}

#endif
