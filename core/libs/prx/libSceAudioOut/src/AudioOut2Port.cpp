#include "prx/libSceAudioOut/include/AudioOut2.hpp"
#include "prx/libSceAudioOut/include/InventoryExports.hpp"
#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <iterator>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include "AudioOut2Internal.hpp"
#include "AudioOut2PadMix.hpp"
#include "AudioOutShutdown.hpp"

static constexpr std::uint16_t OUTPUT_MAIN = 1;
static constexpr std::uint16_t OUTPUT_PAD = 4;
static constexpr std::int16_t VOLUME_MAX = 127;
// Attribute sets are traced in full for the first few calls of a port, then once per this many.
static constexpr std::uint64_t ATTRIBUTE_TRACE_FULL = 8;
static constexpr std::uint64_t ATTRIBUTE_TRACE_EVERY = 2000;

// Port attributes as Demon's Souls sets them every tick (APS5_TRACE_AUDIOOUT2): id 0 carries the
// grain's PCM as an 8-byte value holding the buffer pointer, id 1 one float gain per channel.
static constexpr std::uint32_t ATTRIBUTE_DATA = 0;
static constexpr std::uint32_t ATTRIBUTE_VOLUME = 1;
static constexpr std::uint32_t ATTRIBUTE_POSITION = 3;
static constexpr std::uint32_t ATTRIBUTE_PASSTHROUGH = 5;
static constexpr std::uint32_t ATTRIBUTE_AMBISONICS = 8;
static constexpr std::uint32_t ATTRIBUTE_ID_MAX = 0x36;
static constexpr std::uint32_t ATTRIBUTE_ID_MAX_EXTENDED = 0x39;
static constexpr std::uint32_t ATTRIBUTE_ID_REJECTED_FIRST = 0x0e;
static constexpr std::uint32_t ATTRIBUTE_ID_REJECTED_LAST = 0x1f;
static constexpr std::uint32_t ATTRIBUTE_ID_WITHOUT_VALUE = 6;
static constexpr std::uint16_t PORT_TYPE_CLASS_MASK = 0xFF00;
static constexpr std::uint16_t PORT_TYPE_CLASS_OBJECT = 0x100;
static constexpr std::size_t QUEUED_DATA_MAX = 16;

static constexpr std::uint32_t FORMAT_CHANNELS_SHIFT = 8;
static constexpr std::uint32_t FORMAT_CHANNELS_MASK = 0xFu;
static constexpr std::uint32_t FORMAT_TYPE_MASK = 0x7Fu;
static constexpr std::uint32_t FORMAT_FIELDS_MASK = 0xFFFu;
static constexpr std::uint16_t PORT_TYPE_MAIN = 0;
static constexpr int PORT_ERROR_FORMAT_FLAG_WITHOUT_8_CHANNELS = static_cast<int>(0x80268001);
static constexpr int PORT_ERROR_UNSUPPORTED_FORMAT = static_cast<int>(0x8026800E);

static std::mutex g_portsLock;
// Grows on demand: the title opens its bed ports plus max_object_ports object ports at once.
static std::vector<AudioOut2Port> g_ports;
static std::uint64_t g_portGeneration = 0;

static std::uint16_t OutputForPort(const AudioOut2Port& port) {
    const bool padSpeakerOnController =
        AudioOut2RouteForPort(port.type, port.channels) == AudioOut2Route::PadSpeaker &&
        port.context != nullptr &&
        port.context->hasPadDevice.load(std::memory_order_acquire);
    return padSpeakerOnController ? OUTPUT_PAD : OUTPUT_MAIN;
}

static AudioOut2Port* FromHandle(AudioOut2PortHandle handle) {
    const auto index = handle - 1;
    if (handle == 0 || index >= g_ports.size() || !g_ports[index].used) return nullptr;
    return &g_ports[index];
}

static bool IsMonoObjectPort(const AudioOut2Port& port) {
    return (port.type & PORT_TYPE_CLASS_MASK) == PORT_TYPE_CLASS_OBJECT && port.channels == 1;
}

static constexpr float FOLD_GAIN = 0.7071f;
static constexpr float FOLD_GAIN_TWICE = FOLD_GAIN * FOLD_GAIN;

struct AudioOut2StereoFold {
    std::uint32_t channels;
    float left[AUDIO_OUT2_PORT_CHANNELS_MAX];
    float right[AUDIO_OUT2_PORT_CHANNELS_MAX];
};

