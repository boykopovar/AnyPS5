#include "prx/libSceGnmDriverForNeoMode/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr int SubmitInvalid = static_cast<int>(0x80D11000u);
constexpr int GpuUnavailable = static_cast<int>(0x80D110FFu);

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "Gnm Neo submit guest pointer check failed at line %u\n", location.line());
        std::abort();
    }
}

std::size_t PageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return static_cast<std::size_t>(info.dwPageSize);
#else
    const long size = sysconf(_SC_PAGESIZE);
    return size > 0 ? static_cast<std::size_t>(size) : 4096;
#endif
}

struct GuardSpan {
    std::byte* base = nullptr;
    std::size_t pageSize = PageSize();

    GuardSpan() {
#ifdef _WIN32
        void* region = VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(region != nullptr);
        base = static_cast<std::byte*>(region);
#else
        void* region = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(region != MAP_FAILED);
        base = static_cast<std::byte*>(region);
#endif
    }

    ~GuardSpan() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize * 2);
#endif
    }

    GuardSpan(const GuardSpan&) = delete;
    GuardSpan& operator=(const GuardSpan&) = delete;

    void ProtectTail(bool readable, bool writable) {
#ifdef _WIN32
        DWORD previous = 0;
        const DWORD protect = !readable ? PAGE_NOACCESS : (writable ? PAGE_READWRITE : PAGE_READONLY);
        Require(VirtualProtect(base + pageSize, pageSize, protect, &previous) != 0);
#else
        const int protect = !readable ? PROT_NONE : (writable ? (PROT_READ | PROT_WRITE) : PROT_READ);
        Require(mprotect(base + pageSize, pageSize, protect) == 0);
#endif
    }

    void ProtectHead(bool writable) {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(base, pageSize, writable ? PAGE_READWRITE : PAGE_READONLY, &previous) != 0);
#else
        Require(mprotect(base, pageSize, writable ? (PROT_READ | PROT_WRITE) : PROT_READ) == 0);
#endif
    }

    template <typename T>
    T* ExactEnd() const {
        return reinterpret_cast<T*>(base + pageSize - sizeof(T));
    }

    template <typename T>
    T* Straddle() const {
        return reinterpret_cast<T*>(base + pageSize - sizeof(T) + 1);
    }
};

template <typename Call>
bool ThrowsGuestFault(Call call) {
    try {
        call();
    } catch (const GuestFaultError&) {
        return true;
    }
    return false;
}

int Submit(std::uint32_t count, void** dcbAddresses, const std::uint32_t* dcbSizes, void** ccbAddresses, const std::uint32_t* ccbSizes) {
    return sceGnmSubmitCommandBuffersForWorkload(1, count, dcbAddresses, dcbSizes, ccbAddresses, ccbSizes);
}

int SubmitFlip(std::uint32_t count, void** dcbAddresses, const std::uint32_t* dcbSizes, void** ccbAddresses, const std::uint32_t* ccbSizes) {
    return sceGnmSubmitAndFlipCommandBuffersForWorkload(1, count, dcbAddresses, dcbSizes, ccbAddresses, ccbSizes, 1, 0, 1, 0);
}

void CheckValidAndNull() {
    void* dcb[2] = {};
    std::uint32_t sizes[2] = {0x100, 0x200};
    std::uint32_t bad[2] = {0x100, 0};
    std::uint32_t big[2] = {0x100, 0x3ffffd};
    Require(Submit(2, dcb, sizes, nullptr, nullptr) == GpuUnavailable);
    Require(SubmitFlip(2, dcb, sizes, dcb, sizes) == GpuUnavailable);
    Require(Submit(0, nullptr, nullptr, nullptr, nullptr) == GpuUnavailable);
    Require(SubmitFlip(0, nullptr, nullptr, nullptr, nullptr) == GpuUnavailable);
    Require(Submit(2, nullptr, sizes, nullptr, nullptr) == SubmitInvalid);
    Require(Submit(2, dcb, nullptr, nullptr, nullptr) == SubmitInvalid);
    Require(Submit(2, dcb, sizes, nullptr, sizes) == SubmitInvalid);
    Require(Submit(2, dcb, bad, nullptr, nullptr) == SubmitInvalid);
    Require(Submit(2, dcb, big, nullptr, nullptr) == SubmitInvalid);
    Require(Submit(2, dcb, sizes, dcb, big) == SubmitInvalid);
    Require(SubmitFlip(2, nullptr, sizes, nullptr, nullptr) == SubmitInvalid);
    Require(SubmitFlip(2, dcb, nullptr, nullptr, nullptr) == SubmitInvalid);
    Require(SubmitFlip(2, dcb, bad, nullptr, nullptr) == SubmitInvalid);
}

