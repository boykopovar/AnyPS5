#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <source_location>
#include <stdexcept>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "libwebrtc SentPacket check failed at line %u\n", location.line());
    std::abort();
}

template<typename TAction> void RequireInvalidArgument(TAction action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    Require(false);
}

constexpr std::array<std::int64_t, 5> Values {0, -1, 1234567890123, std::numeric_limits<std::int64_t>::min(), std::numeric_limits<std::int64_t>::max()};

struct GuardedPage {
    void* base = nullptr;
    std::size_t size = 0;

    GuardedPage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        size = info.dwPageSize;
        base = VirtualAlloc(nullptr, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
#else
        size = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        base = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (base == MAP_FAILED)
            base = nullptr;
#endif
        Require(base != nullptr);
    }

    ~GuardedPage() {
        if (!base)
            return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, size);
#endif
    }

    GuardedPage(const GuardedPage&) = delete;
    GuardedPage& operator=(const GuardedPage&) = delete;

    template<typename T>
    T* As() const {
        return static_cast<T*>(base);
    }

    void SetReadOnly() const {
#ifdef _WIN32
        DWORD prev = 0;
        Require(VirtualProtect(base, size, PAGE_READONLY, &prev) != 0);
#else
        Require(mprotect(base, size, PROT_READ) == 0);
#endif
    }

    void SetInaccessible() const {
#ifdef _WIN32
        DWORD prev = 0;
        Require(VirtualProtect(base, size, PAGE_NOACCESS, &prev) != 0);
#else
        Require(mprotect(base, size, PROT_NONE) == 0);
#endif
    }
};

template<typename T>
struct MappedObject {
    GuardedPage page;
    T* get() const { return page.As<T>(); }
    T& operator*() const { return *get(); }
    T* operator->() const { return get(); }
};

void TestDefault() {
    MappedObject<WebRtcSentPacket> packet;
    for (auto id : Values) {
        for (auto time : Values) {
            std::memset(packet.get(), 0xA5, sizeof(WebRtcSentPacket));
            _ZN3rtc10SentPacketC1Ell_nid_postfix(packet.get(), id, time);
            Require(packet->packetId == id);
            Require(packet->sendTimeMs == time);
            Require(!packet->info.includedInFeedback);
            Require(!packet->info.includedInAllocation);
            Require(!packet->info.isMedia);
            Require(packet->info.packetType == 0);
            Require(packet->info.protocol == 0);
            Require(!packet->info.hasNetworkId);
            Require(packet->info.packetSizeBytes == 0);
            Require(packet->info.turnOverheadBytes == 0);
            Require(packet->info.ipOverheadBytes == 0);
        }
    }
    RequireInvalidArgument([] { _ZN3rtc10SentPacketC1Ell_nid_postfix(nullptr, 1, 2); });
}

void TestCopy() {
    MappedObject<WebRtcPacketInfo> info;
    MappedObject<WebRtcSentPacket> packet;
    for (unsigned bits = 0; bits < 16; ++bits) {
        std::memset(info.get(), 0x5A, sizeof(WebRtcPacketInfo));
        info->includedInFeedback = (bits & 1) != 0;
        info->includedInAllocation = (bits & 2) != 0;
        info->isMedia = (bits & 4) != 0;
        info->packetType = bits % 6;
        info->protocol = bits % 5;
        info->networkId = 0xFEDC;
        info->hasNetworkId = (bits & 8) != 0;
        info->packetSizeBytes = 0x123456789ABCDEF0;
        info->turnOverheadBytes = 0xFEDCBA9876543210;
        info->ipOverheadBytes = 0x876543210FEDCBA9;
        for (auto id : Values) {
            for (auto time : Values) {
                std::memset(packet.get(), 0xA5, sizeof(WebRtcSentPacket));
                _ZN3rtc10SentPacketC1EllRKNS_10PacketInfoE_nid_postfix(packet.get(), id, time, info.get());
                Require(packet->packetId == id);
                Require(packet->sendTimeMs == time);
                Require(packet->info.includedInFeedback == info->includedInFeedback);
                Require(packet->info.includedInAllocation == info->includedInAllocation);
                Require(packet->info.isMedia == info->isMedia);
                Require(packet->info.packetType == info->packetType);
                Require(packet->info.protocol == info->protocol);
                Require(packet->info.hasNetworkId == info->hasNetworkId);
                if (info->hasNetworkId)
                    Require(packet->info.networkId == 0xFEDC);
                Require(packet->info.packetSizeBytes == info->packetSizeBytes);
                Require(packet->info.turnOverheadBytes == info->turnOverheadBytes);
                Require(packet->info.ipOverheadBytes == info->ipOverheadBytes);
            }
        }
    }
    *info = WebRtcPacketInfo {};
    RequireInvalidArgument([&] { _ZN3rtc10SentPacketC1EllRKNS_10PacketInfoE_nid_postfix(nullptr, 1, 2, info.get()); });
    RequireInvalidArgument([&] { _ZN3rtc10SentPacketC1EllRKNS_10PacketInfoE_nid_postfix(packet.get(), 1, 2, nullptr); });
}

