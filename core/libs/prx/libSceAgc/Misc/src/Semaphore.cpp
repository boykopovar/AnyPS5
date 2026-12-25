#include "prx/libSceAgc/Misc/include/Semaphore.hpp"
#include "prx/libSceAgc/Command/include/Packet.hpp"

#include <cerrno>
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <limits>
#include <mutex>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

namespace {

constexpr int GRAPHICS5_ERROR_INVALID_ALIGNMENT = static_cast<int>(0x8a6c0002u);
constexpr int GRAPHICS5_ERROR_OUT_OF_RANGE = static_cast<int>(0x8a6c000bu);
constexpr int GRAPHICS5_ERROR_SEMAPHORE_MEMORY_REGISTERED = static_cast<int>(0x8a6c0048u);
constexpr int GRAPHICS5_ERROR_SEMAPHORE_MEMORY_UNREGISTERED = static_cast<int>(0x8a6c0049u);
constexpr std::uint64_t semaphoreMemoryAlignment = 0x4000u;
constexpr std::uint64_t semaphoreMemoryLimit = 0x40000000u;
constexpr std::uint64_t semaphoreLabelBytes = 32u;

std::mutex semaphoreMutex;
std::uint8_t* semaphoreMemory = nullptr;
std::uint64_t semaphoreBytes = 0;

bool aligned(std::uint64_t value) {
    return (value & (semaphoreMemoryAlignment - 1u)) == 0;
}

struct SavedErrno {
    int value = errno;
    ~SavedErrno() { errno = value; }
};

int registerSemaphoreMemory(void* memory, std::uint64_t sizeInBytes, bool limited, const char* name) {
    const auto address = reinterpret_cast<std::uintptr_t>(memory);
    std::lock_guard lock(semaphoreMutex);
    if (semaphoreBytes != 0) return GRAPHICS5_ERROR_SEMAPHORE_MEMORY_REGISTERED;
    if (!aligned(sizeInBytes)) return GRAPHICS5_ERROR_INVALID_ALIGNMENT;
    if (limited && sizeInBytes > semaphoreMemoryLimit) return GRAPHICS5_ERROR_OUT_OF_RANGE;
    if (!aligned(address)) return GRAPHICS5_ERROR_INVALID_ALIGNMENT;
    if (sizeInBytes != 0) {
        if (memory == nullptr) GuestFault_nid_no_patch(name);
        if (sizeInBytes - 1u > std::numeric_limits<std::uintptr_t>::max() - address) GuestFault_nid_no_patch(name);
        const auto bytes = static_cast<std::size_t>(sizeInBytes);
        Agc::Command::Require(GuestWritable_nid_no_patch(memory, bytes), name, "unwritable semaphore memory");
        bool opened = false;
        {
            const SavedErrno savedErrno;
            const GuestArena::HostWrite guard(memory, bytes);
            opened = guard.Open();
            if (opened) std::memset(memory, 0, bytes);
        }
        Agc::Command::Require(opened, name, "unwritable semaphore memory");
    }
    semaphoreMemory = static_cast<std::uint8_t*>(memory);
    semaphoreBytes = sizeInBytes;
    return 0;
}

}

extern "C" {

int APS5_VABI sceAgcSetAmmSemaphoreMemory(void* memory, std::uint64_t sizeInBytes) {
    return registerSemaphoreMemory(memory, sizeInBytes, false, __func__);
}

int APS5_VABI sceAgcSetSemaphoreMemory(void* memory, std::uint64_t sizeInBytes) {
    return registerSemaphoreMemory(memory, sizeInBytes, true, __func__);
}

int APS5_VABI sceAgcGetSemaphoreLabel(std::uint32_t index, void** label) {
    std::lock_guard lock(semaphoreMutex);
    if (semaphoreBytes == 0) return GRAPHICS5_ERROR_SEMAPHORE_MEMORY_UNREGISTERED;
    if (index >= semaphoreBytes / semaphoreLabelBytes) return GRAPHICS5_ERROR_OUT_OF_RANGE;
    Agc::Command::Require(label != nullptr, __func__, "null semaphore label output");
    void* result = semaphoreMemory + static_cast<std::uint64_t>(index) * semaphoreLabelBytes;
    const int savedErrno = errno;
    bool writable = false;
    {
        const GuestArena::HostWrite write(label, sizeof(*label));
        writable = write.Open() && GuestWritable_nid_no_patch(label, sizeof(*label)) && GuestCopyOut_nid_no_patch(label, &result, sizeof(result));
    }
    errno = savedErrno;
    Agc::Command::Require(writable, __func__, "unwritable semaphore label output");
    return 0;
}

}
