/*
 *  Copyright 2004 The WebRTC Project Authors. All rights reserved.
 *
 *  Use of this source code is governed by a BSD-style license
 *  that can be found in the LICENSE file in the root of the source
 *  tree. An additional intellectual property rights grant can be found
 *  in the file PATENTS.  All contributing project authors may
 *  be found in the AUTHORS file in the root of the source tree.
 */

/*
 * Copyright (c) 2011, The WebRTC project authors. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *   * Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer.
 *
 *   * Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer in
 *     the documentation and/or other materials provided with the
 *     distribution.
 *
 *   * Neither the name of Google nor the names of its contributors may
 *     be used to endorse or promote products derived from this software
 *     without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

/* https://webrtc.googlesource.com/src/+/8d78f5de6c27b2c793039989ea381f1428fb0100/rtc_base/network.cc */

#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/GuestStringStorage.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestPtr.hpp"

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace {

constexpr std::int32_t EnumerationAllowed = 0;
constexpr std::uint16_t FirstNetworkId = 1;
constexpr std::int32_t AdapterTypeAny = 1 << 5;
constexpr std::size_t ConstructedBytes = offsetof(WebRtcNetworkManagerBase, nextAvailableNetworkId) + sizeof(std::uint16_t);
constexpr std::size_t MdnsProviderOffset = offsetof(WebRtcNetworkManagerBase, mdnsResponderProviderVTable);

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() { errno = savedErrno; }
};

struct NetworkMapNode;

struct NetworkMapLinks {
    NetworkMapNode* left;
    NetworkMapNode* right;
    NetworkMapNode* parent;
    bool isBlack;
};

struct NetworkMapNode {
    NetworkMapLinks links;
    WebRtcGuestString key;
    WebRtcNetwork* value;
};

struct NetworkMap {
    NetworkMapNode* beginNode;
    NetworkMapNode* root;
    std::uint64_t size;
};

static_assert(sizeof(NetworkMapLinks) == 32);
static_assert(offsetof(NetworkMapNode, key) == 32);
static_assert(offsetof(NetworkMapNode, value) == 72);
static_assert(sizeof(NetworkMapNode) == 80);
static_assert(sizeof(NetworkMap) == sizeof(WebRtcNetworkManagerBase::networksMap));

template <typename T>
T* Field(WebRtcNetworkManagerBase* manager, std::size_t offset) {
    return reinterpret_cast<T*>(reinterpret_cast<std::uintptr_t>(manager) + offset);
}

bool ExtractAllocationOwner(const void* storage, std::size_t bytes, const void*& owner) {
    if (!storage)
        return false;
    if (bytes < GuestStringStorage::LargeAllocation) {
        owner = storage;
        return true;
    }
    const auto address = reinterpret_cast<std::uintptr_t>(storage);
    if (address < sizeof(void*))
        return false;
    void* allocation = nullptr;
    if (!GuestPtr<void* const>(static_cast<void* const*>(storage) - 1).CopyIn(allocation) || !allocation)
        return false;
    const auto rawAddress = reinterpret_cast<std::uintptr_t>(allocation);
    if (rawAddress > address)
        return false;
    const auto distance = address - rawAddress;
    if (distance < sizeof(void*) || distance > GuestStringStorage::AllocationPadding)
        return false;
    owner = allocation;
    return true;
}

void RecordOwner(const void* owner, std::unordered_set<const void*>& owners, const char* message) {
    if (!owner || !owners.insert(owner).second)
        throw std::invalid_argument(message);
}

bool ValidateOwnedAllocation(const void* storage, std::size_t bytes, std::unordered_set<const void*>& owners, const char* message) {
    const void* owner = nullptr;
    if (!ExtractAllocationOwner(storage, bytes, owner))
        return false;
    RecordOwner(owner, owners, message);
    return true;
}

bool WellFormedString(const WebRtcGuestString& string, std::unordered_set<const void*>& owners, const char* message) {
    if (string.capacity < WebRtcGuestStringInlineCapacity || string.size > string.capacity)
        return false;
    if (string.capacity == WebRtcGuestStringInlineCapacity)
        return true;
    if (!string.pointer || string.capacity == std::numeric_limits<std::uint64_t>::max())
        return false;
    return ValidateOwnedAllocation(string.pointer, string.capacity + 1, owners, message);
}

