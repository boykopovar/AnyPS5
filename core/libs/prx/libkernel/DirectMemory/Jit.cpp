#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libkernel/DirectMemory/DirectMemory.hpp"

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <system_error>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#include <atomic>
#include <filesystem>
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#ifdef __APPLE__
#include <filesystem>
#endif
#endif

namespace {

constexpr int CpuRead = 0x1;
constexpr int CpuWrite = 0x2;
constexpr int CpuExecute = 0x4;
constexpr int CpuProtection = CpuRead | CpuWrite | CpuExecute;

int Granted(int protection) {
    return (protection & (CpuWrite | CpuExecute)) != 0 ? protection | CpuRead : protection;
}

struct PreserveErrno {
    int saved = errno;
    ~PreserveErrno() { errno = saved; }
};

std::uint64_t MaxBackingBytes() {
#ifdef _WIN32
    return static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
#else
    return static_cast<std::uint64_t>(std::numeric_limits<off_t>::max());
#endif
}

bool PreservedGuestCopyIn(void* destination, const void* source, std::size_t bytes) {
    const PreserveErrno preserve;
    return GuestCopyIn_nid_no_patch(destination, source, bytes);
}

bool PreservedGuestCopyOut(void* destination, const void* source, std::size_t bytes) {
    const PreserveErrno preserve;
    return GuestCopyOut_nid_no_patch(destination, source, bytes);
}

bool PreservedGuestWritable(void* address, std::size_t bytes) {
    const PreserveErrno preserve;
    if (bytes == 0) return true;
    const auto start = reinterpret_cast<std::uintptr_t>(address);
    if (start == 0 || bytes > std::numeric_limits<std::uintptr_t>::max() - start) return false;
    try {
        const GuestArena::HostWrite guard(address, bytes);
        return guard.Open() && GuestWritable_nid_no_patch(address, bytes);
    } catch (...) {
        if (bytes <= 8) {
            try {
                std::array<std::uint8_t, 8> probe{};
                return PreservedGuestCopyIn(probe.data(), address, bytes) && PreservedGuestCopyOut(address, probe.data(), bytes);
            } catch (...) {
                return false;
            }
        }
        return false;
    }
}

int KernelError(int error) {
    switch (error) {
    case EMFILE:
        return SCE_KERNEL_ERROR_EMFILE;
    case ENFILE:
        return SCE_KERNEL_ERROR_ENFILE;
    case ENOMEM:
    case ENOSPC:
        return SCE_KERNEL_ERROR_ENOMEM;
    default:
        return 0;
    }
}

int HostFailure(const char* operation, int error) {
    if (const int kernel = KernelError(error)) return kernel;
    throw std::system_error(error, std::generic_category(), operation);
}

class JitObject {
public:
#ifdef _WIN32
    JitObject(std::size_t bytes, HANDLE section) : bytes(bytes), section(section) {}
    ~JitObject() {
        GuestArena::GuestArenaForgetSection_nid_postfix(section);
        CloseHandle(section);
    }
#else
    explicit JitObject(std::size_t bytes) : bytes(bytes) {}
#endif
    JitObject(const JitObject&) = delete;
    JitObject& operator=(const JitObject&) = delete;

    std::size_t Bytes() const { return bytes; }

