#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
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
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

void* lastFreed = nullptr;
int frees = 0;

void* APS5_VABI TestAllocate(std::size_t size) { return std::malloc(size); }
void APS5_VABI TestFree(void* pointer) { lastFreed = pointer; ++frees; std::free(pointer); }
void* APS5_VABI TestCalloc(std::size_t count, std::size_t size) { return std::calloc(count, size); }
void* APS5_VABI TestReallocate(void* pointer, std::size_t size) { return std::realloc(pointer, size); }
void* APS5_VABI TestAlign(std::size_t, std::size_t size) { return std::malloc(size); }
void* APS5_VABI TestRealign(void* pointer, std::size_t size, std::size_t) { return std::realloc(pointer, size); }
int APS5_VABI TestPosixAlign(void** pointer, std::size_t, std::size_t size) {
    *pointer = std::malloc(size);
    return *pointer ? 0 : 12;
}

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "libwebrtc RtpExtension check failed at line %u\n", location.line());
    std::abort();
}

WebRtcRtpExtension Extension(std::int32_t id) {
    WebRtcRtpExtension extension;
    std::memset(&extension, 0, sizeof(extension));
    extension.id = id;
    extension.encrypt = true;
    return extension;
}

void TestInlineUri() {
    WebRtcRtpExtension extension = Extension(3);
    std::memcpy(extension.uri.buffer, "urn:3gpp:video", 15);
    extension.uri.size = 14;
    extension.uri.capacity = 15;
    const int before = frees;
    _ZN6webrtc12RtpExtensionD1Ev_nid_postfix(&extension);
    Require(frees == before);
    Require(std::strcmp(extension.uri.buffer, "urn:3gpp:video") == 0 && extension.id == 3);
}

void TestHeapUri() {
    const char text[] = "http://www.webrtc.org/experiments/rtp-hdrext/abs-send-time";
    WebRtcRtpExtension extension = Extension(1);
    extension.uri.pointer = static_cast<char*>(_Znwm_nid_postfix(64));
    std::memcpy(extension.uri.pointer, text, sizeof(text));
    extension.uri.size = sizeof(text) - 1;
    extension.uri.capacity = 63;
    void* storage = extension.uri.pointer;
    const int before = frees;
    _ZN6webrtc12RtpExtensionD1Ev_nid_postfix(&extension);
    Require(frees == before + 1 && lastFreed == storage);
}

void TestLargeHeapUri() {
    constexpr std::size_t bytes = 0x1000;
    auto* raw = static_cast<unsigned char*>(_Znwm_nid_postfix(bytes + 0x27));
    const auto aligned = (reinterpret_cast<std::uintptr_t>(raw) + 0x27) & ~std::uintptr_t {0x1f};
    reinterpret_cast<void**>(aligned)[-1] = raw;
    WebRtcRtpExtension extension = Extension(2);
    extension.uri.pointer = reinterpret_cast<char*>(aligned);
    std::memset(extension.uri.pointer, 'a', bytes - 1);
    extension.uri.pointer[bytes - 1] = '\0';
    extension.uri.size = bytes - 1;
    extension.uri.capacity = bytes - 1;
    const int before = frees;
    _ZN6webrtc12RtpExtensionD1Ev_nid_postfix(&extension);
    Require(frees == before + 1 && lastFreed == raw);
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
        DWORD oldProtect = 0;
        Require(VirtualProtect(base + pageSize, pageSize, PAGE_READONLY, &oldProtect) != 0);
        Require(VirtualProtect(base + pageSize * 2, pageSize, PAGE_NOACCESS, &oldProtect) != 0);
#else
        const long size = sysconf(_SC_PAGESIZE);
        pageSize = size > 0 ? static_cast<std::size_t>(size) : 4096;
        void* mapped = mmap(nullptr, pageSize * 3, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED);
        base = static_cast<unsigned char*>(mapped);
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

    void WriteReadOnly(std::size_t offset, const void* data, std::size_t size) const {
#ifdef _WIN32
        DWORD oldProtect = 0;
        Require(VirtualProtect(ReadOnly(), pageSize, PAGE_READWRITE, &oldProtect) != 0);
        std::memcpy(ReadOnly() + offset, data, size);
        Require(VirtualProtect(ReadOnly(), pageSize, PAGE_READONLY, &oldProtect) != 0);
#else
        Require(mprotect(ReadOnly(), pageSize, PROT_READ | PROT_WRITE) == 0);
        std::memcpy(ReadOnly() + offset, data, size);
        Require(mprotect(ReadOnly(), pageSize, PROT_READ) == 0);
#endif
    }

    unsigned char* ReadOnly() const { return base + pageSize; }
    unsigned char* Guard() const { return base + pageSize * 2; }
};

