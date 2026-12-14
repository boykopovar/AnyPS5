#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/include/Api.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>
#include <string_view>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "libwebrtc rtc::ReceivedPacket check failed at line %u\n", location.line());
    std::abort();
}

template<typename TAction> void RequireFault(TAction action, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const std::runtime_error& error) {
        Require(std::string_view(error.what()).find("faults on") != std::string_view::npos, location);
        return;
    }
    Require(false, location);
}

struct GuardedPages {
    unsigned char* base = nullptr;
    std::size_t pageSize = 4096;

    GuardedPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize ? static_cast<std::size_t>(info.dwPageSize) : 4096;
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 3, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr);
        std::memset(base + pageSize, 0x5A, pageSize);
        DWORD oldProtect = 0;
        Require(VirtualProtect(base + pageSize, pageSize, PAGE_READONLY, &oldProtect) != 0);
        Require(VirtualProtect(base + pageSize * 2, pageSize, PAGE_NOACCESS, &oldProtect) != 0);
#else
        const long size = sysconf(_SC_PAGESIZE);
        pageSize = size > 0 ? static_cast<std::size_t>(size) : 4096;
        void* mapped = mmap(nullptr, pageSize * 3, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED);
        base = static_cast<unsigned char*>(mapped);
        std::memset(base + pageSize, 0x5A, pageSize);
        Require(mprotect(base + pageSize, pageSize, PROT_READ) == 0);
        Require(mprotect(base + pageSize * 2, pageSize, PROT_NONE) == 0);
#endif
    }

    ~GuardedPages() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize * 3);
#endif
    }

    unsigned char* ReadOnly() const { return base + pageSize; }
    unsigned char* Guard() const { return base + pageSize * 2; }
};

constexpr std::int32_t EcnNotEct = 0;
constexpr std::int32_t EcnCe = 3;
constexpr std::int32_t NotDecrypted = 0;
constexpr std::int32_t SrtpEncrypted = 2;

void Construct(WebRtcReceivedPacket* packet, const std::uint8_t* data, std::size_t size, const WebRtcSocketAddress* address, WebRtcOptionalInt64 arrival, std::int32_t ecn, std::int32_t decryption) {
    _ZN3rtc14ReceivedPacketC1ENS_9ArrayViewIKhLln4711EEERKNS_13SocketAddressENSt8__sce_v28optionalIN6webrtc9TimestampEEENS9_10EcnMarkingENS0_14DecryptionInfoE_nid_postfix(
        packet, WebRtcByteView {data, size}, address, arrival, ecn, decryption);
}

WebRtcReceivedPacket Filled() {
    WebRtcReceivedPacket packet;
    std::memset(&packet, 0xA5, sizeof(packet));
    return packet;
}

void TestStoresEveryField() {
    const std::array<std::uint8_t, 1200> payload{};
    WebRtcSocketAddress address{};
    address.port = 5004;
    WebRtcReceivedPacket packet = Filled();
    Construct(&packet, payload.data(), payload.size(), &address, WebRtcOptionalInt64 {123456789, true}, EcnCe, SrtpEncrypted);
    Require(packet.payload.data == payload.data() && packet.payload.size == payload.size());
    Require(packet.arrivalTimeUs.engaged && packet.arrivalTimeUs.value == 123456789);
    Require(packet.sourceAddress == &address && packet.sourceAddress->port == 5004);
    Require(packet.ecn == EcnCe && packet.decryptionInfo == SrtpEncrypted);

    packet = Filled();
    Construct(&packet, nullptr, 0, &address, WebRtcOptionalInt64 {0, false}, EcnNotEct, NotDecrypted);
    Require(packet.payload.data == nullptr && packet.payload.size == 0 && !packet.arrivalTimeUs.engaged);
    Require(packet.sourceAddress == &address && packet.ecn == EcnNotEct && packet.decryptionInfo == NotDecrypted);

    packet = Filled();
    Construct(&packet, payload.data() + 8, 3, &address, WebRtcOptionalInt64 {-1, true}, 1, 1);
    Require(packet.payload.data == payload.data() + 8 && packet.payload.size == 3 && packet.arrivalTimeUs.engaged && packet.arrivalTimeUs.value == -1);
    Require(packet.ecn == 1 && packet.decryptionInfo == 1);
}

void TestPayloadAndAddressAreNotRead() {
    GuardedPages pages;
    const auto* hiddenPayload = pages.Guard();
    const auto* hiddenAddress = reinterpret_cast<const WebRtcSocketAddress*>(pages.Guard() + 64);
    WebRtcReceivedPacket packet = Filled();
    Construct(&packet, hiddenPayload, 4096, hiddenAddress, WebRtcOptionalInt64 {7, true}, 2, 0);
    Require(packet.payload.data == hiddenPayload && packet.payload.size == 4096 && packet.sourceAddress == hiddenAddress);
    Require(packet.arrivalTimeUs.value == 7 && packet.ecn == 2);
}