void ReleaseString(const WebRtcGuestString& string) {
    if (string.capacity > WebRtcGuestStringInlineCapacity)
        GuestStringStorage::Deallocate(string.pointer, string.capacity + 1);
}

bool WellFormedAddresses(const WebRtcNetwork& network, std::unordered_set<const void*>& owners, const char* message) {
    const auto begin = reinterpret_cast<std::uintptr_t>(network.ipsBegin);
    const auto end = reinterpret_cast<std::uintptr_t>(network.ipsEnd);
    const auto capacity = reinterpret_cast<std::uintptr_t>(network.ipsCapacity);
    if (!begin)
        return !end && !capacity;
    return begin <= end && end <= capacity && (end - begin) % sizeof(WebRtcInterfaceAddress) == 0 &&
           (capacity - begin) % sizeof(WebRtcInterfaceAddress) == 0 &&
           ValidateOwnedAllocation(network.ipsBegin, capacity - begin, owners, message);
}

bool WellFormedNetworkVector(const WebRtcNetworkManagerBase& manager, std::unordered_set<const void*>& owners, const char* message) {
    const auto begin = reinterpret_cast<std::uintptr_t>(manager.networksBegin);
    const auto end = reinterpret_cast<std::uintptr_t>(manager.networksEnd);
    const auto capacity = reinterpret_cast<std::uintptr_t>(manager.networksCapacity);
    if (!begin)
        return !end && !capacity;
    return begin % alignof(WebRtcNetwork*) == 0 && begin <= end && end <= capacity &&
           (end - begin) % sizeof(WebRtcNetwork*) == 0 && (capacity - begin) % sizeof(WebRtcNetwork*) == 0 &&
           ValidateOwnedAllocation(manager.networksBegin, capacity - begin, owners, message);
}

void ValidateSignal(WebRtcSigslotSignal* signal, std::unordered_set<const void*>& owners, const char* message) {
    WebRtcSigslotCheckSignal(signal);
    WebRtcSigslotSignal image{};
    if (!GuestPtr<const WebRtcSigslotSignal>(signal).CopyIn(image))
        throw std::invalid_argument(message);
    auto* it = image.connectedSlots.next;
    for (std::uint64_t index = 0; index < image.connectedSlotCount; ++index) {
        RecordOwner(it, owners, message);
        WebRtcSigslotListLinks links{};
        if (!GuestPtr<const WebRtcSigslotListLinks>(it).CopyIn(links))
            throw std::invalid_argument(message);
        it = links.next;
    }
}

void ValidateNetwork(WebRtcNetwork* network, std::unordered_set<const void*>& owners, const char* message) {
    if (!network)
        return;
    RecordOwner(network, owners, message);
    WebRtcNetwork image{};
    if (!GuestPtr<const WebRtcNetwork>(network).CopyIn(image))
        throw std::invalid_argument(message);
    if (!WellFormedAddresses(image, owners, message) || !WellFormedString(image.key, owners, message) ||
        !WellFormedString(image.description, owners, message) || !WellFormedString(image.name, owners, message))
        throw std::invalid_argument(message);
    ValidateSignal(reinterpret_cast<WebRtcSigslotSignal*>(reinterpret_cast<std::uintptr_t>(network) + offsetof(WebRtcNetwork, signalNetworkPreferenceChanged)), owners, message);
    ValidateSignal(reinterpret_cast<WebRtcSigslotSignal*>(reinterpret_cast<std::uintptr_t>(network) + offsetof(WebRtcNetwork, signalTypeChanged)), owners, message);
}

struct ValidatedMapNode {
    NetworkMapNode* node;
    NetworkMapNode copy;
};

struct ValidatedNetworkMap {
    std::vector<ValidatedMapNode> postOrder;
    std::vector<WebRtcNetwork*> networksInOrder;
};

