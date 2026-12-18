#include "prx/libSceUsbd/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>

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

constexpr std::int32_t kErrInvalidArg = static_cast<std::int32_t>(0x80240002u);
constexpr std::uint8_t kSentinel = 0xA5;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "USBD bounds check failed at line %u\n", location.line());
        std::abort();
    }
}

template <typename Fn>
bool ThrowsRuntimeError(Fn&& fn) {
    try {
        fn();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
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
        DWORD oldProtect = 0;
        Require(VirtualProtect(static_cast<std::byte*>(region) + pageSize, pageSize, PAGE_NOACCESS, &oldProtect) != 0);
        base = static_cast<std::byte*>(region);
#else
        void* region = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(region != MAP_FAILED);
        Require(mprotect(static_cast<std::byte*>(region) + pageSize, pageSize, PROT_NONE) == 0);
        base = static_cast<std::byte*>(region);
#endif
        std::memset(base, kSentinel, pageSize);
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

    std::byte* Guard() const {
        return base + pageSize;
    }
};

struct ReadOnlyPage {
    std::byte* base = nullptr;
    std::size_t pageSize = PageSize();

    explicit ReadOnlyPage(const void* initialData, std::size_t initialSize) {
        Require(initialSize <= pageSize);
#ifdef _WIN32
        void* region = VirtualAlloc(nullptr, pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(region != nullptr);
        base = static_cast<std::byte*>(region);
        std::memset(base, kSentinel, pageSize);
        if (initialData && initialSize > 0) std::memcpy(base, initialData, initialSize);
        DWORD oldProtect = 0;
        Require(VirtualProtect(base, pageSize, PAGE_READONLY, &oldProtect) != 0);
#else
        void* region = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(region != MAP_FAILED);
        base = static_cast<std::byte*>(region);
        std::memset(base, kSentinel, pageSize);
        if (initialData && initialSize > 0) std::memcpy(base, initialData, initialSize);
        Require(mprotect(base, pageSize, PROT_READ) == 0);
#endif
    }

    ~ReadOnlyPage() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize);
#endif
    }

    ReadOnlyPage(const ReadOnlyPage&) = delete;
    ReadOnlyPage& operator=(const ReadOnlyPage&) = delete;
};

}

