#include "prx/libwebrtc/libwebrtc.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>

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
    Require(received.calls == 3);

    std::puts("libwebrtc LogSink::OnLogMessage(string_view, severity) tests passed");
    return 0;
}
