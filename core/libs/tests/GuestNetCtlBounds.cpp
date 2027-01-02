#include "prx/libSceNetCtl/include/NetCtl.hpp"
#include "SceTypes.hpp"

#include <array>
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

struct sockaddr_in;

extern "C" void NetCtlSetStunServers_nid_no_patch(const sockaddr_in* servers, std::size_t count, int timeoutMs);

namespace {

constexpr int kErrInvalidSize = static_cast<int>(0x80412111);
constexpr int kErrInvalidAddr = static_cast<int>(0x80412107);
constexpr int kErrNotConnected = static_cast<int>(0x80412108);
constexpr int kEventDisconnected = 1;
constexpr int kInfoDevice = 1;
constexpr int kInfoEtherAddr = 2;
constexpr int kInfoSsid = 6;
constexpr int kInfoIpAddress = 14;
constexpr std::uint32_t kInfoV6IpAddress = 1;
constexpr std::uint32_t kInfoV6LinkLocal = 2;
constexpr std::uint8_t kSentinel = 0xA5;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "NetCtl bounds check failed at line %u\n", location.line());
        std::abort();
    }
}

template <typename Fn>
bool Faults(Fn&& fn) {
    try {
        fn();
    } catch (const std::runtime_error& error) {
        const char* message = error.what();
        return std::strstr(message, "sceNetCtlGetNatInfo") != nullptr && std::strstr(message, "faults on") != nullptr;
    }
    return false;
}

bool OkOrDisconnected(int rc) {
    return rc == 0 || rc == kErrNotConnected;
}

bool InvalidOrDisconnected(int rc) {
    return rc == kErrInvalidAddr || rc == kErrNotConnected;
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

    template <typename T>
    T* ExactEnd() const {
        return reinterpret_cast<T*>(base + pageSize - sizeof(T));
    }

    template <typename T>
    T* Straddle(std::size_t width = sizeof(T), std::size_t overlap = 1) const {
        return reinterpret_cast<T*>(base + pageSize - width + overlap);
    }
};

struct ReadOnlyPage {
    std::byte* base = nullptr;
    std::size_t pageSize = PageSize();

