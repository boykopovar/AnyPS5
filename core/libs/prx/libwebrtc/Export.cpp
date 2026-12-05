#include "prx/libwebrtc/include/Api.hpp"
#include <charconv>
#include <cerrno>
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <stdexcept>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libkernel/include/Api.hpp"

namespace {

constexpr int GuestClockMonotonic = 4;
constexpr std::int64_t NanosecondsPerSecond = 1000000000;

struct RtcThreadState {
    std::uint8_t reserved[0x64];
    std::uint32_t isQuitting;
    void* socketServer;
};

static_assert(offsetof(RtcThreadState, isQuitting) == 0x64);
static_assert(offsetof(RtcThreadState, socketServer) == 0x68);

void* ReadRtcThreadSocketServer(const void* thread) {
    if (thread == nullptr) throw std::invalid_argument("rtc::Thread::socketserver: null thread");
    void* socketServer = nullptr;
    const auto* field = static_cast<const std::uint8_t*>(thread) + offsetof(RtcThreadState, socketServer);
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&socketServer, field, sizeof(socketServer));
    errno = savedErrno;
    if (!copied) throw std::invalid_argument("rtc::Thread::socketserver: unreadable socket server");
    return socketServer;
}

std::uint32_t ReadRtcThreadState(const void* thread) {
    if (thread == nullptr) throw std::invalid_argument("rtc::Thread::IsQuitting: null thread");
    std::uint32_t state = 0;
    const auto* field = static_cast<const std::uint8_t*>(thread) + offsetof(RtcThreadState, isQuitting);
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&state, field, sizeof(state));
    errno = savedErrno;
    if (!copied) throw std::invalid_argument("rtc::Thread::IsQuitting: unreadable thread state");
    return state;
}

void WriteRtcThreadState(void* thread, std::uint32_t state) {
    if (thread == nullptr) throw std::invalid_argument("rtc::Thread::Restart: null thread");
    auto* field = static_cast<std::uint8_t*>(thread) + offsetof(RtcThreadState, isQuitting);
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(field, &state, sizeof(state));
    errno = savedErrno;
    if (!copied) throw std::invalid_argument("rtc::Thread::Restart: unwritable thread state");
}

std::int64_t TimeNanos() {
    KernelTimespec now{};
    if (clock_gettime_nid_postfix(GuestClockMonotonic, &now) != 0) throw std::runtime_error("rtc::TimeNanos: clock_gettime(CLOCK_MONOTONIC) failed");
    return NanosecondsPerSecond * now.tv_sec + now.tv_nsec;
}

}