    HostSharedMemory Host(int descriptor) const {
#ifdef _WIN32
        static_cast<void>(descriptor);
        return section;
#else
        return descriptor;
#endif
    }

private:
    std::size_t bytes;
#ifdef _WIN32
    HANDLE section;
#endif
};

struct JitDescriptor {
    std::shared_ptr<JitObject> object;
    int maxProtection;
};

std::mutex g_jitLock;
std::map<int, JitDescriptor> g_jitDescriptors;

#ifdef _WIN32
int WindowsFailure(const char* operation, DWORD error) {
    if (error == ERROR_NOT_ENOUGH_MEMORY || error == ERROR_COMMITMENT_LIMIT || error == ERROR_DISK_FULL) return SCE_KERNEL_ERROR_ENOMEM;
    throw std::system_error(static_cast<int>(error), std::system_category(), operation);
}

std::filesystem::path BackingPath() {
    static std::atomic<std::uint64_t> sequence{0};
    LARGE_INTEGER counter{};
    QueryPerformanceCounter(&counter);
    const auto name = "anyps5-jit-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(sequence++) + "-" + std::to_string(counter.QuadPart);
    return std::filesystem::temp_directory_path() / name;
}

int CreateBacking(std::size_t bytes, int* descriptor, std::shared_ptr<JitObject>* object) {
    if (static_cast<std::uint64_t>(bytes) > MaxBackingBytes()) return SCE_KERNEL_ERROR_ENOMEM;
    HANDLE file = CreateFileW(BackingPath().c_str(), GENERIC_READ | GENERIC_WRITE | GENERIC_EXECUTE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, CREATE_NEW,
                              FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (file == INVALID_HANDLE_VALUE) throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "create JIT shared memory file");
    const auto size = static_cast<std::uint64_t>(bytes);
    HANDLE section = CreateFileMappingW(file, nullptr, PAGE_EXECUTE_READWRITE, static_cast<DWORD>(size >> 32), static_cast<DWORD>(size), nullptr);
    if (section == nullptr) {
        const DWORD error = GetLastError();
        CloseHandle(file);
        return WindowsFailure("create JIT shared memory section", error);
    }
    auto created = std::make_shared<JitObject>(bytes, section);
    const int opened = _open_osfhandle(reinterpret_cast<std::intptr_t>(file), _O_BINARY);
    if (opened < 0) {
        const int error = errno;
        CloseHandle(file);
        return HostFailure("open JIT shared memory descriptor", error);
    }
    *descriptor = opened;
    *object = std::move(created);
    return 0;
}

int DuplicateDescriptor(int descriptor) {
    return _dup(descriptor);
}
#else
int CreateBacking(std::size_t bytes, int* descriptor, std::shared_ptr<JitObject>* object) {
#ifdef __APPLE__
    auto path = (std::filesystem::temp_directory_path() / "anyps5-jit-XXXXXX").string();
    const int file = mkstemp(path.data());
    if (file < 0) return HostFailure("create JIT shared memory", errno);
    if (unlink(path.c_str()) != 0 || fcntl(file, F_SETFD, FD_CLOEXEC) != 0) {
        const int error = errno;
        ::close(file);
        return HostFailure("create JIT shared memory", error);
    }
#else
    const int file = memfd_create("anyps5 jit shared memory", MFD_CLOEXEC);
    if (file < 0) return HostFailure("create JIT shared memory", errno);
#endif
    const bool representable = bytes <= static_cast<std::uint64_t>(std::numeric_limits<off_t>::max());
    if (!representable || ftruncate(file, static_cast<off_t>(bytes)) != 0) {
        const int error = !representable || errno == EFBIG ? ENOMEM : errno;
        ::close(file);
        return HostFailure("size JIT shared memory", error);
    }
    *descriptor = file;
    *object = std::make_shared<JitObject>(bytes);
    return 0;
}

int DuplicateDescriptor(int descriptor) {
    return fcntl(descriptor, F_DUPFD_CLOEXEC, 0);
}
#endif

}

void ForgetJitSharedMemory(int descriptor) {
    std::lock_guard lock(g_jitLock);
    g_jitDescriptors.erase(descriptor);
}

bool IsJitSharedMemory(int descriptor) {
    std::lock_guard lock(g_jitLock);
    return g_jitDescriptors.contains(descriptor);
}

void DuplicateJitSharedMemory(int from, int to) {
    if (from == to) return;
    std::lock_guard lock(g_jitLock);
    g_jitDescriptors.erase(to);
    const auto source = g_jitDescriptors.find(from);
    if (source != g_jitDescriptors.end()) g_jitDescriptors.emplace(to, source->second);
}