static constexpr AudioOut2StereoFold STEREO_FOLDS[] = {
    {1, {1.0f}, {1.0f}},
    {2, {1.0f, 0.0f}, {0.0f, 1.0f}},
    {6, {1.0f, 0.0f, FOLD_GAIN, 0.0f, FOLD_GAIN, 0.0f}, {0.0f, 1.0f, FOLD_GAIN, 0.0f, 0.0f, FOLD_GAIN}},
    {8, {1.0f, 0.0f, FOLD_GAIN, 0.0f, FOLD_GAIN, 0.0f, FOLD_GAIN, 0.0f}, {0.0f, 1.0f, FOLD_GAIN, 0.0f, 0.0f, FOLD_GAIN, 0.0f, FOLD_GAIN}},
    {12, {1.0f, 0.0f, FOLD_GAIN, 0.0f, FOLD_GAIN, 0.0f, FOLD_GAIN, 0.0f, FOLD_GAIN, 0.0f, FOLD_GAIN_TWICE, 0.0f},
        {0.0f, 1.0f, FOLD_GAIN, 0.0f, 0.0f, FOLD_GAIN, 0.0f, FOLD_GAIN, 0.0f, FOLD_GAIN, 0.0f, FOLD_GAIN_TWICE}},
};

static const AudioOut2StereoFold* StereoFoldFor(std::uint32_t channels) {
    const auto found = std::find_if(std::begin(STEREO_FOLDS), std::end(STEREO_FOLDS), [channels](const AudioOut2StereoFold& fold) { return fold.channels == channels; });
    return found == std::end(STEREO_FOLDS) ? nullptr : found;
}

template <bool IsInt16>
static float ReadSample(const void* data, std::size_t index) {
    if constexpr (IsInt16) {
        return static_cast<const std::int16_t*>(data)[index] * (1.0f / 32768.0f);
    } else {
        return static_cast<const float*>(data)[index];
    }
}

template <bool IsInt16>
static void AccumulatePadPortImpl(std::uint32_t channels, const void* data, AudioOut2Route route, float* out, std::uint32_t frames, const float* volume) {
    float in[AUDIO_OUT2_PORT_CHANNELS_MAX];
    for (std::uint32_t frame = 0; frame < frames; frame++) {
        const auto first = static_cast<std::size_t>(frame) * channels;
        for (std::uint32_t c = 0; c < channels; c++) {
            in[c] = ReadSample<IsInt16>(data, first + c);
        }
        AudioOut2AccumulatePadFrame(route, in, channels, volume, out + static_cast<std::size_t>(frame) * AUDIO_OUT2_PAD_CHANNELS);
    }
}

static void AccumulatePadPort(const AudioOut2Port& port, const void* data, AudioOut2Route route, float* out, std::uint32_t frames, const float* volume) {
    if (port.int16) AccumulatePadPortImpl<true>(port.channels, data, route, out, frames, volume);
    else AccumulatePadPortImpl<false>(port.channels, data, route, out, frames, volume);
}

template <bool IsInt16, std::size_t FoldIdx>
static void AccumulatePortFold(const void* data, float* out, std::uint32_t frames, const float* volume, float gain) {
    constexpr const AudioOut2StereoFold& fold = STEREO_FOLDS[FoldIdx];
    constexpr std::uint32_t channels = fold.channels;
    for (std::uint32_t frame = 0; frame < frames; frame++) {
        const auto first = static_cast<std::size_t>(frame) * channels;
        float left = 0.0f;
        float right = 0.0f;
        for (std::uint32_t c = 0; c < channels; c++) {
            if (fold.left[c] == 0.0f && fold.right[c] == 0.0f) continue;
            const float sample = ReadSample<IsInt16>(data, first + c) * volume[c];
            if (!std::isfinite(sample)) continue;
            if (fold.left[c] != 0.0f) left += sample * fold.left[c];
            if (fold.right[c] != 0.0f) right += sample * fold.right[c];
        }
        out[frame * AUDIO_OUT2_OUTPUT_CHANNELS] += left * gain;
        out[frame * AUDIO_OUT2_OUTPUT_CHANNELS + 1] += right * gain;
    }
}