ValidatedNetworkMap ValidateNetworkMap(WebRtcNetworkManagerBase* manager, const WebRtcNetworkManagerBase& image, std::unordered_set<const void*>& owners, const char* message) {
    NetworkMap map{};
    std::memcpy(&map, image.networksMap, sizeof(map));
    auto* const endNode = Field<NetworkMapNode>(manager, offsetof(WebRtcNetworkManagerBase, networksMap) + sizeof(void*));
    ValidatedNetworkMap result;
    if (map.size == 0) {
        if (map.root || map.beginNode != endNode)
            throw std::invalid_argument(message);
        return result;
    }
    if (!map.root || !map.beginNode || map.beginNode == endNode)
        throw std::invalid_argument(message);

    struct Pending {
        NetworkMapNode* node;
        NetworkMapNode* expectedParent;
        bool leftSpine;
    };
    std::vector<Pending> pending{{map.root, endNode, true}};
    std::unordered_set<const NetworkMapNode*> visited;
    const NetworkMapNode* leftmost = nullptr;
    while (!pending.empty()) {
        const Pending current = pending.back();
        pending.pop_back();
        if (result.postOrder.size() >= map.size || !visited.insert(current.node).second)
            throw std::invalid_argument(message);
        RecordOwner(current.node, owners, message);
        NetworkMapNode copy{};
        if (!GuestPtr<const NetworkMapNode>(current.node).CopyIn(copy))
            throw std::invalid_argument(message);
        if (copy.links.parent != current.expectedParent || !WellFormedString(copy.key, owners, message))
            throw std::invalid_argument(message);
        ValidateNetwork(copy.value, owners, message);
        result.postOrder.push_back({current.node, copy});
        if (current.leftSpine && !copy.links.left)
            leftmost = current.node;
        if (copy.links.left)
            pending.push_back({copy.links.left, current.node, current.leftSpine});
        if (copy.links.right)
            pending.push_back({copy.links.right, current.node, false});
    }
    if (result.postOrder.size() != map.size || leftmost != map.beginNode)
        throw std::invalid_argument(message);
    std::reverse(result.postOrder.begin(), result.postOrder.end());

    std::vector<NetworkMapNode*> stack;
    NetworkMapNode* cursor = map.root;
    while (cursor || !stack.empty()) {
        while (cursor) {
            stack.push_back(cursor);
            NetworkMapLinks links{};
            if (!GuestPtr<const NetworkMapLinks>(&cursor->links).CopyIn(links))
                throw std::invalid_argument(message);
            cursor = links.left;
        }
        NetworkMapNode* node = stack.back();
        stack.pop_back();
        NetworkMapNode copy{};
        if (!GuestPtr<const NetworkMapNode>(node).CopyIn(copy))
            throw std::invalid_argument(message);
        if (copy.value)
            result.networksInOrder.push_back(copy.value);
        cursor = copy.links.right;
    }
    return result;
}

void APS5_VABI NetworkManagerBaseCompleteDestructor(void* object) {
    constexpr const char* message = "rtc::NetworkManagerBase::~NetworkManagerBase requires a valid object";
    const ErrnoGuard errnoGuard;
    if (!object)
        throw std::invalid_argument(message);
    auto* manager = static_cast<WebRtcNetworkManagerBase*>(object);
    WebRtcNetworkManagerBase image{};
    std::unordered_set<const void*> owners;
    if (!GuestBytes(manager).CopyIn(&image, ConstructedBytes) || !WellFormedNetworkVector(image, owners, message))
        throw std::invalid_argument(message);
    ValidatedNetworkMap map = ValidateNetworkMap(manager, image, owners, message);
    ValidateNetwork(image.ipv4AnyAddressNetwork, owners, message);
    ValidateNetwork(image.ipv6AnyAddressNetwork, owners, message);
    ValidateSignal(Field<WebRtcSigslotSignal>(manager, offsetof(WebRtcNetworkManagerBase, signalError)), owners, message);
    ValidateSignal(Field<WebRtcSigslotSignal>(manager, offsetof(WebRtcNetworkManagerBase, signalNetworksChanged)), owners, message);

    for (WebRtcNetwork* network : map.networksInOrder) {
        _ZN3rtc7NetworkD1Ev_nid_postfix(network);
        _ZdlPv_nid_postfix(network);
    }
    if (image.ipv6AnyAddressNetwork) {
        _ZN3rtc7NetworkD1Ev_nid_postfix(image.ipv6AnyAddressNetwork);
        _ZdlPv_nid_postfix(image.ipv6AnyAddressNetwork);
    }
    if (image.ipv4AnyAddressNetwork) {
        _ZN3rtc7NetworkD1Ev_nid_postfix(image.ipv4AnyAddressNetwork);
        _ZdlPv_nid_postfix(image.ipv4AnyAddressNetwork);
    }
    for (const ValidatedMapNode& entry : map.postOrder) {
        ReleaseString(entry.copy.key);
        _ZdlPv_nid_postfix(entry.node);
    }
    const std::size_t capacityBytes = reinterpret_cast<std::uintptr_t>(image.networksCapacity) - reinterpret_cast<std::uintptr_t>(image.networksBegin);
    GuestStringStorage::Deallocate(image.networksBegin, capacityBytes);
    WebRtcSigslotDestroySignal(Field<WebRtcSigslotSignal>(manager, offsetof(WebRtcNetworkManagerBase, signalError)));
    WebRtcSigslotDestroySignal(Field<WebRtcSigslotSignal>(manager, offsetof(WebRtcNetworkManagerBase, signalNetworksChanged)));
}