extern "C" {

int APS5_VABI sceKernelJitCreateSharedMemory(const char* name, std::size_t len, int maxProt, int* fdOut) {
    const PreserveErrno preserve;
    static_cast<void>(name);
    if (fdOut == nullptr || len == 0 || (len & (PS5_PAGE_SIZE - 1)) != 0 || (maxProt & ~CpuProtection) != 0) return SCE_KERNEL_ERROR_EINVAL;
    if (static_cast<std::uint64_t>(len) > MaxBackingBytes()) return SCE_KERNEL_ERROR_ENOMEM;
    if (!PreservedGuestWritable(fdOut, sizeof(*fdOut))) return SCE_KERNEL_ERROR_EFAULT;
    int descriptor = -1;
    std::shared_ptr<JitObject> object;
    if (const int result = CreateBacking(len, &descriptor, &object)) return result;
    {
        std::lock_guard lock(g_jitLock);
        g_jitDescriptors.insert_or_assign(descriptor, JitDescriptor{std::move(object), maxProt});
    }
    if (!PreservedGuestCopyOut(fdOut, &descriptor, sizeof(descriptor))) {
        const PreserveErrno preserve;
        close_nid_postfix(descriptor);
        return SCE_KERNEL_ERROR_EFAULT;
    }
    return 0;
}

int APS5_VABI sceKernelJitCreateAliasOfSharedMemory(int fd, int maxProt, int* fdOut) {
    const PreserveErrno preserve;
    if (fdOut == nullptr || (maxProt & ~CpuProtection) != 0) return SCE_KERNEL_ERROR_EINVAL;
    int alias = -1;
    {
        std::lock_guard lock(g_jitLock);
        const auto source = g_jitDescriptors.find(fd);
        if (source == g_jitDescriptors.end()) return SCE_KERNEL_ERROR_EBADF;
        if ((Granted(maxProt) & ~Granted(source->second.maxProtection)) != 0) return SCE_KERNEL_ERROR_EACCES;
        if (!PreservedGuestWritable(fdOut, sizeof(*fdOut))) return SCE_KERNEL_ERROR_EFAULT;
        alias = DuplicateDescriptor(fd);
        if (alias < 0) return HostFailure("duplicate JIT shared memory descriptor", errno);
        g_jitDescriptors.insert_or_assign(alias, JitDescriptor{source->second.object, maxProt});
    }
    if (!PreservedGuestCopyOut(fdOut, &alias, sizeof(alias))) {
        const PreserveErrno preserve;
        close_nid_postfix(alias);
        return SCE_KERNEL_ERROR_EFAULT;
    }
    return 0;
}

int APS5_VABI sceKernelJitMapSharedMemory(int fd, int prot, void** startOut) {
    const PreserveErrno preserve;
    if (startOut == nullptr || (prot & ~CpuProtection) != 0) return SCE_KERNEL_ERROR_EINVAL;
    void* address = nullptr;
    std::size_t bytes = 0;
    {
        std::lock_guard lock(g_jitLock);
        const auto found = g_jitDescriptors.find(fd);
        if (found == g_jitDescriptors.end()) return SCE_KERNEL_ERROR_EBADF;
        if ((Granted(prot) & ~Granted(found->second.maxProtection)) != 0) return SCE_KERNEL_ERROR_EACCES;
        if (!PreservedGuestCopyIn(&address, startOut, sizeof(address))) return SCE_KERNEL_ERROR_EFAULT;
        if (!PreservedGuestWritable(startOut, sizeof(*startOut))) return SCE_KERNEL_ERROR_EFAULT;
        const auto& object = *found->second.object;
        std::uintptr_t arenaBase = 0;
        std::size_t arenaBytes = 0;
        GuestArena::GuestArenaRange_nid_postfix(&arenaBase, &arenaBytes);
        if (arenaBytes != 0 && reinterpret_cast<std::uintptr_t>(address) - arenaBase >= arenaBytes) address = nullptr;
        if (const int result = DoMapShared(&address, object.Bytes(), prot, object.Host(fd))) return result;
        bytes = object.Bytes();
    }
    if (!PreservedGuestCopyOut(startOut, &address, sizeof(address))) {
        const PreserveErrno preserve;
        sceKernelMunmap(reinterpret_cast<std::uint64_t>(address), bytes);
        return SCE_KERNEL_ERROR_EFAULT;
    }
    return 0;
}

}