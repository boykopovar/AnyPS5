#include "prx/libSceMbus/include/Api.hpp"
#include "prx/libc/include/General.hpp"

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr auto kInvalidArgument = static_cast<std::int32_t>(0x809B0080u);
constexpr auto kUnconvertibleClass = static_cast<std::int32_t>(0x809B0008u);
constexpr std::uint8_t kSentinel = 0xA5;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "Mbus bounds check failed at line %u\n", location.line());
        std::abort();
    }
}

void RequireGuestFault(auto call, std::source_location location = std::source_location::current()) {
    errno = 71;
    try {
        call();
    } catch (const GuestFaultError&) {
        Require(errno == 71, location);
        return;
    }
    Require(false, location);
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

void TestDeviceServiceInitializeBounds() {
    GuardSpan initSpan;
    GuardSpan threadSpan;

    errno = 71;
    Require(sceDeviceServiceInitialize(3, nullptr) == 0);
    Require(errno == 71);

    errno = 71;
    Require(sceDeviceServiceInitialize(3, reinterpret_cast<const DeviceServiceInitParam*>(initSpan.Guard())) == kInvalidArgument);
    Require(errno == 71);

    DeviceServiceInitParam initParam{};
    initParam.size = sizeof(DeviceServiceInitParam);
    initParam.reserved = 0;
    initParam.threadParam = nullptr;
    auto* straddleInit = initSpan.Guard() - sizeof(DeviceServiceInitParam) + 1;
    std::memcpy(straddleInit, &initParam, sizeof(DeviceServiceInitParam) - 1);
    errno = 71;
    Require(sceDeviceServiceInitialize(3, reinterpret_cast<const DeviceServiceInitParam*>(straddleInit)) == kInvalidArgument);
    Require(errno == 71);

    auto* exactInit = initSpan.Guard() - sizeof(DeviceServiceInitParam);
    std::memcpy(exactInit, &initParam, sizeof(initParam));

    errno = 71;
    Require(sceDeviceServiceInitialize(3, reinterpret_cast<const DeviceServiceInitParam*>(exactInit)) == 0);
    Require(errno == 71);

    initParam.threadParam = reinterpret_cast<const DeviceServiceThreadParam*>(threadSpan.Guard());
    std::memcpy(exactInit, &initParam, sizeof(initParam));
    errno = 71;
    Require(sceDeviceServiceInitialize(3, reinterpret_cast<const DeviceServiceInitParam*>(exactInit)) == kInvalidArgument);
    Require(errno == 71);

    DeviceServiceThreadParam straddleThreadData{};
    auto* straddleThread = threadSpan.Guard() - sizeof(DeviceServiceThreadParam) + 1;
    std::memcpy(straddleThread, &straddleThreadData, sizeof(DeviceServiceThreadParam) - 1);
    initParam.threadParam = reinterpret_cast<const DeviceServiceThreadParam*>(straddleThread);
    std::memcpy(exactInit, &initParam, sizeof(initParam));
    errno = 71;
    Require(sceDeviceServiceInitialize(3, reinterpret_cast<const DeviceServiceInitParam*>(exactInit)) == kInvalidArgument);
    Require(errno == 71);

    DeviceServiceThreadParam threadParam{};
    threadParam.reserved = 1;
    auto* exactThread = threadSpan.Guard() - sizeof(DeviceServiceThreadParam);
    std::memcpy(exactThread, &threadParam, sizeof(threadParam));
    initParam.threadParam = reinterpret_cast<const DeviceServiceThreadParam*>(exactThread);
    std::memcpy(exactInit, &initParam, sizeof(initParam));
    errno = 71;
    Require(sceDeviceServiceInitialize(3, reinterpret_cast<const DeviceServiceInitParam*>(exactInit)) == kInvalidArgument);
    Require(errno == 71);

    threadParam.reserved = 0;
    std::memcpy(exactThread, &threadParam, sizeof(threadParam));
    bool threw = false;
    try {
        sceDeviceServiceInitialize(3, reinterpret_cast<const DeviceServiceInitParam*>(exactInit));
    } catch (const std::runtime_error&) {
        threw = true;
    }
    Require(threw);
}

void TestQueryDeviceInfoBounds() {
    GuardSpan filterSpan;
    GuardSpan countSpan;
    ReadOnlyPage roPage(nullptr, 0);
    std::array<std::uint8_t, 112> info{};
    std::int32_t count = 7;

    errno = 71;
    Require(sceDeviceServiceQueryDeviceInfo_(0x8001, nullptr, 0, info.data(), 1, &count, nullptr, info.size()) == kInvalidArgument);
    Require(errno == 71);
    Require(count == 7);

    errno = 71;
    Require(sceDeviceServiceQueryDeviceInfo_(0x8001,
        reinterpret_cast<const DeviceServiceUsageFilter*>(filterSpan.Guard()), 0, info.data(), 1, &count, nullptr, info.size()) == kInvalidArgument);
    Require(errno == 71);
    Require(count == 7);

    errno = 71;
    Require(sceDeviceServiceQueryDeviceInfo_(0x8001,
        reinterpret_cast<const DeviceServiceUsageFilter*>(filterSpan.Guard() - sizeof(DeviceServiceUsageFilter) + 1), 0, info.data(), 1, &count, nullptr, info.size()) == kInvalidArgument);
    Require(errno == 71);
    Require(count == 7);

    DeviceServiceUsageFilter filter{1, 2, 3};
    auto* exactFilter = filterSpan.Guard() - sizeof(DeviceServiceUsageFilter);
    std::memcpy(exactFilter, &filter, sizeof(filter));

    errno = 71;
    Require(sceDeviceServiceQueryDeviceInfo_(0x8001,
        reinterpret_cast<const DeviceServiceUsageFilter*>(exactFilter), 0, info.data(), 1,
        reinterpret_cast<std::int32_t*>(countSpan.Guard()), nullptr, info.size()) == kInvalidArgument);
    Require(errno == 71);

    errno = 71;
    Require(sceDeviceServiceQueryDeviceInfo_(0x8001,
        reinterpret_cast<const DeviceServiceUsageFilter*>(exactFilter), 0, info.data(), 1,
        reinterpret_cast<std::int32_t*>(countSpan.Guard() - sizeof(std::int32_t) + 1), nullptr, info.size()) == kInvalidArgument);
    Require(errno == 71);

    errno = 71;
    Require(sceDeviceServiceQueryDeviceInfo_(0x8001,
        reinterpret_cast<const DeviceServiceUsageFilter*>(exactFilter), 0, info.data(), 1,
        reinterpret_cast<std::int32_t*>(roPage.base), nullptr, info.size()) == kInvalidArgument);
    Require(errno == 71);
    Require(roPage.base[0] == std::byte{kSentinel});

    auto* exactCount = reinterpret_cast<std::int32_t*>(countSpan.Guard() - sizeof(std::int32_t));
    std::int32_t sentinel = 99;
    std::memcpy(exactCount, &sentinel, sizeof(sentinel));
    errno = 71;
    Require(sceDeviceServiceQueryDeviceInfo_(0x8001,
        reinterpret_cast<const DeviceServiceUsageFilter*>(exactFilter), 0, info.data(), 1,
        exactCount, nullptr, info.size()) == 0);
    Require(errno == 71);
    std::memcpy(&count, exactCount, sizeof(count));
    Require(count == 0);
}

void TestConvertDeviceIdBounds() {
    GuardSpan localSpan;
    GuardSpan classSpan;
    GuardSpan wideSpan;
    ReadOnlyPage roPage(nullptr, 0);

    std::uint32_t deviceClass = 7;
    for (auto* address : {localSpan.Guard(), localSpan.Guard() - 2, roPage.base}) {
        RequireGuestFault([&] {
            sceMbusConvertToLocalDeviceId(0x0020123456789ABCull,
                reinterpret_cast<std::uint32_t*>(address), &deviceClass);
        });
        Require(deviceClass == 7);
    }
    Require(roPage.base[0] == std::byte{kSentinel});

    std::uint32_t local = 7;
    errno = 71;
    Require(sceMbusConvertToLocalDeviceId(0x0020123456789ABCull,
        &local, reinterpret_cast<std::uint32_t*>(classSpan.Guard() - 2)) == kInvalidArgument);
    Require(local == 0x56789ABC);
    Require(errno == 71);

    errno = 71;
    Require(sceMbusConvertToLocalDeviceId(0x0020123456789ABCull,
        nullptr, reinterpret_cast<std::uint32_t*>(classSpan.Guard())) == kInvalidArgument);
    Require(errno == 71);

    errno = 71;
    Require(sceMbusConvertToLocalDeviceId(0x0020123456789ABCull,
        nullptr, reinterpret_cast<std::uint32_t*>(roPage.base)) == kInvalidArgument);
    Require(errno == 71);
    Require(roPage.base[0] == std::byte{kSentinel});

    auto* exactLocal = reinterpret_cast<std::uint32_t*>(localSpan.Guard() - sizeof(std::uint32_t));
    auto* exactClass = reinterpret_cast<std::uint32_t*>(classSpan.Guard() - sizeof(std::uint32_t));
    errno = 71;
    Require(sceMbusConvertToLocalDeviceId(0x0020123456789ABCull, exactLocal, exactClass) == 0);
    Require(errno == 71);
    std::memcpy(&local, exactLocal, sizeof(local));
    std::memcpy(&deviceClass, exactClass, sizeof(deviceClass));
    Require(local == 0x56789ABC && deviceClass == 0x20);

    for (auto* address : {wideSpan.Guard(), wideSpan.Guard() - 4, roPage.base}) {
        auto* output = reinterpret_cast<std::uint64_t*>(address);
        RequireGuestFault([&] { sceMbusConvertToLocalDeviceId2(0x0010123456789ABCull, 0x10, output); });
        RequireGuestFault([&] { sceMbusConvertToMbusDeviceId(0x123456789ABCull, 0x20, output); });
        RequireGuestFault([&] { sceMbusConvertToMbusDeviceId(0x123456789ABCull, 0x30, output); });
    }
    Require(roPage.base[0] == std::byte{kSentinel});

    auto* exactWide = reinterpret_cast<std::uint64_t*>(wideSpan.Guard() - sizeof(std::uint64_t));
    errno = 71;
    Require(sceMbusConvertToLocalDeviceId2(0x0010123456789ABCull, 0x10, exactWide) == 0);
    Require(errno == 71);
    std::uint64_t out64 = 0;
    std::memcpy(&out64, exactWide, sizeof(out64));
    Require(out64 == 0x123456789ABCull);

    errno = 71;
    Require(sceMbusConvertToMbusDeviceId(0x123456789ABCull, 0x20, exactWide) == 0);
    Require(errno == 71);
    std::memcpy(&out64, exactWide, sizeof(out64));
    Require(out64 == 0x0020123456789ABCull);

    errno = 71;
    Require(sceMbusConvertToMbusDeviceId(0x123456789ABCull, 0x30, exactWide) == kUnconvertibleClass);
    Require(errno == 71);
    std::memcpy(&out64, exactWide, sizeof(out64));
    Require(out64 == 0);
}

void TestEventCallbackFuncsInitBounds() {
    GuardSpan span;
    ReadOnlyPage roPage(nullptr, 0);

    errno = 71;
    sceMbusEventCallbackFuncsInit_(reinterpret_cast<MbusEventCallbacks*>(span.Guard()), sizeof(MbusEventCallbacks));
    Require(errno == 71);

    errno = 71;
    sceMbusEventCallbackFuncsInit_(reinterpret_cast<MbusEventCallbacks*>(roPage.base), sizeof(MbusEventCallbacks));
    Require(errno == 71);
    Require(roPage.base[0] == std::byte{kSentinel});

    errno = 71;
    sceMbusEventCallbackFuncsInit_(reinterpret_cast<MbusEventCallbacks*>(span.Guard() - 8), sizeof(MbusEventCallbacks));
    Require(errno == 71);
    Require(span.Guard()[-9] == std::byte{kSentinel});

    errno = 71;
    sceMbusEventCallbackFuncsInit_(reinterpret_cast<MbusEventCallbacks*>(span.Guard() - 300), 310);
    Require(errno == 71);
    Require(span.Guard()[-301] == std::byte{kSentinel});

    std::memset(span.base, kSentinel, span.pageSize);
    errno = 71;
    sceMbusEventCallbackFuncsInit_(reinterpret_cast<MbusEventCallbacks*>(span.Guard() - sizeof(MbusEventCallbacks)), sizeof(MbusEventCallbacks));
    Require(errno == 71);
    Require(span.Guard()[-static_cast<std::ptrdiff_t>(sizeof(MbusEventCallbacks)) - 1] == std::byte{kSentinel});
    for (std::size_t i = 0; i < sizeof(MbusEventCallbacks); ++i) {
        Require(span.Guard()[static_cast<std::ptrdiff_t>(i) - static_cast<std::ptrdiff_t>(sizeof(MbusEventCallbacks))] == std::byte{0});
    }
}

}

int main() {
    TestDeviceServiceInitializeBounds();
    TestQueryDeviceInfoBounds();
    TestConvertDeviceIdBounds();
    TestEventCallbackFuncsInitBounds();
    Require(sceDeviceServiceTerminate() == 0);
    return 0;
}
