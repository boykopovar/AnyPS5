#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "prx/libkernel/File/include/FileFlags.hpp"
#include "SceTypes.hpp"
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <source_location>
#include <string>
#include <vector>

namespace {

constexpr std::size_t Page = 0x4000;
constexpr unsigned char Fill = 0xA5;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "sceKernelVirtualQuery check failed at %s:%u\n", location.file_name(), static_cast<unsigned>(location.line()));
        std::abort();
    }
}

std::size_t HighestWritten(const unsigned char* buffer, std::size_t bytes) {
    std::size_t highest = 0;
    for (std::size_t index = 0; index < bytes; ++index) {
        if (buffer[index] != Fill) highest = index + 1;
    }
    return highest;
}

void CheckFlags(void* mapped) {
    VirtualQueryInfo info{};
    Require(sceKernelVirtualQuery(mapped, 0, &info, sizeof(info)) == 0);
    Require(sceKernelVirtualQuery(mapped, 1, &info, sizeof(info)) == 0);
    for (const int flags : {2, 3, 4, 8, 0x10, 0x100, -1, static_cast<int>(0x80000000u)}) {
        Require(sceKernelVirtualQuery(mapped, flags, &info, sizeof(info)) == SCE_KERNEL_ERROR_EINVAL);
        Require(sceKernelVirtualQuery(mapped, flags, nullptr, sizeof(info)) == SCE_KERNEL_ERROR_EINVAL);
        Require(sceKernelVirtualQuery(reinterpret_cast<const void*>(0x1000), flags, &info, sizeof(info)) == SCE_KERNEL_ERROR_EINVAL);
        Require(sceKernelVirtualQuery(reinterpret_cast<const void*>(~std::uintptr_t{0}), flags, &info, sizeof(info)) == SCE_KERNEL_ERROR_EINVAL);
    }
}

void CheckAddresses() {
    VirtualQueryInfo info{};
    for (const std::uintptr_t address : {std::uintptr_t{0x800000000000ull}, std::uintptr_t{0x800000000001ull}, std::uintptr_t{0x800000003fffull}}) {
        const auto* pointer = reinterpret_cast<const void*>(address);
        for (const int flags : {0, 1}) {
            Require(sceKernelVirtualQuery(pointer, flags, &info, sizeof(info)) == SCE_KERNEL_ERROR_EACCES);
            Require(sceKernelVirtualQuery(pointer, flags, nullptr, 0) == SCE_KERNEL_ERROR_EACCES);
            Require(sceKernelVirtualQuery(pointer, flags, reinterpret_cast<VirtualQueryInfo*>(1), sizeof(info)) == SCE_KERNEL_ERROR_EACCES);
        }
        Require(sceKernelVirtualQuery(pointer, 2, nullptr, 0) == SCE_KERNEL_ERROR_EINVAL);
    }
    Require(sceKernelVirtualQuery(reinterpret_cast<const void*>(0x1000), 0, &info, sizeof(info)) == SCE_KERNEL_ERROR_EACCES);
    for (const std::uintptr_t address : {std::uintptr_t{0x800000004000ull}, std::uintptr_t{0x1000000000000ull}, std::uintptr_t{0x7fffffffffffffffull}, std::uintptr_t{0xffff800000000000ull}, std::uintptr_t{0xffffffff80000000ull}, ~std::uintptr_t{0}}) {
        for (const int flags : {0, 1}) {
            Require(sceKernelVirtualQuery(reinterpret_cast<const void*>(address), flags, &info, sizeof(info)) == SCE_KERNEL_ERROR_EINVAL);
            Require(sceKernelVirtualQuery(reinterpret_cast<const void*>(address), flags, nullptr, 0) == SCE_KERNEL_ERROR_EINVAL);
        }
    }
}

