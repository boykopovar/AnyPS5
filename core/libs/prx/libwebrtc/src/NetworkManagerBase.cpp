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

void ResetNetworkManagerBaseVtables(WebRtcNetworkManagerBase* manager);

struct NetworkMapNode {
    NetworkMapNode* left;
    NetworkMapNode* right;
    NetworkMapNode* parent;
    bool isBlack;
    WebRtcGuestString key;
    WebRtcNetwork* value;
};

static_assert(offsetof(NetworkMapNode, key) == 32);
static_assert(offsetof(NetworkMapNode, value) == 72);
static_assert(sizeof(NetworkMapNode) == 80);

struct NetworkMapNodeRecord {
    NetworkMapNode* address;
    WebRtcGuestString key;
};

struct ValidatedNetworkMap {
    std::vector<WebRtcNetwork*> networksInOrder;
    std::vector<NetworkMapNodeRecord> nodesPostOrder;
};

bool ResolveAllocation(const void* storage, std::size_t bytes, const void*& base) {
    if (!storage) {
        base = nullptr;
        return bytes == 0;
    }
    if (bytes < GuestStringStorage::LargeAllocation) {
        base = storage;
        return true;
    }
    if (reinterpret_cast<std::uintptr_t>(storage) < sizeof(void*))
        return false;
    void* allocation = nullptr;
    if (!GuestPtr<void* const>(static_cast<void* const*>(storage) - 1).CopyIn(allocation) || !allocation)
        return false;
    base = allocation;
    return true;
}

bool ResolveString(const WebRtcGuestString& string, const void*& base) {
    base = nullptr;
    if (string.capacity < WebRtcGuestStringInlineCapacity || string.size > string.capacity)
        return false;
    if (string.capacity == WebRtcGuestStringInlineCapacity)
        return true;
    if (!string.pointer || string.capacity == std::numeric_limits<std::uint64_t>::max())
        return false;
    return ResolveAllocation(string.pointer, static_cast<std::size_t>(string.capacity) + 1, base);
}

void ReleaseString(const WebRtcGuestString& string) {
    if (string.capacity > WebRtcGuestStringInlineCapacity)
        GuestStringStorage::Deallocate(string.pointer, static_cast<std::size_t>(string.capacity) + 1);
}

void DestroyNetwork(WebRtcNetwork* network) {
    _ZN3rtc7NetworkD1Ev_nid_postfix(network);
    _ZdlPv_nid_postfix(network);
}

void RecordOwnedAllocation(std::unordered_set<const void*>& ownedAllocations, const void* allocation, const char* message) {
    if (allocation && !ownedAllocations.insert(allocation).second)
        throw std::invalid_argument(message);
}

ValidatedNetworkMap ValidateNetworkMap(WebRtcNetworkManagerBase* manager, const WebRtcNetworkManagerBase& image,
                                       std::unordered_set<const void*>& ownedAllocations, const char* message) {
    ValidatedNetworkMap result;
    auto* end = reinterpret_cast<NetworkMapNode*>(&manager->networksMap[1]);
    auto* beginNode = static_cast<NetworkMapNode*>(image.networksMap[0]);
    auto* root = static_cast<NetworkMapNode*>(image.networksMap[1]);
    const auto size = reinterpret_cast<std::uintptr_t>(image.networksMap[2]);
    if (!root) {
        if (size != 0 || beginNode != end)
            throw std::invalid_argument(message);
        return result;
    }
    struct Frame {
        NetworkMapNode* address;
        NetworkMapNode* parent;
        bool leftSpine;
        std::uint8_t phase;
        NetworkMapNode copy;
    };
    std::vector<Frame> stack;
    stack.push_back({root, end, true, 0, {}});
    std::size_t nodeCount = 0;
    const NetworkMapNode* leftmost = nullptr;
    while (!stack.empty()) {
        auto& frame = stack.back();
        if (frame.phase == 0) {
            if (nodeCount >= size || !ownedAllocations.insert(frame.address).second)
                throw std::invalid_argument(message);
            ++nodeCount;
            const void* keyBase = nullptr;
            if (!GuestPtr<const NetworkMapNode>(frame.address).CopyIn(frame.copy) ||
                frame.copy.parent != frame.parent ||
                !ResolveString(frame.copy.key, keyBase))
                throw std::invalid_argument(message);
            RecordOwnedAllocation(ownedAllocations, keyBase, message);
            frame.phase = 1;
            if (frame.copy.left) {
                stack.push_back({frame.copy.left, frame.address, frame.leftSpine, 0, {}});
                continue;
            }
            if (frame.leftSpine)
                leftmost = frame.address;
        }
        if (frame.phase == 1) {
            if (frame.copy.value)
                result.networksInOrder.push_back(frame.copy.value);
            frame.phase = 2;
            if (frame.copy.right) {
                stack.push_back({frame.copy.right, frame.address, false, 0, {}});
                continue;
            }
        }
        result.nodesPostOrder.push_back({frame.address, frame.copy.key});
        stack.pop_back();
    }
    if (nodeCount != size || leftmost != beginNode)
        throw std::invalid_argument(message);
    return result;
}

