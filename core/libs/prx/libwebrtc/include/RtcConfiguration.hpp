#pragma once

#include "prx/libwebrtc/include/AudioOptions.hpp"
#include "prx/libwebrtc/include/CallConfig.hpp"
#include "prx/libwebrtc/include/CryptoOptions.hpp"
#include "prx/libwebrtc/include/GuestString.hpp"
#include "prx/libwebrtc/include/IceServer.hpp"
#include "prx/libwebrtc/include/IpAddress.hpp"
#include "prx/libwebrtc/include/RtcCertificate.hpp"

#include <cstddef>
#include <cstdint>

struct WebRtcIceServerVector {
    WebRtcIceServer* begin;
    WebRtcIceServer* end;
    WebRtcIceServer* capacityEnd;
};

struct WebRtcRtcCertificateVector {
    WebRtcRtcCertificate** begin;
    WebRtcRtcCertificate** end;
    WebRtcRtcCertificate** capacityEnd;
};

struct WebRtcNetworkMask {
    WebRtcIpAddress address;
    std::int32_t prefixLength;
};

struct WebRtcNetworkMaskVector {
    WebRtcNetworkMask* begin;
    WebRtcNetworkMask* end;
    WebRtcNetworkMask* capacityEnd;
};

struct WebRtcMediaConfigVideo {
    bool enableCpuAdaptation;
    bool suspendBelowMinBitrate;
    bool enablePrerendererSmoothing;
    bool periodicAlrBandwidthProbing;
    bool experimentCpuLoadEstimator;
    std::int32_t rtcpReportIntervalMs;
    bool enableSendPacketBatching;
};

struct WebRtcMediaConfigAudio {
    std::int32_t rtcpReportIntervalMs;
};

struct WebRtcMediaConfig {
    bool enableDscp;
    bool statsTimestampWithEnvironmentClock;
    WebRtcMediaConfigVideo video;
    WebRtcMediaConfigAudio audio;
};

struct WebRtcOptionalCryptoOptions {
    WebRtcCryptoOptions value;
    bool engaged;
};

struct WebRtcPortAllocatorConfig {
    std::int32_t minPort;
    std::int32_t maxPort;
    std::uint32_t flags;
};

struct WebRtcRtcConfiguration {
    WebRtcIceServerVector servers;
    std::int32_t type;
    std::int32_t bundlePolicy;
    std::int32_t rtcpMuxPolicy;
    WebRtcRtcCertificateVector certificates;
    std::int32_t iceCandidatePoolSize;
    bool disableIpv6OnWifi;
    std::int32_t maxIpv6Networks;
    bool disableLinkLocalNetworks;
    WebRtcOptionalInt screencastMinBitrate;
    std::int32_t tcpCandidatePolicy;
    std::int32_t candidateNetworkPolicy;
    std::int32_t audioJitterBufferMaxPackets;
    bool audioJitterBufferFastAccelerate;
    std::int32_t audioJitterBufferMinDelayMs;
    std::int32_t iceConnectionReceivingTimeout;
    std::int32_t iceBackupCandidatePairPingInterval;
    std::int32_t continualGatheringPolicy;
    bool prioritizeMostLikelyIceCandidatePairs;
    WebRtcMediaConfig mediaConfig;
    bool pruneTurnPorts;
    std::int32_t turnPortPrunePolicy;
    bool presumeWritableWhenFullyRelayed;
    bool enableIceRenomination;
    bool redetermineRoleOnIceRestart;
    bool surfaceIceCandidatesOnIceTransportTypeChanged;
    WebRtcOptionalInt iceCheckIntervalStrongConnectivity;
    WebRtcOptionalInt iceCheckIntervalWeakConnectivity;
    WebRtcOptionalInt iceCheckMinInterval;
    WebRtcOptionalInt iceUnwritableTimeout;
    WebRtcOptionalInt iceUnwritableMinChecks;
    WebRtcOptionalInt iceInactiveTimeout;
    WebRtcOptionalInt stunCandidateKeepaliveInterval;
    void* turnCustomizer;
    WebRtcOptionalInt networkPreference;
    std::int32_t sdpSemantics;
    bool activeResetSrtpParams;
    WebRtcOptionalCryptoOptions cryptoOptions;
    bool offerExtmapAllowMixed;
    WebRtcGuestString turnLoggingId;
    bool enableImplicitRollback;
    WebRtcOptionalInt reportUsagePatternDelayMs;
    WebRtcOptionalInt stableWritableConnectionPingIntervalMs;
    std::int32_t vpnPreference;
    WebRtcNetworkMaskVector vpnList;
    WebRtcPortAllocatorConfig portAllocatorConfig;
    WebRtcOptionalTimeDelta pacerBurstInterval;
};

