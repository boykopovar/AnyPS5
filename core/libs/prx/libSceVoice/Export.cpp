#include "prx/libSceVoice/include/Api.hpp"
#include <array>
#include <bit>
#include <cerrno>
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <cmath>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <string>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"

namespace {

constexpr std::int32_t PortInDevice = 0;
constexpr std::int32_t PortInPcm = 1;
constexpr std::int32_t PortInVoice = 2;
constexpr std::int32_t PortOutPcm = 3;
constexpr std::int32_t PortOutVoice = 4;
constexpr std::int32_t PortOutDevice = 5;
constexpr std::int32_t PortStateReady = 1;
constexpr int VoiceErrorNotInitialized = static_cast<int>(0x804E0801u);
constexpr auto NotInitialized = static_cast<std::int32_t>(0x804e0801u);
constexpr auto PortWithoutDevice = static_cast<std::int32_t>(0x804e0803u);
constexpr auto InvalidPort = static_cast<std::int32_t>(0x804e0804u);
constexpr auto InvalidArgument = static_cast<std::int32_t>(0x804e0805u);
constexpr auto PortNotFound = static_cast<std::int32_t>(0x804e0807u);
constexpr auto NeverStarted = static_cast<std::int32_t>(0x804e080au);
constexpr auto MemorySizeVersion = static_cast<std::int32_t>(0x804e080fu);
constexpr std::int32_t ThreadPriorityHighest = 256;
constexpr std::int32_t ThreadPriorityLowest = 767;
constexpr std::uint64_t ThreadAffinityAll = 0x1fff;

struct Port {
    std::int32_t type;
    float volume;
    std::uint32_t bitrate;
    std::uint16_t bufferSize;
    std::uint16_t frameSize;
    bool muted = false;
    bool paused = false;
};

struct Voice {
    std::mutex mutex;
    bool initialized = false;
    bool started = false;
    bool everStarted = false;
    std::int32_t appType = 0;
    bool mutedAll = false;
    std::array<std::uint32_t, 128> freeRing{};
    std::uint32_t freeHead = 0;
    std::uint32_t freeTail = 0;
    std::uint32_t freeCount = 0;
    std::array<Port, 128> ports{};
    std::array<std::uint64_t, 2> activePorts{};
    std::array<std::array<std::uint64_t, 2>, 128> connections{};
    float vadAdjustment[2] = {};
    float vadPvtAdjustment[4] = {};
    bool qaRecording = false;
};

Voice& State() {
    static Voice voice;
    return voice;
}

[[noreturn]] void Fail(const char* function, const std::string& why) {
    throw std::logic_error(std::string(function) + ": " + why);
}

template <typename T>
bool ReadGuest(const T* guest, T& local) {
    return GuestCopyIn_nid_no_patch(&local, guest, sizeof(local));
}

template <typename T>
bool WriteGuest(T* guest, const T& local) {
    return GuestCopyOut_nid_no_patch(guest, &local, sizeof(local));
}

bool IsThreadSetting(std::int32_t priority, std::uint64_t affinity) {
    return priority >= ThreadPriorityHighest && priority <= ThreadPriorityLowest && affinity != 0 && (affinity & ~ThreadAffinityAll) == 0;
}

bool IsActivePort(const Voice& voice, std::uint32_t id) {
    return id < 128 && (voice.activePorts[id >> 6] & (std::uint64_t{1} << (id & 63))) != 0;
}

Port* FindPort(Voice& voice, std::uint32_t id) {
    return IsActivePort(voice, id) ? &voice.ports[id] : nullptr;
}

Port& RequirePort(Voice& voice, std::uint32_t id, const char* function) {
    if (!voice.initialized) Fail(function, "library not initialized");
    auto* port = FindPort(voice, id);
    if (!port) Fail(function, "unknown port " + std::to_string(id));
    return *port;
}

bool IsInput(std::int32_t type) { return type == PortInDevice || type == PortInPcm || type == PortInVoice; }

bool VoiceFrame(std::int32_t bitrate, std::uint16_t& frameSize, std::uint16_t& frameDuration) {
    switch (bitrate) {
    case 3850: frameSize = 20; frameDuration = 40; return true;
    case 4650: frameSize = 24; frameDuration = 40; return true;
    case 5700: frameSize = 15; frameDuration = 20; return true;
    case 7300: frameSize = 19; frameDuration = 20; return true;
    case 11800: frameSize = 15; frameDuration = 10; return true;
    case 12200: frameSize = 16; frameDuration = 10; return true;
    case 14400: frameSize = 27; frameDuration = 15; return true;
    case 16000: frameSize = 20; frameDuration = 10; return true;
    case 22533: frameSize = 43; frameDuration = 15; return true;
    default: return false;
    }
}

}