void CheckUnmappedAndReadOnly() {
    void* dcb[2] = {};
    std::uint32_t sizes[2] = {0x100, 0x200};
    auto* unmappedSizes = reinterpret_cast<const std::uint32_t*>(std::uintptr_t{0x10});
    Require(ThrowsGuestFault([&] { Submit(2, dcb, unmappedSizes, nullptr, nullptr); }));
    Require(ThrowsGuestFault([&] { Submit(2, dcb, sizes, dcb, unmappedSizes); }));
    Require(ThrowsGuestFault([&] { SubmitFlip(2, dcb, unmappedSizes, nullptr, nullptr); }));
    Require(ThrowsGuestFault([&] { SubmitFlip(2, dcb, sizes, dcb, unmappedSizes); }));

    GuardSpan span;
    auto* readOnlySizes = reinterpret_cast<std::uint32_t*>(span.base);
    readOnlySizes[0] = 0x100;
    readOnlySizes[1] = 0x200;
    span.ProtectHead(false);
    Require(Submit(2, dcb, readOnlySizes, nullptr, nullptr) == GpuUnavailable);
    Require(Submit(2, dcb, sizes, dcb, readOnlySizes) == GpuUnavailable);
    Require(SubmitFlip(2, dcb, readOnlySizes, dcb, readOnlySizes) == GpuUnavailable);
}

void WriteSizes(void* destination, std::uint32_t first, std::uint32_t second) {
    const std::uint32_t values[2] = {first, second};
    std::memcpy(destination, values, sizeof(values));
}

void CheckStraddle() {
    void* dcb[2] = {};
    GuardSpan mapped;
    auto* mappedSizes = mapped.Straddle<std::uint32_t>();
    WriteSizes(mappedSizes, 0x100, 0x200);
    Require(Submit(2, dcb, mappedSizes, nullptr, nullptr) == GpuUnavailable);
    Require(SubmitFlip(2, dcb, mappedSizes, dcb, mappedSizes) == GpuUnavailable);

    GuardSpan straddled;
    auto* straddledSizes = straddled.Straddle<std::uint32_t>();
    WriteSizes(straddledSizes, 0x100, 0x200);
    straddled.ProtectTail(false, false);
    Require(ThrowsGuestFault([&] { Submit(2, dcb, straddledSizes, nullptr, nullptr); }));
    Require(ThrowsGuestFault([&] { SubmitFlip(2, dcb, straddledSizes, nullptr, nullptr); }));

    GuardSpan straddledCcb;
    auto* straddledCcbSizes = straddledCcb.Straddle<std::uint32_t>();
    WriteSizes(straddledCcbSizes, 0x100, 0x200);
    straddledCcb.ProtectTail(false, false);
    std::uint32_t sizes[2] = {0x100, 0x200};
    Require(ThrowsGuestFault([&] { Submit(2, dcb, sizes, dcb, straddledCcbSizes); }));
    Require(ThrowsGuestFault([&] { SubmitFlip(2, dcb, sizes, dcb, straddledCcbSizes); }));

    GuardSpan exact;
    auto* exactSizes = exact.ExactEnd<std::uint32_t>();
    const std::uint32_t exactValue = 0x100;
    std::memcpy(exactSizes, &exactValue, sizeof(exactValue));
    exact.ProtectTail(false, false);
    Require(Submit(1, dcb, exactSizes, nullptr, nullptr) == GpuUnavailable);

    GuardSpan earlyInvalid;
    auto* earlyInvalidSizes = earlyInvalid.ExactEnd<std::uint32_t>();
    const std::uint32_t zeroSize = 0;
    std::memcpy(earlyInvalidSizes, &zeroSize, sizeof(zeroSize));
    earlyInvalid.ProtectTail(false, false);
    Require(Submit(2, dcb, earlyInvalidSizes, nullptr, nullptr) == SubmitInvalid);
    Require(SubmitFlip(2, dcb, earlyInvalidSizes, nullptr, nullptr) == SubmitInvalid);
}

}

int main() {
    CheckValidAndNull();
    CheckUnmappedAndReadOnly();
    CheckStraddle();
}