int main() {
    GuardSpan span;
    const std::uint8_t setupSeed[8] = {0x80, 0x06, 0x00, 0x01, 0x00, 0x00, 0x12, 0x00};
    ReadOnlyPage roPage(setupSeed, sizeof(setupSeed));
    void* fakeHandle = reinterpret_cast<void*>(0x1000u);
    void* fakeDevice = reinterpret_cast<void*>(0x2000u);

    Require(sceUsbdGetDeviceList(nullptr) == kErrInvalidArg);
    for (std::size_t avail = 0; avail < sizeof(void**); ++avail) {
        Require(sceUsbdGetDeviceList(reinterpret_cast<void***>(span.Guard() - avail)) == kErrInvalidArg);
    }
    Require(sceUsbdGetDeviceList(reinterpret_cast<void***>(roPage.base)) == kErrInvalidArg);

    auto** exactList = reinterpret_cast<void***>(span.Guard() - sizeof(void**));
    *exactList = nullptr;
    Require(sceUsbdGetDeviceList(exactList) == 0);
    sceUsbdFreeDeviceList(*exactList, 1);

    errno = 71;
    Require(sceUsbdHandleEventsTimeout(nullptr) == kErrInvalidArg && errno == 71);
    for (std::size_t avail = 0; avail < sizeof(UsbdTimeval); ++avail) {
        errno = 71;
        Require(sceUsbdHandleEventsTimeout(reinterpret_cast<const UsbdTimeval*>(span.Guard() - avail)) == kErrInvalidArg);
        Require(errno == 71);
    }

    Require(ThrowsRuntimeError([&] { sceUsbdFillControlSetup(nullptr, 0x80, 6, 0x0100, 0, 8); }));
    for (std::size_t avail = 0; avail < 8; ++avail) {
        Require(ThrowsRuntimeError([&] {
            sceUsbdFillControlSetup(reinterpret_cast<std::uint8_t*>(span.Guard() - avail), 0x80, 6, 0x0100, 0, 8);
        }));
    }
    Require(ThrowsRuntimeError([&] {
        sceUsbdFillControlSetup(reinterpret_cast<std::uint8_t*>(roPage.base), 0x80, 6, 0x0100, 0, 8);
    }));
    auto* exactSetup = reinterpret_cast<std::uint8_t*>(span.Guard() - 8);
    sceUsbdFillControlSetup(exactSetup, 0x80, 6, 0x0100, 0, 16);
    Require(exactSetup[6] == 16 && exactSetup[7] == 0);

    UsbdTransfer* transfer = sceUsbdAllocTransfer(0);
    Require(transfer != nullptr);
    for (std::size_t avail = 6; avail < 8; ++avail) {
        Require(ThrowsRuntimeError([&] {
            sceUsbdFillControlTransfer(transfer, fakeHandle, reinterpret_cast<std::uint8_t*>(span.Guard() - avail), nullptr, nullptr, 0);
        }));
    }
    sceUsbdFillControlTransfer(transfer, fakeHandle, reinterpret_cast<std::uint8_t*>(roPage.base), nullptr, nullptr, 0);
    Require(transfer->length == 8 + 0x12);
    sceUsbdFreeTransfer(transfer);

    std::int32_t transferred = 0;
    std::uint8_t ioBuf[16]{};
    Require(sceUsbdBulkTransfer(fakeHandle, 0x81, ioBuf, sizeof(ioBuf), reinterpret_cast<std::int32_t*>(span.Guard() - 2), 0) == kErrInvalidArg);
    Require(sceUsbdBulkTransfer(fakeHandle, 0x81, ioBuf, sizeof(ioBuf), reinterpret_cast<std::int32_t*>(roPage.base), 0) == kErrInvalidArg);
    Require(sceUsbdBulkTransfer(fakeHandle, 0x81, reinterpret_cast<std::uint8_t*>(roPage.base), 4, &transferred, 0) == kErrInvalidArg);
    Require(sceUsbdBulkTransfer(fakeHandle, 0x81, reinterpret_cast<std::uint8_t*>(span.Guard() - 2), 4, &transferred, 0) == kErrInvalidArg);
    Require(sceUsbdBulkTransfer(fakeHandle, 0x01, reinterpret_cast<std::uint8_t*>(span.Guard() - 2), 4, &transferred, 0) == kErrInvalidArg);

    Require(sceUsbdInterruptTransfer(fakeHandle, 0x81, ioBuf, sizeof(ioBuf), reinterpret_cast<std::int32_t*>(span.Guard() - 2), 0) == kErrInvalidArg);
    Require(sceUsbdInterruptTransfer(fakeHandle, 0x81, ioBuf, sizeof(ioBuf), reinterpret_cast<std::int32_t*>(roPage.base), 0) == kErrInvalidArg);
    Require(sceUsbdInterruptTransfer(fakeHandle, 0x81, reinterpret_cast<std::uint8_t*>(roPage.base), 4, &transferred, 0) == kErrInvalidArg);
    Require(sceUsbdInterruptTransfer(fakeHandle, 0x01, reinterpret_cast<std::uint8_t*>(span.Guard() - 2), 4, &transferred, 0) == kErrInvalidArg);

    Require(sceUsbdControlTransfer(fakeHandle, 0x00, 9, 1, 0, reinterpret_cast<std::uint8_t*>(span.Guard() - 2), 4, 0) == kErrInvalidArg);
    Require(sceUsbdControlTransfer(fakeHandle, 0x80, 6, 0x0100, 0, reinterpret_cast<std::uint8_t*>(roPage.base), 4, 0) == kErrInvalidArg);
    Require(sceUsbdControlTransfer(fakeHandle, 0x80, 6, 0x0100, 0, reinterpret_cast<std::uint8_t*>(span.Guard() - 2), 4, 0) == kErrInvalidArg);

    Require(sceUsbdGetActiveConfigDescriptor(fakeDevice, nullptr) == kErrInvalidArg);
    Require(sceUsbdGetActiveConfigDescriptor(fakeDevice, reinterpret_cast<void**>(span.Guard() - 2)) == kErrInvalidArg);
    Require(sceUsbdGetActiveConfigDescriptor(fakeDevice, reinterpret_cast<void**>(roPage.base)) == kErrInvalidArg);
    Require(sceUsbdGetConfigDescriptor(fakeDevice, 0, reinterpret_cast<void**>(roPage.base)) == kErrInvalidArg);
    Require(sceUsbdGetConfigDescriptorByValue(fakeDevice, 1, reinterpret_cast<void**>(roPage.base)) == kErrInvalidArg);
    Require(sceUsbdOpen(fakeDevice, reinterpret_cast<void**>(span.Guard() - 2)) == kErrInvalidArg);
    Require(sceUsbdOpen(fakeDevice, reinterpret_cast<void**>(roPage.base)) == kErrInvalidArg);

    Require(sceUsbdGetConfiguration(fakeHandle, reinterpret_cast<std::int32_t*>(span.Guard() - 2)) == kErrInvalidArg);
    Require(sceUsbdGetConfiguration(fakeHandle, reinterpret_cast<std::int32_t*>(roPage.base)) == kErrInvalidArg);

    Require(sceUsbdGetStringDescriptor(fakeHandle, 0, 0, reinterpret_cast<std::uint8_t*>(span.Guard() - 2), 4) == kErrInvalidArg);
    Require(sceUsbdGetStringDescriptor(fakeHandle, 0, 0, reinterpret_cast<std::uint8_t*>(roPage.base), 4) == kErrInvalidArg);
    Require(sceUsbdGetStringDescriptorAscii(fakeHandle, 0, reinterpret_cast<std::uint8_t*>(span.Guard() - 2), 4) == kErrInvalidArg);
    Require(sceUsbdGetStringDescriptorAscii(fakeHandle, 0, reinterpret_cast<std::uint8_t*>(roPage.base), 4) == kErrInvalidArg);
    Require(sceUsbdGetDescriptor(fakeHandle, 1, 0, reinterpret_cast<std::uint8_t*>(span.Guard() - 2), 4) == kErrInvalidArg);
    Require(sceUsbdGetDescriptor(fakeHandle, 1, 0, reinterpret_cast<std::uint8_t*>(roPage.base), 4) == kErrInvalidArg);

    Require(sceUsbdSubmitTransfer(nullptr) == kErrInvalidArg);
    Require(sceUsbdSubmitTransfer(reinterpret_cast<UsbdTransfer*>(span.Guard() - 4)) == kErrInvalidArg);

    return 0;
}