void TestGuardedDestructor() {
    WebRtcRtpExtension extension = Extension(3);
    std::memcpy(extension.uri.buffer, "urn:3gpp:video", 15);
    extension.uri.size = 14;
    extension.uri.capacity = 15;
    GuardedPages pages;
    pages.WriteReadOnly(0, &extension, sizeof(extension));
    auto* readOnly = reinterpret_cast<WebRtcRtpExtension*>(pages.ReadOnly());
    errno = 71;
    const int before = frees;
    RequireFault([&] { _ZN6webrtc12RtpExtensionD1Ev_nid_postfix(reinterpret_cast<WebRtcRtpExtension*>(pages.Guard())); });
    Require(errno == 71);
    RequireFault([&] { _ZN6webrtc12RtpExtensionD1Ev_nid_postfix(reinterpret_cast<WebRtcRtpExtension*>(pages.Guard() - (sizeof(WebRtcRtpExtension) - 8))); });
    Require(errno == 71);
    _ZN6webrtc12RtpExtensionD1Ev_nid_postfix(readOnly);
    Require(frees == before && errno == 71);
    Require(std::memcmp(readOnly, &extension, sizeof(extension)) == 0);
}

void Construct(WebRtcRtpExtension* extension, std::string_view uri, std::int32_t id) {
    _ZN6webrtc12RtpExtensionC1ENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEEi_nid_postfix(extension, uri.data(), uri.size(), id);
}

void RequireConstructed(std::string_view uri, std::int32_t id, std::size_t capacity, std::source_location location = std::source_location::current()) {
    WebRtcRtpExtension extension;
    std::memset(&extension, 0xA5, sizeof(extension));
    Construct(&extension, uri, id);
    Require(extension.uri.size == uri.size() && extension.uri.capacity == capacity && extension.id == id && !extension.encrypt, location);
    const char* data = WebRtcGuestStringData(extension.uri);
    Require(std::string_view(data, uri.size()) == uri && data[uri.size()] == '\0', location);
    void* expectedFree = capacity + 1 >= 0x1000 ? static_cast<void**>(static_cast<void*>(extension.uri.pointer))[-1] : static_cast<void*>(extension.uri.pointer);
    const int before = frees;
    _ZN6webrtc12RtpExtensionD1Ev_nid_postfix(&extension);
    Require(frees == before + (capacity > 15 ? 1 : 0), location);
    if (capacity > 15)
        Require(lastFreed == expectedFree, location);
}

void TestStringViewConstructor() {
    RequireConstructed("urn:ietf:params:rtp-hdrext:toffset", 2, 47);
    RequireConstructed("urn:3gpp:video", 14, 15);
    RequireConstructed("fifteen-chars-x", 1, 15);
    RequireConstructed("sixteen-chars-xy", -3, 31);
    RequireConstructed(std::string_view("a\0b", 3), 255, 15);
    RequireConstructed({}, 0, 15);
    const std::string large(4095, 'u');
    RequireConstructed(large, 7, 4095);
    const std::string larger(5000, 'v');
    RequireConstructed(larger, 8, 5007);

    GuardedPages pages;
    WebRtcRtpExtension extension;
    std::memset(&extension, 0xA5, sizeof(extension));
    const int before = frees;
    RequireFault([&] { _ZN6webrtc12RtpExtensionC1ENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEEi_nid_postfix(&extension, reinterpret_cast<const char*>(pages.Guard()) - 20, 40, 1); });
    RequireFault([&] { _ZN6webrtc12RtpExtensionC1ENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEEi_nid_postfix(&extension, nullptr, 1, 1); });
    Require(frees == before + 1 && extension.id == static_cast<std::int32_t>(0xA5A5A5A5u));
    RequireFault([&] { Construct(reinterpret_cast<WebRtcRtpExtension*>(pages.ReadOnly()), "urn:x", 1); });
    RequireFault([&] { Construct(nullptr, "urn:x", 1); });
}

void TestNullExtensionThrows() {
    try {
        _ZN6webrtc12RtpExtensionD1Ev_nid_postfix(nullptr);
    } catch (const std::invalid_argument&) {
        return;
    }
    Require(false);
}

}

int main() {
    const std::array<void*, 10> api {
        reinterpret_cast<void*>(&TestAllocate), reinterpret_cast<void*>(&TestFree),
        reinterpret_cast<void*>(&TestCalloc), reinterpret_cast<void*>(&TestReallocate),
        reinterpret_cast<void*>(&TestAlign), reinterpret_cast<void*>(&TestRealign),
        reinterpret_cast<void*>(&TestPosixAlign), nullptr, nullptr, nullptr};
    ApplicationHeapRegister_nid_no_patch(api.data());
    TestInlineUri();
    TestHeapUri();
    TestLargeHeapUri();
    TestGuardedDestructor();
    TestNullExtensionThrows();
    TestStringViewConstructor();
    return 0;
}
