#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Context.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "VulkanTestDevice.hpp"
#ifdef __APPLE__
#include <mach/mach.h>
#include <sys/mman.h>
#include <unistd.h>
#endif
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <mutex>
#include <span>
#include <string>
#include <thread>

#ifdef __APPLE__
namespace {

using AgcDriver::Graphics::Require;

constexpr std::size_t SharedBytes = std::size_t{4} << 20u;
constexpr std::size_t SplitOffset = (std::size_t{2} << 20u) + 0x3000;
constexpr std::size_t PlainBytes = 65536;

int backingFile = -1;
std::uintptr_t sharedBase = 0;

bool Resolve(std::uintptr_t address, std::size_t bytes, int* file, std::uint64_t* offset) {
    if (address < sharedBase || address + bytes > sharedBase + SharedBytes) return false;
    *file = dup(backingFile);
    *offset = address - sharedBase;
    return *file >= 0;
}

std::uint8_t* MapShared() {
    char path[] = "/tmp/anyps5-split-shared-mapping-XXXXXX";
    backingFile = mkstemp(path);
    Require(backingFile >= 0, "split shared mapping: cannot create the backing file");
    unlink(path);
    Require(ftruncate(backingFile, static_cast<off_t>(SharedBytes)) == 0, "split shared mapping: cannot size the backing file");
    void* reservation = mmap(nullptr, SharedBytes * 2, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(reservation != MAP_FAILED, "split shared mapping: cannot reserve the range");
    const auto aligned = (reinterpret_cast<std::uintptr_t>(reservation) + SharedBytes - 1) & ~(SharedBytes - 1);
    void* mapped = mmap(reinterpret_cast<void*>(aligned), SharedBytes, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, backingFile, 0);
    Require(mapped == reinterpret_cast<void*>(aligned), "split shared mapping: cannot map the backing file");
    sharedBase = aligned;
    return static_cast<std::uint8_t*>(mapped);
}

}

int main() {
    try {
        auto* shared = MapShared();
        GuestArena::GuestArenaSetSharedBacking_nid_postfix(Resolve);
        GuestAllocations::Mutation().Add(shared, SharedBytes, true, true, true);
        Require(minherit(shared + SplitOffset, SharedBytes - SplitOffset, VM_INHERIT_NONE) == 0, "split shared mapping: cannot split the mapping");
        auto* plain = static_cast<std::uint8_t*>(std::aligned_alloc(PlainBytes, PlainBytes));
        Require(plain != nullptr, "split shared mapping: cannot allocate the plain block");
        std::memset(plain, 0, PlainBytes);
        GuestAllocations::Mutation().Add(plain, PlainBytes, true, true, true);
        auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const auto label = static_cast<std::uint64_t>(sharedBase + SplitOffset + 0x500);
        {
            std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
            const std::array<std::uint32_t, 4> pattern{0x11111111u, 0x22222222u, 0x33333333u, 0x44444444u};
            if (!device->FillBuffer(reinterpret_cast<std::uint64_t>(plain), 4096, pattern)) {
                std::printf("skipped, the device does not import guest memory\n");
                return VulkanTestSkipped;
            }
            const std::uint64_t value = 0x5a5a5a5a12345678ull;
            const int reason = device->WriteLabelOnGpu(label, std::as_bytes(std::span(&value, 1)), 1, 0);
            Require(reason == 0, ("split shared mapping: a label in shared memory whose mapping is split inside a host page was not stored by the GPU (reason " + std::to_string(reason) + ")").c_str());
            device->SubmitRecorded(true);
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (*reinterpret_cast<volatile std::uint64_t*>(label) != 0x5a5a5a5a12345678ull) {
            Require(std::chrono::steady_clock::now() < deadline, "split shared mapping: the GPU-stored label never became visible to the CPU");
            std::this_thread::sleep_for(std::chrono::microseconds(100));
        }
        std::puts("split shared mapping tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
#else
int main() {
    std::puts("skipped, only macOS splits host mappings inside a native page");
    return VulkanTestSkipped;
}
#endif
