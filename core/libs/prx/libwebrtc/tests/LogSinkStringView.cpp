#include "prx/libwebrtc/libwebrtc.hpp"

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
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
    std::fprintf(stderr, "libwebrtc LogSink::OnLogMessage(string_view, severity) check failed at line %u\n", location.line());
    std::abort();
}

struct Received {
    WebRtcLogSink* sink = nullptr;
    const char* data = nullptr;
    std::size_t size = 0;
    int calls = 0;
};

Received received;

void APS5_VABI Unexpected() { std::abort(); }

void APS5_VABI StringViewOverload(WebRtcLogSink* sink, const char* data, std::size_t size) {
    received.sink = sink;
    received.data = data;
    received.size = size;
    ++received.calls;
}

std::array<const void*, 9> Vtable() {
    std::array<const void*, 9> slots{};
    slots.fill(reinterpret_cast<const void*>(&Unexpected));
    slots[7] = reinterpret_cast<const void*>(&StringViewOverload);
    return slots;
}

void Forward(WebRtcLogSink* sink, WebRtcStringView message, std::int32_t severity) {
    _ZN3rtc7LogSink12OnLogMessageENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEENS_15LoggingSeverityE_nid_postfix(sink, message, severity);
}

class NoAccessPage {
public:
    NoAccessPage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        _size = info.dwPageSize != 0 ? info.dwPageSize : 4096u;
        _page = VirtualAlloc(nullptr, _size, MEM_COMMIT | MEM_RESERVE, PAGE_NOACCESS);
        Require(_page != nullptr);
#else
        const long pageSize = sysconf(_SC_PAGESIZE);
        _size = pageSize > 0 ? static_cast<std::size_t>(pageSize) : 4096u;
        _page = mmap(nullptr, _size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(_page != MAP_FAILED);
#endif
    }

    ~NoAccessPage() {
#ifdef _WIN32
        VirtualFree(_page, 0, MEM_RELEASE);
#else
        munmap(_page, _size);
#endif
    }

    NoAccessPage(const NoAccessPage&) = delete;
    NoAccessPage& operator=(const NoAccessPage&) = delete;

    void* Get() const { return _page; }

private:
    void* _page = nullptr;
    std::size_t _size = 0;
};

template<typename TCall>
bool ThrowsInvalid(TCall call) {
    try {
        call();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

}

int main() {
    const auto slots = Vtable();
    WebRtcLogSink sink{slots.data(), nullptr, WebRtcLsInfo};
    const char text[] = "message text";

    Forward(&sink, {text, 7}, WebRtcLsError);
    Require(received.calls == 1 && received.sink == &sink && received.data == text && received.size == 7);

    Forward(&sink, {text, 12}, WebRtcLsVerbose);
    Require(received.calls == 2 && received.data == text && received.size == 12);

    Forward(&sink, {nullptr, 0}, -5);
    Require(received.calls == 3 && received.data == nullptr && received.size == 0);

    Require(ThrowsInvalid([&] { Forward(nullptr, {text, 7}, WebRtcLsInfo); }));
    WebRtcLogSink noVtable{nullptr, nullptr, WebRtcLsInfo};
    Require(ThrowsInvalid([&] { Forward(&noVtable, {text, 7}, WebRtcLsInfo); }));
    auto missing = Vtable();
    missing[7] = nullptr;
    WebRtcLogSink noSlot{missing.data(), nullptr, WebRtcLsInfo};
    Require(ThrowsInvalid([&] { Forward(&noSlot, {text, 7}, WebRtcLsInfo); }));

    const NoAccessPage page;
    errno = 91;
    Require(ThrowsInvalid([&] { Forward(static_cast<WebRtcLogSink*>(page.Get()), {text, 7}, WebRtcLsInfo); }));
    WebRtcLogSink unreadableVtable{page.Get(), nullptr, WebRtcLsInfo};
    Require(ThrowsInvalid([&] { Forward(&unreadableVtable, {text, 7}, WebRtcLsInfo); }));
    Require(errno == 91);
    Require(received.calls == 3);

    std::puts("libwebrtc LogSink::OnLogMessage(string_view, severity) tests passed");
    return 0;
}
