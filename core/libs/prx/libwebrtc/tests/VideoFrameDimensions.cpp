#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/include/General.hpp"

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>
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

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "libwebrtc VideoFrame dimensions check failed at line %u\n", location.line());
    std::abort();
}

template <typename TAction>
void RequireGuestFault(TAction action, const char* expected, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const GuestFaultError& error) {
        const char* message = error.what();
        Require(std::strstr(message, expected) != nullptr && std::strstr(message, "faults on") != nullptr, location);
        return;
    }
    Require(false, location);
}

class NoAccessPage {
public:
    NoAccessPage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize;
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 2, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        Require(base != nullptr);
        DWORD previous = 0;
        Require(VirtualProtect(base + pageSize, pageSize, PAGE_NOACCESS, &previous) != 0);
#else
        pageSize = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        void* mapped = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED);
        base = static_cast<unsigned char*>(mapped);
        Require(mprotect(base + pageSize, pageSize, PROT_NONE) == 0);
#endif
    }

    ~NoAccessPage() {
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize * 2);
#endif
    }

    NoAccessPage(const NoAccessPage&) = delete;
    NoAccessPage& operator=(const NoAccessPage&) = delete;

    unsigned char* Guard() const { return base + pageSize; }

private:
    unsigned char* base = nullptr;
    std::size_t pageSize = 0;
};

const void* expectedBuffer;
int widthCalls;
int heightCalls;

int APS5_VABI Width(const void* buffer) {
    Require(buffer == expectedBuffer);
    ++widthCalls;
    return 853;
}

int APS5_VABI Height(const void* buffer) {
    Require(buffer == expectedBuffer);
    ++heightCalls;
    return 479;
}

void TestDimensions(const void* buffer, int width, int height) {
    alignas(8) std::array<unsigned char, 256> storage;
    storage.fill(0xA5);
    std::memcpy(storage.data() + 8, &buffer, sizeof(buffer));
    const auto original = storage;
    const auto* frame = reinterpret_cast<const WebRtcVideoFrameDimensions*>(storage.data());
    Require(_ZNK6webrtc10VideoFrame5widthEv_nid_postfix(frame) == width);
    Require(_ZNK6webrtc10VideoFrame6heightEv_nid_postfix(frame) == height);
    Require(storage == original);
}

void TestFaults() {
    NoAccessPage page;
    unsigned char* const guard = page.Guard();
    errno = 71;
    RequireGuestFault([&] {
        _ZNK6webrtc10VideoFrame5widthEv_nid_postfix(reinterpret_cast<const WebRtcVideoFrameDimensions*>(guard));
    }, "width called");
    Require(errno == 71);
    errno = 71;
    RequireGuestFault([&] {
        _ZNK6webrtc10VideoFrame6heightEv_nid_postfix(reinterpret_cast<const WebRtcVideoFrameDimensions*>(guard));
    }, "height called");
    Require(errno == 71);
    WebRtcVideoFrameDimensions frame{};
    frame.buffer = guard;
    errno = 71;
    RequireGuestFault([&] { _ZNK6webrtc10VideoFrame5widthEv_nid_postfix(&frame); }, "width called");
    Require(errno == 71);
    errno = 71;
    RequireGuestFault([&] { _ZNK6webrtc10VideoFrame6heightEv_nid_postfix(&frame); }, "height called");
    Require(errno == 71);
    const void* widthVtable = guard - 5 * sizeof(void*);
    frame.buffer = &widthVtable;
    errno = 71;
    RequireGuestFault([&] { _ZNK6webrtc10VideoFrame5widthEv_nid_postfix(&frame); }, "width called");
    Require(errno == 71);
    const void* heightVtable = guard - 6 * sizeof(void*);
    frame.buffer = &heightVtable;
    errno = 71;
    RequireGuestFault([&] { _ZNK6webrtc10VideoFrame6heightEv_nid_postfix(&frame); }, "height called");
    Require(errno == 71);
}

}

int main() {
    TestDimensions(nullptr, 0, 0);
    const void* vtable[] = {nullptr, nullptr, nullptr, nullptr, nullptr,
        reinterpret_cast<const void*>(&Width), reinterpret_cast<const void*>(&Height)};
    const void* const* buffer = vtable;
    expectedBuffer = &buffer;
    TestDimensions(&buffer, 853, 479);
    Require(widthCalls == 1 && heightCalls == 1);
    Require(buffer == vtable);
    bool widthThrew = false;
    bool heightThrew = false;
    try {
        _ZNK6webrtc10VideoFrame5widthEv_nid_postfix(nullptr);
    } catch (const std::invalid_argument&) {
        widthThrew = true;
    }
    try {
        _ZNK6webrtc10VideoFrame6heightEv_nid_postfix(nullptr);
    } catch (const std::invalid_argument&) {
        heightThrew = true;
    }
    Require(widthThrew && heightThrew);
    TestFaults();
    return 0;
}