void APS5_VABI NetworkManagerBaseDeletingDestructor(void*) {
    NotImplemented_nid_no_patch(__func__);
}

void APS5_VABI NetworkManagerBaseThunkCompleteDestructor(void* provider) {
    if (!provider)
        throw std::invalid_argument("rtc::NetworkManagerBase::~NetworkManagerBase requires a valid object");
    const auto address = reinterpret_cast<std::uintptr_t>(provider);
    if (address < MdnsProviderOffset)
        throw std::invalid_argument("rtc::NetworkManagerBase::~NetworkManagerBase requires a valid object");
    NetworkManagerBaseCompleteDestructor(reinterpret_cast<void*>(address - MdnsProviderOffset));
}

void APS5_VABI NetworkManagerBaseThunkDeletingDestructor(void*) {
    NotImplemented_nid_no_patch(__func__);
}

void APS5_VABI NetworkManagerInitialize(void*) {
}

void APS5_VABI NetworkManagerDumpNetworks(void*) {
}

void APS5_VABI NetworkManagerSetVpnList(void*, const void*) {
}

struct NetworkManagerBaseVtableGroup {
    std::intptr_t primaryOffsetToTop;
    const void* primaryTypeInfo;
    void* primary[12];
    std::intptr_t secondaryOffsetToTop;
    const void* secondaryTypeInfo;
    void* secondary[3];
};

const NetworkManagerBaseVtableGroup VtableGroup = {
    0,
    nullptr,
    {
        reinterpret_cast<void*>(&NetworkManagerBaseCompleteDestructor),
        reinterpret_cast<void*>(&NetworkManagerBaseDeletingDestructor),
        reinterpret_cast<void*>(&_ZNK3rtc18NetworkManagerBase22GetDefaultLocalAddressEiPNS_9IPAddressE_nid_postfix),
        reinterpret_cast<void*>(&NetworkManagerInitialize),
        reinterpret_cast<void*>(&__cxa_pure_virtual_nid_postfix),
        reinterpret_cast<void*>(&__cxa_pure_virtual_nid_postfix),
        reinterpret_cast<void*>(&_ZNK3rtc18NetworkManagerBase11GetNetworksB8__sce_v2Ev_nid_postfix),
        reinterpret_cast<void*>(&_ZNK3rtc18NetworkManagerBase22enumeration_permissionEv_nid_postfix),
        reinterpret_cast<void*>(&_ZN3rtc18NetworkManagerBase21GetAnyAddressNetworksB8__sce_v2Ev_nid_postfix),
        reinterpret_cast<void*>(&NetworkManagerDumpNetworks),
        reinterpret_cast<void*>(&_ZNK3rtc14NetworkManager16GetMdnsResponderEv_nid_postfix),
        reinterpret_cast<void*>(&NetworkManagerSetVpnList),
    },
    -static_cast<std::intptr_t>(MdnsProviderOffset),
    nullptr,
    {
        reinterpret_cast<void*>(&NetworkManagerBaseThunkCompleteDestructor),
        reinterpret_cast<void*>(&NetworkManagerBaseThunkDeletingDestructor),
        reinterpret_cast<void*>(&_ZThn8_NK3rtc14NetworkManager16GetMdnsResponderEv_nid_postfix),
    },
};

WebRtcIpAddress UnspecifiedAddress() {
    WebRtcIpAddress address{};
    address.family = WebRtcAfUnspec;
    return address;
}

