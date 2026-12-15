/* Derived from api/peer_connection_interface.cc, api/peer_connection_interface.h, media/base/media_config.h, p2p/base/port_allocator.h, api/scoped_refptr.h, api/ref_counted_base.h and rtc_base/ref_counter.h@8d78f5de6c27b2c793039989ea381f1428fb0100 */
/*
 *  Copyright 2018 The WebRTC project authors. All Rights Reserved.
 *  Copyright 2012 The WebRTC project authors. All Rights Reserved.
 *  Copyright (c) 2018 The WebRTC project authors. All Rights Reserved.
 *  Copyright 2004 The WebRTC Project Authors. All rights reserved.
 *  Copyright 2011 The WebRTC Project Authors. All rights reserved.
 *  Copyright 2017 The WebRTC Project Authors. All rights reserved.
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

#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/GuestStringStorage.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <stdexcept>
#include <vector>

namespace {

constexpr std::int32_t IceTransportsAll = 3;
constexpr std::int32_t BundlePolicyBalanced = 0;
constexpr std::int32_t RtcpMuxPolicyRequire = 1;
constexpr std::int32_t DefaultMaxIpv6Networks = 5;
constexpr std::int32_t TcpCandidatePolicyEnabled = 0;
constexpr std::int32_t CandidateNetworkPolicyAll = 0;
constexpr std::int32_t AudioJitterBufferMaxPackets = 200;
constexpr std::int32_t Undefined = -1;
constexpr std::int32_t GatherOnce = 0;
constexpr std::int32_t VideoRtcpReportIntervalMs = 1000;
constexpr std::int32_t AudioRtcpReportIntervalMs = 5000;
constexpr std::int32_t NoPrune = 0;
constexpr std::int32_t SdpSemanticsUnifiedPlan = 1;
constexpr std::int32_t VpnPreferenceDefault = 0;

constexpr const char* ConstructorMessage = "RTCConfiguration constructor requires a writable object";
constexpr const char* DestructorMessage = "RTCConfiguration destructor requires a valid object";

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() { errno = savedErrno; }
};

WebRtcRtcConfiguration DefaultConfiguration() {
    WebRtcRtcConfiguration configuration;
    std::memset(&configuration, 0, sizeof(configuration));
    configuration.type = IceTransportsAll;
    configuration.bundlePolicy = BundlePolicyBalanced;
    configuration.rtcpMuxPolicy = RtcpMuxPolicyRequire;
    configuration.maxIpv6Networks = DefaultMaxIpv6Networks;
    configuration.tcpCandidatePolicy = TcpCandidatePolicyEnabled;
    configuration.candidateNetworkPolicy = CandidateNetworkPolicyAll;
    configuration.audioJitterBufferMaxPackets = AudioJitterBufferMaxPackets;
    configuration.iceConnectionReceivingTimeout = Undefined;
    configuration.iceBackupCandidatePairPingInterval = Undefined;
    configuration.continualGatheringPolicy = GatherOnce;
    configuration.mediaConfig.enableDscp = true;
    configuration.mediaConfig.video.enableCpuAdaptation = true;
    configuration.mediaConfig.video.enablePrerendererSmoothing = true;
    configuration.mediaConfig.video.rtcpReportIntervalMs = VideoRtcpReportIntervalMs;
    configuration.mediaConfig.audio.rtcpReportIntervalMs = AudioRtcpReportIntervalMs;
    configuration.turnPortPrunePolicy = NoPrune;
    configuration.redetermineRoleOnIceRestart = true;
    configuration.sdpSemantics = SdpSemanticsUnifiedPlan;
    configuration.offerExtmapAllowMixed = true;
    configuration.turnLoggingId.capacity = WebRtcGuestStringInlineCapacity;
    configuration.vpnPreference = VpnPreferenceDefault;
    return configuration;
}

template<typename TElement>
std::size_t ElementCount(TElement* begin, TElement* end, TElement* capacityEnd) {
    const auto first = reinterpret_cast<std::uintptr_t>(begin);
    const auto last = reinterpret_cast<std::uintptr_t>(end);
    const auto capacity = reinterpret_cast<std::uintptr_t>(capacityEnd);
    if (last < first || capacity < last || (!first && capacity) || first % alignof(TElement) ||
        (last - first) % sizeof(TElement) || (capacity - first) % sizeof(TElement))
        throw std::invalid_argument(DestructorMessage);
    return static_cast<std::size_t>((last - first) / sizeof(TElement));
}

void ValidateAllocation(const void* storage, std::size_t bytes) {
    if (!storage || bytes < GuestStringStorage::LargeAllocation)
        return;
    void* raw = nullptr;
    if (!GuestCopyIn_nid_no_patch(&raw, static_cast<const void* const*>(storage) - 1, sizeof(raw)) || !raw)
        throw std::invalid_argument(DestructorMessage);
}

template<typename TVector>
std::size_t ValidateVector(const TVector& vector) {
    const std::size_t count = ElementCount(vector.begin, vector.end, vector.capacityEnd);
    ValidateAllocation(vector.begin, static_cast<std::size_t>(vector.capacityEnd - vector.begin) * sizeof(*vector.begin));
    return count;
}

template<typename TElement>
void ReleaseStorage(TElement* begin, TElement* capacityEnd) {
    if (begin)
        GuestStringStorage::Deallocate(begin, static_cast<std::size_t>(capacityEnd - begin) * sizeof(TElement));
}

void ValidateString(const WebRtcGuestString& string) {
    if (string.capacity < WebRtcGuestStringInlineCapacity || string.size > string.capacity ||
        (string.capacity > WebRtcGuestStringInlineCapacity && !string.pointer) ||
        string.capacity == std::numeric_limits<std::uint64_t>::max())
        throw std::invalid_argument(DestructorMessage);
    if (string.capacity > WebRtcGuestStringInlineCapacity)
        ValidateAllocation(string.pointer, string.capacity + 1);
}

bool Writable(void* pointer, std::size_t bytes) {
    const GuestArena::HostWrite guard(pointer, bytes);
    return guard.Open() && GuestWritable_nid_no_patch(pointer, bytes);
}

class HeldWrite {
public:
    HeldWrite() = default;
    HeldWrite(HeldWrite&&) = default;
    HeldWrite& operator=(HeldWrite&&) = delete;
    ~HeldWrite() { Close(); }

    bool Open(void* pointer, std::size_t bytes) {
        guard = std::make_unique<GuestArena::HostWrite>(pointer, bytes);
        return guard->Open() && GuestWritable_nid_no_patch(pointer, bytes);
    }

    void Close() {
        const ErrnoGuard kept;
        guard.reset();
    }

private:
    std::unique_ptr<GuestArena::HostWrite> guard;
};

struct HeldCertificate {
    WebRtcRtcCertificate* certificate = nullptr;
    HeldWrite write;
};

void ValidateStrings(const WebRtcGuestStringVector& strings) {
    const std::size_t count = ValidateVector(strings);
    if (count && !Writable(strings.begin, count * sizeof(WebRtcGuestString)))
        throw std::invalid_argument(DestructorMessage);
    for (std::size_t index = 0; index < count; ++index) {
        WebRtcGuestString string{};
        if (!GuestCopyIn_nid_no_patch(&string, strings.begin + index, sizeof(string)))
            throw std::invalid_argument(DestructorMessage);
        ValidateString(string);
    }
}

std::size_t ValidateServers(const WebRtcIceServerVector& servers, HeldWrite& write) {
    const std::size_t count = ValidateVector(servers);
    if (count && !write.Open(servers.begin, count * sizeof(WebRtcIceServer)))
        throw std::invalid_argument(DestructorMessage);
    for (std::size_t index = 0; index < count; ++index) {
        WebRtcIceServer server{};
        if (!GuestCopyIn_nid_no_patch(&server, servers.begin + index, sizeof(server)))
            throw std::invalid_argument(DestructorMessage);
        ValidateString(server.uri);
        ValidateStrings(server.urls);
        ValidateString(server.username);
        ValidateString(server.password);
        ValidateString(server.hostname);
        ValidateStrings(server.tlsAlpnProtocols);
        ValidateStrings(server.tlsEllipticCurves);
    }
    return count;
}

void ReadCertificates(const WebRtcRtcCertificateVector& certificates, std::vector<HeldCertificate>& found) {
    const std::size_t count = ValidateVector(certificates);
    for (std::size_t index = 0; index < count; ++index) {
        WebRtcRtcCertificate* certificate = nullptr;
        if (!GuestCopyIn_nid_no_patch(&certificate, certificates.begin + index, sizeof(certificate)))
            throw std::invalid_argument(DestructorMessage);
        HeldCertificate& held = found.emplace_back();
        held.certificate = certificate;
        if (certificate && (reinterpret_cast<std::uintptr_t>(certificate) % alignof(WebRtcRtcCertificate) ||
                            !held.write.Open(certificate, sizeof(*certificate))))
            throw std::invalid_argument(DestructorMessage);
    }
}

void ReleaseCertificate(HeldCertificate& held) {
    WebRtcRtcCertificate* const certificate = held.certificate;
    if (!certificate)
        return;
    const bool last = std::atomic_ref<std::int32_t>(certificate->refCount).fetch_sub(1, std::memory_order_acq_rel) == 1;
    held.write.Close();
    if (!last)
        return;
    _ZN3rtc14RTCCertificateD1Ev_nid_postfix(certificate);
    _ZdlPv_nid_postfix(certificate);
}

}

extern "C" {

void APS5_VABI _ZN6webrtc23PeerConnectionInterface16RTCConfigurationC1Ev_nid_postfix(WebRtcRtcConfiguration* configuration) {
    if (!configuration)
        throw std::invalid_argument(ConstructorMessage);
    const WebRtcRtcConfiguration defaults = DefaultConfiguration();
    ErrnoGuard guard;
    if (!GuestCopyOut_nid_no_patch(configuration, &defaults, sizeof(defaults)))
        throw std::invalid_argument(ConstructorMessage);
}

void APS5_VABI _ZN6webrtc23PeerConnectionInterface16RTCConfigurationD1Ev_nid_postfix(WebRtcRtcConfiguration* configuration) {
    if (!configuration)
        throw std::invalid_argument(DestructorMessage);
    WebRtcRtcConfiguration local{};
    HeldWrite servers;
    std::vector<HeldCertificate> certificates;
    std::size_t serverCount = 0;
    {
        ErrnoGuard guard;
        if (!GuestCopyIn_nid_no_patch(&local, configuration, sizeof(local)))
            throw std::invalid_argument(DestructorMessage);
        serverCount = ValidateServers(local.servers, servers);
        ReadCertificates(local.certificates, certificates);
        ValidateString(local.turnLoggingId);
        ValidateVector(local.vpnList);
    }
    ReleaseStorage(local.vpnList.begin, local.vpnList.capacityEnd);
    if (local.turnLoggingId.capacity > WebRtcGuestStringInlineCapacity)
        GuestStringStorage::Deallocate(local.turnLoggingId.pointer, local.turnLoggingId.capacity + 1);
    for (auto certificate = certificates.rbegin(); certificate != certificates.rend(); ++certificate)
        ReleaseCertificate(*certificate);
    ReleaseStorage(local.certificates.begin, local.certificates.capacityEnd);
    for (std::size_t index = serverCount; index > 0; --index)
        _ZN6webrtc23PeerConnectionInterface9IceServerD1Ev_nid_postfix(local.servers.begin + index - 1);
    servers.Close();
    ReleaseStorage(local.servers.begin, local.servers.capacityEnd);
}

}
