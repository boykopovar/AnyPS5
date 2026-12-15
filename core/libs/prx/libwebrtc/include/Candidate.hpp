#pragma once

#include "prx/libwebrtc/include/GuestString.hpp"
#include "prx/libwebrtc/include/SocketAddress.hpp"

#include <cstddef>
#include <cstdint>

struct WebRtcCandidate {
    WebRtcGuestString id;
    std::int32_t component;
    WebRtcGuestString protocol;
    WebRtcGuestString relayProtocol;
    WebRtcSocketAddress address;
    std::uint32_t priority;
    WebRtcGuestString username;
    WebRtcGuestString password;
    std::int32_t type;
    WebRtcGuestString networkName;
    std::int32_t networkType;
    std::int32_t underlyingTypeForVpn;
    std::uint32_t generation;
    WebRtcGuestString foundation;
    WebRtcSocketAddress relatedAddress;
    WebRtcGuestString tcptype;
    WebRtcGuestString transportName;
    std::uint16_t networkId;
    std::uint16_t networkCost;
    WebRtcGuestString url;
};

static_assert(sizeof(WebRtcCandidate) == 624);
static_assert(offsetof(WebRtcCandidate, component) == 40);
static_assert(offsetof(WebRtcCandidate, protocol) == 48);
static_assert(offsetof(WebRtcCandidate, address) == 128);
static_assert(offsetof(WebRtcCandidate, priority) == 216);
static_assert(offsetof(WebRtcCandidate, username) == 224);
static_assert(offsetof(WebRtcCandidate, password) == 264);
static_assert(offsetof(WebRtcCandidate, type) == 304);
static_assert(offsetof(WebRtcCandidate, generation) == 360);
static_assert(offsetof(WebRtcCandidate, foundation) == 368);
static_assert(offsetof(WebRtcCandidate, relatedAddress) == 408);
static_assert(offsetof(WebRtcCandidate, transportName) == 536);
static_assert(offsetof(WebRtcCandidate, networkId) == 576);
static_assert(offsetof(WebRtcCandidate, networkCost) == 578);
static_assert(offsetof(WebRtcCandidate, url) == 584);