WebRtcGuestString InlineString(std::string_view text) {
    WebRtcGuestString string{};
    std::memcpy(string.buffer, text.data(), text.size());
    string.size = text.size();
    string.capacity = WebRtcGuestStringInlineCapacity;
    return string;
}

WebRtcNetwork* CreateAnyAddressNetwork(WebRtcNetworkManagerBase* manager, std::int32_t family, std::string_view key) {
    auto* network = static_cast<WebRtcNetwork*>(_Znwm_nid_postfix(sizeof(WebRtcNetwork)));
    WebRtcNetwork image{};
    image.signalTypeChanged = WebRtcSigslotEmptySignal(&network->signalTypeChanged);
    image.signalNetworkPreferenceChanged = WebRtcSigslotEmptySignal(&network->signalNetworkPreferenceChanged);
    image.defaultLocalAddressProvider = manager;
    image.mdnsResponderProvider = &manager->mdnsResponderProviderVTable;
    image.name = InlineString("any");
    image.description = InlineString("any");
    image.prefix.family = family;
    image.prefixLength = 0;
    image.key = InlineString(key);
    image.scopeId = 0;
    image.ignored = false;
    image.type = AdapterTypeAny;
    image.preference = 0;
    image.active = true;
    std::memcpy(network, &image, sizeof(image));
    return network;
}

void AddAnyAddress(WebRtcNetwork* network, std::int32_t family) {
    auto* ips = static_cast<WebRtcInterfaceAddress*>(GuestStringStorage::Allocate(sizeof(WebRtcInterfaceAddress)));
    WebRtcInterfaceAddress address{};
    address.family = family;
    std::memcpy(ips, &address, sizeof(address));
    network->ipsBegin = ips;
    network->ipsEnd = ips + 1;
    network->ipsCapacity = ips + 1;
}

WebRtcNetwork* CacheAnyAddressNetwork(WebRtcNetworkManagerBase* manager, WebRtcNetwork** cached, std::int32_t family, std::string_view key, const char* message) {
    auto* network = CreateAnyAddressNetwork(manager, family, key);
    try {
        if (!GuestPtr<WebRtcNetwork*>(cached).CopyOut(network))
            throw std::invalid_argument(message);
    } catch (...) {
        _ZdlPv_nid_postfix(network);
        throw;
    }
    AddAnyAddress(network, family);
    return network;
}

void PushBack(WebRtcNetworkPointerVector& vector, const WebRtcNetwork* network) {
    const std::size_t size = static_cast<std::size_t>(vector.end - vector.begin);
    const std::size_t previous = static_cast<std::size_t>(vector.capacity - vector.begin);
    const std::size_t capacity = std::max<std::size_t>(size + 1, previous + previous / 2);
    auto* data = static_cast<const WebRtcNetwork**>(GuestStringStorage::Allocate(capacity * sizeof(WebRtcNetwork*)));
    data[size] = network;
    if (size != 0)
        std::memcpy(data, vector.begin, size * sizeof(WebRtcNetwork*));
    GuestStringStorage::Deallocate(vector.begin, previous * sizeof(WebRtcNetwork*));
    vector = {data, data + size + 1, data + capacity};
}

}