void TestGuardedDefault() {
    GuardedPage guard;
    guard.SetInaccessible();
    RequireInvalidArgument([&] { _ZN3rtc10SentPacketC1Ell_nid_postfix(guard.As<WebRtcSentPacket>(), 1, 2); });
}

void TestGuardedCopy() {
    GuardedPage guard;
    guard.SetInaccessible();
    MappedObject<WebRtcSentPacket> packet;
    *packet = WebRtcSentPacket{};
    MappedObject<WebRtcPacketInfo> info;
    *info = WebRtcPacketInfo{};
    RequireInvalidArgument([&] { _ZN3rtc10SentPacketC1EllRKNS_10PacketInfoE_nid_postfix(guard.As<WebRtcSentPacket>(), 1, 2, info.get()); });
    RequireInvalidArgument([&] { _ZN3rtc10SentPacketC1EllRKNS_10PacketInfoE_nid_postfix(packet.get(), 1, 2, guard.As<const WebRtcPacketInfo>()); });
}

std::uintptr_t g_expectedHostWriteAddress = 0;
std::size_t g_expectedHostWriteSize = 0;
std::size_t g_expectedHostWriteHits = 0;

void ClobberErrnoHostWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (address == g_expectedHostWriteAddress && bytes == g_expectedHostWriteSize)
        ++g_expectedHostWriteHits;
    errno = EIO;
}

struct ScopedHostWriteHook {
    ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&ClobberErrnoHostWriteHook);
    }
    ~ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    }
};

void TestHostWriteDefault() {
    GuardedPage readOnly;
    std::memset(readOnly.base, 0xA5, sizeof(WebRtcSentPacket));
    readOnly.SetReadOnly();

    const ScopedHostWriteHook hook;
    g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(readOnly.base);
    g_expectedHostWriteSize = sizeof(WebRtcSentPacket);
    g_expectedHostWriteHits = 0;
    errno = 71;
    RequireInvalidArgument([&] { _ZN3rtc10SentPacketC1Ell_nid_postfix(readOnly.As<WebRtcSentPacket>(), 1, 2); });
    Require(g_expectedHostWriteHits == 1 && errno == 71);
}

void TestHostWriteCopy() {
    GuardedPage readOnly;
    std::memset(readOnly.base, 0xA5, sizeof(WebRtcSentPacket));
    readOnly.SetReadOnly();
    MappedObject<WebRtcPacketInfo> info;
    *info = WebRtcPacketInfo{};

    const ScopedHostWriteHook hook;
    g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(readOnly.base);
    g_expectedHostWriteSize = sizeof(WebRtcSentPacket);
    g_expectedHostWriteHits = 0;
    errno = 71;
    RequireInvalidArgument([&] { _ZN3rtc10SentPacketC1EllRKNS_10PacketInfoE_nid_postfix(readOnly.As<WebRtcSentPacket>(), 1, 2, info.get()); });
    Require(g_expectedHostWriteHits == 1 && errno == 71);
}

}

int main(int argc, char** argv) {
    Require(argc == 2);
    if (std::strcmp(argv[1], "default") == 0) {
        TestDefault();
        TestGuardedDefault();
        TestHostWriteDefault();
    } else {
        Require(std::strcmp(argv[1], "copy") == 0);
        TestCopy();
        TestGuardedCopy();
        TestHostWriteCopy();
    }
    return 0;
}