std::size_t ValidateNetworksVector(const WebRtcNetworkManagerBase& image,
                                   std::unordered_set<const void*>& ownedAllocations, const char* message) {
    const auto begin = reinterpret_cast<std::uintptr_t>(image.networksBegin);
    const auto end = reinterpret_cast<std::uintptr_t>(image.networksEnd);
    const auto capacity = reinterpret_cast<std::uintptr_t>(image.networksCapacity);
    if (!begin) {
        if (end != 0 || capacity != 0)
            throw std::invalid_argument(message);
        return 0;
    }
    if (end < begin || capacity < end ||
        begin % alignof(WebRtcNetwork*) != 0 ||
        (end - begin) % sizeof(WebRtcNetwork*) != 0 ||
        (capacity - begin) % sizeof(WebRtcNetwork*) != 0)
        throw std::invalid_argument(message);
    const std::size_t capacityBytes = capacity - begin;
    const void* vectorBase = nullptr;
    if (!ResolveAllocation(image.networksBegin, capacityBytes, vectorBase))
        throw std::invalid_argument(message);
    RecordOwnedAllocation(ownedAllocations, vectorBase, message);
    return capacityBytes;
}

void APS5_VABI NetworkManagerBaseCompleteDestructor(void* object) {
    constexpr const char* message = "rtc::NetworkManagerBase::~NetworkManagerBase requires a valid object";
    auto* manager = static_cast<WebRtcNetworkManagerBase*>(object);
    if (!manager)
        throw std::invalid_argument(message);
    WebRtcNetworkManagerBase image{};
    if (!GuestBytes(manager).CopyIn(&image, ConstructedBytes) || !GuestWritable_nid_no_patch(manager, ConstructedBytes))
        throw std::invalid_argument(message);
    std::unordered_set<const void*> ownedAllocations;
    const ValidatedNetworkMap validatedMap = ValidateNetworkMap(manager, image, ownedAllocations, message);
    const std::size_t networkCapacityBytes = ValidateNetworksVector(image, ownedAllocations, message);
    const auto checkOwnedNetwork = [&](WebRtcNetwork* network) {
        if (!network)
            return;
        RecordOwnedAllocation(ownedAllocations, network, message);
        const WebRtcNetworkAllocations allocations = WebRtcNetworkValidate(network);
        RecordOwnedAllocation(ownedAllocations, allocations.addresses, message);
        RecordOwnedAllocation(ownedAllocations, allocations.key, message);
        RecordOwnedAllocation(ownedAllocations, allocations.description, message);
        RecordOwnedAllocation(ownedAllocations, allocations.name, message);
    };
    for (WebRtcNetwork* network : validatedMap.networksInOrder)
        checkOwnedNetwork(network);
    checkOwnedNetwork(image.ipv6AnyAddressNetwork);
    checkOwnedNetwork(image.ipv4AnyAddressNetwork);
    WebRtcSigslotCheckSignal(&manager->signalError);
    WebRtcSigslotCheckSignal(&manager->signalNetworksChanged);

    ResetNetworkManagerBaseVtables(manager);

    void* emptyMap[3]{&manager->networksMap[1], nullptr, nullptr};
    if (!GuestBytes(manager->networksMap).CopyOut(emptyMap, sizeof(emptyMap)))
        throw std::invalid_argument(message);

    if (image.networksBegin) {
        WebRtcNetwork** emptyVector[3]{nullptr, nullptr, nullptr};
        if (!GuestBytes(&manager->networksBegin).CopyOut(emptyVector, sizeof(emptyVector)))
            throw std::invalid_argument(message);
    }

    WebRtcNetwork* const nullNetwork = nullptr;
    if (image.ipv6AnyAddressNetwork) {
        if (!GuestPtr<WebRtcNetwork*>(&manager->ipv6AnyAddressNetwork).CopyOut(nullNetwork))
            throw std::invalid_argument(message);
    }
    if (image.ipv4AnyAddressNetwork) {
        if (!GuestPtr<WebRtcNetwork*>(&manager->ipv4AnyAddressNetwork).CopyOut(nullNetwork))
            throw std::invalid_argument(message);
    }

    for (WebRtcNetwork* network : validatedMap.networksInOrder)
        DestroyNetwork(network);
    if (image.ipv6AnyAddressNetwork)
        DestroyNetwork(image.ipv6AnyAddressNetwork);
    if (image.ipv4AnyAddressNetwork)
        DestroyNetwork(image.ipv4AnyAddressNetwork);

    for (const auto& node : validatedMap.nodesPostOrder) {
        ReleaseString(node.key);
        _ZdlPv_nid_postfix(node.address);
    }

    if (image.networksBegin)
        GuestStringStorage::Deallocate(image.networksBegin, networkCapacityBytes);

    WebRtcSigslotDestroySignal(&manager->signalError);
    WebRtcSigslotDestroySignal(&manager->signalNetworksChanged);
}

void APS5_VABI NetworkManagerBaseDeletingDestructor(void*) {
    NotImplemented_nid_no_patch(__func__);
}

void APS5_VABI NetworkManagerBaseThunkCompleteDestructor(void*) {
    NotImplemented_nid_no_patch(__func__);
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
    -static_cast<std::intptr_t>(offsetof(WebRtcNetworkManagerBase, mdnsResponderProviderVTable)),
    nullptr,
    {
        reinterpret_cast<void*>(&NetworkManagerBaseThunkCompleteDestructor),
        reinterpret_cast<void*>(&NetworkManagerBaseThunkDeletingDestructor),
        reinterpret_cast<void*>(&_ZThn8_NK3rtc14NetworkManager16GetMdnsResponderEv_nid_postfix),
    },
};

void ResetNetworkManagerBaseVtables(WebRtcNetworkManagerBase* manager) {
    const void* vtables[2]{VtableGroup.primary, VtableGroup.secondary};
    if (!GuestBytes(manager).CopyOut(vtables, sizeof(vtables)))
        throw std::invalid_argument("rtc::NetworkManagerBase::~NetworkManagerBase requires a valid object");
}

template <typename T>
T* Field(WebRtcNetworkManagerBase* manager, std::size_t offset) {
    return reinterpret_cast<T*>(reinterpret_cast<std::uintptr_t>(manager) + offset);
}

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
