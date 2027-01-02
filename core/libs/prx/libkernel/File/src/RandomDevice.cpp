#include "prx/libkernel/File/include/RandomDevice.hpp"
#include "prx/libkernel/File/include/FileFlags.hpp"
#include "prx/libkernel/File/include/NativeStat.hpp"
#include "prx/libc/include/AppArchive.hpp"
#include "prx/libc/include/FileStream.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/HostEntropy.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace {

constexpr std::uint32_t RANDOM_DEVICE_LOCK = 0xffffffff;
constexpr std::uint32_t NULL_DEVICE_LOCK = 0xfffffffe;

struct DeviceState {
    explicit DeviceState(std::uint32_t handle) : lockHandle(handle) {}
    DeviceState(const DeviceState&) = delete;
    DeviceState& operator=(const DeviceState&) = delete;

    const std::uint32_t lockHandle;
    std::mutex lockMutex;
    int lock = 0;

    ~DeviceState() {
        if (lock != 0) AppArchiveLock_nid_no_patch(lockHandle, &lock, 8);
    }
};

std::mutex g_mutex;
std::map<int, std::shared_ptr<DeviceState>> g_descriptors;
std::map<int, std::shared_ptr<DeviceState>> g_nullDescriptors;

int OpenHostNullDevice(int flags) {
    const int access = flags & SCE_KERNEL_O_ACCMODE;
    const bool closeOnExec = (flags & SCE_KERNEL_O_CLOEXEC) != 0;
#ifdef _WIN32
    return ::_open("NUL", (access == SCE_KERNEL_O_RDONLY ? _O_RDONLY : access == SCE_KERNEL_O_WRONLY ? _O_WRONLY : _O_RDWR) | _O_BINARY | (closeOnExec ? _O_NOINHERIT : 0));
#else
    return ::open("/dev/null", (access == SCE_KERNEL_O_RDONLY ? O_RDONLY : access == SCE_KERNEL_O_WRONLY ? O_WRONLY : O_RDWR) | (closeOnExec ? O_CLOEXEC : 0));
#endif
}

}

namespace File {

bool IsRandomDevicePath(std::string_view path) {
    return path == "/dev/random" || path == "/dev/urandom";
}

bool IsDevicePath(std::string_view path) {
    return path == "/dev/null" || IsRandomDevicePath(path);
}

bool FillDeviceStat(FileStat* sb) {
#ifdef _WIN32
    const int fd = ::_open("NUL", _O_RDONLY | _O_BINARY);
#else
    const int fd = ::open("/dev/null", O_RDONLY | O_CLOEXEC);
#endif
    if (fd < 0) return false;
    const bool filled = FillFileStatFromDescriptor(fd, sb);
#ifdef _WIN32
    ::_close(fd);
#else
    ::close(fd);
#endif
    return filled;
}

int OpenRandomDevice(int flags) {
    const int fd = OpenHostNullDevice(flags);
    if (fd < 0) return -1;
    std::lock_guard lock(g_mutex);
    g_descriptors[fd] = std::make_shared<DeviceState>(RANDOM_DEVICE_LOCK);
    return fd;
}

int OpenNullDevice(int flags) {
    const int fd = OpenHostNullDevice(flags);
    if (fd < 0) return -1;
    std::lock_guard lock(g_mutex);
    g_nullDescriptors[fd] = std::make_shared<DeviceState>(NULL_DEVICE_LOCK);
    return fd;
}

bool IsNullDevice(int fd) {
    std::lock_guard lock(g_mutex);
    return g_nullDescriptors.contains(fd);
}

bool IsRandomDevice(int fd) {
    std::lock_guard lock(g_mutex);
    return g_descriptors.contains(fd);
}

std::optional<std::int64_t> ReadRandomDevice(int fd, void* buf, std::size_t nbytes) {
    constexpr std::int64_t GuestEfault = 14;
    if (!IsRandomDevice(fd)) return std::nullopt;
    std::array<std::byte, 4096> block;
    auto* const destination = static_cast<std::byte*>(buf);
    for (std::size_t done = 0; done < nbytes;) {
        const std::size_t part = std::min(block.size(), nbytes - done);
        HostEntropy_nid_no_patch(block.data(), part);
        if (!GuestCopyOut_nid_no_patch(destination + done, block.data(), part)) return -GuestEfault;
        done += part;
    }
    return static_cast<std::int64_t>(nbytes);
}

void RememberRandomDevice(int fd, int source) {
    std::lock_guard lock(g_mutex);
    const auto found = g_descriptors.find(source);
    g_descriptors[fd] = found != g_descriptors.end() ? found->second : std::make_shared<DeviceState>(RANDOM_DEVICE_LOCK);
}

int LockDevice(int fd, int operation) {
    constexpr int GuestEbadf = 9;
    std::shared_ptr<DeviceState> state;
    {
        std::lock_guard lock(g_mutex);
        if (const auto random = g_descriptors.find(fd); random != g_descriptors.end()) state = random->second;
        else if (const auto null = g_nullDescriptors.find(fd); null != g_nullDescriptors.end()) state = null->second;
        else return GuestEbadf;
    }
    std::lock_guard lock(state->lockMutex);
    return AppArchiveLock_nid_no_patch(state->lockHandle, &state->lock, operation);
}

void RememberNullDevice(int fd, int source) {
    std::lock_guard lock(g_mutex);
    const auto found = g_nullDescriptors.find(source);
    g_nullDescriptors[fd] = found != g_nullDescriptors.end() ? found->second : std::make_shared<DeviceState>(NULL_DEVICE_LOCK);
}

void ForgetRandomDevice(int fd) {
    std::lock_guard lock(g_mutex);
    g_descriptors.erase(fd);
    g_nullDescriptors.erase(fd);
}

}

namespace {

struct RandomStreamRegistration {
    RandomStreamRegistration() {
        LibcRegisterRandomDevices_nid_no_patch(&File::IsRandomDevice, [](int fd) { File::RememberRandomDevice(fd, fd); });
    }
    ~RandomStreamRegistration() { LibcRegisterRandomDevices_nid_no_patch(nullptr, nullptr); }
    RandomStreamRegistration(const RandomStreamRegistration&) = delete;
    RandomStreamRegistration& operator=(const RandomStreamRegistration&) = delete;
};

const RandomStreamRegistration g_randomStreamRegistration;

}
