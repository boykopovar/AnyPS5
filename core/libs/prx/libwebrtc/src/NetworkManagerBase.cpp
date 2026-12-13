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
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestPtr.hpp"

#include <cstddef>
#include <cstdint>
#include <stdexcept>

namespace {

constexpr std::int32_t EnumerationAllowed = 0;
constexpr std::uint16_t FirstNetworkId = 1;
constexpr std::size_t ConstructedBytes = offsetof(WebRtcNetworkManagerBase, nextAvailableNetworkId) + sizeof(std::uint16_t);

void APS5_VABI NetworkManagerBaseCompleteDestructor(void*) {
    NotImplemented_nid_no_patch(__func__);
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

void APS5_VABI NetworkManagerBaseGetNetworks(void*, const void*) {
    NotImplemented_nid_no_patch(__func__);
}

void APS5_VABI NetworkManagerBaseGetAnyAddressNetworks(void*, void*) {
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
        reinterpret_cast<void*>(&NetworkManagerBaseGetNetworks),
        reinterpret_cast<void*>(&_ZNK3rtc18NetworkManagerBase22enumeration_permissionEv_nid_postfix),
        reinterpret_cast<void*>(&NetworkManagerBaseGetAnyAddressNetworks),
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

template <typename T>
T* Field(WebRtcNetworkManagerBase* manager, std::size_t offset) {
    return reinterpret_cast<T*>(reinterpret_cast<std::uintptr_t>(manager) + offset);
}

WebRtcIpAddress UnspecifiedAddress() {
    WebRtcIpAddress address{};
    address.family = WebRtcAfUnspec;
    return address;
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

}