extern "C" {

APS5_EXPORT("kSchJ+SgltQ", libwebrtcUnknown00);
int APS5_VABI libwebrtcUnknown00(void) {
    NotImplemented_nid_no_patch("kSchJ+SgltQ");
    return 0;
}

APS5_EXPORT("Bq9Waszdevs", libwebrtcUnknown01);
int APS5_VABI libwebrtcUnknown01(void) {
    NotImplemented_nid_no_patch("Bq9Waszdevs");
    return 0;
}

int APS5_VABI _ZN6webrtc11EnableMediaERNS_33PeerConnectionFactoryDependenciesE_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN6webrtc4Call6CreateB8__sce_v2ENS_10CallConfigE_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN4absl16EqualsIgnoreCaseENSt8__sce_v217basic_string_viewIcNS0_11char_traitsIcEEEES4__nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

char* APS5_VABI _ZN4absl16numbers_internal15FastIntToBufferEiPc_nid_postfix(int value, char* buffer) {
    if (!buffer)
        throw std::invalid_argument("FastIntToBuffer requires a buffer");
    char staged[16]{};
    char* digits = staged;
    std::uint32_t magnitude = static_cast<std::uint32_t>(value);
    if (value < 0) {
        *digits++ = '-';
        magnitude = 0u - magnitude;
    }
    const bool padded = magnitude >= 10u && magnitude < 100000000u;
    if (padded) std::memset(digits, 0, 8);
    char* const end = std::to_chars(digits, digits + 10, magnitude).ptr;
    *end = '\0';
    const auto length = static_cast<std::size_t>(end - staged);
    const auto paddedLength = static_cast<std::size_t>(digits - staged) + (padded ? 8u : 0u);
    const auto bytes = length + 1 > paddedLength ? length + 1 : paddedLength;
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(buffer, staged, bytes);
    errno = savedErrno;
    if (!copied) throw std::invalid_argument("FastIntToBuffer requires a writable buffer");
    return buffer + length;
}

int APS5_VABI _ZN6webrtc34CreateModularPeerConnectionFactoryENS_33PeerConnectionFactoryDependenciesE_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZNK6webrtc18EnvironmentFactory6CreateEv_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN7cricket18BasicPortAllocatorC1EPN3rtc14NetworkManagerEPNS1_19PacketSocketFactoryEPN6webrtc14TurnCustomizerEPNS_25RelayPortFactoryInterfaceEPKNS6_15FieldTrialsViewE_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN6webrtc23PeerConnectionInterface16RTCConfigurationC1Ev_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN6webrtc23PeerConnectionInterface16RTCConfigurationD1Ev_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN7cricket17MediaTypeToStringB8__sce_v2ENS_9MediaTypeE_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZNK7cricket9Candidate16ToStringInternalB8__sce_v2Eb_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

std::int64_t APS5_VABI _ZN3rtc10TimeMillisEv_nid_postfix() {
    return TimeNanos() / 1000000;
}

int APS5_VABI _ZNK3rtc9IPAddress8ToStringB8__sce_v2Ev_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

std::int64_t APS5_VABI _ZN3rtc10TimeMicrosEv_nid_postfix() {
    return TimeNanos() / 1000;
}

int APS5_VABI _ZNK6webrtc14RTCStatsReport6ToJsonB8__sce_v2Ev_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN6webrtc24CreateSessionDescriptionENS_7SdpTypeERKNSt8__sce_v212basic_stringIcNS1_11char_traitsIcEENS1_9allocatorIcEEEE_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN3rtc25string_to_number_internal11ParseSignedENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEEi_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZNK7cricket5Codec8GetParamERKNSt8__sce_v212basic_stringIcNS1_11char_traitsIcEENS1_9allocatorIcEEEEPS7__nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN3rtc8tokenizeENSt8__sce_v217basic_string_viewIcNS0_11char_traitsIcEEEEcPNS0_6vectorINS0_12basic_stringIcS3_NS0_9allocatorIcEEEENS7_IS9_EEEE_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN3rtc25string_to_number_internal18ParseFloatingPointIfEENSt8__sce_v28optionalIT_EENS2_17basic_string_viewIcNS2_11char_traitsIcEEEE_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN6webrtc12RtpExtensionC1ENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEEi_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN3rtc15CurrentThreadIdEv_nid_postfix(void) {
    return scePthreadGetthreadid();
}

int APS5_VABI _ZNK6webrtc16VideoFrameBuffer22storage_representationB8__sce_v2Ev_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

const void* APS5_VABI _ZNK6webrtc16VideoFrameBuffer7GetI420Ev_nid_postfix(const void*) {
    return nullptr;
}

int APS5_VABI _ZN3rtc7LogSink12OnLogMessageERKNSt8__sce_v212basic_stringIcNS1_11char_traitsIcEENS1_9allocatorIcEEEENS_15LoggingSeverityEPKc_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN3rtc7LogSink12OnLogMessageENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEENS_15LoggingSeverityEPKc_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN3rtc7LogSink12OnLogMessageENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEENS_15LoggingSeverityE_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN3rtc7LogSink12OnLogMessageENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEE_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZNK3rtc13SocketAddress17ToSensitiveStringB8__sce_v2Ev_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN3rtc14ReceivedPacketC1ENS_9ArrayViewIKhLln4711EEERKNS_13SocketAddressENSt8__sce_v28optionalIN6webrtc9TimestampEEENS9_10EcnMarkingENS0_14DecryptionInfoE_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN6webrtc26H264ProfileLevelIdToStringB8__sce_v2ERKNS_18H264ProfileLevelIdE_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN6webrtc14SdpVideoFormatC1ERKNSt8__sce_v212basic_stringIcNS1_11char_traitsIcEENS1_9allocatorIcEEEERKNS1_3mapIS7_S7_NS1_4lessIS7_EENS5_INS1_4pairIS8_S7_EEEEEERKN4absl13InlinedVectorINS_15ScalabilityModeELm34ENS5_ISL_EEEE_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZNK6webrtc22VideoBitrateAllocation8ToStringB8__sce_v2Ev_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN3rtc14PlatformThread13SpawnJoinableENSt8__sce_v28functionIFvvEEENS1_17basic_string_viewIcNS1_11char_traitsIcEEEENS_16ThreadAttributesE_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN6webrtc24IceCandidateTypeToStringB8__sce_v2ENS_16IceCandidateTypeE_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN6webrtc11field_trial12FindFullNameENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEE_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN3rtc10SSLAdapter6CreateEPNS_6SocketE_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN3rtc25CreateDefaultSocketServerB8__sce_v2Ev_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN6webrtc16AsyncDnsResolverC1Ev_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN3rtc6Thread7SetNameENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEEPKv_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN3rtc6ThreadC2ENSt8__sce_v210unique_ptrINS_12SocketServerENS1_14default_deleteIS3_EEEE_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN3rtc6ThreadC2ENSt8__sce_v210unique_ptrINS_12SocketServerENS1_14default_deleteIS3_EEEEb_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

void* APS5_VABI _ZN3rtc6Thread12socketserverEv_nid_postfix(void* thread) {
    return ReadRtcThreadSocketServer(thread);
}

bool APS5_VABI _ZN3rtc6Thread10IsQuittingEv_nid_postfix(const void* thread) {
    return ReadRtcThreadState(thread) != 0;
}

void APS5_VABI _ZN3rtc6Thread7RestartEv_nid_postfix(void* thread) {
    WriteRtcThreadState(thread, 0);
}

int APS5_VABI _ZN3rtc6Thread6CreateB8__sce_v2Ev_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

APS5_EXPORT("IBOheohLw3g", libwebrtcUnknown33);
int APS5_VABI libwebrtcUnknown33(void) {
    NotImplemented_nid_no_patch("IBOheohLw3g");
    return 0;
}

int APS5_VABI _ZN6webrtc4rtcp14CompoundPacket6AppendENSt8__sce_v210unique_ptrINS0_10RtcpPacketENS2_14default_deleteIS4_EEEE_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN6webrtc4rtcp3PliC1Ev_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

void APS5_VABI _ZN6webrtc4rtcp3PliD1Ev_nid_postfix(void*) {}

int APS5_VABI _ZN6webrtc12AudioDecoder11ParseResultC1EjiNSt8__sce_v210unique_ptrINS0_17EncodedAudioFrameENS2_14default_deleteIS4_EEEE_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN6webrtc12AudioEncoder24ReclaimContainedEncodersB8__sce_v2Ev_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

bool APS5_VABI _ZN6webrtc12AudioEncoder25EnableAudioNetworkAdaptorERKNSt8__sce_v212basic_stringIcNS1_11char_traitsIcEENS1_9allocatorIcEEEEPNS_11RtcEventLogE_nid_postfix(WebRtcAudioEncoder*, const void*, void*) {
    return false;
}

void APS5_VABI _ZN6webrtc12AudioEncoder45OnReceivedUplinkRecoverablePacketLossFractionEf_nid_postfix(void*, float) {}

int APS5_VABI _ZN6webrtc14SdpAudioFormatC1ENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEEim_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN6webrtc14SdpAudioFormatC1ENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEEimRKNS1_3mapINS1_12basic_stringIcS4_NS1_9allocatorIcEEEESA_NS1_4lessISA_EENS8_INS1_4pairIKSA_SA_EEEEEE_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN6webrtc14SdpAudioFormatC1ENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEEimONS1_3mapINS1_12basic_stringIcS4_NS1_9allocatorIcEEEESA_NS1_4lessISA_EENS8_INS1_4pairIKSA_SA_EEEEEE_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

void APS5_VABI _ZN6webrtc13PacketOptionsD1Ev_nid_postfix(void*) {}

int APS5_VABI _ZN6webrtc11FileWrapper13OpenWriteOnlyENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEEPi_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN6webrtc17AudioDeviceModule6CreateENS0_10AudioLayerEPNS_16TaskQueueFactoryE_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN6webrtc17AudioDeviceBufferC1EPNS_16TaskQueueFactoryEb_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN6webrtc9WavReaderC1ENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEE_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

APS5_EXPORT("lQyI5UWffS8", libwebrtcUnknown43);
int APS5_VABI libwebrtcUnknown43(void) {
    NotImplemented_nid_no_patch("lQyI5UWffS8");
    return 0;
}

APS5_EXPORT("GMnT0UEJDZY", libwebrtcUnknown44);
int APS5_VABI libwebrtcUnknown44(void) {
    NotImplemented_nid_no_patch("GMnT0UEJDZY");
    return 0;
}

APS5_EXPORT("sGIEeW5HLOg", libwebrtcUnknown45);
int APS5_VABI libwebrtcUnknown45(void) {
    NotImplemented_nid_no_patch("sGIEeW5HLOg");
    return 0;
}

int APS5_VABI _ZNK3rtc7Network8ToStringB8__sce_v2Ev_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN3rtc14MakeNetworkKeyENSt8__sce_v217basic_string_viewIcNS0_11char_traitsIcEEEERKNS_9IPAddressEi_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN3rtc18NetworkManagerBase21GetAnyAddressNetworksB8__sce_v2Ev_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZNK3rtc18NetworkManagerBase11GetNetworksB8__sce_v2Ev_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN3rtc18NetworkManagerBase16MergeNetworkListENSt8__sce_v26vectorINS1_10unique_ptrINS_7NetworkENS1_14default_deleteIS4_EEEENS1_9allocatorIS7_EEEEPbPNS_14NetworkManager5StatsE_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN3rtc7NetworkC1ENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEES5_RKNS_9IPAddressEiNS_11AdapterTypeE_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN7cricket18AsyncStunTCPSocketC1EPN3rtc6SocketE_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN3rtc14AsyncTCPSocketC1EPNS_6SocketE_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN3rtc20AsyncTcpListenSocketC1ENSt8__sce_v210unique_ptrINS_6SocketENS1_14default_deleteIS3_EEEE_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN3rtc14AsyncSSLSocketC1EPNS_6SocketE_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN3rtc23RTCCertificateGenerator19GenerateCertificateERKNS_9KeyParamsERKNSt8__sce_v28optionalImEE_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN6webrtc22AudioReceiveStreamImpl22SetMinimumPlayoutDelayEi_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN6webrtc10AudioState6CreateERKNS0_6ConfigE_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN6webrtc14AudioMixerImpl6CreateEv_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN6webrtc29BuiltinAudioProcessingBuilder5BuildERKNS_11EnvironmentE_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN6webrtc32CreateBuiltinAudioDecoderFactoryEv_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

APS5_EXPORT("7OP9jmeBYaM", libwebrtcUnknown55);
int APS5_VABI libwebrtcUnknown55(void) {
    NotImplemented_nid_no_patch("7OP9jmeBYaM");
    return 0;
}

int APS5_VABI _ZN6webrtc18GetFormatParameterERKNS_14SdpAudioFormatENSt8__sce_v217basic_string_viewIcNS3_11char_traitsIcEEEE_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN6webrtc21ControllerManagerImpl6CreateENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEEmN3rtc9ArrayViewIKiLln4711EEEimiibb_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN6webrtc23AudioNetworkAdaptorImplC1ERKNS0_6ConfigENSt8__sce_v210unique_ptrINS_17ControllerManagerENS4_14default_deleteIS6_EEEENS5_INS_15DebugDumpWriterENS7_ISA_EEEE_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _ZN6webrtc32CreateBuiltinAudioEncoderFactoryEv_nid_postfix(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

APS5_EXPORT("e9ZbbX3j1iM", libwebrtcUnknown59);
int APS5_VABI libwebrtcUnknown59(void) {
    NotImplemented_nid_no_patch("e9ZbbX3j1iM");
    return 0;
}

}