void CheckOutput(void* mapped) {
    VirtualQueryInfo full{};
    Require(sceKernelVirtualQuery(mapped, 0, &full, sizeof(full)) == 0);
    Require(full.start == reinterpret_cast<std::uintptr_t>(mapped) && full.end == full.start + 4 * Page);

    for (const std::size_t size : {std::size_t{1}, std::size_t{8}, std::size_t{24}, std::size_t{48}, std::size_t{71}, std::size_t{72}, std::size_t{73}, std::size_t{128}, std::size_t{4096}}) {
        unsigned char buffer[4096];
        std::memset(buffer, Fill, sizeof(buffer));
        Require(sceKernelVirtualQuery(mapped, 0, reinterpret_cast<VirtualQueryInfo*>(buffer), size) == 0);
        const std::size_t copied = size < sizeof(full) ? size : sizeof(full);
        Require(std::memcmp(buffer, &full, copied) == 0);
        Require(HighestWritten(buffer, sizeof(buffer)) <= copied);
        for (std::size_t index = copied; index < sizeof(buffer); ++index) Require(buffer[index] == Fill);
    }

    unsigned char untouched[sizeof(full)];
    std::memset(untouched, Fill, sizeof(untouched));
    Require(sceKernelVirtualQuery(mapped, 0, reinterpret_cast<VirtualQueryInfo*>(untouched), 0) == 0);
    Require(HighestWritten(untouched, sizeof(untouched)) == 0);
    Require(sceKernelVirtualQuery(mapped, 0, nullptr, 0) == 0);
    Require(sceKernelVirtualQuery(mapped, 1, nullptr, 0) == 0);

    Require(sceKernelVirtualQuery(mapped, 0, nullptr, sizeof(full)) == SCE_KERNEL_ERROR_EFAULT);
    Require(sceKernelVirtualQuery(mapped, 0, nullptr, 1) == SCE_KERNEL_ERROR_EFAULT);
    Require(sceKernelVirtualQuery(mapped, 0, reinterpret_cast<VirtualQueryInfo*>(1), sizeof(full)) == SCE_KERNEL_ERROR_EFAULT);
    Require(sceKernelVirtualQuery(mapped, 0, reinterpret_cast<VirtualQueryInfo*>(0xffffffff80000000ull), sizeof(full)) == SCE_KERNEL_ERROR_EFAULT);

    Require(sceKernelVirtualQuery(reinterpret_cast<const void*>(0x1000), 0, nullptr, sizeof(full)) == SCE_KERNEL_ERROR_EACCES);
    Require(sceKernelVirtualQuery(reinterpret_cast<const void*>(0x1000), 0, nullptr, 0) == SCE_KERNEL_ERROR_EACCES);
    Require(sceKernelVirtualQuery(reinterpret_cast<const void*>(0x1000), 0, reinterpret_cast<VirtualQueryInfo*>(untouched), 1) == SCE_KERNEL_ERROR_EACCES);
    Require(sceKernelVirtualQuery(reinterpret_cast<const void*>(0x1000), 1, nullptr, sizeof(full)) == SCE_KERNEL_ERROR_EFAULT);
}

bool AnonNameAt(const void* address) {
    VirtualQueryInfo info{};
    return sceKernelVirtualQuery(address, 0, &info, sizeof(info)) == 0 &&
           std::strncmp(info.name, "anon:", 5) == 0 && std::strlen(info.name) == 17;
}

bool NoNameAt(const void* address) {
    VirtualQueryInfo info{};
    return sceKernelVirtualQuery(address, 0, &info, sizeof(info)) == 0 && info.name[0] == '\0';
}

bool NamedAt(const void* address, const char* name) {
    VirtualQueryInfo info{};
    return sceKernelVirtualQuery(address, 0, &info, sizeof(info)) == 0 && std::strcmp(info.name, name) == 0;
}