    ReadOnlyPage() {
#ifdef _WIN32
        void* region = VirtualAlloc(nullptr, pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(region != nullptr);
        base = static_cast<std::byte*>(region);
#else
        void* region = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(region != MAP_FAILED);
        base = static_cast<std::byte*>(region);
#endif
        std::memset(base, kSentinel, pageSize);
    }

    void Lock() {
#ifdef _WIN32
        DWORD oldProtect = 0;
        Require(VirtualProtect(base, pageSize, PAGE_READONLY, &oldProtect) != 0);
#else
        Require(mprotect(base, pageSize, PROT_READ) == 0);
#endif
    }

    bool IsIntact(std::size_t bytes) const {
        for (std::size_t i = 0; i < bytes; ++i) {
            if (static_cast<std::uint8_t>(base[i]) != kSentinel) return false;
        }
        return true;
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

void APS5_VABI DummyCallback(int, void*) {}

void CheckIntOutApi(int (APS5_VABI* fn)(int*), const GuardSpan& span, const ReadOnlyPage& ro) {
    int* exact = span.ExactEnd<int>();
    *exact = -1;
    Require(fn(exact) == 0);
    Require(*exact >= 0);
    Require(fn(span.Straddle<int>()) == kErrInvalidAddr);
    Require(fn(reinterpret_cast<int*>(ro.base)) == kErrInvalidAddr);
    Require(ro.IsIntact(sizeof(int)));
}

void CheckEventIntOutApi(int (APS5_VABI* fn)(int, int*), const GuardSpan& span, const ReadOnlyPage& ro) {
    int* exact = span.ExactEnd<int>();
    *exact = -1;
    Require(fn(kEventDisconnected, exact) == 0);
    Require(*exact == 0);
    Require(fn(kEventDisconnected, span.Straddle<int>()) == kErrInvalidAddr);
    Require(fn(kEventDisconnected, reinterpret_cast<int*>(ro.base)) == kErrInvalidAddr);
    Require(ro.IsIntact(sizeof(int)));
}

void CheckCallbackBounds(const GuardSpan& span, const ReadOnlyPage& ro) {
    using RegFn = int (APS5_VABI*)(NetCtlCallback, void*, int*);
    using UnregFn = int (APS5_VABI*)(int);
    struct Pair {
        RegFn reg;
        UnregFn unreg;
    };
    const std::array<Pair, 6> pairs{{
        {sceNetCtlRegisterCallback, sceNetCtlUnregisterCallback},
        {sceNetCtlRegisterCallbackV6, sceNetCtlUnregisterCallbackV6},
        {sceNetCtlRegisterCallbackIpcInt, sceNetCtlUnregisterCallbackIpcInt},
        {sceNetCtlRegisterCallbackV6IpcInt, sceNetCtlUnregisterCallbackV6IpcInt},
        {sceNetCtlRegisterCallbackForNpToolkit, sceNetCtlUnregisterCallbackForNpToolkit},
        {sceNetCtlRegisterCallbackForLibIpcInt, sceNetCtlUnregisterCallbackForLibIpcInt},
    }};
    for (const auto& pair : pairs) {
        int* exactCid = span.ExactEnd<int>();
        *exactCid = -1;
        Require(pair.reg(DummyCallback, nullptr, exactCid) == 0);
        Require(*exactCid >= 0);
        Require(pair.unreg(*exactCid) == 0);

        Require(pair.reg(DummyCallback, nullptr, span.Straddle<int>()) == kErrInvalidAddr);
        Require(pair.reg(DummyCallback, nullptr, reinterpret_cast<int*>(ro.base)) == kErrInvalidAddr);
        Require(ro.IsIntact(sizeof(int)));
    }
}

void CheckGetInfoBounds(const GuardSpan& span, const ReadOnlyPage& ro) {
    struct Case {
        int code;
        std::size_t writeWidth;
    };
    const std::array<Case, 4> cases{{
        {kInfoDevice, sizeof(std::uint32_t)},
        {kInfoEtherAddr, 6},
        {kInfoIpAddress, 16},
        {kInfoSsid, sizeof(NetCtlInfo)},
    }};
    for (const auto& entry : cases) {
        NetCtlInfo* exact = span.ExactEnd<NetCtlInfo>();
        std::memset(exact, 0x5A, sizeof(NetCtlInfo));
        const int rc = sceNetCtlGetInfo(entry.code, exact);
        Require(OkOrDisconnected(rc));
        Require(InvalidOrDisconnected(sceNetCtlGetInfo(entry.code, span.Straddle<NetCtlInfo>(entry.writeWidth, 1))));
        Require(InvalidOrDisconnected(sceNetCtlGetInfoIpcInt(static_cast<std::uint32_t>(entry.code),
                                                            span.Straddle<NetCtlInfo>(entry.writeWidth, 1))));
        Require(InvalidOrDisconnected(sceNetCtlGetInfo(entry.code, reinterpret_cast<NetCtlInfo*>(ro.base))));
        Require(InvalidOrDisconnected(sceNetCtlGetInfoIpcInt(static_cast<std::uint32_t>(entry.code),
                                                            reinterpret_cast<NetCtlInfo*>(ro.base))));
        Require(ro.IsIntact(sizeof(NetCtlInfo)));
    }
}

void CheckGetInfoV6Bounds(const GuardSpan& span, const ReadOnlyPage& ro) {
    constexpr std::size_t kV6WriteWidth = 47;
    for (std::uint32_t code : {kInfoV6IpAddress, kInfoV6LinkLocal}) {
        NetCtlInfoV6* exact = span.ExactEnd<NetCtlInfoV6>();
        std::memset(exact, 0x5A, sizeof(NetCtlInfoV6));
        const int rc = sceNetCtlGetInfoV6(code, exact);
        Require(OkOrDisconnected(rc));
        Require(InvalidOrDisconnected(sceNetCtlGetInfoV6(code, span.Straddle<NetCtlInfoV6>(kV6WriteWidth, 1))));
        Require(InvalidOrDisconnected(sceNetCtlGetInfoV6IpcInt(code, span.Straddle<NetCtlInfoV6>(kV6WriteWidth, 1))));
        Require(InvalidOrDisconnected(sceNetCtlGetInfoV6(code, reinterpret_cast<NetCtlInfoV6*>(ro.base))));
        Require(InvalidOrDisconnected(sceNetCtlGetInfoV6IpcInt(code, reinterpret_cast<NetCtlInfoV6*>(ro.base))));
        Require(ro.IsIntact(sizeof(NetCtlInfoV6)));
    }
}

void CheckGetIfStatBounds(const GuardSpan& span, const ReadOnlyPage& ro) {
    NetCtlIfStat* exact = span.ExactEnd<NetCtlIfStat>();
    std::memset(exact, 0x5A, sizeof(NetCtlIfStat));
    const int rc = sceNetCtlGetIfStat(exact);
    Require(OkOrDisconnected(rc));
    Require(InvalidOrDisconnected(sceNetCtlGetIfStat(span.Straddle<NetCtlIfStat>())));
    Require(InvalidOrDisconnected(sceNetCtlGetIfStat(reinterpret_cast<NetCtlIfStat*>(ro.base))));
    Require(ro.IsIntact(sizeof(NetCtlIfStat)));
}

void CheckGetNatInfoBounds(const GuardSpan& span) {
    NetCtlSetStunServers_nid_no_patch(nullptr, 0, 1);

    Require(Faults([&] { sceNetCtlGetNatInfo(span.Straddle<NetCtlNatInfo>(sizeof(std::uint32_t), 1)); }));

    auto* badSize = reinterpret_cast<NetCtlNatInfo*>(span.base + span.pageSize - sizeof(std::uint32_t));
    std::uint32_t wrongSize = 0;
    std::memcpy(badSize, &wrongSize, sizeof(wrongSize));
    Require(sceNetCtlGetNatInfo(badSize) == kErrInvalidSize);

    NetCtlNatInfo* exact = span.ExactEnd<NetCtlNatInfo>();
    *exact = {sizeof(NetCtlNatInfo), 99, 99, 0};
    const int exactRc = sceNetCtlGetNatInfo(exact);
    Require(OkOrDisconnected(exactRc));
    auto* straddleOut = span.Straddle<NetCtlNatInfo>();
    const std::uint32_t validSize = sizeof(NetCtlNatInfo);
    std::memcpy(straddleOut, &validSize, sizeof(validSize));
    Require(InvalidOrDisconnected(sceNetCtlGetNatInfo(straddleOut)));

    ReadOnlyPage roNat;
    auto* roPtr = reinterpret_cast<NetCtlNatInfo*>(roNat.base);
    *roPtr = {sizeof(NetCtlNatInfo), 77, 88, 0x12345678u};
    roNat.Lock();
    const int roRc = sceNetCtlGetNatInfo(roPtr);
    Require(InvalidOrDisconnected(roRc));
    Require(roPtr->stun_status == 77 && roPtr->nat_type == 88 && roPtr->mapped_addr == 0x12345678u);

    NetCtlSetStunServers_nid_no_patch(nullptr, 0, 0);
}

}

int main() {
    Require(sceNetCtlInit() == 0);

    GuardSpan span;
    ReadOnlyPage ro;
    ro.Lock();

    CheckIntOutApi(sceNetCtlGetState, span, ro);
    CheckIntOutApi(sceNetCtlGetStateV6, span, ro);
    CheckIntOutApi(sceNetCtlGetStateIpcInt, span, ro);
    CheckIntOutApi(sceNetCtlGetStateV6IpcInt, span, ro);

    CheckEventIntOutApi(sceNetCtlGetResult, span, ro);
    CheckEventIntOutApi(sceNetCtlGetResultIpcInt, span, ro);
    CheckEventIntOutApi(sceNetCtlGetResultV6, span, ro);
    CheckEventIntOutApi(sceNetCtlGetResultV6IpcInt, span, ro);

    CheckCallbackBounds(span, ro);

    Require(sceNetCtlGetEtherLinkMode(span.Straddle<int>()) == kErrInvalidAddr);
    Require(sceNetCtlGetEtherLinkMode(reinterpret_cast<int*>(ro.base)) == kErrInvalidAddr);
    Require(sceNetCtlGetWifiType(span.Straddle<int>()) == kErrInvalidAddr);
    Require(sceNetCtlGetWifiType(reinterpret_cast<int*>(ro.base)) == kErrInvalidAddr);
    Require(ro.IsIntact(sizeof(int)));

    CheckGetIfStatBounds(span, ro);
    CheckGetInfoBounds(span, ro);
    CheckGetInfoV6Bounds(span, ro);
    CheckGetNatInfoBounds(span);

    sceNetCtlTerm();
    return 0;
}
