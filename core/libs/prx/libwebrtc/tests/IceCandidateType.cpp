#include "prx/libwebrtc/libwebrtc.hpp"

#include <climits>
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
    std::fprintf(stderr, "libwebrtc IceCandidateTypeToString check failed at line %u\n", location.line());
    std::abort();
}

WebRtcStringView Name(std::int32_t type) {
    return _ZN6webrtc24IceCandidateTypeToStringB8__sce_v2ENS_16IceCandidateTypeE_nid_postfix(type);
}

bool Is(WebRtcStringView view, std::string_view expected) {
    return view.data != nullptr && view.size == expected.size() && std::memcmp(view.data, expected.data(), view.size) == 0 &&
           view.data[view.size] == '\0';
}

bool Throws(std::int32_t type) {
    try {
        Name(type);
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

using RegisterPair = unsigned __int128 (APS5_VABI*)(std::int32_t);

}

int main() {
    Require(Is(Name(0), "host"));
    Require(Is(Name(1), "srflx"));
    Require(Is(Name(2), "prflx"));
    Require(Is(Name(3), "relay"));
    Require(Name(3).data == Name(3).data);

    const auto raw = reinterpret_cast<RegisterPair>(&_ZN6webrtc24IceCandidateTypeToStringB8__sce_v2ENS_16IceCandidateTypeE_nid_postfix);
    const unsigned __int128 pair = raw(1);
    Require(static_cast<std::uint64_t>(pair) == reinterpret_cast<std::uintptr_t>(Name(1).data));
    Require(static_cast<std::uint64_t>(pair >> 64) == 5);

    Require(Throws(-1));
    Require(Throws(4));
    Require(Throws(INT_MIN));
    Require(Throws(INT_MAX));

    std::puts("libwebrtc IceCandidateTypeToString tests passed");
    return 0;
}
