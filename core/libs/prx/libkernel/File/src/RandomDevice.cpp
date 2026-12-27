#include "prx/libkernel/File/include/RandomDevice.hpp"
#include "prx/libkernel/File/include/NativeStat.hpp"
#include "prx/libc/include/AppArchive.hpp"
#include "prx/libc/include/HostEntropy.hpp"

#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <set>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace {

constexpr std::uint32_t RANDOM_DEVICE_LOCK = 0xffffffff;

struct RandomDeviceState {
    std::mutex lockMutex;
    int lock = 0;

    ~RandomDeviceState() {
        if (lock != 0) AppArchiveLock_nid_no_patch(RANDOM_DEVICE_LOCK, &lock, 8);
    }
};

std::mutex g_mutex;
std::map<int, std::shared_ptr<RandomDeviceState>> g_descriptors;
std::set<int> g_nullDescriptors;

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

int OpenRandomDevice() {
#ifdef _WIN32
    const int fd = ::_open("NUL", _O_RDONLY | _O_BINARY);
#else
    const int fd = ::open("/dev/null", O_RDONLY);
#endif
    if (fd < 0) return -1;
    std::lock_guard lock(g_mutex);
    g_descriptors[fd] = std::make_shared<RandomDeviceState>();
    return fd;
}

int OpenNullDevice(int flags) {
    const int access = flags & 3;
#ifdef _WIN32
    const int fd = ::_open("NUL", (access == 0 ? _O_RDONLY : access == 1 ? _O_WRONLY : _O_RDWR) | _O_BINARY);
#else
    const int fd = ::open("/dev/null", access == 0 ? O_RDONLY : access == 1 ? O_WRONLY : O_RDWR);
#endif
    if (fd < 0) return -1;
    std::lock_guard lock(g_mutex);
    g_nullDescriptors.insert(fd);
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

bool ReadRandomDevice(int fd, void* buf, std::size_t nbytes) {
    std::lock_guard lock(g_mutex);
    if (!g_descriptors.contains(fd)) return false;
    HostEntropy_nid_no_patch(buf, nbytes);
    return true;
}

void RememberRandomDevice(int fd, int source) {
    std::lock_guard lock(g_mutex);
    const auto found = g_descriptors.find(source);
    g_descriptors[fd] = found != g_descriptors.end() ? found->second : std::make_shared<RandomDeviceState>();
}

int LockRandomDevice(int fd, int operation) {
    constexpr int GuestEbadf = 9;
    std::shared_ptr<RandomDeviceState> state;
    {
        std::lock_guard lock(g_mutex);
        const auto found = g_descriptors.find(fd);
        if (found == g_descriptors.end()) return GuestEbadf;
        state = found->second;
    }
    std::lock_guard lock(state->lockMutex);
    return AppArchiveLock_nid_no_patch(RANDOM_DEVICE_LOCK, &state->lock, operation);
}

void RememberNullDevice(int fd) {
    std::lock_guard lock(g_mutex);
    g_nullDescriptors.insert(fd);
}

void ForgetRandomDevice(int fd) {
    std::lock_guard lock(g_mutex);
    g_descriptors.erase(fd);
    g_nullDescriptors.erase(fd);
}

}
