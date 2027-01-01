#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_SRC_CACHEFILELOCK_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_SRC_CACHEFILELOCK_HPP

#include <filesystem>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace AgcDriver::Graphics {

class CacheFileLock {
public:
    explicit CacheFileLock(const std::filesystem::path& path, bool wait = true, bool exclusive = true) {
#ifdef _WIN32
        handle = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle == INVALID_HANDLE_VALUE) return;
        OVERLAPPED overlapped{};
        const DWORD flags = (exclusive ? LOCKFILE_EXCLUSIVE_LOCK : 0u) | (wait ? 0u : LOCKFILE_FAIL_IMMEDIATELY);
        if (!LockFileEx(handle, flags, 0, 1, 0, &overlapped)) {
            busy = GetLastError() == ERROR_LOCK_VIOLATION;
            CloseHandle(handle);
            handle = INVALID_HANDLE_VALUE;
        }
#else
        descriptor = ::open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
        const int flags = (exclusive ? LOCK_EX : LOCK_SH) | (wait ? 0 : LOCK_NB);
        if (descriptor >= 0 && ::flock(descriptor, flags) != 0) {
            busy = errno == EWOULDBLOCK;
            ::close(descriptor);
            descriptor = -1;
        }
#endif
    }

    ~CacheFileLock() {
#ifdef _WIN32
        if (handle == INVALID_HANDLE_VALUE) return;
        OVERLAPPED overlapped{};
        UnlockFileEx(handle, 0, 1, 0, &overlapped);
        CloseHandle(handle);
#else
        if (descriptor < 0) return;
        ::flock(descriptor, LOCK_UN);
        ::close(descriptor);
#endif
    }

    CacheFileLock(const CacheFileLock&) = delete;
    CacheFileLock& operator=(const CacheFileLock&) = delete;

#ifdef _WIN32
    bool Held() const { return handle != INVALID_HANDLE_VALUE; }
#else
    bool Held() const { return descriptor >= 0; }
#endif

    bool Busy() const { return busy; }

private:
    bool busy = false;
#ifdef _WIN32
    HANDLE handle = INVALID_HANDLE_VALUE;
#else
    int descriptor = -1;
#endif
};

}

#endif