template <bool IsInt16>
static void AccumulatePortGeneric(const AudioOut2Port& port, const void* data, float* out, std::uint32_t frames, const float* volume, float gain) {
    const auto& fold = *port.fold;
    const std::uint32_t channels = port.channels;
    for (std::uint32_t frame = 0; frame < frames; frame++) {
        const auto first = static_cast<std::size_t>(frame) * channels;
        float left = 0.0f;
        float right = 0.0f;
        for (std::uint32_t c = 0; c < channels; c++) {
            if (fold.left[c] == 0.0f && fold.right[c] == 0.0f) continue;
            const float sample = ReadSample<IsInt16>(data, first + c) * volume[c];
            if (!std::isfinite(sample)) continue;
            if (fold.left[c] != 0.0f) left += sample * fold.left[c];
            if (fold.right[c] != 0.0f) right += sample * fold.right[c];
        }
        out[frame * AUDIO_OUT2_OUTPUT_CHANNELS] += left * gain;
        out[frame * AUDIO_OUT2_OUTPUT_CHANNELS + 1] += right * gain;
    }
}

template <bool IsInt16>
static void AccumulatePortTyped(const AudioOut2Port& port, const void* data, float* out, std::uint32_t frames, const float* volume, float gain) {
    switch (port.channels) {
        case 1: AccumulatePortFold<IsInt16, 0>(data, out, frames, volume, gain); break;
        case 2: AccumulatePortFold<IsInt16, 1>(data, out, frames, volume, gain); break;
        case 6: AccumulatePortFold<IsInt16, 2>(data, out, frames, volume, gain); break;
        case 8: AccumulatePortFold<IsInt16, 3>(data, out, frames, volume, gain); break;
        case 12: AccumulatePortFold<IsInt16, 4>(data, out, frames, volume, gain); break;
        default: AccumulatePortGeneric<IsInt16>(port, data, out, frames, volume, gain); break;
    }
}

static void AccumulatePort(const AudioOut2Port& port, const void* data, float* out, std::uint32_t frames, const float* volume, float gain) {
    if (gain == 0.0f) return;
    if (port.int16) AccumulatePortTyped<true>(port, data, out, frames, volume, gain);
    else AccumulatePortTyped<false>(port, data, out, frames, volume, gain);
}

template <bool IsInt16>
static void AccumulateObjectTyped(const void* data, float* out, std::uint32_t frames, const AudioOut2StereoGain& gain) {
    for (std::uint32_t frame = 0; frame < frames; frame++) {
        const float sample = ReadSample<IsInt16>(data, frame);
        const float left = sample * gain.left;
        const float right = sample * gain.right;
        if (std::isfinite(left)) out[frame * AUDIO_OUT2_OUTPUT_CHANNELS] += left;
        if (std::isfinite(right)) out[frame * AUDIO_OUT2_OUTPUT_CHANNELS + 1] += right;
    }
}

static void AccumulateObject(const AudioOut2Port& port, const void* data, float* out, std::uint32_t frames, float volume, const AudioOut2StereoGain& placement) {
    const AudioOut2StereoGain gain{volume * placement.left, volume * placement.right};
    if (port.int16) AccumulateObjectTyped<true>(data, out, frames, gain);
    else AccumulateObjectTyped<false>(data, out, frames, gain);
}

static bool ReadGuestPortBytes(void* destination, const void* source, std::size_t size) {
    const int savedErrno = errno;
    const bool ok = GuestCopyIn_nid_no_patch(destination, source, size);
    errno = savedErrno;
    return ok;
}

static int CheckPortAttributes(const AudioOut2Attribute* attributes, uint32_t num, bool extended) {
    constexpr int ErrorInvalidParam = static_cast<int>(0x80268001);
    const auto maxId = extended ? ATTRIBUTE_ID_MAX_EXTENDED : ATTRIBUTE_ID_MAX;
    for (uint32_t index = 0; index < num; index++) {
        AudioOut2Attribute attribute{};
        if (!ReadGuestPortBytes(&attribute, attributes + index, sizeof(attribute))) return SCE_AUDIO_OUT2_ERROR_INVALID_ARGUMENT;
        const auto id = attribute.attribute_id;
        if (id > maxId || (id >= ATTRIBUTE_ID_REJECTED_FIRST && id <= ATTRIBUTE_ID_REJECTED_LAST)) return ErrorInvalidParam;
        if (id != ATTRIBUTE_ID_WITHOUT_VALUE && attribute.value == nullptr) return ErrorInvalidParam;
    }
    return 0;
}

