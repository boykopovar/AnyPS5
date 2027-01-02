#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/include/General.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <source_location>
#include <stdexcept>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "VideoEncoder InitEncode check failed at line %u\n", location.line());
    std::abort();
}

using Vtable = std::array<void (APS5_VABI *)(), 5>;

struct FakeEncoder {
    const void* vtable;
    WebRtcVideoEncoder* receiver{};
    const WebRtcVideoCodec* codec{};
    bool lossNotification{true};
    int cores{};
    std::uint64_t payload{};
    bool threadLimitEngaged{true};
    int calls{};
    int result{};
};

int APS5_VABI Record(WebRtcVideoEncoder* encoder, const WebRtcVideoCodec* codec, const void* settings) {
    auto& fake = *reinterpret_cast<FakeEncoder*>(encoder);
    const auto* bytes = static_cast<const unsigned char*>(settings);
    fake.receiver = encoder;
    fake.codec = codec;
    std::memcpy(&fake.lossNotification, bytes, 1);
    std::memcpy(&fake.cores, bytes + 4, 4);
    std::memcpy(&fake.payload, bytes + 8, 8);
    std::memcpy(&fake.threadLimitEngaged, bytes + 20, 1);
    ++fake.calls;
    return fake.result;
}

int APS5_VABI WrongSlot(WebRtcVideoEncoder*, const WebRtcVideoCodec*, const void*) {
    Require(false);
    return 0;
}

template <typename TCallback>
void SetCallback(Vtable& vtable, std::size_t slot, TCallback callback) {
    static_assert(sizeof(callback) == sizeof(vtable[slot]));
    std::memcpy(&vtable[slot], &callback, sizeof(callback));
}

void TestCase(int cores, std::size_t payload, int result, bool nullCodec) {
    Vtable vtable{};
    SetCallback(vtable, 3, WrongSlot);
    SetCallback(vtable, 4, Record);
    FakeEncoder fake{vtable.data()};
    fake.result = result;
    auto* encoder = reinterpret_cast<WebRtcVideoEncoder*>(&fake);
    const std::array<unsigned char, 17> codecBytes{};
    const auto* codec = nullCodec ? nullptr : reinterpret_cast<const WebRtcVideoCodec*>(codecBytes.data());
    Require(_ZN6webrtc12VideoEncoder10InitEncodeEPKNS_10VideoCodecEim_nid_postfix(encoder, codec, cores, payload) == result);
    Require(fake.calls == 1);
    Require(fake.receiver == encoder && fake.codec == codec);
    Require(!fake.lossNotification);
    Require(fake.cores == cores && fake.payload == payload);
    Require(!fake.threadLimitEngaged);
}

void ExpectThrow(WebRtcVideoEncoder* encoder) {
    try {
        _ZN6webrtc12VideoEncoder10InitEncodeEPKNS_10VideoCodecEim_nid_postfix(encoder, nullptr, 0, 0);
        Require(false);
    } catch (const std::invalid_argument&) {
    }
}

template <typename TAction>
void RequireFault(TAction action, const char* message, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const GuestFaultError& error) {
        Require(std::strstr(error.what(), message) != nullptr && std::strstr(error.what(), "faults on") != nullptr, location);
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
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr);
        std::memset(base, 0x5a, pageSize * 2);
        DWORD oldProtect = 0;
        Require(VirtualProtect(base, pageSize, PAGE_READONLY, &oldProtect) != 0);
        Require(VirtualProtect(base + pageSize, pageSize, PAGE_NOACCESS, &oldProtect) != 0);
#else
        const long size = sysconf(_SC_PAGESIZE);
        pageSize = size > 0 ? static_cast<std::size_t>(size) : 4096;
        void* mapped = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED);
        base = static_cast<unsigned char*>(mapped);
        std::memset(base, 0x5a, pageSize * 2);
        Require(mprotect(base, pageSize, PROT_READ) == 0);
        Require(mprotect(base + pageSize, pageSize, PROT_NONE) == 0);
#endif
    }

    ~GuardedPages() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize * 2);
#endif
    }

    unsigned char* Guard() const { return base + pageSize; }
};

void TestGuardedPointers() {
    GuardedPages pages;
    errno = 71;
    RequireFault([&] {
        _ZN6webrtc12VideoEncoder10InitEncodeEPKNS_10VideoCodecEim_nid_postfix(reinterpret_cast<WebRtcVideoEncoder*>(0x10), nullptr, 0, 0);
    }, "libwebrtc: unreadable VideoEncoder");
    Require(errno == 71);
    errno = 71;
    RequireFault([&] {
        _ZN6webrtc12VideoEncoder10InitEncodeEPKNS_10VideoCodecEim_nid_postfix(reinterpret_cast<WebRtcVideoEncoder*>(pages.Guard()), nullptr, 0, 0);
    }, "libwebrtc: unreadable VideoEncoder");
    Require(errno == 71);

    FakeEncoder unreadableVtable{reinterpret_cast<const void*>(0x10)};
    errno = 71;
    RequireFault([&] {
        _ZN6webrtc12VideoEncoder10InitEncodeEPKNS_10VideoCodecEim_nid_postfix(reinterpret_cast<WebRtcVideoEncoder*>(&unreadableVtable), nullptr, 0, 0);
    }, "libwebrtc: unreadable VideoEncoder vtable");
    Require(errno == 71 && unreadableVtable.calls == 0);

    FakeEncoder guardVtable{pages.Guard()};
    errno = 71;
    RequireFault([&] {
        _ZN6webrtc12VideoEncoder10InitEncodeEPKNS_10VideoCodecEim_nid_postfix(reinterpret_cast<WebRtcVideoEncoder*>(&guardVtable), nullptr, 0, 0);
    }, "libwebrtc: unreadable VideoEncoder vtable");
    Require(errno == 71 && guardVtable.calls == 0);

    FakeEncoder crossingVtable{pages.Guard() - 4 - 4 * sizeof(void*)};
    errno = 71;
    RequireFault([&] {
        _ZN6webrtc12VideoEncoder10InitEncodeEPKNS_10VideoCodecEim_nid_postfix(reinterpret_cast<WebRtcVideoEncoder*>(&crossingVtable), nullptr, 0, 0);
    }, "libwebrtc: unreadable VideoEncoder vtable");
    Require(errno == 71 && crossingVtable.calls == 0);
}

}

int main() {
    for (int cores : {0, -1, -37, 1, 8, std::numeric_limits<int>::min(), std::numeric_limits<int>::max()}) {
        for (std::size_t payload : {std::size_t{0}, std::size_t{1200}, std::size_t{0x100000001}, std::numeric_limits<std::size_t>::max()}) {
            TestCase(cores, payload, 0x3579, false);
            TestCase(cores, payload, -2345, true);
        }
    }
    ExpectThrow(nullptr);
    FakeEncoder fake{};
    ExpectThrow(reinterpret_cast<WebRtcVideoEncoder*>(&fake));
    Vtable vtable{};
    fake.vtable = vtable.data();
    ExpectThrow(reinterpret_cast<WebRtcVideoEncoder*>(&fake));
    TestGuardedPointers();
    return 0;
}