using GuestConstructor = void (APS5_VABI*)(void* packet, const std::uint8_t* data, std::size_t size, const void* address,
                                           std::int64_t arrivalValue, std::uint64_t arrivalEngagedWord, std::int32_t ecn, std::int32_t decryption);

void TestGuestRegisterLayout() {
    const auto construct = reinterpret_cast<GuestConstructor>(
        &_ZN3rtc14ReceivedPacketC1ENS_9ArrayViewIKhLln4711EEERKNS_13SocketAddressENSt8__sce_v28optionalIN6webrtc9TimestampEEENS9_10EcnMarkingENS0_14DecryptionInfoE_nid_postfix);
    const std::array<std::uint8_t, 16> payload{};
    WebRtcSocketAddress address{};
    WebRtcReceivedPacket packet = Filled();
    construct(&packet, payload.data(), payload.size(), &address, 987654321, 0xDEADBEEFCAFE0001ull, EcnCe, SrtpEncrypted);
    Require(packet.payload.data == payload.data() && packet.payload.size == 16 && packet.sourceAddress == &address);
    Require(packet.arrivalTimeUs.value == 987654321 && packet.arrivalTimeUs.engaged);
    Require(packet.ecn == EcnCe && packet.decryptionInfo == SrtpEncrypted);
    packet = Filled();
    construct(&packet, payload.data(), 1, &address, 42, 0xDEADBEEFCAFE0000ull, EcnNotEct, NotDecrypted);
    Require(!packet.arrivalTimeUs.engaged && packet.arrivalTimeUs.value == 42 && packet.payload.size == 1);
}

std::array<std::uint8_t, sizeof(WebRtcReceivedPacket)> seen{};
int invocations = 0;

void APS5_VABI ReadPacket(WebRtcAnyInvocableState*, WebRtcAsyncPacketSocket*, const void* packet) {
    std::memcpy(seen.data(), packet, seen.size());
    ++invocations;
}

void TestDeliveredThroughNotifyPacketReceived() {
    const std::array<std::uint8_t, 4> payload {1, 2, 3, 4};
    WebRtcSocketAddress address{};
    address.port = 3478;
    WebRtcReceivedPacket packet = Filled();
    Construct(&packet, payload.data(), payload.size(), &address, WebRtcOptionalInt64 {5000, true}, EcnNotEct, SrtpEncrypted);
    auto* socket = new WebRtcAsyncPacketSocket{};
    socket->receivedPacketCallback.invoker = reinterpret_cast<decltype(socket->receivedPacketCallback.invoker)>(&ReadPacket);
    _ZN3rtc17AsyncPacketSocket20NotifyPacketReceivedERKNS_14ReceivedPacketE_nid_postfix(socket, &packet);
    delete socket;
    WebRtcReceivedPacket received;
    std::memcpy(&received, seen.data(), sizeof(received));
    Require(invocations == 1 && received.payload.data == payload.data() && received.payload.size == 4 && received.payload.data[3] == 4);
    Require(received.sourceAddress->port == 3478 && received.arrivalTimeUs.engaged && received.arrivalTimeUs.value == 5000);
    Require(received.decryptionInfo == SrtpEncrypted);
}

void TestUnwritablePacketFaults() {
    GuardedPages pages;
    const std::array<std::uint8_t, 4> payload{};
    WebRtcSocketAddress address{};
    RequireFault([&] { Construct(nullptr, payload.data(), payload.size(), &address, WebRtcOptionalInt64 {1, true}, 0, 0); });
    RequireFault([&] { Construct(reinterpret_cast<WebRtcReceivedPacket*>(pages.ReadOnly()), payload.data(), payload.size(), &address, WebRtcOptionalInt64 {1, true}, 0, 0); });
    RequireFault([&] { Construct(reinterpret_cast<WebRtcReceivedPacket*>(pages.Guard()), payload.data(), payload.size(), &address, WebRtcOptionalInt64 {1, true}, 0, 0); });
    RequireFault([&] { Construct(reinterpret_cast<WebRtcReceivedPacket*>(pages.ReadOnly() - 24), payload.data(), payload.size(), &address, WebRtcOptionalInt64 {1, true}, 0, 0); });
    for (std::size_t offset = 0; offset < 32; ++offset)
        Require(pages.ReadOnly()[offset] == 0x5A);
}

}

int main() {
    TestStoresEveryField();
    TestPayloadAndAddressAreNotRead();
    TestGuestRegisterLayout();
    TestDeliveredThroughNotifyPacketReceived();
    TestUnwritablePacketFaults();
    return 0;
}