static bool ReadPortGrain(std::vector<std::byte>& pcm, const AudioOut2Port& port, const void* data, std::uint32_t frames) {
    if (frames > port.context->grain || port.channels > AUDIO_OUT2_PORT_CHANNELS_MAX) return false;
    const auto sampleBytes = port.int16 ? sizeof(std::int16_t) : sizeof(float);
    pcm.resize(static_cast<std::size_t>(frames) * port.channels * sampleBytes);
    return ReadGuestPortBytes(pcm.data(), data, pcm.size());
}

AudioOut2Grain AudioOut2CaptureGrain(const AudioOut2Context& context, bool snapshot) {
    std::lock_guard lock(g_portsLock);
    AudioOut2Grain grain;
    for (std::size_t index = 0; index < g_ports.size(); index++) {
        auto& port = g_ports[index];
        if (!port.used || port.context != &context || port.channels == 0) continue;
        const void* data = port.repeatedData;
        const std::vector<std::byte>* setPcm = port.repeatedReused ? &port.repeatedPcm : nullptr;
        AudioOut2QueuedData queued;
        if (!port.queuedData.empty()) {
            queued = std::move(port.queuedData.front());
            port.queuedData.pop_front();
            data = queued.data;
            setPcm = queued.reused || snapshot ? &queued.pcm : nullptr;
        }
        if (data != nullptr) {
            AudioOut2CapturedPort captured{index, port.generation, data, {}, {}, port.objectGain};
            if (setPcm != nullptr) captured.pcm = *setPcm;
            else if (snapshot && !ReadPortGrain(captured.pcm, port, data, context.grain)) continue;
            std::copy_n(port.volume, port.channels, captured.volume.begin());
            grain.push_back(std::move(captured));
        }
    }
    return grain;
}

std::uint32_t AudioOut2MixPorts(const AudioOut2Context& context, const AudioOut2Grain& grain, float* out, float* padOut, std::uint32_t frames) {
    std::lock_guard lock(g_portsLock);
    std::uint32_t mixed = 0;
    std::vector<std::byte> pcm;
    for (const auto& captured : grain) {
        const auto index = captured.index;
        const auto generation = captured.generation;
        if (index >= g_ports.size()) continue;
        const auto& port = g_ports[index];
        if (!port.used || port.generation != generation || port.context != &context || port.channels == 0) continue;
        const void* data = captured.pcm.data();
        if (captured.pcm.empty()) {
            if (!ReadPortGrain(pcm, port, captured.data, frames)) continue;
            data = pcm.data();
        }
        const auto route = AudioOut2RouteForPort(port.type, port.channels);
        const float* volume = captured.volume.data();
        if (IsMonoObjectPort(port)) AccumulateObject(port, data, out, frames, volume[0], captured.objectGain);
        else if (route == AudioOut2Route::Main) AccumulatePort(port, data, out, frames, volume, 1.0f);
        else if (context.padDevice == 0 && route == AudioOut2Route::PadSpeaker) AccumulatePort(port, data, out, frames, volume, context.padSpeakerFallbackGain);
        else if (padOut != nullptr) AccumulatePadPort(port, data, route, padOut, frames, volume);
        mixed++;
    }
    return mixed;
}

bool AudioOut2HasPadPorts(const AudioOut2Context& context) {
    std::lock_guard lock(g_portsLock);
    return std::any_of(g_ports.begin(), g_ports.end(), [&context](const AudioOut2Port& port) {
        return port.used && port.context == &context && AudioOut2RouteForPort(port.type, port.channels) != AudioOut2Route::Main;
    });
}

void AudioOut2ReleasePorts(const AudioOut2Context& context) {
    std::lock_guard lock(g_portsLock);
    for (auto& port : g_ports) {
        if (port.used && port.context == &context) port = AudioOut2Port{};
    }
}

static bool MarkBufferReused(const AudioOut2Port& setter) {
    if (setter.data == nullptr) return false;
    bool shared = false;
    for (auto& port : g_ports) {
        if (!port.used || port.context != setter.context) continue;
        for (auto& queued : port.queuedData) {
            if (queued.data != setter.data) continue;
            queued.reused = true;
            if (&port != &setter) shared = true;
        }
        if (&port != &setter && port.repeatedData == setter.data) port.repeatedReused = true;
    }
    return shared;
}