extern "C" {

int APS5_VABI sceVoiceInit(const VoiceInitParam* param, std::int32_t version) {
    static_assert(offsetof(VoiceInitParam, app_type) == 0);
    auto& voice = State();
    std::lock_guard lock(voice.mutex);
    if (voice.initialized) return static_cast<std::int32_t>(0x804e0802u);
    if (!param || version != 100) return InvalidArgument;
    std::int32_t appType = 0;
    if (!ReadGuest(reinterpret_cast<const std::int32_t*>(param), appType)) return InvalidArgument;
    if (appType != 4 && appType != 0x08000000 && appType != 0x10000000 && appType != 0x20000000) return InvalidArgument;
    voice.appType = appType;
    voice.activePorts = {};
    voice.connections = {};
    for (std::uint32_t id = 0; id < 128; ++id) voice.freeRing[id] = id;
    voice.freeHead = 0;
    voice.freeTail = 0;
    voice.freeCount = 128;
    voice.initialized = true;
    return 0;
}

int APS5_VABI sceVoiceSetThreadsParams(const VoiceThreadsParams* params) {
    auto& voice = State();
    std::lock_guard lock(voice.mutex);
    if (!voice.initialized) return NotInitialized;
    if (!params) return InvalidArgument;
    if (voice.started) return static_cast<std::int32_t>(0x804e080bu);
    VoiceThreadsParams local{};
    if (!ReadGuest(params, local)) return InvalidArgument;
    if (local.mode == 0) return 0;
    if (local.mode != 1) return InvalidArgument;
    if (!IsThreadSetting(local.firstPriority, local.firstAffinity) || !IsThreadSetting(local.secondPriority, local.secondAffinity) || !IsThreadSetting(local.thirdPriority, local.thirdAffinity)) {
        Fail(__func__, "the result for a priority outside 256-767 or an affinity mask outside 0x1fff is unknown");
    }
    return 0;
}

int APS5_VABI sceVoiceStart(const VoiceStartParam* param) {
    auto& voice = State();
    std::lock_guard lock(voice.mutex);
    if (!voice.initialized) return NotInitialized;
    if (!param) return InvalidArgument;
    VoiceStartParam local{};
    if (!ReadGuest(param, local)) return InvalidArgument;
    if (!local.container) return InvalidArgument;
    if (voice.started) return 0;
    const std::uint32_t memorySize = voice.appType == 0x10000000 || voice.appType == 0x20000000 ? 0x40000 : 0xc0000;
    if (local.mem_size != memorySize) return static_cast<std::int32_t>(0x804e0806u);
    voice.started = true;
    voice.everStarted = true;
    return 0;
}

int APS5_VABI sceVoiceStop(void) {
    auto& voice = State();
    std::lock_guard lock(voice.mutex);
    if (!voice.initialized) return NotInitialized;
    voice.started = false;
    return 0;
}

int APS5_VABI sceVoiceEnd_nid_postfix(void) {
    auto& voice = State();
    std::lock_guard lock(voice.mutex);
    if (!voice.initialized) return NotInitialized;
    voice.activePorts = {};
    voice.connections = {};
    voice.freeHead = 0;
    voice.freeTail = 0;
    voice.freeCount = 0;
    voice.started = false;
    voice.everStarted = false;
    voice.appType = 0;
    voice.mutedAll = false;
    voice.initialized = false;
    return 0;
}

int APS5_VABI sceVoiceCreatePort(std::uint32_t* portId, const VoicePortParam* param) {
    auto& voice = State();
    std::lock_guard lock(voice.mutex);
    if (!voice.initialized) return NotInitialized;
    if (!portId || !param) return InvalidArgument;
    constexpr std::uint32_t NotCreated = 255;
    if (!WriteGuest(portId, NotCreated)) return InvalidArgument;
    VoicePortParam local{};
    if (!ReadGuest(param, local)) return InvalidArgument;
    std::uint16_t frameSize = 512;
    std::uint16_t frameDuration = 16;
    const auto type = local.port_type;
    if (type < PortInDevice || type > PortOutDevice) return InvalidArgument;
    if (type == PortInPcm || type == PortOutPcm) {
        if (local.pcmaudio.sample_rate != 16000 || local.pcmaudio.data_type != 0) return InvalidArgument;
    } else if (type == PortInVoice || type == PortOutVoice) {
        if (!VoiceFrame(local.voice.bitrate, frameSize, frameDuration)) return InvalidArgument;
    }
    constexpr auto resourceFull = static_cast<std::int32_t>(0x804e0808u);
    if (voice.freeCount == 0) return resourceFull;
    std::uint32_t count = 0;
    std::uint32_t pcmCount = 0;
    std::uint32_t pcmBytes = 0;
    for (std::size_t word = 0; word < voice.activePorts.size(); ++word) {
        for (std::uint64_t bits = voice.activePorts[word]; bits != 0; bits &= bits - 1) {
            const auto& port = voice.ports[(word << 6) | static_cast<std::size_t>(std::countr_zero(bits))];
            if (port.type == type) ++count;
            if (port.type == PortInPcm || port.type == PortOutPcm) {
                ++pcmCount;
                pcmBytes += 2u * port.bufferSize;
            }
        }
    }
    std::uint16_t bufferSize = 2048;
    if (type == PortInDevice || type == PortOutDevice) {
        const std::uint32_t limit = type == PortOutDevice && voice.appType == 4 ? 5 : 4;
        if (count == limit) return resourceFull;
        if (type == PortInDevice ? local.device.type != 0 : local.device.type != 2 && local.device.type != 14) return InvalidArgument;
        bufferSize = 4096;
    } else if (type == PortInPcm || type == PortOutPcm) {
        bufferSize = static_cast<std::uint16_t>(local.pcmaudio.buffer_size - local.pcmaudio.buffer_size % frameSize);
        if (bufferSize < 1024 || bufferSize > 64512) return InvalidArgument;
        if (type == PortInPcm && bufferSize / frameSize * frameDuration < local.threshold) return resourceFull;
        const std::uint32_t limit = voice.appType == 4 ? 128 : voice.appType == 0x08000000 ? 30 : 14;
        const std::uint32_t byteLimit = voice.appType == 4 || voice.appType == 0x08000000 ? 0x80000 : voice.appType == 0x10000000 ? 0x5000 : 0x10000;
        if (pcmCount == limit || pcmBytes + 2u * bufferSize > byteLimit) return resourceFull;
    } else {
        if (type == PortInVoice && bufferSize / frameSize * frameDuration < local.threshold) return resourceFull;
        const std::uint32_t limit = voice.appType == 4 ? 0 : type == PortOutVoice ? 4 : voice.appType == 0x20000000 ? 7 : 15;
        if (count == limit) return resourceFull;
    }
    const auto id = voice.freeRing[voice.freeHead];
    const bool voicePort = type == PortInVoice || type == PortOutVoice;
    if (!WriteGuest(portId, id)) return InvalidArgument;
    voice.ports[id] = Port{type, local.volume, voicePort ? static_cast<std::uint32_t>(local.voice.bitrate) : 0u, bufferSize, frameSize, local.mute != 0};
    voice.activePorts[id >> 6] |= std::uint64_t{1} << (id & 63);
    voice.freeHead = (voice.freeHead + 1u) & 127u;
    --voice.freeCount;
    return 0;
}

int APS5_VABI sceVoiceDeletePort(uint32_t port_id) {
    auto& voice = State();
    std::lock_guard lock(voice.mutex);
    if (!voice.initialized) return NotInitialized;
    if (port_id > 127) return InvalidPort;
    if (!IsActivePort(voice, port_id)) return PortNotFound;
    voice.connections[port_id] = {};
    const unsigned word = port_id >> 6;
    const std::uint64_t keepMask = ~(std::uint64_t{1} << (port_id & 63));
    for (std::size_t w = 0; w < voice.activePorts.size(); ++w) {
        for (std::uint64_t bits = voice.activePorts[w]; bits != 0; bits &= bits - 1) {
            voice.connections[(w << 6) | static_cast<std::size_t>(std::countr_zero(bits))][word] &= keepMask;
        }
    }
    voice.activePorts[word] &= keepMask;
    voice.freeRing[voice.freeTail] = port_id;
    voice.freeTail = (voice.freeTail + 1u) & 127u;
    ++voice.freeCount;
    return 0;
}

int APS5_VABI sceVoiceConnectIPortToOPort(uint32_t input_port_id, uint32_t output_port_id) {
    auto& voice = State();
    std::lock_guard lock(voice.mutex);
    if (!voice.initialized) return NotInitialized;
    if (!IsInput(RequirePort(voice, input_port_id, __func__).type)) Fail(__func__, "first port is not an input port");
    if (IsInput(RequirePort(voice, output_port_id, __func__).type)) Fail(__func__, "second port is not an output port");
    voice.connections[input_port_id][output_port_id >> 6] |= std::uint64_t{1} << (output_port_id & 63);
    return 0;
}

int APS5_VABI sceVoiceDisconnectIPortFromOPort(uint32_t input_port_id, uint32_t output_port_id) {
    auto& voice = State();
    std::lock_guard lock(voice.mutex);
    if (!voice.initialized) return NotInitialized;
    RequirePort(voice, input_port_id, __func__);
    if (output_port_id > 127) Fail(__func__, "the result for a second port id above 127 is unknown");
    const unsigned word = output_port_id >> 6;
    const std::uint64_t bit = std::uint64_t{1} << (output_port_id & 63);
    if (!IsActivePort(voice, output_port_id) || (voice.connections[input_port_id][word] & bit) == 0) return PortNotFound;
    voice.connections[input_port_id][word] &= ~bit;
    return 0;
}

int APS5_VABI sceVoiceGetBitRate(std::uint32_t portId, std::uint32_t* bitrate) {
    auto& voice = State();
    std::lock_guard lock(voice.mutex);
    if (!voice.initialized) return NotInitialized;
    if (portId > 127) return InvalidPort;
    if (!bitrate) return InvalidArgument;
    const auto* port = FindPort(voice, portId);
    if (!port) return PortNotFound;
    if (port->type != PortInVoice && port->type != PortOutVoice) return PortNotFound;
    const std::uint32_t localBitrate = port->bitrate;
    const bool copied = GuestCopyOut_nid_no_patch(bitrate, &localBitrate, sizeof(localBitrate));
    if (!copied) return InvalidArgument;
    return 0;
}

int APS5_VABI sceVoiceSetVolume(std::uint32_t portId, float volume) {
    auto& voice = State();
    std::lock_guard lock(voice.mutex);
    if (!voice.initialized) return NotInitialized;
    if (portId > 127) return InvalidPort;
    auto* port = FindPort(voice, portId);
    if (!port) return PortNotFound;
    port->volume = std::isfinite(volume) ? volume : 0.0f;
    return 0;
}

int APS5_VABI sceVoiceGetVolume(std::uint32_t portId, float* volume) {
    auto& voice = State();
    std::lock_guard lock(voice.mutex);
    if (!voice.initialized) return NotInitialized;
    if (portId > 127) return InvalidPort;
    if (!volume) return InvalidArgument;
    const auto* port = FindPort(voice, portId);
    if (!port) return PortNotFound;
    const float localVolume = port->volume;
    const bool copied = GuestCopyOut_nid_no_patch(volume, &localVolume, sizeof(localVolume));
    if (!copied) return InvalidArgument;
    return 0;
}

int APS5_VABI sceVoiceGetPortInfo(uint32_t port_id, VoicePortInfo* info) {
    auto& voice = State();
    std::lock_guard lock(voice.mutex);
    if (!voice.initialized) return VoiceErrorNotInitialized;
    if (port_id > 127) return InvalidPort;
    if (info == nullptr) return InvalidArgument;
    const auto& port = RequirePort(voice, port_id, __func__);
    if (!voice.everStarted) {
        const VoicePortInfo zeroInfo{};
        if (!GuestWritable_nid_no_patch(info, sizeof(zeroInfo)) ||
            !GuestCopyOut_nid_no_patch(info, &zeroInfo, sizeof(zeroInfo))) {
            return InvalidArgument;
        }
        return NeverStarted;
    }
    struct PortHeader {
        std::int32_t port_type;
        std::int32_t state;
    };
    struct PortMetrics {
        std::uint32_t byte_count;
        std::uint32_t frame_size;
    };
    const auto infoAddress = reinterpret_cast<std::uintptr_t>(info);
    constexpr std::size_t metricsOffset = offsetof(VoicePortInfo, byte_count);
    if (infoAddress > std::numeric_limits<std::uintptr_t>::max() - metricsOffset) {
        return InvalidArgument;
    }
    auto* const metricsOut = reinterpret_cast<void*>(infoAddress + metricsOffset);
    if (!GuestWritable_nid_no_patch(info, sizeof(PortHeader)) ||
        !GuestWritable_nid_no_patch(metricsOut, sizeof(PortMetrics))) {
        return InvalidArgument;
    }
    const PortHeader header{port.type, PortStateReady};
    const PortMetrics metrics{0, port.bitrate != 0 ? port.frameSize : 2u};
    const bool copiedHeader = GuestCopyOut_nid_no_patch(info, &header, sizeof(header));
    const bool copiedMetrics = copiedHeader && GuestCopyOut_nid_no_patch(metricsOut, &metrics, sizeof(metrics));
    if (!copiedHeader || !copiedMetrics) return InvalidArgument;
    return 0;
}

int APS5_VABI sceVoiceGetPortAttr(std::uint32_t portId, std::int32_t attr, void* value, std::int32_t size) {
    auto& voice = State();
    std::lock_guard lock(voice.mutex);
    if (!voice.initialized) return NotInitialized;
    if (portId > 127) return InvalidPort;
    if (value == nullptr) return InvalidArgument;
    std::int32_t expectedSize;
    switch (attr) {
    case 1000:
    case 1001:
    case 2000:
    case 2002:
        expectedSize = 1;
        break;
    case 1002:
    case 2001:
        expectedSize = 4;
        break;
    case 1003:
        expectedSize = 2;
        break;
    default:
        return InvalidArgument;
    }
    if (size != expectedSize) return InvalidArgument;
    const auto* found = FindPort(voice, portId);
    if (!found) return InvalidPort;
    const auto requiredType = attr == 1003 ? PortOutDevice : PortInDevice;
    if (found->type != requiredType) return InvalidArgument;
    if (attr == 1001) {
        const std::uint8_t zero = 0;
        const bool copied = GuestCopyOut_nid_no_patch(value, &zero, sizeof(zero));
        if (!copied) return InvalidArgument;
        return 0;
    }
    Fail(__func__, "device attribute backend is not implemented");
}

int APS5_VABI sceVoiceReadFromOPort(uint32_t output_port_id, void* data, uint32_t* size) {
    auto& voice = State();
    std::lock_guard lock(voice.mutex);
    if (!voice.initialized) return NotInitialized;
    if (output_port_id > 127) return InvalidPort;
    if (data == nullptr || size == nullptr) return InvalidArgument;
    if (IsInput(RequirePort(voice, output_port_id, __func__).type)) Fail(__func__, "port is not an output port");
    const std::uint32_t notRead = 0;
    if (!WriteGuest(size, notRead)) return InvalidArgument;
    return 0;
}

int APS5_VABI sceVoiceWriteToIPort(uint32_t input_port_id, const void* data, uint32_t* size, int16_t frame_gaps) {
    (void)frame_gaps;
    auto& voice = State();
    std::lock_guard lock(voice.mutex);
    if (!voice.initialized) return NotInitialized;
    if (input_port_id > 127) return InvalidPort;
    if (data == nullptr || size == nullptr) return InvalidArgument;
    if (!IsInput(RequirePort(voice, input_port_id, __func__).type)) Fail(__func__, "port is not an input port");
    const std::uint32_t notRead = 0;
    if (!WriteGuest(size, notRead)) return InvalidArgument;
    return 0;
}

int APS5_VABI sceVoiceSetMuteFlag(std::uint32_t portId, std::uint8_t muted) {
    auto& voice = State();
    std::lock_guard lock(voice.mutex);
    if (!voice.initialized) return NotInitialized;
    if (portId > 127) return InvalidPort;
    auto* found = FindPort(voice, portId);
    if (!found) return PortNotFound;
    found->muted = muted != 0;
    return 0;
}

int APS5_VABI sceVoiceGetMuteFlag(std::uint32_t portId, bool* muted) {
    auto& voice = State();
    std::lock_guard lock(voice.mutex);
    if (!voice.initialized) return NotInitialized;
    if (portId > 127) return InvalidPort;
    if (!muted) return InvalidArgument;
    const auto* found = FindPort(voice, portId);
    if (!found) return PortNotFound;
    const bool localMuted = found->muted || voice.mutedAll;
    const bool copied = GuestCopyOut_nid_no_patch(muted, &localMuted, sizeof(localMuted));
    if (!copied) return InvalidArgument;
    return 0;
}

int APS5_VABI sceVoiceGetResourceInfo(VoiceResourceInfo* info) {
    auto& voice = State();
    std::lock_guard lock(voice.mutex);
    if (!voice.initialized) return NotInitialized;
    if (info == nullptr) return InvalidArgument;
    VoiceResourceInfo localInfo{};
    switch (voice.appType) {
    case 4:
        localInfo = {0, 0, 4, 5};
        break;
    case 0x08000000:
    case 0x10000000:
        localInfo = {15, 4, 4, 4};
        break;
    case 0x20000000:
        localInfo = {7, 4, 4, 4};
        break;
    default:
        Fail(__func__, "unsupported initialization mode");
    }
    const bool copied = GuestCopyOut_nid_no_patch(info, &localInfo, sizeof(localInfo));
    if (!copied) return InvalidArgument;
    return 0;
}

int APS5_VABI sceVoiceEnableChat(void) {
    auto& voice = State();
    std::lock_guard lock(voice.mutex);
    if (!voice.initialized) return NotInitialized;
    Fail(__func__, "audio chat backend is not implemented");
}

int APS5_VABI sceVoiceResetPort(std::uint32_t portId) {
    auto& voice = State();
    std::lock_guard lock(voice.mutex);
    if (!voice.initialized) return NotInitialized;
    if (portId > 127) return InvalidPort;
    const auto* found = FindPort(voice, portId);
    if (!found) return PortNotFound;
    if (voice.started && (found->type == PortInDevice || found->type == PortOutDevice)) Fail(__func__, "device reset backend is not implemented");
    return 0;
}

int APS5_VABI sceVoicePausePort(std::uint32_t portId) {
    auto& voice = State();
    std::lock_guard lock(voice.mutex);
    if (!voice.initialized) return NotInitialized;
    if (portId > 127) return InvalidPort;
    auto* found = FindPort(voice, portId);
    if (!found) return PortNotFound;
    found->paused = true;
    return 0;
}

int APS5_VABI sceVoiceResumePort(std::uint32_t portId) {
    auto& voice = State();
    std::lock_guard lock(voice.mutex);
    if (!voice.initialized) return NotInitialized;
    if (portId > 127) return InvalidPort;
    auto* found = FindPort(voice, portId);
    if (!found) return PortNotFound;
    found->paused = false;
    return 0;
}

int APS5_VABI sceVoiceDisableChat(void) {
    auto& voice = State();
    std::lock_guard lock(voice.mutex);
    if (!voice.initialized) return NotInitialized;
    Fail(__func__, "audio chat backend is not implemented");
}

int APS5_VABI sceVoiceInitHQ(const VoiceInitParam* param, std::int32_t version) {
    return sceVoiceInit(param, version);
}

int APS5_VABI sceVoiceGetMemorySize(std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t* size) {
    auto& voice = State();
    std::lock_guard lock(voice.mutex);
    if (!voice.initialized) return NotInitialized;
    if (!size) return InvalidArgument;
    const std::uint32_t localSize = 0;
    const bool copied = GuestCopyOut_nid_no_patch(size, &localSize, sizeof(localSize));
    if (!copied) return InvalidArgument;
    return MemorySizeVersion;
}

int APS5_VABI sceVoiceDeviceInCustomerData(std::uint32_t portId, const void* data, std::uint32_t, float* gain) {
    auto& voice = State();
    std::lock_guard lock(voice.mutex);
    if (!voice.initialized) return NotInitialized;
    if (!data || !gain) return InvalidArgument;
    float localGain = 0.0f;
    if (!ReadGuest(gain, localGain)) return InvalidArgument;
    if (!std::isfinite(localGain) || localGain < 0.0f) return InvalidArgument;
    const auto* port = FindPort(voice, portId);
    if (!port) return InvalidPort;
    if (port->type != PortInDevice) Fail(__func__, "a port that is not an input device port");
    return PortWithoutDevice;
}

int APS5_VABI sceVoiceQAEnableRecording(void) {
    auto& voice = State();
    std::lock_guard lock(voice.mutex);
    if (!voice.initialized) return NotInitialized;
    voice.qaRecording = true;
    return 0;
}

void APS5_VABI sceVoiceVADAdjustment(float param1, float param2) {
    auto& voice = State();
    std::lock_guard lock(voice.mutex);
    voice.vadAdjustment[0] = param1;
    voice.vadAdjustment[1] = param2;
}

void APS5_VABI sceVoiceVADPVTAdjustment(float param1, float param2, float param3, float param4) {
    auto& voice = State();
    std::lock_guard lock(voice.mutex);
    voice.vadPvtAdjustment[0] = param1;
    voice.vadPvtAdjustment[1] = param2;
    voice.vadPvtAdjustment[2] = param3;
    voice.vadPvtAdjustment[3] = param4;
}

int APS5_VABI sceVoiceVADSetVersion(std::int32_t version) {
    return version == 0 || version == 1 ? 0 : InvalidArgument;
}

int APS5_VABI sceVoiceSetMuteFlagAll(bool muted) {
    auto& voice = State();
    std::lock_guard lock(voice.mutex);
    if (!voice.initialized) return NotInitialized;
    voice.mutedAll = muted;
    return 0;
}

int APS5_VABI sceVoiceSetBitRate(std::uint32_t portId, std::uint32_t bitrate) {
    auto& voice = State();
    std::lock_guard lock(voice.mutex);
    if (!voice.initialized) return NotInitialized;
    if (portId > 127) return InvalidPort;
    auto* found = FindPort(voice, portId);
    if (!found) return PortNotFound;
    auto& port = *found;
    if (port.type != PortInVoice && port.type != PortOutVoice) Fail(__func__, "port does not carry encoded voice");
    std::uint16_t frameSize = 0;
    std::uint16_t frameDuration = 0;
    if (bitrate > INT32_MAX || !VoiceFrame(static_cast<std::int32_t>(bitrate), frameSize, frameDuration)) Fail(__func__, "unsupported bitrate " + std::to_string(bitrate));
    port.bitrate = bitrate;
    port.frameSize = frameSize;
    return 0;
}

int APS5_VABI sceVoiceUpdatePort(std::uint32_t portId, const VoicePortParam* param) {
    auto& voice = State();
    std::lock_guard lock(voice.mutex);
    if (!voice.initialized) return NotInitialized;
    if (portId > 127) return InvalidPort;
    if (!param) Fail(__func__, "null port parameters");
    auto* found = FindPort(voice, portId);
    if (!found) return PortNotFound;
    VoicePortParam local{};
    if (!ReadGuest(param, local)) return InvalidArgument;
    auto& port = *found;
    if (local.port_type != port.type) Fail(__func__, "port type " + std::to_string(local.port_type) + " differs from the port's " + std::to_string(port.type));
    std::uint16_t frameSize = port.frameSize;
    std::uint16_t frameDuration = 0;
    const bool voicePort = port.type == PortInVoice || port.type == PortOutVoice;
    if (voicePort && !VoiceFrame(local.voice.bitrate, frameSize, frameDuration)) Fail(__func__, "unsupported bitrate " + std::to_string(local.voice.bitrate));
    port.muted = local.mute != 0;
    port.volume = std::isfinite(local.volume) ? local.volume : 0.0f;
    if (voicePort) {
        port.bitrate = static_cast<std::uint32_t>(local.voice.bitrate);
        port.frameSize = frameSize;
    }
    return 0;
}

int APS5_VABI sceVoicePausePortAll(void) {
    auto& voice = State();
    std::lock_guard lock(voice.mutex);
    if (!voice.initialized) return VoiceErrorNotInitialized;
    return 0;
}

int APS5_VABI sceVoiceResumePortAll(void) {
    auto& voice = State();
    std::lock_guard lock(voice.mutex);
    if (!voice.initialized) return VoiceErrorNotInitialized;
    return 0;
}

}