void CheckMmapAndReservationNames() {
    constexpr int MapFixed = 0x10;
    constexpr int MapShared = 0x1;
    constexpr int MapPrivate = 0x2;
    constexpr int MapAnonymous = 0x1000;
    void* const failed = reinterpret_cast<void*>(static_cast<std::uintptr_t>(-1));
    void* anonymous = mmap_nid_postfix(nullptr, 3 * Page, 3, MapPrivate | MapAnonymous, -1, 0);
    Require(anonymous != failed);
    Require(AnonNameAt(anonymous));
    Require(AnonNameAt(static_cast<unsigned char*>(anonymous) + 2 * Page));
    Require(sceKernelSetVirtualRangeName(anonymous, 3 * Page, "outer") == 0);
    Require(NamedAt(anonymous, "outer"));
    auto* const fixedTarget = static_cast<unsigned char*>(anonymous) + Page;
    void* const fixed = mmap_nid_postfix(fixedTarget, Page, 3, MapPrivate | MapAnonymous | MapFixed, -1, 0);
    Require(fixed == fixedTarget);
    Require(NamedAt(anonymous, "outer"));
    Require(AnonNameAt(fixedTarget));
    Require(NamedAt(fixedTarget + Page, "outer"));
    Require(sceKernelSetVirtualRangeName(fixedTarget, Page, "inner") == 0);
    Require(NamedAt(fixedTarget, "inner"));
    Require(mmap_nid_postfix(fixedTarget, 0, 3, MapPrivate | MapAnonymous | MapFixed, -1, 0) == failed);
    Require(NamedAt(fixedTarget, "inner"));
    void* failedReserve = fixedTarget;
    Require(sceKernelReserveVirtualRange(&failedReserve, 0, MapFixed, 0) != 0);
    Require(NamedAt(fixedTarget, "inner"));
    Require(sceKernelClearVirtualRangeName(fixedTarget, Page) == 0);
    Require(NamedAt(fixedTarget, "anon"));
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(anonymous), 3 * Page) == 0);

    void* shared = mmap_nid_postfix(nullptr, Page, 3, MapShared | MapAnonymous, -1, 0);
    Require(shared != failed);
    Require(NoNameAt(shared));
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(shared), Page) == 0);

    void* reserved = nullptr;
    Require(sceKernelReserveVirtualRange(&reserved, 2 * Page, 0, 0) == 0 && reserved != nullptr);
    Require(AnonNameAt(reserved));
    Require(AnonNameAt(static_cast<unsigned char*>(reserved) + Page));
    Require(sceKernelClearVirtualRangeName(reserved, 2 * Page) == 0);
    Require(NamedAt(reserved, "anon"));
    Require(sceKernelSetVirtualRangeName(reserved, 2 * Page, "reserved") == 0);
    Require(NamedAt(reserved, "reserved"));

    void* base = mmap_nid_postfix(nullptr, 3 * Page, 3, MapPrivate | MapAnonymous, -1, 0);
    Require(base != failed);
    Require(sceKernelSetVirtualRangeName(base, 3 * Page, "outer") == 0);
    auto* const middle = static_cast<unsigned char*>(base) + Page;
    void* fixedReserve = middle;
    Require(sceKernelReserveVirtualRange(&fixedReserve, Page, MapFixed, 0) == 0 && fixedReserve == middle);
    Require(NamedAt(base, "outer"));
    Require(AnonNameAt(middle));
    Require(NamedAt(middle + Page, "outer"));
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(base), 3 * Page) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(reserved), 2 * Page) == 0);

    void* kernelMapped = nullptr;
    Require(sceKernelMmap(nullptr, Page, 3, MapPrivate | MapAnonymous, -1, 0, &kernelMapped) == 0 && kernelMapped != nullptr);
    Require(AnonNameAt(kernelMapped));
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(kernelMapped), Page) == 0);

#if defined(__linux__) || defined(_WIN32)
    const auto path = std::filesystem::path("anyps5-virtual-query-mapping-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".bin");
    {
        std::ofstream stream(path, std::ios::binary);
        std::vector<char> seed(Page, 0x11);
        stream.write(seed.data(), static_cast<std::streamsize>(seed.size()));
        Require(stream.good());
    }
    const int fd = sceKernelOpen(path.string().c_str(), SCE_KERNEL_O_RDWR, 0);
    Require(fd >= 0);
    void* sharedFile = mmap_nid_postfix(nullptr, Page, 3, MapShared, fd, 0);
    Require(sharedFile != failed);
    Require(NoNameAt(sharedFile));
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(sharedFile), Page) == 0);
    void* privateFile = mmap_nid_postfix(nullptr, Page, 3, MapPrivate, fd, 0);
    Require(privateFile != failed);
    Require(NoNameAt(privateFile));
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(privateFile), Page) == 0);
    Require(sceKernelClose(fd) == 0);
    Require(std::filesystem::remove(path));
#endif
}

}

int main() {
    void* mapped = nullptr;
    Require(sceKernelMapNamedFlexibleMemory(&mapped, 4 * Page, 3, 0, "vq-args") == 0);
    CheckFlags(mapped);
    CheckAddresses();
    CheckOutput(mapped);
    CheckMmapAndReservationNames();
    return 0;
}