static void TraceAttribute(AudioOut2PortHandle handle, const AudioOut2Port& port, const AudioOut2Attribute& attribute, const char* verdict) {
    if (!AudioOut2TraceEnabled()) return;
    char values[128] = "";
    if (attribute.value != nullptr) {
        std::size_t used = 0;
        const auto words = std::min<std::size_t>(attribute.value_size / sizeof(std::uint32_t), 4);
        for (std::size_t index = 0; index < words && used < sizeof(values); index++) {
            std::uint32_t bits = 0;
            float value = 0.0f;
            if (!ReadGuestPortBytes(&bits, static_cast<const std::uint8_t*>(attribute.value) + index * sizeof(bits), sizeof(bits))) break;
            std::memcpy(&value, &bits, sizeof(value));
            used += static_cast<std::size_t>(std::snprintf(values + used, sizeof(values) - used, " %08x(%g)", bits, static_cast<double>(value)));
        }
    }
    std::fprintf(stderr, "[audioout2] t=%.3f port %llu set attribute id=0x%x size=%zu value=%p%s: %s (data sets so far %llu)\n",
        AudioOut2TraceSeconds(), static_cast<unsigned long long>(handle), attribute.attribute_id, attribute.value_size, attribute.value, values, verdict,
        static_cast<unsigned long long>(port.dataSets));
}

