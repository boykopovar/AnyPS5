#include "prx/libwebrtc/libwebrtc.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <type_traits>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "libwebrtc AudioEncoder::ReclaimContainedEncoders check failed at line %u\n", location.line());
    std::abort();
}

using RegisterPair = unsigned __int128 (APS5_VABI*)(void*);

static_assert(std::is_trivially_copyable_v<WebRtcAudioEncoderPointerView>);

}

int main() {
    std::array<unsigned char, 32> bytes{};
    std::memset(bytes.data(), 0x5A, bytes.size());
    auto* encoder = reinterpret_cast<WebRtcAudioEncoder*>(bytes.data());

    const WebRtcAudioEncoderPointerView view = _ZN6webrtc12AudioEncoder24ReclaimContainedEncodersB8__sce_v2Ev_nid_postfix(encoder);
    Require(view.data == nullptr && view.size == 0);
    for (const unsigned char byte : bytes)
        Require(byte == 0x5A);

    const WebRtcAudioEncoderPointerView none = _ZN6webrtc12AudioEncoder24ReclaimContainedEncodersB8__sce_v2Ev_nid_postfix(nullptr);
    Require(none.data == nullptr && none.size == 0);

    const auto raw = reinterpret_cast<RegisterPair>(&_ZN6webrtc12AudioEncoder24ReclaimContainedEncodersB8__sce_v2Ev_nid_postfix);
    Require(raw(encoder) == 0);

    std::puts("libwebrtc AudioEncoder::ReclaimContainedEncoders tests passed");
    return 0;
}
