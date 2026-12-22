#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "libwebrtc PacketOptions check failed at line %u\n", location.line());
    std::abort();
}

template<typename TAction> void RequireInvalidArgument(TAction action, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    Require(false, location);
}

std::array<unsigned char, sizeof(WebRtcPacketOptions)> Bytes(const WebRtcPacketOptions& options) {
    std::array<unsigned char, sizeof(WebRtcPacketOptions)> bytes {};
    std::memcpy(bytes.data(), &options, bytes.size());
    return bytes;
}

WebRtcPacketOptions Filled(unsigned char byte) {
    WebRtcPacketOptions options;
    std::memset(&options, byte, sizeof(options));
    return options;
}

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
    MappedObject<WebRtcPacketOptions> options;
    for (const unsigned char fill : {0x00, 0xA5}) {
        *options = Filled(fill);
        _ZN6webrtc13PacketOptionsC1Ev_nid_postfix(options.get());
        const auto bytes = Bytes(*options);
        const std::array<unsigned char, 14> expected {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00};
        Require(std::memcmp(bytes.data(), expected.data(), expected.size()) == 0);
        Require(options->packetId == -1);
        Require(options->isMedia);
        Require(!options->includedInFeedback && !options->includedInAllocation && !options->sendAsEct1);
        Require(!options->batchable && !options->lastPacketInBatch);
    }
}

void TestCopy() {
    MappedObject<WebRtcPacketOptions> source;
    MappedObject<WebRtcPacketOptions> copy;
    for (unsigned bits = 0; bits < 64; ++bits) {
        *source = Filled(0x00);
        source->packetId = bits % 2 == 0 ? std::int64_t {0x1234} : std::int64_t {-0x123456789A};
        source->isMedia = (bits & 1) != 0;
        source->includedInFeedback = (bits & 2) != 0;
        source->includedInAllocation = (bits & 4) != 0;
        source->sendAsEct1 = (bits & 8) != 0;
        source->batchable = (bits & 16) != 0;
        source->lastPacketInBatch = (bits & 32) != 0;
        *copy = Filled(0x5A);
        _ZN6webrtc13PacketOptionsC1ERKS0__nid_postfix(copy.get(), source.get());
        const auto sourceBytes = Bytes(*source);
        const auto copyBytes = Bytes(*copy);
        Require(std::memcmp(copyBytes.data(), sourceBytes.data(), 14) == 0);
        Require(copy->packetId == source->packetId);
        Require(copy->isMedia == ((bits & 1) != 0));
        Require(copy->includedInFeedback == ((bits & 2) != 0));
        Require(copy->includedInAllocation == ((bits & 4) != 0));
        Require(copy->sendAsEct1 == ((bits & 8) != 0));
        Require(copy->batchable == ((bits & 16) != 0));
        Require(copy->lastPacketInBatch == ((bits & 32) != 0));
    }
}

void TestCopyOfDefault() {
    MappedObject<WebRtcPacketOptions> source;
    *source = Filled(0x00);
    _ZN6webrtc13PacketOptionsC1Ev_nid_postfix(source.get());
    MappedObject<WebRtcPacketOptions> copy;
    *copy = Filled(0xC3);
    _ZN6webrtc13PacketOptionsC1ERKS0__nid_postfix(copy.get(), source.get());
    Require(copy->packetId == -1 && copy->isMedia);
    Require(!copy->includedInFeedback && !copy->includedInAllocation && !copy->sendAsEct1);
    Require(!copy->batchable && !copy->lastPacketInBatch);
}

void TestSelfCopy() {
    MappedObject<WebRtcPacketOptions> options;
    *options = Filled(0x00);
    options->packetId = 0x7FFF;
    options->isMedia = false;
    options->includedInFeedback = true;
    options->sendAsEct1 = true;
    options->lastPacketInBatch = true;
    const auto expected = Bytes(*options);
    _ZN6webrtc13PacketOptionsC1ERKS0__nid_postfix(options.get(), options.get());
    Require(Bytes(*options) == expected);
}

void TestNullArgumentsThrow() {
    MappedObject<WebRtcPacketOptions> options;
    *options = Filled(0x00);
    options->packetId = 7;
    options->batchable = true;
    const auto expected = Bytes(*options);
    RequireInvalidArgument([] { _ZN6webrtc13PacketOptionsC1Ev_nid_postfix(nullptr); });
    RequireInvalidArgument([&] { _ZN6webrtc13PacketOptionsC1ERKS0__nid_postfix(nullptr, options.get()); });
    RequireInvalidArgument([&] { _ZN6webrtc13PacketOptionsC1ERKS0__nid_postfix(options.get(), nullptr); });
    Require(Bytes(*options) == expected);
}

void TestGuardedArgumentsThrow() {
    GuardedPage guard;
    guard.SetInaccessible();
    MappedObject<WebRtcPacketOptions> options;
    *options = Filled(0x00);
    options->packetId = 7;
    options->batchable = true;
    const auto expected = Bytes(*options);
    RequireInvalidArgument([&] { _ZN6webrtc13PacketOptionsC1Ev_nid_postfix(guard.As<WebRtcPacketOptions>()); });
    RequireInvalidArgument([&] { _ZN6webrtc13PacketOptionsC1ERKS0__nid_postfix(guard.As<WebRtcPacketOptions>(), options.get()); });
    RequireInvalidArgument([&] { _ZN6webrtc13PacketOptionsC1ERKS0__nid_postfix(options.get(), guard.As<const WebRtcPacketOptions>()); });
    Require(Bytes(*options) == expected);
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

void TestHostWriteGuards() {
    GuardedPage readOnly;
    *readOnly.As<WebRtcPacketOptions>() = Filled(0x00);
    readOnly.SetReadOnly();
    MappedObject<WebRtcPacketOptions> source;
    *source = Filled(0x00);
    source->packetId = 11;

    const ScopedHostWriteHook hook;
    g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(readOnly.base);
    g_expectedHostWriteSize = sizeof(WebRtcPacketOptions);

    g_expectedHostWriteHits = 0;
    errno = 71;
    RequireInvalidArgument([&] { _ZN6webrtc13PacketOptionsC1Ev_nid_postfix(readOnly.As<WebRtcPacketOptions>()); });
    Require(g_expectedHostWriteHits == 1 && errno == 71);

    g_expectedHostWriteHits = 0;
    errno = 71;
    RequireInvalidArgument([&] { _ZN6webrtc13PacketOptionsC1ERKS0__nid_postfix(readOnly.As<WebRtcPacketOptions>(), source.get()); });
    Require(g_expectedHostWriteHits == 1 && errno == 71);
}

}

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    if (std::strcmp(argv[1], "default") == 0) {
        TestDefault();
        return 0;
    }
    if (std::strcmp(argv[1], "copy") == 0) {
        TestCopy();
        TestCopyOfDefault();
        TestSelfCopy();
        return 0;
    }
    if (std::strcmp(argv[1], "null") == 0) {
        TestNullArgumentsThrow();
        TestGuardedArgumentsThrow();
        TestHostWriteGuards();
        return 0;
    }
    return 2;
}