static int SetPortAttributes(AudioOut2PortHandle port, const AudioOut2Attribute* attributes, uint32_t num, bool extended) try {
    const AudioOutCall call;
    constexpr int ErrorInvalidParam = static_cast<int>(0x80268001);
    if (num == 0 || attributes == nullptr) return ErrorInvalidParam;
    std::lock_guard lock(g_portsLock);
    auto* entry = FromHandle(port);
    if (!entry) return SCE_AUDIO_OUT2_ERROR_INVALID_HANDLE;
    const int checked = CheckPortAttributes(attributes, num, extended);
    if (checked != 0) return checked;
    for (uint32_t index = 0; index < num; index++) {
        AudioOut2Attribute attribute{};
        if (!ReadGuestPortBytes(&attribute, attributes + index, sizeof(attribute))) return SCE_AUDIO_OUT2_ERROR_INVALID_ARGUMENT;
        const char* verdict = "ignored";
        if (attribute.value == nullptr) {
            verdict = "null value";
        } else if (attribute.attribute_id == ATTRIBUTE_DATA && attribute.value_size == sizeof(entry->data)) {
            void* nextData = nullptr;
            if (!ReadGuestPortBytes(&nextData, attribute.value, sizeof(nextData))) return SCE_AUDIO_OUT2_ERROR_INVALID_ARGUMENT;
            AudioOut2QueuedData queued{nextData, {}};
            if (nextData != nullptr && !ReadPortGrain(queued.pcm, *entry, nextData, entry->context->grain)) {
                return SCE_AUDIO_OUT2_ERROR_INVALID_ARGUMENT;
            }
            entry->data = nextData;
            queued.reused = MarkBufferReused(*entry);
            entry->repeatedData = entry->data != nullptr && entry->lastBuffer == nullptr ? entry->data : nullptr;
            entry->repeatedPcm = queued.pcm;
            entry->repeatedReused = false;
            entry->queuedData.push_back(std::move(queued));
            if (entry->queuedData.size() > QUEUED_DATA_MAX) entry->queuedData.pop_front();
            entry->lastBuffer = entry->data;
            entry->dataSets++;
            verdict = "pcm data pointer";
        } else if (attribute.attribute_id == ATTRIBUTE_VOLUME && entry->channels != 0 && attribute.value_size == entry->channels * sizeof(float)) {
            float nextVolume[AUDIO_OUT2_PORT_CHANNELS_MAX]{};
            if (attribute.value_size > sizeof(nextVolume) || !ReadGuestPortBytes(nextVolume, attribute.value, attribute.value_size)) {
                return SCE_AUDIO_OUT2_ERROR_INVALID_ARGUMENT;
            }
            std::memcpy(entry->volume, nextVolume, attribute.value_size);
            verdict = "volume";
        } else if (IsMonoObjectPort(*entry) && attribute.attribute_id == ATTRIBUTE_POSITION && attribute.value_size == sizeof(AudioOut2Position)) {
            AudioOut2Position nextPosition{};
            if (!ReadGuestPortBytes(&nextPosition, attribute.value, sizeof(nextPosition))) return SCE_AUDIO_OUT2_ERROR_INVALID_ARGUMENT;
            entry->placement.position = nextPosition;
            entry->objectGain = AudioOut2ObjectGain(entry->placement);
            verdict = "position";
        } else if (IsMonoObjectPort(*entry) && (attribute.attribute_id == ATTRIBUTE_PASSTHROUGH || attribute.attribute_id == ATTRIBUTE_AMBISONICS) && attribute.value_size == sizeof(std::uint32_t)) {
            const bool passthrough = attribute.attribute_id == ATTRIBUTE_PASSTHROUGH;
            std::uint32_t nextValue = 0;
            if (!ReadGuestPortBytes(&nextValue, attribute.value, sizeof(nextValue))) return SCE_AUDIO_OUT2_ERROR_INVALID_ARGUMENT;
            (passthrough ? entry->placement.passthrough : entry->placement.ambisonics) = nextValue;
            entry->objectGain = AudioOut2ObjectGain(entry->placement);
            verdict = passthrough ? "passthrough" : "ambisonics";
        }
        const auto traces = entry->attributeTraces++;
        if (traces < ATTRIBUTE_TRACE_FULL || traces % ATTRIBUTE_TRACE_EVERY == 0) TraceAttribute(port, *entry, attribute, verdict);
    }
    return 0;
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

extern "C" {

int APS5_VABI sceAudioOut2PortCreate(AudioOut2ContextHandle ctx, const AudioOut2PortParam* params, AudioOut2PortHandle* port) try {
    const AudioOutCall call;
    const auto context = AudioOut2FindContext(ctx);
    if (!context) return SCE_AUDIO_OUT2_ERROR_INVALID_HANDLE;
    if (!params || !port) return SCE_AUDIO_OUT2_ERROR_INVALID_ARGUMENT;
    AudioOut2PortParam local{};
    const int savedParamErrno = errno;
    const bool paramRead = GuestCopyIn_nid_no_patch(&local, params, sizeof(local));
    errno = savedParamErrno;
    if (!paramRead) return SCE_AUDIO_OUT2_ERROR_INVALID_ARGUMENT;
    const auto writePort = [&](AudioOut2PortHandle handle) {
        const int savedErrno = errno;
        const bool written = GuestCopyOut_nid_no_patch(port, &handle, sizeof(handle));
        errno = savedErrno;
        return written;
    };
    const auto channels = (local.data_format >> FORMAT_CHANNELS_SHIFT) & FORMAT_CHANNELS_MASK;
    const auto sampleType = local.data_format & FORMAT_TYPE_MASK;
    const auto* fold = StereoFoldFor(channels);
    if (local.port_type == PORT_TYPE_MAIN) {
        if ((local.data_format & 0x80u) != 0 && channels != 8) {
            if (!writePort(static_cast<AudioOut2PortHandle>(-1))) return SCE_AUDIO_OUT2_ERROR_INVALID_ARGUMENT;
            return PORT_ERROR_FORMAT_FLAG_WITHOUT_8_CHANNELS;
        }
        if (fold == nullptr || channels == 6 || sampleType > 1) {
            if (!writePort(static_cast<AudioOut2PortHandle>(-1))) return SCE_AUDIO_OUT2_ERROR_INVALID_ARGUMENT;
            return PORT_ERROR_UNSUPPORTED_FORMAT;
        }
    }
    std::lock_guard lock(g_portsLock);
    if (AudioOut2FindContext(ctx) != context) return SCE_AUDIO_OUT2_ERROR_INVALID_HANDLE;
    if (fold == nullptr || sampleType > 1 || (local.port_type != PORT_TYPE_MAIN && (local.data_format & ~FORMAT_FIELDS_MASK) != 0)) {
        throw std::runtime_error("sceAudioOut2PortCreate: data format 0x" + [&] { char text[16]; std::snprintf(text, sizeof(text), "%x", local.data_format); return std::string(text); }() + " is not implemented");
    }
    std::size_t index = 0;
    while (index < g_ports.size() && g_ports[index].used) index++;
    const auto handle = static_cast<AudioOut2PortHandle>(index) + 1;
    if (!writePort(handle)) return SCE_AUDIO_OUT2_ERROR_INVALID_ARGUMENT;
    if (index == g_ports.size()) g_ports.emplace_back();
    auto& entry = g_ports[index];
    entry = AudioOut2Port{};
    entry.used = true;
    entry.generation = ++g_portGeneration;
    entry.context = context.get();
    entry.type = local.port_type;
    entry.dataFormat = local.data_format;
    entry.samplingFreq = local.sampling_freq;
    entry.flags = local.flags;
    entry.channels = channels;
    entry.fold = fold;
    entry.int16 = sampleType == 1;
    AUDIOOUT2_TRACE("t=%.3f PortCreate ctx=%llx -> port %llu: type=0x%x data_format=0x%x (%u float ch) sampling_freq=%u flags=0x%x user=%llx\n",
        AudioOut2TraceSeconds(), static_cast<unsigned long long>(ctx), static_cast<unsigned long long>(handle), local.port_type, local.data_format,
        entry.channels, local.sampling_freq, local.flags, static_cast<unsigned long long>(local.user_handle));
    return 0;
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceAudioOut2PortCreateEx(AudioOut2ContextHandle ctx, const AudioOut2PortParam* params, AudioOut2PortHandle* port) {
    return sceAudioOut2PortCreate(ctx, params, port);
}

int APS5_VABI sceAudioOut2PortDestroy(AudioOut2PortHandle port) try {
    const AudioOutCall call;
    std::lock_guard lock(g_portsLock);
    auto* entry = FromHandle(port);
    if (!entry) return port != 0 && port <= g_ports.size() ? SCE_AUDIO_OUT2_ERROR_PORT_ALREADY_DESTROYED : SCE_AUDIO_OUT2_ERROR_INVALID_HANDLE;
    AUDIOOUT2_TRACE("t=%.3f PortDestroy port %llu (data sets %llu)\n", AudioOut2TraceSeconds(), static_cast<unsigned long long>(port), static_cast<unsigned long long>(entry->dataSets));
    *entry = AudioOut2Port{};
    return 0;
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceAudioOut2PortGetState(AudioOut2PortHandle port, AudioOut2PortState* state) try {
    const AudioOutCall call;
    std::lock_guard lock(g_portsLock);
    const auto* entry = FromHandle(port);
    if (!entry) return SCE_AUDIO_OUT2_ERROR_INVALID_HANDLE;
    if (!state) return SCE_AUDIO_OUT2_ERROR_INVALID_ARGUMENT;
    AudioOut2PortState result{};
    result.output = OutputForPort(*entry);
    result.num_channels = static_cast<std::uint8_t>(entry->channels);
    result.volume = VOLUME_MAX;
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(state, &result, sizeof(result));
    errno = savedErrno;
    return copied ? 0 : SCE_AUDIO_OUT2_ERROR_INVALID_ARGUMENT;
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceAudioOut2PortSetAttributes(AudioOut2PortHandle port, const AudioOut2Attribute* attributes, uint32_t num) {
    return SetPortAttributes(port, attributes, num, false);
}

int APS5_VABI sceAudioOut2PortSetAttributesEx(AudioOut2PortHandle port, const AudioOut2Attribute* attributes, uint32_t num) {
    return SetPortAttributes(port, attributes, num, true);
}

int APS5_VABI sceAudioOut2LoPortGetAttributes(AudioOut2PortHandle port, AudioOut2Attribute* attributes, uint32_t num) try {
    constexpr int ErrorInvalidParam = static_cast<int>(0x80268001);
    const AudioOutCall call;
    std::lock_guard lock(g_portsLock);
    auto* entry = FromHandle(port);
    if (!entry) return SCE_AUDIO_OUT2_ERROR_INVALID_HANDLE;
    if (!attributes && num != 0) return ErrorInvalidParam;
    for (uint32_t index = 0; index < num; index++) {
        AudioOut2Attribute attribute{};
        const int savedReadErrno = errno;
        const bool read = GuestCopyIn_nid_no_patch(&attribute, attributes + index, sizeof(attribute));
        errno = savedReadErrno;
        if (!read) return ErrorInvalidParam;
        if (attribute.attribute_id == ATTRIBUTE_VOLUME && attribute.value != nullptr) {
            const int savedWriteErrno = errno;
            const bool written = GuestCopyOut_nid_no_patch(const_cast<void*>(attribute.value), entry->volume, entry->channels * sizeof(float));
            errno = savedWriteErrno;
            if (!written) return ErrorInvalidParam;
        } else if (attribute.attribute_id == 9 || attribute.attribute_id == 0xa || attribute.attribute_id == 0x21) {
            NotImplemented_nid_no_patch(__func__);
        } else {
            return ErrorInvalidParam;
        }
    }
    return 0;
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

}
