#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestHeap.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "prx/libkernel/File/include/FileFlags.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/DirectMemory/DirectMemory.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include "SceTypes.hpp"
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <string>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <limits>
#include <functional>
#include <memory>
#include <source_location>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <set>
#include <vector>
#if defined(__linux__)
#include <fcntl.h>
#include <sys/stat.h>
#include <fstream>
#include <string>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/statvfs.h>
#include "prx/libc/include/specifics/linux/HostMapping.hpp"
#include <signal.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "prx/libc/include/specifics/linux/HostMapping.hpp"
#elif defined(__APPLE__)
#include <sys/mman.h>
#include <unistd.h>
#endif
#ifndef _WIN32
#include <dlfcn.h>
#endif
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <psapi.h>
#include <fcntl.h>
#include <io.h>
#endif
#ifdef __APPLE__
#include <mach/mach.h>
#include <mach/mach_vm.h>
#endif

static void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "Guest memory check failed at %s:%u\n", location.file_name(), static_cast<unsigned>(location.line()));
        std::abort();
    }
}

static const char* NameAt(const void* address) {
    static VirtualQueryInfo info;
    Require(sceKernelVirtualQuery(address, 0, &info, sizeof(info)) == 0);
    return info.name;
}

static std::uintptr_t CallerIn(const char* name) {
    constexpr char prefix[] = "anon:";
    constexpr std::size_t digits = 12;
    constexpr std::size_t start = sizeof(prefix) - 1;
    const std::string_view text(name);
    Require(text.size() == start + digits && text.starts_with(prefix));
    std::uintptr_t caller = 0;
    const auto [end, error] = std::from_chars(name + start, name + start + digits, caller, 16);
    Require(error == std::errc{} && end == name + start + digits);
    return caller;
}

static bool NamesItsCaller(const void* address) {
    return std::strncmp(NameAt(address), "anon:", 5) == 0 && CallerIn(NameAt(address)) != 0;
}

static void CheckReleaseFlexibleMemory() {
    constexpr std::size_t length = 0x10000;
    std::size_t before = 0;
    std::size_t available = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&before) == 0);
    void* mapped = nullptr;
    Require(sceKernelMapFlexibleMemory(&mapped, length, 3, 0) == 0 && mapped != nullptr);
    static_cast<volatile unsigned char*>(mapped)[length - 1] = 1;
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == before - length);
    auto* bytes = static_cast<volatile unsigned char*>(mapped);
    Require(sceKernelMprotect(mapped, 0x4000, 1) == 0);
    Require(sceKernelReleaseFlexibleMemory(mapped, length) == 0);
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == before);
    VirtualQueryInfo info{};
    Require(sceKernelVirtualQuery(mapped, 0, &info, sizeof(info)) == 0 && info.protection == 1);
    Require(sceKernelVirtualQuery(static_cast<unsigned char*>(mapped) + length - 1, 0, &info, sizeof(info)) == 0 && info.protection == 3);
    Require(bytes[length - 1] == 1);
    bytes[length - 2] = 2;
    Require(sceKernelReleaseFlexibleMemory(mapped, length) == 0);
    Require(sceKernelReleaseFlexibleMemory(mapped, 0) == 0);
    Require(sceKernelReleaseFlexibleMemory(reinterpret_cast<void*>(std::uintptr_t{0x7ff000000000}), length) == 0);
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == before);
    Require(sceKernelReleaseFlexibleMemory(nullptr, 0) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelReleaseFlexibleMemory(static_cast<unsigned char*>(mapped) + 1, 0) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelReleaseFlexibleMemory(mapped, 1) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelReleaseFlexibleMemory(static_cast<unsigned char*>(mapped) + 0x1000, 0x4000) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelReleaseFlexibleMemory(mapped, 0x6000) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelReleaseFlexibleMemory(reinterpret_cast<void*>(~std::uintptr_t{0x3fff}), 0x8000) == SCE_KERNEL_ERROR_EINVAL);
    void* again = mapped;
    Require(sceKernelMapFlexibleMemory(&again, length, 3, 0x90) == SCE_KERNEL_ERROR_ENOMEM);
    Require(bytes[length - 1] == 1 && bytes[length - 2] == 2);
    again = mapped;
    Require(sceKernelMapFlexibleMemory(&again, length, 3, 0x10) == 0 && again == mapped);
    Require(static_cast<volatile unsigned char*>(again)[length - 1] == 0);
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == before - length);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(again), length) == 0);
}

template <typename Fn>
static void RequireGuestFault(Fn&& operation, std::source_location location = std::source_location::current()) {
    bool faulted = false;
    try { operation(); }
    catch (const GuestFaultError&) { faulted = true; }
    Require(faulted, location);
}

static void CheckPrtApertures() {
    void* const addressSentinel = reinterpret_cast<void*>(std::uintptr_t{0x5a5a});
    constexpr std::size_t lengthSentinel = 0xa5a5;
    void* const base0 = reinterpret_cast<void*>(std::uintptr_t{0x1000000000});
    constexpr std::size_t size0 = 0x10000;
    void* address = addressSentinel;
    std::size_t length = lengthSentinel;
    for (const int index : {-1, 3}) {
        Require(sceKernelSetPrtAperture(index, base0, size0) == SCE_KERNEL_ERROR_EINVAL);
        address = addressSentinel;
        length = lengthSentinel;
        *__error_nid_postfix() = 0;
        Require(sceKernelGetPrtAperture(index, &address, &length) == SCE_KERNEL_ERROR_EINVAL);
        Require(*__error_nid_postfix() == 22);
        Require(address == addressSentinel && length == lengthSentinel);
    }
    for (int index = 0; index < 3; ++index) {
        void* const base = reinterpret_cast<void*>(0x1000000000 + 0x100000000 * index);
        const std::size_t size = 0x10000 << index;
        address = addressSentinel;
        length = lengthSentinel;
        Require(sceKernelSetPrtAperture(index, base, size) == 0);
        Require(sceKernelGetPrtAperture(index, &address, &length) == 0 && address == base && length == size);
    }
    address = addressSentinel;
    length = lengthSentinel;
    Require(sceKernelSetPrtAperture(1, nullptr, 0) == 0);
    Require(sceKernelGetPrtAperture(1, &address, &length) == 0 && address == nullptr && length == 0);
    address = addressSentinel;
    length = lengthSentinel;
    Require(sceKernelGetPrtAperture(0, &address, &length) == 0 && address == base0 && length == size0);
    for (const std::uintptr_t bad : {0u, 1u, 0x10u}) {
        auto** badAddress = reinterpret_cast<void**>(bad);
        auto* badLength = reinterpret_cast<std::size_t*>(bad);
        *__error_nid_postfix() = 0;
        length = lengthSentinel;
        RequireGuestFault([&] { sceKernelGetPrtAperture(0, badAddress, &length); });
        Require(length == lengthSentinel && *__error_nid_postfix() == 0);

        address = addressSentinel;
        RequireGuestFault([&] { sceKernelGetPrtAperture(0, &address, badLength); });
        Require(address == base0 && *__error_nid_postfix() == 0);

        RequireGuestFault([&] { sceKernelGetPrtAperture(0, badAddress, badLength); });
        Require(*__error_nid_postfix() == 0);
    }
}

static void CheckFlexibleMappingIgnoresFlag8000() {
    constexpr std::size_t length = 0x10000;
    std::size_t before = 0;
    std::size_t available = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&before) == 0);
    void* mapped = nullptr;
    Require(sceKernelMapFlexibleMemory(&mapped, length, 3, 0x8000) == 0 && mapped != nullptr);
    static_cast<volatile unsigned char*>(mapped)[length - 1] = 1;
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == before - length);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), length) == 0);
    void* again = mapped;
    Require(sceKernelMapFlexibleMemory(&again, length, 3, 0x8090) == 0 && again == mapped);
    Require(static_cast<volatile unsigned char*>(again)[length - 1] == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(again), length) == 0);
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == before);
    RequireGuestFault([] { sceKernelAvailableFlexibleMemorySize(nullptr); });
    Require(sceKernelAvailableFlexibleMemorySize(reinterpret_cast<std::size_t*>(0x10)) == SCE_KERNEL_ERROR_EFAULT);
    std::size_t configured = 0;
    Require(sceKernelConfiguredFlexibleMemorySize(&configured) == 0 && configured > 0);
    RequireGuestFault([] { sceKernelConfiguredFlexibleMemorySize(nullptr); });
    RequireGuestFault([] { sceKernelConfiguredFlexibleMemorySize(reinterpret_cast<std::size_t*>(0x10)); });
}

static void CheckFlexibleMappingRefusesMeasuredFlags() {
    constexpr std::size_t length = 0x10000;
    std::size_t before = 0;
    std::size_t available = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&before) == 0);
    for (const int flag : {0x1, 0x2, 0x4, 0x8, 0x20, 0x40, 0x100, 0x200, 0x400, 0x800, 0x1000, 0x2000, 0x4000, 0x10000, 0x20000, 0x40000, 0x80000, 0x100000}) {
        void* mapped = nullptr;
        Require(sceKernelMapFlexibleMemory(&mapped, length, 3, flag) == SCE_KERNEL_ERROR_EINVAL && mapped == nullptr);
        void* sentinel = reinterpret_cast<void*>(0x1000);
        Require(sceKernelMapFlexibleMemory(&sentinel, length, 3, flag) == SCE_KERNEL_ERROR_EINVAL && sentinel == reinterpret_cast<void*>(0x1000));
        Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == before);
    }
    void* named = nullptr;
    Require(sceKernelMapNamedFlexibleMemory(&named, length, 3, 0x8000, "flag 8000") == SCE_KERNEL_ERROR_EINVAL && named == nullptr);
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == before);
}

static void CheckPageTableStats() {
    int cpuTotal = -1, cpuAvailable = -1, gpuTotal = -1, gpuAvailable = -1;
    Require(sceKernelGetPageTableStats(&cpuTotal, &cpuAvailable, &gpuTotal, &gpuAvailable) == 0);
    Require(cpuTotal > 0 && gpuTotal > 0);
    Require(cpuAvailable >= 0 && cpuAvailable <= cpuTotal);
    Require(gpuAvailable >= 0 && gpuAvailable <= gpuTotal);
}

static void CheckInternalMemoryAvailableSize() {
    Require(sceKernelInternalMemoryGetAvailableSize(nullptr) == -1);
    std::size_t size = 0x5a5a5a5a5a5a5a5aull;
    Require(sceKernelInternalMemoryGetAvailableSize(&size) == -2);
    Require(size == 0x5a5a5a5a5a5a5a5aull);
}

static void CheckNamedAndHintedMappings() {
    constexpr std::size_t length = 0x10000;
    void* first = nullptr;
    Require(sceKernelMapNamedFlexibleMemory(&first, length, 3, 0, "first mapping") == 0);
    Require(std::strcmp(NameAt(first), "first mapping") == 0);
    auto* middle = static_cast<unsigned char*>(first) + 0x4000;
    Require(sceKernelSetVirtualRangeName(middle, 0x4000, "middle") == 0);
    Require(std::strcmp(NameAt(first), "first mapping") == 0);
    Require(std::strcmp(NameAt(middle), "middle") == 0);
    Require(sceKernelClearVirtualRangeName(first, length) == 0);
    Require(std::strcmp(NameAt(first), "anon") == 0);
    Require(std::strcmp(NameAt(middle), "anon") == 0);
    Require(sceKernelSetVirtualRangeName(nullptr, length, "x") != 0);
    void* hinted = first;
    Require(sceKernelMapFlexibleMemory(&hinted, length, 3, 0) == 0);
    Require(hinted > first && (reinterpret_cast<std::uintptr_t>(hinted) & 0x3fff) == 0);
    static_cast<volatile unsigned char*>(hinted)[length - 1] = 1;
    void* overwrite = first;
    Require(sceKernelMapFlexibleMemory(&overwrite, 0x4000, 3, 0x90) == static_cast<int>(0x8002000cu));
    Require(overwrite == first);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(hinted), length) == 0);
    void* exclusive = hinted;
    Require(sceKernelMapFlexibleMemory(&exclusive, length, 3, 0x90) == 0);
    Require(exclusive == hinted);
    static_cast<volatile unsigned char*>(exclusive)[0] = 1;
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(exclusive), length) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(first), length) == 0);
}

static void CheckVirtualRangeNameBounds() {
    constexpr std::uint64_t top = std::uint64_t{1} << 47;
    const auto at = [](std::uint64_t address) { return reinterpret_cast<const void*>(static_cast<std::uintptr_t>(address)); };
    struct Case { std::uint64_t address; std::uint64_t length; bool accepted; };
    const Case cases[] = {
        {0x1, 0x1000, false}, {0x1000, 0x1000, false}, {0x3000, 0x1000, false}, {0x4000, 0x1000, true}, {0x4001, 0x1000, true},
        {0xffff, 0x1000, true}, {0x10000, 0x1000, true},
        {top - 0x4000, 0x4000, true}, {top - 0x4000, 0x4001, false}, {top - 0x4000, 0x3fff, true}, {top - 0x1000, 0x1000, true}, {top - 0x1000, 0x1001, false},
        {top - 1, 1, true}, {top - 1, 2, false}, {top - 2, 1, true}, {top, 1, false}, {top, 0, false},
        {0x10000, top - 0x10000 + 1, false},
        {0x20000, 0, true}, {0x1000, 0, false}, {0, 0, false},
        {0x200020000, 0x7fffffffffff, false}, {0x200020000, ~std::uint64_t{0}, false},
        {0x7ffffffff000, 0x4000, false}, {0xffff800000000000, 0x4000, false}, {0xfffffffffffff000, 0x4000, false},
    };
    for (const auto& test : cases) {
        const int expected = test.accepted ? 0 : static_cast<int>(0x80020016u);
        Require(sceKernelSetVirtualRangeName(at(test.address), test.length, "bounds") == expected);
        Require(sceKernelClearVirtualRangeName(at(test.address), test.length) == expected);
    }
}

static void CheckVirtualRangeNames() {
    constexpr std::size_t length = 0x4000;
    void* mapping = nullptr;
    Require(sceKernelMapFlexibleMemory(&mapping, length, 3, 0) == 0);
    Require(sceKernelSetVirtualRangeName(mapping, length, nullptr) == static_cast<int>(0x8002000eu));
    Require(NamesItsCaller(mapping));
    Require(sceKernelSetVirtualRangeName(mapping, length, "first") == 0);
    Require(sceKernelSetVirtualRangeName(mapping, length, "second") == 0);
    Require(std::strcmp(NameAt(mapping), "second") == 0);
    const char* const longest = "0123456789012345678901234567890";
    Require(sceKernelSetVirtualRangeName(mapping, length, longest) == 0);
    Require(std::strcmp(NameAt(mapping), longest) == 0);
    Require(sceKernelSetVirtualRangeName(mapping, length, "01234567890123456789012345678901") == static_cast<int>(0x8002003fu));
    Require(std::strcmp(NameAt(mapping), longest) == 0);
    Require(sceKernelSetVirtualRangeName(mapping, 0, "zero") == 0);
    Require(std::strcmp(NameAt(mapping), longest) == 0);
    const auto* const unreadable = reinterpret_cast<const char*>(0x10);
    errno = 71;
    Require(sceKernelSetVirtualRangeName(mapping, length, unreadable) == static_cast<int>(0x8002000eu) && errno == 71);
    Require(std::strcmp(NameAt(mapping), longest) == 0);
    void* edge = nullptr;
    Require(sceKernelMapFlexibleMemory(&edge, length * 2, 3, 0) == 0);
    auto* const boundary = static_cast<char*>(edge) + length;
    std::memcpy(boundary - 5, "edge", 5);
    Require(sceKernelMprotect(boundary, length, 0) == 0);
    Require(sceKernelSetVirtualRangeName(mapping, length, boundary - 5) == 0);
    Require(std::strcmp(NameAt(mapping), "edge") == 0);
    std::memset(boundary - 3, 'x', 3);
    Require(sceKernelSetVirtualRangeName(mapping, length, boundary - 3) == static_cast<int>(0x8002000eu));
    Require(std::strcmp(NameAt(mapping), "edge") == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(edge), length * 2) == 0);
    void* unnamed = nullptr;
    Require(sceKernelMapNamedFlexibleMemory(&unnamed, length, 3, 0, unreadable) == SCE_KERNEL_ERROR_EFAULT && unnamed != nullptr);
    Require(NamesItsCaller(unnamed));
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(unnamed), length) == 0);
    void* refused = nullptr;
    Require(sceKernelMapNamedFlexibleMemory(&refused, length, 3, 0, "0123456789012345678901234567890123456789") == SCE_KERNEL_ERROR_ENAMETOOLONG && refused != nullptr);
    Require(NamesItsCaller(refused));
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(refused), length) == 0);
    Require(sceKernelClearVirtualRangeName(mapping, length) == 0);
    Require(std::strcmp(NameAt(mapping), "anon") == 0);
    Require(sceKernelSetVirtualRangeName(mapping, length, "before munmap") == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapping), length) == 0);
    void* again = mapping;
    Require(sceKernelMapFlexibleMemory(&again, length, 3, 0x90) == 0 && again == mapping);
    Require(NamesItsCaller(again));
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(again), length) == 0);
}

static void CheckMapNamedDirectMemoryNames() {
    constexpr std::size_t length = 0x10000;
    std::int64_t physical = 0;
    const char* const longest = "0123456789012345678901234567890";
    const struct { const char* name; int result; const char* mapped; } cases[] = {
        {longest, 0, longest},
        {"01234567890123456789012345678901", static_cast<int>(0x8002003fu), nullptr},
        {nullptr, static_cast<int>(0x8002000eu), nullptr},
        {reinterpret_cast<const char*>(0x10), static_cast<int>(0x8002000eu), nullptr},
        {"", 0, "anon"},
    };
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, length * std::size(cases), 0x10000, 0, &physical) == 0);
    void* mappings[std::size(cases)] = {};
    std::int64_t offset = 0;
    std::size_t index = 0;
    for (const auto& item : cases) {
        void*& mapping = mappings[index++];
        Require(sceKernelMapNamedDirectMemory(&mapping, length, 3, 0, physical + offset, 0x10000, item.name) == item.result);
        Require(mapping != nullptr);
        Require(item.mapped != nullptr ? std::strcmp(NameAt(mapping), item.mapped) == 0 : NamesItsCaller(mapping));
        offset += length;
    }
    for (void* mapping : mappings) Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapping), length) == 0);
    Require(sceKernelReleaseDirectMemory(physical, length * std::size(cases)) == 0);
    for (const auto& item : cases) {
        void* mapping = nullptr;
        Require(sceKernelMapNamedFlexibleMemory(&mapping, length, 3, 0, item.name) == item.result);
        Require(mapping != nullptr);
        Require(item.mapped != nullptr ? std::strcmp(NameAt(mapping), item.mapped) == 0 : NamesItsCaller(mapping));
        Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapping), length) == 0);
    }
}

static bool InTestProgram(std::uintptr_t address) {
#ifdef _WIN32
    HMODULE module = nullptr;
    return GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(address), &module) != 0 && module == GetModuleHandleW(nullptr);
#else
    Dl_info caller{};
    Dl_info own{};
    return dladdr(reinterpret_cast<const void*>(address), &caller) != 0 && dladdr(reinterpret_cast<const void*>(&NameAt), &own) != 0 && caller.dli_fbase == own.dli_fbase;
#endif
}

[[gnu::noinline]] static unsigned char* MapUnnamed(int method, std::size_t length, std::int64_t physical) {
    void* mapped = nullptr;
    switch (method) {
    case 0: Require(sceKernelMapFlexibleMemory(&mapped, length, 3, 0) == 0); break;
    case 1: Require(sceKernelMapDirectMemory(&mapped, length, 3, 0, physical, 0) == 0); break;
    case 2: Require(sceKernelMapNamedDirectMemory(&mapped, length, 3, 0, physical, 0, nullptr) == SCE_KERNEL_ERROR_EFAULT); break;
    case 3: Require(sceKernelMapNamedFlexibleMemory(&mapped, length, 3, 0, nullptr) == SCE_KERNEL_ERROR_EFAULT); break;
    default: Require(sceKernelMapNamedFlexibleMemoryInternal(&mapped, length, 3, 0, nullptr) == SCE_KERNEL_ERROR_EFAULT); break;
    }
    return static_cast<unsigned char*>(mapped);
}

static void CheckUnnamedMappingsNameTheirCaller() {
    constexpr std::size_t page = 0x4000;
    constexpr std::size_t length = page * 4;
    std::int64_t physical = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, length, page, 0, &physical) == 0);
    std::uintptr_t callers[5] = {};
    for (int method = 0; method < static_cast<int>(std::size(callers)); ++method) {
        auto* const first = MapUnnamed(method, length, physical);
        auto* const second = MapUnnamed(method, length, physical);
        callers[method] = CallerIn(NameAt(first));
        Require(InTestProgram(callers[method]));
        Require(CallerIn(NameAt(second)) == callers[method]);
        Require(CallerIn(NameAt(first + length - 1)) == callers[method]);
        Require(sceKernelSetVirtualRangeName(first + page, page, "part") == 0);
        Require(CallerIn(NameAt(first)) == callers[method] && std::strcmp(NameAt(first + page), "part") == 0 && CallerIn(NameAt(first + page * 2)) == callers[method]);
        Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(first), length) == 0);
        Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(second), length) == 0);
    }
    std::sort(std::begin(callers), std::end(callers));
    Require(std::adjacent_find(std::begin(callers), std::end(callers)) == std::end(callers));
    Require(sceKernelReleaseDirectMemory(physical, length) == 0);
}

static void CheckReleaseDropsRangeNames() {
    constexpr std::size_t length = 0x10000;
    int (APS5_VABI * const releases[])(std::int64_t, std::size_t) = {sceKernelReleaseDirectMemory, sceKernelCheckedReleaseDirectMemory};
    for (const auto release : releases) {
        std::int64_t physical = 0;
        Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, length * 2, 0x10000, 0, &physical) == 0);
        void* mapping = nullptr;
        Require(sceKernelMapNamedDirectMemory(&mapping, length * 2, 3, 0, physical, 0x10000, "before release") == 0);
        auto* const kept = static_cast<unsigned char*>(mapping) + length;
        Require(release(physical, length) == 0);
        Require(std::strcmp(NameAt(kept), "before release") == 0);
        void* again = mapping;
        Require(sceKernelMapFlexibleMemory(&again, length, 3, 0x90) == 0 && again == mapping);
        Require(NamesItsCaller(again));
        Require(std::strcmp(NameAt(kept), "before release") == 0);
        Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapping), length * 2) == 0);
        Require(sceKernelReleaseDirectMemory(physical + static_cast<std::int64_t>(length), length) == 0);
    }
}
static void CheckAudioCoprocessorProtection() {
    constexpr std::size_t length = 0x4000;
    void* writable = nullptr;
    Require(sceKernelMapFlexibleMemory(&writable, length, 0x200, 0) == 0);
    static_cast<volatile unsigned char*>(writable)[length - 1] = 7;
    Require(static_cast<volatile unsigned char*>(writable)[length - 1] == 7);
    Require(sceKernelMprotect(writable, length, 0x100) == 0);
    Require(static_cast<volatile unsigned char*>(writable)[length - 1] == 7);
    Require(sceKernelMprotect(writable, length, 0x3f2) == 0);
    static_cast<volatile unsigned char*>(writable)[0] = 9;
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(writable), length) == 0);
    void* undefined = nullptr;
    Require(sceKernelMapFlexibleMemory(&undefined, length, 0x400, 0) == SCE_KERNEL_ERROR_EINVAL && undefined == nullptr);
}

static void CheckMprotectLengthZero() {
    constexpr std::size_t length = 0x4000;
    void* mapping = nullptr;
    Require(sceKernelMapFlexibleMemory(&mapping, length, 3, 0) == 0);
    Require(sceKernelMprotect(mapping, 0, 1) == 0);
    VirtualQueryInfo info{};
    Require(sceKernelVirtualQuery(mapping, 0, &info, sizeof(info)) == 0 && info.protection == 3);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapping), length) == 0);
}

static void CheckMprotectIgnoresUndefinedBits() {
    constexpr std::size_t length = 0x4000;
    const auto check = [&](void* mapping, int protection) {
        Require(sceKernelMprotect(mapping, length, protection) == 0);
        VirtualQueryInfo info{};
        Require(sceKernelVirtualQuery(mapping, 0, &info, sizeof(info)) == 0);
        int expected = protection & 0x3f7;
        if ((expected & 0x2) != 0) expected |= 0x1;
        if ((expected & 0x80) != 0) expected |= 0x40;
        if ((expected & 0x200) != 0) expected |= 0x100;
        if (info.protection != expected)
            std::fprintf(stderr, "Memory protection 0x%x reported 0x%x, expected 0x%x\n", static_cast<unsigned>(protection), static_cast<unsigned>(info.protection), static_cast<unsigned>(expected));
        Require(info.protection == expected);
        auto* bytes = static_cast<volatile unsigned char*>(mapping);
        if ((protection & 0x222) != 0) {
            bytes[0] = 5;
            bytes[length - 1] = 7;
            Require(bytes[0] == 5 && bytes[length - 1] == 7);
        } else if ((protection & 0x117) != 0) {
            Require(bytes[0] == 5 && bytes[length - 1] == 7);
        }
    };
    void* mapping = nullptr;
    Require(sceKernelMapFlexibleMemory(&mapping, length, 3, 0) == 0);
    for (int byte = 0x80; byte <= 0xff; ++byte) check(mapping, byte - 0x100);
    for (const int protection : {0, 1, 2, 3, 4, 0x10, 0x20, 0x40, 0x80, 0x100, 0x200, 0x3f7}) {
        for (const auto undefined : {0u, 8u, 0x400u, 0x80000000u, 0xfffffc08u})
            check(mapping, static_cast<int>(static_cast<std::uint32_t>(protection) | undefined));
    }
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapping), length) == 0);
    std::int64_t physical = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, length, 0, 0, &physical) == 0);
    mapping = nullptr;
    Require(sceKernelMapDirectMemory(&mapping, length, 0xf2, 0, physical, 0) == 0);
    check(mapping, -14);
    check(mapping, 0x400);
    check(mapping, 0x100);
    check(mapping, 0x200);
    check(mapping, 0x3f7);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapping), length) == 0);
    Require(sceKernelReleaseDirectMemory(physical, length) == 0);
}

static void CheckDirectMapRefusesExecute() {
    constexpr std::size_t length = 0x4000;
    constexpr int invalid = static_cast<int>(0x80020016u);
    std::int64_t physical = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, length, 0, 0, &physical) == 0);
    for (const int protection : {5, 7, 0x35, 0x37}) {
        void* refused = nullptr;
        Require(sceKernelMapDirectMemory(&refused, length, protection, 0, physical, 0) == invalid);
        Require(refused == nullptr);
    }
    void* mapping = nullptr;
    Require(sceKernelMapDirectMemory(&mapping, length, 3, 0, physical, 0) == 0);
    Require(sceKernelMprotect(mapping, length, 7) == 0);
    VirtualQueryInfo info{};
    Require(sceKernelVirtualQuery(mapping, 0, &info, sizeof(info)) == 0 && info.protection == 7);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapping), length) == 0);
    Require(sceKernelReleaseDirectMemory(physical, length) == 0);
}

static void CheckStrictMemoryProtectionBits() {
    constexpr std::size_t length = 0x4000;
    std::int64_t physical = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, length, 0, 0, &physical) == 0);
    void* mapping = nullptr;
    Require(sceKernelMapDirectMemory(&mapping, length, 3, 0, physical, 0) == 0);
    auto* bytes = static_cast<volatile unsigned char*>(mapping);
    bytes[0] = 5;
    bytes[length - 1] = 7;
    const auto rejected = [&](auto operation) {
        bool threw = false;
        try { operation(); } catch (const std::invalid_argument&) { threw = true; }
        Require(threw);
    };
    constexpr int invalidProtection = static_cast<int>(0x80020016u);
    std::size_t available = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0);
    for (const int protection : {-256, -129, -128, -14, -1, 8, 0x400, 0x800, 0x3ff, std::numeric_limits<int>::min()}) {
        void* invalid = nullptr;
        Require(sceKernelMapFlexibleMemory(&invalid, length, protection, 0) == SCE_KERNEL_ERROR_EINVAL && invalid == nullptr);
        Require(sceKernelMapNamedFlexibleMemory(&invalid, length, protection, 0, "undefined") == SCE_KERNEL_ERROR_EINVAL && invalid == nullptr);
        std::size_t after = 0;
        Require(sceKernelAvailableFlexibleMemorySize(&after) == 0 && after == available);
        Require(sceKernelMapDirectMemory(&invalid, length, protection, 0, physical, 0) == SCE_KERNEL_ERROR_EINVAL && invalid == nullptr);
        Require(sceKernelMapDirectMemory2(&invalid, length, 0, protection, 0, physical, 0) == SCE_KERNEL_ERROR_EINVAL && invalid == nullptr);
        Require(sceKernelMapNamedDirectMemory(&invalid, length, protection, 0, physical, 0, "undefined") == SCE_KERNEL_ERROR_EINVAL && invalid == nullptr);
        if (protection == std::numeric_limits<int>::min()) rejected([&] { sceKernelMtypeprotect(mapping, length, 2, protection); });
        else Require(sceKernelMtypeprotect(mapping, length, 2, protection) == SCE_KERNEL_ERROR_EINVAL);
        VirtualQueryInfo info{};
        Require(sceKernelVirtualQuery(mapping, 0, &info, sizeof(info)) == 0);
        Require(info.protection == 3 && info.memory_type == 0);
        int type = -1;
        std::int64_t start = -1;
        std::int64_t end = -1;
        Require(sceKernelGetDirectMemoryType(physical, &type, &start, &end) == 0 && type == 0);
        Require(bytes[0] == 5 && bytes[length - 1] == 7);
    }
    for (const int flags : {0x1000000, 0x40000000, -1}) {
        void* invalid = nullptr;
        Require(sceKernelMapDirectMemory2(&invalid, length, 0, 3, flags, physical, 0) == SCE_KERNEL_ERROR_EINVAL && invalid == nullptr);
    }
    KernelBatchMapEntry batch{};
    batch.start = mapping;
    batch.length = length;
    batch.operation = 4;
    batch.type = 2;
    batch.protection = static_cast<char>(0x0b);
    int processed = -1;
    Require(sceKernelBatchMap2(&batch, 1, &processed, 0) == invalidProtection && processed == 0);
    VirtualQueryInfo afterTypeProtect{};
    Require(sceKernelVirtualQuery(mapping, 0, &afterTypeProtect, sizeof(afterTypeProtect)) == 0);
    Require(afterTypeProtect.protection == 3 && afterTypeProtect.memory_type == 0);
    batch.start = nullptr;
    processed = -1;
    Require(sceKernelBatchMap2(&batch, 1, &processed, 0) == invalidProtection && processed == 0);
    for (const std::size_t alignment : {std::size_t{1}, std::size_t{0x2000}, std::size_t{0x3000}, std::size_t{0x6000}, std::size_t{0x80000000}}) {
        void* invalid = nullptr;
        Require(sceKernelMapDirectMemory2(&invalid, length, 0, 3, 0, physical, alignment) == SCE_KERNEL_ERROR_EINVAL && invalid == nullptr);
    }
    void* invalid = nullptr;
    Require(sceKernelMapDirectMemory2(&invalid, 0, 0, 3, 0, physical, 0) == SCE_KERNEL_ERROR_EINVAL && invalid == nullptr);
    Require(sceKernelMapDirectMemory2(&invalid, length - 1, 0, 3, 0, physical, 0) == SCE_KERNEL_ERROR_EINVAL && invalid == nullptr);
    Require(sceKernelMapDirectMemory2(&invalid, length, 0, 3, 0, -1, 0) == SCE_KERNEL_ERROR_EINVAL && invalid == nullptr);
    Require(sceKernelMapNamedDirectMemory(&invalid, 0, 3, 0, physical, 0, "bad") == SCE_KERNEL_ERROR_EINVAL && invalid == nullptr);
    Require(sceKernelMapNamedDirectMemory(&invalid, length - 1, 3, 0, physical, 0, "bad") == SCE_KERNEL_ERROR_EINVAL && invalid == nullptr);
    Require(sceKernelMapNamedDirectMemory(&invalid, length, 3, 0, -1, 0, "bad") == SCE_KERNEL_ERROR_EINVAL && invalid == nullptr);
    void* mappedDirect2 = nullptr;
    Require(sceKernelMapDirectMemory2(&mappedDirect2, length, 0, 3, 0, physical, 0) == 0 && mappedDirect2 != nullptr);
    Require(static_cast<volatile unsigned char*>(mappedDirect2)[0] == 5);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mappedDirect2), length) == 0);
    void* mappedNamed = nullptr;
    Require(sceKernelMapNamedDirectMemory(&mappedNamed, length, 3, 0, physical, 0, "test_dmem_named") == 0 && mappedNamed != nullptr);
    Require(static_cast<volatile unsigned char*>(mappedNamed)[0] == 5);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mappedNamed), length) == 0);
    Require(bytes[0] == 5 && bytes[length - 1] == 7);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapping), length) == 0);
    Require(sceKernelReleaseDirectMemory(physical, length) == 0);
}

static void CheckPosixMprotectIgnoresUndefinedBits() {
    constexpr std::size_t length = 0x4000;
    auto* mapping = static_cast<volatile unsigned char*>(mmap_nid_postfix(nullptr, length, 3, 0x1002, -1, 0));
    Require(mapping != reinterpret_cast<void*>(static_cast<std::uintptr_t>(-1)));
    Require(mprotect_nid_postfix(const_cast<unsigned char*>(mapping), length, static_cast<int>(0xfffffff2u)) == 0);
    mapping[length - 1] = 5;
    Require(mapping[length - 1] == 5);
    Require(mprotect_nid_postfix(const_cast<unsigned char*>(mapping), length, 0x8 | 0x3) == 0);
    Require(munmap_nid_postfix(const_cast<unsigned char*>(mapping), length) == 0);
}

static void CheckInternalNamedFlexibleMapping() {
    constexpr std::size_t length = 0x10000;
    std::size_t before = 0;
    std::size_t available = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&before) == 0);
    void* mapped = nullptr;
    Require(sceKernelMapNamedFlexibleMemoryInternal(&mapped, length, 3, 0, "internal mapping") == 0 && mapped != nullptr);
    Require(std::strcmp(NameAt(mapped), "internal mapping") == 0);
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == before - length);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), length) == 0);
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == before);
    void* flagged = nullptr;
    Require(sceKernelMapNamedFlexibleMemoryInternal(&flagged, length, 3, 0x8000, "internal flag") == 0 && flagged != nullptr);
    Require(std::strcmp(NameAt(flagged), "internal flag") == 0);
    static_cast<volatile unsigned char*>(flagged)[length - 1] = 1;
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == before - length);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(flagged), length) == 0);
    bool rejected = false;
    void* unknown = nullptr;
    try { sceKernelMapNamedFlexibleMemoryInternal(&unknown, length, 3, 0x20000, "internal mapping"); } catch (const std::exception&) { rejected = true; }
    Require(rejected && unknown == nullptr);
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == before);
}

static void CheckFlexibleFixedReplacement() {
    constexpr std::size_t page = 0x4000;
    std::size_t before = 0;
    std::size_t available = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&before) == 0);
    void* base = nullptr;
    Require(sceKernelMapFlexibleMemory(&base, page * 4, 3, 0) == 0 && base != nullptr);
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == before - page * 4);
    auto* bytes = static_cast<unsigned char*>(base);
    for (std::size_t index = 0; index < 4; ++index) bytes[index * page] = static_cast<unsigned char>(17 + index);
    void* middle = bytes + page;
    void* replacement = middle;
    Require(sceKernelMapFlexibleMemory(&replacement, page, 3, 0x10) == 0 && replacement == middle);
    Require(bytes[0] == 17 && bytes[page] == 0 && bytes[page * 2] == 19 && bytes[page * 3] == 20);
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == before - page * 4);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(base), page * 4) == 0);
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == before);
}

static void CheckFixedReplacementDropsRangeNames() {
    constexpr std::size_t length = 0x10000;
    constexpr int fixed = 0x10;
    std::int64_t physical = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, length, 0x10000, 0, &physical) == 0);
    const auto replace = [&](int method, void* target) {
        void* mapped = target;
        switch (method) {
        case 0: Require(sceKernelMapFlexibleMemory(&mapped, length, 3, fixed) == 0); break;
        case 1: Require(sceKernelMapDirectMemory(&mapped, length, 3, fixed, physical, 0) == 0); break;
        case 2: Require(sceKernelMapDirectMemory2(&mapped, length, 0, 3, fixed, physical, 0) == 0); break;
        case 3: Require(sceKernelMapNamedDirectMemory(&mapped, length, 3, fixed, physical, 0, nullptr) == SCE_KERNEL_ERROR_EFAULT); break;
        case 4: mapped = mmap_nid_postfix(target, length, 3, 0x1002 | fixed, -1, 0); break;
        case 5:
            Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(target) + length / 2, length / 2) == 0);
            Require(sceKernelMapFlexibleMemory(&mapped, length, 3, fixed) == 0);
            break;
        default:
            Require(sceKernelReserveVirtualRange(&mapped, length, fixed, 0) == 0 && mapped == target);
            Require(sceKernelMapFlexibleMemory(&mapped, length, 3, fixed) == 0);
        }
        Require(mapped == target);
    };
    int stale = 0;
    for (int method = 0; method < 7; ++method) {
        void* base = nullptr;
        Require(sceKernelMapNamedFlexibleMemory(&base, length * 3, 3, 0, "replaced") == 0);
        auto* const middle = static_cast<unsigned char*>(base) + length;
        Require(sceKernelReleaseFlexibleMemory(middle, length) == 0);
        Require(std::strcmp(NameAt(middle), "replaced") == 0);
        replace(method, middle);
        if (std::strcmp(NameAt(middle), "replaced") == 0) {
            std::fprintf(stderr, "replacement %d kept the old range name\n", method);
            ++stale;
        }
        Require(std::strcmp(NameAt(middle - 1), "replaced") == 0);
        Require(std::strcmp(NameAt(middle + length), "replaced") == 0);
        Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(base), length * 3) == 0);
    }
    Require(sceKernelReleaseDirectMemory(physical, length) == 0);
    Require(stale == 0);
}

static void CheckMunmapScopedFlexibleRelease() {
    constexpr std::size_t page = 0x4000;
    std::size_t before = 0;
    std::size_t available = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&before) == 0);
    void* base = nullptr;
    Require(sceKernelMapFlexibleMemory(&base, page * 2, 3, 0) == 0 && base != nullptr);
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == before - page * 2);
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page, 0, 0, &phys) == 0);
    void* direct = static_cast<unsigned char*>(base) + page;
    Require(sceKernelMapDirectMemory(&direct, page, 3, 0x10, phys, 0) == 0 && direct == static_cast<unsigned char*>(base) + page);
    std::size_t mid = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&mid) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(direct), page) == 0);
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == mid);
    void* reserved = nullptr;
    Require(sceKernelReserveVirtualRange(&reserved, page * 2, 0, 0) == 0 && reserved != nullptr);
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == mid);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(reserved), page * 2) == 0);
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == mid);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(base), page) == 0);
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == mid + page);
    Require(sceKernelReleaseDirectMemory(phys, page) == 0);
    void* fresh = nullptr;
    Require(sceKernelMapFlexibleMemory(&fresh, page * 4, 3, 0) == 0 && fresh != nullptr);
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == before - page * 4);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(static_cast<unsigned char*>(fresh) + page), page * 2) == 0);
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == before - page * 2);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(fresh), page) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(static_cast<unsigned char*>(fresh) + page * 3), page) == 0);
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == before);
}

#ifndef __APPLE__
static void CheckGuestModuleUsesFlexibleMemory() {
    constexpr std::size_t moduleData = 0x10000;
    const auto path = std::filesystem::relative(GUEST_MEMORY_MODULE).generic_string();
    std::size_t before = 0;
    std::size_t available = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&before) == 0);
    void* module = dlopen_nid_postfix(path.c_str(), 2);
    Require(module != nullptr);
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available + moduleData <= before);
    void* mapped = nullptr;
    Require(sceKernelMapFlexibleMemory(&mapped, before, 3, 0) == SCE_KERNEL_ERROR_ENOMEM && mapped == nullptr);
    Require(dlclose_nid_postfix(module) == 0);
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == before);
}
#endif

static void CheckBatchMapStopsAtInvalidEntry() {
    constexpr std::size_t page = 0x4000;
    constexpr int mapFlexible = 3;
    constexpr int unmap = 1;
    constexpr int protect = 2;
    const auto flexible = [&] { return KernelBatchMapEntry{nullptr, 0, page, 3, 0, 0, mapFlexible}; };
    for (const std::int32_t operation : {5, 6, -1, std::numeric_limits<std::int32_t>::max()}) {
        KernelBatchMapEntry entries[3] = {flexible(), flexible(), flexible()};
        entries[1].operation = operation;
        int processed = -1;
        Require(sceKernelBatchMap2(entries, 3, &processed, 0) == SCE_KERNEL_ERROR_EINVAL);
        Require(processed == 1);
        Require(entries[0].start != nullptr && entries[1].start == nullptr && entries[2].start == nullptr);
        Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(entries[0].start), page) == 0);
    }
    KernelBatchMapEntry entries[3] = {flexible(), flexible(), flexible()};
    entries[1].operation = protect;
    entries[1].length = 0;
    int processed = -1;
    Require(sceKernelBatchMap2(entries, 3, &processed, 0) == SCE_KERNEL_ERROR_EINVAL);
    Require(processed == 1 && entries[0].start != nullptr);
    Require(entries[1].start == nullptr && entries[2].start == nullptr);
    KernelBatchMapEntry unmaps[2] = {entries[0], entries[0]};
    unmaps[0].operation = unmap;
    unmaps[1].operation = unmap;
    unmaps[1].length = 0;
    processed = -1;
    Require(sceKernelBatchMap2(unmaps, 2, &processed, 0) == SCE_KERNEL_ERROR_EINVAL && processed == 1);
    Require(sceKernelBatchMap2(entries, 1, &processed, 0) == 0 && processed == 1);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(entries[0].start), page) == 0);
}

static void CheckBatchMapPlacesAtTheGivenStart() {
    constexpr std::size_t page = 0x4000;
    constexpr int mapFlexible = 3;
    constexpr int unmap = 1;
    void* reserved = nullptr;
    Require(sceKernelReserveVirtualRange(&reserved, page * 2, 0, page) == 0 && reserved != nullptr);
    auto* base = static_cast<unsigned char*>(reserved);
    KernelBatchMapEntry entries[2] = {{base, 0, page, 3, 0, 0, mapFlexible}, {base + page, 0, page, 3, 0, 0, mapFlexible}};
    int processed = -1;
    Require(sceKernelBatchMap(entries, 2, &processed) == 0 && processed == 2);
    Require(entries[0].start == base && entries[1].start == base + page);
    base[0] = 0x5a;
    base[page * 2 - 1] = 0xa5;
    Require(base[0] == 0x5a && base[page * 2 - 1] == 0xa5);
    KernelBatchMapEntry unmaps[2] = {entries[0], entries[1]};
    unmaps[0].operation = unmap;
    unmaps[1].operation = unmap;
    processed = -1;
    Require(sceKernelBatchMap(unmaps, 2, &processed) == 0 && processed == 2);
}

static void CheckBatchMapPointerValidation() {
    constexpr std::size_t page = 0x4000;
    constexpr int mapFlexible = 3;
    constexpr int unmap = 1;
    void* reserved = nullptr;
    Require(sceKernelReserveVirtualRange(&reserved, page, 0, page) == 0 && reserved != nullptr);
    auto* base = static_cast<unsigned char*>(reserved);
    KernelBatchMapEntry validFixed{base, 0, page, 3, 0, 0, mapFlexible};
    KernelBatchMapEntry validDynamic{nullptr, 0, page, 3, 0, 0, mapFlexible};
    int processed = -1;
    Require(sceKernelBatchMap(nullptr, 1, &processed) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelBatchMap(nullptr, 0, &processed) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelBatchMap2(nullptr, 1, &processed, 0) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelBatchMap2(nullptr, 0, &processed, 0) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelBatchMap(&validFixed, -1, &processed) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelBatchMap2(&validDynamic, -1, &processed, 0) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelBatchMap(&validFixed, 0, nullptr) == 0);
    Require(sceKernelBatchMap2(&validDynamic, 0, nullptr, 0) == 0);
    for (const std::uintptr_t address : {std::uintptr_t{0x10}, ~std::uintptr_t{0xfff}}) {
        auto* badOut = reinterpret_cast<int*>(address);
        errno = 71;
        Require(sceKernelBatchMap(&validFixed, 0, badOut) == SCE_KERNEL_ERROR_EFAULT);
        Require(errno == 71);
        errno = 71;
        Require(sceKernelBatchMap2(&validDynamic, 0, badOut, 0) == SCE_KERNEL_ERROR_EFAULT);
        Require(errno == 71);
    }
    KernelBatchMapEntry mapItem = validFixed;
    Require(sceKernelBatchMap(&mapItem, 1, &processed) == 0 && processed == 1);
    KernelBatchMapEntry unmapItem{mapItem.start, 0, page, 0, 0, 0, unmap};
    for (const std::uintptr_t address : {std::uintptr_t{0x10}, ~std::uintptr_t{0xfff}}) {
        auto* badOut = reinterpret_cast<int*>(address);
        errno = 71;
        Require(sceKernelBatchMap(&unmapItem, 1, badOut) == SCE_KERNEL_ERROR_EFAULT);
        Require(errno == 71);
    }
    void* roPage = nullptr;
    Require(sceKernelReserveVirtualRange(&roPage, page, 0, page) == 0 && roPage != nullptr);
    KernelBatchMapEntry roMapItem{roPage, 0, page, 1, 0, 0, mapFlexible};
    Require(sceKernelBatchMap(&roMapItem, 1, nullptr) == 0);
    auto* roOut = static_cast<int*>(roPage);
    errno = 71;
    Require(sceKernelBatchMap(&unmapItem, 1, roOut) == SCE_KERNEL_ERROR_EFAULT);
    Require(errno == 71);
    KernelBatchMapEntry roUnmapItem{roPage, 0, page, 0, 0, 0, unmap};
    Require(sceKernelBatchMap(&roUnmapItem, 1, nullptr) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(roPage), page) == 0);
    Require(sceKernelBatchMap(&unmapItem, 1, nullptr) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(reserved), page) == 0);
}

static void CheckVirtualQueryFindsNeighbours() {
    constexpr std::size_t page = 0x4000;
    void* low = nullptr;
    void* high = nullptr;
    Require(sceKernelMapNamedFlexibleMemory(&low, page * 4, 3, 0, "neighbours") == 0 && low != nullptr);
    Require(sceKernelMapFlexibleMemory(&high, page, 3, 0) == 0 && high != nullptr);
    auto* lowBytes = static_cast<unsigned char*>(low);
    VirtualQueryInfo info{};
    Require(sceKernelVirtualQuery(lowBytes + page, 0, &info, sizeof(info)) == 0);
    Require(info.start == reinterpret_cast<std::uintptr_t>(low) && info.end == reinterpret_cast<std::uintptr_t>(low) + page * 4);
    Require(sceKernelMprotect(lowBytes + page, page, 1) == 0);
    Require(sceKernelVirtualQuery(lowBytes + page, 0, &info, sizeof(info)) == 0);
    Require(info.start == reinterpret_cast<std::uintptr_t>(low) + page && info.end == reinterpret_cast<std::uintptr_t>(low) + page * 2 && info.protection == 1);
    Require(sceKernelVirtualQuery(lowBytes + page * 2, 0, &info, sizeof(info)) == 0);
    Require(info.start == reinterpret_cast<std::uintptr_t>(low) + page * 2 && info.end == reinterpret_cast<std::uintptr_t>(low) + page * 4 && info.protection == 3);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(lowBytes + page * 2), page) == 0);
    Require(sceKernelVirtualQuery(lowBytes + page * 2, 0, &info, sizeof(info)) != 0);
    Require(sceKernelVirtualQuery(lowBytes + page * 2, 1, &info, sizeof(info)) == 0);
    Require(info.start == reinterpret_cast<std::uintptr_t>(low) + page * 3 && info.end == reinterpret_cast<std::uintptr_t>(low) + page * 4);
    Require(sceKernelVirtualQuery(lowBytes + page * 3, 0, &info, sizeof(info)) == 0 && info.start == reinterpret_cast<std::uintptr_t>(low) + page * 3);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(low), page * 2) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(lowBytes + page * 3), page) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(high), page) == 0);
}

static void RequireRange(const unsigned char* base, std::size_t page, std::size_t first, std::size_t last, int protection, std::source_location location = std::source_location::current()) {
    constexpr std::size_t pageBytes = 0x4000;
    const auto start = reinterpret_cast<std::uintptr_t>(base) + first * pageBytes;
    const auto end = reinterpret_cast<std::uintptr_t>(base) + last * pageBytes;
    auto* address = const_cast<unsigned char*>(base) + page * pageBytes;
    VirtualQueryInfo info{};
    Require(sceKernelVirtualQuery(address, 0, &info, sizeof(info)) == 0, location);
    Require(info.start == start && info.end == end && info.protection == protection, location);
    void* rangeStart = nullptr;
    void* rangeEnd = nullptr;
    int rangeProtection = -1;
    Require(sceKernelQueryMemoryProtection(address, &rangeStart, &rangeEnd, &rangeProtection) == 0, location);
    Require(reinterpret_cast<std::uintptr_t>(rangeStart) == start && reinterpret_cast<std::uintptr_t>(rangeEnd) == end && rangeProtection == protection, location);
}

static void MapFixedPages(unsigned char* base, std::size_t first, std::size_t count, int protection, std::int64_t phys, std::source_location location = std::source_location::current()) {
    constexpr std::size_t page = 0x4000;
    void* const target = base + first * page;
    void* mapped = target;
    if (phys < 0) Require(sceKernelMapFlexibleMemory(&mapped, count * page, protection, 0x10) == 0, location);
    else Require(sceKernelMapDirectMemory(&mapped, count * page, protection, 0x10, phys, 0) == 0, location);
    Require(mapped == target, location);
}

static void CheckVirtualQueryReportsOneRangePerMap() {
    constexpr std::size_t page = 0x4000;
    constexpr std::size_t pages = 8;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * pages, 0, 0, &phys) == 0);
    void* reserved = nullptr;
    Require(sceKernelReserveVirtualRange(&reserved, page * pages, 0, 0) == 0);
    auto* const base = static_cast<unsigned char*>(reserved);
    for (const auto wholePhys : {std::int64_t{-1}, phys}) {
        MapFixedPages(base, 0, 1, 3, -1);
        MapFixedPages(base, 1, 2, 1, -1);
        MapFixedPages(base, 3, 2, 3, phys);
        MapFixedPages(base, 0, pages, 3, wholePhys);
        for (std::size_t index = 0; index < pages; ++index) RequireRange(base, index, 0, pages, 3);

        Require(sceKernelMprotect(base + page * 2, page * 3, 1) == 0);
        RequireRange(base, 0, 0, 2, 3);
        RequireRange(base, 3, 2, 5, 1);
        RequireRange(base, 7, 5, pages, 3);
        Require(sceKernelMprotect(base + page * 3, page, 0x13) == 0);
        RequireRange(base, 2, 2, 3, 1);
        RequireRange(base, 3, 3, 4, 0x13);
        RequireRange(base, 4, 4, 5, 1);
        Require(sceKernelMprotect(base + page * 3, page, 1) == 0);
        RequireRange(base, 3, 2, 5, 1);
        Require(sceKernelMprotect(base + page * 2, page * 3, 3) == 0);
        for (std::size_t index = 0; index < pages; ++index) RequireRange(base, index, 0, pages, 3);

        MapFixedPages(base, 3, 2, 3, wholePhys < 0 ? phys : -1);
        for (const int protection : {3, 1}) {
            Require(sceKernelMprotect(base, page * pages, protection) == 0);
            RequireRange(base, 0, 0, 3, protection);
            RequireRange(base, 4, 3, 5, protection);
            RequireRange(base, 5, 5, pages, protection);
        }
    }
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(base), page * pages) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page * pages) == 0);

    constexpr std::size_t unrounded = page + 0x1001;
    auto* const rounded = static_cast<unsigned char*>(mmap_nid_postfix(nullptr, unrounded, 3, 0x1002, -1, 0));
    Require(rounded != reinterpret_cast<void*>(static_cast<std::uintptr_t>(-1)));
    RequireRange(rounded, 0, 0, 2, 3);
    RequireRange(rounded, 1, 0, 2, 3);
    Require(sceKernelMprotect(rounded + page + 0x10, 0x20, 1) == 0);
    RequireRange(rounded, 0, 0, 1, 3);
    RequireRange(rounded, 1, 1, 2, 1);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(rounded), page * 2) == 0);
}

static void CheckVirtualQueryKeepsSeparateMapsApart() {
    constexpr std::size_t page = 0x4000;
    constexpr std::size_t pages = 8;
    void* reserved = nullptr;
    Require(sceKernelReserveVirtualRange(&reserved, page * pages, 0, 0) == 0);
    auto* const base = static_cast<unsigned char*>(reserved);
    MapFixedPages(base, 0, 4, 3, -1);
    MapFixedPages(base, 4, 4, 3, -1);
    RequireRange(base, 3, 0, 4, 3);
    RequireRange(base, 4, 4, pages, 3);
    Require(sceKernelMprotect(base + page * 3, page * 2, 1) == 0);
    RequireRange(base, 3, 3, 4, 1);
    RequireRange(base, 4, 4, 5, 1);
    Require(sceKernelMprotect(base, page * pages, 3) == 0);
    RequireRange(base, 3, 0, 4, 3);
    RequireRange(base, 4, 4, pages, 3);

    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(base + page), page * 2) == 0);
    VirtualQueryInfo info{};
    Require(sceKernelVirtualQuery(base + page, 0, &info, sizeof(info)) == SCE_KERNEL_ERROR_EACCES);
    RequireRange(base, 0, 0, 1, 3);
    RequireRange(base, 3, 3, 4, 3);
    MapFixedPages(base, 1, 2, 3, -1);
    RequireRange(base, 0, 0, 1, 3);
    RequireRange(base, 2, 1, 3, 3);
    RequireRange(base, 3, 3, 4, 3);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(base), page * pages) == 0);
}

static void CheckVirtualQueryReportsOneRangePerPoolCommit() {
    constexpr std::size_t page = 0x4000;
    constexpr std::size_t block = 0x10000 / page;
    constexpr std::size_t poolBytes = std::size_t{2} << 20;
    constexpr int fixed = 0x10;
    void* pool = nullptr;
    Require(sceKernelMemoryPoolReserve(nullptr, poolBytes, poolBytes, 0, &pool) == 0);
    auto* const base = static_cast<unsigned char*>(pool);
    Require(sceKernelMemoryPoolCommit(base + page * block, page * block, 0, 3, 0) == 0);
    Require(sceKernelMemoryPoolReserve(pool, poolBytes, poolBytes, fixed, &pool) == 0 && pool == base);
    Require(sceKernelMemoryPoolCommit(base, page * block * 3, 0, 3, 0) == 0);
    for (std::size_t index = 0; index < block * 3; ++index) RequireRange(base, index, 0, block * 3, 3);

    Require(sceKernelMprotect(base + page * block, page * block, 1) == 0);
    RequireRange(base, 0, 0, block, 3);
    RequireRange(base, block, block, block * 2, 1);
    RequireRange(base, block * 2, block * 2, block * 3, 3);
    Require(sceKernelMprotect(base + page * block, page * block, 3) == 0);
    RequireRange(base, block, 0, block * 3, 3);

    Require(sceKernelMprotect(base + page * block, page * block * 2, 0) == 0);
    Require(sceKernelMemoryPoolDecommit(base + page * block, page * block, 0) == 0);
    RequireRange(base, 0, 0, block, 3);
    RequireRange(base, block * 2, block * 2, block * 3, 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(base), poolBytes) == 0);
}

static void CheckVirtualQueryKeepsRangesApartAfterPoolCalls() {
    constexpr std::size_t page = 0x4000;
    constexpr std::size_t pages = 4;
    void* reserved = nullptr;
    Require(sceKernelReserveVirtualRange(&reserved, page * pages, 0, 0) == 0);
    auto* const base = static_cast<unsigned char*>(reserved);

    MapFixedPages(base, 0, 3, 3, -1);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(base + page), page) == 0);
    Require(sceKernelMemoryPoolCommit(base, page * 3, 0, 3, 0) == 0);
    RequireRange(base, 0, 0, 1, 3);
    RequireRange(base, 2, 2, 3, 3);

    MapFixedPages(base, 0, 3, 3, -1);
    Require(sceKernelMemoryPoolDecommit(base + page, page, 0) == 0);
    RequireRange(base, 1, 1, 2, 0);
    Require(sceKernelMprotect(base + page, page, 3) == 0);
    for (std::size_t index = 0; index < 3; ++index) RequireRange(base, index, 0, 3, 3);

    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * (pages + 2), 0, 0, &phys) == 0);
    MapFixedPages(base, 0, pages, 3, phys);
    MapFixedPages(base, 1, 2, 3, phys + static_cast<std::int64_t>(page * pages));
    Require(sceKernelMemoryPoolCommit(base, page * pages, 0, 3, 0) == 0);
    const auto requireDirect = [&](std::size_t index, std::size_t first, std::size_t last, std::size_t physicalPage, std::source_location location = std::source_location::current()) {
        VirtualQueryInfo info{};
        Require(sceKernelVirtualQuery(base + index * page, 0, &info, sizeof(info)) == 0, location);
        Require(info.start == reinterpret_cast<std::uintptr_t>(base) + first * page && info.end == reinterpret_cast<std::uintptr_t>(base) + last * page, location);
        Require(info.is_direct == 1 && info.offset == static_cast<std::uint64_t>(phys) + physicalPage * page, location);
    };
    requireDirect(0, 0, 1, 0);
    requireDirect(1, 1, 3, pages);
    requireDirect(2, 1, 3, pages);
    requireDirect(3, 3, 4, 3);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(base), page * pages) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page * (pages + 2)) == 0);
}

static void CheckPoolCommitAcrossDirectPage() {
    constexpr std::size_t page = 0x4000;
    constexpr std::size_t pages = 5;
    void* reserved = nullptr;
    Require(sceKernelReserveVirtualRange(&reserved, page * pages, 0, 0) == 0);
    auto* const base = static_cast<unsigned char*>(reserved);
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page, 0, 0, &phys) == 0);
    MapFixedPages(base, 2, 1, 3, phys);
    Require(sceKernelSetVirtualRangeName(base, page * pages, "") == 0);
    Require(sceKernelMemoryPoolCommit(base, page * pages, 0, 3, 0) == 0);
    RequireRange(base, 0, 0, 2, 3);
    RequireRange(base, 1, 0, 2, 3);
    RequireRange(base, 2, 2, 3, 3);
    RequireRange(base, 3, 3, 5, 3);
    RequireRange(base, 4, 3, 5, 3);
    VirtualQueryInfo info{};
    Require(sceKernelVirtualQuery(base + page * 2, 0, &info, sizeof(info)) == 0);
    Require(info.is_direct == 1 && info.offset == static_cast<std::uint64_t>(phys));
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(base), page * pages) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page) == 0);
}

static void CheckVirtualQueryReadsOneState() {
    constexpr std::size_t page = 0x4000;
    constexpr std::size_t pages = 8;
    constexpr int wantedQueries = 20000;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * pages, 0, 0, &phys) == 0);
    for (const bool direct : {false, true}) {
        void* mapped = nullptr;
        Require((direct ? sceKernelMapDirectMemory(&mapped, page * pages, 3, 0, phys, 0) : sceKernelMapFlexibleMemory(&mapped, page * pages, 3, 0)) == 0);
        auto* const base = static_cast<unsigned char*>(mapped);
        std::atomic<int> queries{0};
        std::atomic<int> changes{0};
        std::thread protector([&] {
            while (queries.load() < wantedQueries) Require(sceKernelMprotect(base + page * 2, page * 3, changes.fetch_add(1) % 2 == 0 ? 1 : 3) == 0);
        });
        while (changes.load() < 2) std::this_thread::yield();
        const auto start = reinterpret_cast<std::uintptr_t>(base);
        for (; queries.load() < wantedQueries; queries.fetch_add(1)) {
            VirtualQueryInfo info{};
            Require(sceKernelVirtualQuery(base + page * 3, 0, &info, sizeof(info)) == 0);
            const bool whole = info.start == start && info.end == start + page * pages;
            const bool middle = info.start == start + page * 2 && info.end == start + page * 5;
            Require(info.protection == 3 ? whole : info.protection == 1 && middle);
        }
        protector.join();
        Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(base), page * pages) == 0);
    }
    Require(sceKernelReleaseDirectMemory(phys, page * pages) == 0);
}

static void CheckVirtualQueryReadsItsNeighboursOnce() {
    constexpr std::size_t page = 0x4000;
    constexpr std::size_t pages = 3;
    constexpr int wantedQueries = 20000;
    struct Step {
        std::size_t page;
        int protection;
    };
    constexpr std::array<Step, 4> steps{{{2, 3}, {0, 1}, {0, 3}, {2, 1}}};
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * pages, 0, 0, &phys) == 0);
    void* mapped = nullptr;
    Require(sceKernelMapDirectMemory(&mapped, page * pages, 3, 0, phys, 0) == 0);
    auto* const base = static_cast<unsigned char*>(mapped);
    Require(sceKernelMprotect(base + page * steps.back().page, page, steps.back().protection) == 0);
    std::atomic<int> queries{0};
    std::atomic<int> changes{0};
    std::thread protector([&] {
        while (queries.load() < wantedQueries) {
            const auto& step = steps[static_cast<std::size_t>(changes.load()) % steps.size()];
            Require(sceKernelMprotect(base + page * step.page, page, step.protection) == 0);
            changes.fetch_add(1);
        }
    });
    while (changes.load() < 2) std::this_thread::yield();
    const auto middle = reinterpret_cast<std::uintptr_t>(base) + page;
    for (; queries.load() < wantedQueries; queries.fetch_add(1)) {
        VirtualQueryInfo info{};
        Require(sceKernelVirtualQuery(base + page, 0, &info, sizeof(info)) == 0);
        Require(info.protection == 3 && info.start <= middle && info.end >= middle + page);
        Require(info.start != middle || info.end != middle + page);
    }
    protector.join();
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(base), page * pages) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page * pages) == 0);
}

static void CheckVirtualQueryOfADirectMapAcrossAllocations() {
    constexpr std::size_t page = 0x4000;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 4, 0, 0, &phys) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page * 4) == 0);
    const auto limit = phys + static_cast<std::int64_t>(page * 4);
    std::int64_t low = 0;
    std::int64_t high = 0;
    Require(sceKernelAllocateDirectMemory(phys, limit, page * 2, 0, 0, &low) == 0 && low == phys);
    Require(sceKernelAllocateDirectMemory(phys, limit, page * 2, 0, 0, &high) == 0 && high == phys + static_cast<std::int64_t>(page * 2));
    void* mapped = nullptr;
    Require(sceKernelMapDirectMemory(&mapped, page * 4, 3, 0, phys, 0) == 0);
    auto* const base = static_cast<unsigned char*>(mapped);
    const auto requireDirect = [&](std::size_t index, std::size_t first, std::size_t last, int type, std::source_location location = std::source_location::current()) {
        VirtualQueryInfo info{};
        Require(sceKernelVirtualQuery(base + index * page, 0, &info, sizeof(info)) == 0, location);
        Require(info.start == reinterpret_cast<std::uintptr_t>(base) + first * page && info.end == reinterpret_cast<std::uintptr_t>(base) + last * page, location);
        Require(info.is_direct == 1 && info.memory_type == type && info.offset == static_cast<std::uint64_t>(phys) + first * page, location);
    };
    for (std::size_t index = 0; index < 4; ++index) requireDirect(index, 0, 4, 0);
    Require(sceKernelMtypeprotect(base + page, page * 2, 3, 3) == 0);
    requireDirect(0, 0, 1, 0);
    requireDirect(1, 1, 3, 3);
    requireDirect(2, 1, 3, 3);
    requireDirect(3, 3, 4, 0);
    Require(sceKernelMtypeprotect(base + page, page * 2, 0, 3) == 0);
    for (std::size_t index = 0; index < 4; ++index) requireDirect(index, 0, 4, 0);
    Require(sceKernelReleaseDirectMemory(high, page * 2) == 0);
    requireDirect(1, 0, 2, 0);
    Require(sceKernelReleaseDirectMemory(low, page * 2) == 0);
}

static void CheckVirtualQueryFindsNextReservation() {
    constexpr std::size_t page = 0x4000;
    void* free = nullptr;
    Require(sceKernelReserveVirtualRange(&free, page * 3, 0, 0) == 0 && free != nullptr);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(free), page * 3) == 0);
    void* reserved = static_cast<unsigned char*>(free) + page;
    Require(sceKernelReserveVirtualRange(&reserved, page * 2, 0x10, 0) == 0 && reserved == static_cast<unsigned char*>(free) + page);
    VirtualQueryInfo direct{};
    VirtualQueryInfo next{};
    Require(sceKernelVirtualQuery(reserved, 0, &direct, sizeof(direct)) == 0);
    Require(direct.start == reinterpret_cast<std::uintptr_t>(reserved) && direct.end == reinterpret_cast<std::uintptr_t>(reserved) + page * 2 && direct.is_committed == 0 && direct.is_flexible == 0);
    Require(sceKernelVirtualQuery(free, 0, &next, sizeof(next)) != 0);
    Require(sceKernelVirtualQuery(free, 1, &next, sizeof(next)) == 0);
    Require(std::memcmp(&direct, &next, sizeof(direct)) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(reserved), page * 2) == 0);

    Require(sceKernelReserveVirtualRange(&reserved, page * 2, 0x10, 0) == 0 && reserved == static_cast<unsigned char*>(free) + page);
    void* mapped = reserved;
    Require(sceKernelMapFlexibleMemory(&mapped, page, 3, 0x10) == 0 && mapped == reserved);
    VirtualQueryInfo fragment{};
    Require(sceKernelVirtualQuery(static_cast<unsigned char*>(reserved) + page, 0, &fragment, sizeof(fragment)) == 0);
    Require(fragment.start == reinterpret_cast<std::uintptr_t>(reserved) + page && fragment.end == reinterpret_cast<std::uintptr_t>(reserved) + page * 2 && fragment.is_committed == 0);
    Require(sceKernelVirtualQuery(free, 1, &next, sizeof(next)) == 0);
    Require(next.start == reinterpret_cast<std::uintptr_t>(reserved) && next.end == reinterpret_cast<std::uintptr_t>(reserved) + page && next.is_flexible != 0);
    Require(sceKernelVirtualQuery(reinterpret_cast<void*>(next.start), 0, &direct, sizeof(direct)) == 0);
    Require(std::memcmp(&direct, &next, sizeof(direct)) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(reserved), page) == 0);
    Require(sceKernelVirtualQuery(free, 1, &next, sizeof(next)) == 0);
    Require(sceKernelVirtualQuery(reinterpret_cast<void*>(next.start), 0, &direct, sizeof(direct)) == 0);
    Require(std::memcmp(&direct, &next, sizeof(direct)) == 0 && std::memcmp(&fragment, &next, sizeof(next)) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(reserved) + page, page) == 0);
}

static void CheckReleaseFindsEveryDirectMapping() {
    constexpr std::size_t page = 0x4000;
    constexpr std::size_t pieces = 48;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * pieces, 0, 0, &phys) == 0);
    void* mapped[pieces] = {};
    for (std::size_t index = 0; index < pieces; ++index) {
        const auto piece = pieces - 1 - index;
        Require(sceKernelMapDirectMemory(&mapped[piece], page, 3, 0, phys + static_cast<std::int64_t>(piece * page), 0) == 0);
        static_cast<unsigned char*>(mapped[piece])[0] = static_cast<unsigned char>(piece);
    }
    void* alias = nullptr;
    Require(sceKernelMapDirectMemory(&alias, page * 2, 3, 0, phys + static_cast<std::int64_t>(page * 10), 0) == 0);
    Require(static_cast<unsigned char*>(alias)[0] == 10 && static_cast<unsigned char*>(alias)[page] == 11);
    Require(sceKernelReleaseDirectMemory(phys + static_cast<std::int64_t>(page * 10), page * 3) == 0);
    VirtualQueryInfo info{};
    for (std::size_t index = 0; index < pieces; ++index) {
        const bool released = index >= 10 && index < 13;
        Require((sceKernelVirtualQuery(mapped[index], 0, &info, sizeof(info)) == 0) != released);
    }
    Require(sceKernelVirtualQuery(alias, 0, &info, sizeof(info)) != 0);
    Require(sceKernelReleaseDirectMemory(phys, page * 10) == 0);
    Require(sceKernelReleaseDirectMemory(phys + static_cast<std::int64_t>(page * 13), page * (pieces - 13)) == 0);
    for (std::size_t index = 0; index < pieces; ++index) Require(sceKernelVirtualQuery(mapped[index], 0, &info, sizeof(info)) != 0);
}

static void CheckReleaseSkipsFreePages() {
    constexpr std::size_t page = 0x4000;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 4, 0, 0, &phys) == 0);
    void* mapped = nullptr;
    Require(sceKernelMapDirectMemory(&mapped, page * 4, 3, 0, phys, 0) == 0);
    Require(sceKernelReleaseDirectMemory(phys + static_cast<std::int64_t>(page), page) == 0);
    Require(sceKernelReleaseDirectMemory(phys + static_cast<std::int64_t>(page), page) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page * 3) == 0);
    VirtualQueryInfo info{};
    Require(sceKernelVirtualQuery(mapped, 0, &info, sizeof(info)) != 0);
    Require(sceKernelVirtualQuery(static_cast<unsigned char*>(mapped) + page * 3, 0, &info, sizeof(info)) == 0);
    Require(sceKernelCheckedReleaseDirectMemory(phys, page) == SCE_KERNEL_ERROR_ENOENT);
    Require(sceKernelCheckedReleaseDirectMemory(phys + static_cast<std::int64_t>(page * 3), page) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page * 4) == 0);
}

static void CheckCheckedReleaseDirectMemory() {
    constexpr std::size_t page = 0x4000;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 2, 0, 0, &phys) == 0);
    Require(sceKernelCheckedReleaseDirectMemory(phys + 1, page) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelCheckedReleaseDirectMemory(phys, page + 1) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelCheckedReleaseDirectMemory(phys, 0) == 0);
    Require(sceKernelCheckedReleaseDirectMemory(phys, page * 3) == SCE_KERNEL_ERROR_ENOENT);
    void* mapped = nullptr;
    Require(sceKernelMapDirectMemory(&mapped, page * 2, 3, 0, phys, 0) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), page * 2) == 0);
    Require(sceKernelCheckedReleaseDirectMemory(phys + page, page) == 0);
    Require(sceKernelCheckedReleaseDirectMemory(phys, page * 2) == SCE_KERNEL_ERROR_ENOENT);
    Require(sceKernelCheckedReleaseDirectMemory(phys, page) == 0);
    Require(sceKernelCheckedReleaseDirectMemory(phys, page) == SCE_KERNEL_ERROR_ENOENT);
}

static void CheckDirectMemoryFollowsPhysicalPages() {
    constexpr std::size_t page = 0x4000;
    std::int64_t invalidPhys = -1;
    Require(sceKernelAllocateDirectMemory(-1, 0x10000, page, 0, 0, &invalidPhys) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelAllocateDirectMemory(0x20000, 0x10000, page, 0, 0, &invalidPhys) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelAllocateDirectMemory(0, 0x10000, 0, 0, 0, &invalidPhys) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelAllocateDirectMemory(0, 0x10000, page + 1, 0, 0, &invalidPhys) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelAllocateDirectMemory(0, 0x10000, page, 0, 0, nullptr) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelAllocateDirectMemory(0, 0x10000, page, page - 1, 0, &invalidPhys) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelReleaseDirectMemory(-1, page) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelReleaseDirectMemory(0, 0) == 0);
    Require(sceKernelReleaseDirectMemory(1, page) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelReleaseDirectMemory(0, page + 1) == SCE_KERNEL_ERROR_EINVAL);
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 2, 0, 0, &phys) == 0);
    void* first = nullptr;
    Require(sceKernelMapDirectMemory(&first, page * 2, 3, 0, phys, 0) == 0);
    Require(!DirectMemoryAliased_nid_postfix(reinterpret_cast<std::uintptr_t>(first), page));
    Require(!DirectMemoryAliased_nid_postfix(reinterpret_cast<std::uintptr_t>(first) + page, page));
    static_cast<unsigned char*>(first)[0] = 11;
    static_cast<unsigned char*>(first)[page + 5] = 22;
    errno = 71;
    Require(sceKernelEnableDmemAliasing() == 0 && errno == 71);
    void* alias = nullptr;
    Require(sceKernelMapDirectMemory(&alias, page, 3, 0, phys + page, 0) == 0);
    Require(DirectMemoryAliased_nid_postfix(reinterpret_cast<std::uintptr_t>(alias), page));
    Require(DirectMemoryAliased_nid_postfix(reinterpret_cast<std::uintptr_t>(first) + page, page));
    Require(!DirectMemoryAliased_nid_postfix(reinterpret_cast<std::uintptr_t>(first), page));
    Require(alias != first && static_cast<unsigned char*>(alias)[5] == 22);
    static_cast<unsigned char*>(alias)[5] = 37;
    Require(static_cast<unsigned char*>(first)[page + 5] == 37);
    static_cast<unsigned char*>(first)[page + 6] = 48;
    Require(static_cast<unsigned char*>(alias)[6] == 48);
    Require(sceKernelMprotect(alias, page, 1) == 0);
    static_cast<unsigned char*>(first)[page + 5] = 59;
    Require(static_cast<unsigned char*>(alias)[5] == 59);
    Require(sceKernelMprotect(alias, page, 3) == 0);
    static_cast<unsigned char*>(alias)[5] = 22;
    Require(static_cast<unsigned char*>(first)[page + 5] == 22);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(alias), page) == 0);
    Require(!DirectMemoryAliased_nid_postfix(reinterpret_cast<std::uintptr_t>(first) + page, page));
    static_cast<unsigned char*>(first)[page + 5] = 22;
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(first), page * 2) == 0);
    void* filler = nullptr;
    Require(sceKernelMapFlexibleMemory(&filler, page * 2, 3, 0) == 0);
    void* second = nullptr;
    Require(sceKernelMapDirectMemory(&second, page, 3, 0, phys + page, 0) == 0);
    Require(second != first && static_cast<unsigned char*>(second)[5] == 22);
    void* reserved = nullptr;
    Require(sceKernelReserveVirtualRange(&reserved, page, 0, 0) == 0);
    void* fixed = reserved;
    Require(sceKernelMapDirectMemory(&fixed, page, 1, 0x10, phys, 0) == 0);
    Require(fixed == reserved && static_cast<unsigned char*>(fixed)[0] == 11);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(fixed), page) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(second), page) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page * 2) == 0);
    std::int64_t again = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 2, 0, 0, &again) == 0 && again == phys);
    void* fresh = nullptr;
    Require(sceKernelMapDirectMemory(&fresh, page * 2, 3, 0, again, 0) == 0);
    Require(static_cast<unsigned char*>(fresh)[0] == 0 && static_cast<unsigned char*>(fresh)[page + 5] == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(fresh), page * 2) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(filler), page * 2) == 0);
    Require(sceKernelReleaseDirectMemory(again, page * 2) == 0);
}

static void CheckDirectMemoryBecomesExecutable() {
    constexpr std::size_t page = 0x4000;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page, 0, 0, &phys) == 0);
    void* mapped = nullptr;
    Require(sceKernelMapDirectMemory(&mapped, page, 3, 0, phys, 0) == 0);
    constexpr std::array<unsigned char, 6> code{0xb8, 0x2a, 0x00, 0x00, 0x00, 0xc3};
    std::memcpy(mapped, code.data(), code.size());
    Require(sceKernelMprotect(mapped, page, 5) == 0);
    Require(reinterpret_cast<int (*)()>(mapped)() == 42);
    Require(sceKernelMprotect(mapped, page, 7) == 0);
    static_cast<unsigned char*>(mapped)[1] = 0x2b;
    Require(reinterpret_cast<int (*)()>(mapped)() == 43);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), page) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page) == 0);
}

#ifndef _WIN32
static void CheckDirectMemoryReleasesHostDescriptors() {
    constexpr std::size_t page = 0x4000;
    const int before = dup(0);
    Require(before >= 0 && close(before) == 0);
    for (int round = 0; round < 64; ++round) {
        std::int64_t phys = 0;
        Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page, 0, 0, &phys) == 0);
        void* mapped = nullptr;
        Require(sceKernelMapDirectMemory(&mapped, page, 3, 0, phys, 0) == 0);
        Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), page) == 0);
        Require(sceKernelReleaseDirectMemory(phys, page) == 0);
    }
    const int after = dup(0);
    Require(after == before && close(after) == 0);
}
#endif

static void CheckSparseDirectMemoryBacking() {
    constexpr std::size_t page = 0x4000;
    constexpr std::size_t size = 256u * 1024u * 1024u;
    std::int64_t physical = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, size, 0, 0, &physical) == 0);
    void* first = nullptr;
    void* last = nullptr;
    Require(sceKernelMapDirectMemory(&first, page, 3, 0, physical, 0) == 0);
    Require(sceKernelMapDirectMemory(&last, page, 3, 0, physical + size - page, 0) == 0);
    auto* firstBytes = static_cast<unsigned char*>(first);
    auto* lastBytes = static_cast<unsigned char*>(last);
    Require(firstBytes[0] == 0 && firstBytes[page - 1] == 0 && lastBytes[0] == 0 && lastBytes[page - 1] == 0);
    firstBytes[0] = 17;
    lastBytes[page - 1] = 29;
    void* alias = nullptr;
    Require(sceKernelMapDirectMemory(&alias, page, 3, 0, physical + size - page, 0) == 0);
    auto* aliasBytes = static_cast<unsigned char*>(alias);
    Require(aliasBytes[page - 1] == 29 && aliasBytes[0] == 0);
    aliasBytes[page - 1] = 41;
    Require(lastBytes[page - 1] == 41 && firstBytes[0] == 17);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(last), page) == 0 && sceKernelMunmap(reinterpret_cast<std::uint64_t>(alias), page) == 0);
    last = nullptr;
    Require(sceKernelMapDirectMemory(&last, page, 3, 0, physical + size - page, 0) == 0);
    Require(static_cast<unsigned char*>(last)[page - 1] == 41);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(first), page) == 0 && sceKernelMunmap(reinterpret_cast<std::uint64_t>(last), page) == 0);
    Require(sceKernelReleaseDirectMemory(physical, size) == 0);
}

#if defined(__linux__) && !defined(ANYPS5_ENABLE_ASAN) && !defined(ANYPS5_ENABLE_TSAN)
static void CheckReusedDirectMemoryIsZeroedWithoutFaultingAgain() {
    constexpr std::size_t size = 16u << 20;
    constexpr int rounds = 8;
    const auto hostPage = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    const auto faults = [] {
        rusage usage{};
        Require(getrusage(RUSAGE_THREAD, &usage) == 0);
        return usage.ru_minflt;
    };
    std::int64_t physical = 0;
    long allocationFaults = 0;
    for (int round = 0; round < rounds; ++round) {
        std::int64_t current = 0;
        const auto before = faults();
        Require(sceKernelAllocateDirectMemory(0, DIRECT_MEMORY_SIZE, size, 0, 0, &current) == 0);
        if (round > 1) allocationFaults += faults() - before;
        if (round == 0) physical = current;
        Require(current == physical);
        void* mapped = nullptr;
        Require(sceKernelMapDirectMemory(&mapped, size, 3, 0, current, 0) == 0);
        auto* bytes = static_cast<unsigned char*>(mapped);
        Require(std::all_of(bytes, bytes + size, [](unsigned char value) { return value == 0; }));
        std::memset(bytes, 0xA5, size);
        Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), size) == 0);
        Require(sceKernelReleaseDirectMemory(current, size) == 0);
    }
    Require(allocationFaults < static_cast<long>(size / hostPage));
}
#endif

#if defined(__linux__) && !defined(ANYPS5_ENABLE_ASAN) && !defined(ANYPS5_ENABLE_TSAN)
static std::size_t VirtualBytes() {
    std::ifstream status("/proc/self/status");
    std::string line;
    while (std::getline(status, line)) {
        if (line.rfind("VmSize:", 0) == 0) return static_cast<std::size_t>(std::stoull(line.substr(7))) * 1024;
    }
    Require(false);
    return 0;
}

static void CheckReusedDirectMemoryIsZeroedUnderAddressSpaceLimit() {
    constexpr std::size_t size = 16u << 20;
    std::int64_t physical = 0;
    void* mapped = nullptr;
    Require(sceKernelAllocateDirectMemory(0, DIRECT_MEMORY_SIZE, size, 0, 0, &physical) == 0);
    Require(sceKernelMapDirectMemory(&mapped, size, 3, 0, physical, 0) == 0);
    std::memset(mapped, 0xA5, size);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), size) == 0);
    Require(sceKernelReleaseDirectMemory(physical, size) == 0);
    rlimit previous{};
    Require(getrlimit(RLIMIT_AS, &previous) == 0);
    const rlimit limited{static_cast<rlim_t>(VirtualBytes() + (512u << 20)), previous.rlim_max};
    Require(setrlimit(RLIMIT_AS, &limited) == 0);
    std::int64_t again = 0;
    errno = 0;
    const int allocated = sceKernelAllocateDirectMemory(0, DIRECT_MEMORY_SIZE, size, 0, 0, &again);
    const int allocationErrno = errno;
    Require(setrlimit(RLIMIT_AS, &previous) == 0);
    Require(allocated == 0 && again == physical && allocationErrno == 0);
    mapped = nullptr;
    Require(sceKernelMapDirectMemory(&mapped, size, 3, 0, again, 0) == 0);
    auto* bytes = static_cast<unsigned char*>(mapped);
    Require(std::all_of(bytes, bytes + size, [](unsigned char value) { return value == 0; }));
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), size) == 0);
    Require(sceKernelReleaseDirectMemory(again, size) == 0);
}
#endif

static void CheckSavedDirectMemorySurvivesCachePressure() {
#ifdef _WIN32
    constexpr std::size_t bytes = 0x200000;
    std::array<std::int64_t, 18> retained{};
    for (std::size_t index = 0; index < retained.size(); ++index) {
        Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, bytes, 0, 0, &retained[index]) == 0);
        void* mapped = nullptr;
        Require(sceKernelMapDirectMemory(&mapped, bytes, 3, 0, retained[index], bytes) == 0);
        std::memset(mapped, static_cast<int>(index + 1), bytes);
        Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), bytes) == 0);
    }
    const auto temporary = [] {
        constexpr std::size_t small = 0x10000;
        for (unsigned char round = 1; round <= 24; ++round) {
            std::int64_t physical = 0;
            Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, small, 0, 0, &physical) == 0);
            void* mapped = nullptr;
            Require(sceKernelMapDirectMemory(&mapped, small, 3, 0, physical, 0) == 0);
            auto* data = static_cast<unsigned char*>(mapped);
            Require(std::all_of(data, data + small, [](unsigned char value) { return value == 0; }));
            data[7] = round;
            data[small - 1] = static_cast<unsigned char>(round + 0x40);
            Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), small) == 0);
            mapped = nullptr;
            Require(sceKernelMapDirectMemory(&mapped, small, 3, 0, physical, 0) == 0);
            data = static_cast<unsigned char*>(mapped);
            for (std::size_t at = 0; at < small; ++at) Require(data[at] == (at == 7 ? round : at == small - 1 ? static_cast<unsigned char>(round + 0x40) : 0));
            Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), small) == 0);
            Require(sceKernelReleaseDirectMemory(physical, small) == 0);
        }
    };
    temporary();
    for (std::size_t index = 0; index < retained.size(); ++index) {
        void* mapped = nullptr;
        Require(sceKernelMapDirectMemory(&mapped, bytes, 3, 0, retained[index], bytes) == 0);
        const auto* data = static_cast<const unsigned char*>(mapped);
        Require(std::all_of(data, data + bytes, [&](unsigned char value) { return value == index + 1; }));
        Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), bytes) == 0);
        Require(sceKernelReleaseDirectMemory(retained[index], bytes) == 0);
    }
    temporary();
#endif
}

static void CheckAllocateMainDirectMemory() {
    constexpr std::size_t page = 0x4000;
    std::int64_t physical = -1;
    Require(sceKernelAllocateMainDirectMemory(page * 2, page * 2, 3, &physical) == 0);
    Require(physical >= 0 && physical % static_cast<std::int64_t>(page * 2) == 0 && static_cast<std::size_t>(physical) + page * 2 <= sceKernelGetDirectMemorySize());
    int type = -1;
    std::int64_t start = -1;
    std::int64_t end = -1;
    Require(sceKernelGetDirectMemoryType(physical, &type, &start, &end) == 0 && type == 3 && start == physical && end == physical + static_cast<std::int64_t>(page * 2));
    Require(sceKernelReleaseDirectMemory(physical, page * 2) == 0);
}

static void CheckAllocateDirectMemoryRejectsInvalidArguments() {
    constexpr std::size_t page = 0x4000;
    std::int64_t out = -1;

    out = 0x1234;
    Require(sceKernelAllocateDirectMemory(0, DIRECT_MEMORY_SIZE, 0, 0, 0, &out) == SCE_KERNEL_ERROR_EINVAL && out == 0x1234);
    Require(sceKernelAllocateDirectMemory(0, DIRECT_MEMORY_SIZE, 1, 0, 0, &out) == SCE_KERNEL_ERROR_EINVAL && out == 0x1234);
    Require(sceKernelAllocateDirectMemory(0, DIRECT_MEMORY_SIZE, page - 1, 0, 0, &out) == SCE_KERNEL_ERROR_EINVAL && out == 0x1234);
    Require(sceKernelAllocateDirectMemory(0, DIRECT_MEMORY_SIZE, page + 1, 0, 0, &out) == SCE_KERNEL_ERROR_EINVAL && out == 0x1234);
    Require(sceKernelAllocateDirectMemory(0, DIRECT_MEMORY_SIZE, page, 0, 0, nullptr) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelAllocateMainDirectMemory(page, 0, 0, nullptr) == SCE_KERNEL_ERROR_EINVAL);

    Require(sceKernelAllocateDirectMemory(-1, DIRECT_MEMORY_SIZE, page, 0, 0, &out) == SCE_KERNEL_ERROR_EINVAL && out == 0x1234);
    Require(sceKernelAllocateDirectMemory(std::numeric_limits<std::int64_t>::min(), DIRECT_MEMORY_SIZE, page, 0, 0, &out) == SCE_KERNEL_ERROR_EINVAL && out == 0x1234);
    Require(sceKernelAllocateDirectMemory(0, 0, page, 0, 0, &out) == SCE_KERNEL_ERROR_EINVAL && out == 0x1234);
    Require(sceKernelAllocateDirectMemory(0, -1, page, 0, 0, &out) == SCE_KERNEL_ERROR_EINVAL && out == 0x1234);
    Require(sceKernelAllocateDirectMemory(static_cast<std::int64_t>(page), static_cast<std::int64_t>(page), page, 0, 0, &out) == SCE_KERNEL_ERROR_EINVAL && out == 0x1234);
    Require(sceKernelAllocateDirectMemory(static_cast<std::int64_t>(page * 2), static_cast<std::int64_t>(page), page, 0, 0, &out) == SCE_KERNEL_ERROR_EINVAL && out == 0x1234);

    Require(sceKernelAllocateDirectMemory(0, DIRECT_MEMORY_SIZE, page, 3, 0, &out) == SCE_KERNEL_ERROR_EINVAL && out == 0x1234);
    Require(sceKernelAllocateDirectMemory(0, DIRECT_MEMORY_SIZE, page, 1, 0, &out) == SCE_KERNEL_ERROR_EINVAL && out == 0x1234);
    Require(sceKernelAllocateDirectMemory(0, DIRECT_MEMORY_SIZE, page, 0x1000, 0, &out) == SCE_KERNEL_ERROR_EINVAL && out == 0x1234);
    Require(sceKernelAllocateDirectMemory(0, DIRECT_MEMORY_SIZE, page, 0x2000, 0, &out) == SCE_KERNEL_ERROR_EINVAL && out == 0x1234);
    Require(sceKernelAllocateDirectMemory(0, DIRECT_MEMORY_SIZE, page, page - 1, 0, &out) == SCE_KERNEL_ERROR_EINVAL && out == 0x1234);
    Require(sceKernelAllocateDirectMemory(0, DIRECT_MEMORY_SIZE, page, page + 1, 0, &out) == SCE_KERNEL_ERROR_EINVAL && out == 0x1234);
    Require(sceKernelAllocateDirectMemory(0, DIRECT_MEMORY_SIZE, page, std::numeric_limits<std::size_t>::max(), 0, &out) == SCE_KERNEL_ERROR_EINVAL && out == 0x1234);

    Require(sceKernelAllocateMainDirectMemory(0, 0, 0, &out) == SCE_KERNEL_ERROR_EINVAL && out == 0x1234);
    Require(sceKernelAllocateMainDirectMemory(page, 0x2000, 0, &out) == SCE_KERNEL_ERROR_EINVAL && out == 0x1234);
    Require(sceKernelAllocateMainDirectMemory(page, page - 1, 0, &out) == SCE_KERNEL_ERROR_EINVAL && out == 0x1234);
    Require(sceKernelAllocateMainDirectMemory(page, page + 1, 0, &out) == SCE_KERNEL_ERROR_EINVAL && out == 0x1234);

    Require(sceKernelMemoryPoolExpand(0, DIRECT_MEMORY_SIZE, page, 0, nullptr) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelMemoryPoolExpand(0, DIRECT_MEMORY_SIZE, 0, 0, &out) == SCE_KERNEL_ERROR_EINVAL && out == 0x1234);
    Require(sceKernelMemoryPoolExpand(0, DIRECT_MEMORY_SIZE, 1, 0, &out) == SCE_KERNEL_ERROR_EINVAL && out == 0x1234);
    Require(sceKernelMemoryPoolExpand(-1, DIRECT_MEMORY_SIZE, page, 0, &out) == SCE_KERNEL_ERROR_EINVAL && out == 0x1234);
    Require(sceKernelMemoryPoolExpand(0, 0, page, 0, &out) == SCE_KERNEL_ERROR_EINVAL && out == 0x1234);
    Require(sceKernelMemoryPoolExpand(0, DIRECT_MEMORY_SIZE, page, 0x2000, &out) == SCE_KERNEL_ERROR_EINVAL && out == 0x1234);
    Require(sceKernelMemoryPoolExpand(0, DIRECT_MEMORY_SIZE, page, page - 1, &out) == SCE_KERNEL_ERROR_EINVAL && out == 0x1234);

    void* poolAddr = nullptr;
    Require(sceKernelMemoryPoolReserve(nullptr, page, 0, 0, nullptr) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelMemoryPoolReserve(reinterpret_cast<void*>(0x10000), page, 0, 0, nullptr) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelMemoryPoolReserve(nullptr, 0, 0, 0, &poolAddr) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelMemoryPoolReserve(nullptr, 1, 0, 0, &poolAddr) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelMemoryPoolReserve(nullptr, page, 0x2000, 0, &poolAddr) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelMemoryPoolReserve(nullptr, page, page - 1, 0, &poolAddr) == SCE_KERNEL_ERROR_EINVAL);
    errno = 71;
    Require(sceKernelMemoryPoolReserve(nullptr, page, 0, 0, reinterpret_cast<void**>(0x10)) == SCE_KERNEL_ERROR_EFAULT);
    Require(errno == 71);
    errno = 71;
    Require(sceKernelMemoryPoolReserve(reinterpret_cast<void*>(0x10000), page, 0, 0, reinterpret_cast<void**>(0x10)) == SCE_KERNEL_ERROR_EFAULT);
    Require(errno == 71);

    std::int64_t validPhys = -1;
    Require(sceKernelAllocateDirectMemory(0, DIRECT_MEMORY_SIZE, page, 0, 0, &validPhys) == 0);
    Require(validPhys >= 0 && validPhys % static_cast<std::int64_t>(page) == 0);
    Require(sceKernelReleaseDirectMemory(validPhys, page) == 0);

    validPhys = -1;
    Require(sceKernelAllocateDirectMemory(0, DIRECT_MEMORY_SIZE, page, page, 0, &validPhys) == 0);
    Require(validPhys >= 0 && validPhys % static_cast<std::int64_t>(page) == 0);
    Require(sceKernelReleaseDirectMemory(validPhys, page) == 0);

    validPhys = -1;
    Require(sceKernelAllocateDirectMemory(0, DIRECT_MEMORY_SIZE, page, page * 2, 0, &validPhys) == 0);
    Require(validPhys >= 0 && validPhys % static_cast<std::int64_t>(page * 2) == 0);
    Require(sceKernelReleaseDirectMemory(validPhys, page) == 0);

    validPhys = -1;
    Require(sceKernelAllocateDirectMemory(0, DIRECT_MEMORY_SIZE, page, page * 4, 0, &validPhys) == 0);
    Require(validPhys >= 0 && validPhys % static_cast<std::int64_t>(page * 4) == 0);
    Require(sceKernelReleaseDirectMemory(validPhys, page) == 0);
}

static void CheckReusedDirectMemorySections() {
#ifdef _WIN32
    constexpr std::size_t page = 0x4000;
    constexpr std::size_t bytes = page * 4;
    const bool pooled = std::getenv("APS5_NO_DIRECT_MEMORY_SECTION_POOL") == nullptr;
    const auto allocate = [] {
        std::int64_t physical = 0;
        Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, bytes, 0, 0, &physical) == 0);
        return physical;
    };
    const auto map = [](std::int64_t physical) {
        void* mapped = nullptr;
        Require(sceKernelMapDirectMemory(&mapped, bytes, 3, 0, physical, 0) == 0);
        return static_cast<unsigned char*>(mapped);
    };
    const auto blank = [](const unsigned char* data) { return std::all_of(data, data + bytes, [](unsigned char value) { return value == 0; }); };
    const auto handles = [] {
        DWORD count = 0;
        Require(GetProcessHandleCount(GetCurrentProcess(), &count) != 0);
        return count;
    };
    auto physical = allocate();
    auto* data = map(physical);
    std::memset(data, 0x5a, bytes);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(data), bytes) == 0);
    auto before = handles();
    Require(sceKernelReleaseDirectMemory(physical, bytes) == 0);
    const auto released = handles();
    Require(released == (pooled ? before : before - 1));
    physical = allocate();
    Require(handles() == (pooled ? released : released + 1));
    data = map(physical);
    Require(blank(data));
    data[5] = 17;
    data[bytes - 1] = 29;
    void* second = nullptr;
    Require(sceKernelMapDirectMemory(&second, bytes, 3, 0, physical, 0) == 0);
    auto* alias = static_cast<unsigned char*>(second);
    Require(alias != data && alias[5] == 17 && alias[6] == 0 && alias[bytes - 1] == 29);
    alias[page + 3] = 41;
    Require(data[page + 3] == 41);
    data[page * 2] = 53;
    Require(alias[page * 2] == 53);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(alias), bytes) == 0);
    Require(data[5] == 17 && data[page + 3] == 41 && data[page * 2] == 53);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(data), bytes) == 0);
    data = map(physical);
    Require(data[5] == 17 && data[page + 3] == 41 && data[page * 2] == 53 && data[bytes - 1] == 29);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(data), bytes) == 0);
    before = handles();
    Require(sceKernelReleaseDirectMemory(physical, bytes) == 0);
    Require(handles() == before - 1);
    for (unsigned char round = 1; round <= 8; ++round) {
        physical = allocate();
        data = map(physical);
        Require(blank(data));
        std::memset(data, round, bytes);
        if (round % 2 == 0) {
            second = nullptr;
            Require(sceKernelMapDirectMemory(&second, page, 3, 0, physical + static_cast<std::int64_t>(page), 0) == 0);
            Require(static_cast<unsigned char*>(second)[page - 1] == round);
            Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(second), page) == 0);
        }
        Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(data), bytes) == 0);
        Require(sceKernelReleaseDirectMemory(physical, bytes) == 0);
    }
#endif
}

static void CheckReleaseDirectMemoryClearsMappings() {
    constexpr std::size_t page = 0x4000;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 2, 0, 0, &phys) == 0);
    void* mapped = nullptr;
    Require(sceKernelMapDirectMemory(&mapped, page * 2, 3, 0, phys, 0) == 0);
    VirtualQueryInfo before{};
    Require(sceKernelVirtualQuery(mapped, 0, &before, sizeof(before)) == 0);
    Require(before.is_direct && before.offset == static_cast<std::uint64_t>(phys));
    Require(sceKernelReleaseDirectMemory(phys + page, page) == 0);
    VirtualQueryInfo split{};
    Require(sceKernelVirtualQuery(mapped, 0, &split, sizeof(split)) == 0);
    Require(split.is_direct && split.offset == static_cast<std::uint64_t>(phys));
    VirtualQueryInfo dropped{};
    const int droppedResult = sceKernelVirtualQuery(static_cast<unsigned char*>(mapped) + page, 0, &dropped, sizeof(dropped));
    Require(droppedResult != 0 || !dropped.is_direct);
    void* alias = nullptr;
    Require(sceKernelMapDirectMemory(&alias, page, 3, 0, phys, 0) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page) == 0);
    for (void* view : {mapped, alias}) {
        VirtualQueryInfo cleared{};
        Require(sceKernelVirtualQuery(view, 0, &cleared, sizeof(cleared)) != 0);
        VirtualQueryInfo next{};
        if (sceKernelVirtualQuery(view, 1, &next, sizeof(next)) == 0) Require(next.start != reinterpret_cast<std::uintptr_t>(view));
    }
}

static void CheckReleaseDirectMemoryZeroLength() {
    constexpr std::size_t page = 0x4000;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 2, 0, 0, &phys) == 0);
    Require(sceKernelReleaseDirectMemory(phys, 0) == 0);
    Require(sceKernelReleaseDirectMemory(phys, 1) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelReleaseDirectMemory(phys + 1, page) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelReleaseDirectMemory(phys, page * 2) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page * 2) == 0);
}

static void CheckReleaseDirectMemoryRejectsInvalidRanges() {
    constexpr std::size_t page = 0x4000;
    Require(sceKernelReleaseDirectMemory(-1, page) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelReleaseDirectMemory(0, 0) == 0);
    Require(sceKernelReleaseDirectMemory(0, 1) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelReleaseDirectMemory(0, page - 1) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelReleaseDirectMemory(1, page) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelReleaseDirectMemory(0, std::numeric_limits<std::size_t>::max()) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelReleaseDirectMemory(0, DIRECT_MEMORY_SIZE + page) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelReleaseDirectMemory(DIRECT_MEMORY_SIZE - page, page * 2) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelReleaseDirectMemory(DIRECT_MEMORY_SIZE, page) == SCE_KERNEL_ERROR_EINVAL);
}

static void CheckFixedMappingReplacesPartialOverlap() {
    constexpr std::size_t page = 0x4000;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 3, 0, 0, &phys) == 0);
    void* reserved = nullptr;
    Require(sceKernelMapDirectMemory(&reserved, page * 3, 3, 0, phys, 0) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(reserved), page * 3) == 0);
    void* head = reserved;
    Require(sceKernelMapDirectMemory(&head, page, 3, 0x10, phys, 0) == 0 && head == reserved);
    void* fixed = reserved;
    Require(sceKernelMapDirectMemory(&fixed, page * 3, 3, 0x10, phys, 0) == 0);
    Require(fixed == reserved);
    static_cast<unsigned char*>(fixed)[page * 2 + 7] = 0x5c;
    VirtualQueryInfo info{};
    Require(sceKernelVirtualQuery(fixed, 0, &info, sizeof(info)) == 0);
    Require(info.is_direct && info.offset == static_cast<std::uint64_t>(phys));
    Require(static_cast<unsigned char*>(fixed)[page * 2 + 7] == 0x5c);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(fixed), page * 3) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page * 3) == 0);
}

static void CheckFixedDirectMapRejectsAlignmentBeforeReplacing() {
    constexpr std::size_t page = 0x4000;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 2, 0, 0, &phys) == 0);
    void* flexible = nullptr;
    Require(sceKernelMapFlexibleMemory(&flexible, page * 2, 3, 0) == 0);
    auto* survivor = static_cast<volatile unsigned char*>(flexible) + page;
    survivor[7] = 0x3e;
    void* fixed = static_cast<unsigned char*>(flexible) + page;
    bool threw = false;
    try {
        sceKernelMapDirectMemory(&fixed, page * 2, 3, 0x10, phys, 0x5000);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw && fixed == static_cast<unsigned char*>(flexible) + page);
    VirtualQueryInfo info{};
    Require(sceKernelVirtualQuery(const_cast<unsigned char*>(survivor), 0, &info, sizeof(info)) == 0 && info.protection == 3);
    Require(survivor[7] == 0x3e);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(flexible), page * 2) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page * 2) == 0);
}

static void CheckFixedDirectMapIgnoresAlignment() {
    constexpr std::size_t page = 0x4000;
    constexpr std::size_t alignment = 0x200000;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, alignment * 2, 0, 0, &phys) == 0);
    void* reserved = nullptr;
    Require(sceKernelMapDirectMemory(&reserved, alignment * 2, 3, 0, phys, alignment) == 0);
    Require(reinterpret_cast<std::uintptr_t>(reserved) % alignment == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(reserved), alignment * 2) == 0);
    void* const target = static_cast<unsigned char*>(reserved) + page;
    void* fixed = target;
    Require(sceKernelMapDirectMemory(&fixed, alignment, 3, 0x10, phys, alignment) == 0);
    Require(fixed == target);
    static_cast<unsigned char*>(fixed)[alignment - 1] = 0x6b;
    VirtualQueryInfo info{};
    Require(sceKernelVirtualQuery(fixed, 0, &info, sizeof(info)) == 0);
    Require(info.is_direct && info.offset == static_cast<std::uint64_t>(phys) && info.protection == 3);
    Require(static_cast<unsigned char*>(fixed)[alignment - 1] == 0x6b);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(fixed), alignment) == 0);
    Require(sceKernelReleaseDirectMemory(phys, alignment * 2) == 0);
}

static void CheckFixedMappingOverHoleInsideAllocation() {
    constexpr std::size_t page = 0x4000;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 4, 0, 0, &phys) == 0);
    void* mapped = nullptr;
    Require(sceKernelMapDirectMemory(&mapped, page * 4, 3, 0, phys, 0) == 0);
    auto* bytes = static_cast<unsigned char*>(mapped);
    bytes[7] = 0x11;
    bytes[page * 3 + 7] = 0x44;
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(bytes + page), page) == 0);
    void* fixed = bytes + page;
    Require(sceKernelMapDirectMemory(&fixed, page * 2, 3, 0x10, phys + static_cast<std::int64_t>(page), 0) == 0);
    Require(fixed == bytes + page);
    bytes[page * 2 + 7] = 0x33;
    Require(bytes[7] == 0x11 && bytes[page * 2 + 7] == 0x33 && bytes[page * 3 + 7] == 0x44);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(bytes + page * 2), page * 2) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), page * 4) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page * 4) == 0);
}

template <typename Call>
static bool Faults(Call call) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        return std::strstr(error.what(), "faults on") != nullptr;
    }
    return false;
}

static void CheckGetDirectMemoryType() {
    constexpr std::size_t page = 0x4000;
    std::int64_t first = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 2, 0, 3, &first) == 0);
    std::int64_t second = 0;
    Require(sceKernelAllocateDirectMemory(first + page * 2, first + page * 3, page, 0, 1, &second) == 0 && second == first + page * 2);
    int type = -1;
    std::int64_t start = -1;
    std::int64_t end = -1;
    Require(sceKernelGetDirectMemoryType(first, &type, &start, &end) == 0);
    Require(type == 3 && start == first && end == first + page * 2);
    type = -1;
    Require(sceKernelGetDirectMemoryType(first + page * 2 - 1, &type, &start, &end) == 0);
    Require(type == 3 && start == first && end == first + page * 2);
    Require(sceKernelGetDirectMemoryType(first + page * 2, &type, &start, &end) == 0);
    Require(type == 1 && start == second && end == second + page);
    Require(Faults([&] { sceKernelGetDirectMemoryType(first, nullptr, &start, &end); }));
    Require(Faults([&] { sceKernelGetDirectMemoryType(first, &type, nullptr, &end); }));
    Require(Faults([&] { sceKernelGetDirectMemoryType(first, &type, &start, nullptr); }));
    Require(Faults([&] { sceKernelGetDirectMemoryType(first, reinterpret_cast<int*>(0x10), &start, &end); }));
    Require(Faults([&] { sceKernelGetDirectMemoryType(first, &type, reinterpret_cast<std::int64_t*>(0x10), &end); }));
    Require(Faults([&] { sceKernelGetDirectMemoryType(first, &type, &start, reinterpret_cast<std::int64_t*>(0x10)); }));
    Require(sceKernelReleaseDirectMemory(first, page) == 0);
    type = -1;
    start = -1;
    end = -1;
    Require(sceKernelGetDirectMemoryType(first, &type, &start, &end) == SCE_KERNEL_ERROR_ENOENT);
    Require(type == -1 && start == -1 && end == -1);
    Require(sceKernelGetDirectMemoryType(first, nullptr, nullptr, nullptr) == SCE_KERNEL_ERROR_ENOENT);
    Require(sceKernelGetDirectMemoryType(-1, &type, &start, &end) == SCE_KERNEL_ERROR_ENOENT);
    Require(sceKernelGetDirectMemoryType(first + page, &type, &start, &end) == 0);
    Require(type == 3 && start == first + page && end == first + page * 2);
    Require(sceKernelReleaseDirectMemory(first + page, page * 2) == 0);
    Require(sceKernelGetDirectMemoryType(second, &type, &start, &end) == SCE_KERNEL_ERROR_ENOENT);
}

static void CheckDirectMemoryQuery() {
    struct QueryInfo {
        std::int64_t start;
        std::int64_t end;
        int memoryType;
    };
    constexpr std::size_t page = 0x4000;
    std::int64_t first = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 5, 0, 3, &first) == 0);
    Require(sceKernelReleaseDirectMemory(first + page * 2, page * 3) == 0);
    std::int64_t second = 0;
    Require(sceKernelAllocateDirectMemory(first + page * 4, first + page * 5, page, 0, 1, &second) == 0 && second == first + page * 4);
    QueryInfo info{-1, -1, -1};
    Require(sceKernelDirectMemoryQuery(first, 0, &info, sizeof(info)) == 0);
    Require(info.start == first && info.end == first + page * 2 && info.memoryType == 3);
    info = {-1, -1, -1};
    Require(sceKernelDirectMemoryQuery(first + page * 2 - 1, 0, &info, sizeof(info)) == 0);
    Require(info.start == first && info.end == first + page * 2 && info.memoryType == 3);
    info = {-1, -1, -1};
    Require(sceKernelDirectMemoryQuery(first + page, 1, &info, sizeof(info)) == 0);
    Require(info.start == first && info.end == first + page * 2 && info.memoryType == 3);
    info = {-1, -1, -1};
    Require(sceKernelDirectMemoryQuery(first + page * 2, 0, &info, sizeof(info)) == SCE_KERNEL_ERROR_EACCES);
    Require(info.start == -1 && info.end == -1 && info.memoryType == -1);
    Require(sceKernelDirectMemoryQuery(first + page * 3, 1, &info, sizeof(info)) == 0);
    Require(info.start == second && info.end == second + page && info.memoryType == 1);
    info = {-1, -1, -1};
    Require(sceKernelDirectMemoryQuery(first, 0, nullptr, sizeof(info)) == SCE_KERNEL_ERROR_EFAULT);
    Require(sceKernelDirectMemoryQuery(first, 0, reinterpret_cast<void*>(0x10), sizeof(info)) == SCE_KERNEL_ERROR_EFAULT);
    for (const unsigned flags : {0u, 0x40000000u, 0x80000000u}) Require(sceKernelDirectMemoryQuery(-1, static_cast<int>(flags), &info, sizeof(info)) == SCE_KERNEL_ERROR_EACCES);
    Require(info.start == -1 && info.end == -1 && info.memoryType == -1);
    const auto throws = [&](std::int64_t offset, unsigned flags, std::size_t size) {
        try {
            sceKernelDirectMemoryQuery(offset, static_cast<int>(flags), &info, size);
        } catch (const std::runtime_error&) {
            return true;
        }
        return false;
    };
    for (const unsigned flags : {1u, 0x10000000u, 0x20000000u, 0x40000001u, 0xc0000000u}) Require(throws(-1, flags, sizeof(info)));
    for (unsigned bit = 1; bit < 28; ++bit) {
        info = {-1, -1, -1};
        Require(sceKernelDirectMemoryQuery(first, static_cast<int>(1u << bit), &info, sizeof(info)) == 0);
        Require(info.start == first && info.end == first + page * 2 && info.memoryType == 3);
        info = {-1, -1, -1};
        Require(sceKernelDirectMemoryQuery(first + page * 2, static_cast<int>(1u << bit), &info, sizeof(info)) == SCE_KERNEL_ERROR_EACCES);
        Require(info.start == -1 && info.end == -1 && info.memoryType == -1);
    }
    for (const unsigned flags : {3u, 5u, 9u, 0x11u, 0x201u, 0x1001u, 0x10001u}) {
        info = {-1, -1, -1};
        Require(sceKernelDirectMemoryQuery(first, static_cast<int>(flags), &info, sizeof(info)) == 0);
        Require(info.start == first && info.end == first + page * 2 && info.memoryType == 3);
        info = {-1, -1, -1};
        Require(sceKernelDirectMemoryQuery(first + page * 3, static_cast<int>(flags), &info, sizeof(info)) == 0);
        Require(info.start == second && info.end == second + page && info.memoryType == 1);
    }
    info = {-1, -1, -1};
    for (const unsigned flags : {0x40000000u, 0x40000002u}) Require(sceKernelDirectMemoryQuery(first, static_cast<int>(flags), &info, sizeof(info)) == SCE_KERNEL_ERROR_EINVAL);
    for (const std::int64_t offset : {first, first + static_cast<std::int64_t>(page * 2)}) Require(sceKernelDirectMemoryQuery(offset, 0x10000000, &info, sizeof(info)) == SCE_KERNEL_ERROR_EINVAL);
    for (const unsigned flags : {0x20000000u, 0x40000000u, 0x40000002u, 0x80000000u, 0x80000002u, 0xc0000000u}) Require(sceKernelDirectMemoryQuery(first + page * 2, static_cast<int>(flags), &info, sizeof(info)) == SCE_KERNEL_ERROR_EACCES);
    Require(info.start == -1 && info.end == -1 && info.memoryType == -1);
    Require(sceKernelDirectMemoryQuery(first, 0, &info, 0) == 0);
    Require(info.start == -1 && info.end == -1 && info.memoryType == -1);
    for (const unsigned flags : {0x20000000u, 0x80000000u, 0xc0000000u}) Require(throws(first, flags, sizeof(info)));
    for (const unsigned flags : {0x10000001u, 0x10000002u, 0x30000000u, 0x40000001u, 0x60000000u, 0x80000001u}) Require(throws(first + page * 2, flags, sizeof(info)));
    Require(info.start == -1 && info.end == -1 && info.memoryType == -1);
    Require(throws(first + page * 2, 0, 0));
    Require(sceKernelDirectMemoryQuery(first, 0, &info, 8) == 0);
    Require(info.end == -1 && info.memoryType == -1);
    info = {-1, -1, -1};
    Require(sceKernelDirectMemoryQuery(first, 0, &info, 16) == 0);
    Require(info.memoryType == -1);
    for (const std::size_t size : {1u, 2u, 4u, 12u, 20u}) Require(sceKernelDirectMemoryQuery(first, 0, &info, size) == 0);
    Require(sceKernelReleaseDirectMemory(first, page * 2) == 0);
    Require(sceKernelReleaseDirectMemory(second, page) == 0);
    Require(sceKernelDirectMemoryQuery(first, 0, &info, sizeof(info)) == SCE_KERNEL_ERROR_EACCES);
}

static void CheckMtypeprotect() {
    constexpr std::size_t page = 0x4000;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 3, 0, 0, &phys) == 0);
    void* mapped = nullptr;
    Require(sceKernelMapDirectMemory(&mapped, page * 3, 3, 0, phys, 0) == 0);
    auto* bytes = static_cast<unsigned char*>(mapped);
    Require(sceKernelMtypeprotect(bytes + page + 1, 1, 3, 1) == 0);
    const auto check = [&](std::size_t index, int expectedType, int expectedProtection) {
        VirtualQueryInfo info{};
        Require(sceKernelVirtualQuery(bytes + page * index, 0, &info, sizeof(info)) == 0);
        Require(info.is_direct && info.memory_type == expectedType && info.protection == expectedProtection);
        Require(info.start == reinterpret_cast<std::uintptr_t>(bytes + page * index) && info.end == info.start + page);
        Require(info.offset == static_cast<std::uint64_t>(phys) + page * index);
        int type = -1;
        std::int64_t start = -1;
        std::int64_t end = -1;
        Require(sceKernelGetDirectMemoryType(phys + static_cast<std::int64_t>(page * index), &type, &start, &end) == 0);
        Require(type == expectedType && start == phys + static_cast<std::int64_t>(page * index) && end == start + static_cast<std::int64_t>(page));
    };
    check(0, 0, 3);
    check(1, 3, 1);
    check(2, 0, 3);
    KernelBatchMapEntry entry{};
    entry.start = bytes + page * 2;
    entry.length = page;
    entry.protection = 3;
    entry.type = 5;
    entry.operation = 4;
    int processed = -1;
    Require(sceKernelBatchMap2(&entry, 1, &processed, 0) == 0 && processed == 1);
    check(0, 0, 3);
    check(1, 3, 1);
    check(2, 5, 3);
    KernelMemoryPoolBatchEntry poolEntry{};
    poolEntry.op = 4;
    poolEntry.type_protect.addr = bytes + page * 2;
    poolEntry.type_protect.len = page;
    poolEntry.type_protect.prot = 1;
    poolEntry.type_protect.type = 4;
    processed = -1;
    Require(sceKernelMemoryPoolBatch(&poolEntry, 1, &processed, 0) == 0 && processed == 1);
    check(1, 3, 1);
    check(2, 4, 1);
    Require(sceKernelMemoryPoolCommit(bytes + page * 2, page, 6, 3, 0) == 0);
    check(2, 6, 3);
    check(1, 3, 1);
    KernelMemoryPoolBatchEntry commitEntry{};
    commitEntry.op = 1;
    commitEntry.commit.addr = bytes + page * 2;
    commitEntry.commit.len = page;
    commitEntry.commit.prot = 1;
    commitEntry.commit.type = 7;
    processed = -1;
    Require(sceKernelMemoryPoolBatch(&commitEntry, 1, &processed, 0) == 0 && processed == 1);
    check(1, 3, 1);
    check(2, 7, 1);
    Require(sceKernelMtypeprotect(bytes, page * 3, 2, 3) == 0);
    VirtualQueryInfo whole{};
    Require(sceKernelVirtualQuery(bytes, 0, &whole, sizeof(whole)) == 0);
    Require(whole.memory_type == 2 && whole.protection == 3);
    int type = -1;
    std::int64_t start = -1;
    std::int64_t end = -1;
    Require(sceKernelGetDirectMemoryType(phys + static_cast<std::int64_t>(page * 2), &type, &start, &end) == 0 && type == 2);
    Require(sceKernelMtypeprotect(bytes, page * 3, 10, 3) == SCE_KERNEL_ERROR_EACCES);
    for (const int badType : {127, -1}) Require(sceKernelMtypeprotect(bytes, page * 3, badType, 3) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelMtypeprotect(bytes, page * 3, 0, 0x400) == SCE_KERNEL_ERROR_EINVAL);
    VirtualQueryInfo unchanged{};
    Require(sceKernelVirtualQuery(bytes, 0, &unchanged, sizeof(unchanged)) == 0 && unchanged.memory_type == 2 && unchanged.protection == 3);
    for (const int goodType : {0, 1, 9, 11, 15, 16}) Require(sceKernelMtypeprotect(bytes, page * 3, goodType, 3) == 0);
    Require(sceKernelMtypeprotect(bytes, page * 3, 2, 3) == 0);
    void* alias = nullptr;
    Require(sceKernelMapDirectMemory(&alias, page * 3, 3, 0, phys, 0) == 0);
    Require(sceKernelMtypeprotect(bytes + page, page, 5, 3) == 0);
    const auto expectQuery = [&](void* base, std::size_t at, std::size_t first, std::size_t last, int expectedType, std::int64_t offset) {
        auto* start = static_cast<unsigned char*>(base);
        VirtualQueryInfo info{};
        Require(sceKernelVirtualQuery(start + at, 0, &info, sizeof(info)) == 0 && info.is_direct && info.memory_type == expectedType);
        Require(info.start == reinterpret_cast<std::uintptr_t>(start + first) && info.end == reinterpret_cast<std::uintptr_t>(start + last));
        Require(info.offset == static_cast<std::uint64_t>(offset));
    };
    const auto expectRetypedMiddle = [&](void* base) {
        expectQuery(base, 0, 0, page, 2, phys);
        expectQuery(base, page, page, page * 2, 5, phys + static_cast<std::int64_t>(page));
        expectQuery(base, page * 2 + 0x10, page * 2, page * 3, 2, phys + static_cast<std::int64_t>(page * 2));
    };
    expectRetypedMiddle(alias);
    void* shifted = nullptr;
    Require(sceKernelMapDirectMemory(&shifted, page * 2, 3, 0, phys + static_cast<std::int64_t>(page), 0) == 0);
    expectQuery(shifted, 0x10, 0, page, 5, phys + static_cast<std::int64_t>(page));
    expectQuery(shifted, page + 0x10, page, page * 2, 2, phys + static_cast<std::int64_t>(page * 2));
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(shifted), page * 2) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(alias), page * 3) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), page * 3) == 0);
    Require(sceKernelMapDirectMemory(&mapped, page * 3, 3, 0, phys, 0) == 0);
    expectRetypedMiddle(mapped);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), page * 3) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page * 3) == 0);
}

static void CheckMapDirectMemory2Type() {
    constexpr std::size_t page = 0x4000;
    constexpr int keepType = -1;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 3, 0, 0, &phys) == 0);
    const auto map = [&](std::size_t first, std::size_t count, int type) {
        void* mapped = nullptr;
        Require(sceKernelMapDirectMemory2(&mapped, page * count, type, 3, 0, phys + static_cast<std::int64_t>(page * first), 0) == 0);
        return static_cast<unsigned char*>(mapped);
    };
    const auto unmap = [&](unsigned char* mapped, std::size_t count) { Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), page * count) == 0); };
    const auto expectBlock = [&](std::size_t at, int expectedType, std::size_t first, std::size_t last) {
        int type = -1;
        std::int64_t start = -1;
        std::int64_t end = -1;
        Require(sceKernelGetDirectMemoryType(phys + static_cast<std::int64_t>(page * at), &type, &start, &end) == 0 && type == expectedType);
        Require(start == phys + static_cast<std::int64_t>(page * first) && end == phys + static_cast<std::int64_t>(page * last));
    };
    const auto expectMapped = [&](const unsigned char* address, int expectedType, std::size_t count) {
        VirtualQueryInfo info{};
        Require(sceKernelVirtualQuery(address, 0, &info, sizeof(info)) == 0 && info.is_direct && info.memory_type == expectedType);
        Require(info.start == reinterpret_cast<std::uintptr_t>(address) && info.end == info.start + page * count);
    };
    const auto expectType = [&](const unsigned char* address, int expectedType) {
        VirtualQueryInfo info{};
        Require(sceKernelVirtualQuery(address, 0, &info, sizeof(info)) == 0 && info.is_direct && info.memory_type == expectedType);
    };

    auto* same = map(1, 1, 0);
    expectMapped(same, 0, 1);
    unmap(same, 1);
    expectBlock(1, 0, 0, 3);

    auto* retyped = map(1, 1, 3);
    expectMapped(retyped, 3, 1);
    unmap(retyped, 1);
    expectBlock(0, 0, 0, 1);
    expectBlock(1, 3, 1, 2);
    expectBlock(2, 0, 2, 3);

    auto* kept = map(0, 3, keepType);
    expectMapped(kept, 0, 1);
    expectMapped(kept + page, 3, 1);
    expectMapped(kept + page * 2, 0, 1);
    void* refused = nullptr;
    Require(sceKernelMapDirectMemory2(&refused, page, -2, 3, 0, phys, 0) == SCE_KERNEL_ERROR_EINVAL && refused == nullptr);
    Require(sceKernelMapDirectMemory2(&refused, page, 5, 3, 0, phys + 1, 0) == SCE_KERNEL_ERROR_EINVAL && refused == nullptr);
    refused = kept;
    constexpr int fixedNoOverwrite = 0x90;
    Require(sceKernelMapDirectMemory2(&refused, page, 5, 3, fixedNoOverwrite, phys, 0) == SCE_KERNEL_ERROR_ENOMEM);
    expectBlock(0, 0, 0, 1);

    auto* whole = map(0, 3, 5);
    for (std::size_t index = 0; index < 3; ++index) {
        expectType(whole + page * index, 5);
        expectType(kept + page * index, 5);
    }
    unmap(whole, 3);
    unmap(kept, 3);
    Require(sceKernelReleaseDirectMemory(phys, page * 3) == 0);
}

static void CheckMemoryPoolArguments() {
    constexpr std::size_t page = 0x4000;
    constexpr int einval = static_cast<int>(0x80020016u);
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 2, 0, 0, &phys) == 0);
    void* mapped = nullptr;
    Require(sceKernelMapDirectMemory(&mapped, page * 2, 3, 0, phys, 0) == 0);
    auto* bytes = static_cast<unsigned char*>(mapped);
    Require(sceKernelMemoryPoolCommit(nullptr, page, 0, 3, 0) == einval);
    Require(sceKernelMemoryPoolCommit(bytes, 0, 0, 3, 0) == einval);
    Require(sceKernelMemoryPoolCommit(bytes + 1, page, 0, 3, 0) == einval);
    Require(sceKernelMemoryPoolCommit(bytes, page + 1, 0, 3, 0) == einval);
    Require(sceKernelMemoryPoolDecommit(nullptr, page, 0) == einval);
    Require(sceKernelMemoryPoolDecommit(bytes, 0, 0) == einval);
    Require(sceKernelMemoryPoolDecommit(bytes + 1, page, 0) == einval);
    Require(sceKernelMemoryPoolDecommit(bytes, page + 1, 0) == einval);
    VirtualQueryInfo info{};
    Require(sceKernelVirtualQuery(bytes, 0, &info, sizeof(info)) == 0 && info.protection == 3);

    KernelMemoryPoolBatchEntry entries[2]{};
    int processed = -1;
    Require(sceKernelMemoryPoolBatch(nullptr, 1, &processed, 0) == einval);
    Require(sceKernelMemoryPoolBatch(nullptr, 1, nullptr, 0) == einval);
    Require(sceKernelMemoryPoolBatch(entries, -1, &processed, 0) == einval);
    Require(sceKernelMemoryPoolBatch(entries, 0, &processed, 0) == 0 && processed == 0);
    Require(sceKernelMemoryPoolBatch(entries, 0, nullptr, 0) == 0);
    errno = 71;
    Require(sceKernelMemoryPoolBatch(entries, 0, reinterpret_cast<int*>(0x10), 0) == SCE_KERNEL_ERROR_EFAULT);
    Require(errno == 71);
    errno = 71;
    Require(sceKernelMemoryPoolBatch(entries, 1, reinterpret_cast<int*>(0x10), 0) == SCE_KERNEL_ERROR_EFAULT);
    Require(errno == 71);
    for (const std::uint32_t op : {0u, 9u}) {
        entries[0] = {};
        entries[0].op = op;
        processed = -1;
        Require(sceKernelMemoryPoolBatch(entries, 1, &processed, 0) == einval && processed == 0);
    }
    entries[0] = {};
    entries[0].op = 3;
    entries[0].protect.addr = bytes;
    entries[0].protect.len = page;
    entries[0].protect.prot = 1;
    entries[1] = {};
    entries[1].op = 9;
    processed = -1;
    Require(sceKernelMemoryPoolBatch(entries, 2, &processed, 0) == einval && processed == 1);
    Require(sceKernelVirtualQuery(bytes, 0, &info, sizeof(info)) == 0 && info.protection == 1);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), page * 2) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page * 2) == 0);
}

static void CheckMapUnallocatedDirectMemory() {
    constexpr std::size_t page = 0x4000;
    constexpr int enomem = static_cast<int>(0x8002000cu);
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 2, 0, 0, &phys) == 0);
    Require(sceKernelReleaseDirectMemory(phys + static_cast<std::int64_t>(page), page) == 0);
    void* mapped = nullptr;
    Require(sceKernelMapDirectMemory(&mapped, page * 2, 3, 0, phys, 0) == enomem);
    Require(mapped == nullptr);
    Require(sceKernelMapDirectMemory(&mapped, page, 3, 0, phys + static_cast<std::int64_t>(page), 0) == enomem);
    Require(mapped == nullptr);
    Require(sceKernelMapDirectMemory(&mapped, page, 3, 0, phys, 0) == 0 && mapped != nullptr);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), page) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page) == 0);
}

static void CheckDirectMemoryGpuProtBits() {
    constexpr std::size_t page = 0x4000;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page, 0, 0, &phys) == 0);
    void* mapping = nullptr;
    Require(sceKernelMapDirectMemory(&mapping, page, 0x3f2, 0, phys, 0) == 0);
    static_cast<unsigned char*>(mapping)[0] = 11;
    Require(static_cast<unsigned char*>(mapping)[0] == 11);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapping), page) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page) == 0);
}

static bool GpuMapped(const void* pointer) {
    GuestAllocations::Mutation mutation;
    return mutation.Find(pointer).gpu;
}

static void CheckGpuAccessFollowsProtection() {
    constexpr std::size_t page = 0x4000;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 2, 0, 0, &phys) == 0);
    void* cpu = nullptr;
    Require(sceKernelMapDirectMemory(&cpu, page, 3, 0, phys, 0) == 0);
    Require(!GpuMapped(cpu));
    void* gpu = nullptr;
    Require(sceKernelMapDirectMemory(&gpu, page, 0x32, 0, phys + static_cast<std::int64_t>(page), 0) == 0);
    Require(GpuMapped(gpu));
    Require(sceKernelMprotect(cpu, page, 0x13) == 0);
    Require(GpuMapped(cpu));
    Require(sceKernelMprotect(gpu, page, 3) == 0);
    Require(!GpuMapped(gpu));
    static int imageProbe = 0;
    const auto probe = reinterpret_cast<std::uintptr_t>(&imageProbe);
    {
        GuestAllocations::Mutation mutation;
        mutation.RegisterMainImage();
    }
    {
        const auto lease = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
        const auto image = std::find_if(lease.begin(), lease.end(), [&](const auto& range) { return probe >= range->address && probe - range->address < range->bytes; });
        Require(image != lease.end() && !(*image)->releasable && !(*image)->gpu);
    }
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(cpu), page) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(gpu), page) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page * 2) == 0);
    void* flexible = nullptr;
    Require(sceKernelMapNamedFlexibleMemory(&flexible, page, 3, 0, "cpu") == 0);
    Require(!GpuMapped(flexible));
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(flexible), page) == 0);
    Require(sceKernelMapNamedFlexibleMemory(&flexible, page, 0x33, 0, "gpu") == 0);
    Require(GpuMapped(flexible));
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(flexible), page) == 0);
    std::int64_t gpuOnlyPhys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 2, 0, 0, &gpuOnlyPhys) == 0);
    void* gpuOnly = nullptr;
    Require(sceKernelMapDirectMemory(&gpuOnly, page, 0x30, 0, gpuOnlyPhys, 0) == 0);
    {
        GuestAllocations::Mutation mutation;
        const auto range = mutation.Find(gpuOnly);
        Require(!range.readable && !range.writable && range.gpu && range.gpuWritable && range.HostReadable() && range.HostWritable());
    }
    {
        const auto addr = reinterpret_cast<std::uintptr_t>(gpuOnly);
        const auto lease = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
        Require(std::any_of(lease.begin(), lease.end(), [&](const auto& range) { return range->address == addr && range->gpu && range->gpuWritable && !range->readable; }));
        const auto registered = GuestAllocations::GuestAllocationsAcquireRegistered_nid_postfix();
        Require(std::any_of(registered.begin(), registered.end(), [&](const auto& range) { return range->address == addr && range->gpu && range->gpuWritable && !range->readable; }));
    }
    Require(sceKernelMprotect(gpuOnly, page, 0x10) == 0);
    {
        GuestAllocations::Mutation mutation;
        const auto range = mutation.Find(gpuOnly);
        Require(!range.readable && !range.writable && range.gpu && !range.gpuWritable && range.HostReadable() && !range.HostWritable());
    }
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(gpuOnly), page) == 0);
    void* gpuFlex = nullptr;
    Require(sceKernelMapNamedFlexibleMemory(&gpuFlex, page, 0x30, 0, "gpu-only") == 0);
    {
        GuestAllocations::Mutation mutation;
        const auto range = mutation.Find(gpuFlex);
        Require(!range.readable && !range.writable && range.gpu && range.gpuWritable);
    }
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(gpuFlex), page) == 0);
    Require(sceKernelReleaseDirectMemory(gpuOnlyPhys, page * 2) == 0);
}

static std::vector<std::pair<std::uintptr_t, std::size_t>> gpuMapped;

static std::atomic<bool> observerEntered{false};
static std::atomic<bool> observerDone{false};

static void CheckClearingTheObserverWaitsForItsCalls() {
    GuestAllocations::GuestAllocationsSetGpuMapObserver_nid_postfix([](const GuestAllocations::Mapped&, std::uint64_t) {
        observerEntered = true;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        observerDone = true;
    });
    constexpr std::size_t page = 0x4000;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page, 0, 0, &phys) == 0);
    void* gpu = nullptr;
    std::thread mapper([&] { Require(sceKernelMapDirectMemory(&gpu, page, 0x32, 0, phys, 0) == 0); });
    while (!observerEntered) std::this_thread::yield();
    GuestAllocations::GuestAllocationsSetGpuMapObserver_nid_postfix(nullptr);
    Require(observerDone);
    mapper.join();
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(gpu), page) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page) == 0);
}

static void CheckGpuMapsAreObserved() {
    GuestAllocations::GuestAllocationsSetGpuMapObserver_nid_postfix([](const GuestAllocations::Mapped& mapped, std::uint64_t) {
        const auto lease = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
        for (const auto& weak : mapped) {
            const auto range = weak.lock();
            if (range == nullptr) continue;
            const bool registered = std::any_of(lease.begin(), lease.end(), [&](const auto& current) { return current == range; });
            gpuMapped.emplace_back(registered && range->gpu ? range->address : 0, range->bytes);
        }
    });
    constexpr std::size_t page = 0x4000;
    void* heap = GuestHeap::GuestHeapAlign_nid_postfix(page, page);
    Require(heap != nullptr && gpuMapped.empty());
    GuestHeap::GuestHeapFree_nid_postfix(heap);
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 2, 0, 0, &phys) == 0);
    void* cpu = nullptr;
    Require(sceKernelMapDirectMemory(&cpu, page, 3, 0, phys, 0) == 0);
    Require(gpuMapped.empty());
    void* gpu = nullptr;
    Require(sceKernelMapDirectMemory(&gpu, page, 0x32, 0, phys + static_cast<std::int64_t>(page), 0) == 0);
    Require(gpuMapped.size() == 1 && gpuMapped.front().first == reinterpret_cast<std::uintptr_t>(gpu) && gpuMapped.front().second == page);
    Require(sceKernelMprotect(cpu, page, 0x13) == 0);
    Require(gpuMapped.size() == 1);
    std::int64_t remapPhys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 2, 0, 0, &remapPhys) == 0);
    void* reserved = nullptr;
    Require(sceKernelReserveVirtualRange(&reserved, page * 2, 0, 0) == 0);
    void* cpuRemap = reserved;
    Require(sceKernelMapDirectMemory(&cpuRemap, page, 3, 0x10, remapPhys, 0) == 0 && cpuRemap == reserved);
    Require(gpuMapped.size() == 1);
    void* gpuRemap = static_cast<unsigned char*>(reserved) + page;
    void* const gpuTarget = gpuRemap;
    Require(sceKernelMapDirectMemory(&gpuRemap, page, 0x32, 0x10, remapPhys + static_cast<std::int64_t>(page), 0) == 0 && gpuRemap == gpuTarget);
    Require(gpuMapped.size() == 2 && gpuMapped.back().first == reinterpret_cast<std::uintptr_t>(gpuTarget) && gpuMapped.back().second == page);
    GuestAllocations::GuestAllocationsSetGpuMapObserver_nid_postfix(nullptr);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(reserved), page * 2) == 0);
    Require(sceKernelReleaseDirectMemory(remapPhys, page * 2) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(cpu), page) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(gpu), page) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page * 2) == 0);
}

static void CheckHintedVirtualReservation() {
    constexpr std::size_t page = 0x4000;
    void* probe = nullptr;
    Require(sceKernelReserveVirtualRange(&probe, page * 8, 0, 0) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(probe), page * 8) == 0);
    void* const hint = static_cast<unsigned char*>(probe) + page * 2;
    void* placed = hint;
    Require(sceKernelReserveVirtualRange(&placed, page * 2, 0, 0) == 0);
    Require(placed == hint);
    void* above = hint;
    Require(sceKernelReserveVirtualRange(&above, page * 2, 0, 0) == 0);
    Require(above > hint);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(above), page * 2) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(placed), page * 2) == 0);
}

static void CheckReservationHintWithoutRoomAbove() {
    constexpr std::size_t page = 0x4000;
    std::uintptr_t base = 0;
    std::size_t size = 0;
    GuestArena::GuestArenaRange_nid_postfix(&base, &size);
    const auto end = base + size;
    void* aboveTheArena = reinterpret_cast<void*>(end + 0x40000000);
    Require(sceKernelReserveVirtualRange(&aboveTheArena, page * 2, 0, 0) == 0);
    Require(GuestArena::GuestArenaContains_nid_postfix(aboveTheArena, page * 2));
    void* const lastPage = reinterpret_cast<void*>(end - page);
    void* belowTheHint = lastPage;
    Require(sceKernelReserveVirtualRange(&belowTheHint, page * 2, 0, 0) == 0);
    Require(belowTheHint < lastPage && GuestArena::GuestArenaContains_nid_postfix(belowTheHint, page * 2));
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(belowTheHint), page * 2) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(aboveTheArena), page * 2) == 0);
}

static void CheckFixedVirtualReservation() {
    constexpr std::size_t page = 0x4000;
    constexpr int separateReservation = 0x400090;
    void* probe = nullptr;
    Require(sceKernelReserveVirtualRange(&probe, page * 4, 0, 0) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(probe), page * 4) == 0);
    void* const requested = static_cast<unsigned char*>(probe) + page;
    void* whole = probe;
    Require(sceKernelReserveVirtualRange(&whole, page * 4, 0x10, 0) == 0);
    void* plain = requested;
    Require(sceKernelReserveVirtualRange(&plain, page * 2, 0x90, 0) == SCE_KERNEL_ERROR_ENOMEM);
    Require(plain == requested);
    void* pooledOverlap = nullptr;
    Require(sceKernelMemoryPoolReserve(requested, page * 2, 0, separateReservation, &pooledOverlap) == SCE_KERNEL_ERROR_ENOMEM);
    void* middle = requested;
    Require(sceKernelReserveVirtualRange(&middle, page * 2, separateReservation, 0) == 0);
    Require(middle == requested);
    VirtualQueryInfo nested{};
    Require(sceKernelVirtualQuery(middle, 0, &nested, sizeof(nested)) == 0);
    const auto middleAddress = reinterpret_cast<std::uintptr_t>(middle);
    Require(nested.start == middleAddress && nested.end == middleAddress + page * 2);
    Require(!nested.is_committed && nested.protection == 0 && !nested.is_direct && !nested.is_flexible);
    const auto wholeAddress = reinterpret_cast<std::uintptr_t>(whole);
    VirtualQueryInfo left{};
    Require(sceKernelVirtualQuery(whole, 0, &left, sizeof(left)) == 0);
    Require(left.start == wholeAddress && left.end == middleAddress);
    auto* tail = static_cast<unsigned char*>(whole) + page * 3;
    VirtualQueryInfo right{};
    Require(sceKernelVirtualQuery(tail, 0, &right, sizeof(right)) == 0);
    Require(right.start == middleAddress + page * 2 && right.end == wholeAddress + page * 4);

    auto* boundaryStart = static_cast<unsigned char*>(middle) + page;
    void* boundaryOverlap = boundaryStart;
    Require(sceKernelReserveVirtualRange(&boundaryOverlap, page * 2, separateReservation, 0) == SCE_KERNEL_ERROR_ENOMEM);
    Require(boundaryOverlap == boundaryStart);
    Require(sceKernelVirtualQuery(boundaryStart, 0, &nested, sizeof(nested)) == 0);
    Require(nested.start == middleAddress && nested.end == middleAddress + page * 2);
    Require(sceKernelVirtualQuery(tail, 0, &right, sizeof(right)) == 0);
    Require(right.start == middleAddress + page * 2 && right.end == wholeAddress + page * 4);

    Require(sceKernelMprotect(tail, page, 3) == 0);
    Require(sceKernelMprotect(tail, page, 0) == 0);
    void* alreadyBacked = tail;
    Require(sceKernelReserveVirtualRange(&alreadyBacked, page, separateReservation, 0) == SCE_KERNEL_ERROR_ENOMEM);
    Require(alreadyBacked == tail);
    void* misaligned = static_cast<unsigned char*>(requested) + 1;
    Require(sceKernelReserveVirtualRange(&misaligned, page, separateReservation, 0) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(whole), page * 4) == 0);
    void* fixed = requested;
    Require(sceKernelReserveVirtualRange(&fixed, page * 2, 0x400010, 0) == 0);
    Require(fixed == requested);
    void* again = requested;
    Require(sceKernelReserveVirtualRange(&again, page * 2, 0x400010, 0) == 0);
    Require(again == requested);
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 2, 0, 0, &phys) == 0);
    void* mapped = requested;
    Require(sceKernelMapDirectMemory(&mapped, page * 2, 3, 0x10, phys, 0) == 0);
    Require(mapped == requested);
    static_cast<unsigned char*>(mapped)[0] = 11;
    VirtualQueryInfo before{};
    Require(sceKernelVirtualQuery(mapped, 0, &before, sizeof(before)) == 0);
    Require(before.is_direct);
    void* reserved = requested;
    Require(sceKernelReserveVirtualRange(&reserved, page * 2, 0x10, 0) == 0);
    Require(reserved == requested);
    VirtualQueryInfo after{};
    Require(sceKernelVirtualQuery(reserved, 0, &after, sizeof(after)) == 0);
    Require(!after.is_committed && !after.is_direct && after.protection == 0);
    void* remapped = requested;
    Require(sceKernelMapDirectMemory(&remapped, page * 2, 3, 0x10, phys, 0) == 0);
    Require(remapped == requested);
    VirtualQueryInfo revived{};
    Require(sceKernelVirtualQuery(remapped, 0, &revived, sizeof(revived)) == 0);
    Require(revived.is_direct);
    void* conflictTarget = reserved;
    const int conflict = sceKernelReserveVirtualRange(&conflictTarget, page * 2, separateReservation, 0);
    Require(conflict == SCE_KERNEL_ERROR_ENOMEM);
    Require(conflictTarget == reserved);
    VirtualQueryInfo conflictState{};
    Require(sceKernelVirtualQuery(reserved, 0, &conflictState, sizeof(conflictState)) == 0);
    Require(conflictState.is_direct);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(reserved), page * 2) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page * 2) == 0);
    void* pooled = nullptr;
    Require(sceKernelMemoryPoolReserve(requested, page * 2, 0, 0x10, &pooled) == 0);
    Require(pooled == requested);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(pooled), page * 2) == 0);
    void* unplaceable = reinterpret_cast<void*>(0x4000);
    const int unplaceableError = sceKernelReserveVirtualRange(&unplaceable, page * 2, 0x10, 0);
    Require(unplaceableError == SCE_KERNEL_ERROR_EINVAL);
    Require(unplaceable == reinterpret_cast<void*>(0x4000));
    VirtualQueryInfo unplaceableInfo{};
    Require(sceKernelVirtualQuery(unplaceable, 0, &unplaceableInfo, sizeof(unplaceableInfo)) != 0);
    void* hostOccupied = reinterpret_cast<void*>(0x7ffffc000ull + GuestArena::GuestAddressOffset);
    const int hostError = sceKernelReserveVirtualRange(&hostOccupied, page, 0x10, 0);
    Require(hostError == SCE_KERNEL_ERROR_ENOMEM);
    Require(hostOccupied == reinterpret_cast<void*>(0x7ffffc000ull + GuestArena::GuestAddressOffset));
    VirtualQueryInfo hostInfo{};
    Require(sceKernelVirtualQuery(hostOccupied, 0, &hostInfo, sizeof(hostInfo)) != 0);
}

static void CheckFixedReservationOverPartlyMappedRange() {
    constexpr std::size_t page = 0x4000;
    constexpr std::size_t length = page * 4;
    const auto requireReserved = [](unsigned char* base) {
        VirtualQueryInfo info{};
        Require(sceKernelVirtualQuery(base, 0, &info, sizeof(info)) == 0);
        Require(!info.is_committed && !info.is_direct && !info.is_flexible && info.protection == 0);
        Require(info.start == reinterpret_cast<std::uintptr_t>(base) && info.end == reinterpret_cast<std::uintptr_t>(base) + length);
    };
    void* range = nullptr;
    Require(sceKernelReserveVirtualRange(&range, length, 0, 0) == 0);
    auto* base = static_cast<unsigned char*>(range);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(base), length) == 0);
    std::size_t budget = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&budget) == 0);
    void* flexible = base + page;
    Require(sceKernelMapFlexibleMemory(&flexible, page * 2, 3, 0x10) == 0 && flexible == base + page);
    static_cast<unsigned char*>(flexible)[0] = 0x6b;
    static_cast<unsigned char*>(flexible)[page] = 0x6b;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page, 0, 0, &phys) == 0);
    const auto requireRefused = [&](unsigned char* address, std::size_t alignment) {
        void* refused = address;
        Require(sceKernelReserveVirtualRange(&refused, page * 2, 0x10, alignment) == SCE_KERNEL_ERROR_EINVAL);
        Require(refused == address && static_cast<unsigned char*>(flexible)[0] == 0x6b && static_cast<unsigned char*>(flexible)[page] == 0x6b);
    };
    requireRefused(base, page * 3);
    requireRefused(base + 0x1000, 0);
    void* fixed = base;
    Require(sceKernelReserveVirtualRange(&fixed, length, 0x10, 0) == 0 && fixed == base);
    requireReserved(base);
    std::size_t available = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == budget);
    void* again = base;
    Require(sceKernelMapFlexibleMemory(&again, length, 3, 0x10) == 0 && again == base);
    Require(base[page] == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(base), length) == 0);
    void* direct = base + page * 3;
    Require(sceKernelMapDirectMemory(&direct, page, 3, 0x10, phys, 0) == 0 && direct == base + page * 3);
    void* pooled = nullptr;
    Require(sceKernelMemoryPoolReserve(base, length, 0, 0x10, &pooled) == 0 && pooled == base);
    requireReserved(base);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(base), length) == 0);
    auto* hostOccupied = reinterpret_cast<unsigned char*>(0x7ffffc000ull + GuestArena::GuestAddressOffset);
    void* below = hostOccupied - page;
    Require(sceKernelMapFlexibleMemory(&below, page, 3, 0x10) == 0 && below == hostOccupied - page);
    static_cast<unsigned char*>(below)[0] = 0x2d;
    void* blocked = below;
    Require(sceKernelReserveVirtualRange(&blocked, page * 2, 0x10, 0) == SCE_KERNEL_ERROR_ENOMEM);
    VirtualQueryInfo kept{};
    Require(sceKernelVirtualQuery(below, 0, &kept, sizeof(kept)) == 0 && kept.is_flexible && kept.protection == 3);
    Require(static_cast<unsigned char*>(below)[0] == 0x2d);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(below), page) == 0);
    auto* hostEnd = reinterpret_cast<unsigned char*>(0x1000000000ull + GuestArena::GuestAddressOffset);
#ifdef _WIN32
    const bool hostAbove = GuestArena::GuestArenaHostRegionOverlaps_nid_postfix(reinterpret_cast<std::uintptr_t>(hostEnd), page);
#else
    const bool hostAbove = GuestArena::GuestArenaOverlapsHostRegion_nid_no_patch(reinterpret_cast<std::uintptr_t>(hostEnd), page);
#endif
    if (!hostAbove) {
        void* above = hostEnd;
        Require(sceKernelMapFlexibleMemory(&above, page, 3, 0x10) == 0 && above == hostEnd);
        hostEnd[0] = 0x4e;
        void* straddling = hostEnd - page;
        Require(sceKernelReserveVirtualRange(&straddling, page * 2, 0x10, 0) == SCE_KERNEL_ERROR_ENOMEM);
        Require(sceKernelVirtualQuery(above, 0, &kept, sizeof(kept)) == 0 && kept.is_flexible && kept.protection == 3);
        Require(hostEnd[0] == 0x4e);
        Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(above), page) == 0);
    }
    Require(sceKernelReleaseDirectMemory(phys, page) == 0);
}

static GuestAllocations::Lease reservationPin;
static unsigned char* reservationGap = nullptr;
static bool reservationGapClaimed = false;

static bool ClaimGapWhileTheReservationWaits(std::uintptr_t, std::size_t) {
    if (!reservationGapClaimed) {
        GuestArena::GuestArenaMarkUsed_nid_postfix(reservationGap, 0x4000);
        reservationGapClaimed = true;
    }
    reservationPin.clear();
    return true;
}

static void CheckFixedReservationIgnoresAlignment() {
    constexpr std::size_t page = 0x4000;
    constexpr std::size_t alignment = 0x200000;
    void* range = nullptr;
    Require(sceKernelReserveVirtualRange(&range, alignment * 2, 0, alignment) == 0);
    Require(reinterpret_cast<std::uintptr_t>(range) % alignment == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(range), alignment * 2) == 0);
    auto* target = static_cast<unsigned char*>(range) + page;
    const auto requireReservedThenUnmap = [&] {
        VirtualQueryInfo info{};
        Require(sceKernelVirtualQuery(target, 0, &info, sizeof(info)) == 0);
        Require(!info.is_committed && !info.is_direct && !info.is_flexible && info.protection == 0);
        Require(info.start == reinterpret_cast<std::uintptr_t>(target) && info.end == reinterpret_cast<std::uintptr_t>(target) + alignment);
        Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(target), alignment) == 0);
    };
    void* overFree = target;
    Require(sceKernelReserveVirtualRange(&overFree, alignment, 0x10, alignment) == 0 && overFree == target);
    requireReservedThenUnmap();
    void* flexible = target;
    Require(sceKernelMapFlexibleMemory(&flexible, page, 3, 0x10) == 0 && flexible == target);
    void* overPartlyMapped = target;
    Require(sceKernelReserveVirtualRange(&overPartlyMapped, alignment, 0x10, alignment) == 0 && overPartlyMapped == target);
    requireReservedThenUnmap();
    void* pooled = nullptr;
    Require(sceKernelMemoryPoolReserve(target, alignment, alignment, 0x10, &pooled) == 0 && pooled == target);
    requireReservedThenUnmap();
}

static void CheckFixedReservationChecksAfterTheLeaseWait() {
    constexpr std::size_t page = 0x4000;
    void* range = nullptr;
    Require(sceKernelReserveVirtualRange(&range, page * 2, 0, 0) == 0);
    auto* base = static_cast<unsigned char*>(range);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(base), page * 2) == 0);
    void* flexible = base;
    Require(sceKernelMapFlexibleMemory(&flexible, page, 3, 0x10) == 0 && flexible == base);
    base[0] = 0x39;
    reservationGap = base + page;
    reservationPin = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
    GuestAllocations::GuestAllocationsSetPinWaiter_nid_postfix(&ClaimGapWhileTheReservationWaits);
    int result = 0;
    bool threw = false;
    void* fixed = base;
    try {
        result = sceKernelReserveVirtualRange(&fixed, page * 2, 0x10, 0);
    } catch (const std::exception&) {
        threw = true;
    }
    GuestAllocations::GuestAllocationsSetPinWaiter_nid_postfix(nullptr);
    reservationPin.clear();
    Require(reservationGapClaimed && !threw && result == SCE_KERNEL_ERROR_ENOMEM);
    VirtualQueryInfo kept{};
    Require(sceKernelVirtualQuery(base, 0, &kept, sizeof(kept)) == 0 && kept.is_flexible && base[0] == 0x39);
    GuestArena::GuestArenaRelease_nid_postfix(reservationGap, page);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(base), page) == 0);
}

static bool reservationWaited = false;

static bool RecordTheReservationWait(std::uintptr_t, std::size_t) {
    reservationWaited = true;
    reservationPin.clear();
    return true;
}

static void CheckNoOverwriteReservationOverALeasedMappingRefusesWithoutWaiting() {
    constexpr std::size_t page = 0x4000;
    void* range = nullptr;
    Require(sceKernelReserveVirtualRange(&range, page * 2, 0, 0) == 0);
    auto* base = static_cast<unsigned char*>(range);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(base), page * 2) == 0);
    void* flexible = base + page;
    Require(sceKernelMapFlexibleMemory(&flexible, page, 3, 0x10) == 0 && flexible == base + page);
    base[page] = 0x47;
    reservationWaited = false;
    reservationPin = GuestAllocations::GuestAllocationsAcquireAll_nid_postfix();
    GuestAllocations::GuestAllocationsSetPinWaiter_nid_postfix(&RecordTheReservationWait);
    int result = 0;
    bool threw = false;
    void* fixed = base;
    try {
        result = sceKernelReserveVirtualRange(&fixed, page * 2, 0x90, 0);
    } catch (const std::exception&) {
        threw = true;
    }
    GuestAllocations::GuestAllocationsSetPinWaiter_nid_postfix(nullptr);
    reservationPin.clear();
    Require(!reservationWaited && !threw && result == SCE_KERNEL_ERROR_ENOMEM && fixed == base);
    VirtualQueryInfo kept{};
    Require(sceKernelVirtualQuery(base + page, 0, &kept, sizeof(kept)) == 0 && kept.is_flexible && base[page] == 0x47);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(base + page), page) == 0);
}

static void CheckHintInsideReservation() {
    constexpr std::size_t page = 0x4000;
    void* reserved = nullptr;
    Require(sceKernelReserveVirtualRange(&reserved, page * 4, 0, 0) == 0);
    auto* base = static_cast<unsigned char*>(reserved);
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 3, 0, 0, &phys) == 0);
    void* direct = base + page;
    Require(sceKernelMapDirectMemory(&direct, page, 3, 0, phys, 0) == 0);
    Require(direct == base + page);
    static_cast<unsigned char*>(direct)[0] = 21;
    void* flexible = base + page * 2;
    Require(sceKernelMapFlexibleMemory(&flexible, page, 3, 0) == 0);
    Require(flexible == base + page * 2);
    static_cast<unsigned char*>(flexible)[0] = 22;
    VirtualQueryInfo info{};
    Require(sceKernelVirtualQuery(direct, 0, &info, sizeof(info)) == 0);
    Require(info.is_direct && info.offset == static_cast<std::uint64_t>(phys));
    Require(sceKernelVirtualQuery(flexible, 0, &info, sizeof(info)) == 0);
    Require(info.is_flexible);
    Require(sceKernelVirtualQuery(base + page * 3, 0, &info, sizeof(info)) == 0);
    Require(!info.is_committed && info.protection == 0);
    void* overlapping = base + page;
    Require(sceKernelMapDirectMemory(&overlapping, page * 2, 3, 0, phys + page, 0) == 0);
    Require(overlapping != base + page);
    Require(static_cast<unsigned char*>(direct)[0] == 21 && static_cast<unsigned char*>(flexible)[0] == 22);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(overlapping), page * 2) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(reserved), page * 4) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page * 3) == 0);
}

static void CheckAlignedHintInsideReservation() {
    constexpr std::size_t page = 0x4000;
    constexpr std::size_t alignment = std::size_t{1} << 22;
    void* reservation = nullptr;
    Require(sceKernelReserveVirtualRange(&reservation, alignment * 2, 0, alignment) == 0);
    auto* reserved = static_cast<unsigned char*>(reservation);
    Require((reinterpret_cast<std::uintptr_t>(reserved) & (alignment - 1)) == 0);
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 4, 0, 0, &phys) == 0);
    void* direct = reserved + page;
    Require(sceKernelMapDirectMemory(&direct, page, 3, 0, phys, alignment) == 0);
    Require(direct == reserved + alignment);
    VirtualQueryInfo info{};
    Require(sceKernelVirtualQuery(direct, 0, &info, sizeof(info)) == 0);
    Require(info.is_direct && info.offset == static_cast<std::uint64_t>(phys));
    Require(sceKernelVirtualQuery(reserved, 0, &info, sizeof(info)) == 0);
    Require(!info.is_committed && info.protection == 0);
    void* outside = reserved + alignment + page;
    Require(sceKernelMapDirectMemory2(&outside, page, 0, 3, 0, phys + page, alignment) == 0);
    auto* placed = static_cast<unsigned char*>(outside);
    Require((reinterpret_cast<std::uintptr_t>(placed) & (alignment - 1)) == 0);
    Require(placed < reserved || placed >= reserved + alignment * 2);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(placed), page) == 0);
    void* flexible = reserved + 0x1000;
    Require(sceKernelMapFlexibleMemory(&flexible, page, 3, 0) == 0);
    Require(flexible == reserved + page);
    Require(sceKernelVirtualQuery(flexible, 0, &info, sizeof(info)) == 0);
    Require(info.is_flexible);
    void* unaligned = reserved + page * 2 + 0x1000;
    Require(sceKernelMapDirectMemory(&unaligned, page, 3, 0, phys + page * 2, 0) == 0);
    Require(unaligned == reserved + page * 3);
    Require(sceKernelVirtualQuery(unaligned, 0, &info, sizeof(info)) == 0);
    Require(info.is_direct && info.offset == static_cast<std::uint64_t>(phys + page * 2));
    void* top = reinterpret_cast<void*>(~std::uintptr_t{0x3fff});
    Require(sceKernelMapDirectMemory(&top, page, 3, 0, phys + page * 3, 0) == 0);
    Require(top != reinterpret_cast<void*>(~std::uintptr_t{0x3fff}));
    Require(sceKernelVirtualQuery(top, 0, &info, sizeof(info)) == 0);
    Require(info.is_direct && info.offset == static_cast<std::uint64_t>(phys + page * 3));
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(top), page) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(reserved), alignment * 2) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page * 4) == 0);
}

static void CheckSuperpageHintInsideReservation() {
    constexpr std::size_t page = 0x4000;
    constexpr std::size_t superpage = std::size_t{1} << 21;
    void* reservation = nullptr;
    Require(sceKernelReserveVirtualRange(&reservation, superpage * 2, 0, superpage) == 0);
    auto* reserved = static_cast<unsigned char*>(reservation);
    Require((reinterpret_cast<std::uintptr_t>(reserved) & (superpage - 1)) == 0);
    auto* small = static_cast<unsigned char*>(mmap_nid_postfix(reserved + page, page, 3, 0x1001002, -1, 0));
    Require(small == reserved + page);
    small[0] = 1;
    auto* large = static_cast<unsigned char*>(mmap_nid_postfix(reserved + page * 2, superpage, 3, 0x1001002, -1, 0));
    Require(large == reserved + superpage);
    large[superpage - 1] = 2;
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(reserved), superpage * 2) == 0);
}

static void CheckReservedRangeIsNotCommitted() {
    constexpr std::size_t page = 0x4000;
    void* reserved = nullptr;
    Require(sceKernelReserveVirtualRange(&reserved, page * 2, 0, 0) == 0);
    const auto start = reinterpret_cast<std::uintptr_t>(reserved);
    VirtualQueryInfo info{};
    Require(sceKernelVirtualQuery(reserved, 0, &info, sizeof(info)) == 0);
    Require(!info.is_committed && !info.is_direct && !info.is_flexible && info.protection == 0);
    Require(info.start == start && info.end == start + page * 2);
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page, 0, 0, &phys) == 0);
    void* fixed = reserved;
    Require(sceKernelMapDirectMemory(&fixed, page, 3, 0x10, phys, 0) == 0);
    Require(fixed == reserved);
    static_cast<unsigned char*>(fixed)[0] = 7;
    Require(sceKernelVirtualQuery(reserved, 0, &info, sizeof(info)) == 0);
    Require(info.is_committed && info.is_direct && info.protection == 3);
    Require(info.start == start && info.end == start + page);
    Require(sceKernelVirtualQuery(static_cast<unsigned char*>(reserved) + page, 0, &info, sizeof(info)) == 0);
    Require(!info.is_committed && info.protection == 0);
    Require(info.start == start + page && info.end == start + page * 2);
    char resident[2] = {0x55, 0x55};
    Require(mincore_nid_postfix(reserved, page * 2, resident) == 0 && resident[0] == 1 && resident[1] == 0);
    Require(sceKernelMprotect(fixed, page, 0) == 0);
    Require(sceKernelVirtualQuery(reserved, 0, &info, sizeof(info)) == 0);
    Require(info.is_committed && info.is_direct && info.protection == 0);
    resident[0] = resident[1] = 0x55;
    Require(mincore_nid_postfix(reserved, page * 2, resident) == 0 && resident[0] == 1 && resident[1] == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(reserved), page * 2) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page) == 0);
}

static void CheckCommittedPoolPagesLeaveTheReservation() {
    constexpr std::size_t page = 0x4000;
    std::int64_t phys = 0;
    Require(sceKernelMemoryPoolExpand(0, 0x7fffffffffll, page * 4, 0, &phys) == 0);
    void* reserved = nullptr;
    Require(sceKernelMemoryPoolReserve(nullptr, page * 4, 0, 0, &reserved) == 0 && reserved != nullptr);
    auto* base = static_cast<unsigned char*>(reserved);
    const auto start = reinterpret_cast<std::uintptr_t>(reserved);
    Require(sceKernelMemoryPoolCommit(base + page, page, 0, 3, 0) == 0);
    base[page] = 0x5a;
    VirtualQueryInfo info{};
    Require(sceKernelVirtualQuery(base + page, 0, &info, sizeof(info)) == 0);
    Require(info.is_committed && info.is_pooled && !info.is_flexible && info.protection == 3 && info.start == start + page && info.end == start + page * 2);
    int prot = -1;
    Require(sceKernelQueryMemoryProtection(base + page, nullptr, nullptr, &prot) == 0 && prot == 3);
    Require(sceKernelVirtualQuery(base, 0, &info, sizeof(info)) == 0);
    Require(!info.is_committed && info.protection == 0 && info.start == start && info.end == start + page);
    Require(sceKernelVirtualQuery(base + page * 2, 0, &info, sizeof(info)) == 0);
    Require(!info.is_committed && info.protection == 0 && info.start == start + page * 2 && info.end == start + page * 4);
    void* hinted = base + page;
    Require(sceKernelMapFlexibleMemory(&hinted, page, 3, 0) == 0);
    Require(hinted != base + page && base[page] == 0x5a);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(hinted), page) == 0);
    Require(sceKernelMprotect(base + page, page, 0) == 0);
    Require(sceKernelVirtualQuery(base + page, 0, &info, sizeof(info)) == 0);
    Require(info.is_committed && info.protection == 0);
    hinted = base + page;
    Require(sceKernelMapFlexibleMemory(&hinted, page, 3, 0) == 0 && hinted != base + page);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(hinted), page) == 0);
    Require(sceKernelMprotect(base + page, page, 3) == 0 && base[page] == 0x5a);
    Require(sceKernelMemoryPoolCommit(base + page * 2, page, 0, 0, 0) == 0);
    Require(sceKernelVirtualQuery(base + page * 2, 0, &info, sizeof(info)) == 0);
    Require(info.is_committed && info.protection == 0);
    Require(sceKernelVirtualQuery(base + page * 3, 0, &info, sizeof(info)) == 0);
    Require(!info.is_committed && info.start == start + page * 3 && info.end == start + page * 4);
    Require(sceKernelMemoryPoolDecommit(base + page, page * 2, 0) == 0);
    Require(sceKernelVirtualQuery(base + page, 0, &info, sizeof(info)) == 0);
    Require(!info.is_committed && info.protection == 0 && info.start == start && info.end == start + page * 4);
    void* rehinted = base + page;
    Require(sceKernelMapFlexibleMemory(&rehinted, page, 3, 0) == 0 && rehinted == base + page);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(reserved), page * 4) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page * 4) == 0);
}

static void CheckProtectedReservedPagesStayReserved() {
    constexpr std::size_t page = 0x4000;
    void* reserved = nullptr;
    Require(sceKernelReserveVirtualRange(&reserved, page * 2, 0, 0) == 0 && reserved != nullptr);
    auto* base = static_cast<unsigned char*>(reserved);
    const auto start = reinterpret_cast<std::uintptr_t>(reserved);
    VirtualQueryInfo info{};
    Require(sceKernelMprotect(base, page, 1) == 0);
    Require(sceKernelVirtualQuery(base, 0, &info, sizeof(info)) == 0);
    Require(info.protection == 0 && !info.is_committed && info.start == start);
    Require(sceKernelMprotect(base, page, 0) == 0);
    Require(sceKernelVirtualQuery(base, 0, &info, sizeof(info)) == 0);
    Require(info.protection == 0 && !info.is_committed && info.start == start && info.end == start + page * 2);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(reserved), page * 2) == 0);
}

static void CheckDecommitKeepsMappingsOutsideThePool() {
    constexpr std::size_t page = 0x4000;
    void* mapped = nullptr;
    Require(sceKernelMapFlexibleMemory(&mapped, page, 3, 0) == 0 && mapped != nullptr);
    auto* bytes = static_cast<unsigned char*>(mapped);
    bytes[0] = 0x77;
    Require(sceKernelMemoryPoolDecommit(mapped, page, 0) == 0);
    VirtualQueryInfo info{};
    Require(sceKernelVirtualQuery(mapped, 0, &info, sizeof(info)) == 0 && info.is_flexible && !info.is_pooled);
    void* hinted = mapped;
    Require(sceKernelMapFlexibleMemory(&hinted, page, 3, 0) == 0 && hinted != mapped);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(hinted), page) == 0);
    Require(sceKernelMprotect(mapped, page, 3) == 0 && bytes[0] == 0x77);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), page) == 0);
    void* reserved = nullptr;
    Require(sceKernelReserveVirtualRange(&reserved, page * 2, 0, 0) == 0 && reserved != nullptr);
    auto* base = static_cast<unsigned char*>(reserved);
    void* flexible = base + page;
    Require(sceKernelMapFlexibleMemory(&flexible, page, 3, 0x10) == 0 && flexible == base + page);
    base[page] = 0x66;
    Require(sceKernelMemoryPoolDecommit(reserved, page * 2, 0) == 0);
    hinted = base + page;
    Require(sceKernelMapFlexibleMemory(&hinted, page, 3, 0) == 0 && hinted != base + page);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(hinted), page) == 0);
    Require(sceKernelMprotect(base + page, page, 3) == 0 && base[page] == 0x66);
    hinted = base;
    Require(sceKernelMapFlexibleMemory(&hinted, page, 3, 0) == 0 && hinted == base);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(reserved), page * 2) == 0);
    std::int64_t phys = 0;
    Require(sceKernelMemoryPoolExpand(0, 0x7fffffffffll, page, 0, &phys) == 0);
    Require(sceKernelMemoryPoolReserve(nullptr, page, 0, 0, &reserved) == 0 && reserved != nullptr);
    Require(sceKernelMemoryPoolCommit(reserved, page, 0, 3, 0) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(reserved), page) == 0);
    flexible = reserved;
    Require(sceKernelMapFlexibleMemory(&flexible, page, 3, 0x10) == 0 && flexible == reserved);
    static_cast<unsigned char*>(reserved)[0] = 0x55;
    Require(sceKernelMemoryPoolDecommit(reserved, page, 0) == 0);
    hinted = reserved;
    Require(sceKernelMapFlexibleMemory(&hinted, page, 3, 0) == 0 && hinted != reserved);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(hinted), page) == 0);
    Require(sceKernelMprotect(reserved, page, 3) == 0 && static_cast<unsigned char*>(reserved)[0] == 0x55);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(reserved), page) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page) == 0);
}

static void CheckNoOverwriteRefusesLiveMapping() {
    constexpr std::size_t page = 0x4000;
    constexpr int outOfMemory = static_cast<int>(0x8002000cu);
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 2, 0, 0, &phys) == 0);
    void* mapped = nullptr;
    Require(sceKernelMapDirectMemory(&mapped, page, 3, 0, phys, 0) == 0);
    static_cast<unsigned char*>(mapped)[0] = 13;
    void* again = mapped;
    Require(sceKernelMapDirectMemory(&again, page, 3, 0x90, phys + page, 0) == outOfMemory);
    Require(again == mapped);
    void* flexible = mapped;
    Require(sceKernelMapFlexibleMemory(&flexible, page, 3, 0x90) == outOfMemory);
    Require(static_cast<unsigned char*>(mapped)[0] == 13);
    VirtualQueryInfo info{};
    Require(sceKernelVirtualQuery(mapped, 0, &info, sizeof(info)) == 0);
    Require(info.is_direct && info.offset == static_cast<std::uint64_t>(phys));
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), page) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page * 2) == 0);
}

static void CheckNoOverwriteRefusesReservation() {
    constexpr std::size_t page = 0x4000;
    constexpr int outOfMemory = static_cast<int>(0x8002000cu);
    constexpr int fixedNoOverwrite = 0x90;
    constexpr int sharedFixedNoOverwrite = 0x91;
    void* reserved = nullptr;
    Require(sceKernelReserveVirtualRange(&reserved, page * 4, 0, 0) == 0);
    auto* base = static_cast<unsigned char*>(reserved);
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 2, 0, 0, &phys) == 0);
    const auto path = std::filesystem::path("anyps5-no-overwrite-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".bin");
    {
        std::ofstream stream(path, std::ios::binary);
        const std::vector<char> seed(page * 2, 5);
        stream.write(seed.data(), static_cast<std::streamsize>(seed.size()));
    }
    const int fd = sceKernelOpen(path.string().c_str(), SCE_KERNEL_O_RDWR, 0);
    Require(fd >= 0);
    for (auto* target : {base, base + page, base + page * 2}) {
        void* direct = target;
        Require(sceKernelMapDirectMemory(&direct, page * 2, 3, fixedNoOverwrite, phys, 0) == outOfMemory);
        Require(direct == target);
        void* flexible = target;
        Require(sceKernelMapFlexibleMemory(&flexible, page * 2, 3, fixedNoOverwrite) == outOfMemory);
        Require(flexible == target);
        void* range = target;
        Require(sceKernelReserveVirtualRange(&range, page * 2, fixedNoOverwrite, 0) == outOfMemory);
        Require(range == target);
        void* pool = nullptr;
        Require(sceKernelMemoryPoolReserve(target, page * 2, 0, fixedNoOverwrite, &pool) == outOfMemory);
        void* file = nullptr;
        Require(sceKernelMmap(target, page * 2, 3, sharedFixedNoOverwrite, fd, 0, &file) == outOfMemory);
        Require(file == nullptr);
    }
    VirtualQueryInfo info{};
    Require(sceKernelVirtualQuery(base, 0, &info, sizeof(info)) == 0);
    Require(!info.is_committed && !info.is_direct && !info.is_flexible && info.protection == 0);
    Require(info.start == reinterpret_cast<std::uintptr_t>(base) && info.end == reinterpret_cast<std::uintptr_t>(base) + page * 4);
    void* replaced = base + page;
    Require(sceKernelMapDirectMemory(&replaced, page * 2, 3, 0x10, phys, 0) == 0);
    Require(replaced == base + page);
    static_cast<unsigned char*>(replaced)[0] = 9;
    void* straddling = base;
    Require(sceKernelMapFlexibleMemory(&straddling, page * 2, 3, fixedNoOverwrite) == outOfMemory);
    Require(static_cast<unsigned char*>(replaced)[0] == 9);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(base), page * 4) == 0);
    void* released = base;
    Require(sceKernelMapFlexibleMemory(&released, page * 4, 3, fixedNoOverwrite) == 0);
    Require(released == base);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(base), page * 4) == 0);
    Require(sceKernelClose(fd) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page * 2) == 0);
    std::filesystem::remove(path);
}

#ifdef _WIN32
constexpr std::uint32_t ReadWriteProtection = PAGE_READWRITE;
#else
constexpr std::uint32_t ReadWriteProtection = 0x04;
#endif

static void CheckNoOverwriteRejectsHostOccupiedMapping() {
    constexpr std::size_t page = 0x4000;
    void* reservation = nullptr;
    Require(sceKernelReserveVirtualRange(&reservation, page * 4, 0, 0) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(reservation), page * 4) == 0);
    void* target = static_cast<unsigned char*>(reservation) + page;
    GuestArena::GuestArenaCommit_nid_postfix(target, page, ReadWriteProtection, page);
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page, 0, 0, &phys) == 0);
    void* fixed = target;
    bool rejected = false;
    try {
        rejected = sceKernelMapDirectMemory(&fixed, page, 3, 0x90, phys, 0) != 0;
    } catch (const std::exception&) {
        rejected = true;
    }
    Require(rejected);
    GuestArena::GuestArenaReset_nid_postfix(target, page);
    Require(sceKernelReleaseDirectMemory(phys, page) == 0);
}

#ifdef _WIN32
static DWORD ImageProtection(const void* pointer) {
    MEMORY_BASIC_INFORMATION memory{};
    Require(VirtualQuery(pointer, &memory, sizeof(memory)) == sizeof(memory));
    return memory.Protect & 0xffu;
}
#endif

static unsigned char* GuestModulePage(void* module, std::size_t page) {
    auto* data = static_cast<unsigned char*>(dlsym_nid_postfix(module, "guestMemoryModuleData"));
    Require(data != nullptr);
    auto* target = reinterpret_cast<unsigned char*>((reinterpret_cast<std::uintptr_t>(data) + page - 1) & ~(page - 1));
    Require(target + page <= data + 0x10000);
    return target;
}

static bool RegisteredGuestRange(const void* pointer, std::size_t bytes) {
    GuestAllocations::Mutation mutation;
    return mutation.Overlaps(pointer, bytes);
}

#ifdef _WIN32
static void CheckGuestModuleImageProtection() {
    constexpr std::size_t page = 0x4000;
    const auto path = std::filesystem::relative(GUEST_MEMORY_ELF0_MODULE).generic_string();
    void* module = dlopen_nid_postfix(path.c_str(), 2);
    Require(module != nullptr);
    auto* target = GuestModulePage(module, page);
    Require(!RegisteredGuestRange(target, page));
    Require(sceKernelMprotect(target, page, 1) == 0);
    Require(RegisteredGuestRange(target, page));
    Require(ImageProtection(target) == PAGE_READONLY);
    Require(sceKernelMprotect(target, page, 3) == 0);
    Require(ImageProtection(target) == PAGE_READWRITE || ImageProtection(target) == PAGE_WRITECOPY);
    target[1] = 7;
    Require(target[1] == 7);
    Require(sceKernelMprotect(target, page, 1) == 0);
    Require(ImageProtection(target) == PAGE_READONLY);

    {
        auto held = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
        bool failed = false;
        try {
            dlclose_nid_postfix(module);

        } catch (const std::runtime_error&) {
            failed = true;
        }
        Require(failed);
        Require(GuestModulePage(module, page) == target);
        Require(RegisteredGuestRange(target, page));
        Require(ImageProtection(target) == PAGE_READONLY);
    }

    auto lease = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
    std::atomic<bool> closed{false};
    std::thread closer([&] {
        Require(dlclose_nid_postfix(module) == 0);
        closed = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    Require(!closed);
    Require(ImageProtection(target) == PAGE_READONLY);
    lease.clear();
    closer.join();
    Require(!RegisteredGuestRange(target, page));
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(target, page, true, true, false);
        mutation.Remove(target);
    }

    module = dlopen_nid_postfix(path.c_str(), 2);
    Require(module != nullptr);
    target = GuestModulePage(module, page);
    Require(!RegisteredGuestRange(target, page));
    Require(sceKernelMprotect(target, page, 1) == 0);
    Require(ImageProtection(target) == PAGE_READONLY);
    Require(RegisteredGuestRange(target, page));
    Require(dlclose_nid_postfix(module) == 0);
    Require(!RegisteredGuestRange(target, page));

    bool rejected = false;
    try {
        sceKernelMprotect(GetModuleHandleA("kernel32.dll"), page, 1);

    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    Require(rejected);

    rejected = false;
    try {
        const auto libkernel = GetModuleHandleA("libkernel.prx");
        Require(libkernel != nullptr);
        sceKernelMprotect(libkernel, page, 1);

    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    Require(rejected);

    const auto prxPath = std::filesystem::path(path).parent_path() / ("guest_memory_module_foreign_" + std::to_string(GetCurrentProcessId()) + ".prx");
    std::filesystem::copy_file(path, prxPath, std::filesystem::copy_options::overwrite_existing);
    void* foreignModule = dlopen_nid_postfix(prxPath.generic_string().c_str(), 2);
    Require(foreignModule != nullptr);
    auto* foreignTarget = GuestModulePage(foreignModule, page);
    Require(!RegisteredGuestRange(foreignTarget, page));
    Require(sceKernelMprotect(foreignTarget, page, 1) == 0);
    Require(ImageProtection(foreignTarget) == PAGE_READONLY);
    Require(RegisteredGuestRange(foreignTarget, page));
    Require(sceKernelMprotect(foreignTarget, page, 3) == 0);
    Require(ImageProtection(foreignTarget) == PAGE_READWRITE || ImageProtection(foreignTarget) == PAGE_WRITECOPY);
    Require(dlclose_nid_postfix(foreignModule) == 0);
    Require(!RegisteredGuestRange(foreignTarget, page));
    std::filesystem::remove(prxPath);

    const auto plainPath = std::filesystem::relative(GUEST_MEMORY_MODULE).generic_string();
    void* plainModule = dlopen_nid_postfix(plainPath.c_str(), 2);
    Require(plainModule != nullptr);
    auto* plainTarget = GuestModulePage(plainModule, page);
    rejected = false;
    try {
        sceKernelMprotect(plainTarget, page, 1);

    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    Require(rejected);
    Require(!RegisteredGuestRange(plainTarget, page));
    Require(dlclose_nid_postfix(plainModule) == 0);
}
#elif defined(__linux__)
static std::string MappingPermissions(const void* pointer) {
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    std::ifstream maps("/proc/self/maps");
    std::string line;
    while (std::getline(maps, line)) {
        unsigned long begin = 0;
        unsigned long end = 0;
        char permissions[5]{};
        if (std::sscanf(line.c_str(), "%lx-%lx %4s", &begin, &end, permissions) == 3 && address >= begin && address < end) return permissions;
    }
    return {};
}

static void CheckGuestModuleImageProtection() {
    constexpr std::size_t page = 0x4000;
    const auto path = std::filesystem::relative(GUEST_MEMORY_MODULE).generic_string();
    void* module = dlopen_nid_postfix(path.c_str(), 2);
    Require(module != nullptr);
    auto* target = GuestModulePage(module, page);
    Require(!RegisteredGuestRange(target, page));
    Require(sceKernelMprotect(target, page, 1) == 0);
    Require(RegisteredGuestRange(target, page));
    Require(MappingPermissions(target).starts_with("r--"));
    Require(sceKernelMprotect(target, page, 3) == 0);
    Require(MappingPermissions(target).starts_with("rw-"));
    target[1] = 7;
    Require(target[1] == 7);
    Require(dlclose_nid_postfix(module) == 0);
    Require(!RegisteredGuestRange(target, page));

    module = dlopen_nid_postfix(path.c_str(), 2);
    Require(module != nullptr);
    target = GuestModulePage(module, page);
    Require(!RegisteredGuestRange(target, page));
    Require(sceKernelMprotect(target, page, 1) == 0);
    Require(RegisteredGuestRange(target, page));
    Require(dlclose_nid_postfix(module) == 0);
    Require(!RegisteredGuestRange(target, page));

    bool rejected = false;
    try {
        sceKernelMprotect(reinterpret_cast<const void*>(&::getpid), page, 1);

    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    Require(rejected);
}
#endif

#ifdef __APPLE__
static std::string MappingPermissions(const void* pointer) {
    auto address = static_cast<mach_vm_address_t>(reinterpret_cast<std::uintptr_t>(pointer));
    mach_vm_size_t size = 0;
    vm_region_basic_info_data_64_t info{};
    mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
    mach_port_t object = MACH_PORT_NULL;
    if (mach_vm_region(mach_task_self(), &address, &size, VM_REGION_BASIC_INFO_64, reinterpret_cast<vm_region_info_t>(&info), &count, &object) != KERN_SUCCESS) return {};
    if (address > reinterpret_cast<std::uintptr_t>(pointer)) return {};
    std::string permissions = "---p";
    if ((info.protection & VM_PROT_READ) != 0) permissions[0] = 'r';
    if ((info.protection & VM_PROT_WRITE) != 0) permissions[1] = 'w';
    if ((info.protection & VM_PROT_EXECUTE) != 0) permissions[2] = 'x';
    if (info.shared) permissions[3] = 's';
    return permissions;
}
#endif

static void CheckFixedRemapReprotectsHost() {
    constexpr std::size_t page = 0x4000;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page, 0, 0, &phys) == 0);
    void* mapped = nullptr;
    Require(sceKernelMapDirectMemory(&mapped, page, 3, 0, phys, 0) == 0);
    static_cast<unsigned char*>(mapped)[0] = 0xAB;
    void* readonlyView = mapped;
    Require(sceKernelMapDirectMemory(&readonlyView, page, 1, 0x10, phys, 0) == 0 && readonlyView == mapped);
    VirtualQueryInfo info{};
    Require(sceKernelVirtualQuery(mapped, 0, &info, sizeof(info)) == 0 && info.protection == 1);
    Require(static_cast<unsigned char*>(mapped)[0] == 0xAB);
#ifdef _WIN32
    Require((ImageProtection(mapped) & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_WRITECOPY)) == 0);
#elif defined(__linux__) || defined(__APPLE__)
    const auto readonlyPerms = MappingPermissions(mapped);
    Require(readonlyPerms.size() == 4 && readonlyPerms[0] == 'r' && readonlyPerms[1] == '-');
#endif
    void* writableView = mapped;
    Require(sceKernelMapDirectMemory(&writableView, page, 3, 0x10, phys, 0) == 0 && writableView == mapped);
    Require(sceKernelVirtualQuery(mapped, 0, &info, sizeof(info)) == 0 && info.protection == 3);
#ifdef _WIN32
    Require((ImageProtection(mapped) & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_WRITECOPY)) != 0);
#elif defined(__linux__) || defined(__APPLE__)
    const auto writablePerms = MappingPermissions(mapped);
    Require(writablePerms.size() == 4 && writablePerms[1] == 'w');
#endif
    static_cast<unsigned char*>(mapped)[0] = 0xCD;
    Require(static_cast<unsigned char*>(mapped)[0] == 0xCD);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), page) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page) == 0);
}

static void CheckFixedRemapReprotectsAfterMprotect() {
    constexpr std::size_t page = 0x4000;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page, 0, 0, &phys) == 0);
    void* mapped = nullptr;
    Require(sceKernelMapDirectMemory(&mapped, page, 3, 0, phys, 0) == 0);
    Require(sceKernelMprotect(mapped, page, 1) == 0);
    void* writableView = mapped;
    Require(sceKernelMapDirectMemory(&writableView, page, 3, 0x10, phys, 0) == 0 && writableView == mapped);
    VirtualQueryInfo info{};
    Require(sceKernelVirtualQuery(mapped, 0, &info, sizeof(info)) == 0 && info.protection == 3);
#ifdef _WIN32
    Require((ImageProtection(mapped) & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_WRITECOPY)) != 0);
#elif defined(__linux__) || defined(__APPLE__)
    const auto writablePerms = MappingPermissions(mapped);
    Require(writablePerms.size() == 4 && writablePerms[1] == 'w');
#endif
    static_cast<unsigned char*>(mapped)[0] = 0x5A;
    Require(static_cast<unsigned char*>(mapped)[0] == 0x5A);
    void* readonlyView = mapped;
    Require(sceKernelMapDirectMemory(&readonlyView, page, 1, 0x10, phys, 0) == 0 && readonlyView == mapped);
    Require(sceKernelMprotect(mapped, page, 3) == 0);
    void* readonlyAgain = mapped;
    Require(sceKernelMapDirectMemory(&readonlyAgain, page, 1, 0x10, phys, 0) == 0 && readonlyAgain == mapped);
    Require(sceKernelVirtualQuery(mapped, 0, &info, sizeof(info)) == 0 && info.protection == 1);
#ifdef _WIN32
    Require((ImageProtection(mapped) & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_WRITECOPY)) == 0);
#elif defined(__linux__) || defined(__APPLE__)
    const auto readonlyPerms = MappingPermissions(mapped);
    Require(readonlyPerms.size() == 4 && readonlyPerms[0] == 'r' && readonlyPerms[1] == '-');
#endif
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), page) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page) == 0);
}

static void CheckUnhintedKernelMappingsLandInTheWindow() {
    constexpr std::size_t page = 0x4000;
    std::uintptr_t windowStart = 0;
    std::size_t windowSize = 0;
    GuestArena::GuestArenaRange_nid_postfix(&windowStart, &windowSize);
    const auto windowEnd = windowStart + windowSize;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page, 0, 0, &phys) == 0);
    void* direct = nullptr;
    Require(sceKernelMapDirectMemory(&direct, page, 3, 0, phys, 0) == 0);
    Require(direct != nullptr);
    const auto directAddress = reinterpret_cast<std::uintptr_t>(direct);
    Require(directAddress >= windowStart);
    Require(directAddress + page <= windowEnd);
    void* flexible = nullptr;
    Require(sceKernelMapNamedFlexibleMemory(&flexible, page, 3, 0, "arena-window-test") == 0);
    Require(flexible != nullptr);
    const auto flexibleAddress = reinterpret_cast<std::uintptr_t>(flexible);
    Require(flexibleAddress >= windowStart);
    Require(flexibleAddress + page <= windowEnd);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(direct), page) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(flexible), page) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page) == 0);
}

#if defined(__linux__) || defined(__APPLE__)
static void CheckUnmappedArenaRangeStaysReserved() {
    constexpr std::size_t page = 0x4000;
    void* address = nullptr;
    Require(sceKernelMapNamedFlexibleMemory(&address, page, 3, 0, "reserved-after-unmap") == 0);
    Require(address != nullptr);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(address), page) == 0);
#ifdef __APPLE__
    auto hostile = static_cast<mach_vm_address_t>(reinterpret_cast<std::uintptr_t>(address));
    Require(mach_vm_allocate(mach_task_self(), &hostile, page, VM_FLAGS_FIXED) == KERN_NO_SPACE);
#else
    void* hostile = mmap(address, page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    Require(hostile == MAP_FAILED && errno == EEXIST);
#endif
    void* again = nullptr;
    Require(sceKernelMapNamedFlexibleMemory(&again, page, 3, 0, "reserved-after-unmap-2") == 0);
    Require(again != nullptr);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(again), page) == 0);
}
#endif

static void CheckArenaPlacesUnhintedMappingsInsideTheWindow() {
    constexpr std::size_t page = 0x4000;
    std::uintptr_t base = 0;
    std::size_t size = 0;
    GuestArena::GuestArenaRange_nid_postfix(&base, &size);
    Require(size != 0);
    auto* placed = GuestArena::GuestArenaAllocate_nid_postfix(page, page);
    Require(placed != nullptr);
    const auto address = reinterpret_cast<std::uintptr_t>(placed);
    Require(address >= base);
    Require(address + page <= base + size);
    GuestArena::GuestArenaRelease_nid_postfix(placed, page);
}

static void CheckArenaReusesAFreedRange() {
    constexpr std::size_t page = 0x4000;
    auto* first = GuestArena::GuestArenaAllocate_nid_postfix(page, page);
    Require(first != nullptr);
    GuestArena::GuestArenaRelease_nid_postfix(first, page);
    auto* second = GuestArena::GuestArenaAllocate_nid_postfix(page, page);
    Require(second == first);
    GuestArena::GuestArenaRelease_nid_postfix(second, page);
}

static void CheckArenaHonoursHintsWithoutGoingBelowThem() {
    constexpr std::size_t page = 0x4000;
    std::uintptr_t base = 0;
    std::size_t size = 0;
    GuestArena::GuestArenaRange_nid_postfix(&base, &size);
    const auto hint = base + page;
    auto* placed = GuestArena::GuestArenaAllocateAtOrAbove_nid_postfix(hint, page, page);
    Require(placed != nullptr);
    Require(reinterpret_cast<std::uintptr_t>(placed) >= hint);
    Require(GuestArena::GuestArenaContains_nid_postfix(placed, page));
    GuestArena::GuestArenaRelease_nid_postfix(placed, page);
}

static void CheckFixedMappingsReachTheApplicationAreaEnd() {
    constexpr std::size_t page = 0x4000;
    std::uintptr_t base = 0;
    std::size_t size = 0;
    GuestArena::GuestArenaRange_nid_postfix(&base, &size);
    constexpr std::uintptr_t expectedOffset =
#ifdef ANYPS5_ENABLE_ASAN
        0x0000100000000000ull;
#else
        0;
#endif
    constexpr std::uintptr_t applicationAreaEnd = 0xFC00000000ull + expectedOffset;
    constexpr std::uintptr_t expectedBase =
#ifdef __APPLE__
        0x200000000ull + expectedOffset;
#else
        expectedOffset == 0 ? 0x10000ull : 0x200000000ull + expectedOffset;
#endif
    Require(base == expectedBase && base + size == applicationAreaEnd);
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 2, 0, 0, &phys) == 0);
    void* const requested = reinterpret_cast<void*>(applicationAreaEnd - page * 2);
    void* mapped = requested;
    Require(sceKernelMapDirectMemory(&mapped, page * 2, 3, 0x90, phys, 0) == 0);
    Require(mapped == requested);
    static_cast<volatile unsigned char*>(mapped)[page * 2 - 1] = 7;
    void* alias = nullptr;
    Require(sceKernelMapDirectMemory(&alias, page, 3, 0, phys + page, 0) == 0);
    Require(static_cast<volatile unsigned char*>(alias)[page - 1] == 7);
    VirtualQueryInfo info{};
    Require(sceKernelVirtualQuery(mapped, 0, &info, sizeof(info)) == 0 && info.is_direct && info.end == applicationAreaEnd);
    void* beyond = reinterpret_cast<void*>(applicationAreaEnd);
    bool refused = false;
    try {
        refused = sceKernelMapDirectMemory(&beyond, page, 3, 0x10, phys, 0) != 0;
    } catch (const std::exception&) {
        refused = true;
    }
    Require(refused && beyond == reinterpret_cast<void*>(applicationAreaEnd));
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(alias), page) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), page * 2) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page * 2) == 0);
}
#ifdef _WIN32

static void CheckAliasOfReorderedSharedPages() {
    constexpr std::size_t page = 0x4000;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 2, 0, 0, &phys) == 0);
    void* mapped = nullptr;
    Require(sceKernelMapDirectMemory(&mapped, page * 2, 3, 0, phys, 0) == 0);
    auto* bytes = static_cast<volatile unsigned char*>(mapped);
    bytes[5] = 0x11;
    bytes[page + 5] = 0x22;
    void* low = mapped;
    Require(sceKernelMapDirectMemory(&low, page, 3, 0x10, phys + page, 0) == 0);
    void* high = static_cast<unsigned char*>(mapped) + page;
    Require(sceKernelMapDirectMemory(&high, page, 3, 0x10, phys, 0) == 0);
    Require(bytes[5] == 0x22 && bytes[page + 5] == 0x11);
    auto* alias = static_cast<volatile unsigned char*>(GuestArena::GuestArenaMapAlias_nid_postfix(reinterpret_cast<std::uintptr_t>(mapped), page * 2));
    Require(alias != nullptr && alias[5] == 0x22 && alias[page + 5] == 0x11);
    alias[6] = 0x33;
    alias[page + 6] = 0x44;
    Require(bytes[6] == 0x33 && bytes[page + 6] == 0x44);
    GuestArena::GuestArenaUnmapAlias_nid_postfix(const_cast<unsigned char*>(alias));
    Require(bytes[5] == 0x22 && bytes[page + 5] == 0x11);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), page * 2) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page * 2) == 0);
}

static void CheckAliasAcrossDirectAllocations() {
    constexpr std::size_t page = 0x4000;
    std::int64_t first = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 2, 0, 0, &first) == 0);
    std::int64_t second = 0;
    Require(sceKernelAllocateDirectMemory(first + page * 2, first + page * 3, page, 0, 0, &second) == 0 && second == first + page * 2);
    void* mapped = nullptr;
    Require(sceKernelMapDirectMemory(&mapped, page * 3, 3, 0, first, 0) == 0);
    auto* bytes = static_cast<volatile unsigned char*>(mapped);
    for (std::size_t index = 0; index < 3; ++index) bytes[page * index + 5] = static_cast<unsigned char>(0x11 * (index + 1));
    auto* alias = static_cast<unsigned char*>(GuestArena::GuestArenaMapAlias_nid_postfix(reinterpret_cast<std::uintptr_t>(mapped), page * 3));
    Require(alias != nullptr);
    MEMORY_BASIC_INFORMATION run{};
    Require(VirtualQuery(alias, &run, sizeof(run)) == sizeof(run) && run.RegionSize == page * 2);
    Require(VirtualQuery(alias + page * 2, &run, sizeof(run)) == sizeof(run) && run.AllocationBase == alias + page * 2 && run.RegionSize == page);
    auto* through = static_cast<volatile unsigned char*>(alias);
    for (std::size_t index = 0; index < 3; ++index) {
        Require(through[page * index + 5] == 0x11 * (index + 1));
        through[page * index + 6] = static_cast<unsigned char>(0x44 + index);
        Require(bytes[page * index + 6] == 0x44 + index);
    }
    GuestArena::GuestArenaUnmapAlias_nid_postfix(alias);
    for (std::size_t offset = 0; offset < page * 3; offset += page) {
        MEMORY_BASIC_INFORMATION released{};
        Require(VirtualQuery(alias + offset, &released, sizeof(released)) == sizeof(released) && released.State == MEM_FREE);
    }
    Require(bytes[5] == 0x11 && bytes[page + 5] == 0x22 && bytes[page * 2 + 5] == 0x33);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), page * 3) == 0);
    Require(sceKernelReleaseDirectMemory(first, page * 3) == 0);
}

static void CheckAliasLeavesResidentRunsUnderAHostWrite() {
    constexpr std::size_t page = 0x4000;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 2, 0, 0, &phys) == 0);
    void* mapped = nullptr;
    Require(sceKernelMapDirectMemory(&mapped, page * 2, 3, 0, phys, 0) == 0);
    auto* bytes = static_cast<volatile unsigned char*>(mapped);
    bytes[5] = 0x11;
    {
        const GuestArena::HostWrite open(static_cast<unsigned char*>(mapped) + page, page);
        Require(open.Open());
        Require(GuestArena::GuestArenaMapAlias_nid_postfix(reinterpret_cast<std::uintptr_t>(mapped), page * 2) == nullptr);
        bytes[page + 5] = 0x22;
    }
    auto* alias = static_cast<volatile unsigned char*>(GuestArena::GuestArenaMapAlias_nid_postfix(reinterpret_cast<std::uintptr_t>(mapped), page * 2));
    Require(alias != nullptr && alias[5] == 0x11 && alias[page + 5] == 0x22);
    GuestArena::GuestArenaUnmapAlias_nid_postfix(const_cast<unsigned char*>(alias));
    Require(bytes[5] == 0x11 && bytes[page + 5] == 0x22);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), page * 2) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page * 2) == 0);
}

static void CheckAliasRefusesPagesThatAreNotSharedViews() {
    constexpr std::size_t page = 0x4000;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page, 0, 0, &phys) == 0);
    void* reserved = nullptr;
    Require(sceKernelReserveVirtualRange(&reserved, page * 2, 0, 0) == 0);
    void* shared = reserved;
    Require(sceKernelMapDirectMemory(&shared, page, 3, 0x10, phys, 0) == 0);
    void* privatePage = static_cast<unsigned char*>(reserved) + page;
    Require(sceKernelMapFlexibleMemory(&privatePage, page, 3, 0x10) == 0);
    bool refused = false;
    try { GuestArena::GuestArenaMapAlias_nid_postfix(reinterpret_cast<std::uintptr_t>(reserved), page * 2); } catch (const std::runtime_error&) { refused = true; }
    Require(refused);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(reserved), page * 2) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page) == 0);
}
#endif

#if defined(__linux__) && !defined(ANYPS5_ENABLE_ASAN) && !defined(ANYPS5_ENABLE_TSAN)
static std::size_t LockedKilobytes() {
    std::ifstream status("/proc/self/status");
    std::string line;
    while (std::getline(status, line)) {
        if (line.rfind("VmLck:", 0) == 0) return std::strtoull(line.c_str() + 6, nullptr, 10);
    }
    return 0;
}
#endif

static void CheckMlock() {
    constexpr std::size_t page = 0x4000;
#ifdef _WIN32
    constexpr std::size_t length = 0x400000;
#else
    constexpr std::size_t length = 0x10000;
#endif
    constexpr int outOfMemory = static_cast<int>(0x8002000cu);
    constexpr int invalid = static_cast<int>(0x80020016u);
    void* mapped = nullptr;
    Require(sceKernelMapFlexibleMemory(&mapped, length, 3, 0) == 0);
    auto* bytes = static_cast<unsigned char*>(mapped);
    Require(sceKernelMlock_nid_postfix(mapped, 0) == 0);
#if defined(__linux__) && !defined(ANYPS5_ENABLE_ASAN) && !defined(ANYPS5_ENABLE_TSAN)
    const auto lockedBefore = LockedKilobytes();
#endif
    Require(sceKernelMlock_nid_postfix(bytes + 1, length - page) == 0);
#ifdef _WIN32
    SIZE_T minimum = 0;
    SIZE_T maximum = 0;
    DWORD limits = 0;
    Require(GetProcessWorkingSetSizeEx(GetCurrentProcess(), &minimum, &maximum, &limits) && minimum >= length && maximum > minimum);
    Require(VirtualUnlock(mapped, length));
    Require(!VirtualUnlock(mapped, length) && GetLastError() == ERROR_NOT_LOCKED);
#elif defined(__linux__) && !defined(ANYPS5_ENABLE_ASAN) && !defined(ANYPS5_ENABLE_TSAN)
    Require(LockedKilobytes() - lockedBefore == length / 1024);
#endif
    Require(sceKernelMlock_nid_postfix(mapped, length) == 0);
    Require(sceKernelMlock_nid_postfix(mapped, length) == 0);
    bytes[length - 1] = 7;
    Require(sceKernelMlock_nid_postfix(reinterpret_cast<void*>(std::numeric_limits<std::uintptr_t>::max() - page + 1), page * 2) == invalid);
    void* reserved = nullptr;
    Require(sceKernelReserveVirtualRange(&reserved, page, 0, 0) == 0);
#if !defined(ANYPS5_ENABLE_ASAN) && !defined(ANYPS5_ENABLE_TSAN)
    Require(sceKernelMlock_nid_postfix(reserved, page) == outOfMemory);
#endif
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(reserved), page) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), length) == 0);
#if !defined(ANYPS5_ENABLE_ASAN) && !defined(ANYPS5_ENABLE_TSAN)
    Require(sceKernelMlock_nid_postfix(mapped, page) == outOfMemory);
#endif
}

static void CheckSharedDirectMemoryLifecycle() {
    constexpr std::size_t page = 0x4000;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 3, 0, 0, &phys) == 0);
    void* first = nullptr;
    void* second = nullptr;
    Require(sceKernelMapDirectMemory(&first, page * 3, 3, 0, phys, 0) == 0);
    Require(sceKernelMapDirectMemory(&second, page * 3, 3, 0, phys, 0) == 0);
    VirtualQueryInfo info{};
    Require(sceKernelVirtualQuery(second, 0, &info, sizeof(info)) == 0);
    Require(info.is_direct && !info.is_flexible && info.offset == static_cast<std::uint64_t>(phys));
    auto* left = static_cast<unsigned char*>(first);
    auto* right = static_cast<unsigned char*>(second);
    left[0] = 31;
    right[page] = 47;
    left[page * 2] = 63;
    Require(right[0] == 31 && left[page] == 47 && right[page * 2] == 63);
    void* inaccessible = nullptr;
    Require(sceKernelMapDirectMemory(&inaccessible, page, 0, 0, phys + page, 0) == 0);
    left[page] = 48;
    Require(sceKernelMprotect(inaccessible, page, 1) == 0);
    Require(static_cast<const unsigned char*>(inaccessible)[0] == 48);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(inaccessible), page) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(left + page), page) == 0);
    right[page] = 79;
    Require(left[0] == 31 && left[page * 2] == 63);
    void* middle = left + page;
    Require(sceKernelMapDirectMemory(&middle, page, 3, 0x10, phys + page, 0) == 0);
    Require(left[page] == 79);
    Require(sceKernelVirtualQuery(middle, 0, &info, sizeof(info)) == 0);
    Require(info.offset == static_cast<std::uint64_t>(phys) + page && info.start == reinterpret_cast<std::uintptr_t>(middle));
    Require(sceKernelMprotect(second, page * 3, 0) == 0);
    left[page] = 95;
    Require(sceKernelMprotect(second, page * 3, 1) == 0);
    Require(right[page] == 95);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(first), page) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(left + page * 2), page) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(middle), page) == 0);
    Require(sceKernelMprotect(second, page * 3, 3) == 0);
    Require(sceKernelMprotect(right + page, page, 1) == 0);
    Require(sceKernelVirtualQuery(right + page, 0, &info, sizeof(info)) == 0);
    Require(info.start == reinterpret_cast<std::uintptr_t>(right + page) && info.end == reinterpret_cast<std::uintptr_t>(right + page * 2));
    Require(info.offset == static_cast<std::uint64_t>(phys) + page);
    Require(sceKernelMprotect(right + page, page, 3) == 0);
    right[page * 2] = 111;
    void* reserved = nullptr;
    Require(sceKernelReserveVirtualRange(&reserved, page * 3, 0, 0) == 0);
    void* fixed = static_cast<unsigned char*>(reserved) + page;
    Require(sceKernelMapDirectMemory(&fixed, page, 3, 0x10, phys + page * 2, 0) == 0);
    Require(static_cast<unsigned char*>(fixed)[0] == 111);
    static_cast<unsigned char*>(fixed)[0] = 127;
    Require(right[page * 2] == 127);
    Require(sceKernelMapFlexibleMemory(&fixed, page, 3, 0x10) == 0);
    Require(static_cast<unsigned char*>(fixed)[0] == 0);
    Require(sceKernelVirtualQuery(fixed, 0, &info, sizeof(info)) == 0);
    Require(!info.is_direct && info.is_flexible && info.offset == 0);
    static_cast<unsigned char*>(fixed)[0] = 143;
    Require(right[page * 2] == 127);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(reserved), page * 3) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(second), page * 3) == 0);
    Require(sceKernelReleaseDirectMemory(phys + page, page) == 0);
    std::int64_t replacement = 0;
    Require(sceKernelAllocateDirectMemory(phys + page, phys + page * 2, page, 0, 0, &replacement) == 0);
    Require(replacement == phys + page);
    void* mixed = nullptr;
    Require(sceKernelMapDirectMemory(&mixed, page * 3, 3, 0, phys, 0) == 0);
    const auto* data = static_cast<const unsigned char*>(mixed);
    Require(data[0] == 31 && data[page] == 0 && data[page * 2] == 127);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mixed), page * 3) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page * 3) == 0);
}

static void CheckHeapAlignment() {
    std::vector<std::pair<unsigned char*, std::size_t>> blocks;
    for (std::size_t bytes = 1; bytes <= 600; ++bytes) blocks.emplace_back(static_cast<unsigned char*>(GuestHeap::GuestHeapAllocate_nid_postfix(bytes)), bytes);
    for (const std::size_t bytes : {std::size_t{4000}, std::size_t{70000}, std::size_t{0x30000}}) blocks.emplace_back(static_cast<unsigned char*>(GuestHeap::GuestHeapAllocate_nid_postfix(bytes)), bytes);
    auto* grown = static_cast<unsigned char*>(GuestHeap::GuestHeapReallocate_nid_postfix(GuestHeap::GuestHeapAllocate_nid_postfix(8), 333));
    blocks.emplace_back(grown, 333);
    for (std::size_t index = 0; index < blocks.size(); ++index) {
        const auto [pointer, bytes] = blocks[index];
        Require((reinterpret_cast<std::uintptr_t>(pointer) & 31u) == 0);
        std::memset(pointer, static_cast<int>(index & 0xffu), bytes);
    }
    for (std::size_t index = 0; index < blocks.size(); ++index) {
        const auto [pointer, bytes] = blocks[index];
        for (std::size_t at = 0; at < bytes; ++at) Require(pointer[at] == static_cast<unsigned char>(index & 0xffu));
        GuestHeap::GuestHeapFree_nid_postfix(pointer);
    }
}

static void CheckHeapReallocWithinTheBlock() {
    auto* pointer = static_cast<unsigned char*>(GuestHeap::GuestHeapAllocate_nid_postfix(1000));
    std::memset(pointer, 0x6b, 1000);
    auto* shrunk = static_cast<unsigned char*>(GuestHeap::GuestHeapReallocate_nid_postfix(pointer, 920));
    Require(shrunk == pointer && GuestHeap::GuestHeapUsableSize_nid_postfix(shrunk) == 920);
    for (std::size_t at = 0; at < 920; ++at) Require(shrunk[at] == 0x6b);
    auto* regrown = static_cast<unsigned char*>(GuestHeap::GuestHeapReallocate_nid_postfix(shrunk, 1000));
    Require(regrown == pointer && GuestHeap::GuestHeapUsableSize_nid_postfix(regrown) == 1000);
    auto* aligned = static_cast<unsigned char*>(GuestHeap::GuestHeapRealign_nid_postfix(regrown, 920, 16));
    Require(aligned == pointer && GuestHeap::GuestHeapUsableSize_nid_postfix(aligned) == 920);
    auto* smaller = static_cast<unsigned char*>(GuestHeap::GuestHeapReallocate_nid_postfix(aligned, 40));
    Require(smaller != pointer && GuestHeap::GuestHeapUsableSize_nid_postfix(smaller) == 40);
    for (std::size_t at = 0; at < 40; ++at) Require(smaller[at] == 0x6b);
    auto* moved = static_cast<unsigned char*>(GuestHeap::GuestHeapReallocate_nid_postfix(smaller, std::size_t{1} << 20u));
    Require(moved != nullptr && GuestHeap::GuestHeapUsableSize_nid_postfix(moved) == std::size_t{1} << 20u);
    for (std::size_t at = 0; at < 40; ++at) Require(moved[at] == 0x6b);
    std::memset(moved, 0x2c, std::size_t{1} << 20u);
    auto* big = static_cast<unsigned char*>(GuestHeap::GuestHeapReallocate_nid_postfix(moved, (std::size_t{1} << 20u) + 1000));
    Require(big == moved && GuestHeap::GuestHeapUsableSize_nid_postfix(big) == (std::size_t{1} << 20u) + 1000);
    auto* shrunk4k = static_cast<unsigned char*>(GuestHeap::GuestHeapReallocate_nid_postfix(big, 4096));
    Require(shrunk4k != big && GuestHeap::GuestHeapUsableSize_nid_postfix(shrunk4k) == 4096);
    for (std::size_t at = 0; at < 4096; ++at) Require(shrunk4k[at] == 0x2c);
    GuestHeap::GuestHeapFree_nid_postfix(shrunk4k);
}

static void CheckHeapAfterMappingReuse() {
    constexpr std::size_t bytes = 0x30000;
    auto* pointer = static_cast<unsigned char*>(GuestHeap::GuestHeapAllocate_nid_postfix(bytes));
    std::memset(pointer, 0x5a, bytes);
    Require(pointer[0] == 0x5a && pointer[bytes - 1] == 0x5a);
    GuestHeap::GuestHeapFree_nid_postfix(pointer);
    pointer = static_cast<unsigned char*>(GuestHeap::GuestHeapAllocate_nid_postfix(bytes));
    std::memset(pointer, 0xa5, bytes);
    Require(pointer[0] == 0xa5 && pointer[bytes - 1] == 0xa5);
    GuestHeap::GuestHeapFree_nid_postfix(pointer);
}

#ifdef _WIN32
static int g_accessViolations = 0;

static LONG WINAPI CountAccessViolations(EXCEPTION_POINTERS* info) {
    if (info->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION) ++g_accessViolations;
    return EXCEPTION_CONTINUE_SEARCH;
}
#endif

static void CheckSingleDirectMappingTracksWritesWithoutFaults() {
#ifdef _WIN32
    constexpr std::size_t page = 0x4000;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 4, 0, 0, &phys) == 0);
    void* mapped = nullptr;
    Require(sceKernelMapDirectMemory(&mapped, page * 4, 3, 0, phys, 0) == 0);
    const auto collect = [](void* address, std::size_t bytes) {
        std::array<void*, 32> pages{};
        std::size_t count = pages.size();
        Require(GuestArena::GuestArenaCollectWrites_nid_postfix(reinterpret_cast<std::uintptr_t>(address), bytes, pages.data(), &count, true));
        return count;
    };
    auto* bytes = static_cast<volatile unsigned char*>(mapped);
    Require(collect(mapped, page * 4) == 16);
    Require(collect(mapped, page * 4) == 0);
    void* const handler = AddVectoredExceptionHandler(1, CountAccessViolations);
    Require(handler != nullptr);
    bytes[page + 0x1000] = 7;
    bytes[page * 3] = 9;
    Require(RemoveVectoredExceptionHandler(handler) != 0);
    Require(g_accessViolations == 0);
    Require(collect(mapped, page * 4) == 2);
    Require(collect(mapped, page * 4) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(static_cast<unsigned char*>(mapped) + page * 2), page) == 0);
    Require(bytes[page + 0x1000] == 7 && bytes[page * 3] == 9);
    bytes[0] = 5;
    Require(collect(mapped, page * 2) != 0);
    Require(collect(mapped, page * 2) == 0);
    void* second = nullptr;
    Require(sceKernelMapDirectMemory(&second, page, 3, 0, phys + page, 0) == 0);
    Require(static_cast<unsigned char*>(second)[0x1000] == 7);
    static_cast<volatile unsigned char*>(second)[0x1001] = 11;
    Require(bytes[page + 0x1001] == 11);
    Require(collect(mapped, page * 2) != 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(second), page) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), page * 2) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(static_cast<unsigned char*>(mapped) + page * 3), page) == 0);
    void* again = nullptr;
    Require(sceKernelMapDirectMemory(&again, page * 4, 3, 0, phys, 0) == 0);
    const auto* data = static_cast<const unsigned char*>(again);
    Require(data[0] == 5 && data[page + 0x1000] == 7 && data[page + 0x1001] == 11 && data[page * 2] == 0 && data[page * 3] == 9);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(again), page * 4) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page * 4) == 0);
#endif
}

static void CheckLargeResidentWritesDoNotFault() {
#ifdef _WIN32
    constexpr std::size_t bytes = 0x200000;
    std::int64_t physical = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, bytes, 0, 0, &physical) == 0);
    void* mapped = nullptr;
    Require(sceKernelMapDirectMemory(&mapped, bytes, 3, 0, physical, bytes) == 0);
    const auto collect = [&] {
        std::array<void*, bytes / 4096> pages{};
        std::size_t count = pages.size();
        Require(GuestArena::GuestArenaCollectWrites_nid_postfix(reinterpret_cast<std::uintptr_t>(mapped), bytes, pages.data(), &count, true));
        return count;
    };
    Require(collect() == bytes / 4096);
    Require(collect() == 0 && collect() == 0);
    const bool armed = std::getenv("APS5_ARM_RESIDENT") != nullptr;
    const DWORD settled = armed ? PAGE_READONLY : PAGE_READWRITE;
    MEMORY_BASIC_INFORMATION memory{};
    Require(VirtualQuery(mapped, &memory, sizeof(memory)) == sizeof(memory) && memory.Protect == settled);
    auto* data = static_cast<unsigned char*>(mapped);
    const auto path = std::filesystem::path("anyps5-resident-read-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".bin");
    const std::vector<char> input(65536, 89);
    {
        std::ofstream stream(path, std::ios::binary);
        stream.write(input.data(), static_cast<std::streamsize>(input.size()));
    }
    const int fd = sceKernelOpen(path.string().c_str(), SCE_KERNEL_O_RDONLY, 0);
    Require(fd >= 0);
    Require(sceKernelPread(fd, mapped, input.size(), 0) == static_cast<std::int64_t>(input.size()));
    Require(data[0] == 89 && data[input.size() - 1] == 89);
    Require(collect() == input.size() / 4096 && collect() == 0);
    Require(sceKernelRead(fd, data + input.size(), input.size()) == static_cast<std::int64_t>(input.size()));
    Require(data[input.size()] == 89 && data[input.size() * 2 - 1] == 89);
    Require(collect() == input.size() / 4096 && collect() == 0);
    Require(sceKernelClose(fd) == 0);
    std::filesystem::remove(path);
    {
        GuestArena::HostImportAccess access(mapped, bytes);
        Require(VirtualQuery(mapped, &memory, sizeof(memory)) == sizeof(memory) && memory.Protect == PAGE_READWRITE);
        Require(collect() == 0 && collect() == 0);
        Require(VirtualQuery(mapped, &memory, sizeof(memory)) == sizeof(memory) && memory.Protect == PAGE_READWRITE);
        data[17] = 3;
        Require(collect() == 1 && collect() == 0);
    }
    for (unsigned int round = 0; round < 16; ++round) Require(collect() == 0);
    Require(VirtualQuery(mapped, &memory, sizeof(memory)) == sizeof(memory) && memory.Protect == settled);
    const auto before = g_accessViolations;
    const auto handler = AddVectoredExceptionHandler(1, CountAccessViolations);
    Require(handler != nullptr);
    for (unsigned int round = 0; round < 16; ++round) {
        for (std::size_t at = 0; at < bytes; at += 4096) static_cast<volatile unsigned char*>(mapped)[at] = static_cast<unsigned char>(round);
        Require(collect() == bytes / 4096 && collect() == 0);
    }
    Require(RemoveVectoredExceptionHandler(handler));
    Require(g_accessViolations == before + (armed ? 1u : 0u));
    Require(VirtualQuery(mapped, &memory, sizeof(memory)) == sizeof(memory) && memory.Protect == PAGE_READWRITE);
    Require(mprotect_nid_postfix(mapped, bytes, 1) == 0);
    Require(collect() == 0 && collect() == 0);
    Require(mprotect_nid_postfix(mapped, bytes, 3) == 0);
    data[0x10000] = 97;
    Require(collect() == 1 && collect() == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), bytes) == 0);
    Require(sceKernelReleaseDirectMemory(physical, bytes) == 0);
#endif
}

static void CheckImportAccessDoesNotInventSharedWrites() {
#ifdef _WIN32
    constexpr std::size_t bytes = 0x100000;
    std::int64_t physical = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, bytes, 0, 0, &physical) == 0);
    void* first = nullptr;
    void* second = nullptr;
    Require(sceKernelMapDirectMemory(&first, bytes, 3, 0, physical, 0) == 0);
    Require(sceKernelMapDirectMemory(&second, bytes, 3, 0, physical, 0) == 0);
    const auto collect = [&](void* pointer) {
        std::array<void*, bytes / 4096> pages{};
        std::size_t count = pages.size();
        Require(GuestArena::GuestArenaCollectWrites_nid_postfix(reinterpret_cast<std::uintptr_t>(pointer), bytes, pages.data(), &count, true));
        return count;
    };
    collect(first);
    collect(second);
    for (unsigned int round = 0; round < 16; ++round) {
        {
            GuestArena::HostImportAccess access(first, bytes);
            Require(collect(first) == 0 && collect(second) == 0);
        }
        Require(collect(first) == 0 && collect(second) == 0);
    }
    {
        GuestArena::HostImportAccess access(first, bytes);
        static_cast<volatile unsigned char*>(first)[4097] = 73;
        Require(collect(first) == 1 && collect(second) == 1);
    }
    Require(static_cast<unsigned char*>(second)[4097] == 73);
    Require(collect(first) == 0 && collect(second) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(first), bytes) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(second), bytes) == 0);
    Require(sceKernelReleaseDirectMemory(physical, bytes) == 0);
#endif
}

static void CheckResidentCollectPreservesPartialWrites() {
#ifdef _WIN32
    constexpr std::size_t bytes = 0x210000;
    constexpr std::size_t small = 0x1000;
    std::int64_t physical = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, bytes, 0, 0, &physical) == 0);
    void* mapped = nullptr;
    Require(sceKernelMapDirectMemory(&mapped, bytes, 3, 0, physical, 0x200000) == 0);
    const auto address = reinterpret_cast<std::uintptr_t>(mapped);
    const auto collect = [&](std::size_t offset, std::size_t length, std::size_t capacity, bool clear, bool armed) {
        unsigned char sentinel = 0;
        std::vector<void*> pages(capacity + 2, &sentinel);
        std::size_t count = capacity;
        const auto function = armed ? &GuestArena::GuestArenaCollectArmedWrites_nid_postfix : &GuestArena::GuestArenaCollectWrites_nid_postfix;
        Require(function(address + offset, length, pages.data() + 1, &count, clear));
        Require(count <= capacity && pages.front() == &sentinel && pages.back() == &sentinel);
        std::vector<std::uintptr_t> found;
        for (std::size_t at = 0; at < count; ++at) found.push_back(reinterpret_cast<std::uintptr_t>(pages[at + 1]) - address);
        return found;
    };
    Require(collect(0, bytes, 0, true, false).empty());
    Require(collect(0, bytes, bytes / small, true, false).size() == bytes / small);
    Require(collect(0, bytes, bytes / small, true, true).empty());
    auto* data = static_cast<volatile unsigned char*>(mapped);
    data[3] = 1;
    data[small + 8] = 2;
    data[0x200000 + 9] = 3;
    Require(collect(0, bytes, 0, true, false).empty());
    Require(collect(1, small - 1, 1, false, true) == std::vector<std::uintptr_t>{1});
    Require(collect(0, small, 1, false, false) == std::vector<std::uintptr_t>{0});
    Require(collect(0, small, 1, true, true) == std::vector<std::uintptr_t>{0});
    Require(collect(0, small, 1, true, false).empty());
    Require(collect(small, bytes - small, 1, true, false) == std::vector<std::uintptr_t>{small});
    Require(collect(small * 2, bytes - small * 2, bytes / small, true, true) == std::vector<std::uintptr_t>{0x200000});
    Require(collect(0, bytes, bytes / small, true, false).empty());
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), bytes) == 0);
    Require(sceKernelReleaseDirectMemory(physical, bytes) == 0);
#endif
}

static void CheckResidentCollectionDuringHostWrites() {
#ifdef _WIN32
    constexpr std::size_t bytes = 0x100000;
    constexpr std::size_t small = 0x1000;
    std::int64_t physical = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, bytes, 0, 0, &physical) == 0);
    void* mapped = nullptr;
    Require(sceKernelMapDirectMemory(&mapped, bytes, 3, 0, physical, 0x200000) == 0);
    auto* data = static_cast<unsigned char*>(mapped);
    const auto address = reinterpret_cast<std::uintptr_t>(mapped);
    const auto collect = [&] {
        std::array<void*, bytes / small> pages{};
        std::size_t count = pages.size();
        Require(GuestArena::GuestArenaCollectWrites_nid_postfix(address, bytes, pages.data(), &count, true));
        return std::vector<void*>(pages.begin(), pages.begin() + count);
    };
    collect();
    Require(collect().empty());
    Require(GuestArena::GuestArenaBeginHostWrite_nid_postfix(data + small, small));
    data[small + 7] = 1;
    Require(collect() == std::vector<void*>{data + small});
    data[small + 8] = 2;
    GuestArena::GuestArenaEndHostWrite_nid_postfix(data + small, small);
    Require(collect() == std::vector<void*>{data + small});
    Require(collect().empty());
    GuestArena::GuestArenaPinWritable_nid_postfix(data + small * 2, small);
    collect();
    static_cast<volatile unsigned char*>(mapped)[small * 2 + 9] = 3;
    Require(collect() == std::vector<void*>{data + small * 2});
    GuestArena::GuestArenaUnpinWritable_nid_postfix(data + small * 2, small);
    collect();
    std::atomic<unsigned int> written{0};
    std::atomic<unsigned int> consumed{0};
    std::thread writer([&] {
        for (unsigned int round = 1; round <= 128; ++round) {
            while (consumed.load(std::memory_order_acquire) != round - 1) std::this_thread::yield();
            static_cast<volatile unsigned char*>(mapped)[small * 3 + 7] = static_cast<unsigned char>(round);
            written.store(round, std::memory_order_release);
        }
    });
    for (unsigned int round = 1; round <= 128; ++round) {
        const auto racingPages = collect();
        while (written.load(std::memory_order_acquire) != round) std::this_thread::yield();
        const auto pages = collect();
        Require(std::find(pages.begin(), pages.end(), data + small * 3) != pages.end() || std::find(racingPages.begin(), racingPages.end(), data + small * 3) != racingPages.end());
        Require(data[small * 3 + 7] == static_cast<unsigned char>(round));
        Require(collect().empty());
        consumed.store(round, std::memory_order_release);
    }
    writer.join();
    void* alias = nullptr;
    Require(sceKernelMapDirectMemory(&alias, 0x4000, 3, 0, physical, 0) == 0);
    collect();
    static_cast<volatile unsigned char*>(alias)[small + 11] = 4;
    Require(data[small + 11] == 4);
    const auto pages = collect();
    Require(std::find(pages.begin(), pages.end(), data + small) != pages.end());
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(alias), 0x4000) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), bytes) == 0);
    Require(sceKernelReleaseDirectMemory(physical, bytes) == 0);
#endif
}

static void CheckReleaseKeepsPhysicalUntilViewsUnmapped(decltype(&sceKernelReleaseDirectMemory) release) {
    constexpr std::size_t page = 0x4000;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 4, 0, 0, &phys) == 0);
    void* mapped = nullptr;
    Require(sceKernelMapDirectMemory(&mapped, page * 4, 3, 0, phys, 0) == 0);
    auto lease = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
    Require(std::count_if(lease.begin(), lease.end(), [&](const auto& range) { return range->address == reinterpret_cast<std::uintptr_t>(mapped); }) == 1);
    std::atomic<bool> started{false};
    std::atomic<bool> finished{false};
    std::thread releaser([&] {
        started = true;
        Require(release(phys, page * 4) == 0);
        finished = true;
    });
    while (!started) std::this_thread::yield();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    Require(!finished);
    std::int64_t again = 0;
    Require(sceKernelAllocateDirectMemory(phys, phys + static_cast<std::int64_t>(page * 4), page * 4, 0, 0, &again) != 0);
    lease.clear();
    releaser.join();
    Require(finished);
    Require(sceKernelAllocateDirectMemory(phys, phys + static_cast<std::int64_t>(page * 4), page * 4, 0, 0, &again) == 0 && again == phys);
    Require(sceKernelReleaseDirectMemory(again, page * 4) == 0);
}

static void CheckConcurrentCheckedReleasesUnmapViewsOnce() {
    constexpr std::size_t page = 0x4000;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 4, 0, 0, &phys) == 0);
    void* mapped = nullptr;
    Require(sceKernelMapDirectMemory(&mapped, page * 4, 3, 0, phys, 0) == 0);
    auto lease = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
    std::atomic<int> started{0};
    int results[2] = {-1, -1};
    std::thread releasers[2];
    for (int index = 0; index < 2; index++) {
        releasers[index] = std::thread([&, index] {
            started++;
            results[index] = sceKernelCheckedReleaseDirectMemory(phys, page * 4);
        });
    }
    while (started != 2) std::this_thread::yield();
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    lease.clear();
    for (auto& releaser : releasers) releaser.join();
    Require((results[0] == 0 && results[1] == SCE_KERNEL_ERROR_ENOENT) || (results[0] == SCE_KERNEL_ERROR_ENOENT && results[1] == 0));
    std::int64_t again = 0;
    Require(sceKernelAllocateDirectMemory(phys, phys + static_cast<std::int64_t>(page * 4), page * 4, 0, 0, &again) == 0 && again == phys);
    Require(sceKernelReleaseDirectMemory(again, page * 4) == 0);
}

static void CheckReleaseExcludesMappingsAndAllocations() {
    constexpr std::size_t page = 0x4000;
    std::int64_t first = 0;
    std::int64_t third = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 4, 0, 0, &first) == 0);
    Require(sceKernelAllocateDirectMemory(first + static_cast<std::int64_t>(page * 8), 0x7fffffffffll, page, 0, 0, &third) == 0 && third == first + static_cast<std::int64_t>(page * 8));
    void* mapped = nullptr;
    Require(sceKernelMapDirectMemory(&mapped, page * 4, 3, 0, first, 0) == 0);
    auto lease = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
    int result = -1;
    std::thread releaser([&] { result = sceKernelReleaseDirectMemory(first, page * 9); });
    const auto begin = static_cast<std::uint64_t>(first);
    std::uint64_t claimEnd = 0;
    while (!DirectMemoryReleaseClaimed(begin, begin + page, &claimEnd)) std::this_thread::yield();
    Require(claimEnd == begin + page * 9);
    int aliasResult = -1;
    int fixedResult = -1;
    int holeResult = -1;
    std::atomic<bool> attempted{false};
    std::thread attempts([&] {
        void* alias = nullptr;
        aliasResult = sceKernelMapDirectMemory(&alias, page, 3, 0, first + static_cast<std::int64_t>(page), 0);
        void* fixed = static_cast<unsigned char*>(mapped) + page;
        fixedResult = sceKernelMapDirectMemory(&fixed, page, 3, 0x10, first + static_cast<std::int64_t>(page), 0);
        std::int64_t hole = -1;
        holeResult = sceKernelAllocateDirectMemory(first + static_cast<std::int64_t>(page * 4), first + static_cast<std::int64_t>(page * 8), page, 0, 0, &hole);
        attempted = true;
    });
    for (int waited = 0; waited < 200 && !attempted; ++waited) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    const bool finished = attempted;
    lease.clear();
    attempts.join();
    releaser.join();
    Require(finished && aliasResult == SCE_KERNEL_ERROR_ENOMEM && fixedResult == SCE_KERNEL_ERROR_ENOMEM && holeResult == SCE_KERNEL_ERROR_EAGAIN);
    Require(result == 0);
    std::int64_t hole = -1;
    Require(sceKernelAllocateDirectMemory(first, first + static_cast<std::int64_t>(page * 9), page * 9, 0, 0, &hole) == 0 && hole == first);
    Require(sceKernelReleaseDirectMemory(hole, page * 9) == 0);
}

struct ReleaseDuringMap {
    std::int64_t phys = 0;
    std::size_t bytes = 0;
    GuestAllocations::Lease lease;
    std::thread releaser;
    std::atomic<int> result{-1};
    bool claimedDuringMap = false;
};

static ReleaseDuringMap* releaseDuringMap = nullptr;

static bool ReleaseWhileTheMapWaits(std::uintptr_t, std::size_t) {
    auto& state = *releaseDuringMap;
    if (!state.releaser.joinable()) {
        state.releaser = std::thread([&state] { state.result = sceKernelReleaseDirectMemory(state.phys, state.bytes); });
        const auto first = static_cast<std::uint64_t>(state.phys);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(200);
        while (!(state.claimedDuringMap = DirectMemoryReleaseClaimed(first, first + state.bytes, nullptr)) && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
    }
    state.lease.clear();
    return true;
}

static void CheckFixedMapRacingAReleaseKeepsItsDestination() {
    constexpr std::size_t page = 0x4000;
    for (const bool partial : {true, false}) {
        std::int64_t kept = 0;
        std::int64_t released = 0;
        Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 2, 0, 0, &kept) == 0);
        Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 2, 0, 0, &released) == 0);
        void* destination = nullptr;
        Require(sceKernelMapDirectMemory(&destination, page * 2, 3, 0, kept, 0) == 0);
        if (partial) Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(destination) + page, page) == 0);
        static_cast<volatile unsigned char*>(destination)[5] = 0x5a;
        ReleaseDuringMap state;
        state.phys = released;
        state.bytes = page * 2;
        state.lease = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
        releaseDuringMap = &state;
        GuestAllocations::GuestAllocationsSetPinWaiter_nid_postfix(&ReleaseWhileTheMapWaits);
        int mapResult = -1;
        bool threw = false;
        void* fixed = destination;
        try {
            mapResult = sceKernelMapDirectMemory(&fixed, page * 2, 3, 0x10, released, 0);
        } catch (const std::exception&) {
            threw = true;
        }
        GuestAllocations::GuestAllocationsSetPinWaiter_nid_postfix(nullptr);
        state.lease.clear();
        Require(state.releaser.joinable());
        state.releaser.join();
        releaseDuringMap = nullptr;
        Require(!threw && !state.claimedDuringMap);
        Require(mapResult == 0 && fixed == destination && state.result == 0);
        VirtualQueryInfo info{};
        Require(sceKernelVirtualQuery(destination, 0, &info, sizeof(info)) != 0 || !info.is_direct);
        void* again = nullptr;
        Require(sceKernelMapDirectMemory(&again, page * 2, 3, 0, kept, 0) == 0);
        Require(static_cast<volatile unsigned char*>(again)[5] == 0x5a);
        Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(again), page * 2) == 0);
        Require(sceKernelReleaseDirectMemory(kept, page * 2) == 0);
    }
}

struct ReallocationBeforeRetype {
    std::int64_t phys;
    std::size_t bytes;
    int type;
    std::thread worker;
    std::atomic<bool> done{false};
    int released = -1;
    int allocated = -1;
    std::int64_t again = -1;
};

static ReallocationBeforeRetype* reallocationBeforeRetype = nullptr;

static void ReallocateBeforeTheRetype() {
    auto* state = reallocationBeforeRetype;
    if (state == nullptr || state->worker.joinable()) return;
    state->worker = std::thread([state] {
        state->released = sceKernelReleaseDirectMemory(state->phys, state->bytes);
        state->allocated = sceKernelAllocateDirectMemory(state->phys, state->phys + static_cast<std::int64_t>(state->bytes), state->bytes, 0, state->type, &state->again);
        state->done = true;
    });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(200);
    while (!state->done && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
}

static void CheckMtypeprotectLeavesAReplacementAllocation() {
    constexpr std::size_t page = 0x4000;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page, 0, 3, &phys) == 0);
    void* mapped = nullptr;
    Require(sceKernelMapDirectMemory(&mapped, page, 3, 0, phys, 0) == 0);
    ReallocationBeforeRetype state{phys, page, 5};
    reallocationBeforeRetype = &state;
    DirectMemoryPauseBeforeRetypeForTest(&ReallocateBeforeTheRetype);
    const int retyped = sceKernelMtypeprotect(mapped, page, 4, 3);
    DirectMemoryPauseBeforeRetypeForTest(nullptr);
    reallocationBeforeRetype = nullptr;
    Require(state.worker.joinable());
    state.worker.join();
    Require(retyped == 0 && state.released == 0 && state.allocated == 0 && state.again == phys);
    int type = -1;
    std::int64_t start = -1;
    std::int64_t end = -1;
    Require(sceKernelGetDirectMemoryType(phys, &type, &start, &end) == 0 && type == 5 && start == phys && end == phys + static_cast<std::int64_t>(page));
    Require(sceKernelReleaseDirectMemory(state.again, page) == 0);
}

static void RunUntilDoneOrBlocked(std::thread& worker, const std::function<void()>& call) {
    struct Progress {
        std::atomic<bool> entered{false};
        std::atomic<bool> done{false};
    };
    const auto progress = std::make_shared<Progress>();
    worker = std::thread([progress, call] {
        progress->entered = true;
        call();
        progress->done = true;
    });
    while (!progress->entered) std::this_thread::yield();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(200);
    while (!progress->done && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
}

struct ProtectionDuringMap {
    void* target;
    std::size_t bytes;
    int type;
    int protection;
    std::thread worker;
    bool started = false;
    int result = -1;
};

static ProtectionDuringMap* protectionDuringMap = nullptr;

static void ProtectBeforeTheMapSetsItsType() {
    auto* state = protectionDuringMap;
    if (std::exchange(state->started, true)) return;
    RunUntilDoneOrBlocked(state->worker, [state] { state->result = sceKernelMtypeprotect(state->target, state->bytes, state->type, state->protection); });
}

static void CheckMapDirectMemory2TypeAgainstMtypeprotect() {
    constexpr std::size_t page = 0x4000;
    constexpr int fixed = 0x10;
    constexpr int mapType = 3;
    constexpr int mapProtection = 3;
    constexpr int laterType = 5;
    constexpr int laterProtection = 1;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page, 0, 0, &phys) == 0);
    void* target = nullptr;
    Require(sceKernelReserveVirtualRange(&target, page, 0, 0) == 0);
    ProtectionDuringMap state{target, page, laterType, laterProtection};
    protectionDuringMap = &state;
    DirectMemoryPauseBeforeRetypeForTest(&ProtectBeforeTheMapSetsItsType);
    void* mapped = target;
    const int result = sceKernelMapDirectMemory2(&mapped, page, mapType, mapProtection, fixed, phys, 0);
    if (state.worker.joinable()) state.worker.join();
    DirectMemoryPauseBeforeRetypeForTest(nullptr);
    protectionDuringMap = nullptr;
    Require(state.started && result == 0 && mapped == target && state.result == 0);
    VirtualQueryInfo info{};
    Require(sceKernelVirtualQuery(target, 0, &info, sizeof(info)) == 0 && info.is_direct);
    Require((info.memory_type == laterType && info.protection == laterProtection) || (info.memory_type == mapType && info.protection == mapProtection));
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(target), page) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page) == 0);
}

struct MapDuringProtection {
    void* target;
    std::size_t bytes;
    int type;
    int protection;
    std::int64_t phys;
    std::thread worker;
    bool started = false;
    int result = -1;
};

static MapDuringProtection* mapDuringProtection = nullptr;

static void ReplaceTheMapBeforeItsRetype() {
    constexpr int fixed = 0x10;
    auto* state = mapDuringProtection;
    if (std::exchange(state->started, true)) return;
    RunUntilDoneOrBlocked(state->worker, [state] {
        void* mapped = state->target;
        state->result = sceKernelMapDirectMemory2(&mapped, state->bytes, state->type, state->protection, fixed, state->phys, 0);
    });
}

static void CheckMtypeprotectLeavesAReplacementMap() {
    constexpr std::size_t page = 0x4000;
    constexpr int protectedType = 5;
    constexpr int protectedProtection = 1;
    constexpr int mapType = 3;
    constexpr int mapProtection = 3;
    std::int64_t before = 0;
    std::int64_t after = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page, 0, 0, &before) == 0);
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page, 0, 0, &after) == 0);
    void* target = nullptr;
    Require(sceKernelMapDirectMemory(&target, page, 3, 0, before, 0) == 0);
    MapDuringProtection state{target, page, mapType, mapProtection, after};
    mapDuringProtection = &state;
    DirectMemoryPauseBeforeRetypeForTest(&ReplaceTheMapBeforeItsRetype);
    const int result = sceKernelMtypeprotect(target, page, protectedType, protectedProtection);
    if (state.worker.joinable()) state.worker.join();
    DirectMemoryPauseBeforeRetypeForTest(nullptr);
    mapDuringProtection = nullptr;
    Require(state.started && result == 0 && state.result == 0);
    VirtualQueryInfo info{};
    Require(sceKernelVirtualQuery(target, 0, &info, sizeof(info)) == 0 && info.is_direct);
    Require(info.memory_type == mapType && info.protection == mapProtection);
    int type = -1;
    std::int64_t start = -1;
    std::int64_t end = -1;
    Require(sceKernelGetDirectMemoryType(before, &type, &start, &end) == 0 && type == protectedType);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(target), page) == 0);
    Require(sceKernelReleaseDirectMemory(before, page) == 0);
    Require(sceKernelReleaseDirectMemory(after, page) == 0);
}

static double ReleaseSecondsOfScatteredViews(std::size_t views) {
    constexpr std::size_t page = 0x4000;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * views, 0, 0, &phys) == 0);
    void* reserved = nullptr;
    Require(sceKernelReserveVirtualRange(&reserved, page * views * 2, 0, 0) == 0);
    for (std::size_t view = 0; view < views; ++view) {
        void* at = static_cast<unsigned char*>(reserved) + page * view * 2;
        Require(sceKernelMapDirectMemory(&at, page, 3, 0x10, phys + static_cast<std::int64_t>(page * view), 0) == 0);
    }
    const auto begin = std::chrono::steady_clock::now();
    Require(sceKernelReleaseDirectMemory(phys, page * views) == 0);
    const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - begin;
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(reserved), page * views * 2) == 0);
    return elapsed.count();
}

static void CheckReleaseOfManyViewsScalesLinearly() {
    const auto fastest = [](std::size_t views) {
        double best = std::numeric_limits<double>::max();
        for (int round = 0; round < 3; ++round) best = std::min(best, ReleaseSecondsOfScatteredViews(views));
        return best;
    };
    const auto few = fastest(128);
    const auto many = fastest(2048);
    if (many >= few * 64) std::fprintf(stderr, "releasing 2048 scattered views took %.6f s, 128 took %.6f s\n", many, few);
    Require(many < few * 64);
}

static void CheckSecondDirectMappingWaitsForLeases() {
#ifdef _WIN32
    constexpr std::size_t page = 0x4000;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 4, 0, 0, &phys) == 0);
    void* mapped = nullptr;
    Require(sceKernelMapDirectMemory(&mapped, page * 4, 3, 0, phys, 0) == 0);
    auto lease = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
    Require(std::count_if(lease.begin(), lease.end(), [&](const auto& range) { return range->address == reinterpret_cast<std::uintptr_t>(mapped); }) == 1);
    std::atomic<bool> released{false};
    std::thread holder([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        released = true;
        lease.clear();
    });
    void* second = nullptr;
    Require(sceKernelMapDirectMemory(&second, page, 3, 0, phys + page, 0) == 0);
    Require(released);
    holder.join();
    static_cast<volatile unsigned char*>(second)[8] = 3;
    Require(static_cast<unsigned char*>(mapped)[page + 8] == 3);
    static_cast<volatile unsigned char*>(mapped)[page * 2 + 8] = 4;
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(second), page) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), page * 4) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page * 4) == 0);
#endif
}

static GuestAllocations::Lease pinHolder;

static bool PinWaiterTakesANewLease(std::uintptr_t, std::size_t) {
    pinHolder = GuestAllocations::GuestAllocationsAcquireAll_nid_postfix();
    return true;
}

static void CheckPinnedRangeIsLeftOutOfNewLeases() {
    constexpr std::size_t page = 0x4000;
    const auto failed = reinterpret_cast<void*>(static_cast<std::uintptr_t>(-1));
    void* raw = mmap_nid_postfix(nullptr, page * 2, 3, 0x1002, -1, 0);
    Require(raw != failed);
    const auto holds = [&] {
        return std::count_if(pinHolder.begin(), pinHolder.end(), [&](const auto& range) { return range->address == reinterpret_cast<std::uintptr_t>(raw); }) == 1;
    };
    pinHolder = GuestAllocations::GuestAllocationsAcquireAll_nid_postfix();
    Require(holds());
    GuestAllocations::GuestAllocationsSetPinWaiter_nid_postfix(PinWaiterTakesANewLease);
    bool unmapped = false;
    try {
        unmapped = munmap_nid_postfix(raw, page * 2) == 0;
    } catch (const std::exception&) {
    }
    GuestAllocations::GuestAllocationsSetPinWaiter_nid_postfix(nullptr);
    Require(unmapped);
    Require(!holds());
    pinHolder.clear();
    void* again = mmap_nid_postfix(nullptr, page, 3, 0x1002, -1, 0);
    Require(again != failed);
    auto lease = GuestAllocations::GuestAllocationsAcquireAll_nid_postfix();
    Require(std::count_if(lease.begin(), lease.end(), [&](const auto& range) { return range->address == reinterpret_cast<std::uintptr_t>(again); }) == 1);
    lease.clear();
    Require(munmap_nid_postfix(again, page) == 0);
}

#ifdef _WIN32
static void RequireResidentMapping(const void* address) {
    MEMORY_BASIC_INFORMATION info{};
    Require(VirtualQuery(address, &info, sizeof(info)) == sizeof(info));
    Require(info.State == MEM_COMMIT && info.Type == MEM_PRIVATE);
}
#endif

using HeldRanges = std::vector<std::shared_ptr<const GuestAllocations::Range>>;

struct NeighbourPin {
    std::uint64_t source = 0;
    std::uint64_t neighbour = 0;
    HeldRanges held;
    int rounds = 0;
};

static NeighbourPin* neighbourPin = nullptr;

static HeldRanges RangesAt(const GuestAllocations::Lease& lease, std::uint64_t address) {
    HeldRanges held;
    for (const auto& range : lease) {
        if (address >= range->address && address < range->address + range->bytes) held.push_back(range);
    }
    return held;
}

static HeldRanges LeaseRangeAt(std::uint64_t address) {
    return RangesAt(GuestAllocations::GuestAllocationsAcquire_nid_postfix(), address);
}

static bool LeaseBothSidesEveryRound(std::uintptr_t, std::size_t) {
    auto& state = *neighbourPin;
    ++state.rounds;
    state.held = LeaseRangeAt(state.source);
    const auto more = LeaseRangeAt(state.neighbour);
    state.held.insert(state.held.end(), more.begin(), more.end());
    return true;
}

#ifdef _WIN32
static bool MovePinToTheRunNeighbour(std::uintptr_t, std::size_t) {
    auto& state = *neighbourPin;
    state.held = state.rounds++ == 0 ? LeaseRangeAt(state.neighbour) : HeldRanges{};
    return true;
}
#endif

static void CheckFixedRemapKeepsTheTargetRunOutOfLeasesDuringTheAliasWait() {
#ifdef _WIN32
    constexpr std::size_t page = 0x4000;
    std::int64_t targetPhys = 0;
    std::int64_t sourcePhys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 2, 0, 0, &targetPhys) == 0);
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page, 0, 0, &sourcePhys) == 0);
    void* target = nullptr;
    void* source = nullptr;
    Require(sceKernelMapDirectMemory(&target, page * 2, 3, 0, targetPhys, 0) == 0);
    Require(sceKernelMapDirectMemory(&source, page, 3, 0, sourcePhys, 0) == 0);
    auto* neighbour = static_cast<unsigned char*>(target) + page;
    Require(sceKernelMprotect(neighbour, page, 1) == 0);
    std::uintptr_t begin = 0;
    std::uintptr_t end = 0;
    Require(GuestArena::GuestArenaResidentSpan_nid_postfix(reinterpret_cast<std::uintptr_t>(target), page, &begin, &end) && begin == reinterpret_cast<std::uintptr_t>(target) && end == begin + page * 2);
    NeighbourPin state;
    state.source = reinterpret_cast<std::uintptr_t>(source);
    state.neighbour = reinterpret_cast<std::uintptr_t>(neighbour);
    state.held = LeaseRangeAt(state.source);
    Require(!state.held.empty());
    neighbourPin = &state;
    GuestAllocations::GuestAllocationsSetPinWaiter_nid_postfix(&MovePinToTheRunNeighbour);
    void* fixed = target;
    const auto result = sceKernelMapDirectMemory(&fixed, page, 3, 0x10, sourcePhys, 0);
    const bool pinnedAfterRemap = !state.held.empty();
    GuestAllocations::GuestAllocationsSetPinWaiter_nid_postfix(nullptr);
    neighbourPin = nullptr;
    state.held.clear();
    Require(result == 0 && fixed == target);
    Require(!pinnedAfterRemap);
    Require(state.rounds == 1);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(target), page * 2) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(source), page) == 0);
    Require(sceKernelReleaseDirectMemory(targetPhys, page * 2) == 0);
    Require(sceKernelReleaseDirectMemory(sourcePhys, page) == 0);
#endif
}

#ifdef _WIN32
static bool KeepThePinOnTheRunNeighbour(std::uintptr_t, std::size_t) {
    auto& state = *neighbourPin;
    if (state.rounds++ == 0) state.held = RangesAt(GuestAllocations::GuestAllocationsAcquireRegistered_nid_postfix(), state.neighbour);
    return false;
}
#endif

static void CheckFailedFixedRemapKeepsTheLeasedNeighbourVisible() {
#ifdef _WIN32
    constexpr std::size_t page = 0x4000;
    std::int64_t targetPhys = 0;
    std::int64_t sourcePhys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 2, 0, 0, &targetPhys) == 0);
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page, 0, 0, &sourcePhys) == 0);
    void* target = nullptr;
    void* source = nullptr;
    Require(sceKernelMapDirectMemory(&target, page * 2, 3, 0, targetPhys, 0) == 0);
    Require(sceKernelMapDirectMemory(&source, page, 3, 0, sourcePhys, 0) == 0);
    auto* neighbour = static_cast<unsigned char*>(target) + page;
    Require(sceKernelMprotect(neighbour, page, 1) == 0);
    NeighbourPin state;
    state.source = reinterpret_cast<std::uintptr_t>(source);
    state.neighbour = reinterpret_cast<std::uintptr_t>(neighbour);
    state.held = LeaseRangeAt(state.source);
    Require(!state.held.empty());
    neighbourPin = &state;
    GuestAllocations::GuestAllocationsSetPinWaiter_nid_postfix(&KeepThePinOnTheRunNeighbour);
    void* fixed = target;
    bool failed = false;
    try {
        sceKernelMapDirectMemory(&fixed, page, 3, 0x10, sourcePhys, 0);
    } catch (const std::runtime_error&) {
        failed = true;
    }
    GuestAllocations::GuestAllocationsSetPinWaiter_nid_postfix(nullptr);
    neighbourPin = nullptr;
    auto current = LeaseRangeAt(state.neighbour);
    const bool sameObject = state.held.size() == 1 && current.size() == 1 && current[0] == state.held[0];
    state.held.clear();
    current.clear();
    Require(failed);
    Require(state.rounds >= 1);
    Require(sameObject);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(target), page * 2) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(source), page) == 0);
    Require(sceKernelReleaseDirectMemory(targetPhys, page * 2) == 0);
    Require(sceKernelReleaseDirectMemory(sourcePhys, page) == 0);
#endif
}

static void CheckFixedMapWhoseAliasWaitFailsKeepsTheOverlap() {
#ifdef _WIN32
    constexpr std::size_t page = 0x4000;
    std::int64_t targetPhys = 0;
    std::int64_t sourcePhys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 2, 0, 0, &targetPhys) == 0);
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 2, 0, 0, &sourcePhys) == 0);
    void* target = nullptr;
    void* source = nullptr;
    Require(sceKernelMapDirectMemory(&target, page * 2, 3, 0, targetPhys, 0) == 0);
    Require(sceKernelMapDirectMemory(&source, page * 2, 3, 0, sourcePhys, 0) == 0);
    static_cast<volatile unsigned char*>(target)[8] = 0x5a;
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(target) + page, page) == 0);
    auto held = LeaseRangeAt(reinterpret_cast<std::uintptr_t>(source));
    Require(!held.empty());
    void* fixed = target;
    bool failed = false;
    try {
        sceKernelMapDirectMemory(&fixed, page * 2, 3, 0x10, sourcePhys, 0);
    } catch (const std::runtime_error&) {
        failed = true;
    }
    held.clear();
    Require(failed);
    MEMORY_BASIC_INFORMATION info{};
    Require(VirtualQuery(target, &info, sizeof(info)) == sizeof(info));
    Require(info.State == MEM_COMMIT);
    Require(static_cast<volatile unsigned char*>(target)[8] == 0x5a);
    Require(LeaseRangeAt(reinterpret_cast<std::uintptr_t>(target)).size() == 1);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(target), page) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(source), page * 2) == 0);
    Require(sceKernelReleaseDirectMemory(targetPhys, page * 2) == 0);
    Require(sceKernelReleaseDirectMemory(sourcePhys, page * 2) == 0);
#endif
}

static void CheckNoOverwriteConflictRefusesWithoutWaitingForAliases() {
#ifdef _WIN32
    constexpr std::size_t page = 0x4000;
    std::int64_t targetPhys = 0;
    std::int64_t sourcePhys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page, 0, 0, &targetPhys) == 0);
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page, 0, 0, &sourcePhys) == 0);
    void* target = nullptr;
    void* source = nullptr;
    Require(sceKernelMapDirectMemory(&target, page, 3, 0, targetPhys, 0) == 0);
    Require(sceKernelMapDirectMemory(&source, page, 3, 0, sourcePhys, 0) == 0);
    auto held = LeaseRangeAt(reinterpret_cast<std::uintptr_t>(source));
    Require(!held.empty());
    void* fixed = target;
    int result = 0;
    bool threw = false;
    try {
        result = sceKernelMapDirectMemory(&fixed, page, 3, 0x90, sourcePhys, 0);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    held.clear();
    Require(!threw);
    Require(result == SCE_KERNEL_ERROR_ENOMEM);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(target), page) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(source), page) == 0);
    Require(sceKernelReleaseDirectMemory(targetPhys, page) == 0);
    Require(sceKernelReleaseDirectMemory(sourcePhys, page) == 0);
#endif
}

#ifdef _WIN32
static unsigned char* MapFlexiblePageGapAndSplitRun(std::int64_t& phys) {
    constexpr std::size_t page = 0x4000;
    void* range = nullptr;
    Require(sceKernelReserveVirtualRange(&range, page * 4, 0, 0) == 0);
    auto* base = static_cast<unsigned char*>(range);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(base), page * 4) == 0);
    void* flexible = base;
    Require(sceKernelMapFlexibleMemory(&flexible, page, 3, 0x10) == 0 && flexible == base);
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 2, 0, 0, &phys) == 0);
    void* run = base + page * 2;
    Require(sceKernelMapDirectMemory(&run, page * 2, 3, 0x10, phys, 0) == 0 && run == base + page * 2);
    Require(sceKernelMprotect(base + page * 3, page, 1) == 0);
    std::uintptr_t begin = 0;
    std::uintptr_t end = 0;
    Require(GuestArena::GuestArenaResidentSpan_nid_postfix(reinterpret_cast<std::uintptr_t>(base), page * 3, &begin, &end));
    Require(begin == reinterpret_cast<std::uintptr_t>(base + page * 2) && end == begin + page * 2);
    return base;
}

template <typename Call>
static void RequireTheCallFinishesWhileWorkersLeaseAcrossTheRunEdge(unsigned char* base, const Call& call) {
    constexpr std::size_t page = 0x4000;
    NeighbourPin state;
    state.source = reinterpret_cast<std::uintptr_t>(base);
    state.neighbour = reinterpret_cast<std::uintptr_t>(base + page * 3);
    state.held = LeaseRangeAt(state.source);
    Require(!state.held.empty());
    neighbourPin = &state;
    GuestAllocations::GuestAllocationsSetPinWaiter_nid_postfix(&LeaseBothSidesEveryRound);
    bool threw = false;
    try {
        call();
    } catch (const std::runtime_error&) {
        threw = true;
    }
    const bool pinnedAfterCall = !state.held.empty();
    GuestAllocations::GuestAllocationsSetPinWaiter_nid_postfix(nullptr);
    neighbourPin = nullptr;
    state.held.clear();
    Require(!threw);
    Require(!pinnedAfterCall);
    Require(state.rounds == 1);
}
#endif

static void CheckMunmapFinishesWhileWorkersLeaseAcrossTheRunEdge() {
#ifdef _WIN32
    constexpr std::size_t page = 0x4000;
    std::int64_t phys = 0;
    auto* base = MapFlexiblePageGapAndSplitRun(phys);
    int result = -1;
    RequireTheCallFinishesWhileWorkersLeaseAcrossTheRunEdge(base, [&] { result = sceKernelMunmap(reinterpret_cast<std::uint64_t>(base), page * 3); });
    Require(result == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(base + page * 3), page) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page * 2) == 0);
#endif
}

static void CheckFixedReservationFinishesWhileWorkersLeaseAcrossTheRunEdge() {
#ifdef _WIN32
    constexpr std::size_t page = 0x4000;
    std::int64_t phys = 0;
    auto* base = MapFlexiblePageGapAndSplitRun(phys);
    void* fixed = base;
    int result = -1;
    RequireTheCallFinishesWhileWorkersLeaseAcrossTheRunEdge(base, [&] { result = sceKernelReserveVirtualRange(&fixed, page * 3, 0x10, 0); });
    Require(result == 0 && fixed == base);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(base), page * 4) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page * 2) == 0);
#endif
}

static unsigned char* MapTwoDirectPagesAroundAGap(std::int64_t& phys) {
    constexpr std::size_t page = 0x4000;
    void* range = nullptr;
    Require(sceKernelReserveVirtualRange(&range, page * 3, 0, 0) == 0);
    auto* first = static_cast<unsigned char*>(range);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(first), page * 3) == 0);
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 2, 0, 0, &phys) == 0);
    void* mapped = first;
    Require(sceKernelMapDirectMemory(&mapped, page, 3, 0x10, phys, 0) == 0 && mapped == first);
    mapped = first + page * 2;
    Require(sceKernelMapDirectMemory(&mapped, page, 3, 0x10, phys + page, 0) == 0 && mapped == first + page * 2);
    return first;
}

static int ProtectionAt(const void* address) {
    VirtualQueryInfo info{};
    Require(sceKernelVirtualQuery(address, 0, &info, sizeof(info)) == 0);
    return info.protection;
}

template <typename Waiter>
static NeighbourPin PinTheSecondSpanAndProtect(unsigned char* first, Waiter waiter, int& result, bool& threw) {
    constexpr std::size_t page = 0x4000;
    NeighbourPin state;
    state.source = reinterpret_cast<std::uintptr_t>(first);
    state.neighbour = reinterpret_cast<std::uintptr_t>(first + page * 2);
    state.held = LeaseRangeAt(state.neighbour);
    Require(!state.held.empty());
    neighbourPin = &state;
    GuestAllocations::GuestAllocationsSetPinWaiter_nid_postfix(waiter);
    try {
        result = sceKernelMprotect(first, page * 3, 1);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    GuestAllocations::GuestAllocationsSetPinWaiter_nid_postfix(nullptr);
    neighbourPin = nullptr;
    return state;
}

static void CheckMprotectFinishesWhileWorkersLeaseEverySpan() {
    constexpr std::size_t page = 0x4000;
    std::int64_t phys = 0;
    auto* first = MapTwoDirectPagesAroundAGap(phys);
    int result = -1;
    bool threw = false;
    auto state = PinTheSecondSpanAndProtect(first, &LeaseBothSidesEveryRound, result, threw);
    const bool pinnedAfterCall = !state.held.empty();
    state.held.clear();
    Require(!threw && result == 0);
    Require(!pinnedAfterCall);
    Require(state.rounds == 1);
    Require(ProtectionAt(first) == 1 && ProtectionAt(first + page * 2) == 1);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(first), page * 3) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page * 2) == 0);
}

static bool KeepTheSecondSpanLeased(std::uintptr_t, std::size_t) {
    ++neighbourPin->rounds;
    return false;
}

static void CheckMprotectWhosePinWaitFailsChangesNoSpan() {
    constexpr std::size_t page = 0x4000;
    std::int64_t phys = 0;
    auto* first = MapTwoDirectPagesAroundAGap(phys);
    int result = -1;
    bool threw = false;
    auto state = PinTheSecondSpanAndProtect(first, &KeepTheSecondSpanLeased, result, threw);
    state.held.clear();
    Require(threw);
    Require(state.rounds >= 1);
    Require(ProtectionAt(first) == 3 && ProtectionAt(first + page * 2) == 3);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(first), page * 3) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page * 2) == 0);
}

static bool UnmapTheFirstSpanWhileTheSecondWaits(std::uintptr_t, std::size_t) {
    auto& state = *neighbourPin;
    if (state.rounds++ == 0) {
        state.held.clear();
        Require(sceKernelMunmap(state.source, 0x4000) == 0);
    }
    return true;
}

static void CheckMprotectRebuildsItsSpansAfterTheWait() {
    constexpr std::size_t page = 0x4000;
    std::int64_t phys = 0;
    auto* first = MapTwoDirectPagesAroundAGap(phys);
    int result = -1;
    bool threw = false;
    auto state = PinTheSecondSpanAndProtect(first, &UnmapTheFirstSpanWhileTheSecondWaits, result, threw);
    state.held.clear();
    Require(state.rounds == 1);
    Require(!threw && result == 0);
    VirtualQueryInfo gone{};
    Require(sceKernelVirtualQuery(first, 0, &gone, sizeof(gone)) != 0);
    Require(ProtectionAt(first + page * 2) == 1);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(first + page * 2), page) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page * 2) == 0);
}

static void CheckReleaseFinishesWhileWorkersLeaseEveryView() {
    constexpr std::size_t page = 0x4000;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page, 0, 0, &phys) == 0);
    void* range = nullptr;
    Require(sceKernelReserveVirtualRange(&range, page * 3, 0, 0) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(range), page * 3) == 0);
    void* first = range;
    void* second = static_cast<unsigned char*>(range) + page * 2;
    Require(sceKernelMapDirectMemory(&first, page, 3, 0x10, phys, 0) == 0 && first == range);
    Require(sceKernelMapDirectMemory(&second, page, 3, 0x10, phys, 0) == 0);
    NeighbourPin state;
    state.source = reinterpret_cast<std::uintptr_t>(first);
    state.neighbour = reinterpret_cast<std::uintptr_t>(second);
    state.held = LeaseRangeAt(state.source);
    Require(!state.held.empty());
    neighbourPin = &state;
    GuestAllocations::GuestAllocationsSetPinWaiter_nid_postfix(&LeaseBothSidesEveryRound);
    int result = -1;
    bool threw = false;
    try {
        result = sceKernelReleaseDirectMemory(phys, page);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    const bool pinnedAfterCall = !state.held.empty();
    GuestAllocations::GuestAllocationsSetPinWaiter_nid_postfix(nullptr);
    neighbourPin = nullptr;
    state.held.clear();
    Require(!threw && result == 0);
    Require(!pinnedAfterCall);
    Require(state.rounds == 1);
    Require(LeaseRangeAt(state.source).empty() && LeaseRangeAt(state.neighbour).empty());
}

static bool UnmapTheTargetTailWhileTheMapWaits(std::uintptr_t, std::size_t) {
    auto& state = *neighbourPin;
    if (state.rounds++ == 0) {
        state.held.clear();
        Require(sceKernelMunmap(state.neighbour, 0x4000) == 0);
    }
    return true;
}

static void CheckFixedSystemFlexibleMapOverAnAllocationShrunkDuringTheWait() {
    constexpr std::size_t page = 0x4000;
    void* range = nullptr;
    Require(sceKernelReserveVirtualRange(&range, page * 2, 0, 0) == 0);
    auto* base = static_cast<unsigned char*>(range);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(base), page * 2) == 0);
    void* flexible = base;
    Require(sceKernelMapFlexibleMemory(&flexible, page * 2, 3, 0x10) == 0 && flexible == base);
    NeighbourPin state;
    state.source = reinterpret_cast<std::uintptr_t>(base);
    state.neighbour = reinterpret_cast<std::uintptr_t>(base + page);
    state.held = LeaseRangeAt(state.source);
    Require(!state.held.empty());
    neighbourPin = &state;
    GuestAllocations::GuestAllocationsSetPinWaiter_nid_postfix(&UnmapTheTargetTailWhileTheMapWaits);
    void* fixed = base;
    int result = -1;
    bool threw = false;
    try {
        result = sceKernelMapNamedSystemFlexibleMemory(&fixed, page * 2, 3, 0x10, "remap");
    } catch (const std::runtime_error&) {
        threw = true;
    }
    GuestAllocations::GuestAllocationsSetPinWaiter_nid_postfix(nullptr);
    neighbourPin = nullptr;
    state.held.clear();
    Require(state.rounds == 1);
    Require(!threw && result == 0 && fixed == base);
    VirtualQueryInfo info{};
    Require(sceKernelVirtualQuery(base + page, 0, &info, sizeof(info)) == 0 && info.protection == 3);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(base), page * 2) == 0);
}

#ifdef _WIN32
static unsigned char* hintTarget = nullptr;

static bool MapIntoTheHintedReservationWhileTheAliasWaits(std::uintptr_t, std::size_t) {
    auto& state = *neighbourPin;
    if (state.rounds++ == 0) {
        state.held.clear();
        Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(hintTarget), 0x4000) == 0);
        void* flexible = hintTarget;
        Require(sceKernelMapFlexibleMemory(&flexible, 0x4000, 3, 0x10) == 0 && flexible == hintTarget);
        hintTarget[0] = 0x5c;
    }
    return true;
}

static bool ReplaceTheAliasWithALeasedMapping(std::uintptr_t, std::size_t) {
    auto& state = *neighbourPin;
    if (state.rounds++ == 0) {
        state.held.clear();
        Require(sceKernelMunmap(state.source, 0x4000) == 0);
        void* reused = reinterpret_cast<void*>(state.source);
        Require(sceKernelMapFlexibleMemory(&reused, 0x4000, 3, 0x10) == 0 && reused == reinterpret_cast<void*>(state.source));
        state.held = RangesAt(GuestAllocations::GuestAllocationsAcquireRegistered_nid_postfix(), state.source);
        Require(!state.held.empty());
    }
    return true;
}
#endif

static void CheckDirectMapStopsWaitingForAnAliasUnmappedDuringTheWait() {
#ifdef _WIN32
    constexpr std::size_t page = 0x4000;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page, 0, 0, &phys) == 0);
    void* alias = nullptr;
    Require(sceKernelMapDirectMemory(&alias, page, 3, 0, phys, 0) == 0);
    NeighbourPin state;
    state.source = reinterpret_cast<std::uintptr_t>(alias);
    state.held = LeaseRangeAt(state.source);
    Require(!state.held.empty());
    neighbourPin = &state;
    GuestAllocations::GuestAllocationsSetPinWaiter_nid_postfix(&ReplaceTheAliasWithALeasedMapping);
    void* mapped = nullptr;
    int result = -1;
    bool threw = false;
    try {
        result = sceKernelMapDirectMemory(&mapped, page, 3, 0, phys, 0);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    GuestAllocations::GuestAllocationsSetPinWaiter_nid_postfix(nullptr);
    neighbourPin = nullptr;
    state.held.clear();
    Require(state.rounds == 1);
    Require(!threw && result == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), page) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(alias), page) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page) == 0);
#endif
}

static void CheckDirectMapHintLeavesAMappingMadeDuringTheAliasWait() {
#ifdef _WIN32
    constexpr std::size_t page = 0x4000;
    void* reserved = nullptr;
    Require(sceKernelReserveVirtualRange(&reserved, page, 0, 0) == 0);
    hintTarget = static_cast<unsigned char*>(reserved);
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page, 0, 0, &phys) == 0);
    void* source = nullptr;
    Require(sceKernelMapDirectMemory(&source, page, 3, 0, phys, 0) == 0);
    NeighbourPin state;
    state.source = reinterpret_cast<std::uintptr_t>(source);
    state.held = LeaseRangeAt(state.source);
    Require(!state.held.empty());
    neighbourPin = &state;
    GuestAllocations::GuestAllocationsSetPinWaiter_nid_postfix(&MapIntoTheHintedReservationWhileTheAliasWaits);
    void* hinted = hintTarget;
    int result = -1;
    bool threw = false;
    try {
        result = sceKernelMapDirectMemory(&hinted, page, 3, 0, phys, 0);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    GuestAllocations::GuestAllocationsSetPinWaiter_nid_postfix(nullptr);
    neighbourPin = nullptr;
    state.held.clear();
    Require(state.rounds == 1);
    Require(!threw && result == 0 && hinted != hintTarget);
    VirtualQueryInfo info{};
    Require(sceKernelVirtualQuery(hintTarget, 0, &info, sizeof(info)) == 0 && info.is_flexible && hintTarget[0] == 0x5c);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(hinted), page) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(hintTarget), page) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(source), page) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page) == 0);
    hintTarget = nullptr;
#endif
}

static void CheckBreakingAResidentRunKeepsConcurrentAccesses() {
#ifdef _WIN32
    constexpr std::size_t page = 0x4000;
    constexpr std::size_t chunk = 0x200000;
    constexpr std::size_t chunks = 4;
    for (int round = 0; round < 20; ++round) {
        const bool unmap = round % 2 != 0;
        std::int64_t phys = 0;
        Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, chunk * chunks, 0, 0, &phys) == 0);
        void* mapped = nullptr;
        Require(sceKernelMapDirectMemory(&mapped, chunk * chunks, 3, 0, phys, 0) == 0);
        RequireResidentMapping(mapped);
        auto* memory = static_cast<volatile unsigned char*>(mapped);
        const auto value = [&](std::size_t at) { return static_cast<unsigned char>((at * 31 + static_cast<std::size_t>(round)) | 1); };
        const auto skipped = [&](std::size_t offset) { return unmap && offset >= page && offset < page * 2; };
        std::atomic<bool> go{false};
        std::atomic<bool> done{false};
        std::atomic<bool> consistent{true};
        std::thread writer([&] {
            while (!go) {}
            for (std::size_t offset = 0; offset < chunk; ++offset) {
                if (skipped(offset)) continue;
                for (std::size_t index = 0; index < chunks; ++index) memory[index * chunk + offset] = value(index * chunk + offset);
            }
        });
        std::thread reader([&] {
            while (!go) {}
            while (!done) {
                for (std::size_t offset = 0; offset < chunk && !done; offset += 61) {
                    if (skipped(offset)) continue;
                    for (std::size_t index = 0; index < chunks; ++index) {
                        const unsigned char seen = memory[index * chunk + offset];
                        if (seen != 0 && seen != value(index * chunk + offset)) consistent = false;
                    }
                }
            }
        });
        std::array<void*, chunks> second{};
        go = true;
        for (std::size_t index = 0; index < chunks; ++index) {
            if (unmap) Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(static_cast<unsigned char*>(mapped) + index * chunk + page), page) == 0);
            else Require(sceKernelMapDirectMemory(&second[index], page, 3, 0, phys + static_cast<std::int64_t>(index * chunk + page), 0) == 0);
        }
        writer.join();
        done = true;
        reader.join();
        Require(consistent);
        for (std::size_t index = 0; index < chunks; ++index) {
            for (std::size_t offset = 0; offset < chunk; ++offset) {
                if (!skipped(offset)) Require(memory[index * chunk + offset] == value(index * chunk + offset));
            }
            if (unmap) continue;
            for (std::size_t offset = 0; offset < page; ++offset) Require(static_cast<unsigned char*>(second[index])[offset] == value(index * chunk + page + offset));
            Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(second[index]), page) == 0);
        }
        for (std::size_t index = 0; index < chunks; ++index) {
            auto* base = static_cast<unsigned char*>(mapped) + index * chunk;
            if (!unmap) {
                Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(base), chunk) == 0);
                continue;
            }
            Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(base), page) == 0);
            Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(base + page * 2), chunk - page * 2) == 0);
        }
        Require(sceKernelReleaseDirectMemory(phys, chunk * chunks) == 0);
    }
#endif
}

static void CheckRemappedDirectMemoryIsChargedOnce() {
#ifdef _WIN32
    constexpr std::size_t bytes = 0x10000000;
    const auto committed = [] {
        struct {
            PROCESS_MEMORY_COUNTERS_EX counters;
            SIZE_T privateWorkingSetSize;
            ULONG64 sharedCommitUsage;
        } info{};
        info.counters.cb = sizeof(info);
        Require(K32GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&info), sizeof(info)) != 0);
        return static_cast<std::int64_t>(info.counters.PrivateUsage) + static_cast<std::int64_t>(info.sharedCommitUsage);
    };
    const auto before = committed();
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, bytes, 0, 0, &phys) == 0);
    void* mapped = nullptr;
    Require(sceKernelMapDirectMemory(&mapped, bytes, 3, 0, phys, 0) == 0);
    RequireResidentMapping(mapped);
    std::memset(mapped, 0xa5, bytes);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), bytes) == 0);
    void* again = nullptr;
    Require(sceKernelMapDirectMemory(&again, bytes, 3, 0, phys, 0) == 0);
    const auto* data = static_cast<const unsigned char*>(again);
    Require(data[0] == 0xa5 && data[bytes / 2] == 0xa5 && data[bytes - 1] == 0xa5);
    Require(committed() - before < static_cast<std::int64_t>(bytes + bytes / 2));
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(again), bytes) == 0);
    Require(sceKernelReleaseDirectMemory(phys, bytes) == 0);
#endif
}

static void CheckResidentMappingBookkeepingStaysSmall() {
#ifdef _WIN32
    constexpr std::size_t page = 0x4000;
    constexpr std::size_t chunk = 0x200000;
    constexpr std::size_t bytes = std::size_t{1} << 30;
    constexpr std::size_t aliased = 0x10000;
    constexpr std::int64_t mebibyte = 1 << 20;
    const auto privateUsage = [] {
        PROCESS_MEMORY_COUNTERS_EX counters{};
        counters.cb = sizeof(counters);
        Require(K32GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof(counters)) != 0);
        return static_cast<std::int64_t>(counters.PrivateUsage);
    };
    std::int64_t warm = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page, 0, 0, &warm) == 0);
    void* warmMapping = nullptr;
    Require(sceKernelMapDirectMemory(&warmMapping, page, 0x33, 0, warm, 0) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(warmMapping), page) == 0);
    Require(sceKernelReleaseDirectMemory(warm, page) == 0);
    const auto before = privateUsage();
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, bytes, chunk, 0, &phys) == 0);
    const auto allocated = privateUsage();
    void* mapped = nullptr;
    Require(sceKernelMapDirectMemory(&mapped, bytes, 0x33, 0, phys, chunk) == 0);
    const auto overhead = privateUsage() - allocated - static_cast<std::int64_t>(bytes);
    std::printf("resident direct mapping bookkeeping: %.2f MiB per GiB mapped\n", static_cast<double>(overhead) / static_cast<double>(mebibyte) / static_cast<double>(bytes >> 30));
    std::fflush(stdout);
    RequireResidentMapping(mapped);
    Require(overhead < 16 * mebibyte * static_cast<std::int64_t>(bytes >> 30));
    auto* memory = static_cast<volatile unsigned char*>(mapped);
    const auto at = chunk * 3 + page * 5;
    for (std::size_t index = 0; index < aliased / page; ++index) memory[at + index * page + 5] = static_cast<unsigned char>(0x11 * (index + 1));
    void* second = nullptr;
    Require(sceKernelMapDirectMemory(&second, aliased, 3, 0, phys + static_cast<std::int64_t>(at), 0) == 0);
    auto* through = static_cast<volatile unsigned char*>(second);
    for (std::size_t index = 0; index < aliased / page; ++index) {
        Require(through[index * page + 5] == 0x11 * (index + 1));
        through[index * page + 6] = static_cast<unsigned char>(0x50 + index);
        Require(memory[at + index * page + 6] == 0x50 + index);
    }
    memory[chunk * 5 + 7] = 0x77;
    auto* alias = static_cast<volatile unsigned char*>(GuestArena::GuestArenaMapAlias_nid_postfix(reinterpret_cast<std::uintptr_t>(mapped) + chunk * 5, chunk));
    Require(alias != nullptr && alias[7] == 0x77);
    alias[chunk - 1] = 0x78;
    Require(memory[chunk * 6 - 1] == 0x78);
    GuestArena::GuestArenaUnmapAlias_nid_postfix(const_cast<unsigned char*>(alias));
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(second), aliased) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), bytes) == 0);
    Require(sceKernelReleaseDirectMemory(phys, bytes) == 0);
    const auto left = privateUsage() - before;
    std::printf("private usage after unmapping and releasing: %+.2f MiB\n", static_cast<double>(left) / static_cast<double>(mebibyte));
    std::fflush(stdout);
    Require(left < 4 * mebibyte);
#endif
}

static void CheckSharedWriteTracking() {
#ifdef _WIN32
    constexpr std::size_t page = 0x4000;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 3, 0, 0, &phys) == 0);
    void* first = nullptr;
    void* second = nullptr;
    Require(sceKernelMapDirectMemory(&first, page * 3, 3, 0, phys, 0) == 0);
    Require(sceKernelMapDirectMemory(&second, page * 3, 3, 0, phys, 0) == 0);
    const auto collect = [](void* address, std::size_t bytes, bool clear = true) {
        std::array<void*, 32> pages{};
        std::size_t count = pages.size();
        Require(GuestArena::GuestArenaCollectWrites_nid_postfix(reinterpret_cast<std::uintptr_t>(address), bytes, pages.data(), &count, clear));
        return count;
    };
    Require(collect(first, page * 3) == 12);
    Require(collect(second, page * 3) == 12);
    Require(collect(first, page * 3) == 0);
    Require(collect(second, page * 3) == 0);
    auto* left = static_cast<volatile unsigned char*>(first);
    auto* right = static_cast<volatile unsigned char*>(second);
    left[page + 5] = 21;
    Require(right[page + 5] == 21);
    Require(collect(first, page * 3, false) == 1);
    Require(collect(first, page * 3, false) == 1);
    Require(collect(first, page * 3) == 1);
    Require(collect(second, page * 3) == 1);
    Require(collect(first, page * 3) == 0);
    right[page * 2] = 42;
    Require(collect(first, page * 3) == 1);
    Require(collect(second, page * 3) == 1);
    Require(collect(second, page * 3) == 0);
    Require(sceKernelMprotect(first, page * 3, 1) == 0);
    collect(first, page * 3);
    collect(second, page * 3);
    right[0] = 63;
    Require(left[0] == 63 && collect(first, page * 3) == 1);
    Require(sceKernelMprotect(first, page * 3, 3) == 0);
    collect(first, page * 3);
    left[0] = 84;
    Require(right[0] == 84 && collect(second, page * 3) != 0);
    void* third = nullptr;
    Require(sceKernelMapDirectMemory(&third, page, 3, 0, phys + page, 0) == 0);
    collect(first, page * 3);
    collect(second, page * 3);
    static_cast<volatile unsigned char*>(third)[0] = 105;
    Require(collect(first, page * 3) == 1 && collect(second, page * 3) == 1);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(third), page) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(first), page * 3) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(second), page * 3) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page * 3) == 0);
#endif
}

static void CheckSharedWritePages() {
#ifdef _WIN32
    constexpr std::size_t page = 0x4000;
    constexpr std::size_t small = 0x1000;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 2, 0, 0, &phys) == 0);
    void* mapped = nullptr;
    Require(sceKernelMapDirectMemory(&mapped, page * 2, 3, 0, phys, 0) == 0);
    auto* bytes = static_cast<unsigned char*>(mapped);
    const auto collect = [&](std::size_t offset, std::size_t size) {
        std::array<void*, 32> pages{};
        std::size_t count = pages.size();
        Require(GuestArena::GuestArenaCollectWrites_nid_postfix(reinterpret_cast<std::uintptr_t>(mapped) + offset, size, pages.data(), &count, true));
        Require(count == 0 || reinterpret_cast<std::uintptr_t>(pages[0]) >= reinterpret_cast<std::uintptr_t>(mapped) + offset);
        return count;
    };
    collect(0, page * 2);
    Require(collect(0, page * 2) == 0);
    static_cast<volatile unsigned char*>(bytes)[small + 3] = 1;
    Require(collect(small * 2, small * 2) == 0);
    Require(collect(0, page * 2) == 1);
    Require(collect(0, page * 2) == 0);
    std::memset(bytes + small * 2 - 8, 7, 16);
    Require(collect(0, page * 2) == 2);
    Require(collect(0, page * 2) == 0);
    const auto path = std::filesystem::path("anyps5-shared-pages-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".bin");
    {
        std::ofstream stream(path, std::ios::binary);
        const std::vector<char> seed(small, 5);
        stream.write(seed.data(), static_cast<std::streamsize>(seed.size()));
    }
    const int fd = sceKernelOpen(path.string().c_str(), SCE_KERNEL_O_RDONLY, 0);
    Require(fd >= 0);
    Require(sceKernelPread(fd, bytes + page + small, small, 0) == static_cast<std::int64_t>(small));
    Require(sceKernelClose(fd) == 0);
    Require(bytes[page + small] == 5 && bytes[page + small * 2 - 1] == 5);
    Require(collect(page, small) == 0);
    Require(collect(0, page * 2) == 1);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), page * 2) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page * 2) == 0);
    std::filesystem::remove(path);
#endif
}

static void CheckSharedWritesDuringHostWrite() {
#ifdef _WIN32
    constexpr std::size_t page = 0x4000;
    constexpr std::size_t small = 0x1000;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page, 0, 0, &phys) == 0);
    void* first = nullptr;
    void* second = nullptr;
    Require(sceKernelMapDirectMemory(&first, page, 3, 0, phys, 0) == 0);
    Require(sceKernelMapDirectMemory(&second, page, 3, 0, phys, 0) == 0);
    auto* left = static_cast<volatile unsigned char*>(first);
    auto* right = static_cast<volatile unsigned char*>(second);
    const auto collect = [](void* address) {
        std::array<void*, 32> pages{};
        std::size_t count = pages.size();
        Require(GuestArena::GuestArenaCollectWrites_nid_postfix(reinterpret_cast<std::uintptr_t>(address), page, pages.data(), &count, true));
        std::vector<std::size_t> offsets;
        for (std::size_t i = 0; i < count; ++i) offsets.push_back(reinterpret_cast<std::uintptr_t>(pages[i]) - reinterpret_cast<std::uintptr_t>(address));
        return offsets;
    };
    const std::vector<std::size_t> open{small, small * 2};
    collect(first);
    collect(second);
    Require(collect(first).empty() && collect(second).empty());
    left[small] = 1;
    auto* target = const_cast<unsigned char*>(left + small * 2);
    Require(GuestArena::GuestArenaBeginHostWrite_nid_postfix(target, small));
    Require(collect(first) == open);
    Require(collect(second) == open);
    left[small + 8] = 2;
    Require(collect(first) == open);
    Require(collect(second) == open);
    GuestArena::GuestArenaEndHostWrite_nid_postfix(target, small);
    Require(collect(first) == open && collect(second) == open);
    Require(collect(first).empty() && collect(second).empty());
    left[small + 16] = 3;
    Require(right[small + 16] == 3 && collect(second) == std::vector<std::size_t>{small});
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(first), page) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(second), page) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page) == 0);
#endif
}

static void CheckFailedCollectKeepsWrites() {
#ifdef _WIN32
    constexpr std::size_t page = 0x4000;
    const auto collect = [](void* address, std::size_t bytes, std::size_t& count) {
        std::array<void*, 32> pages{};
        count = pages.size();
        return GuestArena::GuestArenaCollectWrites_nid_postfix(reinterpret_cast<std::uintptr_t>(address), bytes, pages.data(), &count, true);
    };
    std::size_t count = 0;
    auto* block = static_cast<unsigned char*>(GuestArena::GuestArenaAllocate_nid_postfix(page * 3, page));
    GuestArena::GuestArenaCommit_nid_postfix(block, page, PAGE_READWRITE, page);
    GuestArena::GuestArenaCommit_nid_postfix(block + page * 2, page, PAGE_READWRITE, page);
    Require(collect(block, page, count) && collect(block + page * 2, page, count));
    static_cast<volatile unsigned char*>(block)[8] = 1;
    Require(!collect(block, page * 3, count));
    Require(collect(block, page, count) && count == 1);
    GuestArena::GuestArenaRelease_nid_postfix(block, page * 3);

    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 2, 0, 0, &phys) == 0);
    void* mapped = nullptr;
    Require(sceKernelMapDirectMemory(&mapped, page * 2, 3, 0, phys, 0) == 0);
    auto* shared = static_cast<volatile unsigned char*>(mapped);
    Require(collect(mapped, page * 2, count));
    shared[8] = 2;
    Require(sceKernelMprotect(const_cast<unsigned char*>(shared + page), page, 0) == 0);
    Require(!collect(mapped, page * 2, count));
    Require(collect(mapped, page, count) && count == 1);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), page * 2) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page * 2) == 0);
#endif
}

static void CheckSplitPrivateCollect() {
#ifdef _WIN32
    constexpr std::size_t granule = 0x4000;
    constexpr std::size_t regions = 8;
    constexpr std::size_t bytes = granule * regions;
    constexpr std::size_t pages = bytes / 4096;
    auto* block = static_cast<unsigned char*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, granule));
    GuestArena::GuestArenaCommit_nid_postfix(block, bytes, PAGE_READWRITE, granule);
    const auto address = reinterpret_cast<std::uintptr_t>(block);
    const auto collect = [&](std::size_t capacity) {
        std::vector<std::uintptr_t> found;
        std::array<void*, pages> buffer{};
        for (auto cursor = address; cursor < address + bytes;) {
            std::size_t count = capacity;
            Require(GuestArena::GuestArenaCollectWrites_nid_postfix(cursor, address + bytes - cursor, buffer.data(), &count, true));
            for (std::size_t i = 0; i < count; ++i) found.push_back(reinterpret_cast<std::uintptr_t>(buffer[i]));
            if (count < capacity) break;
            cursor = found.back() + 4096;
        }
        return found;
    };
    collect(pages);
    for (const std::size_t capacity : {pages, std::size_t{5}, std::size_t{1}}) {
        for (std::size_t page = 0; page < pages; ++page) static_cast<volatile unsigned char*>(block)[page * 4096 + 7] = static_cast<unsigned char>(capacity + page);
        const auto found = collect(capacity);
        Require(found.size() == pages);
        for (std::size_t page = 0; page < pages; ++page) Require(found[page] == address + page * 4096);
        Require(collect(pages).empty());
    }
    static_cast<volatile unsigned char*>(block)[granule * 3 + 4096 + 1] = 9;
    const auto one = collect(pages);
    Require(one.size() == 1 && one[0] == address + granule * 3 + 4096);
    GuestArena::GuestArenaReset_nid_postfix(block, bytes);
    GuestArena::GuestArenaRelease_nid_postfix(block, bytes);
#endif
}

static void CheckPinnedSharedPages() {
#ifdef _WIN32
    constexpr std::size_t page = 0x4000;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 3, 0, 0, &phys) == 0);
    void* mapped = nullptr;
    void* alias = nullptr;
    Require(sceKernelMapDirectMemory(&mapped, page * 3, 3, 0, phys, 0) == 0);
    Require(sceKernelMapDirectMemory(&alias, page * 3, 3, 0, phys, 0) == 0);
    auto* bytes = static_cast<volatile unsigned char*>(mapped);
    const auto collect = [&] {
        std::array<void*, 32> pages{};
        std::size_t count = pages.size();
        Require(GuestArena::GuestArenaCollectWrites_nid_postfix(reinterpret_cast<std::uintptr_t>(mapped), page * 3, pages.data(), &count, true));
        return count;
    };
    const auto protection = [&](std::size_t offset) {
        MEMORY_BASIC_INFORMATION info{};
        Require(VirtualQuery(const_cast<unsigned char*>(bytes + offset), &info, sizeof(info)) == sizeof(info));
        return info.Protect;
    };
    collect();
    Require(collect() == 0);
    Require(protection(0) == PAGE_READONLY && protection(page) == PAGE_READONLY);
    GuestArena::GuestArenaPinWritable_nid_postfix(const_cast<unsigned char*>(bytes + page), page);
    Require(protection(page) == PAGE_READWRITE && protection(0) == PAGE_READONLY && protection(page * 2) == PAGE_READONLY);
    Require(collect() == 4);
    Require(collect() == 4);
    Require(protection(page) == PAGE_READWRITE);
    bytes[page + 8] = 7;
    bytes[0] = 9;
    Require(collect() == 5);
    Require(collect() == 4);
    Require(protection(0) == PAGE_READONLY && protection(page) == PAGE_READWRITE);
    GuestArena::GuestArenaUnpinWritable_nid_postfix(const_cast<unsigned char*>(bytes + page), page);
    collect();
    Require(collect() == 0);
    Require(protection(page) == PAGE_READONLY);
    bytes[page + 8] = 11;
    Require(collect() == 1);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(alias), page * 3) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), page * 3) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page * 3) == 0);
#endif
}

static void CheckReadsIntoSharedWriteTracking() {
#ifdef _WIN32
    constexpr std::size_t page = 0x4000;
    const auto path = std::filesystem::path("anyps5-tracked-read-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".bin");
    std::vector<char> seed(page * 2);
    for (std::size_t i = 0; i < seed.size(); ++i) seed[i] = static_cast<char>(i * 7 + 1);
    {
        std::ofstream stream(path, std::ios::binary);
        stream.write(seed.data(), static_cast<std::streamsize>(seed.size()));
    }
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 2, 0, 0, &phys) == 0);
    void* mapped = nullptr;
    Require(sceKernelMapDirectMemory(&mapped, page * 2, 3, 0, phys, 0) == 0);
    auto* bytes = static_cast<unsigned char*>(mapped);
    const auto collect = [&] {
        std::array<void*, 32> pages{};
        std::size_t count = pages.size();
        Require(GuestArena::GuestArenaCollectWrites_nid_postfix(reinterpret_cast<std::uintptr_t>(mapped), page * 2, pages.data(), &count, true));
        return count;
    };
    const int fd = sceKernelOpen(path.string().c_str(), SCE_KERNEL_O_RDONLY, 0);
    Require(fd >= 0);
    collect();
    Require(collect() == 0);
    Require(sceKernelPread(fd, mapped, page * 2, 0) == static_cast<std::int64_t>(page * 2));
    Require(std::memcmp(bytes, seed.data(), page * 2) == 0);
    Require(collect() == 8);
    const int sequential = sceKernelOpen(path.string().c_str(), SCE_KERNEL_O_RDONLY, 0);
    Require(sequential >= 0);
    Require(sceKernelRead(sequential, bytes + page, page) == static_cast<std::int64_t>(page));
    Require(sceKernelClose(sequential) == 0);
    Require(std::memcmp(bytes + page, seed.data(), page) == 0);
    Require(collect() == 4);
    Require(sceKernelAioInitializeImpl(nullptr, 0) == 0);
    KernelAioResult result{-1, 0};
    KernelAioRwRequest request{static_cast<std::int64_t>(page), page, bytes, &result, fd};
    std::int32_t id = 0;
    std::int32_t state = 0;
    Require(sceKernelAioSubmitReadCommands(&request, 1, 1, &id) == 0);
    Require(sceKernelAioWaitRequest(id, &state, nullptr) == 0);
    Require(result.state == 3 && result.return_value == static_cast<std::int64_t>(page));
    Require(std::memcmp(bytes, seed.data() + page, page) == 0);
    Require(collect() == 4);
    std::int32_t deleted = -1;
    Require(sceKernelAioDeleteRequest(id, &deleted) == 0);
    Require(sceKernelMprotect(mapped, page * 2, 1) == 0);
    Require(sceKernelPread(fd, mapped, page, 0) == static_cast<std::int64_t>(SCE_KERNEL_ERROR_EFAULT));
    KernelAioResult refusedResult{-1, 0};
    KernelAioRwRequest refusedRequest{0, page, bytes, &refusedResult, fd};
    Require(sceKernelAioSubmitReadCommands(&refusedRequest, 1, 1, &id) == 0);
    Require(sceKernelAioWaitRequest(id, &state, nullptr) == 0);
    Require(refusedResult.return_value == static_cast<std::int64_t>(SCE_KERNEL_ERROR_EFAULT));
    Require(sceKernelAioDeleteRequest(id, &deleted) == 0);
    Require(sceKernelClose(fd) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), page * 2) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page * 2) == 0);
    std::filesystem::remove(path);
#endif
}

#if defined(__linux__) || defined(__APPLE__)
using PageRuns = std::vector<std::pair<std::uintptr_t, std::uintptr_t>>;

static bool CollectRuns(const void* base, std::size_t offset, std::size_t bytes, PageRuns& runs) {
    runs.clear();
    const auto address = reinterpret_cast<std::uintptr_t>(base);
    std::pair<std::uintptr_t, PageRuns*> context{address, &runs};
    return GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(address + offset, bytes, [](void* context, std::uintptr_t begin, std::uintptr_t end) {
        auto& [origin, into] = *static_cast<std::pair<std::uintptr_t, PageRuns*>*>(context);
        if (!into->empty() && into->back().second == (begin - origin) / 4096) into->back().second = (end - origin) / 4096;
        else into->emplace_back((begin - origin) / 4096, (end - origin) / 4096);
    }, &context);
}

static bool Written(const void* base, std::size_t bytes, PageRuns expected) {
    PageRuns runs;
    const bool complete = CollectRuns(base, 0, bytes, runs);
    if (complete && runs == expected) return true;
    std::fprintf(stderr, "write watch collect %s, written pages:", complete ? "complete" : "incomplete");
    for (const auto& [first, last] : runs) std::fprintf(stderr, " [%zu, %zu)", static_cast<std::size_t>(first), static_cast<std::size_t>(last));
    std::fputs("\n", stderr);
    return false;
}

#endif

#if defined(__linux__)
static bool CollectArmedRuns(const void* base, std::size_t offset, std::size_t bytes, PageRuns& runs) {
    runs.clear();
    const auto address = reinterpret_cast<std::uintptr_t>(base);
    std::pair<std::uintptr_t, PageRuns*> context{address, &runs};
    return GuestWriteWatch::GuestWriteWatchCollectArmed_nid_postfix(address + offset, bytes, [](void* context, std::uintptr_t begin, std::uintptr_t end) {
        auto& [origin, into] = *static_cast<std::pair<std::uintptr_t, PageRuns*>*>(context);
        if (!into->empty() && into->back().second == (begin - origin) / 4096) into->back().second = (end - origin) / 4096;
        else into->emplace_back((begin - origin) / 4096, (end - origin) / 4096);
    }, &context);
}

static void CheckWriteWatchArmedCollect() {
    if (!GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) return;
    constexpr std::size_t length = 0x100000;
    constexpr std::size_t small = 4096;
    void* mapping = nullptr;
    Require(sceKernelMapFlexibleMemory(&mapping, length, 3, 0) == 0);
    auto* bytes = static_cast<volatile unsigned char*>(mapping);
    PageRuns runs;
    Require(CollectRuns(mapping, 0, length / 2, runs) && runs == PageRuns{{0, length / small / 2}});
    bytes[5 * small] = 1;
    bytes[200 * small] = 1;
    Require(CollectArmedRuns(mapping, 0, length, runs) && runs == PageRuns{{5, 6}});
    Require(Written(mapping, length, {{length / small / 2, length / small}}));
    Require(Written(mapping, length, {}));
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapping), length) == 0);
}

static bool CollectFreshRuns(const void* base, std::size_t offset, std::size_t bytes, PageRuns& runs) {
    runs.clear();
    const auto address = reinterpret_cast<std::uintptr_t>(base);
    std::pair<std::uintptr_t, PageRuns*> context{address, &runs};
    return GuestWriteWatch::GuestWriteWatchCollectFresh_nid_postfix(address + offset, bytes, [](void* context, std::uintptr_t begin, std::uintptr_t end) {
        auto& [origin, into] = *static_cast<std::pair<std::uintptr_t, PageRuns*>*>(context);
        if (!into->empty() && into->back().second == (begin - origin) / 4096) into->back().second = (end - origin) / 4096;
        else into->emplace_back((begin - origin) / 4096, (end - origin) / 4096);
    }, &context);
}

static void CheckWriteWatchFreshCollect() {
    if (!GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) return;
    constexpr std::size_t length = 0x100000;
    constexpr std::size_t small = 4096;
    void* mapping = nullptr;
    Require(sceKernelMapFlexibleMemory(&mapping, length, 3, 0) == 0);
    auto* bytes = static_cast<volatile unsigned char*>(mapping);
    PageRuns runs;
    Require(CollectRuns(mapping, 0, length / 2, runs) && runs == PageRuns{{0, length / small / 2}});
    bytes[5 * small] = 1;
    Require(CollectFreshRuns(mapping, 0, length, runs) && runs == PageRuns{{length / small / 2, length / small}});
    Require(CollectFreshRuns(mapping, 0, length, runs) && runs.empty());
    bytes[200 * small] = 1;
    Require(Written(mapping, length, {{5, 6}, {200, 201}}));
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapping), length) == 0);
}

static void CheckWriteWatch() {
    if (!GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) {
        std::puts("write watch unavailable: not tested");
        return;
    }
    constexpr std::size_t length = 0x100000;
    constexpr std::size_t small = 4096;
    void* mapping = nullptr;
    Require(sceKernelMapFlexibleMemory(&mapping, length, 3, 0) == 0);
    auto* bytes = static_cast<volatile unsigned char*>(mapping);
    const auto address = reinterpret_cast<std::uintptr_t>(mapping);
    Require(GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(address, length));
    Require(GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(address + small, small));
    Require(!GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(address, length + small));
    Require(!GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(reinterpret_cast<std::uintptr_t>(&length), sizeof(length)));
    Require(Written(mapping, length, {{0, length / small}}));
    Require(Written(mapping, length, {}));
    bytes[5 * small + 17] = 1;
    Require(Written(mapping, length, {{5, 6}}));
    Require(Written(mapping, length, {}));
    static_cast<void>(bytes[10 * small]);
    Require(Written(mapping, length, {}));
    bytes[7 * small] = 1;
    bytes[9 * small] = 1;
    PageRuns runs;
    Require(CollectRuns(mapping, 8 * small, small, runs) && runs.empty());
    Require(CollectRuns(mapping, 7 * small + 100, 1, runs) && runs == PageRuns{{7, 8}});
    Require(Written(mapping, length, {{9, 10}}));
    int pipe[2];
    Require(::pipe(pipe) == 0);
    Require(::write(pipe[1], "kernel", 6) == 6);
    Require(::read(pipe[0], const_cast<unsigned char*>(bytes + 20 * small + 8), 6) == 6);
    ::close(pipe[0]);
    ::close(pipe[1]);
    Require(bytes[20 * small + 8] == 'k' && Written(mapping, length, {{20, 21}}));
    std::thread([&] { bytes[30 * small + 5] = 3; }).join();
    Require(Written(mapping, length, {{30, 31}}));
    std::vector<unsigned char> source(2 * small, 0xab);
    std::memcpy(const_cast<unsigned char*>(bytes + 40 * small + 2048), source.data(), source.size());
    Require(Written(mapping, length, {{40, 43}}));
    Require(sceKernelMprotect(mapping, length, 1) == 0);
    Require(sceKernelMprotect(mapping, length, 3) == 0);
    Require(Written(mapping, length, {}));
    bytes[50 * small] = 1;
    Require(Written(mapping, length, {{50, 51}}));
    constexpr std::size_t guestPage = 0x4000;
    auto* middle = const_cast<unsigned char*>(bytes + 4 * guestPage);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(middle), guestPage) == 0);
    Require(!GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(address, length));
    Require(!CollectRuns(mapping, 0, length, runs) && runs.empty());
    void* fixed = middle;
    Require(sceKernelMapFlexibleMemory(&fixed, guestPage, 3, 0x10) == 0 && fixed == middle);
    Require(GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(address, length));
    Require(Written(mapping, length, {{16, 20}}));
    Require(Written(mapping, length, {}));
    middle[1] = 1;
    Require(Written(mapping, length, {{16, 17}}));
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapping), length) == 0);
    Require(!GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(address, small));
    constexpr std::size_t tableSpan = 0x200000;
    constexpr std::size_t spanned = 2 * tableSpan;
    void* raw = mmap(nullptr, spanned + tableSpan, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(raw != MAP_FAILED);
    const auto rawAddress = reinterpret_cast<std::uintptr_t>(raw);
    void* region = reinterpret_cast<void*>((rawAddress + tableSpan - 1) & ~(tableSpan - 1));
    GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(region, spanned);
    Require(GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(reinterpret_cast<std::uintptr_t>(region), spanned));
    Require(Written(region, spanned, {{0, spanned / small}}));
    Require(Written(region, spanned, {}));
    static_cast<volatile unsigned char*>(region)[tableSpan + 3 * small] = 1;
    static_cast<volatile unsigned char*>(region)[7 * small] = 1;
    Require(Written(region, spanned, {{7, 8}, {tableSpan / small + 3, tableSpan / small + 4}}));
    Require(Written(region, spanned, {}));
    GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(region, spanned);
    Require(munmap(raw, spanned + tableSpan) == 0);
}

static std::string BackingOf(const void* address) {
    std::ifstream maps("/proc/self/maps");
    std::string line;
    while (std::getline(maps, line)) {
        if (std::strtoull(line.c_str(), nullptr, 16) != reinterpret_cast<std::uintptr_t>(address)) continue;
        const auto path = line.find('/');
        return path == std::string::npos ? std::string() : line.substr(path);
    }
    return {};
}

static void CheckDirectMemoryBackingNeedsNoFilesystem() {
    constexpr std::size_t page = 0x4000;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page, 0, 0, &phys) == 0);
    void* mapped = nullptr;
    Require(sceKernelMapDirectMemory(&mapped, page, 3, 0, phys, 0) == 0);
    const auto backing = BackingOf(mapped);
    if (backing.rfind("/memfd:", 0) != 0) std::fprintf(stderr, "direct memory backing: %s\n", backing.c_str());
    Require(backing.rfind("/memfd:", 0) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), page) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page) == 0);
}

static void CheckFlexibleMemoryBackingFollowsGpuAccess() {
    constexpr std::size_t page = 0x4000;
    void* cpuOnly = nullptr;
    Require(sceKernelMapFlexibleMemory(&cpuOnly, page * 2, 3, 0) == 0 && cpuOnly != nullptr);
    static_cast<volatile unsigned char*>(cpuOnly)[7] = 0x6c;
    Require(BackingOf(cpuOnly).empty());
    int file = -1;
    std::uint64_t offset = 0;
    const auto cpuAddress = reinterpret_cast<std::uintptr_t>(cpuOnly);
    Require(!GuestArena::GuestArenaSharedBacking_nid_postfix(cpuAddress, page, &file, &offset) && file == -1);
    Require(!GuestArena::GuestArenaSharedBackingHostFallback_nid_no_patch(cpuAddress, page));
    Require(static_cast<volatile unsigned char*>(cpuOnly)[7] == 0x6c);
    void* gpuVisible = nullptr;
    Require(sceKernelMapFlexibleMemory(&gpuVisible, page * 2, 0x33, 0) == 0 && gpuVisible != nullptr);
    Require(BackingOf(gpuVisible).rfind("/memfd:", 0) == 0);
    Require(GuestArena::GuestArenaSharedBacking_nid_postfix(reinterpret_cast<std::uintptr_t>(gpuVisible), page, &file, &offset));
    close(file);
    Require(GuestArena::GuestArenaSharedBackingHostFallback_nid_no_patch(reinterpret_cast<std::uintptr_t>(gpuVisible), page));
    Require(sceKernelMunmap(cpuAddress, page * 2) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(gpuVisible), page * 2) == 0);
}

static void CheckFlexibleMemorySharedBacking() {
    constexpr std::size_t page = 0x4000;
    void* mapped = nullptr;
    Require(sceKernelMapFlexibleMemory(&mapped, page * 4, 0x33, 0) == 0 && mapped != nullptr);
    auto* bytes = static_cast<volatile unsigned char*>(mapped);
    bytes[page * 2 + 5] = 0x5d;
    const auto address = reinterpret_cast<std::uintptr_t>(mapped);
    int file = -1;
    std::uint64_t offset = 0;
    const std::uint64_t lead = address % (std::uint64_t{2} << 20u);
    Require(GuestArena::GuestArenaSharedBacking_nid_postfix(address + page, page * 2, &file, &offset));
    Require(offset == lead + page);
    unsigned char byte = 0;
    Require(pread(file, &byte, 1, static_cast<off_t>(offset + page + 5)) == 1 && byte == 0x5d);
    struct stat info {};
    Require(fstat(file, &info) == 0 && static_cast<std::uint64_t>(info.st_size) % (std::uint64_t{64} << 20u) == 0);
    close(file);
    file = -1;
    Require(!GuestArena::GuestArenaSharedBacking_nid_postfix(address + page, 0, &file, &offset) && file == -1);
    Require(!GuestArena::GuestArenaSharedBacking_nid_postfix(address + page * 4, 0, &file, &offset) && file == -1);
    Require(!GuestArena::GuestArenaSharedBackingHostFallback_nid_no_patch(address + page, 0));
    Require(!GuestArena::GuestArenaSharedBackingHostFallback_nid_no_patch(address + page * 4, 0));
    Require(GuestArena::GuestArenaSharedBackingHostFallback_nid_no_patch(address + page * 3, page));
    GuestArena::SharedBackingRun runs[2]{};
    std::size_t count = 0;
    Require(GuestArena::GuestArenaSharedBackingRuns_nid_postfix(address, page * 4, &file, runs, 2, &count));
    Require(count == 1 && runs[0].offset == lead && runs[0].bytes == page * 4);
    close(file);
    file = -1;
    Require(!GuestArena::GuestArenaSharedBacking_nid_postfix(address + page * 3, page * 2, &file, &offset) && file == -1);
    Require(sceKernelMunmap(address + page, page) == 0);
    Require(!GuestArena::GuestArenaSharedBacking_nid_postfix(address + page, page, &file, &offset) && file == -1);
    Require(!GuestArena::GuestArenaSharedBacking_nid_postfix(address, page * 2, &file, &offset) && file == -1);
    Require(GuestArena::GuestArenaSharedBacking_nid_postfix(address, page, &file, &offset) && offset == lead);
    close(file);
    Require(GuestArena::GuestArenaSharedBacking_nid_postfix(address + page * 2, page * 2, &file, &offset) && offset == lead + page * 2);
    byte = 0;
    Require(pread(file, &byte, 1, static_cast<off_t>(offset + 5)) == 1 && byte == 0x5d);
    close(file);
    bytes[0] = 0x3a;
    Require(GuestArena::GuestArenaSharedBacking_nid_postfix(address, page, &file, &offset));
    byte = 0;
    Require(pread(file, &byte, 1, static_cast<off_t>(lead)) == 1 && byte == 0x3a);
    close(file);
    file = -1;
    Require(sceKernelMunmap(address, page * 4) == 0);
    Require(!GuestArena::GuestArenaSharedBacking_nid_postfix(address, page, &file, &offset) && file == -1);
    Require(!GuestArena::GuestArenaSharedBacking_nid_postfix(address + page * 2, page, &file, &offset) && file == -1);
}

template <typename Visit>
static int VisitMapsDescriptors(Visit&& visit) {
    int count = 0;
    for (int fd = 0; fd < 1024; ++fd) {
        char link[32];
        char target[64];
        std::snprintf(link, sizeof(link), "/proc/self/fd/%d", fd);
        const ssize_t bytes = readlink(link, target, sizeof(target));
        if (bytes < 5 || std::memcmp(target + bytes - 5, "/maps", 5) != 0) continue;
        visit(fd);
        ++count;
    }
    return count;
}

static bool HostMappingKeepsMapsDescriptors(int generations) {
    const int held = VisitMapsDescriptors([](int) {});
    int local = 0;
    if (held == 0 || !GuestWritable_nid_no_patch(&local, sizeof(local)) || VisitMapsDescriptors([](int) {}) != held) return false;
    if (generations == 0) return true;
    const pid_t child = fork();
    if (child == 0) _exit(HostMappingKeepsMapsDescriptors(generations - 1) ? 0 : 1);
    int status = 0;
    return child > 0 && waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

static bool HostMappingLeavesReusedDescriptors() {
    std::array<int, 16> reused{};
    const int other = open("/dev/null", O_RDONLY | O_CLOEXEC);
    std::size_t count = 0;
    VisitMapsDescriptors([&](int fd) {
        if (count < reused.size() && dup2(other, fd) == fd) reused[count++] = fd;
    });
    int local = 0;
    if (other < 0 || count == 0 || !GuestWritable_nid_no_patch(&local, sizeof(local))) return false;
    return std::all_of(reused.begin(), reused.begin() + count, [](int fd) { return fcntl(fd, F_GETFD) >= 0; });
}

static void CheckHostMappingInForkedChild() {
    constexpr std::size_t page = 0x4000;
    void* inherited = ::mmap(nullptr, page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(inherited != MAP_FAILED);
    Require(GuestWritable_nid_no_patch(inherited, page));
    const pid_t child = fork();
    Require(child >= 0);
    if (child == 0) {
        void* own = ::mmap(nullptr, page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        const bool seen = own != MAP_FAILED && GuestWritable_nid_no_patch(own, page);
        const bool dropped = ::munmap(inherited, page) == 0 && !GuestWritable_nid_no_patch(inherited, page);
        _exit(seen && dropped ? 0 : 1);
    }
    int status = 0;
    Require(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0);
    Require(GuestWritable_nid_no_patch(inherited, page));
    Require(::munmap(inherited, page) == 0);
    Require(HostMappingKeepsMapsDescriptors(3));
    const pid_t reusing = fork();
    Require(reusing >= 0);
    if (reusing == 0) _exit(HostMappingLeavesReusedDescriptors() ? 0 : 1);
    Require(waitpid(reusing, &status, 0) == reusing && WIFEXITED(status) && WEXITSTATUS(status) == 0);
}

static bool ChildExitsWithin(pid_t child, std::chrono::milliseconds limit) {
    int status = 0;
    for (const auto deadline = std::chrono::steady_clock::now() + limit; std::chrono::steady_clock::now() < deadline;) {
        const pid_t done = waitpid(child, &status, WNOHANG);
        if (done == child) return WIFEXITED(status) && WEXITSTATUS(status) == 0;
        if (done != 0) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    kill(child, SIGKILL);
    waitpid(child, &status, 0);
    return false;
}

static std::atomic<bool> scanForkArmed{false};
static std::atomic<bool> scanForkPreparing{false};
static std::atomic<bool> scanForkForked{false};

static bool WaitFor(const std::atomic<bool>& flag, std::chrono::milliseconds limit) {
    for (const auto deadline = std::chrono::steady_clock::now() + limit; !flag.load();) {
        if (std::chrono::steady_clock::now() >= deadline) return false;
        std::this_thread::yield();
    }
    return true;
}

static bool ReadThreadSyscall(pid_t thread, char (&text)[256]) {
    char path[64];
    std::snprintf(path, sizeof(path), "/proc/self/task/%d/syscall", static_cast<int>(thread));
    const int descriptor = ::open(path, O_RDONLY | O_CLOEXEC);
    if (descriptor < 0) return false;
    const ssize_t length = ::read(descriptor, text, sizeof(text) - 1);
    ::close(descriptor);
    text[length > 0 ? length : 0] = '\0';
    return length > 0;
}

static bool BlockedOnLock(pid_t thread, const std::mutex& lock) {
    char text[256];
    long number = -1;
    unsigned long long address = 0;
    if (!ReadThreadSyscall(thread, text) || std::sscanf(text, "%ld %llx", &number, &address) != 2 || number != SYS_futex) return false;
    const auto begin = reinterpret_cast<std::uintptr_t>(&lock);
    return address >= begin && address < begin + sizeof(lock);
}

static void CheckHostMappingForkDuringScan() {
    static const bool hooked = [] {
        HostMapping::ScanLock();
        return pthread_atfork([] { if (scanForkArmed.load()) scanForkPreparing.store(true); },
                              [] { if (scanForkArmed.load()) scanForkForked.store(true); }, nullptr) == 0;
    }();
    Require(hooked);
    const auto forker = static_cast<pid_t>(::syscall(SYS_gettid));
    char probe[256];
    Require(ReadThreadSyscall(forker, probe));
    scanForkPreparing.store(false);
    scanForkForked.store(false);
    std::atomic<bool> scanning{false};
    bool overlapped = false;
    bool waited = false;
    std::thread scanner([&] {
        HostMapping::ScanLines("CheckHostMappingForkDuringScan", [&](const char*, std::size_t) {
            scanning.store(true);
            overlapped = WaitFor(scanForkPreparing, std::chrono::seconds(10));
            for (const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10); overlapped && !waited && !scanForkForked.load() && std::chrono::steady_clock::now() < deadline;) {
                waited = BlockedOnLock(forker, HostMapping::ScanLock());
                std::this_thread::yield();
            }
            return false;
        });
    });
    while (!scanning.load()) std::this_thread::yield();
    scanForkArmed.store(true);
    const pid_t child = fork();
    if (child == 0) {
        int local = 0;
        _exit(HostMapping::ScanMaps(reinterpret_cast<std::uint64_t>(&local), "CheckHostMappingForkDuringScan").has_value() ? 0 : 1);
    }
    scanForkArmed.store(false);
    scanner.join();
    Require(child > 0);
    const bool exited = ChildExitsWithin(child, std::chrono::seconds(10));
    Require(overlapped);
    Require(waited);
    Require(exited);
    int local = 0;
    Require(HostMapping::ScanMaps(reinterpret_cast<std::uint64_t>(&local), "CheckHostMappingForkDuringScan").has_value());
}

static void CheckFlexibleMemoryFallbacks() {
    constexpr std::size_t page = 0x4000;
    void* mapped = nullptr;
    Require(sceKernelMapFlexibleMemory(&mapped, page * 2, 0x33, 0) == 0 && mapped != nullptr);
    const auto address = reinterpret_cast<std::uintptr_t>(mapped);
    Require(GuestArena::GuestArenaSharedBackingHostFallback_nid_no_patch(address, page * 2));
    Require(!GuestArena::GuestArenaSharedBackingHostFallback_nid_no_patch(address, page * 3));
    Require(sceKernelMunmap(address, page * 2) == 0);
    Require(!GuestArena::GuestArenaSharedBackingHostFallback_nid_no_patch(address, page));

    std::int64_t physical = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page, 0, 0, &physical) == 0);
    void* direct = nullptr;
    Require(sceKernelMapDirectMemory(&direct, page, 3, 0, physical, 0) == 0);
    Require(!GuestArena::GuestArenaSharedBackingHostFallback_nid_no_patch(reinterpret_cast<std::uintptr_t>(direct), page));
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(direct), page) == 0);
    Require(sceKernelReleaseDirectMemory(physical, page) == 0);

    if (HostMapping::QueryFd() < 0) {
        std::puts("flexible memory descriptor starvation: not run, PROCMAP_QUERY is unavailable and the /proc/self/maps fallback needs a free descriptor");
        return;
    }
    rlimit previous{};
    Require(getrlimit(RLIMIT_NOFILE, &previous) == 0);
    const int lowest = open("/dev/null", O_RDONLY | O_CLOEXEC);
    Require(lowest >= 0);
    close(lowest);
    rlimit limited = previous;
    limited.rlim_cur = static_cast<rlim_t>(lowest);
    Require(setrlimit(RLIMIT_NOFILE, &limited) == 0);
    void* starved = nullptr;
    const int result = sceKernelMapFlexibleMemory(&starved, page * 2, 0x33, 0);
    Require(setrlimit(RLIMIT_NOFILE, &previous) == 0);
    Require(result == 0 && starved != nullptr);
    auto* bytes = static_cast<volatile unsigned char*>(starved);
    bytes[page + 7] = 0x6c;
    Require(bytes[page + 7] == 0x6c && bytes[0] == 0);
    int file = -1;
    std::uint64_t offset = 0;
    Require(!GuestArena::GuestArenaSharedBacking_nid_postfix(reinterpret_cast<std::uintptr_t>(starved), page, &file, &offset) && file == -1);
    Require(!GuestArena::GuestArenaSharedBackingHostFallback_nid_no_patch(reinterpret_cast<std::uintptr_t>(starved), page));
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(starved), page * 2) == 0);
}

static void CheckDirectMemorySharedBackingRuns() {
    constexpr std::size_t page = 0x4000;
    std::int64_t physical = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 4, 0, 0, &physical) == 0);
    void* reserved = nullptr;
    Require(sceKernelReserveVirtualRange(&reserved, page * 4, 0, 0) == 0 && reserved != nullptr);
    auto* bytes = static_cast<unsigned char*>(reserved);
    constexpr int fixed = 0x10;
    void* piece = bytes;
    Require(sceKernelMapDirectMemory(&piece, page * 2, 3, fixed, physical + page * 2, 0) == 0 && piece == bytes);
    piece = bytes + page * 2;
    Require(sceKernelMapDirectMemory(&piece, page, 3, fixed, physical, 0) == 0 && piece == bytes + page * 2);
    piece = bytes + page * 3;
    Require(sceKernelMapDirectMemory(&piece, page, 3, fixed, physical + page, 0) == 0 && piece == bytes + page * 3);
    bytes[page * 2 + 7] = 0x6b;
    const auto address = reinterpret_cast<std::uintptr_t>(reserved);
    const auto offset = static_cast<std::uint64_t>(physical);
    int file = -1;
    GuestArena::SharedBackingRun runs[4]{};
    std::size_t count = 0;
    Require(GuestArena::GuestArenaSharedBackingRuns_nid_postfix(address, page * 4, &file, runs, 4, &count));
    Require(count == 2 && runs[0].offset == offset + page * 2 && runs[0].bytes == page * 2);
    Require(runs[1].offset == offset && runs[1].bytes == page * 2);
    unsigned char byte = 0;
    Require(pread(file, &byte, 1, static_cast<off_t>(runs[1].offset + 7)) == 1 && byte == 0x6b);
    close(file);
    Require(GuestArena::GuestArenaSharedBackingRuns_nid_postfix(address + page, page * 3, &file, runs, 4, &count));
    Require(count == 2 && runs[0].offset == offset + page * 3 && runs[0].bytes == page);
    Require(runs[1].offset == offset && runs[1].bytes == page * 2);
    close(file);
    file = -1;
    Require(!GuestArena::GuestArenaSharedBackingRuns_nid_postfix(address, page * 4, &file, runs, 1, &count));
    Require(file == -1 && count == 0);
    Require(!GuestArena::GuestArenaSharedBackingRuns_nid_postfix(address, page * 5, &file, runs, 4, &count));
    Require(!GuestArena::GuestArenaSharedBackingRuns_nid_postfix(address, 0, &file, runs, 4, &count));
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(reserved), page * 4) == 0);
    Require(sceKernelReleaseDirectMemory(physical, page * 4) == 0);
}


static void CheckDirectMemorySharedBacking() {
    constexpr std::size_t page = 0x4000;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 3, 0, 0, &phys) == 0);
    void* first = nullptr;
    Require(sceKernelMapDirectMemory(&first, page * 2, 3, 0, phys + page, 0) == 0);
    const auto address = reinterpret_cast<std::uintptr_t>(first);
    static_cast<volatile unsigned char*>(first)[page + 5] = 0x5a;
    int file = -1;
    std::uint64_t offset = 0;
    const auto base = static_cast<std::uint64_t>(phys);
    Require(GuestArena::GuestArenaSharedBacking_nid_postfix(address + page, page, &file, &offset));
    Require(offset == base + page * 2);
    unsigned char byte = 0;
    Require(pread(file, &byte, 1, static_cast<off_t>(offset + 5)) == 1 && byte == 0x5a);
    const int seals = fcntl(file, F_GET_SEALS);
    Require(seals >= 0 && (seals & F_SEAL_SHRINK) != 0 && (seals & F_SEAL_GROW) != 0);
    Require((fcntl(file, F_GETFD) & FD_CLOEXEC) != 0);
    close(file);
    Require(GuestArena::GuestArenaSharedBacking_nid_postfix(address, page * 2, &file, &offset) && offset == base + page);
    close(file);
    Require(GuestArena::GuestArenaSharedBacking_nid_postfix(address + page + 0x1000, 0x1000, &file, &offset) && offset == page * 2 + 0x1000);
    close(file);
    Require(!GuestArena::GuestArenaSharedBacking_nid_postfix(address, page * 3, &file, &offset));
    Require(!GuestArena::GuestArenaSharedBacking_nid_postfix(address, 0, &file, &offset));
    void* flexible = nullptr;
    Require(sceKernelMapFlexibleMemory(&flexible, page * 2, 0x33, 0) == 0);
    const auto flexibleAddress = reinterpret_cast<std::uintptr_t>(flexible);
    Require(GuestArena::GuestArenaSharedBacking_nid_postfix(flexibleAddress, page, &file, &offset) && offset == flexibleAddress % (std::uint64_t{2} << 20u));
    close(file);
    void* low = flexible;
    Require(sceKernelMapDirectMemory(&low, page, 3, 0x10, phys, 0) == 0);
    void* high = static_cast<unsigned char*>(flexible) + page;
    Require(sceKernelMapDirectMemory(&high, page, 3, 0x10, phys + page, 0) == 0);
    Require(GuestArena::GuestArenaSharedBacking_nid_postfix(flexibleAddress, page * 2, &file, &offset) && offset == base);
    close(file);
    Require(sceKernelMapDirectMemory(&high, page, 3, 0x10, phys + page * 2, 0) == 0);
    Require(!GuestArena::GuestArenaSharedBacking_nid_postfix(flexibleAddress, page * 2, &file, &offset));
    Require(GuestArena::GuestArenaSharedBacking_nid_postfix(flexibleAddress + page, page, &file, &offset) && offset == base + page * 2);
    close(file);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(high), page) == 0);
    Require(!GuestArena::GuestArenaSharedBacking_nid_postfix(flexibleAddress + page, page, &file, &offset));
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(flexible), page) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(first), page * 2) == 0);
    Require(!GuestArena::GuestArenaSharedBacking_nid_postfix(address, page, &file, &offset));
    Require(sceKernelReleaseDirectMemory(phys, page * 3) == 0);

    std::int64_t left = 0;
    std::int64_t right = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page, 0, 0, &left) == 0);
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page, 0, 0, &right) == 0);
    void* leftView = nullptr;
    void* rightView = nullptr;
    Require(sceKernelMapDirectMemory(&leftView, page, 3, 0, left, 0) == 0);
    Require(sceKernelMapDirectMemory(&rightView, page, 3, 0, right, 0) == 0);
    int leftFile = -1;
    int rightFile = -1;
    std::uint64_t leftOffset = 0;
    std::uint64_t rightOffset = 0;
    Require(GuestArena::GuestArenaSharedBacking_nid_postfix(reinterpret_cast<std::uintptr_t>(leftView), page, &leftFile, &leftOffset) && leftOffset == static_cast<std::uint64_t>(left));
    Require(GuestArena::GuestArenaSharedBacking_nid_postfix(reinterpret_cast<std::uintptr_t>(rightView), page, &rightFile, &rightOffset) && rightOffset == static_cast<std::uint64_t>(right));
    struct stat leftInfo {};
    struct stat rightInfo {};
    Require(fstat(leftFile, &leftInfo) == 0 && fstat(rightFile, &rightInfo) == 0 && leftInfo.st_ino == rightInfo.st_ino && leftInfo.st_dev == rightInfo.st_dev);
    close(leftFile);
    close(rightFile);
    std::memset(leftView, 0x77, page);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(leftView), page) == 0);
    Require(sceKernelReleaseDirectMemory(left, page) == 0);
    std::int64_t again = 0;
    Require(sceKernelAllocateDirectMemory(left, left + static_cast<std::int64_t>(page), page, 0, 0, &again) == 0 && again == left);
    void* againView = nullptr;
    Require(sceKernelMapDirectMemory(&againView, page, 3, 0, again, 0) == 0);
    for (std::size_t i = 0; i < page; ++i) Require(static_cast<const unsigned char*>(againView)[i] == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(againView), page) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(rightView), page) == 0);
    Require(sceKernelReleaseDirectMemory(again, page) == 0);
    Require(sceKernelReleaseDirectMemory(right, page) == 0);
}

#endif

#if defined(__linux__) || defined(__APPLE__)
using WrittenPages = std::set<std::uintptr_t>;
using WatchCollector = bool (*)(std::uintptr_t, std::size_t, void (*)(void*, std::uintptr_t, std::uintptr_t), void*);

static WrittenPages CollectPages(const void* base, std::size_t offset, std::size_t bytes, WatchCollector collector = &GuestWriteWatch::GuestWriteWatchCollect_nid_postfix) {
    WrittenPages pages;
    Require(collector(reinterpret_cast<std::uintptr_t>(base) + offset, bytes, [](void* context, std::uintptr_t begin, std::uintptr_t end) {
        for (auto at = begin; at < end; at += 4096) static_cast<WrittenPages*>(context)->insert(at / 4096);
    }, &pages));
    return pages;
}

static WrittenPages PagesOf(std::initializer_list<std::pair<const void*, std::size_t>> pages) {
    WrittenPages set;
    for (const auto& [base, offset] : pages) set.insert((reinterpret_cast<std::uintptr_t>(base) + offset) / 4096);
    return set;
}

static WrittenPages PagesOfRange(const void* base, std::size_t offset, std::size_t bytes) {
    WrittenPages set;
    for (std::size_t at = 0; at < bytes; at += 4096) set.insert((reinterpret_cast<std::uintptr_t>(base) + offset + at) / 4096);
    return set;
}

static WrittenPages Joined(WrittenPages left, const WrittenPages& right) {
    left.insert(right.begin(), right.end());
    return left;
}

static void CheckDirectMemoryWriteWatch() {
    if (!GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) {
        std::puts("write watch unavailable: direct memory not tested");
        return;
    }
    constexpr std::size_t page = 0x4000;
    constexpr std::size_t small = 4096;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 3, 0, 0, &phys) == 0);
    void* first = nullptr;
    Require(sceKernelMapDirectMemory(&first, page * 3, 3, 0, phys, 0) == 0);
    const auto address = reinterpret_cast<std::uintptr_t>(first);
    auto* bytes = static_cast<volatile unsigned char*>(first);
    Require(GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(address, page * 3));
    Require(Written(first, page * 3, {{0, page * 3 / small}}));
    Require(Written(first, page * 3, {}));
    bytes[page + 5] = 1;
    Require(Written(first, page * 3, {{page / small, page / small + 1}}));
    void* alias = nullptr;
    Require(sceKernelMapDirectMemory(&alias, page, 3, 0, phys + page, 0) == 0);
    const auto aliasAddress = reinterpret_cast<std::uintptr_t>(alias);
    Require(GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(aliasAddress, page));
    Require(GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(address, page * 3));
    Require(CollectPages(first, 0, page * 3) == Joined(PagesOfRange(alias, 0, page), PagesOfRange(first, page, page)));
    Require(CollectPages(first, 0, page * 3).empty());
    void* same = static_cast<unsigned char*>(first) + page;
    Require(sceKernelMapDirectMemory(&same, page, 3, 0x10, phys + page, 0) == 0 && same == static_cast<unsigned char*>(first) + page);
    Require(GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(aliasAddress, page) && GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(address, page * 3));
    static_cast<void>(CollectPages(first, 0, page * 3));
    static_cast<volatile unsigned char*>(alias)[small] = 6;
    Require(CollectPages(first, 0, page * 3) == PagesOf({{alias, small}, {first, page + small}}));
    bytes[0] = 2;
    static_cast<volatile unsigned char*>(alias)[7] = 3;
    Require(bytes[page + 7] == 3);
    Require(CollectPages(first, 0, page * 3) == PagesOf({{first, 0}, {first, page}, {alias, 0}}));
    Require(CollectPages(alias, 0, page).empty());
    bytes[page + small * 2] = 4;
    Require(CollectPages(alias, 0, page) == PagesOf({{alias, small * 2}, {first, page + small * 2}}));
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(alias), page) == 0);
    Require(GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(address, page * 3));
    bytes[page + 9] = 5;
    Require(CollectPages(first, 0, page * 3) == PagesOf({{first, page}}));
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(first), page * 3) == 0);
    Require(!GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(address, page));
    void* flexible = nullptr;
    Require(sceKernelMapFlexibleMemory(&flexible, page * 3, 3, 0) == 0);
    Require(Written(flexible, page * 3, {{0, page * 3 / small}}));
    Require(Written(flexible, page * 3, {}));
    void* fixed = static_cast<unsigned char*>(flexible) + page;
    Require(sceKernelMapDirectMemory(&fixed, page, 3, 0x10, phys + page * 2, 0) == 0);
    Require(fixed == static_cast<unsigned char*>(flexible) + page);
    Require(GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(reinterpret_cast<std::uintptr_t>(flexible), page * 3));
    Require(Written(flexible, page * 3, {{page / small, page * 2 / small}}));
    Require(Written(flexible, page * 3, {}));
    static_cast<volatile unsigned char*>(fixed)[9] = 4;
    Require(Written(flexible, page * 3, {{page / small, page / small + 1}}));
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(flexible), page * 3) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page * 3) == 0);
}

static void CheckDirectMemoryWriteWatchFollowsRemovedMappings() {
    if (!GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) {
        std::puts("write watch unavailable: removed direct mappings not tested");
        return;
    }
    constexpr std::size_t page = 0x4000;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 4, 0, 0, &phys) == 0);
    void* whole = nullptr;
    Require(sceKernelMapDirectMemory(&whole, page * 4, 3, 0, phys, 0) == 0);
    const auto address = reinterpret_cast<std::uintptr_t>(whole);
    const auto watched = [](const void* pointer, std::size_t offset) { return GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(reinterpret_cast<std::uintptr_t>(pointer) + offset, page); };
    void* pair = nullptr;
    Require(sceKernelMapDirectMemory(&pair, page * 2, 3, 0, phys + page, 0) == 0);
    Require(watched(whole, 0) && watched(whole, page) && watched(whole, page * 2) && watched(whole, page * 3));
    Require(watched(pair, 0) && watched(pair, page));
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(pair), page) == 0);
    Require(watched(whole, page) && watched(pair, page));
    void* single = nullptr;
    Require(sceKernelMapDirectMemory(&single, page, 3, 0, phys + page, 0) == 0);
    Require(watched(single, 0) && watched(whole, 0) && watched(whole, page * 3));
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(single), page) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(static_cast<unsigned char*>(pair) + page), page) == 0);
    void* replaced = whole;
    Require(sceKernelMapDirectMemory(&replaced, page, 3, 0x10, phys + page * 3, 0) == 0 && replaced == whole);
    Require(watched(whole, 0) && watched(whole, page * 3));
    std::uintptr_t start = 0;
    std::uintptr_t end = 0;
    std::uint64_t offset = 0;
    int type = 0;
    Require(QueryDirectMapping(address, &start, &end, &offset, &type) && start == address && end == address + page && offset == static_cast<std::uint64_t>(phys) + page * 3);
    void* alone = nullptr;
    Require(sceKernelMapDirectMemory(&alone, page, 3, 0, phys, 0) == 0);
    Require(watched(alone, 0));
    void* again = nullptr;
    Require(sceKernelMapDirectMemory(&again, page, 3, 0, phys, 0) == 0);
    Require(watched(alone, 0) && watched(again, 0));
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(again), page) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(alone), page) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(whole), page * 4) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page * 4) == 0);
}

static void CheckDirectMemoryWriteWatchSeesWritesThroughAliases() {
    if (!GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) {
        std::puts("write watch unavailable: direct memory aliases not tested");
        return;
    }
    constexpr std::size_t page = 0x4000;
    constexpr std::size_t small = 4096;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 2, 0, 0, &phys) == 0);
    void* first = nullptr;
    Require(sceKernelMapDirectMemory(&first, page * 2, 3, 0, phys, 0) == 0);
    Require(CollectPages(first, 0, page * 2) == PagesOfRange(first, 0, page * 2));
    void* second = nullptr;
    Require(sceKernelMapDirectMemory(&second, page, 3, 0, phys + page, 0) == 0);
    Require(CollectPages(first, 0, page * 2, &GuestWriteWatch::GuestWriteWatchCollectFresh_nid_postfix) == Joined(PagesOfRange(second, 0, page), PagesOfRange(first, page, page)));
    Require(CollectPages(first, 0, page * 2, &GuestWriteWatch::GuestWriteWatchCollectFresh_nid_postfix).empty());
    static_cast<volatile unsigned char*>(second)[small + 1] = 6;
    Require(CollectPages(first, 0, page * 2, &GuestWriteWatch::GuestWriteWatchCollectArmed_nid_postfix) == PagesOf({{second, small}, {first, page + small}}));
    void* third = nullptr;
    Require(sceKernelMapDirectMemory(&third, page, 3, 0, phys + page, 0) == 0);
    Require(CollectPages(third, 0, page) == Joined(PagesOfRange(third, 0, page), Joined(PagesOfRange(second, 0, page), PagesOfRange(first, page, page))));
    static_cast<volatile unsigned char*>(third)[small * 3] = 7;
    Require(CollectPages(first, page, page) == PagesOf({{first, page + small * 3}, {second, small * 3}, {third, small * 3}}));
    Require(CollectPages(second, 0, page).empty() && CollectPages(third, 0, page).empty());
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(second), page) == 0);
    static_cast<volatile unsigned char*>(third)[2] = 8;
    Require(CollectPages(first, page, page) == PagesOf({{first, page}, {third, 0}}));
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(third), page) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(first), page * 2) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page * 2) == 0);
}

static void CheckDirectMemoryWriteWatchKeepsWritesOfRemovedMappings() {
    if (!GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) {
        std::puts("write watch unavailable: writes before an unmap not tested");
        return;
    }
    constexpr std::size_t page = 0x4000;
    constexpr std::size_t small = 4096;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 3, 0, 0, &phys) == 0);
    enum class Removal { Unmap, UnmapHalf, MapDirectOver, MapFlexibleOver };
    for (const auto removal : {Removal::Unmap, Removal::UnmapHalf, Removal::MapDirectOver, Removal::MapFlexibleOver}) {
        std::array<void*, 3> views{};
        for (auto& view : views) Require(sceKernelMapDirectMemory(&view, page * 2, 3, 0, phys, 0) == 0);
        const auto [first, second, third] = views;
        static_cast<void>(CollectPages(first, 0, page * 2));
        Require(CollectPages(first, 0, page * 2).empty());
        static_cast<volatile unsigned char*>(second)[small + 8] = 1;
        static_cast<volatile unsigned char*>(second)[page + small * 2 + 8] = 2;
        auto expected = PagesOf({{first, small}, {first, page + small * 2}, {third, small}, {third, page + small * 2}});
        if (removal != Removal::Unmap) expected.merge(PagesOf({{second, page + small * 2}}));
        void* over = second;
        if (removal == Removal::MapDirectOver) Require(sceKernelMapDirectMemory(&over, page, 3, 0x10, phys + page * 2, 0) == 0 && over == second);
        else if (removal == Removal::MapFlexibleOver) Require(sceKernelMapFlexibleMemory(&over, page, 3, 0x10) == 0 && over == second);
        else Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(second), removal == Removal::Unmap ? page * 2 : page) == 0);
        Require(CollectPages(first, 0, page * 2) == expected);
        Require(CollectPages(first, 0, page * 2).empty() && CollectPages(third, 0, page * 2).empty());
        if (removal == Removal::MapDirectOver || removal == Removal::MapFlexibleOver) Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(second), page) == 0);
        if (removal != Removal::Unmap) Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(second) + page, page) == 0);
        Require(CollectPages(first, 0, page * 2).empty());
        Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(first), page * 2) == 0);
        Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(third), page * 2) == 0);
    }
    Require(sceKernelReleaseDirectMemory(phys, page * 3) == 0);
}

static void CheckDirectMemoryWriteWatchDropsAliasOnRemap() {
    if (!GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) {
        std::puts("write watch unavailable: direct memory alias remap not tested");
        return;
    }
    constexpr std::size_t page = 0x4000;
    constexpr std::size_t small = 4096;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 2, 0, 0, &phys) == 0);
    void* first = nullptr;
    Require(sceKernelMapDirectMemory(&first, page, 3, 0, phys, 0) == 0);
    void* second = nullptr;
    Require(sceKernelMapDirectMemory(&second, page, 3, 0, phys, 0) == 0);
    static_cast<void>(CollectPages(first, 0, page));
    Require(CollectPages(second, 0, page).empty());
    static_cast<volatile unsigned char*>(second)[small] = 4;
    Require(CollectPages(first, 0, page) == PagesOf({{first, small}, {second, small}}));
    void* remapped = second;
    Require(sceKernelMapDirectMemory(&remapped, page, 3, 0x10, phys, 0) == 0 && remapped == second);
    Require(CollectPages(first, 0, page).empty() && CollectPages(second, 0, page).empty());
    Require(static_cast<volatile unsigned char*>(second)[small] == 4);
    static_cast<volatile unsigned char*>(second)[small] = 4;
    Require(sceKernelMapDirectMemory(&remapped, page, 3, 0x10, phys, 0) == 0 && remapped == second);
    Require(CollectPages(first, 0, page, &GuestWriteWatch::GuestWriteWatchCollectArmed_nid_postfix) == PagesOf({{first, small}, {second, small}}));
    Require(CollectPages(second, 0, page).empty());
    Require(sceKernelMprotect(second, page, 1) == 0);
    Require(sceKernelMapDirectMemory(&remapped, page, 3, 0x10, phys, 0) == 0 && remapped == second);
    Require(CollectPages(first, 0, page) == Joined(PagesOfRange(first, 0, page), PagesOfRange(second, 0, page)));
    Require(CollectPages(second, 0, page).empty());
    static_cast<volatile unsigned char*>(second)[small] = 4;
    Require(CollectPages(first, 0, page) == PagesOf({{first, small}, {second, small}}));
    Require(sceKernelMapDirectMemory(&remapped, page, 3, 0x10, phys + page, 0) == 0 && remapped == second);
    Require(GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(reinterpret_cast<std::uintptr_t>(second), page));
    Require(CollectPages(first, 0, page).empty());
    Require(CollectPages(second, 0, page) == PagesOfRange(second, 0, page));
    static_cast<volatile unsigned char*>(first)[small * 2] = 5;
    Require(CollectPages(first, 0, page) == PagesOf({{first, small * 2}}));
    Require(CollectPages(second, 0, page).empty());
    static_cast<volatile unsigned char*>(second)[small * 3] = 6;
    Require(CollectPages(first, 0, page).empty());
    Require(CollectPages(second, 0, page) == PagesOf({{second, small * 3}}));
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(second), page) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(first), page) == 0);
    void* split = nullptr;
    Require(sceKernelMapDirectMemory(&split, page * 2, 3, 0, phys, 0) == 0);
    Require(CollectPages(split, 0, page * 2) == PagesOfRange(split, 0, page * 2));
    void* splitPrefix = split;
    Require(sceKernelMapDirectMemory(&splitPrefix, page, 3, 0x10, phys, 0) == 0 && splitPrefix == split);
    Require(CollectPages(split, 0, page * 2).empty());
    void* splitFull = split;
    Require(sceKernelMapDirectMemory(&splitFull, page * 2, 3, 0x10, phys, 0) == 0 && splitFull == split);
    Require(CollectPages(split, 0, page * 2).empty());
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(split), page * 2) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page * 2) == 0);
}

#endif

#if defined(__linux__)
static double MapAcrossBackingsSeconds(std::int64_t phys, std::size_t backings) {
    constexpr std::size_t page = 0x4000;
    const auto threadSeconds = [] {
        timespec now{};
        Require(clock_gettime(CLOCK_THREAD_CPUTIME_ID, &now) == 0);
        return static_cast<double>(now.tv_sec) + static_cast<double>(now.tv_nsec) * 1e-9;
    };
    auto best = std::numeric_limits<double>::max();
    for (int attempt = 0; attempt < 3; ++attempt) {
        void* mapped = nullptr;
        const auto before = threadSeconds();
        Require(sceKernelMapDirectMemory(&mapped, page * backings, 3, 0, phys, 0) == 0);
        best = std::min(best, threadSeconds() - before);
        const auto last = reinterpret_cast<std::uintptr_t>(mapped) + page * (backings - 1);
        std::uintptr_t start = 0;
        std::uintptr_t end = 0;
        std::uint64_t offset = 0;
        int type = 0;
        Require(QueryNextDirectMapping(last, last + page, &start, &end, &offset) && start == last && end == last + page);
        Require(QueryDirectMapping(last, &start, &end, &offset, &type) && start == last && end == last + page);
        Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), page * backings) == 0);
    }
    return best;
}

static void CheckMappingCostFollowsTheMappingCount() {
    constexpr std::size_t page = 0x4000;
    constexpr std::size_t few = 1024;
    constexpr std::size_t many = few * 16;
    std::int64_t phys = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * many, 0, 0, &phys) == 0);
    Require(sceKernelReleaseDirectMemory(phys, page * many) == 0);
    for (std::size_t index = 0; index < many; ++index) {
        const auto wanted = phys + static_cast<std::int64_t>(page * index);
        std::int64_t piece = 0;
        Require(sceKernelAllocateDirectMemory(wanted, wanted + static_cast<std::int64_t>(page), page, 0, 0, &piece) == 0 && piece == wanted);
    }
    const auto small = MapAcrossBackingsSeconds(phys, few);
    const auto large = MapAcrossBackingsSeconds(phys, many);
    Require(large <= small * 48);
    Require(sceKernelReleaseDirectMemory(phys, page * many) == 0);
}
#endif

static void CheckOverlapQueriesSeeRangesStartingBelowTheAddress() {
    constexpr std::size_t page = 0x4000;
    constexpr std::size_t many = 4096;
    constexpr std::uintptr_t first = 0x7f0000000000ull;
    for (std::size_t index = 0; index < many; ++index) {
        GuestAllocations::Mutation mutation;
        mutation.Add(reinterpret_cast<void*>(first + page * 2 * index), page, true, true, false);
    }
    const auto last = first + page * 2 * (many - 1);
    const auto inside = reinterpret_cast<const void*>(last + page / 2);
    const auto atBase = reinterpret_cast<const void*>(last);
    const auto before = reinterpret_cast<const void*>(last - page / 2);
    Require(GuestAllocations::GuestAllocationsOverlaps_nid_postfix(nullptr, inside, 1));
    Require(GuestAllocations::GuestAllocationsOverlaps_nid_postfix(nullptr, atBase, 1));
    Require(!GuestAllocations::GuestAllocationsOverlaps_nid_postfix(nullptr, before, 1));
    bool refused = false;
    try {
        GuestAllocations::GuestAllocationsRequireAvailable_nid_postfix(nullptr, inside, 1);
    } catch (const std::exception&) {
        refused = true;
    }
    Require(refused);
    refused = false;
    try {
        GuestAllocations::GuestAllocationsRequireAvailable_nid_postfix(nullptr, before, 1);
    } catch (const std::exception&) {
        refused = true;
    }
    Require(!refused);
    for (std::size_t index = 0; index < many; ++index) {
        GuestAllocations::Mutation mutation;
        mutation.Remove(reinterpret_cast<const void*>(first + page * 2 * index));
    }
}

#if defined(__linux__) || defined(_WIN32)
static void CheckRegularFileMapping() {
    constexpr std::size_t page = 0x4000;
    const auto path = std::filesystem::path("anyps5-file-mapping-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".bin");
    {
        std::ofstream stream(path, std::ios::binary);
        std::vector<char> seed(page * 2, 0x11);
        std::fill(seed.begin() + page, seed.end(), 0x22);
        stream.write(seed.data(), static_cast<std::streamsize>(seed.size()));
    }
    const auto byteAt = [&](int fd, std::int64_t offset) {
        unsigned char byte = 0;
        Require(sceKernelPread(fd, &byte, 1, offset) == 1);
        return byte;
    };
    const int fd = sceKernelOpen(path.string().c_str(), SCE_KERNEL_O_RDWR, 0);
    Require(fd >= 0);
    auto* shared = static_cast<volatile unsigned char*>(mmap_nid_postfix(nullptr, page * 2, 3, 0x1, fd, 0));
    Require(shared != reinterpret_cast<void*>(static_cast<std::uintptr_t>(-1)));
    Require(shared[0] == 0x11 && shared[page] == 0x22);
    const unsigned char written = 0x33;
    Require(sceKernelPwrite(fd, &written, 1, page + 7) == 1);
    Require(shared[page + 7] == 0x33);
    shared[5] = 0x77;
    Require(munmap_nid_postfix(const_cast<unsigned char*>(shared), page * 2) == 0);
    Require(byteAt(fd, 5) == 0x77);
    auto* privateCopy = static_cast<volatile unsigned char*>(mmap_nid_postfix(nullptr, page, 3, 0x2, fd, 0));
    Require(privateCopy != reinterpret_cast<void*>(static_cast<std::uintptr_t>(-1)));
    Require(privateCopy[5] == 0x77);
    privateCopy[6] = 0x66;
    Require(munmap_nid_postfix(const_cast<unsigned char*>(privateCopy), page) == 0);
    Require(byteAt(fd, 6) == 0x11);
    auto* second = static_cast<volatile unsigned char*>(mmap_nid_postfix(nullptr, page, 1, 0x1, fd, page));
    Require(second != reinterpret_cast<void*>(static_cast<std::uintptr_t>(-1)) && second[0] == 0x22);
    Require(munmap_nid_postfix(const_cast<unsigned char*>(second), page) == 0);
    Require(sceKernelClose(fd) == 0);
    const int readOnly = sceKernelOpen(path.string().c_str(), SCE_KERNEL_O_RDONLY, 0);
    Require(readOnly >= 0);
    *__error_nid_postfix() = 0;
    Require(mmap_nid_postfix(nullptr, page, 3, 0x1, readOnly, 0) == reinterpret_cast<void*>(static_cast<std::uintptr_t>(-1)) && *__error_nid_postfix() == 13);
    auto* readable = static_cast<volatile unsigned char*>(mmap_nid_postfix(nullptr, page, 1, 0x1, readOnly, 0));
    Require(readable != reinterpret_cast<void*>(static_cast<std::uintptr_t>(-1)) && readable[5] == 0x77);
    *__error_nid_postfix() = 0;
    Require(mprotect_nid_postfix(const_cast<unsigned char*>(readable), page, 3) == -1 && *__error_nid_postfix() == 13);
    Require(mprotect_nid_postfix(const_cast<unsigned char*>(readable), page, 1) == 0);
    Require(readable[5] == 0x77);
    Require(munmap_nid_postfix(const_cast<unsigned char*>(readable), page) == 0);
    Require(sceKernelClose(readOnly) == 0);
    constexpr std::size_t tail = 0x1100;
    constexpr std::size_t hostPage = 0x1000;
    std::filesystem::resize_file(path, page + tail);
    const int partial = sceKernelOpen(path.string().c_str(), SCE_KERNEL_O_RDONLY, 0);
    Require(partial >= 0);
    auto* rounded = static_cast<volatile unsigned char*>(mmap_nid_postfix(nullptr, page * 2, 1, 0x1, partial, 0));
    Require(rounded != reinterpret_cast<void*>(static_cast<std::uintptr_t>(-1)));
    Require(rounded[5] == 0x77 && rounded[page] == 0x22 && rounded[page + 7] == 0x33 && rounded[page + tail - 1] == 0x22);
    for (std::size_t at = page + tail; at < page + 2 * hostPage; ++at) Require(rounded[at] == 0);
#ifdef _WIN32
    for (std::size_t at = page + 2 * hostPage; at < page * 2; ++at) Require(rounded[at] == 0);
#endif
    Require(munmap_nid_postfix(const_cast<unsigned char*>(rounded), page * 2) == 0);
    for (const int kind : {0x1, 0x2}) {
        auto* longer = static_cast<volatile unsigned char*>(mmap_nid_postfix(nullptr, page * 3, 1, kind, partial, 0));
        Require(longer != reinterpret_cast<void*>(static_cast<std::uintptr_t>(-1)));
        Require(longer[5] == 0x77 && longer[page + tail - 1] == 0x22 && longer[page + tail] == 0);
        Require(mprotect_nid_postfix(const_cast<unsigned char*>(longer), page * 3, kind == 0x1 ? 1 : 3) == 0);
#ifdef _WIN32
        MEMORY_BASIC_INFORMATION pastEnd{};
        Require(VirtualQuery(const_cast<unsigned char*>(longer) + page * 2, &pastEnd, sizeof(pastEnd)) == sizeof(pastEnd));
        Require(pastEnd.State == MEM_RESERVE && reinterpret_cast<std::uintptr_t>(pastEnd.BaseAddress) + pastEnd.RegionSize >= reinterpret_cast<std::uintptr_t>(longer) + page * 3);
#endif
        Require(munmap_nid_postfix(const_cast<unsigned char*>(longer), page * 3) == 0);
    }
    auto* beyond = mmap_nid_postfix(nullptr, page, 1, 0x1, partial, page * 4);
    Require(beyond != reinterpret_cast<void*>(static_cast<std::uintptr_t>(-1)));
    Require(munmap_nid_postfix(beyond, page) == 0);
    Require(sceKernelClose(partial) == 0);
    Require(std::filesystem::file_size(path) == page + tail);
    const int partialWritable = sceKernelOpen(path.string().c_str(), SCE_KERNEL_O_RDWR, 0);
    Require(partialWritable >= 0);
    auto* roundedWritable = static_cast<volatile unsigned char*>(mmap_nid_postfix(nullptr, page * 2, 3, 0x1, partialWritable, 0));
    Require(roundedWritable != reinterpret_cast<void*>(static_cast<std::uintptr_t>(-1)));
    const unsigned char nearEnd = 0x44;
    Require(sceKernelPwrite(partialWritable, &nearEnd, 1, page + tail - 2) == 1);
    Require(roundedWritable[page + tail - 2] == 0x44);
    roundedWritable[page + tail - 1] = 0x55;
    roundedWritable[page + tail] = 0x66;
#ifdef _WIN32
    roundedWritable[page * 2 - 1] = 0x66;
    Require(roundedWritable[page * 2 - 1] == 0x66);
#endif
    Require(munmap_nid_postfix(const_cast<unsigned char*>(roundedWritable), page * 2) == 0);
    Require(byteAt(partialWritable, page + tail - 1) == 0x55);
    Require(sceKernelClose(partialWritable) == 0);
    Require(std::filesystem::file_size(path) == page + tail);
    int ends[2] = {-1, -1};
#ifdef _WIN32
    Require(_pipe(ends, 4096, _O_BINARY) == 0);
#else
    Require(pipe(ends) == 0);
#endif
    *__error_nid_postfix() = 0;
    Require(mmap_nid_postfix(nullptr, page, 1, 0x1, ends[0], 0) == reinterpret_cast<void*>(static_cast<std::uintptr_t>(-1)) && *__error_nid_postfix() == 45);
#ifdef _WIN32
    _close(ends[0]);
    _close(ends[1]);
#else
    close(ends[0]);
    close(ends[1]);
#endif
    Require(std::filesystem::remove(path));
}

static bool CheckExecutableSharedMappings() {
    constexpr std::size_t page = 0x4000;
    const auto failed = reinterpret_cast<void*>(static_cast<std::uintptr_t>(-1));
    const auto code = [](std::uint32_t value) {
        std::array<unsigned char, 6> bytes{0xb8, 0, 0, 0, 0, 0xc3};
        std::memcpy(bytes.data() + 1, &value, sizeof(value));
        return bytes;
    };
    const auto call = [](const volatile unsigned char* at) {
        int (*function)();
        const void* address = const_cast<const unsigned char*>(at);
        std::memcpy(&function, &address, sizeof(function));
        return static_cast<std::uint32_t>(function());
    };
    const auto check = [&](int writer, int fd, int access, bool executable) {
        for (int protection = 0; protection <= 7; ++protection) {
            if (!executable && (protection & 4) != 0) continue;
            const auto stored = code(0x100 + protection);
            Require(sceKernelPwrite(writer, stored.data(), stored.size(), page) == static_cast<std::int64_t>(stored.size()));
            int refusal = 0;
            if ((access == 0 && (protection & 2) != 0) || (access == 1 && (protection & 1) != 0)) refusal = 13;
#ifdef _WIN32
            else if (access == 1) refusal = 45;
#else
            else if (access == 1) refusal = 13;
#endif
            *__error_nid_postfix() = 0;
            auto* mapped = static_cast<volatile unsigned char*>(mmap_nid_postfix(nullptr, page * 2, protection, 0x1, fd, 0));
            if (refusal != 0) {
                Require(mapped == failed && *__error_nid_postfix() == refusal);
                continue;
            }
            Require(mapped != failed);
            if ((protection & 4) != 0) Require(call(mapped + page) == 0x100u + protection);
            else if ((protection & 3) != 0) Require(std::memcmp(const_cast<unsigned char*>(mapped) + page, stored.data(), stored.size()) == 0);
            if ((protection & 2) != 0) {
                const auto written = code(0x200 + protection);
                std::memcpy(const_cast<unsigned char*>(mapped), written.data(), written.size());
                std::array<unsigned char, 6> back{};
                Require(sceKernelPread(writer, back.data(), back.size(), 0) == static_cast<std::int64_t>(back.size()) && back == written);
                if ((protection & 4) != 0) Require(call(mapped) == 0x200u + protection);
            }
            Require(munmap_nid_postfix(const_cast<unsigned char*>(mapped), page * 2) == 0);
        }
    };
    const auto stamp = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const auto path = std::filesystem::path("anyps5-executable-mapping-" + stamp + ".bin");
    {
        std::ofstream stream(path, std::ios::binary);
        const std::vector<char> seed(page + 0x100, 0);
        stream.write(seed.data(), static_cast<std::streamsize>(seed.size()));
    }
    const int file = sceKernelOpen(path.string().c_str(), SCE_KERNEL_O_RDWR, 0);
    const int fileReader = sceKernelOpen(path.string().c_str(), SCE_KERNEL_O_RDONLY, 0);
    const int fileWriter = sceKernelOpen(path.string().c_str(), SCE_KERNEL_O_WRONLY, 0);
    Require(file >= 0 && fileReader >= 0 && fileWriter >= 0);
    check(file, file, 2, true);
    check(file, fileReader, 0, true);
    check(file, fileWriter, 1, true);
    Require(sceKernelClose(fileWriter) == 0 && sceKernelClose(fileReader) == 0 && sceKernelClose(file) == 0);
    Require(std::filesystem::remove(path));
    const int anonymous = shm_open_nid_postfix(reinterpret_cast<const char*>(1), SCE_KERNEL_O_RDWR, 0600);
    Require(anonymous >= 0 && ftruncate_nid_postfix(anonymous, page * 2) == 0);
    check(anonymous, anonymous, 2, true);
    Require(close_nid_postfix(anonymous) == 0);
#ifdef _WIN32
    const bool namedExecutable = true;
#else
    struct statvfs sharedMemoryMount{};
    Require(statvfs("/dev/shm", &sharedMemoryMount) == 0);
    const bool namedExecutable = (sharedMemoryMount.f_flag & ST_NOEXEC) == 0;
#endif
    const auto name = "/anyps5-executable-mapping-" + stamp;
    const int named = shm_open_nid_postfix(name.c_str(), SCE_KERNEL_O_RDWR | SCE_KERNEL_O_CREAT | SCE_KERNEL_O_EXCL, 0600);
    Require(named >= 0 && ftruncate_nid_postfix(named, page * 2) == 0);
    const int namedReader = shm_open_nid_postfix(name.c_str(), SCE_KERNEL_O_RDONLY, 0);
    Require(namedReader >= 0);
    check(named, named, 2, namedExecutable);
    check(named, namedReader, 0, namedExecutable);
    Require(close_nid_postfix(namedReader) == 0 && close_nid_postfix(named) == 0 && shm_unlink_nid_postfix(name.c_str()) == 0);
    int jit = -1;
    Require(sceKernelJitCreateSharedMemory(nullptr, page * 2, 7, &jit) == 0 && jit >= 0);
    check(jit, jit, 2, true);
    Require(close_nid_postfix(jit) == 0);
    if (!namedExecutable) std::puts("skipped, the host mounts /dev/shm noexec, so named shared memory is not mapped executable");
    return namedExecutable;
}
#endif

static void CheckMappedLeasesPreserveReadableRuns() {
    constexpr std::uintptr_t base = 0x7e0000000000ull;
    constexpr std::size_t page = 0x4000;
    const auto pointer = [&](std::size_t index) { return reinterpret_cast<void*>(base + index * page); };
    {
        GuestAllocations::Mutation mutation;
        for (std::size_t index = 0; index < 8; ++index) mutation.Add(pointer(index), page, index != 3, index != 3 && index != 4, index != 3 && index != 5);
        mutation.Add(pointer(8), page, false, false, true, true);
        mutation.Add(pointer(9), page, false, false, true, true);
    }
    const auto weak = [&](std::size_t index) { return std::weak_ptr<const GuestAllocations::Range>(GuestAllocations::GuestAllocationsLookup_nid_postfix(base + index * page, false)); };
    const auto verify = [&](const GuestAllocations::Mapped& mapped, std::initializer_list<std::size_t> expected) {
        const auto lease = GuestAllocations::GuestAllocationsAcquireMapped_nid_no_patch(mapped);
        Require(lease.size() == expected.size());
        std::size_t position = 0;
        for (const auto index : expected) Require(lease[position++]->address == base + index * page);
    };
    verify({}, {});
    verify({weak(1)}, {0, 1, 2});
    verify({weak(2), weak(0), weak(1), weak(1)}, {0, 1, 2});
    verify({weak(3)}, {});
    verify({weak(4)}, {4});
    verify({weak(5)}, {5});
    verify({weak(7), weak(1)}, {0, 1, 2, 6, 7});
    verify({weak(8)}, {8, 9});
    verify({weak(7), weak(8)}, {6, 7, 8, 9});
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(pointer(12), page, true, true, true, false);
        mutation.Add(pointer(13), page, true, true, true, true);
        mutation.Add(pointer(14), page, true, false, true, false);
        mutation.Add(pointer(15), page, true, false, true, true);
    }
    verify({weak(12)}, {12, 13});
    verify({weak(14)}, {14});
    verify({weak(15)}, {15});
    {
        GuestAllocations::Mutation mutation;
        for (std::size_t index = 12; index < 16; ++index) mutation.Remove(pointer(index));
    }
    auto stale = std::make_shared<const GuestAllocations::Range>(*GuestAllocations::GuestAllocationsLookup_nid_postfix(base + page, false));
    {
        GuestAllocations::Mutation mutation;
        mutation.Remove(pointer(1));
        mutation.Add(pointer(1), page, true, true, true);
    }
    verify({stale}, {});
    stale.reset();
    verify({weak(1)}, {0, 1, 2});
    {
        const auto lease = GuestAllocations::GuestAllocationsAcquireMapped_nid_no_patch({weak(1)});
        auto neighbor = weak(0);
        Require(neighbor.use_count() >= 2);
        {
            GuestAllocations::Mutation mutation;
            mutation.Add(pointer(10), page, true, true, true);
        }
        Require(lease.size() == 3 && neighbor.use_count() >= 2);
    }
    {
        GuestAllocations::Mutation mutation;
        mutation.Remove(pointer(1));
    }
    verify({weak(0)}, {0});
    verify({weak(2)}, {2});
    {
        GuestAllocations::Mutation mutation;
        for (std::size_t index = 0; index < 10; ++index) if (index != 1) mutation.Remove(pointer(index));
        mutation.Remove(pointer(10));
    }
    verify({weak(0)}, {});
}

static void CheckVirtualQuerySplitFlexibleRanges() {
    constexpr std::size_t page = 0x4000;
    void* mapped = nullptr;
    Require(sceKernelMapFlexibleMemory(&mapped, page * 3, 3, 0) == 0);
    auto* bytes = static_cast<unsigned char*>(mapped);
    bytes[0] = 17;
    bytes[page * 2] = 29;
    Require(sceKernelMprotect(bytes + page, page, 1) == 0);
    for (std::size_t index = 0; index < 3; ++index) {
        VirtualQueryInfo info{};
        Require(sceKernelVirtualQuery(bytes + page * index, 0, &info, sizeof(info)) == 0);
        Require(info.start == reinterpret_cast<std::uintptr_t>(bytes + page * index));
        Require(info.end == info.start + page);
        Require(info.protection == (index == 1 ? 1 : 3));
        Require(info.is_committed && info.is_flexible && !info.is_direct && !info.is_stack);
    }
    VirtualQueryInfo stack{};
    Require(sceKernelVirtualQuery(__builtin_frame_address(0), 0, &stack, sizeof(stack)) == 0);
    Require(stack.is_committed && stack.is_flexible && stack.is_stack && !stack.is_direct);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(bytes + page), page) == 0);
    for (std::size_t index : {std::size_t{0}, std::size_t{2}}) {
        VirtualQueryInfo info{};
        Require(sceKernelVirtualQuery(bytes + page * index, 0, &info, sizeof(info)) == 0);
        Require(info.start == reinterpret_cast<std::uintptr_t>(bytes + page * index));
        Require(info.end == info.start + page);
    }
    VirtualQueryInfo next{};
    Require(sceKernelVirtualQuery(bytes + page, 1, &next, sizeof(next)) == 0);
    Require(next.start == reinterpret_cast<std::uintptr_t>(bytes + page * 2));
    Require(next.end == next.start + page && next.protection == 3);
    Require(bytes[0] == 17 && bytes[page * 2] == 29);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(bytes), page) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(bytes + page * 2), page) == 0);
}

static void CheckVirtualQueryWireLayout() {
    constexpr std::size_t page = 0x4000;
    constexpr char name[] = "query wire layout";
    void* mapped = nullptr;
    Require(sceKernelMapNamedFlexibleMemory(&mapped, page, 3, 0, name) == 0);
    struct {
        std::array<unsigned char, 16> before;
        VirtualQueryInfo info;
        std::array<unsigned char, 16> after;
    } result{};
    result.before.fill(0xa5);
    result.after.fill(0x5a);
    Require(sceKernelVirtualQuery(mapped, 0, &result.info, 72) == 0);
    const auto* bytes = reinterpret_cast<const unsigned char*>(&result.info);
    std::uintptr_t start = 0, end = 0;
    std::int32_t protection = 0;
    std::memcpy(&start, bytes, sizeof(start));
    std::memcpy(&end, bytes + 8, sizeof(end));
    std::memcpy(&protection, bytes + 24, sizeof(protection));
    Require(start == reinterpret_cast<std::uintptr_t>(mapped) && end == start + page);
    Require(protection == 3 && bytes[32] == 0x11);
    Require(std::memcmp(bytes + 33, name, sizeof(name)) == 0);
    Require(bytes[65] == 0 && bytes[66] == 0);
    Require(std::all_of(bytes + 67, bytes + 72, [](auto byte) { return byte == 0; }));
    Require(std::all_of(result.before.begin(), result.before.end(), [](auto byte) { return byte == 0xa5; }));
    Require(std::all_of(result.after.begin(), result.after.end(), [](auto byte) { return byte == 0x5a; }));
    Require(sceKernelClearVirtualRangeName(mapped, page) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), page) == 0);
}

static void CheckVirtualQueryForNonReadableGuestRange() {
    constexpr std::size_t page = 0x4000;
    auto* mapped = static_cast<unsigned char*>(mmap_nid_postfix(nullptr, page, 3, 0x1002, -1, 0));
    const auto failed = reinterpret_cast<void*>(static_cast<std::uintptr_t>(-1));
    Require(mapped != failed);
    Require(mprotect_nid_postfix(mapped, page, 0) == 0);
    VirtualQueryInfo info{};
    Require(sceKernelVirtualQuery(mapped, 0, &info, sizeof(info)) == 0);
    Require(info.start == reinterpret_cast<std::uintptr_t>(mapped));
    Require(info.end == info.start + page && info.protection == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), page) == 0);
}

static void CheckPosixFixedAnonymousMapping() {
    constexpr std::size_t page = 0x4000;
    constexpr int fixed = 0x1012;
    constexpr int exclusive = 0x5012;
    const auto failed = reinterpret_cast<void*>(static_cast<std::uintptr_t>(-1));
    void* reservation = nullptr;
    Require(sceKernelReserveVirtualRange(&reservation, page * 4, 0, 0) == 0);
    auto* memory = static_cast<unsigned char*>(reservation);
    Require(mmap_nid_postfix(memory, page, 3, fixed, -1, 0) == memory);
    Require(std::all_of(memory, memory + page, [](unsigned char value) { return value == 0; }));
    memory[0] = 0x31;
    memory[page - 1] = 0x32;
    Require(memory[0] == 0x31 && memory[page - 1] == 0x32);
    Require(mmap_nid_postfix(memory, page, 3, fixed, -1, 0) == memory);
    Require(std::all_of(memory, memory + page, [](unsigned char value) { return value == 0; }));
    memory[0] = 0x41;
    memory[page - 1] = 0x42;
    Require(mmap_nid_postfix(memory, page, 3, exclusive, -1, 0) == memory);
    Require(std::all_of(memory, memory + page, [](unsigned char value) { return value == 0; }));
    memory[0] = 0x41;
    memory[page - 1] = 0x42;
    Require(mmap_nid_postfix(memory + page, page, 3, exclusive, -1, 0) == memory + page);
    Require(std::all_of(memory + page, memory + page * 2, [](unsigned char value) { return value == 0; }));
    Require(memory[0] == 0x41 && memory[page - 1] == 0x42);
    Require(mmap_nid_postfix(memory + page, page * 2, 3, fixed, -1, 0) == memory + page);
    memory[page] = 0x51;
    memory[page * 2 - 1] = 0x52;
    memory[page * 2] = 0x61;
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(memory + page * 3), page) == 0);
    Require(mmap_nid_postfix(memory + page * 3, page, 3, exclusive, -1, 0) == memory + page * 3);
    Require(std::all_of(memory + page * 3, memory + page * 4, [](unsigned char value) { return value == 0; }));
    Require(memory[page * 2] == 0x61 && memory[page] == 0x51 && memory[page * 2 - 1] == 0x52);
    memory[page * 4 - 1] = 0x62;
    Require(memory[page * 4 - 1] == 0x62);
    Require(mmap_nid_postfix(memory + page * 2, page + 1, 3, fixed, -1, 0) == memory + page * 2);
    Require(std::all_of(memory + page * 2, memory + page * 4, [](unsigned char value) { return value == 0; }));
    Require(memory[0] == 0x41 && memory[page - 1] == 0x42);
    Require(memory[page] == 0x51 && memory[page * 2 - 1] == 0x52);
    memory[page * 4 - 1] = 0x71;
    Require(memory[page * 4 - 1] == 0x71);
    const auto invalid = [&](void* address, std::size_t length, int protection, int flags, int descriptor, std::int64_t offset) {
        *__error_nid_postfix() = 0;
        Require(mmap_nid_postfix(address, length, protection, flags, descriptor, offset) == failed);
        Require(*__error_nid_postfix() == 22);
        Require(memory[0] == 0x41 && memory[page * 4 - 1] == 0x71);
    };
    invalid(memory, 0, 3, fixed, -1, 0);
    invalid(memory, std::numeric_limits<std::size_t>::max(), 3, fixed, -1, 0);
    invalid(memory + 1, page, 3, fixed, -1, 0);
    invalid(nullptr, page, 3, fixed, -1, 0);
    invalid(memory, page, 8, fixed, -1, 0);
    invalid(memory, page, 3, fixed, 0, 0);
    invalid(memory, page, 3, fixed, -1, 1);
    invalid(memory, page, 3, fixed, -1, -1);
    invalid(nullptr, page, 3, 0x5002, -1, 0);
    std::uintptr_t arenaBase = 0;
    std::size_t arenaBytes = 0;
    GuestArena::GuestArenaRange_nid_postfix(&arenaBase, &arenaBytes);
    Require(arenaBase >= page && arenaBytes >= page);
    invalid(reinterpret_cast<void*>(arenaBase - page), page, 3, fixed, -1, 0);
    invalid(reinterpret_cast<void*>(arenaBase + arenaBytes), page, 3, fixed, -1, 0);
    invalid(reinterpret_cast<void*>(arenaBase + arenaBytes - page), page * 2, 3, fixed, -1, 0);
    invalid(reinterpret_cast<void*>(std::numeric_limits<std::uintptr_t>::max() - page + 1), page * 2, 3, fixed, -1, 0);
    Require(munmap_nid_postfix(memory, page * 4) == 0);
}

static void CheckPosixFixedAnonymousReleasesFlexibleAccounting() {
    constexpr std::size_t page = 0x4000;
    constexpr int fixed = 0x1012;
    constexpr int fixedShared = 0x1011;
    std::size_t before = 0;
    std::size_t available = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&before) == 0);
    void* base = nullptr;
    Require(sceKernelMapFlexibleMemory(&base, page * 3, 3, 0) == 0 && base != nullptr);
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == before - page * 3);
    auto* bytes = static_cast<unsigned char*>(base);
    bytes[0] = 0x31;
    bytes[page] = 0x41;
    bytes[page * 2] = 0x51;
    Require(mmap_nid_postfix(bytes + page, page, 3, fixed, -1, 0) == bytes + page);
    Require(bytes[0] == 0x31 && bytes[page] == 0 && bytes[page * 2] == 0x51);
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == before - page * 2);
    Require(mmap_nid_postfix(bytes + page * 2, page, 3, fixedShared, -1, 0) == bytes + page * 2);
    Require(bytes[0] == 0x31 && bytes[page * 2] == 0);
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == before - page);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(base), page * 3) == 0);
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == before);
    void* shared = mmap_nid_postfix(nullptr, page, 3, 0x1001, -1, 0);
    Require(shared != reinterpret_cast<void*>(static_cast<std::uintptr_t>(-1)));
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == before);
    Require(munmap_nid_postfix(shared, page) == 0);
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == before);
}

#if defined(__linux__) || defined(_WIN32)
static void CheckPosixFixedFileReleasesFlexibleAccounting() {
    constexpr std::size_t page = 0x4000;
#ifdef _WIN32
    constexpr int fixedFile = 0x12;
#else
    constexpr int fixedFile = 0x11;
#endif
    const auto path = std::filesystem::path("anyps5-fixed-file-accounting-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".bin");
    {
        std::ofstream stream(path, std::ios::binary);
        std::vector<char> data(page, 0x6d);
        stream.write(data.data(), static_cast<std::streamsize>(data.size()));
    }
    const int fd = sceKernelOpen(path.string().c_str(), SCE_KERNEL_O_RDONLY, 0);
    Require(fd >= 0);
    std::size_t before = 0;
    std::size_t available = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&before) == 0);
    void* base = nullptr;
    Require(sceKernelMapFlexibleMemory(&base, page * 3, 3, 0) == 0 && base != nullptr);
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == before - page * 3);
    auto* bytes = static_cast<unsigned char*>(base);
    bytes[0] = 0x31;
    bytes[page * 2] = 0x51;
    Require(mmap_nid_postfix(bytes + page, page, 1, fixedFile, fd, 0) == bytes + page);
    Require(bytes[0] == 0x31 && bytes[page] == 0x6d && bytes[page * 2] == 0x51);
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == before - page * 2);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(base), page * 3) == 0);
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == before);
    Require(sceKernelClose(fd) == 0);
    std::filesystem::remove(path);
}
#endif

static void CheckSceKernelMmap() {
    constexpr std::size_t page = 0x4000;
    void* mapped = nullptr;
    Require(sceKernelMmap(nullptr, page, 3, 0x1002, -1, 0, &mapped) == 0 && mapped != nullptr);
    static_cast<volatile unsigned char*>(mapped)[page - 1] = 7;
    Require(static_cast<volatile unsigned char*>(mapped)[page - 1] == 7);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), page) == 0);
    void* untouched = &mapped;
    Require(sceKernelMmap(nullptr, 0, 3, 0x1002, -1, 0, &untouched) == static_cast<int>(0x80020016u));
    Require(untouched == &mapped);
    void* probe = nullptr;
    Require(sceKernelMmap(nullptr, page, 3, 0x1002, -1, 0, &probe) == 0 && probe != nullptr);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(probe), page) == 0);
    VirtualQueryInfo kept{};
    for (void** res : {static_cast<void**>(nullptr), reinterpret_cast<void**>(0x10)}) {
        errno = 71;
        Require(Faults([&] { sceKernelMmap(probe, page, 3, 0x1012, -1, 0, res); }));
        Require(errno == 71);
        Require(sceKernelVirtualQuery(probe, 0, &kept, sizeof(kept)) == 0 && kept.start == reinterpret_cast<std::uintptr_t>(probe));
        Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(probe), page) == 0);
    }
}

static void CheckPosixMappingFlags() {
    constexpr std::size_t page = 0x4000;
    constexpr std::size_t fourMegabytes = std::size_t{1} << 22;
    constexpr int alignedFourMegabytes = 22 << 24;
    const auto failed = reinterpret_cast<void*>(static_cast<std::uintptr_t>(-1));
    const auto zeroed = [](const unsigned char* bytes, std::size_t length) {
        return std::all_of(bytes, bytes + length, [](unsigned char value) { return value == 0; });
    };
    const auto reject = [&](void* address, int protection, int flags, int fd, std::int64_t offset, int error) {
        *__error_nid_postfix() = 0;
        Require(mmap_nid_postfix(address, page, protection, flags, fd, offset) == failed);
        Require(*__error_nid_postfix() == error);
    };
    auto* shared = static_cast<unsigned char*>(mmap_nid_postfix(nullptr, page * 2, 3, 0x1001, -1, 0));
    Require(shared != failed && (reinterpret_cast<std::uintptr_t>(shared) & (page - 1)) == 0 && zeroed(shared, page * 2));
    shared[0] = 0x11;
    shared[page * 2 - 1] = 0x12;
    Require(shared[0] == 0x11 && shared[page * 2 - 1] == 0x12);
    Require(mmap_nid_postfix(shared, page, 3, 0x1011, -1, 0) == shared);
    Require(zeroed(shared, page) && shared[page * 2 - 1] == 0x12);
    Require(mmap_nid_postfix(shared + page, page, 3, 0x5011, -1, 0) == shared + page);
    Require(zeroed(shared, page * 2));
    shared[page] = 0x13;
    reject(shared, 3, 0x1011, 0, 0, 22);
    reject(shared, 3, 0x1011, -1, 1, 22);
    reject(shared + 1, 3, 0x1011, -1, 0, 22);
    Require(shared[page] == 0x13);
    Require(munmap_nid_postfix(shared, page * 2) == 0);
    reject(nullptr, 3, 0x1001, 0, 0, 22);
    reject(nullptr, 3, 0x1001, -1, 1, 22);
    reject(nullptr, 3, 0x5001, -1, 0, 22);
    reject(nullptr, 8, 0x1001, -1, 0, 22);
    for (int hint : {0x200, 0x800, 0x20000, 0x40000}) {
        for (int kind : {0x1, 0x2}) {
            auto* mapped = static_cast<unsigned char*>(mmap_nid_postfix(nullptr, page, 3, 0x1000 | kind | hint, -1, 0));
            Require(mapped != failed && zeroed(mapped, page));
            mapped[page - 1] = 0x21;
            Require(mapped[page - 1] == 0x21);
            Require(munmap_nid_postfix(mapped, page) == 0);
            reject(nullptr, 3, 0x1000 | kind | hint, 0, 0, 22);
        }
    }
    for (int kind : {0x1001, 0x1002}) {
        auto* aligned = static_cast<unsigned char*>(mmap_nid_postfix(nullptr, page, 3, kind | alignedFourMegabytes, -1, 0));
        Require(aligned != failed && (reinterpret_cast<std::uintptr_t>(aligned) & (fourMegabytes - 1)) == 0 && zeroed(aligned, page));
        Require(munmap_nid_postfix(aligned, page) == 0);
    }
    auto* smallest = static_cast<unsigned char*>(mmap_nid_postfix(nullptr, page, 3, 0x1002 | (14 << 24), -1, 0));
    Require(smallest != failed && (reinterpret_cast<std::uintptr_t>(smallest) & (page - 1)) == 0);
    Require(munmap_nid_postfix(smallest, page) == 0);
    reject(nullptr, 3, 0x1002 | (2 << 24), -1, 0, 22);
    reject(nullptr, 3, 0x1002 | (13 << 24), -1, 0, 22);
    reject(nullptr, 3, 0x1002 | (64 << 24), -1, 0, 22);
    reject(nullptr, 3, static_cast<int>(0xFF001002u), -1, 0, 22);
    for (int shift : {47, 50, 63}) {
        reject(nullptr, 3, 0x1001 | (shift << 24), -1, 0, 12);
        reject(nullptr, 3, 0x1002 | (shift << 24), -1, 0, 12);
    }
    auto* largest = static_cast<unsigned char*>(mmap_nid_postfix(nullptr, page, 3, 0x1002 | (30 << 24), -1, 0));
    Require(largest != failed && (reinterpret_cast<std::uintptr_t>(largest) & ((std::uintptr_t{1} << 30) - 1)) == 0);
    Require(munmap_nid_postfix(largest, page) == 0);
    auto* region = static_cast<unsigned char*>(mmap_nid_postfix(nullptr, page * 2, 3, 0x1002 | alignedFourMegabytes, -1, 0));
    Require(region != failed && (reinterpret_cast<std::uintptr_t>(region) & (fourMegabytes - 1)) == 0);
    region[0] = 0x31;
    region[page] = 0x32;
    Require(mmap_nid_postfix(region + page, page, 3, 0x1012 | alignedFourMegabytes, -1, 0) == region + page);
    Require(zeroed(region + page, page) && region[0] == 0x31);
    region[page] = 0x33;
    Require(mmap_nid_postfix(region + page, page, 3, 0x1012 | (1 << 24), -1, 0) == region + page);
    Require(zeroed(region + page, page) && region[0] == 0x31);
    region[page] = 0x34;
    reject(region + page, 3, 0x1012 | (13 << 24), -1, 0, 22);
    reject(region + page, 3, 0x1012 | (64 << 24), -1, 0, 22);
    Require(region[page] == 0x34);
    for (int hint : {0x200, 0x800, 0x20000, 0x40000}) {
        Require(mmap_nid_postfix(region + page, page, 3, 0x1012 | hint, -1, 0) == region + page);
        Require(zeroed(region + page, page) && region[0] == 0x31);
        region[page] = 0x35;
    }
    Require(munmap_nid_postfix(region, page * 2) == 0);
    auto* hinted = static_cast<unsigned char*>(mmap_nid_postfix(region + page, page, 3, 0x1002 | alignedFourMegabytes, -1, 0));
    Require(hinted != failed && (reinterpret_cast<std::uintptr_t>(hinted) & (fourMegabytes - 1)) == 0 && zeroed(hinted, page));
    Require(munmap_nid_postfix(hinted, page) == 0);
    void* reservation = nullptr;
    Require(sceKernelReserveVirtualRange(&reservation, fourMegabytes * 2, 0, fourMegabytes) == 0);
    auto* reserved = static_cast<unsigned char*>(reservation);
    Require((reinterpret_cast<std::uintptr_t>(reserved) & (fourMegabytes - 1)) == 0);
    Require(mmap_nid_postfix(reserved + page, page, 3, 0x1002 | alignedFourMegabytes, -1, 0) == reserved + fourMegabytes);
    Require(zeroed(reserved + fourMegabytes, page));
    auto* past = static_cast<unsigned char*>(mmap_nid_postfix(reserved + fourMegabytes + page, page, 3, 0x1002 | alignedFourMegabytes, -1, 0));
    Require(past != failed && (reinterpret_cast<std::uintptr_t>(past) & (fourMegabytes - 1)) == 0 && past != reserved + fourMegabytes);
    Require(munmap_nid_postfix(past, page) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(reserved), fourMegabytes * 2) == 0);
#if defined(__linux__) || defined(_WIN32)
    const int object = shm_open_nid_postfix(reinterpret_cast<const char*>(1), SCE_KERNEL_O_RDWR, 0600);
    Require(object >= 0 && ftruncate_nid_postfix(object, page) == 0);
    auto* view = static_cast<unsigned char*>(mmap_nid_postfix(nullptr, page, 3, 0x1, object, 0));
    Require(view != failed);
    unsigned char marker = 0x40;
    for (int hint : {0x200, 0x800, 0x20000, 0x40000, alignedFourMegabytes}) {
        auto* mapped = static_cast<unsigned char*>(mmap_nid_postfix(nullptr, page, 3, 0x1 | hint, object, 0));
        Require(mapped != failed);
        if (hint == alignedFourMegabytes) Require((reinterpret_cast<std::uintptr_t>(mapped) & (fourMegabytes - 1)) == 0);
        mapped[7] = ++marker;
        Require(view[7] == marker);
        Require(munmap_nid_postfix(mapped, page) == 0);
    }
    reject(nullptr, 3, 0x1 | (13 << 24), object, 0, 22);
    for (int shift : {47, 50, 63}) {
        reject(nullptr, 3, 0x1 | (shift << 24), object, 0, 12);
        reject(nullptr, 3, 0x2 | (shift << 24), object, 0, 12);
    }
    for (int kind : {0x1, 0x2}) {
        auto* copy = static_cast<unsigned char*>(mmap_nid_postfix(nullptr, page, 3, kind | alignedFourMegabytes, object, 0));
        Require(copy != failed && (reinterpret_cast<std::uintptr_t>(copy) & (fourMegabytes - 1)) == 0 && copy[7] == marker);
        Require(munmap_nid_postfix(copy, page) == 0);
    }
    auto* hintedCopy = static_cast<unsigned char*>(mmap_nid_postfix(nullptr, page, 3, 0x2 | 0x800, object, 0));
    Require(hintedCopy != failed && hintedCopy[7] == marker);
    hintedCopy[7] = 0x7E;
    Require(view[7] == marker);
    Require(munmap_nid_postfix(hintedCopy, page) == 0);
    void* fileReservation = nullptr;
    Require(sceKernelReserveVirtualRange(&fileReservation, fourMegabytes * 2, 0, fourMegabytes) == 0);
    auto* fileReserved = static_cast<unsigned char*>(fileReservation);
    Require(mmap_nid_postfix(fileReserved + page, page, 3, 0x1 | alignedFourMegabytes, object, 0) == fileReserved + fourMegabytes);
    fileReserved[fourMegabytes + 7] = ++marker;
    Require(view[7] == marker);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(fileReserved), fourMegabytes * 2) == 0);
    auto* placed = static_cast<unsigned char*>(mmap_nid_postfix(nullptr, page * 2, 3, 0x1002 | alignedFourMegabytes, -1, 0));
    Require(placed != failed && (reinterpret_cast<std::uintptr_t>(placed) & (fourMegabytes - 1)) == 0);
    for (int hint : {1 << 24, alignedFourMegabytes, 0x800}) {
        Require(mmap_nid_postfix(placed + page, page, 3, 0x11 | hint, object, 0) == placed + page);
        placed[page + 7] = ++marker;
        Require(view[7] == marker);
    }
    view[7] = ++marker;
    Require(mmap_nid_postfix(placed + page, page, 3, 0x12 | alignedFourMegabytes, object, 0) == placed + page);
    Require(placed[page + 7] == marker);
    placed[page + 7] = 0x7F;
    Require(view[7] == marker);
    reject(placed + page, 3, 0x11 | (64 << 24), object, 0, 22);
    reject(placed + page, 3, 0x11 | (13 << 24), object, 0, 22);
    Require(placed[page + 7] == 0x7F);
    Require(munmap_nid_postfix(placed, page * 2) == 0);
    Require(munmap_nid_postfix(view, page) == 0);
    Require(close_nid_postfix(object) == 0);
#endif
}

static void CheckVirtualQueryPartialMunmap() {
    constexpr std::size_t page = 0x4000;
    const auto failed = reinterpret_cast<void*>(static_cast<std::uintptr_t>(-1));
    void* raw = mmap_nid_postfix(nullptr, page * 3, 3, 0x1002, -1, 0);
    Require(raw != failed);
    auto* memory = static_cast<unsigned char*>(raw);
    VirtualQueryInfo before{};
    Require(sceKernelVirtualQuery(memory, 0, &before, sizeof(before)) == 0);
    Require(before.start == reinterpret_cast<std::uintptr_t>(memory));
    Require(before.end == reinterpret_cast<std::uintptr_t>(memory) + page * 3);
    Require(munmap_nid_postfix(memory + page, page) == 0);
    VirtualQueryInfo first{};
    Require(sceKernelVirtualQuery(memory, 0, &first, sizeof(first)) == 0);
    Require(first.start == reinterpret_cast<std::uintptr_t>(memory));
    Require(first.end == reinterpret_cast<std::uintptr_t>(memory) + page);
    VirtualQueryInfo middle{};
    Require(sceKernelVirtualQuery(memory + page, 0, &middle, sizeof(middle)) == SCE_KERNEL_ERROR_EACCES);
    VirtualQueryInfo next{};
    Require(sceKernelVirtualQuery(memory + page, 1, &next, sizeof(next)) == 0);
    Require(next.start == reinterpret_cast<std::uintptr_t>(memory) + page * 2);
    Require(next.end == reinterpret_cast<std::uintptr_t>(memory) + page * 3);
    VirtualQueryInfo tail{};
    Require(sceKernelVirtualQuery(memory + page * 2, 0, &tail, sizeof(tail)) == 0);
    Require(tail.start == reinterpret_cast<std::uintptr_t>(memory) + page * 2);
    Require(tail.end == reinterpret_cast<std::uintptr_t>(memory) + page * 3);
    Require(munmap_nid_postfix(memory, page) == 0);
    Require(munmap_nid_postfix(memory + page * 2, page) == 0);
}

static void CheckAvailableDirectMemoryIsLargestFreeBlock() {
    constexpr std::int64_t window = 0x4000000;
    const std::int64_t top = static_cast<std::int64_t>(sceKernelGetDirectMemorySize()) - window;
    std::int64_t first = -1;
    std::int64_t gap = -1;
    std::int64_t last = -1;
    Require(sceKernelAllocateDirectMemory(top, top + window, 0x200000, 0x200000, 0, &first) == 0 && first == top);
    Require(sceKernelAllocateDirectMemory(top, top + window, 0x400000, 0x200000, 0, &gap) == 0 && gap == top + 0x200000);
    Require(sceKernelAllocateDirectMemory(top, top + window, 0x200000, 0x200000, 0, &last) == 0 && last == top + 0x600000);
    Require(sceKernelReleaseDirectMemory(gap, 0x400000) == 0);

    std::int64_t start = -1;
    std::size_t size = 0;
    Require(sceKernelAvailableDirectMemorySize(top, top + window, 0, &start, &size) == 0);
    Require(start == top + 0x800000 && size == static_cast<std::size_t>(window - 0x800000));
    Require(sceKernelAvailableDirectMemorySize(top, top + 0x800000, 0, &start, &size) == 0);
    Require(start == top + 0x200000 && size == 0x400000);
    Require(sceKernelAvailableDirectMemorySize(top, top + window, 0x1000000, &start, &size) == 0);
    Require(start == top + 0x1000000 && size == static_cast<std::size_t>(window - 0x1000000));
    const std::int64_t run = top + 0x800000;
    const auto untouched = [&](std::int64_t searchStart, std::int64_t searchEnd, std::size_t alignment, int expected) {
        start = -7;
        size = 7;
        return sceKernelAvailableDirectMemorySize(searchStart, searchEnd, alignment, &start, &size) == expected && start == -7 && size == 7;
    };
    Require(untouched(top, top + 0x200000, 0, SCE_KERNEL_ERROR_ENOMEM));
    Require(untouched(top + window, top, 0, SCE_KERNEL_ERROR_ENOMEM));
    Require(untouched(run, run, 0, SCE_KERNEL_ERROR_ENOMEM));
    Require(untouched(0, -1, 0, SCE_KERNEL_ERROR_ENOMEM));
    Require(untouched(run + 0x1000, run + 0x3000, 0, SCE_KERNEL_ERROR_ENOMEM));
    Require(untouched(static_cast<std::int64_t>(sceKernelGetDirectMemorySize()), std::numeric_limits<std::int64_t>::max(), 0, SCE_KERNEL_ERROR_ENOMEM));
    Require(untouched(std::numeric_limits<std::int64_t>::max() - 0x3ffe, std::numeric_limits<std::int64_t>::max(), 0, SCE_KERNEL_ERROR_ENOMEM));
    Require(untouched(std::numeric_limits<std::int64_t>::max(), run + 0x100000, 0, SCE_KERNEL_ERROR_ENOMEM));
    Require(untouched(run, std::numeric_limits<std::int64_t>::max(), std::size_t{1} << 62, SCE_KERNEL_ERROR_ENOMEM));
    for (const std::size_t alignment : {std::size_t{3}, std::size_t{0x6000}, std::size_t{0xc000}, std::size_t{0x14000}, ~std::size_t{0x3fff}, std::numeric_limits<std::size_t>::max()}) {
        Require(untouched(top, top + window, alignment, SCE_KERNEL_ERROR_EINVAL));
        Require(untouched(top + window, top, alignment, SCE_KERNEL_ERROR_EINVAL));
    }
    Require(sceKernelAvailableDirectMemorySize(top, top + window, 0, nullptr, &size) == 0 && size == static_cast<std::size_t>(window - 0x800000));
    Require(sceKernelAvailableDirectMemorySize(top, top + window, 0, &start, nullptr) == 0 && start == run);
    Require(sceKernelAvailableDirectMemorySize(top, top + window, 0, nullptr, nullptr) == 0);
    Require(sceKernelAvailableDirectMemorySize(top, top + window, 3, nullptr, nullptr) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelAvailableDirectMemorySize(top, top + window, 0, reinterpret_cast<std::int64_t*>(0x10), &size) == SCE_KERNEL_ERROR_EFAULT);
    Require(sceKernelAvailableDirectMemorySize(top, top + window, 0, &start, reinterpret_cast<std::size_t*>(0x10)) == SCE_KERNEL_ERROR_EFAULT);
    Require(sceKernelAvailableDirectMemorySize(-1, top + window, 0, &start, &size) == 0 && start >= 0 && static_cast<std::int64_t>(size) <= top + window - start);
    Require(sceKernelAvailableDirectMemorySize(std::numeric_limits<std::int64_t>::min(), top + window, 0, &start, &size) == 0 && start >= 0);
    Require(sceKernelAvailableDirectMemorySize(run, run + 0xfffff, 0, &start, &size) == 0 && start == run && size == 0xfffff);
    Require(sceKernelAvailableDirectMemorySize(run, run + 0x3fff, 0, &start, &size) == 0 && start == run && size == 0x3fff);
    Require(sceKernelAvailableDirectMemorySize(run + 1, run + 0x100000, 0, &start, &size) == 0 && start == run + 0x4000 && size == 0xfc000);
    Require(sceKernelAvailableDirectMemorySize(run + 0x2000, run + 0x6000, 0, &start, &size) == 0 && start == run + 0x4000 && size == 0x2000);
    Require(sceKernelAvailableDirectMemorySize(run + 0x2000, run + 0x10e000, 1, &start, &size) == 0 && start == run + 0x4000 && size == 0x10a000);
    Require(sceKernelAvailableDirectMemorySize(run + 0x4000, run + 0x100000, 0x8000, &start, &size) == 0 && start == run + 0x8000 && size == 0xf8000);
    Require(sceKernelAvailableDirectMemorySize(top, top + window, std::size_t{1} << 63, &start, &size) == 0);
    Require(start == std::numeric_limits<std::int64_t>::min() && size == static_cast<std::size_t>(top + window) - (std::size_t{1} << 63));
    std::int64_t divider = -1;
    Require(sceKernelAllocateDirectMemory(run + 0x40000, run + 0x44000, 0x4000, 0, 0, &divider) == 0 && divider == run + 0x40000);
    Require(sceKernelAvailableDirectMemorySize(run, run + 0x84000, 0, &start, &size) == 0 && start == run && size == 0x40000);
    Require(sceKernelReleaseDirectMemory(divider, 0x4000) == 0);

    Require(sceKernelReleaseDirectMemory(first, 0x200000) == 0);
    Require(sceKernelReleaseDirectMemory(last, 0x200000) == 0);
    Require(sceKernelAvailableDirectMemorySize(top, top + window, 0, &start, &size) == 0);
    Require(start == top && size == static_cast<std::size_t>(window));
}

static void CheckMunmapOverUnmappedPages() {
    constexpr std::size_t page = 0x4000;
    const auto failed = reinterpret_cast<void*>(static_cast<std::uintptr_t>(-1));
    void* raw = mmap_nid_postfix(nullptr, page * 3, 3, 0x1002, -1, 0);
    Require(raw != failed);
    auto* memory = static_cast<unsigned char*>(raw);
    memory[0] = 1;
    memory[page * 2] = 2;
    Require(munmap_nid_postfix(memory + page, page) == 0);
    Require(munmap_nid_postfix(memory, page * 3) == 0);
    {
        GuestAllocations::Mutation mutation;
        Require(!mutation.Overlaps(memory, page * 3));
    }
    VirtualQueryInfo info{};
    Require(sceKernelVirtualQuery(memory, 0, &info, sizeof(info)) == SCE_KERNEL_ERROR_EACCES);
    Require(sceKernelVirtualQuery(memory + page * 2, 0, &info, sizeof(info)) == SCE_KERNEL_ERROR_EACCES);
    Require(munmap_nid_postfix(memory, page * 3) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(memory), page * 3) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(memory), 0) == SCE_KERNEL_ERROR_EINVAL);
    for (const auto& [offset, length, pages] : {std::array<std::size_t, 3>{0, 1, 1}, {0, page + 1, 2},
                                               {1, 1, 1}, {1, page, 2}, {page - 1, 2, 2}}) {
        raw = mmap_nid_postfix(nullptr, page * 4, 3, 0x1002, -1, 0);
        Require(raw != failed);
        memory = static_cast<unsigned char*>(raw);
        Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(memory + page + offset), length) == 0);
        for (std::size_t slot = 0; slot < 4; ++slot) {
            const int expected = slot > 0 && slot <= pages ? SCE_KERNEL_ERROR_EACCES : 0;
            Require(sceKernelVirtualQuery(memory + slot * page, 0, &info, sizeof(info)) == expected);
        }
        Require(munmap_nid_postfix(memory, page * 4) == 0);
    }
    constexpr std::size_t top = std::numeric_limits<std::size_t>::max();
    for (const auto& [offset, length, result, pages] : {std::array<std::size_t, 4>{0, top, 0, 0}, {0, top - page + 2, 0, 0},
                                                       {1, top, 0, 0}, {1, top - page + 1, 0, 0}, {2, top, 0, 1},
                                                       {page - 1, top - page + 3, 0, 1},
                                                       {0, top - page + 1, static_cast<std::size_t>(SCE_KERNEL_ERROR_EINVAL), 0}}) {
        raw = mmap_nid_postfix(nullptr, page * 3, 3, 0x1002, -1, 0);
        Require(raw != failed);
        memory = static_cast<unsigned char*>(raw);
        Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(memory + page + offset), length) == static_cast<int>(result));
        for (std::size_t slot = 0; slot < 3; ++slot) {
            const int expected = slot == 1 && pages == 1 ? SCE_KERNEL_ERROR_EACCES : 0;
            Require(sceKernelVirtualQuery(memory + slot * page, 0, &info, sizeof(info)) == expected);
        }
        Require(munmap_nid_postfix(memory, page * 3) == 0);
    }
    for (const auto& [address, length] : {std::array<std::uint64_t, 2>{0, page}, {1, 1}, {1, top}, {0x800000000000, page},
                                          {0x800000000001, 1}, {0xffff800000000000, page}, {0xffffffffffffc000, page},
                                          {0xffffffffffffc001, 1}, {0x7fffffffc000, page * 2}, {0x7fffffffffff, 2},
                                          {0x800000004001, top - page + 1}})
        Require(sceKernelMunmap(address, length) == SCE_KERNEL_ERROR_EINVAL);
    for (const std::uint64_t address : {0x4001ull, 0x7fffffffc001ull, 0x800000000001ull})
        Require(sceKernelMunmap(address, top - page + 1) == 0);
    std::size_t before = 0;
    std::size_t available = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&before) == 0);
    void* flexible = nullptr;
    Require(sceKernelMapFlexibleMemory(&flexible, page * 4, 3, 0) == 0 && flexible != nullptr);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(flexible) + page + 1, page) == 0);
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == before - page * 2);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(flexible), page * 4) == 0);
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0 && available == before);
}

static void CheckMemoryPoolBlockStats() {
    KernelMemoryPoolBlockStats stats{-1, -1, -1, -1};
    Require(sceKernelMemoryPoolGetBlockStats(nullptr, sizeof(stats)) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelMemoryPoolGetBlockStats(&stats, sizeof(stats) - 1) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelMemoryPoolGetBlockStats(reinterpret_cast<KernelMemoryPoolBlockStats*>(1), sizeof(stats)) == SCE_KERNEL_ERROR_EFAULT);
    Require(stats.available_flushed_blocks == -1 && stats.allocated_flushed_blocks == -1);
    Require(sceKernelMemoryPoolGetBlockStats(&stats, sizeof(stats)) == 0);
    Require(stats.available_cached_blocks == 0 && stats.allocated_cached_blocks == 0);
    Require(stats.available_flushed_blocks == 0 && stats.allocated_flushed_blocks == 0);
    constexpr std::size_t block = std::size_t{2} << 20;
    std::int64_t phys = -1;
    Require(sceKernelMemoryPoolExpand(0, static_cast<std::int64_t>(sceKernelGetDirectMemorySize()), block, block, &phys) == 0);
    Require(phys >= 0 && phys % static_cast<std::int64_t>(block) == 0);
    Require(sceKernelMemoryPoolGetBlockStats(&stats, sizeof(stats)) == 0);
    Require(stats.available_flushed_blocks == 1 && stats.allocated_flushed_blocks == 0);
    Require(sceKernelReleaseDirectMemory(phys, block) == 0);
}

static void CheckArenaFirstFitAcrossDefaultAndLowRanges() {
    constexpr std::size_t page = 0x4000;
    constexpr std::size_t bytes = page * 64;
    constexpr std::uintptr_t defaultStart = 0x200000000ull + GuestArena::GuestAddressOffset;
    using namespace GuestArena;
    std::uintptr_t arenaBase = 0;
    std::size_t arenaBytes = 0;
    GuestArenaRange_nid_postfix(&arenaBase, &arenaBytes);
    auto low = (arenaBase + page - 1) & ~(page - 1);
    while (low < defaultStart && bytes <= defaultStart - low) {
        std::uintptr_t usedStart = 0;
        std::uintptr_t usedEnd = 0;
        if (!GuestArenaNextUsed_nid_no_patch(low, &usedStart, &usedEnd) || usedStart >= low + bytes) break;
        low = (usedEnd + page - 1) & ~(page - 1);
    }
    const bool hasLowRange = low < defaultStart && bytes <= defaultStart - low;
    if (hasLowRange) {
        void* initial = GuestArenaAllocateAtOrAbove_nid_postfix(low, bytes, page);
        Require(reinterpret_cast<std::uintptr_t>(initial) == low);
        GuestArenaRelease_nid_postfix(initial, bytes);
    }
    const auto high = reinterpret_cast<std::uintptr_t>(GuestArenaAllocate_nid_postfix(bytes, page));
    Require(high >= defaultStart);
    void* tail = GuestArenaAllocateAtOrAbove_nid_postfix(high, page, page);
    Require(reinterpret_cast<std::uintptr_t>(tail) >= high + bytes);
    if (hasLowRange) {
        void* first = GuestArenaAllocateAtOrAbove_nid_postfix(low, bytes, page);
        Require(reinterpret_cast<std::uintptr_t>(first) == low);
        GuestArenaRelease_nid_postfix(first, bytes);
        void* second = GuestArenaAllocateFromHint_nid_postfix(low, bytes, page);
        Require(reinterpret_cast<std::uintptr_t>(second) == low);
        GuestArenaRelease_nid_postfix(second, bytes);
    }
    GuestArenaRelease_nid_postfix(reinterpret_cast<void*>(high + page * 17), page * 3);
    Require(reinterpret_cast<std::uintptr_t>(GuestArenaAllocateAtOrAbove_nid_postfix(high, page * 2, page)) == high + page * 17);
    Require(reinterpret_cast<std::uintptr_t>(GuestArenaAllocateFromHint_nid_postfix(high, page, page)) == high + page * 19);
    GuestArenaRelease_nid_postfix(tail, page);
    GuestArenaRelease_nid_postfix(reinterpret_cast<void*>(high), bytes);
}

static void CheckArenaFirstFitAfterPartialRelease() {
    constexpr std::size_t page = 0x4000;
    constexpr std::size_t pages = 8192;
    using namespace GuestArena;
    const auto begin = reinterpret_cast<std::uintptr_t>(GuestArenaAllocate_nid_postfix(page * pages, page));
    GuestArenaRelease_nid_postfix(reinterpret_cast<void*>(begin), page * pages);
    for (std::size_t i = 0; i < pages; ++i) {
        Require(reinterpret_cast<std::uintptr_t>(GuestArenaAllocateAtOrAbove_nid_postfix(begin, page, page)) == begin + i * page);
    }
    void* after = GuestArenaAllocateAtOrAbove_nid_postfix(begin, page, page);
    Require(reinterpret_cast<std::uintptr_t>(after) >= begin + pages * page);
    GuestArenaRelease_nid_postfix(after, page);
    GuestArenaRelease_nid_postfix(reinterpret_cast<void*>(begin + page * 17), page * 3);
    Require(reinterpret_cast<std::uintptr_t>(GuestArenaAllocateAtOrAbove_nid_postfix(begin, page * 2, page)) == begin + page * 17);
    Require(reinterpret_cast<std::uintptr_t>(GuestArenaAllocateAtOrAbove_nid_postfix(begin, page, page)) == begin + page * 19);
    GuestArenaRelease_nid_postfix(reinterpret_cast<void*>(begin), page * pages);
    void* first = GuestArenaAllocate_nid_postfix(page, page);
    GuestArenaRelease_nid_postfix(first, page);
    std::uintptr_t arenaBase = 0;
    std::size_t arenaBytes = 0;
    GuestArenaRange_nid_postfix(&arenaBase, &arenaBytes);
    void* wrapped = GuestArenaAllocateFromHint_nid_postfix(arenaBase + arenaBytes, page, page);
    Require(wrapped == first);
    GuestArenaRelease_nid_postfix(wrapped, page);
}

static void CheckArenaHintInsideHostRegion() {
    constexpr std::size_t page = 0x4000;
    using namespace GuestArena;
    const std::uintptr_t hint = 0x0000002000000000ull + GuestAddressOffset;
#ifdef _WIN32
    std::uintptr_t arenaBase = 0;
    std::size_t arenaBytes = 0;
    GuestArenaRange_nid_postfix(&arenaBase, &arenaBytes);
    for (std::uintptr_t low = arenaBase; low < 0x80000000ull; low += page) {
        if (!GuestArenaHostRegionOverlaps_nid_postfix(low, 1)) continue;
        const auto highest = GuestArenaHighestFree_nid_no_patch(page, page);
        void* placed = GuestArenaAllocateFromHint_nid_postfix(low, page, page);
        Require(reinterpret_cast<std::uintptr_t>(placed) > low && reinterpret_cast<std::uintptr_t>(placed) < highest);
        GuestArenaRelease_nid_postfix(placed, page);
        break;
    }
    if (!GuestArenaHostRegionOverlaps_nid_postfix(hint, page)) return;
#else
    if (!GuestArenaOverlapsHostRegion_nid_no_patch(hint, page)) return;
#endif
    const auto highest = GuestArenaHighestFree_nid_no_patch(page, page);
    void* placed = GuestArenaAllocateFromHint_nid_postfix(hint, page, page);
    Require(reinterpret_cast<std::uintptr_t>(placed) == highest);
    Require(reinterpret_cast<std::uintptr_t>(placed) > hint);
    GuestArenaRelease_nid_postfix(placed, page);
}

static void CheckArenaFirstFitAgainstPageModel() {
    constexpr std::size_t page = 0x4000;
    constexpr std::size_t pages = 128;
    using namespace GuestArena;
    const auto begin = reinterpret_cast<std::uintptr_t>(GuestArenaAllocate_nid_postfix(page * (pages + 8), page * 16));
    const auto end = begin + page * pages;
    GuestArenaRelease_nid_postfix(reinterpret_cast<void*>(begin), page * pages);
    std::array<bool, pages> used{};
    std::uint32_t random = 0x5a6e1234;
    const auto next = [&] {
        random ^= random << 13;
        random ^= random >> 17;
        random ^= random << 5;
        return random;
    };
    for (std::size_t operation = 0; operation < 4096; ++operation) {
        const auto first = next() % pages;
        const auto count = std::min<std::size_t>(1 + next() % 8, pages - first);
        const auto address = begin + first * page;
        const auto kind = next() % 4;
        if (kind == 0) {
            GuestArenaRelease_nid_postfix(reinterpret_cast<void*>(address), count * page);
            std::fill_n(used.begin() + first, count, false);
        } else if (kind == 1) {
            const bool overlaps = std::any_of(used.begin() + first, used.begin() + first + count, [](bool value) { return value; });
            bool rejected = false;
            try {
                GuestArenaMarkUsed_nid_postfix(reinterpret_cast<void*>(address), count * page);
            } catch (const std::runtime_error&) {
                rejected = true;
            }
            Require(rejected == overlaps);
            if (!overlaps) std::fill_n(used.begin() + first, count, true);
        } else {
            const auto alignment = page << (next() % 5);
            std::size_t expected = pages;
            for (std::size_t i = first; i + count <= pages; ++i) {
                if ((begin + i * page) % alignment != 0) continue;
                if (std::none_of(used.begin() + i, used.begin() + i + count, [](bool value) { return value; })) {
                    expected = i;
                    break;
                }
            }
            void* result = kind == 2 ? GuestArenaAllocateAtOrAbove_nid_postfix(address, count * page, alignment)
                                    : GuestArenaAllocateFromHint_nid_postfix(address, count * page, alignment);
            const auto placed = reinterpret_cast<std::uintptr_t>(result);
            if (expected == pages) {
                Require(placed >= end);
                GuestArenaRelease_nid_postfix(result, count * page);
            } else {
                Require(placed == begin + expected * page);
                std::fill_n(used.begin() + expected, count, true);
            }
        }
    }
    GuestArenaRelease_nid_postfix(reinterpret_cast<void*>(begin), page * (pages + 8));
}

static int imageData = 1;

static void CheckImagePagesAreFlexibleAndCommitted() {
    {
        GuestAllocations::Mutation mutation;
        mutation.RegisterMainImage();
    }
    for (const void* address : {static_cast<const void*>(&imageData), reinterpret_cast<const void*>(&CheckImagePagesAreFlexibleAndCommitted)}) {
        VirtualQueryInfo info{};
        Require(sceKernelVirtualQuery(address, 0, &info, sizeof(info)) == 0);
        Require(info.is_committed && info.is_flexible && !info.is_direct && !info.is_stack);
    }
}

int main(int argc, char** argv) {
#ifdef _WIN32
    _putenv_s("APS5_PIN_WAIT_MS", "1000");
#else
    setenv("APS5_PIN_WAIT_MS", "1000", 1);
#endif
    if (argc == 2 && std::strcmp(argv[1], "fixed-reservation") == 0) {
        CheckFixedVirtualReservation();
        return 0;
    }
    if (argc == 2 && std::strcmp(argv[1], "fixed-anonymous") == 0) {
        CheckPosixFixedAnonymousMapping();
        CheckPosixFixedAnonymousReleasesFlexibleAccounting();
#if defined(__linux__) || defined(_WIN32)
        CheckPosixFixedFileReleasesFlexibleAccounting();
#endif
        return 0;
    }
#if defined(__linux__) || defined(_WIN32)
    if (argc == 2 && std::strcmp(argv[1], "reused-direct-memory-address-limit") == 0) {
#if defined(__linux__) && !defined(ANYPS5_ENABLE_ASAN) && !defined(ANYPS5_ENABLE_TSAN)
        CheckReusedDirectMemoryIsZeroedUnderAddressSpaceLimit();
        return 0;
#else
        return 77;
#endif
    }
    if (argc == 2 && std::strcmp(argv[1], "executable-mappings") == 0) {
        return CheckExecutableSharedMappings() ? 0 : 77;
    }
#endif
    Require(argc == 1);
    CheckResidentMappingBookkeepingStaysSmall();
    CheckArenaFirstFitAcrossDefaultAndLowRanges();
    CheckArenaFirstFitAfterPartialRelease();
    CheckArenaHintInsideHostRegion();
    CheckArenaFirstFitAgainstPageModel();
    CheckAvailableDirectMemoryIsLargestFreeBlock();
    CheckOverlapQueriesSeeRangesStartingBelowTheAddress();
    CheckMappedLeasesPreserveReadableRuns();
    CheckVirtualQuerySplitFlexibleRanges();
    CheckVirtualQueryFindsNextReservation();
    CheckVirtualQueryForNonReadableGuestRange();
    CheckMemoryPoolBlockStats();
    CheckReleaseFlexibleMemory();
    CheckFlexibleMappingIgnoresFlag8000();
    CheckFlexibleMappingRefusesMeasuredFlags();
    CheckPrtApertures();
    CheckSceKernelMmap();
    CheckPosixMappingFlags();
    CheckInternalMemoryAvailableSize();
    CheckVirtualQueryPartialMunmap();
    CheckVirtualQueryReportsOneRangePerMap();
    CheckVirtualQueryKeepsSeparateMapsApart();
    CheckVirtualQueryReportsOneRangePerPoolCommit();
    CheckVirtualQueryKeepsRangesApartAfterPoolCalls();
    CheckPoolCommitAcrossDirectPage();
    CheckVirtualQueryReadsOneState();
    CheckVirtualQueryReadsItsNeighboursOnce();
    CheckVirtualQueryOfADirectMapAcrossAllocations();
    CheckMunmapOverUnmappedPages();
    CheckPageTableStats();
    CheckVirtualQueryWireLayout();
    CheckNamedAndHintedMappings();
    CheckVirtualRangeNames();
    CheckMapNamedDirectMemoryNames();
    CheckUnnamedMappingsNameTheirCaller();
    CheckReleaseDropsRangeNames();
    CheckVirtualRangeNameBounds();
    CheckInternalNamedFlexibleMapping();
    CheckFlexibleFixedReplacement();
    CheckFixedReplacementDropsRangeNames();
    CheckMunmapScopedFlexibleRelease();
#ifndef __APPLE__
    CheckGuestModuleUsesFlexibleMemory();
#endif
    CheckBatchMapStopsAtInvalidEntry();
    CheckBatchMapPlacesAtTheGivenStart();
    CheckBatchMapPointerValidation();
    CheckCheckedReleaseDirectMemory();
    CheckReleaseSkipsFreePages();
    CheckAudioCoprocessorProtection();
    CheckMprotectLengthZero();
    CheckMprotectIgnoresUndefinedBits();
    CheckStrictMemoryProtectionBits();
    CheckDirectMapRefusesExecute();
    CheckPosixMprotectIgnoresUndefinedBits();
    CheckDirectMemoryFollowsPhysicalPages();
    CheckDirectMemoryBecomesExecutable();
#ifndef _WIN32
    CheckDirectMemoryReleasesHostDescriptors();
#endif
    CheckSparseDirectMemoryBacking();
    CheckSavedDirectMemorySurvivesCachePressure();
#if defined(__linux__) && !defined(ANYPS5_ENABLE_ASAN) && !defined(ANYPS5_ENABLE_TSAN)
    CheckReusedDirectMemoryIsZeroedWithoutFaultingAgain();
#endif
    CheckReusedDirectMemorySections();
    CheckAllocateMainDirectMemory();
    CheckAllocateDirectMemoryRejectsInvalidArguments();
    CheckReleaseDirectMemoryClearsMappings();
    CheckReleaseDirectMemoryRejectsInvalidRanges();
    CheckReleaseDirectMemoryZeroLength();
    CheckFixedMappingReplacesPartialOverlap();
    CheckFixedDirectMapRejectsAlignmentBeforeReplacing();
    CheckFixedDirectMapIgnoresAlignment();
    CheckFixedMappingOverHoleInsideAllocation();
    CheckDirectMemoryGpuProtBits();
    CheckSplitPrivateCollect();
    CheckGpuAccessFollowsProtection();
    CheckGpuMapsAreObserved();
    CheckClearingTheObserverWaitsForItsCalls();
    CheckHintedVirtualReservation();
    CheckReservationHintWithoutRoomAbove();
    CheckFixedVirtualReservation();
    CheckFixedReservationOverPartlyMappedRange();
    CheckFixedReservationChecksAfterTheLeaseWait();
    CheckNoOverwriteReservationOverALeasedMappingRefusesWithoutWaiting();
    CheckFixedReservationIgnoresAlignment();
    CheckReservedRangeIsNotCommitted();
    CheckCommittedPoolPagesLeaveTheReservation();
    CheckProtectedReservedPagesStayReserved();
    CheckDecommitKeepsMappingsOutsideThePool();
    CheckHintInsideReservation();
    CheckAlignedHintInsideReservation();
    CheckSuperpageHintInsideReservation();
    CheckNoOverwriteRefusesLiveMapping();
    CheckNoOverwriteRefusesReservation();
    CheckMlock();
    CheckSharedDirectMemoryLifecycle();
    CheckGetDirectMemoryType();
    CheckDirectMemoryQuery();
    CheckMtypeprotect();
    CheckMapDirectMemory2Type();
    CheckMapDirectMemory2TypeAgainstMtypeprotect();
    CheckMtypeprotectLeavesAReplacementMap();
    CheckMapUnallocatedDirectMemory();
    CheckMemoryPoolArguments();
    CheckHeapAlignment();
    CheckHeapReallocWithinTheBlock();
    CheckHeapAfterMappingReuse();
    CheckNoOverwriteRejectsHostOccupiedMapping();
    CheckFixedMappingsReachTheApplicationAreaEnd();
#if defined(_WIN32) || defined(__linux__)
    CheckGuestModuleImageProtection();
#endif
#ifdef _WIN32
    CheckAliasAcrossDirectAllocations();
    CheckAliasOfReorderedSharedPages();
    CheckAliasRefusesPagesThatAreNotSharedViews();
    CheckAliasLeavesResidentRunsUnderAHostWrite();
#endif
    CheckUnhintedKernelMappingsLandInTheWindow();
#if defined(__linux__) || defined(__APPLE__)
    CheckUnmappedArenaRangeStaysReserved();
#endif
    CheckArenaPlacesUnhintedMappingsInsideTheWindow();
    CheckArenaReusesAFreedRange();
    CheckArenaHonoursHintsWithoutGoingBelowThem();
    CheckSharedWriteTracking();
    CheckSharedWritePages();
    CheckSharedWritesDuringHostWrite();
    CheckReadsIntoSharedWriteTracking();
    CheckPinnedSharedPages();
    CheckFailedCollectKeepsWrites();
    CheckSingleDirectMappingTracksWritesWithoutFaults();
    CheckLargeResidentWritesDoNotFault();
    CheckImportAccessDoesNotInventSharedWrites();
    CheckResidentCollectPreservesPartialWrites();
    CheckResidentCollectionDuringHostWrites();
    CheckSecondDirectMappingWaitsForLeases();
    CheckReleaseKeepsPhysicalUntilViewsUnmapped(sceKernelReleaseDirectMemory);
    CheckReleaseKeepsPhysicalUntilViewsUnmapped(sceKernelCheckedReleaseDirectMemory);
    CheckConcurrentCheckedReleasesUnmapViewsOnce();
    CheckReleaseExcludesMappingsAndAllocations();
    CheckFixedMapRacingAReleaseKeepsItsDestination();
    CheckMtypeprotectLeavesAReplacementAllocation();
    CheckReleaseOfManyViewsScalesLinearly();
    CheckPinnedRangeIsLeftOutOfNewLeases();
    CheckFixedRemapKeepsTheTargetRunOutOfLeasesDuringTheAliasWait();
    CheckFailedFixedRemapKeepsTheLeasedNeighbourVisible();
    CheckFixedMapWhoseAliasWaitFailsKeepsTheOverlap();
    CheckNoOverwriteConflictRefusesWithoutWaitingForAliases();
    CheckMunmapFinishesWhileWorkersLeaseAcrossTheRunEdge();
    CheckFixedReservationFinishesWhileWorkersLeaseAcrossTheRunEdge();
    CheckMprotectFinishesWhileWorkersLeaseEverySpan();
    CheckMprotectWhosePinWaitFailsChangesNoSpan();
    CheckMprotectRebuildsItsSpansAfterTheWait();
    CheckReleaseFinishesWhileWorkersLeaseEveryView();
    CheckFixedSystemFlexibleMapOverAnAllocationShrunkDuringTheWait();
    CheckDirectMapHintLeavesAMappingMadeDuringTheAliasWait();
    CheckDirectMapStopsWaitingForAnAliasUnmappedDuringTheWait();
    CheckBreakingAResidentRunKeepsConcurrentAccesses();
    CheckRemappedDirectMemoryIsChargedOnce();
    CheckFixedRemapReprotectsHost();
    CheckFixedRemapReprotectsAfterMprotect();
#if defined(__linux__)
    CheckWriteWatch();
    CheckWriteWatchArmedCollect();
    CheckWriteWatchFreshCollect();
#endif
#if defined(__linux__) || defined(__APPLE__)
    CheckDirectMemoryWriteWatch();
    CheckDirectMemoryWriteWatchFollowsRemovedMappings();
    CheckDirectMemoryWriteWatchSeesWritesThroughAliases();
    CheckDirectMemoryWriteWatchKeepsWritesOfRemovedMappings();
    CheckDirectMemoryWriteWatchDropsAliasOnRemap();
#endif
#if defined(__linux__)
    CheckMappingCostFollowsTheMappingCount();
    CheckDirectMemoryBackingNeedsNoFilesystem();
    CheckDirectMemorySharedBackingRuns();
    CheckFlexibleMemoryBackingFollowsGpuAccess();
    CheckFlexibleMemorySharedBacking();
    CheckHostMappingInForkedChild();
    CheckHostMappingForkDuringScan();
    CheckFlexibleMemoryFallbacks();
    CheckDirectMemorySharedBacking();
    CheckVirtualQueryFindsNeighbours();
    CheckReleaseFindsEveryDirectMapping();
#endif
#if defined(__linux__) || defined(_WIN32)
    CheckRegularFileMapping();
#endif
    constexpr std::size_t page = 0x4000;
    const auto failed = reinterpret_cast<void*>(static_cast<std::uintptr_t>(-1));
    const auto reject = [&](std::size_t length, int protection, int flags, int fd,
                            std::int64_t offset, int error) {
        *__error_nid_postfix() = 0;
        Require(mmap_nid_postfix(nullptr, length, protection, flags, fd, offset) == failed);
        Require(*__error_nid_postfix() == error);
    };
    reject(0, 3, 0x1002, -1, 0, 22);
    reject(std::numeric_limits<std::size_t>::max(), 3, 0x1002, -1, 0, 22);
    reject(page, 8, 0x1002, -1, 0, 22);
    reject(page, 3, 0x1002, 0, 0, 22);
    reject(page, 3, 0x1002, -1, 1, 22);
    reject(page, 3, 0x1012, -1, 0, 22);
    reject(page, 3, 0x2, 0, 0, 45);    // file-backed
    reject(page, 3, 0x22, -1, 0, 45);  // Linux MAP_ANON is not guest MAP_ANON
    reject(page, 3, 0x1003, -1, 0, 22);
    reject(page, 3, 0x3, 0, 0, 22);
    auto* anonymousOnly = static_cast<volatile unsigned char*>(mmap_nid_postfix(nullptr, page, 3, 0x1000, -1, 0));
    Require(anonymousOnly != failed && (reinterpret_cast<std::uintptr_t>(anonymousOnly) & (page - 1)) == 0);
    anonymousOnly[page - 1] = 7;
    Require(anonymousOnly[page - 1] == 7 && anonymousOnly[0] == 0);
    Require(munmap_nid_postfix(const_cast<unsigned char*>(anonymousOnly), page) == 0);
    reject(page, 3, 0x1000, 0, 0, 22);

    auto* memory = static_cast<unsigned char*>(mmap_nid_postfix(nullptr, page * 3 - 1, 3, 0x1002, -1, 0));
    Require(memory != failed && (reinterpret_cast<std::uintptr_t>(memory) & (page - 1)) == 0);
    for (std::size_t i = 0; i < page * 3; ++i) Require(memory[i] == 0);
    memory[0] = 42;
    memory[page * 2] = 73;
    {
        GuestAllocations::Mutation mutation;
        const auto range = mutation.Find(memory);
        Require(range.bytes == page * 3 && range.readable && range.writable);
    }
    Require(mprotect_nid_postfix(memory, 0, 1) == 0);
    Require(sceKernelMprotect(nullptr, 0, 3) == 0);
    Require(sceKernelMprotect(memory, 0, 1) == 0);
    *__error_nid_postfix() = 0;
    Require(mprotect_nid_postfix(memory, std::numeric_limits<std::size_t>::max(), 1) == -1 && *__error_nid_postfix() == 22);
    *__error_nid_postfix() = 0;
    Require(mprotect_nid_postfix(reinterpret_cast<void*>(std::numeric_limits<std::uintptr_t>::max() - page + 1), page * 2, 1) == -1 && *__error_nid_postfix() == 22);
    *__error_nid_postfix() = 0;
    Require(mprotect_nid_postfix(nullptr, page, 1) == 0 && *__error_nid_postfix() == 0);
    Require(mprotect_nid_postfix(reinterpret_cast<void*>(1), 1, 1) == 0);
    Require(mprotect_nid_postfix(nullptr, page * 2, 1) == 0);
    Require(mprotect_nid_postfix(reinterpret_cast<void*>(0x800000000000), page, 1) == 0);
    Require(mprotect_nid_postfix(reinterpret_cast<void*>(0x800000000000 - page), page * 2, 1) == 0);
    Require(mprotect_nid_postfix(reinterpret_cast<void*>(0x900000000000), page, 1) == 0 && *__error_nid_postfix() == 0);
    Require(mprotect_nid_postfix(reinterpret_cast<void*>(std::numeric_limits<std::uintptr_t>::max() - page + 1), 1, 1) == -1 && *__error_nid_postfix() == 22);
    *__error_nid_postfix() = 0;
    Require(mprotect_nid_postfix(reinterpret_cast<void*>(0x800000000000), std::numeric_limits<std::size_t>::max() - 0x800000000000 - page + 1, 1) == 0 && *__error_nid_postfix() == 0);
    Require(mprotect_nid_postfix(reinterpret_cast<void*>(0x800000000000), std::numeric_limits<std::size_t>::max() - 0x800000000000 - page + 2, 1) == -1 && *__error_nid_postfix() == 22);
    *__error_nid_postfix() = 0;
    Require(mprotect_nid_postfix(reinterpret_cast<void*>(0x800000000000), std::numeric_limits<std::size_t>::max() - 0x7fffffffffff, 1) == -1 && *__error_nid_postfix() == 22);
    *__error_nid_postfix() = 0;
    Require(mprotect_nid_postfix(memory + 1, 1, 1) == 0);
    {
        GuestAllocations::Mutation mutation;
        const auto range = mutation.Find(memory);
        Require(range.readable && !range.writable);
    }
    Require(memory[0] == 42);
    Require(mprotect_nid_postfix(memory, page, 3) == 0);
    Require(sceKernelMprotect(memory, page, 0x8000 | 3) == 0);
    Require(mprotect_nid_postfix(memory, page, 0x10000 | 3) == 0);
    {
        GuestAllocations::Mutation mutation;
        Require(mutation.Find(memory).writable);
    }
    for (int advice = 0; advice <= 10; ++advice) Require(madvise_nid_postfix(memory, page * 3, advice) == 0);
    Require(madvise_nid_postfix(reinterpret_cast<void*>(0x800000000000), 1, 10) == 0);
    Require(madvise_nid_postfix(memory, std::numeric_limits<std::size_t>::max(), 10) == 0);
    Require(memory[0] == 42 && memory[page * 2] == 73);
    Require(madvise_nid_postfix(memory + 1, 0, 4) == 0);
    Require(madvise_nid_postfix(memory, page, 11) == -1 && *__error_nid_postfix() == 22);
    *__error_nid_postfix() = 0;
    Require(madvise_nid_postfix(memory, page, -1) == -1 && *__error_nid_postfix() == 22);
    *__error_nid_postfix() = 0;
    Require(madvise_nid_postfix(memory, 0, 11) == -1 && *__error_nid_postfix() == 22);
    *__error_nid_postfix() = 0;
    Require(madvise_nid_postfix(memory, page, 100) == -1 && *__error_nid_postfix() == 22);
    *__error_nid_postfix() = 0;
    Require(madvise_nid_postfix(memory, std::numeric_limits<std::size_t>::max(), 0) == -1 && *__error_nid_postfix() == 22);
    *__error_nid_postfix() = 0;
    Require(madvise_nid_postfix(reinterpret_cast<void*>(0x800000000000), 1, 0) == -1 && *__error_nid_postfix() == 22);
    Require(madvise_nid_postfix(reinterpret_cast<void*>(0x7fffffffc000), 0x4000, 4) == 0);
    *__error_nid_postfix() = 0;
    Require(madvise_nid_postfix(nullptr, 0, 0) == -1 && *__error_nid_postfix() == 22);
    *__error_nid_postfix() = 0;
    Require(madvise_nid_postfix(reinterpret_cast<void*>(0x1000), page, 0) == -1 && *__error_nid_postfix() == 22);
    *__error_nid_postfix() = 0;
    Require(madvise_nid_postfix(reinterpret_cast<void*>(0x1000), 0, 0) == -1 && *__error_nid_postfix() == 22);
    *__error_nid_postfix() = 0;
    Require(madvise_nid_postfix(reinterpret_cast<void*>(0x3fff), page, 0) == -1 && *__error_nid_postfix() == 22);
    Require(madvise_nid_postfix(reinterpret_cast<void*>(0x4000), page, 0) == 0);
    Require(madvise_nid_postfix(reinterpret_cast<void*>(0x4000), 0, 0) == 0);
    Require(madvise_nid_postfix(reinterpret_cast<void*>(0x4001), page, 0) == 0);
    *__error_nid_postfix() = 77;
    for (int advice = 0; advice <= 10; ++advice) Require(posix_madvise_nid_postfix(memory, page * 3, advice) == 0);
    Require(posix_madvise_nid_postfix(reinterpret_cast<void*>(0x800000000000), 1, 10) == 0);
    Require(posix_madvise_nid_postfix(memory, std::numeric_limits<std::size_t>::max(), 10) == 0);
    Require(posix_madvise_nid_postfix(memory + 1, 0, 4) == 0);
    Require(posix_madvise_nid_postfix(nullptr, 1, 0) == 22 && *__error_nid_postfix() == 77);
    Require(posix_madvise_nid_postfix(reinterpret_cast<void*>(0x1000), 1, 0) == 22 && *__error_nid_postfix() == 77);
    Require(posix_madvise_nid_postfix(reinterpret_cast<void*>(page - 1), 1, 4) == 22 && *__error_nid_postfix() == 77);
    Require(posix_madvise_nid_postfix(memory, page, 11) == 22 && *__error_nid_postfix() == 77);
    Require(posix_madvise_nid_postfix(memory, page, -1) == 22 && *__error_nid_postfix() == 77);
    Require(posix_madvise_nid_postfix(memory, 0, 11) == 22 && *__error_nid_postfix() == 77);
    Require(posix_madvise_nid_postfix(memory, std::numeric_limits<std::size_t>::max(), 0) == 22 && *__error_nid_postfix() == 77);
    Require(posix_madvise_nid_postfix(reinterpret_cast<void*>(0x800000000000), 1, 0) == 22 && *__error_nid_postfix() == 77);
    Require(posix_madvise_nid_postfix(reinterpret_cast<void*>(0x7fffffffc000), 0x4000, 4) == 0);
    Require(posix_madvise_nid_postfix(reinterpret_cast<void*>(page), 1, 0) == 0);
    Require(posix_madvise_nid_postfix(reinterpret_cast<void*>(0x800000000000), 0, 0) == 0);
    Require(posix_madvise_nid_postfix(nullptr, 0, 0) == 22);
    Require(*__error_nid_postfix() == 77);
    char mincoreVec[4] = {};
    Require(mincore_nid_postfix(memory, page * 3, mincoreVec) == 0);
    Require(mincoreVec[0] == 1 && mincoreVec[1] == 1 && mincoreVec[2] == 1);
    mincoreVec[0] = mincoreVec[1] = 0x55;
    Require(mincore_nid_postfix(memory + 1, page, mincoreVec) == 0 && mincoreVec[0] == 1 && mincoreVec[1] == 0x55);
    Require(mincore_nid_postfix(memory, 0, nullptr) == 0);
    Require(mincore_nid_postfix(reinterpret_cast<void*>(0x800000000000), 0, nullptr) == -1 && *__error_nid_postfix() == 12);
    *__error_nid_postfix() = 0;
    Require(mincore_nid_postfix(memory, page, nullptr) == -1 && *__error_nid_postfix() == 14);
    *__error_nid_postfix() = 0;
    Require(mincore_nid_postfix(reinterpret_cast<void*>(0x800000000000), page, nullptr) == -1 && *__error_nid_postfix() == 12);
    *__error_nid_postfix() = 0;
    Require(mincore_nid_postfix(reinterpret_cast<void*>(0x800000000000), page, mincoreVec) == -1 && *__error_nid_postfix() == 12);
    *__error_nid_postfix() = 0;
    Require(mincore_nid_postfix(memory, std::numeric_limits<std::size_t>::max(), mincoreVec) == -1 && *__error_nid_postfix() == 12);
    *__error_nid_postfix() = 0;
    const auto badMincoreVec = reinterpret_cast<char*>(std::uintptr_t{0x10});
    Require(mincore_nid_postfix(memory, page, badMincoreVec) == -1 && *__error_nid_postfix() == 14);
    *__error_nid_postfix() = 0;
    Require(mincore_nid_postfix(memory, 0, badMincoreVec) == 0);
    Require(mincore_nid_postfix(reinterpret_cast<void*>(0x800000000000), 0, badMincoreVec) == -1 && *__error_nid_postfix() == 12);
    *__error_nid_postfix() = 0;
    Require(mincore_nid_postfix(reinterpret_cast<void*>(0x800000000000), page, badMincoreVec) == -1 && *__error_nid_postfix() == 12);
    *__error_nid_postfix() = 0;
    Require(mincore_nid_postfix(reinterpret_cast<void*>(0x7fffffffc000), 0x8000, mincoreVec) == -1 && *__error_nid_postfix() == 12);
    *__error_nid_postfix() = 0;
    Require(mincore_nid_postfix(reinterpret_cast<void*>(0x7fffffffc000), 0x8000, badMincoreVec) == -1 && *__error_nid_postfix() == 12);
    *__error_nid_postfix() = 0;
    Require(mincore_nid_postfix(memory, std::numeric_limits<std::size_t>::max(), badMincoreVec) == -1 && *__error_nid_postfix() == 12);
    *__error_nid_postfix() = 0;
    void* mincoreReserved = nullptr;
    Require(sceKernelReserveVirtualRange(&mincoreReserved, page, 0, 0) == 0);
    mincoreVec[0] = 0x55;
    Require(mincore_nid_postfix(mincoreReserved, page, mincoreVec) == 0 && mincoreVec[0] == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mincoreReserved), page) == 0);
    auto* readOnlyVec = static_cast<char*>(mmap_nid_postfix(nullptr, page, 1, 0x1002, -1, 0));
    Require(readOnlyVec != reinterpret_cast<void*>(static_cast<std::uintptr_t>(-1)));
    Require(mincore_nid_postfix(memory, page, readOnlyVec) == -1 && *__error_nid_postfix() == 14);
    *__error_nid_postfix() = 0;
    Require(munmap_nid_postfix(readOnlyVec, page) == 0);
    auto* chunkPagesMem = static_cast<char*>(mmap_nid_postfix(nullptr, page * 2, 3, 0x1002, -1, 0));
    Require(chunkPagesMem != reinterpret_cast<void*>(static_cast<std::uintptr_t>(-1)));
    Require(munmap_nid_postfix(chunkPagesMem + page, page) == 0);
    char* boundaryVec = chunkPagesMem + (page - 4096);
    std::memset(boundaryVec, 0x55, 4096);
    void* largeReserved = nullptr;
    Require(sceKernelReserveVirtualRange(&largeReserved, 4097 * page, 0, 0) == 0);
    Require(mincore_nid_postfix(largeReserved, 4097 * page, boundaryVec) == -1 && *__error_nid_postfix() == 14);
    *__error_nid_postfix() = 0;
    Require(static_cast<unsigned char>(boundaryVec[0]) == 0);
    Require(static_cast<unsigned char>(boundaryVec[4095]) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(largeReserved), 4097 * page) == 0);
    Require(munmap_nid_postfix(chunkPagesMem, page) == 0);
    Require(munmap_nid_postfix(memory + 1, 0) == -1 && *__error_nid_postfix() == 22);
    Require(munmap_nid_postfix(memory, 0) == -1 && *__error_nid_postfix() == 22);
    Require(memory[0] == 42);
    Require(munmap_nid_postfix(memory + page + 1, 1) == 0);
    Require(memory[0] == 42 && memory[page * 2] == 73);
    Require(mincore_nid_postfix(memory, page, mincoreVec) == 0 && mincoreVec[0] == 1);
    Require(mincore_nid_postfix(memory, page * 3, mincoreVec) == -1 && *__error_nid_postfix() == 12);
    *__error_nid_postfix() = 0;
    Require(munmap_nid_postfix(memory, page) == 0);
    Require(memory[page * 2] == 73);
    Require(munmap_nid_postfix(memory + page * 2, page) == 0);
    Require(munmap_nid_postfix(memory, page) == 0);
    Require(madvise_nid_postfix(memory, page, 4) == 0);
    Require(mincore_nid_postfix(memory, page, mincoreVec) == -1 && *__error_nid_postfix() == 12);
    *__error_nid_postfix() = 0;
    Require(mincore_nid_postfix(memory, page, badMincoreVec) == -1 && *__error_nid_postfix() == 12);
    *__error_nid_postfix() = 0;
    Require(mincore_nid_postfix(memory, page, nullptr) == -1 && *__error_nid_postfix() == 12);
    *__error_nid_postfix() = 0;
    Require(mprotect_nid_postfix(memory, page, 1) == 0 && *__error_nid_postfix() == 0);
    Require(mprotect_nid_postfix(memory, std::numeric_limits<std::size_t>::max(), 1) == -1 &&
            *__error_nid_postfix() == 22);
    for (int protection : {0, 1, 3, 5}) {
        void* mapped = mmap_nid_postfix(memory, 1, protection, 0x1002, -1, 0);
        Require(mapped != failed);
        {
            GuestAllocations::Mutation mutation;
            const auto range = mutation.Find(mapped);
            Require(range.readable == ((protection & 3) != 0));
            Require(range.writable == ((protection & 2) != 0));
        }
        Require(munmap_nid_postfix(mapped, 1) == 0);
    }

    reject(page, 3, 0x2001002, -1, 0, 22);
    constexpr std::size_t superpage = std::size_t{1} << 21;
    auto* aligned = static_cast<unsigned char*>(mmap_nid_postfix(nullptr, superpage + page, 3, 0x1001002, -1, 0));
    Require(aligned != failed && (reinterpret_cast<std::uintptr_t>(aligned) & (superpage - 1)) == 0);
    aligned[0] = 1;
    aligned[superpage + page - 1] = 2;
    {
        GuestAllocations::Mutation mutation;
        const auto range = mutation.Find(aligned);
        Require(range.bytes == superpage + page && range.readable && range.writable);
    }
    Require(munmap_nid_postfix(aligned, superpage + page) == 0);
    CheckImagePagesAreFlexibleAndCommitted();
}