extern "C" {

void APS5_VABI _ZN3rtc18NetworkManagerBaseC2Ev_nid_postfix(WebRtcNetworkManagerBase* manager) {
    if (!manager)
        throw std::invalid_argument("rtc::NetworkManagerBase::NetworkManagerBase requires an object");
    WebRtcNetworkManagerBase image{};
    image.defaultLocalAddressProviderVTable = VtableGroup.primary;
    image.mdnsResponderProviderVTable = VtableGroup.secondary;
    image.signalNetworksChanged = WebRtcSigslotEmptySignal(Field<WebRtcSigslotSignal>(manager, offsetof(WebRtcNetworkManagerBase, signalNetworksChanged)));
    image.signalError = WebRtcSigslotEmptySignal(Field<WebRtcSigslotSignal>(manager, offsetof(WebRtcNetworkManagerBase, signalError)));
    image.enumerationPermission = EnumerationAllowed;
    image.networksBegin = nullptr;
    image.networksEnd = nullptr;
    image.networksCapacity = nullptr;
    image.networksMap[0] = Field<void*>(manager, offsetof(WebRtcNetworkManagerBase, networksMap) + sizeof(void*));
    image.networksMap[1] = nullptr;
    image.networksMap[2] = nullptr;
    image.ipv4AnyAddressNetwork = nullptr;
    image.ipv6AnyAddressNetwork = nullptr;
    image.defaultLocalIpv4Address = UnspecifiedAddress();
    image.defaultLocalIpv6Address = UnspecifiedAddress();
    image.nextAvailableNetworkId = FirstNetworkId;
    if (!GuestBytes(manager).CopyOut(&image, ConstructedBytes))
        throw std::invalid_argument("rtc::NetworkManagerBase::NetworkManagerBase requires a writable object");
}

WebRtcNetworkPointerVector* APS5_VABI _ZN3rtc18NetworkManagerBase21GetAnyAddressNetworksB8__sce_v2Ev_nid_postfix(WebRtcNetworkPointerVector* result, WebRtcNetworkManagerBase* manager) {
    constexpr const char* message = "rtc::NetworkManagerBase::GetAnyAddressNetworks requires valid objects";
    WebRtcNetwork* anyAddress[2]{};
    if (!result || !manager || !GuestPtr<WebRtcNetwork*>(&manager->ipv4AnyAddressNetwork).CopyIn(anyAddress, 2) ||
        !GuestWritable_nid_no_patch(&manager->ipv4AnyAddressNetwork, sizeof(anyAddress)) || !GuestWritable_nid_no_patch(result, sizeof(*result)))
        throw std::invalid_argument(message);
    WebRtcNetworkPointerVector networks{};
    try {
        if (!anyAddress[0])
            anyAddress[0] = CacheAnyAddressNetwork(manager, &manager->ipv4AnyAddressNetwork, WebRtcAfInet, "any%0.0.0.0/0", message);
        PushBack(networks, anyAddress[0]);
        if (!anyAddress[1])
            anyAddress[1] = CacheAnyAddressNetwork(manager, &manager->ipv6AnyAddressNetwork, WebRtcAfInet6, "any%::/0", message);
        PushBack(networks, anyAddress[1]);
        if (!GuestPtr<WebRtcNetworkPointerVector>(result).CopyOut(networks))
            throw std::invalid_argument(message);
    } catch (...) {
        GuestStringStorage::Deallocate(networks.begin, static_cast<std::size_t>(networks.capacity - networks.begin) * sizeof(WebRtcNetwork*));
        throw;
    }
    return result;
}

WebRtcNetworkPointerVector* APS5_VABI _ZNK3rtc18NetworkManagerBase11GetNetworksB8__sce_v2Ev_nid_postfix(WebRtcNetworkPointerVector* result, const WebRtcNetworkManagerBase* manager) {
    constexpr const char* message = "rtc::NetworkManagerBase::GetNetworks requires valid objects";
    WebRtcNetwork* range[2]{};
    if (!result || !manager || !GuestPtr<WebRtcNetwork*>(&manager->networksBegin).CopyIn(range, 2) || !GuestWritable_nid_no_patch(result, sizeof(*result)))
        throw std::invalid_argument(message);
    const auto begin = reinterpret_cast<std::uintptr_t>(range[0]);
    const auto end = reinterpret_cast<std::uintptr_t>(range[1]);
    if (end < begin || begin % alignof(WebRtcNetwork*) != 0 || (end - begin) % sizeof(WebRtcNetwork*) != 0 || (begin == 0) != (end == 0))
        throw std::invalid_argument(message);
    const std::size_t bytes = end - begin;
    WebRtcNetworkPointerVector networks{};
    if (bytes != 0) {
        networks.begin = static_cast<const WebRtcNetwork**>(GuestStringStorage::Allocate(bytes));
        networks.end = networks.begin + bytes / sizeof(WebRtcNetwork*);
        networks.capacity = networks.end;
    }
    try {
        if (bytes != 0) {
            const GuestArena::HostWrite hostWrite(networks.begin, bytes);
            if (!hostWrite.Open() || !GuestBytes(range[0]).CopyIn(networks.begin, bytes))
                throw std::invalid_argument(message);
        }
        if (!GuestPtr<WebRtcNetworkPointerVector>(result).CopyOut(networks))
            throw std::invalid_argument(message);
    } catch (...) {
        GuestStringStorage::Deallocate(networks.begin, bytes);
        throw;
    }
    return result;
}

}
