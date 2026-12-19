#pragma once

#include "prx/libwebrtc/include/GuestString.hpp"
#include "prx/libwebrtc/include/IpAddress.hpp"
#include "prx/libwebrtc/include/Sigslot.hpp"

#include <cstddef>
#include <cstdint>

struct WebRtcInterfaceAddress {
    const void* vtable;
    std::int32_t family;
    union {
        WebRtcInAddr ip4;
        WebRtcIn6Addr ip6;
    } address;
    std::int32_t ipv6Flags;
};

struct WebRtcNetwork {
    WebRtcSigslotSignal signalTypeChanged;
    WebRtcSigslotSignal signalNetworkPreferenceChanged;
    const void* defaultLocalAddressProvider;
    const void* mdnsResponderProvider;
    WebRtcGuestString name;
    WebRtcGuestString description;
    WebRtcIpAddress prefix;
    std::int32_t prefixLength;
    WebRtcGuestString key;
    WebRtcInterfaceAddress* ipsBegin;
    WebRtcInterfaceAddress* ipsEnd;
    WebRtcInterfaceAddress* ipsCapacity;
    std::int32_t scopeId;
    bool ignored;
    std::int32_t type;
    std::int32_t underlyingTypeForVpn;
    std::int32_t preference;
    bool active;
    std::uint16_t id;
    std::int32_t networkPreference;
};

struct WebRtcNetworkPointerVector {
    const WebRtcNetwork** begin;
    const WebRtcNetwork** end;
    const WebRtcNetwork** capacity;
};

struct WebRtcNetworkManagerBase {
    const void* defaultLocalAddressProviderVTable;
    const void* mdnsResponderProviderVTable;
    WebRtcSigslotSignal signalNetworksChanged;
    WebRtcSigslotSignal signalError;
    std::int32_t enumerationPermission;
    WebRtcNetwork** networksBegin;
    WebRtcNetwork** networksEnd;
    WebRtcNetwork** networksCapacity;
    void* networksMap[3];
    WebRtcNetwork* ipv4AnyAddressNetwork;
    WebRtcNetwork* ipv6AnyAddressNetwork;
    WebRtcIpAddress defaultLocalIpv4Address;
    WebRtcIpAddress defaultLocalIpv6Address;
    std::uint16_t nextAvailableNetworkId;
};

struct WebRtcNetworkAllocations {
    const void* addresses;
    const void* key;
    const void* description;
    const void* name;
};

WebRtcNetworkAllocations WebRtcNetworkValidate(WebRtcNetwork* network);

static_assert(sizeof(WebRtcSigslotSignal) == 56);
static_assert(offsetof(WebRtcSigslotSignal, eraseCurrentIterator) == 48);
static_assert(sizeof(WebRtcInterfaceAddress) == 32);
static_assert(offsetof(WebRtcInterfaceAddress, ipv6Flags) == 28);
static_assert(offsetof(WebRtcNetwork, defaultLocalAddressProvider) == 112);
static_assert(offsetof(WebRtcNetwork, name) == 128);
static_assert(offsetof(WebRtcNetwork, description) == 168);
static_assert(offsetof(WebRtcNetwork, prefix) == 208);
static_assert(offsetof(WebRtcNetwork, prefixLength) == 240);
static_assert(offsetof(WebRtcNetwork, key) == 248);
static_assert(offsetof(WebRtcNetwork, ipsBegin) == 288);
static_assert(offsetof(WebRtcNetwork, scopeId) == 312);
static_assert(offsetof(WebRtcNetwork, type) == 320);
static_assert(offsetof(WebRtcNetwork, underlyingTypeForVpn) == 324);
static_assert(offsetof(WebRtcNetwork, active) == 332);
static_assert(offsetof(WebRtcNetwork, id) == 334);
static_assert(offsetof(WebRtcNetwork, networkPreference) == 336);
static_assert(sizeof(WebRtcNetwork) == 344);
static_assert(sizeof(WebRtcNetworkPointerVector) == 24);
static_assert(sizeof(WebRtcNetworkManagerBase) == 272);
static_assert(offsetof(WebRtcNetworkManagerBase, signalNetworksChanged) == 16);
static_assert(offsetof(WebRtcNetworkManagerBase, signalError) == 72);
static_assert(offsetof(WebRtcNetworkManagerBase, enumerationPermission) == 128);
static_assert(offsetof(WebRtcNetworkManagerBase, networksBegin) == 136);
static_assert(offsetof(WebRtcNetworkManagerBase, networksMap) == 160);
static_assert(offsetof(WebRtcNetworkManagerBase, ipv4AnyAddressNetwork) == 184);
static_assert(offsetof(WebRtcNetworkManagerBase, defaultLocalIpv4Address) == 200);
static_assert(offsetof(WebRtcNetworkManagerBase, defaultLocalIpv6Address) == 232);
static_assert(offsetof(WebRtcNetworkManagerBase, nextAvailableNetworkId) == 264);