static_assert(sizeof(WebRtcOptionalInt) == 8);
static_assert(offsetof(WebRtcOptionalInt, engaged) == 4);
static_assert(sizeof(WebRtcIceServerVector) == 24);
static_assert(sizeof(WebRtcRtcCertificateVector) == 24);
static_assert(sizeof(WebRtcNetworkMask) == 40);
static_assert(offsetof(WebRtcNetworkMask, prefixLength) == 32);
static_assert(sizeof(WebRtcNetworkMaskVector) == 24);
static_assert(sizeof(WebRtcMediaConfigVideo) == 16);
static_assert(offsetof(WebRtcMediaConfigVideo, experimentCpuLoadEstimator) == 4);
static_assert(offsetof(WebRtcMediaConfigVideo, rtcpReportIntervalMs) == 8);
static_assert(offsetof(WebRtcMediaConfigVideo, enableSendPacketBatching) == 12);
static_assert(sizeof(WebRtcMediaConfig) == 24);
static_assert(offsetof(WebRtcMediaConfig, statsTimestampWithEnvironmentClock) == 1);
static_assert(offsetof(WebRtcMediaConfig, video) == 4);
static_assert(offsetof(WebRtcMediaConfig, audio) == 20);
static_assert(sizeof(WebRtcOptionalCryptoOptions) == 6);
static_assert(offsetof(WebRtcOptionalCryptoOptions, engaged) == 5);
static_assert(sizeof(WebRtcPortAllocatorConfig) == 12);
static_assert(sizeof(WebRtcRtcConfiguration) == 368);
static_assert(offsetof(WebRtcRtcConfiguration, type) == 24);
static_assert(offsetof(WebRtcRtcConfiguration, bundlePolicy) == 28);
static_assert(offsetof(WebRtcRtcConfiguration, rtcpMuxPolicy) == 32);
static_assert(offsetof(WebRtcRtcConfiguration, certificates) == 40);
static_assert(offsetof(WebRtcRtcConfiguration, iceCandidatePoolSize) == 64);
static_assert(offsetof(WebRtcRtcConfiguration, disableIpv6OnWifi) == 68);
static_assert(offsetof(WebRtcRtcConfiguration, maxIpv6Networks) == 72);
static_assert(offsetof(WebRtcRtcConfiguration, disableLinkLocalNetworks) == 76);
static_assert(offsetof(WebRtcRtcConfiguration, screencastMinBitrate) == 80);
static_assert(offsetof(WebRtcRtcConfiguration, tcpCandidatePolicy) == 88);
static_assert(offsetof(WebRtcRtcConfiguration, candidateNetworkPolicy) == 92);
static_assert(offsetof(WebRtcRtcConfiguration, audioJitterBufferMaxPackets) == 96);
static_assert(offsetof(WebRtcRtcConfiguration, audioJitterBufferFastAccelerate) == 100);
static_assert(offsetof(WebRtcRtcConfiguration, audioJitterBufferMinDelayMs) == 104);
static_assert(offsetof(WebRtcRtcConfiguration, iceConnectionReceivingTimeout) == 108);
static_assert(offsetof(WebRtcRtcConfiguration, iceBackupCandidatePairPingInterval) == 112);
static_assert(offsetof(WebRtcRtcConfiguration, continualGatheringPolicy) == 116);
static_assert(offsetof(WebRtcRtcConfiguration, prioritizeMostLikelyIceCandidatePairs) == 120);
static_assert(offsetof(WebRtcRtcConfiguration, mediaConfig) == 124);
static_assert(offsetof(WebRtcRtcConfiguration, pruneTurnPorts) == 148);
static_assert(offsetof(WebRtcRtcConfiguration, turnPortPrunePolicy) == 152);
static_assert(offsetof(WebRtcRtcConfiguration, presumeWritableWhenFullyRelayed) == 156);
static_assert(offsetof(WebRtcRtcConfiguration, enableIceRenomination) == 157);
static_assert(offsetof(WebRtcRtcConfiguration, redetermineRoleOnIceRestart) == 158);
static_assert(offsetof(WebRtcRtcConfiguration, surfaceIceCandidatesOnIceTransportTypeChanged) == 159);
static_assert(offsetof(WebRtcRtcConfiguration, iceCheckIntervalStrongConnectivity) == 160);
static_assert(offsetof(WebRtcRtcConfiguration, iceCheckIntervalWeakConnectivity) == 168);
static_assert(offsetof(WebRtcRtcConfiguration, iceCheckMinInterval) == 176);
static_assert(offsetof(WebRtcRtcConfiguration, iceUnwritableTimeout) == 184);
static_assert(offsetof(WebRtcRtcConfiguration, iceUnwritableMinChecks) == 192);
static_assert(offsetof(WebRtcRtcConfiguration, iceInactiveTimeout) == 200);
static_assert(offsetof(WebRtcRtcConfiguration, stunCandidateKeepaliveInterval) == 208);
static_assert(offsetof(WebRtcRtcConfiguration, turnCustomizer) == 216);
static_assert(offsetof(WebRtcRtcConfiguration, networkPreference) == 224);
static_assert(offsetof(WebRtcRtcConfiguration, sdpSemantics) == 232);
static_assert(offsetof(WebRtcRtcConfiguration, activeResetSrtpParams) == 236);
static_assert(offsetof(WebRtcRtcConfiguration, cryptoOptions) == 237);
static_assert(offsetof(WebRtcRtcConfiguration, offerExtmapAllowMixed) == 243);
static_assert(offsetof(WebRtcRtcConfiguration, turnLoggingId) == 248);
static_assert(offsetof(WebRtcRtcConfiguration, enableImplicitRollback) == 288);
static_assert(offsetof(WebRtcRtcConfiguration, reportUsagePatternDelayMs) == 292);
static_assert(offsetof(WebRtcRtcConfiguration, stableWritableConnectionPingIntervalMs) == 300);
static_assert(offsetof(WebRtcRtcConfiguration, vpnPreference) == 308);
static_assert(offsetof(WebRtcRtcConfiguration, vpnList) == 312);
static_assert(offsetof(WebRtcRtcConfiguration, portAllocatorConfig) == 336);
static_assert(offsetof(WebRtcRtcConfiguration, pacerBurstInterval) == 352);
