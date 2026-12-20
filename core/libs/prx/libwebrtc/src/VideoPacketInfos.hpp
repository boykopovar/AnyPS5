#pragma once

#include "prx/libwebrtc/include/EncodedImage.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <cerrno>
#include <stdexcept>

namespace {

class PacketInfosWrite {
public:
    PacketInfosWrite(WebRtcRtpPacketInfosData* data, const char* message)
        : guard(data, sizeof(*data)) {
        if (!guard.Open() || !GuestWritable_nid_no_patch(data, sizeof(*data)))
            throw std::invalid_argument(message);
    }

private:
    struct RestoreErrno {
        int value = errno;
        ~RestoreErrno() { errno = value; }
    } saved;
    GuestArena::HostWrite guard;
};

void ReleasePacketInfos(void* packetInfos, const char* message) {
    if (!packetInfos) return;
    auto* data = static_cast<WebRtcRtpPacketInfosData*>(packetInfos);
    const PacketInfosWrite write(data, message);
    ReleaseRtpPacketInfos(data);
}

}
