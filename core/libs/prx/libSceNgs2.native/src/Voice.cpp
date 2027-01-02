#include "prx/libSceNgs2.native/include/Api.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cerrno>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <mutex>
#include <numbers>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

#include "prx/libc/include/General.hpp"
#include "Ngs2Internal.hpp"

static constexpr std::uint32_t COMMAND_EVENT = 2;
static constexpr std::uint32_t COMMAND_MATRIX_LEVELS = 5;
static constexpr std::uint32_t COMMAND_PORT_VOLUME = 6;
static constexpr std::uint32_t COMMAND_PORT_MATRIX = 7;
static constexpr float MAX_PORT_VOLUME = 32.0f;
static constexpr float MAX_PS4_PORT_VOLUME = 4.0f;
static constexpr std::uint64_t PS4_MAX_FILTER_LOCATIONS = 18;
static constexpr std::uint32_t PS4_FIRST_UNFILTERED_TYPE = 11;
static constexpr std::uint8_t COMMAND_TYPE_FLOAT = 1;
static constexpr std::uint8_t COMMAND_TYPE_INT = 3;
static constexpr std::uint8_t COMMAND_TYPE_FLOAT_ARRAY = 0x11;
static constexpr float MAX_MATRIX_LEVEL = 4.0f;
static constexpr int INVALID_MATRIX_LEVELS_ADDRESS = static_cast<int>(0x804A8030);
static constexpr float MAX_MASTERING_GAIN = 32.0f;
#ifdef APS5_NGS2_PS4_LIBRARY
static constexpr bool PS4_LIBRARY = true;
#else
static constexpr bool PS4_LIBRARY = false;
#endif
static constexpr int FULL_WAVEFORM_BLOCKS = PS4_LIBRARY ? SCE_NGS2_ERROR_PS4_INVALID_NUM_WAVEFORM_BLOCKS : SCE_NGS2_ERROR_FULL_WAVEFORM_BLOCKS;

static float ClampPortVolume(float level) {
    return PS4_LIBRARY ? std::clamp(level, -MAX_PS4_PORT_VOLUME, MAX_PS4_PORT_VOLUME) : std::clamp(level, 0.0f, MAX_PORT_VOLUME);
}

static void RejectPs4Channels(const Ngs2Voice& voice, std::uint32_t channels) {
    if (PS4_LIBRARY && (Ngs2Ps4UnsupportedChannels(channels) || channels > voice.rack->maxChannels)) throw Ngs2ReturnCode{SCE_NGS2_ERROR_PS4_INVALID_NUM_CHANNELS};
}

static void SendEvent(Ngs2Voice& voice, std::uint32_t eventId) {
    if (eventId == SCE_NGS2_VOICE_EVENT_PLAY && voice.channels == 0) throw Ngs2ReturnCode{SCE_NGS2_ERROR_INVALID_VOICE_ACCESS};
    voice.SetEvent(eventId);
}

struct Ngs2ControlFrame;
static thread_local Ngs2ControlFrame* currentControl = nullptr;

struct Ngs2ControlFrame {
    Ngs2Voice& voice;
    Ngs2ControlFrame* previous;
    explicit Ngs2ControlFrame(Ngs2Voice& value) : voice(value), previous(currentControl) {
        currentControl = this;
        voice.controlOwner = std::this_thread::get_id();
        if (voice.rack->system != nullptr) ++voice.rack->system->controlCallbacks;
    }
    ~Ngs2ControlFrame() {
        currentControl = previous;
        voice.controlOwner = {};
        if (voice.rack->system != nullptr) --voice.rack->system->controlCallbacks;
        Ngs2NotifyWaiters();
    }
    Ngs2ControlFrame(const Ngs2ControlFrame&) = delete;
    Ngs2ControlFrame& operator=(const Ngs2ControlFrame&) = delete;
};

bool Ngs2ControlActive(const Ngs2System& system) {
    for (auto* frame = currentControl; frame != nullptr; frame = frame->previous)
        if (frame->voice.rack->system == &system) return true;
    return false;
}

bool Ngs2ControlActive(const Ngs2Rack& rack) {
    for (auto* frame = currentControl; frame != nullptr; frame = frame->previous)
        if (frame->voice.rack == &rack) return true;
    return false;
}

static void CheckControlReentry(const Ngs2Voice& voice) {
    for (auto* frame = currentControl; frame != nullptr; frame = frame->previous)
        if (&frame->voice == &voice) throw std::runtime_error("NGS2: same-voice reentry from a UserFx2 control handler is not implemented");
}

class Ngs2VoiceAccess {
public:
    Ngs2Voice* const voice;
    explicit Ngs2VoiceAccess(Ngs2Handle handle) : voice(Ngs2FindVoice(handle)) {
        if (voice == nullptr) return;
        CheckControlReentry(*voice);
        ++voice->rack->voiceAccesses;
        if (voice->rack->system != nullptr) ++voice->rack->system->voiceAccesses;
        try {
            while (voice->controlOwner != std::thread::id{}) Ngs2WaitOnce();
        } catch (...) {
            release();
            throw;
        }
    }
    ~Ngs2VoiceAccess() { if (voice != nullptr) release(); }
    Ngs2VoiceAccess(const Ngs2VoiceAccess&) = delete;
    Ngs2VoiceAccess& operator=(const Ngs2VoiceAccess&) = delete;
private:
    void release() {
        --voice->rack->voiceAccesses;
        if (voice->rack->system != nullptr) --voice->rack->system->voiceAccesses;
        Ngs2NotifyWaiters();
    }
};

std::uint32_t Ngs2Voice::UserFxFlags(std::uint32_t flags) const {
    if (outputTransition == Ngs2VoiceTransition::Stop) flags |= 8;
    else if (outputTransition == Ngs2VoiceTransition::Kill) flags |= 32;
    else if (state == Ngs2PlayState::Paused && !Ngs2IsPauseTransition(outputTransition)) flags |= 4;
    return flags;
}

void Ngs2Voice::SetEvent(std::uint32_t eventId) {
    if (PS4_LIBRARY && eventId != 0 && (eventId & ~0x3fu) == 0 && (eventId & (eventId - 1u)) != 0) {
        if ((eventId & SCE_NGS2_VOICE_EVENT_PLAY) != 0 && channels == 0) throw Ngs2ReturnCode{SCE_NGS2_ERROR_INVALID_VOICE_ACCESS};
        if ((eventId & SCE_NGS2_VOICE_EVENT_PLAY) != 0) SetEvent(SCE_NGS2_VOICE_EVENT_PLAY);
        if ((eventId & SCE_NGS2_VOICE_EVENT_STOP) != 0) SetEvent(SCE_NGS2_VOICE_EVENT_STOP);
        if ((eventId & SCE_NGS2_VOICE_EVENT_STOP_IMM) != 0) SetEvent(SCE_NGS2_VOICE_EVENT_STOP_IMM);
        if ((eventId & SCE_NGS2_VOICE_EVENT_KILL) != 0) SetEvent(SCE_NGS2_VOICE_EVENT_KILL);
        if ((eventId & SCE_NGS2_VOICE_EVENT_PAUSE) != 0) SetEvent(SCE_NGS2_VOICE_EVENT_PAUSE);
        if ((eventId & SCE_NGS2_VOICE_EVENT_RESUME) != 0) SetEvent(SCE_NGS2_VOICE_EVENT_RESUME);
        return;
    }
    if (state != Ngs2PlayState::Empty &&
        (eventId == SCE_NGS2_VOICE_EVENT_STOP || eventId == SCE_NGS2_VOICE_EVENT_STOP_IMM || eventId == SCE_NGS2_VOICE_EVENT_KILL)) {
        for (auto& gain : customGain) if (gain.configured) gain.lifecycleUnknown = true;
    }
    switch (eventId) {
        case 0:
            if (!PS4_LIBRARY) throw std::invalid_argument("NGS2: unknown voice event " + Ngs2Hex(eventId));
            break;
        case SCE_NGS2_VOICE_EVENT_PLAY:
            if (IsSampler() && (state == Ngs2PlayState::Playing || state == Ngs2PlayState::Paused) &&
                (rack->rackId == SCE_NGS2_RACK_ID_SAMPLER ||
                 std::any_of(filters.begin(), filters.end(), [](const Ngs2Filter& filter) { return filter.enabled; }))) {
                state = Ngs2PlayState::Stopped;
                stateFlags = SCE_NGS2_VOICE_STATE_FLAG_INUSE;
            }
            if (state == Ngs2PlayState::Empty || state == Ngs2PlayState::Stopped) {
                Ngs2ClearCustomReverb(*this);
                Ngs2ResetCustomFilterHistory(*this);
                for (auto& delay : customDelay) {
                    for (auto& ring : delay.ring) std::fill(ring.begin(), ring.end(), 0.0f);
                    delay.writePos = 0;
                }
                for (auto& conv : customConvolution) {
                    for (auto& partitions : conv.fdlReal) {
                        for (auto& partition : partitions) std::fill(partition.begin(), partition.end(), 0.0f);
                    }
                    for (auto& partitions : conv.fdlImag) {
                        for (auto& partition : partitions) std::fill(partition.begin(), partition.end(), 0.0f);
                    }
                    for (auto& overlap : conv.overlap) std::fill(overlap.begin(), overlap.end(), 0.0f);
                    conv.fdlCursor = 0;
                    conv.partitionOffset = 0;
                    conv.pendingTail = 0;
                }
                if (IsSampler()) {
                    Ngs2ReplaySampler(*this);
                    pausedAfterDecode = false;
                    Ngs2ResetFilterHistory(*this);
                }
                if (Ngs2HasPitchShift(*this) || IsSampler() || IsMixer()) {
                    Ngs2RestartPitchShift(*this);
                    outputTransition = Ngs2VoiceTransition::None;
                }
                state = Ngs2PlayState::Playing;
                stateFlags |= SCE_NGS2_VOICE_STATE_FLAG_INUSE;
                if (userFxHandler) userFxFlags |= 3;
                for (auto& fx : customUserFx) if (fx.handler) fx.flags |= 3;
                for (auto& fx : userFx) {
                    if (fx.configured) {
                        std::copy(fx.controlParam.begin(), fx.controlParam.end(), fx.param.begin());
                        fx.active = true;
                    }
                    fx.flags |= 3;
                }
                for (auto& port : ports) port.mixed = false;
            }
            break;
        case SCE_NGS2_VOICE_EVENT_STOP:
            if (state == Ngs2PlayState::Playing || state == Ngs2PlayState::Paused) {
                state = Ngs2PlayState::Stopped;
                if (Ngs2HasPitchShift(*this) || IsSampler() || IsMixer()) outputTransition = Ngs2VoiceTransition::Stop;
            }
            break;
        case SCE_NGS2_VOICE_EVENT_STOP_IMM:
        case SCE_NGS2_VOICE_EVENT_KILL:
            state = Ngs2PlayState::Empty;
            Ngs2ClearReverb(*this);
            Ngs2RestartPitchShift(*this);
            outputTransition = Ngs2VoiceTransition::None;
            break;
        case SCE_NGS2_VOICE_EVENT_PAUSE:
            if (state == Ngs2PlayState::Playing) {
                state = Ngs2PlayState::Paused;
                if (!PS4_LIBRARY && rack->rackId == SCE_NGS2_RACK_ID_SAMPLER && outputTransition == Ngs2VoiceTransition::Resume) {
                    outputTransition = Ngs2VoiceTransition::PauseAfterResume;
                } else if (Ngs2HasPitchShift(*this) || IsSampler() || IsMixer()) {
                    outputTransition = Ngs2VoiceTransition::Pause;
                }
            }
            break;
        case SCE_NGS2_VOICE_EVENT_RESUME:
            if (state == Ngs2PlayState::Paused) {
                state = Ngs2PlayState::Playing;
                if (!PS4_LIBRARY && rack->rackId == SCE_NGS2_RACK_ID_SAMPLER && outputTransition == Ngs2VoiceTransition::Pause &&
                    (stateFlags & SCE_NGS2_VOICE_STATE_FLAG_PAUSED) == 0) {
                    outputTransition = Ngs2VoiceTransition::None;
                } else if (Ngs2HasPitchShift(*this) || IsSampler() || IsMixer()) {
                    outputTransition = Ngs2VoiceTransition::Resume;
                }
            }
            break;
        default: throw std::invalid_argument("NGS2: unknown voice event " + Ngs2Hex(eventId));
    }
}

static std::uint32_t PendingChannels(const Ngs2Voice& voice);

static void ValidateDeferredEvent(const Ngs2Voice& voice, std::uint32_t event) {
    if (PS4_LIBRARY && event == 0) return;
    if (PS4_LIBRARY && event != 0 && (event & ~0x3fu) == 0) {
        if ((event & SCE_NGS2_VOICE_EVENT_PLAY) != 0 && PendingChannels(voice) == 0) throw Ngs2ReturnCode{SCE_NGS2_ERROR_INVALID_VOICE_ACCESS};
        if (!voice.IsSampler() && !voice.IsMixer() && !voice.IsReverb()) throw std::runtime_error("NGS2: deferred events for this voice configuration are not implemented");
        return;
    }
    if (event == SCE_NGS2_VOICE_EVENT_PLAY && PendingChannels(voice) == 0) throw Ngs2ReturnCode{SCE_NGS2_ERROR_INVALID_VOICE_ACCESS};
    if (!voice.IsSampler() && !voice.IsMixer() && !voice.IsReverb()) throw std::runtime_error("NGS2: deferred events for this voice configuration are not implemented");
    switch (event) {
        case SCE_NGS2_VOICE_EVENT_PLAY:
        case SCE_NGS2_VOICE_EVENT_STOP:
        case SCE_NGS2_VOICE_EVENT_STOP_IMM:
        case SCE_NGS2_VOICE_EVENT_KILL:
        case SCE_NGS2_VOICE_EVENT_PAUSE:
        case SCE_NGS2_VOICE_EVENT_RESUME: return;
        default: throw std::runtime_error("NGS2: this deferred voice event is not implemented");
    }
}

static void PublishPendingEvent(Ngs2Voice& voice, const Ngs2PendingControl& control) {
    const auto* event = std::get_if<std::uint32_t>(&control);
    if (event == nullptr) return;
    if (PS4_LIBRARY && (*event & SCE_NGS2_VOICE_EVENT_KILL) != 0) {
        voice.pendingPlay = false;
        if (!voice.IsMastering()) voice.KillForRender(true);
    } else if (PS4_LIBRARY && (*event & SCE_NGS2_VOICE_EVENT_PLAY) != 0) {
        voice.pendingPlay = true;
        if (Ngs2HasPitchShift(voice)) voice.KillForRender(false);
    } else if (*event == SCE_NGS2_VOICE_EVENT_PLAY) {
        voice.pendingPlay = true;
        if (Ngs2HasPitchShift(voice)) voice.KillForRender(false);
    } else if (*event == SCE_NGS2_VOICE_EVENT_KILL) {
        voice.pendingPlay = false;
        if (!voice.IsMastering()) voice.KillForRender(true);
    }
}

static bool DeferringControls(const Ngs2Voice& voice) {
    return (voice.rack->system != nullptr && (voice.rack->system->processingVoices || voice.rack->system->jobsExecuting)) || !voice.pendingControls.empty();
}

static void EnqueueControl(Ngs2Voice& voice, Ngs2PendingControl control) {
    if (PS4_LIBRARY && std::holds_alternative<std::uint32_t>(control) && std::get<std::uint32_t>(control) == 0) return;
    voice.pendingControls.push_back(std::move(control));
    PublishPendingEvent(voice, voice.pendingControls.back());
}

void Ngs2Voice::ResetSetup() {
    Ngs2ResetUserFx2(*this);
    for (auto& gain : customGain) if (gain.configured) gain.lifecycleUnknown = true;
    ++waveformRevision;
    SetEvent(SCE_NGS2_VOICE_EVENT_STOP_IMM);
    Ngs2ResetCustomReverb(*this);
    Ngs2ResetPitchShift(*this);
    if (rack != nullptr && rack->system != nullptr &&
        std::any_of(ports.begin(), ports.end(), [](const Ngs2Port& port) { return port.dest != nullptr; })) {
        ++rack->system->topologyGeneration;
    }
    std::fill(ports.begin(), ports.end(), Ngs2Port{});
    for (auto& matrix : matrices) matrix.clear();
    filters.clear();
    if (!PS4_LIBRARY && rack->rackId == SCE_NGS2_RACK_ID_MASTERING) compressor = {};
    else compressor.gain.fill(1.0f);
    masteringGain.reset();
    renderedMasteringGain.reset();
    masteringLfe = {};
    channels = 0;
    inputChannels = 0;
    sampleRate = 0;
    waveformType = 0;
    atrac9 = {};
    vag = {};
    pitch = 1.0f;
    phase = 0;
    blocks.clear();
    samplerReplayBlocks.clear();
    samplerWritePosition = 0;
    acceptsBlocks = true;
    Ngs2PublishBlockQueue(*this);
    decodedSamples = 0;
    decodedBytes = 0;
    waveformData = nullptr;
    waveformUserData = 0;
    userFxHandler = nullptr;
    userFxData = {};
    userFxFlags = 0;
    callback = nullptr;
    callbackData = 0;
    callbackFlags = 0;
    peakMeterHistory.clear();
    masteringChannelPeaks.clear();
    peakMeterMode = 0;
    peakMeterCount = 0;
    peakMeterCursor = 0;
    peakHeight = 0.0f;
}

static Ngs2Port& PortAt(Ngs2Voice& voice, std::uint32_t port) {
    if (port >= voice.ports.size()) throw std::invalid_argument("NGS2: voice port " + std::to_string(port) + " is out of range");
    return voice.ports[port];
}

static void SetMatrixLevels(Ngs2Voice& voice, std::uint32_t matrixId, const float* levels, std::uint32_t numLevels) {
    if (numLevels == 0 && voice.channels == 0 && matrixId < voice.matrices.size()) {
        if (!PS4_LIBRARY && levels == nullptr) throw Ngs2ReturnCode{INVALID_MATRIX_LEVELS_ADDRESS};
        voice.matrices[matrixId].clear();
        return;
    }
    if (matrixId >= voice.matrices.size() || numLevels == 0 || numLevels > NGS2_MAX_RACK_CHANNELS * NGS2_MAX_RACK_CHANNELS || levels == nullptr) {
        APS5_INVALID_ARG_EX;
    }
    std::vector<float> localLevels(numLevels);
    if (!ReadGuestBytes(localLevels.data(), levels, localLevels.size() * sizeof(float))) {
        throw Ngs2ReturnCode{SCE_NGS2_ERROR_INVALID_OUT_ADDRESS};
    }
    auto& matrix = voice.matrices[matrixId];
    matrix.resize(numLevels);
    for (std::uint32_t i = 0; i < numLevels; i++) matrix[i] = std::clamp(localLevels[i], -MAX_MATRIX_LEVEL, MAX_MATRIX_LEVEL);
}

static void SetPortMatrix(Ngs2Voice& voice, std::uint32_t port, std::int32_t matrixId) {
    if (matrixId < -1 || matrixId >= static_cast<std::int32_t>(voice.matrices.size())) APS5_INVALID_ARG_EX;
    PortAt(voice, port).matrix = matrixId;
}

static bool EmptySamplerFormat(const Ngs2WaveformFormat& format) {
    return format.waveform_type == 0 && format.num_channels == 0 && format.sample_rate == 0;
}

static void ValidateSamplerFormat(const Ngs2WaveformFormat& format) {
    if (format.waveform_type != SCE_NGS2_WAVEFORM_TYPE_ATRAC9 && format.waveform_type != SCE_NGS2_WAVEFORM_TYPE_VAG) Ngs2PcmSampleBytes(format.waveform_type);
    if (format.waveform_type == SCE_NGS2_WAVEFORM_TYPE_VAG && format.config_data != 0) throw std::runtime_error("NGS2: configured VAG waveforms are not implemented");
    if (format.waveform_type != SCE_NGS2_WAVEFORM_TYPE_PCM_I16L && format.waveform_type != SCE_NGS2_WAVEFORM_TYPE_ATRAC9 && format.config_data != 0) {
        throw std::runtime_error("NGS2: configured PCM waveforms are not implemented");
    }
    if (format.frame_offset != 0 || format.frame_margin != 0) throw std::runtime_error("NGS2: waveform frame offset and margin are not implemented");
    if (format.num_channels == 0 || format.num_channels > NGS2_MAX_CHANNELS || format.sample_rate == 0) APS5_INVALID_ARG_EX;
    Ngs2Atrac9Frame frame;
    if (format.waveform_type == SCE_NGS2_WAVEFORM_TYPE_ATRAC9 && !Ngs2Atrac9FrameInfo(format, frame)) {
        throw std::invalid_argument("NGS2: the ATRAC9 config does not match the waveform format");
    }
}

static bool IgnoredFlagBitsRan(std::uint32_t waveformType, const Ngs2SamplerVoiceWaveformBlocksParam& param) {
    static constexpr std::uint32_t WITHOUT_BLOCKS[] = {0x8, 0x9, 0xA, 0xC, 0x18, 0x20, 0x30, 0x40, 0x80, 0x100, 0x200, 0x80000000};
    static constexpr std::uint32_t WITH_ONE_BLOCK[] = {0x8, 0x9, 0xC, 0x18, 0x30, 0x40, 0x80, 0x100, 0x200, 0x80000000};
    if (waveformType == SCE_NGS2_WAVEFORM_TYPE_ATRAC9 || param.num_blocks > 1) return false;
    const auto ran = [&](const auto& values) { return std::find(std::begin(values), std::end(values), param.flags) != std::end(values); };
    return param.num_blocks == 0 ? ran(WITHOUT_BLOCKS) : ran(WITH_ONE_BLOCK);
}

static void ValidateBlocks(std::uint32_t channels, std::uint32_t waveformType, const Ngs2SamplerVoiceWaveformBlocksParam& param) {
    constexpr std::uint32_t knownFlags = SCE_NGS2_WAVEFORM_BLOCKS_FLAG_CONTINUE | SCE_NGS2_WAVEFORM_BLOCKS_FLAG_APPEND | SCE_NGS2_WAVEFORM_BLOCKS_FLAG_RESET | SCE_NGS2_WAVEFORM_BLOCKS_FLAG_SILENCE;
    if ((param.flags & ~knownFlags) != 0 && !IgnoredFlagBitsRan(waveformType, param)) throw std::runtime_error("NGS2: waveform block flags " + Ngs2Hex(param.flags) + " are not implemented");
    if (param.num_blocks != 0 && (channels == 0 || param.blocks == nullptr || param.data == nullptr)) APS5_INVALID_ARG_EX;
}

struct Ngs2SamplerShape {
    std::uint32_t channels;
    std::uint32_t waveformType;
    Ngs2Atrac9Frame frame;
    std::size_t blocks;
    bool accepts;
    const std::uint8_t* end;
    std::uintptr_t lastUserData;
    bool decodePending;
    std::uint32_t tailBytes;
    bool pcmStarted = false;
    bool replaySaved = false;
};

static bool IsAddBlocks(const Ngs2Voice& voice, std::uint32_t id) {
    return (id >> 16) == voice.rack->rackId && (id == SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS || id == SCE_NGS2_CUSTOM_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS);
}

static bool IsSamplerSetup(const Ngs2Voice& voice, std::uint32_t id) {
    return voice.IsSampler() && (id >> 16) == voice.rack->rackId && (id == SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP || id == SCE_NGS2_CUSTOM_SAMPLER_VOICE_PARAM_SETUP);
}

void Ngs2PublishBlockCount(Ngs2Voice& voice) {
    std::atomic_ref<std::uint32_t>(voice.queuedBlocks).store(static_cast<std::uint32_t>(voice.blocks.size()), std::memory_order_release);
}

void Ngs2PublishBlockQueue(Ngs2Voice& voice) {
    voice.queuedTailEnd = nullptr;
    voice.queuedTailUserData = 0;
    voice.queuedTailBytes = 0;
    if (!voice.blocks.empty()) {
        const auto& last = voice.blocks.back();
        voice.queuedTailEnd = last.data != nullptr ? last.data + last.info.data_size : nullptr;
        voice.queuedTailUserData = last.info.user_data;
        voice.queuedTailBytes = last.info.data_size;
    }
    Ngs2PublishBlockCount(voice);
}

static Ngs2SamplerShape CurrentShape(const Ngs2Voice& voice) {
    const bool jobs = voice.rack->system != nullptr && voice.rack->system->jobsExecuting;
    const bool rendering = jobs || (voice.rack->system != nullptr && voice.rack->system->processingVoices);
    const auto count = std::atomic_ref<std::uint32_t>(voice.queuedBlocks).load(std::memory_order_acquire);
    const bool pcmStarted = !PS4_LIBRARY && voice.waveformType == SCE_NGS2_WAVEFORM_TYPE_PCM_I16L &&
                            (rendering ? std::atomic_ref<bool>(voice.pcmCursorPossible).load(std::memory_order_acquire)
                                       : !voice.blocks.empty() && voice.blocks.front().started);
    return {voice.channels, voice.waveformType, {voice.atrac9.frameSamples, voice.atrac9.framesInSuperframe, voice.atrac9.superframeBytes},
            count, voice.acceptsBlocks, voice.queuedTailEnd, voice.queuedTailUserData,
            jobs ? voice.decodePendingAtGrain : Ngs2DecodePending(voice), voice.queuedTailBytes, pcmStarted, !voice.samplerReplayBlocks.empty()};
}

static bool EmptyFloatBlock(std::uint32_t waveformType, std::uint32_t flags, const Ngs2WaveformBlock& block) {
    return !PS4_LIBRARY && waveformType == SCE_NGS2_WAVEFORM_TYPE_PCM_F32L &&
           (flags == 0 || flags == SCE_NGS2_WAVEFORM_BLOCKS_FLAG_SILENCE) &&
           block.data_size == 0 && block.num_repeats == 0 && block.num_skip_samples == 0;
}

static const std::uint8_t* BlockData(std::uint32_t waveformType, const Ngs2SamplerVoiceWaveformBlocksParam& param, const Ngs2WaveformBlock& block) {
    const auto* data = static_cast<const std::uint8_t*>(param.data);
    if (data == nullptr || EmptyFloatBlock(waveformType, param.flags, block)) return data;
    return data + block.data_offset;
}

static bool QueueBlocks(Ngs2SamplerShape& shape, const Ngs2SamplerVoiceWaveformBlocksParam& blocks, std::uint32_t maxBlocks) {
    const bool reset = (blocks.flags & SCE_NGS2_WAVEFORM_BLOCKS_FLAG_RESET) != 0;
    if (!shape.accepts && !reset) return false;
    std::size_t size = reset ? 0 : shape.blocks;
    const auto* end = size != 0 ? shape.end : nullptr;
    auto lastUserData = size != 0 ? shape.lastUserData : 0;
    std::uint32_t tailBytes = size != 0 ? shape.tailBytes : 0;
    const auto superframeBytes = shape.waveformType == SCE_NGS2_WAVEFORM_TYPE_ATRAC9 ? shape.frame.superframeBytes : 0;
    for (std::uint32_t i = 0; blocks.blocks != nullptr && i < blocks.num_blocks; ++i) {
        const auto& block = blocks.blocks[i];
        const auto* data = BlockData(shape.waveformType, blocks, block);
        if (block.data_size == 0 && block.num_samples == 0) continue;
        if ((blocks.flags & SCE_NGS2_WAVEFORM_BLOCKS_FLAG_APPEND) == 0 || data != end || block.user_data != lastUserData ||
            (superframeBytes != 0 && tailBytes % superframeBytes == 0)) {
            ++size;
            tailBytes = 0;
        }
        tailBytes += block.data_size;
        end = data == nullptr ? nullptr : data + block.data_size;
        lastUserData = block.user_data;
    }
    if (size > std::max(1u, maxBlocks)) return false;
    if (reset && (size == 0 || (blocks.flags & SCE_NGS2_WAVEFORM_BLOCKS_FLAG_APPEND) != 0)) shape.pcmStarted = false;
    shape.blocks = size;
    shape.replaySaved = size != 0 || (!reset && shape.replaySaved);
    shape.accepts = (blocks.flags & SCE_NGS2_WAVEFORM_BLOCKS_FLAG_CONTINUE) != 0;
    shape.end = end;
    shape.lastUserData = lastUserData;
    shape.tailBytes = tailBytes;
    return true;
}

static constexpr std::size_t VAG_FRAME_BYTES = 16;

static bool CanLoopPcmPastData(const Ngs2SamplerVoiceWaveformBlocksParam& param, std::uint32_t index, std::size_t frameBytes, bool preservePcm) {
    const auto& block = param.blocks[index];
    if (block.num_repeats <= 1 || block.num_skip_samples != 0 || block.data_size < frameBytes || block.data_size % frameBytes != 0) return false;
    const auto nonempty = [](const Ngs2WaveformBlock& entry) { return entry.num_samples != 0 || entry.data_size != 0; };
    const auto* end = param.blocks + param.num_blocks;
    const auto* next = std::find_if(param.blocks + index + 1, end, nonempty);
    if (block.num_repeats == UINT32_MAX) {
        return next != end || std::any_of(param.blocks, param.blocks + index, [&](const Ngs2WaveformBlock& previous) {
            return previous.num_repeats == UINT32_MAX && nonempty(previous);
        });
    }
    if (PS4_LIBRARY || next == end || next->num_samples == 0 || next->data_size % frameBytes != 0) return false;
    if (preservePcm && std::none_of(param.blocks, param.blocks + index, nonempty)) return false;
    const auto nextSamples = static_cast<std::uint64_t>(next->num_skip_samples) + next->num_samples;
    const auto frames = block.data_size / frameBytes;
    const auto passes = 1 + (block.num_samples - 1) / frames;
    return nextSamples * frameBytes <= next->data_size && block.num_repeats % passes == 0;
}

static void CheckBlocks(const Ngs2SamplerShape& shape, const Ngs2SamplerVoiceWaveformBlocksParam& param) {
    const bool reset = (param.flags & SCE_NGS2_WAVEFORM_BLOCKS_FLAG_RESET) != 0;
    if (!shape.accepts && !reset) throw Ngs2ReturnCode{FULL_WAVEFORM_BLOCKS};
    if (PS4_LIBRARY && shape.channels == 0 && param.num_blocks != 0) throw Ngs2ReturnCode{FULL_WAVEFORM_BLOCKS};
    ValidateBlocks(shape.channels, shape.waveformType, param);
    const bool atrac9 = shape.waveformType == SCE_NGS2_WAVEFORM_TYPE_ATRAC9;
    const bool vag = shape.waveformType == SCE_NGS2_WAVEFORM_TYPE_VAG;
    const bool compressed = atrac9 || vag;
    const std::size_t vagFrameBytes = vag ? VAG_FRAME_BYTES * shape.channels : 0;
    const std::size_t frameBytes = shape.channels == 0 || compressed ? 0 : shape.channels * Ngs2PcmSampleBytes(shape.waveformType);
    if ((param.flags & SCE_NGS2_WAVEFORM_BLOCKS_FLAG_APPEND) != 0) {
        if (vag && reset && param.num_blocks != 0) throw std::runtime_error("NGS2: appending VAG data with a reset is not implemented");
        const bool leadingStereoPiece = !PS4_LIBRARY && !reset && !compressed && shape.channels == 2 && shape.waveformType == SCE_NGS2_WAVEFORM_TYPE_PCM_I16L &&
                                   param.num_blocks == 1 && param.blocks[0].data_size != 0 && shape.blocks == 0 && !shape.decodePending && !shape.replaySaved;
        const bool leadingPiece = !reset && !compressed && param.num_blocks == 1 && param.blocks[0].data_size != 0 && (shape.channels == 1 || leadingStereoPiece);
        if (param.num_blocks != 0 && (reset || shape.blocks == 0) && !shape.decodePending && !leadingPiece) throw std::invalid_argument("NGS2: appending data requires a waveform");
        for (std::uint32_t i = 0; i < param.num_blocks; ++i) {
            if (param.blocks[i].data_size != 0 && !compressed && param.blocks[i].data_size % frameBytes != 0 && !leadingStereoPiece) {
                throw std::runtime_error("NGS2: appending a partial PCM frame is not implemented");
            }
            if (vag) {
                if (param.blocks[i].data_size % vagFrameBytes != 0) throw std::runtime_error("NGS2: appending a partial VAG frame is not implemented");
                Ngs2CheckVag(shape.channels, static_cast<const std::uint8_t*>(param.data) + param.blocks[i].data_offset, param.blocks[i].data_size);
            }
        }
        return;
    }
    const bool accepts = (param.flags & SCE_NGS2_WAVEFORM_BLOCKS_FLAG_CONTINUE) != 0;
    const bool allowsSilence = (param.flags & SCE_NGS2_WAVEFORM_BLOCKS_FLAG_SILENCE) != 0;
    const bool streamablePcm = shape.waveformType == SCE_NGS2_WAVEFORM_TYPE_PCM_I16L ||
                               (!PS4_LIBRARY && shape.waveformType == SCE_NGS2_WAVEFORM_TYPE_PCM_F32L);
    for (std::uint32_t i = 0; i < param.num_blocks; i++) {
        const auto& block = param.blocks[i];
        if (block.num_samples == 0 && block.data_size == 0) continue;
        if (EmptyFloatBlock(shape.waveformType, param.flags, block)) continue;
        if (allowsSilence && block.data_size == 0) {
            if (shape.waveformType != SCE_NGS2_WAVEFORM_TYPE_PCM_I16L) throw std::runtime_error("NGS2: a dataless waveform block under the silence flag is not implemented for this format");
            continue;
        }
        const std::uint64_t bytes = atrac9 ? Ngs2Atrac9BlockBytes(shape.frame, block)
                                  : vag ? Ngs2VagBlockBytes(shape.channels, block)
                                  : (static_cast<std::uint64_t>(block.num_skip_samples) + block.num_samples) * frameBytes;
        const bool streaming = block.num_samples != 0 && bytes > block.data_size && streamablePcm &&
                               block.num_skip_samples == 0 && block.num_repeats == 0 && block.data_size >= frameBytes && block.data_size % frameBytes == 0;
        const bool compressedStream = atrac9 && accepts && block.num_repeats == 0;
        const bool vagStream = vag && accepts && block.num_repeats == 0 && block.num_skip_samples == 0 && block.data_size != 0 && block.data_size % vagFrameBytes == 0;
        const bool loopsPastData = !compressed && bytes > block.data_size && CanLoopPcmPastData(param, i, frameBytes, reset && shape.pcmStarted);
        if (block.num_samples == 0 || (bytes > block.data_size && !streaming && !compressedStream && !vagStream && !loopsPastData)) {
            throw std::invalid_argument("NGS2: waveform block " + std::to_string(i) + " does not fit its data");
        }
        if (vag) Ngs2CheckVag(shape.channels, static_cast<const std::uint8_t*>(param.data) + block.data_offset, std::min<std::size_t>(bytes, block.data_size));
    }
}

static const Ngs2VoiceParamHeader& PendingParam(const Ngs2ParamControl& control) {
    return *reinterpret_cast<const Ngs2VoiceParamHeader*>(control.param.data());
}

static bool IsMasteringSetup(std::uint32_t id) {
    return id == SCE_NGS2_MASTERING_VOICE_PARAM_SETUP || id == SCE_NGS2_CUSTOM_MASTERING_VOICE_PARAM_SETUP;
}

static bool AdvanceSetup(const Ngs2Voice& voice, const Ngs2VoiceParamHeader& param, std::uint32_t& channels) {
    if (IsSamplerSetup(voice, param.id)) {
        const auto& format = reinterpret_cast<const Ngs2SamplerVoiceSetupParam&>(param).format;
        if (EmptySamplerFormat(format) && channels != 0) return false;
        channels = format.num_channels;
        return true;
    }
    if (IsMasteringSetup(param.id)) {
        channels = reinterpret_cast<const Ngs2MasteringVoiceSetupParam&>(param).num_io_channels;
        return true;
    }
    if (param.id == SCE_NGS2_CUSTOM_SUBMIXER_VOICE_PARAM_SETUP) {
        channels = reinterpret_cast<const Ngs2CustomSubmixerVoiceSetupParam&>(param).num_output_channels;
        return Ngs2HasPitchShift(voice);
    }
    if (param.id == SCE_NGS2_SUBMIXER_VOICE_PARAM_SETUP) {
        channels = reinterpret_cast<const Ngs2SubmixerVoiceSetupParam&>(param).num_io_channels;
        return true;
    }
    return false;
}

static Ngs2SamplerShape PendingShape(const Ngs2Voice& voice) {
    auto shape = CurrentShape(voice);
    bool restart = false;
    for (const auto& control : voice.pendingControls) {
        if (const auto* event = std::get_if<std::uint32_t>(&control)) {
            if (*event == SCE_NGS2_VOICE_EVENT_PLAY) restart = true;
            else if (*event == SCE_NGS2_VOICE_EVENT_KILL) restart = false;
            continue;
        }
        const auto* value = std::get_if<Ngs2ParamControl>(&control);
        if (restart && (value != nullptr || std::holds_alternative<Ngs2ConvolutionControl>(control))) shape.pcmStarted = false;
        if (value == nullptr) continue;
        const auto& param = PendingParam(*value);
        if (AdvanceSetup(voice, param, shape.channels)) {
            Ngs2Atrac9Frame frame;
            if (IsSamplerSetup(voice, param.id) && shape.channels != 0) {
                const auto& format = reinterpret_cast<const Ngs2SamplerVoiceSetupParam&>(param).format;
                if (format.waveform_type == SCE_NGS2_WAVEFORM_TYPE_ATRAC9) Ngs2Atrac9FrameInfo(format, frame);
                shape = {shape.channels, format.waveform_type, frame, 0, true, nullptr, 0, false, 0};
            } else shape = {shape.channels, 0, frame, 0, true, nullptr, 0, false, 0};
        } else if (IsAddBlocks(voice, param.id)) {
            auto blocks = reinterpret_cast<const Ngs2SamplerVoiceWaveformBlocksParam&>(param);
            if (blocks.blocks != nullptr) blocks.blocks = value->blocks.data();
            QueueBlocks(shape, blocks, voice.rack->maxWaveformBlocks);
        }
    }
    if (restart) shape.pcmStarted = false;
    return shape;
}

static std::uint32_t PendingChannels(const Ngs2Voice& voice) {
    auto channels = voice.channels;
    for (const auto& control : voice.pendingControls)
        if (const auto* value = std::get_if<Ngs2ParamControl>(&control)) AdvanceSetup(voice, PendingParam(*value), channels);
    return channels;
}

std::uint32_t Ngs2PendingChannels(const Ngs2Voice& voice) {
    return PendingChannels(voice);
}

static Ngs2Voice* FindPatchDest(Ngs2Handle handle) {
    if (auto* dest = Ngs2FindVoice(handle)) return dest;
    auto* rack = Ngs2FindRack(handle);
    return rack != nullptr && !rack->voices.empty() ? &rack->voices.front() : nullptr;
}

static bool PatchDestGone(const Ngs2ParamControl& control) {
    const auto& patch = reinterpret_cast<const Ngs2VoicePatchParam&>(PendingParam(control));
    return control.destDestroyed || (patch.dest_handle != 0 && FindPatchDest(patch.dest_handle) == nullptr);
}

void Ngs2DetachPendingPatches(Ngs2Voice& voice, const Ngs2Rack& rack) {
    for (auto& control : voice.pendingControls) {
        auto* value = std::get_if<Ngs2ParamControl>(&control);
        if (value == nullptr || PendingParam(*value).id != SCE_NGS2_VOICE_PARAM_PATCH) continue;
        const auto handle = reinterpret_cast<const Ngs2VoicePatchParam&>(PendingParam(*value)).dest_handle;
        const bool named = handle == reinterpret_cast<Ngs2Handle>(&rack) || std::any_of(rack.voices.begin(), rack.voices.end(), [&](const Ngs2Voice& dest) {
            return handle == reinterpret_cast<Ngs2Handle>(&dest);
        });
        if (named) value->destDestroyed = true;
    }
}

static Ngs2ParamControl CopyParam(const Ngs2VoiceParamHeader& param) {
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(&param);
    return {{bytes, bytes + std::max<std::size_t>(param.size, sizeof(Ngs2VoiceParamHeader))}};
}

static bool SetupPending(const Ngs2Voice& voice) {
    return std::any_of(voice.pendingControls.begin(), voice.pendingControls.end(), [&](const auto& control) {
        const auto* value = std::get_if<Ngs2ParamControl>(&control);
        if (!value) return false;
        const auto id = PendingParam(*value).id;
        return IsSamplerSetup(voice, id) || id == SCE_NGS2_SUBMIXER_VOICE_PARAM_SETUP || id == SCE_NGS2_CUSTOM_SUBMIXER_VOICE_PARAM_SETUP || IsMasteringSetup(id);
    });
}

static Ngs2MatrixControl CaptureMatrixControl(const Ngs2Voice& voice, std::uint32_t index, const float* levels, std::uint32_t count) {
    if (count == 0 && index < voice.matrices.size() && PendingChannels(voice) == 0) {
        if (!PS4_LIBRARY && levels == nullptr) throw Ngs2ReturnCode{INVALID_MATRIX_LEVELS_ADDRESS};
        return {index, {}};
    }
    if (index >= voice.matrices.size() || count == 0 || count > NGS2_MAX_RACK_CHANNELS * NGS2_MAX_RACK_CHANNELS || levels == nullptr) APS5_INVALID_ARG_EX;
    Ngs2MatrixControl result{index, std::vector<float>(count)};
    if (!ReadGuestBytes(result.levels.data(), levels, result.levels.size() * sizeof(float))) {
        throw Ngs2ReturnCode{SCE_NGS2_ERROR_INVALID_OUT_ADDRESS};
    }
    for (auto& level : result.levels) level = std::clamp(level, -MAX_MATRIX_LEVEL, MAX_MATRIX_LEVEL);
    return result;
}

static int ControlUserFx2(Ngs2Voice& voice, std::uint32_t index, const Ngs2CustomVoiceUserFx2Param& value) {
    auto& fx = voice.userFx[index];
    const auto& module = voice.rack->userFx[index];
    if (value.data == nullptr && value.data_size != 0) APS5_INVALID_ARG_EX;
    if (!fx.configured) {
        const bool reset = voice.rack->rackId == SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER && SetupPending(voice);
        fx.controlParam = reset ? fx.initialParam : fx.param;
    }
    fx.configured = true;
    Ngs2UserFx2ControlContext context{value.data, value.data_size, voice.rack->userFxCommon[index].data(), fx.controlParam.data(), module.user_data, {}};
    const Ngs2ControlFrame frame(voice);
    int result;
    {
        const Ngs2Unlocked unlocked;
        result = module.control_handler(&context);
    }
    if (result < 0) return result;
    if (DeferringControls(voice)) EnqueueControl(voice, Ngs2UserFxControl{index, fx.controlParam});
    else {
        std::copy(fx.controlParam.begin(), fx.controlParam.end(), fx.param.begin());
        fx.active = true;
        fx.flags |= 2;
    }
    return SCE_NGS2_OK;
}

static Ngs2Voice* PatchDest(const Ngs2Voice& voice, const Ngs2VoicePatchParam& patch);

static void CheckSubmixerFilter(const Ngs2Voice& voice, const Ngs2SamplerVoiceFilterParam& param) {
    if (param.index >= voice.rack->maxFilters) APS5_INVALID_ARG_EX;
    if (param.type != 0) throw std::runtime_error("NGS2: submixer filter type " + std::to_string(param.type) + " is not implemented");
}

static void CheckSubmixerCompressor(const Ngs2SubmixerVoiceCompressorParam& param) {
    const auto flags = param.flags;
    if (PS4_LIBRARY && (flags & 1u) != 0) return;
    if ((flags & ~0x3fu) != 0 || (PS4_LIBRARY ? (flags & 4u) != 0 : ((flags & 0x6u) == 0x6u || (flags & 0x30u) == 0x30u))) {
        throw std::runtime_error("NGS2: submixer compressor flags " + Ngs2Hex(flags) + " are not implemented");
    }
    if ((flags & 1u) != 0) return;
    if (!(param.knee >= 0.0f && param.knee <= 2.0f)) throw std::runtime_error("NGS2: a submixer compressor knee outside 0 to 2 is not implemented");
    if (!(param.threshold > 0.0f) || !std::isfinite(param.threshold) || !std::isfinite(param.ratio) || !std::isfinite(param.level) ||
        !(param.attack_time >= 0.0f) || !std::isfinite(param.attack_time) || !(param.release_time >= 0.0f) || !std::isfinite(param.release_time)) {
        throw std::runtime_error("NGS2: submixer compressor values outside the measured range are not implemented");
    }
}

static void SetVoiceCompressor(Ngs2Voice& voice, const Ngs2SubmixerVoiceCompressorParam& param) {
    auto& compressor = voice.compressor;
    if (!compressor.configured) compressor.gain.fill(1.0f);
    compressor.param = param;
    compressor.configured = true;
}

static void CheckFilter(const Ngs2Voice& voice, const Ngs2SamplerVoiceFilterParam& param) {
    if (param.header.size < sizeof(Ngs2SamplerVoiceFilterParam)) throw Ngs2ReturnCode{SCE_NGS2_ERROR_INVALID_VOICE_CONTROL_SIZE};
    if (param.index >= voice.rack->maxFilters) throw Ngs2ReturnCode{PS4_LIBRARY ? SCE_NGS2_ERROR_PS4_INVALID_FILTER_INDEX : SCE_NGS2_ERROR_INVALID_PARAM_ID};
    if (!PS4_LIBRARY && param.type >= 12) throw Ngs2ReturnCode{SCE_NGS2_ERROR_INVALID_FILTER_TYPE};
    if (PS4_LIBRARY ? param.location >= PS4_MAX_FILTER_LOCATIONS : param.location >= std::uint64_t{2} + voice.ports.size()) {
        throw Ngs2ReturnCode{PS4_LIBRARY ? SCE_NGS2_ERROR_PS4_INVALID_FILTER_LOCATION : SCE_NGS2_ERROR_INVALID_MODULE_LOCATION};
    }
}

static bool IsMasteringEffect(const Ngs2Voice& voice, std::uint32_t id) {
    return !PS4_LIBRARY && voice.rack->rackId == SCE_NGS2_RACK_ID_MASTERING &&
        (id == SCE_NGS2_MASTERING_VOICE_PARAM_LFE || id == SCE_NGS2_MASTERING_VOICE_PARAM_LIMITER || id == SCE_NGS2_MASTERING_VOICE_PARAM_PEAK_METER);
}

static std::uint32_t CheckMasteringSetup(const Ngs2Voice& voice, const Ngs2VoiceParamHeader& param, bool queued) {
    const auto channels = ParamAs<Ngs2MasteringVoiceSetupParam>(param).num_io_channels;
    RejectPs4Channels(voice, channels);
    const bool pendingMixer = queued && std::any_of(voice.pendingControls.begin(), voice.pendingControls.end(), [](const auto& control) {
        const auto* value = std::get_if<Ngs2ParamControl>(&control);
        return value && (PendingParam(*value).id & ~0xffu) == SCE_NGS2_CUSTOM_VOICE_PARAM_CHANNEL_MIXER;
    });
    if (pendingMixer || std::any_of(voice.customChannelMixer.begin(), voice.customChannelMixer.end(), [](const auto& mixer) { return mixer.configured; })) {
        throw std::runtime_error("NGS2: a mastering setup after a channel mixer is not implemented");
    }
    if (channels == 0 || channels > voice.rack->maxChannels) APS5_INVALID_ARG_EX;
    return channels;
}

static void CheckMasteringEffect(const Ngs2VoiceParamHeader& param) {
    if (param.size < sizeof(Ngs2MasteringVoiceEffectParam)) throw Ngs2ReturnCode{SCE_NGS2_ERROR_INVALID_VOICE_CONTROL_SIZE};
    const auto& effect = reinterpret_cast<const Ngs2MasteringVoiceEffectParam&>(param);
    if (param.id == SCE_NGS2_MASTERING_VOICE_PARAM_PEAK_METER && effect.enable_flag > 2) throw Ngs2ReturnCode{SCE_NGS2_ERROR_INVALID_PEAK_METER_MODE};
    if (param.id == SCE_NGS2_MASTERING_VOICE_PARAM_LFE && effect.enable_flag != 0 && std::bit_cast<std::int32_t>(effect.value) < 0) {
        throw std::runtime_error("NGS2: mastering LFE cutoff with the high bit set is not implemented");
    }
}

static Ngs2SamplerVoiceFilterParam SamplerFilterParam(const Ngs2VoiceParamHeader& param) {
    if (!PS4_LIBRARY || param.size == sizeof(Ngs2SamplerVoiceFilterParam)) {
        if (param.size < sizeof(Ngs2SamplerVoiceFilterParam)) throw Ngs2ReturnCode{SCE_NGS2_ERROR_INVALID_VOICE_CONTROL_SIZE};
        return reinterpret_cast<const Ngs2SamplerVoiceFilterParam&>(param);
    }
    if (param.size != sizeof(Ngs2Ps4SamplerVoiceFilterParam)) throw Ngs2ReturnCode{SCE_NGS2_ERROR_PS4_INVALID_VOICE_CONTROL_SIZE};
    const auto& ps4 = reinterpret_cast<const Ngs2Ps4SamplerVoiceFilterParam&>(param);
    Ngs2SamplerVoiceFilterParam filter{};
    filter.header = {sizeof(filter), 0, param.id};
    filter.index = ps4.index;
    filter.location = ps4.location;
    filter.channel_mask = ps4.channel_mask;
    filter.type = ps4.type;
    filter.frequency = ps4.fcq.frequency;
    filter.q = ps4.fcq.q;
    filter.level = ps4.fcq.level;
    filter.reserved[0] = ps4.fcq.reserved;
    filter.reserved[1] = ps4.fcq.reserved2;
    return filter;
}

static void CheckPeakMeterMode(std::uint32_t detectType) {
    if (detectType > 2) throw Ngs2ReturnCode{SCE_NGS2_ERROR_INVALID_PEAK_METER_MODE};
}

static Ngs2PendingControl CaptureParamControl(Ngs2Voice& voice, const Ngs2VoiceParamHeader& param) {
    if ((param.id & ~0xffu) == SCE_NGS2_CUSTOM_VOICE_PARAM_GAIN) {
        Ngs2CustomGainIndex(voice, param.id);
        ParamAs<Ngs2CustomVoiceGainParam>(param);
        return CopyParam(param);
    }
    if ((param.id & ~0xffu) == SCE_NGS2_CUSTOM_VOICE_PARAM_DELAY) {
        Ngs2CheckDelayControl(voice, param);
        return CopyParam(param);
    }
    if (param.id == SCE_NGS2_VOICE_PARAM_EVENT) {
        const auto event = ParamAs<Ngs2VoiceEventParam>(param).event_id;
        ValidateDeferredEvent(voice, event);
        return event;
    }
    if (param.id == SCE_NGS2_VOICE_PARAM_PORT_VOLUME) {
        auto value = ParamAs<Ngs2VoicePortVolumeParam>(param);
        PortAt(voice, value.port);
        value.level = ClampPortVolume(value.level);
        return value;
    }
    if (param.id == SCE_NGS2_VOICE_PARAM_PORT_MATRIX) {
        const auto value = ParamAs<Ngs2VoicePortMatrixParam>(param);
        PortAt(voice, value.port);
        if (value.matrix_id < -1 || value.matrix_id >= static_cast<std::int32_t>(voice.matrices.size())) APS5_INVALID_ARG_EX;
        return value;
    }
    if (param.id == SCE_NGS2_VOICE_PARAM_MATRIX_LEVELS) {
        const auto& value = ParamAs<Ngs2VoiceMatrixLevelsParam>(param);
        return CaptureMatrixControl(voice, value.matrix_id, value.levels, value.num_levels);
    }
    if (voice.IsSampler() && (param.id == SCE_NGS2_SAMPLER_VOICE_PARAM_PITCH || param.id == SCE_NGS2_CUSTOM_SAMPLER_VOICE_PARAM_PITCH) && (param.id >> 16) == voice.rack->rackId) {
        auto value = ParamAs<Ngs2SamplerVoicePitchParam>(param);
        if (std::isnan(value.ratio)) APS5_INVALID_ARG_EX;
        value.ratio = std::clamp(value.ratio, 0.0f, 4.0f);
        return value;
    }
    if ((voice.rack->rackId == SCE_NGS2_RACK_ID_MASTERING || voice.rack->rackId == SCE_NGS2_RACK_ID_CUSTOM_MASTERING) &&
        (param.id == SCE_NGS2_MASTERING_VOICE_PARAM_GAIN || param.id == SCE_NGS2_CUSTOM_MASTERING_VOICE_PARAM_GAIN) && (param.id >> 16) == voice.rack->rackId) {
        auto value = ParamAs<Ngs2MasteringVoiceGainParam>(param);
        value.fbw_level = std::clamp(value.fbw_level, -MAX_MASTERING_GAIN, MAX_MASTERING_GAIN);
        value.lfe_level = std::clamp(value.lfe_level, -MAX_MASTERING_GAIN, MAX_MASTERING_GAIN);
        return value;
    }
    if ((voice.rack->rackId == SCE_NGS2_RACK_ID_SAMPLER && param.id == SCE_NGS2_SAMPLER_VOICE_PARAM_PEAK_METER) ||
        (voice.rack->rackId == SCE_NGS2_RACK_ID_SUBMIXER && param.id == SCE_NGS2_SUBMIXER_VOICE_PARAM_PEAK_METER)) {
        const auto& meter = ParamAs<Ngs2VoicePeakMeterParam>(param);
        CheckPeakMeterMode(meter.detect_type);
        return meter;
    }
    if (voice.IsReverb() && param.id == SCE_NGS2_REVERB_VOICE_PARAM_I3DL2) {
        Ngs2CheckReverbParams(ParamAs<Ngs2ReverbVoiceI3DL2Param>(param).i3dl2);
        return CopyParam(param);
    }
    if (voice.IsSampler() && (param.id == SCE_NGS2_SAMPLER_VOICE_PARAM_EXIT_LOOP || param.id == SCE_NGS2_CUSTOM_SAMPLER_VOICE_PARAM_EXIT_LOOP) && (param.id >> 16) == voice.rack->rackId)
        return CopyParam(Ngs2VoiceParamHeader{sizeof(Ngs2VoiceParamHeader), 0, param.id});
    if (IsMasteringEffect(voice, param.id)) {
        CheckMasteringEffect(param);
        return CopyParam(param);
    }
    if ((param.id & ~0xffu) == SCE_NGS2_CUSTOM_VOICE_PARAM_PITCH_SHIFT) {
        const auto index = param.id & 0x1fu;
        if (index >= voice.customPitchShift.size() || voice.rack->customModuleIds[index] != SCE_NGS2_CUSTOM_MODULE_ID_PITCH_SHIFT) APS5_INVALID_ARG_EX;
        return ParamAs<Ngs2CustomVoicePitchShiftParam>(param);
    }
    if ((param.id & ~0xffu) == SCE_NGS2_CUSTOM_VOICE_PARAM_CONVOLUTION) {
        return Ngs2CaptureConvolutionControl(voice, param);
    }
    if (voice.rack->rackId == SCE_NGS2_RACK_ID_SUBMIXER && param.id == SCE_NGS2_SUBMIXER_VOICE_PARAM_USER_FX)
        return ParamAs<Ngs2SubmixerVoiceUserFxParam>(param);
    if (voice.rack->rackId == SCE_NGS2_RACK_ID_SAMPLER && param.id == SCE_NGS2_SAMPLER_VOICE_PARAM_USER_FX)
        return ParamAs<Ngs2SamplerVoiceUserFxParam>(param);
    if (voice.rack->rackId == SCE_NGS2_RACK_ID_SUBMIXER && param.id == SCE_NGS2_SUBMIXER_VOICE_PARAM_FILTER) {
        CheckSubmixerFilter(voice, ParamAs<Ngs2SamplerVoiceFilterParam>(param));
        return CopyParam(param);
    }
    if (voice.rack->rackId == SCE_NGS2_RACK_ID_SUBMIXER && param.id == SCE_NGS2_SUBMIXER_VOICE_PARAM_COMPRESSOR) {
        CheckSubmixerCompressor(ParamAs<Ngs2SubmixerVoiceCompressorParam>(param));
        return CopyParam(param);
    }
    if (voice.rack->rackId == SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER && param.id == SCE_NGS2_CUSTOM_SUBMIXER_VOICE_PARAM_SETUP) {
        Ngs2CheckCustomSubmixerSetup(voice, ParamAs<Ngs2CustomSubmixerVoiceSetupParam>(param));
        return CopyParam(param);
    }
    if (voice.IsMastering() && (param.id >> 16) == voice.rack->rackId) {
        if (IsMasteringSetup(param.id)) {
            CheckMasteringSetup(voice, param, true);
            return CopyParam(param);
        }
        if (param.id == SCE_NGS2_MASTERING_VOICE_PARAM_OUTPUT || param.id == SCE_NGS2_CUSTOM_MASTERING_VOICE_PARAM_OUTPUT) {
            ParamAs<Ngs2MasteringVoiceOutputParam>(param);
            return CopyParam(param);
        }
    }
    if (voice.rack->rackId == SCE_NGS2_RACK_ID_SUBMIXER && param.id == SCE_NGS2_SUBMIXER_VOICE_PARAM_SETUP) {
        const auto& value = ParamAs<Ngs2SubmixerVoiceSetupParam>(param);
        if (value.flags != 0) throw std::runtime_error("NGS2: submixer setup flags are not implemented");
        if (value.num_io_channels == 0) APS5_INVALID_ARG_EX;
        RejectPs4Channels(voice, value.num_io_channels);
        if (value.num_io_channels > voice.rack->maxChannels) APS5_INVALID_ARG_EX;
        return CopyParam(param);
    }
    if (IsSamplerSetup(voice, param.id)) {
        const auto& format = ParamAs<Ngs2SamplerVoiceSetupParam>(param).format;
        if (!EmptySamplerFormat(format)) ValidateSamplerFormat(format);
        return CopyParam(param);
    }
    if (voice.IsSampler() && IsAddBlocks(voice, param.id)) {
        const auto& blocks = ParamAs<Ngs2SamplerVoiceWaveformBlocksParam>(param);
        const auto shape = PendingShape(voice);
        if (auto queue = shape; shape.channels != 0 && !QueueBlocks(queue, blocks, voice.rack->maxWaveformBlocks)) throw Ngs2ReturnCode{FULL_WAVEFORM_BLOCKS};
        CheckBlocks(shape, blocks);
        auto result = CopyParam(param);
        if (blocks.blocks != nullptr) result.blocks.assign(blocks.blocks, blocks.blocks + blocks.num_blocks);
        return result;
    }
    if (param.id == SCE_NGS2_VOICE_PARAM_PATCH) {
        const auto& patch = ParamAs<Ngs2VoicePatchParam>(param);
        PortAt(voice, patch.port);
        PatchDest(voice, patch);
        return CopyParam(param);
    }
    if (param.id == SCE_NGS2_VOICE_PARAM_CALLBACK) {
        ParamAs<Ngs2VoiceCallbackParam>(param);
        return CopyParam(param);
    }
    if (param.id == SCE_NGS2_SAMPLER_VOICE_PARAM_FILTER) {
        if (voice.rack->rackId == SCE_NGS2_RACK_ID_CUSTOM_SAMPLER) {
            throw Ngs2ReturnCode{PS4_LIBRARY ? SCE_NGS2_ERROR_PS4_INVALID_VOICE_CONTROL_ID : SCE_NGS2_ERROR_INVALID_PARAM_ID};
        }
        if (voice.rack->rackId != SCE_NGS2_RACK_ID_SAMPLER) throw std::invalid_argument("NGS2: voice param " + Ngs2Hex(param.id) + " belongs to another rack");
        CheckFilter(voice, SamplerFilterParam(param));
        return CopyParam(param);
    }
    if ((voice.rack->rackId == SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER || voice.rack->rackId == SCE_NGS2_RACK_ID_CUSTOM_SAMPLER) &&
        (param.id & ~0x1fu) == SCE_NGS2_CUSTOM_VOICE_PARAM_USER_FX) {
        Ngs2CustomUserFxIndex(voice, param.id);
        return ParamAs<Ngs2CustomVoiceUserFxParam>(param);
    }
    if ((param.id & ~0x1fu) == SCE_NGS2_CUSTOM_VOICE_PARAM_USER_FX2) {
        const auto index = param.id & 0x1fu;
        if (index >= voice.userFx.size() || voice.rack->customModuleIds[index] != SCE_NGS2_CUSTOM_MODULE_ID_USER_FX2) APS5_INVALID_ARG_EX;
        if (voice.rack->userFx[index].control_handler != nullptr) throw std::runtime_error("NGS2: UserFx2 control handlers require immediate dispatch");
        const auto& value = ParamAs<Ngs2CustomVoiceUserFx2Param>(param);
        if (value.data_size != voice.userFx[index].param.size() || (value.data == nullptr && value.data_size != 0)) APS5_INVALID_ARG_EX;
        Ngs2UserFxControl result{index, {}};
        if (value.data_size != 0) {
            const auto* data = static_cast<const std::uint8_t*>(value.data);
            result.param.assign(data, data + value.data_size);
        }
        voice.userFx[index].controlParam = result.param;
        voice.userFx[index].configured = true;
        return result;
    }
    if (Ngs2IsMasteringModuleParam(voice, param.id)) {
        Ngs2CheckMasteringModuleParam(param);
        return CopyParam(param);
    }
    if ((param.id & ~0xffu) == SCE_NGS2_CUSTOM_VOICE_PARAM_CHANNEL_MIXER) {
        Ngs2CustomChannelMixerIndex(voice, param.id);
        return CopyParam(param);
    }
    if ((param.id & ~0x1fu) == SCE_NGS2_CUSTOM_VOICE_PARAM_FILTER) {
        const auto filter = Ngs2CustomFilterParam(voice, param);
        if (!Ngs2IsCustomModuleFilter(voice, filter.index)) CheckFilter(voice, filter);
        return CopyParam(param);
    }
    if ((param.id & ~0xffu) == SCE_NGS2_CUSTOM_VOICE_PARAM_REVERB) {
        Ngs2CustomReverbParam(voice, param);
        return CopyParam(param);
    }
    throw std::runtime_error("NGS2: this buffered voice parameter is not implemented");
}

static Ngs2PendingControl CaptureCommandControl(Ngs2Voice& voice, const Ngs2VoiceCommand& command) {
    const auto id = command.id & 0xffffffu;
    const auto index = command.id >> 24;
    if (id == COMMAND_EVENT) {
        ValidateDeferredEvent(voice, command.value.u);
        return command.value.u;
    }
    if (id == COMMAND_PORT_VOLUME) {
        PortAt(voice, index);
        return Ngs2VoicePortVolumeParam{{}, index, ClampPortVolume(command.value.f)};
    }
    if (id == COMMAND_PORT_MATRIX && command.type == COMMAND_TYPE_INT) {
        PortAt(voice, index);
        if (command.value.i < -1 || command.value.i >= static_cast<std::int32_t>(voice.matrices.size())) APS5_INVALID_ARG_EX;
        return Ngs2VoicePortMatrixParam{{}, index, command.value.i};
    }
    if (id == COMMAND_MATRIX_LEVELS && command.type == COMMAND_TYPE_FLOAT_ARRAY)
        return CaptureMatrixControl(voice, index, command.value.levels, command.count);
    throw std::runtime_error("NGS2: this buffered voice command is not implemented");
}

static void ApplyParam(Ngs2Voice& voice, const Ngs2VoiceParamHeader& param);

void Ngs2Voice::ApplyPendingControls() {
    bool restart = false, stop = false, kill = false;
    std::uint32_t stopEvent = 0;
    std::uint32_t pause = 0;
    const auto reduceEvent = [&](std::uint32_t event) {
        if (IsReverb()) {
            if (event != 0) SetEvent(event);
        } else if (event == SCE_NGS2_VOICE_EVENT_PLAY) {
            restart = true;
            stop = kill = false;
            stopEvent = 0;
            pause = 0;
        } else if (event == SCE_NGS2_VOICE_EVENT_KILL) {
            restart = stop = false;
            kill = true;
            stopEvent = 0;
            pause = 0;
        } else if (event == SCE_NGS2_VOICE_EVENT_STOP || event == SCE_NGS2_VOICE_EVENT_STOP_IMM) {
            stop = true;
            if (PS4_LIBRARY) stopEvent = event;
        } else if (event != 0) pause = event;
    };
    const auto applyEvents = [&] {
        if (kill) {
            SetEvent(SCE_NGS2_VOICE_EVENT_KILL);
            outputTransition = Ngs2VoiceTransition::Kill;
        } else {
            if (restart) {
                if (state != Ngs2PlayState::Empty) state = Ngs2PlayState::Stopped;
                SetEvent(SCE_NGS2_VOICE_EVENT_PLAY);
            }
            if (stopEvent != 0) SetEvent(stopEvent);
            else if (stop) SetEvent(SCE_NGS2_VOICE_EVENT_STOP);
            else if (pause != 0) SetEvent(pause);
            if (restart && pause == SCE_NGS2_VOICE_EVENT_PAUSE && !stop) {
                outputTransition = Ngs2VoiceTransition::None;
                stateFlags = SCE_NGS2_VOICE_STATE_FLAG_INUSE | SCE_NGS2_VOICE_STATE_FLAG_PAUSED;
            }
        }
        restart = stop = kill = false;
        stopEvent = 0;
        pause = 0;
    };
    std::size_t applied = 0;
    try {
        for (auto& control : pendingControls) {
            std::visit([&](auto& value) {
                using TValue = std::decay_t<decltype(value)>;
                if constexpr (std::is_same_v<TValue, std::uint32_t>) {
                    if (PS4_LIBRARY && value != 0 && (value & ~0x3fu) == 0 && (value & (value - 1u)) != 0) {
                        for (std::uint32_t bit = 1; bit != 0; bit <<= 1)
                            if ((value & bit) != 0) reduceEvent(bit);
                    } else reduceEvent(value);
                } else if constexpr (std::is_same_v<TValue, Ngs2VoicePortVolumeParam>) ports[value.port].volume = value.level;
                else if constexpr (std::is_same_v<TValue, Ngs2VoicePortMatrixParam>) ports[value.port].matrix = value.matrix_id;
                else if constexpr (std::is_same_v<TValue, Ngs2MatrixControl>) matrices[value.index] = std::move(value.levels);
                else if constexpr (std::is_same_v<TValue, Ngs2SamplerVoicePitchParam>) pitch = value.ratio;
                else if constexpr (std::is_same_v<TValue, Ngs2VoicePeakMeterParam>) Ngs2SetPeakMeter(*this, value.detect_type);
                else if constexpr (std::is_same_v<TValue, Ngs2MasteringVoiceGainParam>) masteringGain = Ngs2MasteringGain{value.fbw_level, value.lfe_level};
                else if constexpr (std::is_same_v<TValue, Ngs2SubmixerVoiceUserFxParam>) {
                    userFxHandler = value.handler;
                    userFxData = {value.user_data0, value.user_data1, value.user_data2};
                    userFxFlags = value.handler ? 2 : 0;
                } else if constexpr (std::is_same_v<TValue, Ngs2UserFxControl>) {
                    std::copy(value.param.begin(), value.param.end(), userFx[value.index].param.begin());
                    userFx[value.index].active = true;
                    userFx[value.index].flags |= 2;
                } else if constexpr (std::is_same_v<TValue, Ngs2ParamControl>) {
                    applyEvents();
                    auto& param = *reinterpret_cast<Ngs2VoiceParamHeader*>(value.param.data());
                    if (IsAddBlocks(*this, param.id)) {
                        auto& blocks = reinterpret_cast<Ngs2SamplerVoiceWaveformBlocksParam&>(param);
                        if (blocks.blocks != nullptr) blocks.blocks = value.blocks.data();
                    }
                    if (param.id == SCE_NGS2_VOICE_PARAM_PATCH && PatchDestGone(value)) {
                        const auto& patch = reinterpret_cast<const Ngs2VoicePatchParam&>(param);
                        auto& port = ports[patch.port];
                        if (port.dest != nullptr && rack->system != nullptr) ++rack->system->topologyGeneration;
                        port.dest = nullptr;
                        port.detachedDest = 0;
                        port.destInput = patch.dest_input_id;
                    } else ApplyParam(*this, param);
                } else if constexpr (std::is_same_v<TValue, Ngs2ConvolutionControl>) {
                    applyEvents();
                    Ngs2ApplyConvolutionControl(*this, std::move(value));
                } else Ngs2ApplyCustomParam(*this, value.header);
            }, control);
            ++applied;
        }
    } catch (...) {
        applyEvents();
        pendingControls.erase(pendingControls.begin(), pendingControls.begin() + static_cast<std::ptrdiff_t>(std::min(applied + 1, pendingControls.size())));
        pendingPlay = false;
        KillForRender(false);
        for (const auto& control : pendingControls) PublishPendingEvent(*this, control);
        throw;
    }
    applyEvents();
    pendingControls.clear();
    pendingPlay = false;
    KillForRender(false);
}

static Ngs2Voice* PatchDest(const Ngs2Voice& voice, const Ngs2VoicePatchParam& patch) {
    if (patch.dest_handle == 0) {
        if (patch.dest_input_id != 0) throw std::runtime_error("NGS2: a disconnected port with a nonzero input id is not implemented");
        return nullptr;
    }
    auto* dest = Ngs2FindVoice(patch.dest_handle);
    if (dest == nullptr) {
        if (patch.dest_input_id != 0) throw std::runtime_error("NGS2: a rack destination with a nonzero input id is not implemented");
        dest = FindPatchDest(patch.dest_handle);
    }
    if (dest == nullptr || dest->rack->system != voice.rack->system || dest->rack->rackId == SCE_NGS2_RACK_ID_SAMPLER ||
        dest->rack->rackId == SCE_NGS2_RACK_ID_CUSTOM_SAMPLER) {
        APS5_INVALID_ARG_EX;
    }
    if (patch.dest_input_id != 0 &&
        ((dest->rack->rackId != SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER && dest->rack->rackId != SCE_NGS2_RACK_ID_SUBMIXER) || patch.dest_input_id >= dest->rack->maxInputs)) {
        throw std::runtime_error("NGS2: voice input " + std::to_string(patch.dest_input_id) + " is not implemented for this rack");
    }
    return dest;
}

static void Patch(Ngs2Voice& voice, const Ngs2VoicePatchParam& patch) {
    auto& port = PortAt(voice, patch.port);
    auto* dest = PatchDest(voice, patch);
    if (port.dest != dest && voice.rack->system != nullptr) ++voice.rack->system->topologyGeneration;
    if (PS4_LIBRARY && dest == nullptr) port.mixed = false;
    port.dest = dest;
    port.detachedDest = 0;
    port.destInput = patch.dest_input_id;
}

static void ApplyCommonParam(Ngs2Voice& voice, const Ngs2VoiceParamHeader& param) {
    switch (param.id) {
        case SCE_NGS2_VOICE_PARAM_MATRIX_LEVELS: {
            const auto& levels = ParamAs<Ngs2VoiceMatrixLevelsParam>(param);
            SetMatrixLevels(voice, levels.matrix_id, levels.levels, levels.num_levels);
            break;
        }
        case SCE_NGS2_VOICE_PARAM_PORT_VOLUME: {
            const auto& volume = ParamAs<Ngs2VoicePortVolumeParam>(param);
            PortAt(voice, volume.port).volume = ClampPortVolume(volume.level);
            break;
        }
        case SCE_NGS2_VOICE_PARAM_PORT_MATRIX: {
            const auto& matrix = ParamAs<Ngs2VoicePortMatrixParam>(param);
            SetPortMatrix(voice, matrix.port, matrix.matrix_id);
            break;
        }
        case SCE_NGS2_VOICE_PARAM_PORT_DELAY: {
            const auto& delay = ParamAs<Ngs2VoicePortDelayParam>(param);
            PortAt(voice, delay.port);
            if (delay.num_samples != 0) throw std::runtime_error("NGS2: port delay is not implemented");
            break;
        }
        case SCE_NGS2_VOICE_PARAM_PATCH: Patch(voice, ParamAs<Ngs2VoicePatchParam>(param)); break;
        case SCE_NGS2_VOICE_PARAM_EVENT: SendEvent(voice, ParamAs<Ngs2VoiceEventParam>(param).event_id); break;
        case SCE_NGS2_VOICE_PARAM_CALLBACK: {
            const auto& callback = ParamAs<Ngs2VoiceCallbackParam>(param);
            voice.callback = callback.callback;
            voice.callbackData = callback.callback_data;
            voice.callbackFlags = callback.flags;
            break;
        }
        default: throw std::runtime_error("NGS2: voice param " + Ngs2Hex(param.id) + " is not implemented");
    }
}

static void SetupSampler(Ngs2Voice& voice, const Ngs2WaveformFormat& format) {
    if (EmptySamplerFormat(format)) {
        if (voice.channels == 0) voice.ResetSetup();
        return;
    }
    voice.ResetSetup();
    ValidateSamplerFormat(format);
    voice.channels = format.num_channels;
    voice.sampleRate = format.sample_rate;
    voice.waveformType = format.waveform_type;
    if (format.waveform_type == SCE_NGS2_WAVEFORM_TYPE_ATRAC9) Ngs2SetupAtrac9(voice, format);
    Ngs2PrepareSampler(voice);
}

static void AppendStreamData(Ngs2Voice& voice, const Ngs2SamplerVoiceWaveformBlocksParam& param) {
    for (std::uint32_t i = 0; i < param.num_blocks; ++i) {
        auto info = param.blocks[i];
        if (info.data_size == 0) continue;
        const auto* data = static_cast<const std::uint8_t*>(param.data) + info.data_offset;
        const bool midSuperframe = voice.waveformType != SCE_NGS2_WAVEFORM_TYPE_ATRAC9 || voice.atrac9.superframeBytes == 0 ||
            (!voice.blocks.empty() && voice.blocks.back().info.data_size % voice.atrac9.superframeBytes != 0);
        if (midSuperframe && !voice.blocks.empty() && voice.blocks.back().data + voice.blocks.back().info.data_size == data && voice.blocks.back().info.user_data == info.user_data) {
            voice.blocks.back().info.data_size += info.data_size;
            if (voice.waveformType == SCE_NGS2_WAVEFORM_TYPE_VAG) Ngs2AppendVag(voice, voice.blocks.back(), data, info.data_size);
            if (!voice.samplerReplayBlocks.empty()) {
                const auto last = voice.samplerWritePosition == 0 ? voice.samplerReplayBlocks.size() - 1 : voice.samplerWritePosition - 1;
                voice.samplerReplayBlocks[last].info.data_size += info.data_size;
            }
            continue;
        }
        info.num_repeats = 0;
        info.num_skip_samples = 0;
        info.num_samples = 0;
        voice.blocks.push_back({data, info});
        if (voice.waveformType == SCE_NGS2_WAVEFORM_TYPE_VAG) Ngs2AppendVag(voice, voice.blocks.back(), data, info.data_size);
        Ngs2SaveSamplerBlock(voice, voice.blocks.back());
    }
}

static void AddWaveformBlocks(Ngs2Voice& voice, const Ngs2SamplerVoiceWaveformBlocksParam& param) {
    CheckBlocks(CurrentShape(voice), param);
    const bool reset = (param.flags & SCE_NGS2_WAVEFORM_BLOCKS_FLAG_RESET) != 0;
    const auto pcmCursor = reset && !voice.blocks.empty() ? voice.blocks.front().dataCursor : 0u;
    const bool preservePcm = reset && voice.waveformType == SCE_NGS2_WAVEFORM_TYPE_PCM_I16L && !voice.blocks.empty() && voice.blocks.front().started;
    const bool preserveCodec = reset && voice.waveformType == SCE_NGS2_WAVEFORM_TYPE_ATRAC9 && ((!voice.blocks.empty() && voice.blocks.front().started) || voice.atrac9.remainingSamples != 0);
    std::uint64_t codecCursor = 0;
    if (preserveCodec && !voice.blocks.empty()) codecCursor = voice.blocks.front().dataCursor;
    if (reset) {
        ++voice.waveformRevision;
        voice.blocks.clear();
        voice.samplerReplayBlocks.clear();
        voice.samplerWritePosition = 0;
        voice.vag = {};
    }
    if ((param.flags & SCE_NGS2_WAVEFORM_BLOCKS_FLAG_APPEND) != 0) {
        AppendStreamData(voice, param);
        voice.acceptsBlocks = (param.flags & SCE_NGS2_WAVEFORM_BLOCKS_FLAG_CONTINUE) != 0;
        Ngs2PublishBlockQueue(voice);
        return;
    }
    voice.acceptsBlocks = (param.flags & SCE_NGS2_WAVEFORM_BLOCKS_FLAG_CONTINUE) != 0;
    const bool allowsSilence = (param.flags & SCE_NGS2_WAVEFORM_BLOCKS_FLAG_SILENCE) != 0;
    for (std::uint32_t i = 0; i < param.num_blocks; i++) {
        const auto& block = param.blocks[i];
        if (block.num_samples == 0 && block.data_size == 0) continue;
        if (allowsSilence && block.data_size == 0 && voice.waveformType == SCE_NGS2_WAVEFORM_TYPE_PCM_I16L) {
            voice.blocks.push_back({nullptr, block});
            Ngs2SaveSamplerBlock(voice, voice.blocks.back());
            continue;
        }
        voice.blocks.push_back({BlockData(voice.waveformType, param, block), block});
        if (voice.waveformType == SCE_NGS2_WAVEFORM_TYPE_VAG) Ngs2DecodeVag(voice, voice.blocks.back());
        Ngs2SaveSamplerBlock(voice, voice.blocks.back());
    }
    if (preservePcm && !voice.blocks.empty()) {
        auto& first = voice.blocks.front();
        first.started = true;
        first.dataCursor = pcmCursor;
    }
    if (preserveCodec && !voice.blocks.empty()) {
        voice.blocks.front().dataCursor = codecCursor;
        voice.blocks.front().started = true;
    }
    Ngs2PublishBlockQueue(voice);
}

void Ngs2SetFilter(Ngs2Voice& voice, const Ngs2SamplerVoiceFilterParam& param) {
    CheckFilter(voice, param);
    if (voice.filters.size() <= param.index) voice.filters.resize(param.index + 1);
    auto& filter = voice.filters[param.index];
    if (param.type == 0 || (PS4_LIBRARY && param.type >= PS4_FIRST_UNFILTERED_TYPE)) {
        filter = {};
        return;
    }
    filter.parameter = param;
    filter.pending = voice.rack->system == nullptr;
    filter.enabled = true;
    filter.location = param.location;
    filter.bypassMask = param.channel_mask;
    filter.history.resize(voice.channels);
    if (filter.pending) return;
    Ngs2ConfigureFilter(filter, param, static_cast<float>(voice.rack->system->option.sample_rate));
}

void Ngs2SetPeakMeter(Ngs2Voice& voice, std::uint32_t detectType) {
    CheckPeakMeterMode(detectType);
    if (voice.peakMeterMode != detectType) {
        voice.peakMeterHistory.clear();
        voice.masteringChannelPeaks.clear();
        voice.peakMeterCount = 0;
        voice.peakMeterCursor = 0;
        voice.peakHeight = 0.0f;
    }
    voice.peakMeterMode = detectType;
}

static void ApplySamplerParam(Ngs2Voice& voice, const Ngs2VoiceParamHeader& param) {
    switch (param.id) {
        case SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP:
        case SCE_NGS2_CUSTOM_SAMPLER_VOICE_PARAM_SETUP: {
            const auto& setup = ParamAs<Ngs2SamplerVoiceSetupParam>(param);
            SetupSampler(voice, setup.format);
            break;
        }
        case SCE_NGS2_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS:
        case SCE_NGS2_CUSTOM_SAMPLER_VOICE_PARAM_ADD_WAVEFORM_BLOCKS:
            AddWaveformBlocks(voice, ParamAs<Ngs2SamplerVoiceWaveformBlocksParam>(param));
            break;
        case SCE_NGS2_SAMPLER_VOICE_PARAM_EXIT_LOOP:
        case SCE_NGS2_CUSTOM_SAMPLER_VOICE_PARAM_EXIT_LOOP: {
            const auto looping = std::find_if(voice.blocks.begin(), voice.blocks.end(), [](const Ngs2Block& block) { return block.info.num_repeats > 1; });
            if (looping != voice.blocks.end()) looping->info.num_repeats = 0;
            break;
        }
        case SCE_NGS2_SAMPLER_VOICE_PARAM_PITCH:
        case SCE_NGS2_CUSTOM_SAMPLER_VOICE_PARAM_PITCH: {
            const float ratio = ParamAs<Ngs2SamplerVoicePitchParam>(param).ratio;
            if (std::isnan(ratio)) APS5_INVALID_ARG_EX;
            voice.pitch = std::clamp(ratio, 0.0f, 4.0f);
            break;
        }
        case SCE_NGS2_SAMPLER_VOICE_PARAM_FILTER: Ngs2SetFilter(voice, SamplerFilterParam(param)); break;
        case SCE_NGS2_SAMPLER_VOICE_PARAM_PEAK_METER: Ngs2SetPeakMeter(voice, ParamAs<Ngs2VoicePeakMeterParam>(param).detect_type); break;
        case SCE_NGS2_SAMPLER_VOICE_PARAM_USER_FX: {
            const auto& fx = ParamAs<Ngs2SamplerVoiceUserFxParam>(param);
            voice.userFxHandler = fx.handler;
            voice.userFxData = {fx.user_data0, fx.user_data1, fx.user_data2};
            voice.userFxFlags = fx.handler ? voice.userFxFlags | 2u : 0;
            break;
        }
        default: throw std::runtime_error("NGS2: sampler voice param " + Ngs2Hex(param.id) + " is not implemented");
    }
}

static void SetupMixer(Ngs2Voice& voice, std::uint32_t numChannels) {
    if (numChannels == 0 || numChannels > voice.rack->maxChannels) APS5_INVALID_ARG_EX;
    voice.ResetSetup();
    voice.channels = numChannels;
}

static void ApplyParam(Ngs2Voice& voice, const Ngs2VoiceParamHeader& param) {
    const std::uint32_t rackId = param.id >> 16;
    if (rackId == 0) {
        ApplyCommonParam(voice, param);
        return;
    }
    if (rackId == (SCE_NGS2_CUSTOM_VOICE_PARAM_USER_FX2 >> 16) || rackId == SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER) {
        Ngs2ApplyCustomParam(voice, param);
        return;
    }
    if (param.id == SCE_NGS2_SAMPLER_VOICE_PARAM_FILTER && voice.rack->rackId == SCE_NGS2_RACK_ID_CUSTOM_SAMPLER) {
        throw Ngs2ReturnCode{PS4_LIBRARY ? SCE_NGS2_ERROR_PS4_INVALID_VOICE_CONTROL_ID : SCE_NGS2_ERROR_INVALID_PARAM_ID};
    }
    if (rackId != voice.rack->rackId) throw std::invalid_argument("NGS2: voice param " + Ngs2Hex(param.id) + " belongs to another rack");
    switch (rackId) {
        case SCE_NGS2_RACK_ID_SAMPLER:
        case SCE_NGS2_RACK_ID_CUSTOM_SAMPLER: ApplySamplerParam(voice, param); return;
        case SCE_NGS2_RACK_ID_SUBMIXER:
            if (param.id == SCE_NGS2_SUBMIXER_VOICE_PARAM_PEAK_METER) {
                Ngs2SetPeakMeter(voice, ParamAs<Ngs2VoicePeakMeterParam>(param).detect_type);
                return;
            }
            if (param.id == SCE_NGS2_SUBMIXER_VOICE_PARAM_FILTER) {
                const auto& filter = ParamAs<Ngs2SamplerVoiceFilterParam>(param);
                CheckSubmixerFilter(voice, filter);
                if (filter.index < voice.filters.size()) voice.filters[filter.index] = {};
                return;
            }
            if (param.id == SCE_NGS2_SUBMIXER_VOICE_PARAM_COMPRESSOR) {
                const auto& compressor = ParamAs<Ngs2SubmixerVoiceCompressorParam>(param);
                CheckSubmixerCompressor(compressor);
                SetVoiceCompressor(voice, compressor);
                return;
            }
            if (param.id == SCE_NGS2_SUBMIXER_VOICE_PARAM_USER_FX) {
                const auto& fx = ParamAs<Ngs2SubmixerVoiceUserFxParam>(param);
                voice.userFxHandler = fx.handler;
                voice.userFxData = {fx.user_data0, fx.user_data1, fx.user_data2};
                voice.userFxFlags = fx.handler ? voice.userFxFlags | 2u : 0;
                return;
            }
            if (param.id != SCE_NGS2_SUBMIXER_VOICE_PARAM_SETUP) break;
            if (ParamAs<Ngs2SubmixerVoiceSetupParam>(param).flags != 0) throw std::runtime_error("NGS2: submixer setup flags are not implemented");
            RejectPs4Channels(voice, ParamAs<Ngs2SubmixerVoiceSetupParam>(param).num_io_channels);
            SetupMixer(voice, ParamAs<Ngs2SubmixerVoiceSetupParam>(param).num_io_channels);
            return;
        case SCE_NGS2_RACK_ID_REVERB:
            if (param.id == SCE_NGS2_REVERB_VOICE_PARAM_SETUP) {
                const auto& setup = ParamAs<Ngs2ReverbVoiceSetupParam>(param);
                if (setup.flags != 0) throw std::runtime_error("NGS2: reverb setup flags are not implemented");
                for (const auto count : {setup.num_input_channels, setup.num_output_channels}) {
                    if ((count != 1 && count != 2 && count != 6 && count != 8) || count > voice.rack->maxChannels) {
                        if (PS4_LIBRARY) throw Ngs2ReturnCode{SCE_NGS2_ERROR_PS4_INVALID_NUM_CHANNELS};
                        APS5_INVALID_ARG_EX;
                    }
                }
                SetupMixer(voice, setup.num_output_channels);
                voice.inputChannels = setup.num_input_channels;
                Ngs2SetupReverb(voice);
                return;
            }
            if (param.id == SCE_NGS2_REVERB_VOICE_PARAM_I3DL2) {
                Ngs2SetReverbParams(voice, ParamAs<Ngs2ReverbVoiceI3DL2Param>(param).i3dl2);
                return;
            }
            break;
        case SCE_NGS2_RACK_ID_MASTERING:
        case SCE_NGS2_RACK_ID_CUSTOM_MASTERING:
            if (IsMasteringSetup(param.id)) {
                SetupMixer(voice, CheckMasteringSetup(voice, param, false));
                return;
            }
            if (param.id == SCE_NGS2_MASTERING_VOICE_PARAM_GAIN || param.id == SCE_NGS2_CUSTOM_MASTERING_VOICE_PARAM_GAIN) {
                const auto& gain = ParamAs<Ngs2MasteringVoiceGainParam>(param);
                voice.masteringGain = Ngs2MasteringGain{
                    std::clamp(gain.fbw_level, -MAX_MASTERING_GAIN, MAX_MASTERING_GAIN),
                    std::clamp(gain.lfe_level, -MAX_MASTERING_GAIN, MAX_MASTERING_GAIN),
                };
                return;
            }
            if (param.id == SCE_NGS2_MASTERING_VOICE_PARAM_OUTPUT || param.id == SCE_NGS2_CUSTOM_MASTERING_VOICE_PARAM_OUTPUT) {
                voice.outputId = ParamAs<Ngs2MasteringVoiceOutputParam>(param).output_id;
                return;
            }
            if (IsMasteringEffect(voice, param.id)) {
                CheckMasteringEffect(param);
                const auto& effect = ParamAs<Ngs2MasteringVoiceEffectParam>(param);
                if (param.id == SCE_NGS2_MASTERING_VOICE_PARAM_LFE) {
                    auto& filter = voice.masteringLfe;
                    const auto cutoff = effect.value <= 80 ? 80u : 120u;
                    if (filter.cutoff != cutoff) filter.designRate = 0;
                    filter.cutoff = cutoff;
                    filter.enabled = effect.enable_flag != 0;
                } else if (param.id == SCE_NGS2_MASTERING_VOICE_PARAM_LIMITER) {
                    const float threshold = std::bit_cast<float>(effect.value);
                    if (effect.enable_flag == 0 || std::isnan(threshold)) {
                        voice.compressor = {};
                    } else {
                        SetVoiceCompressor(voice, {{}, 0u, std::clamp(threshold, 0.0f, 1.0f), 0.0f, 0.0f, 0.01f, 0.1f, 1.0f, 0u});
                    }
                }
                return;
            }
            break;
        default: break;
    }
    throw std::runtime_error("NGS2: voice param " + Ngs2Hex(param.id) + " is not implemented");
}

#pragma GCC visibility push(default)

extern "C" {

int APS5_VABI sceNgs2VoiceControl(uintptr_t voice_handle, const Ngs2VoiceParamHeader* param_list) {
    if (param_list == nullptr) return SCE_NGS2_ERROR_NULL_PARAM_LIST;
    const Ngs2Lock lock;
    const Ngs2VoiceAccess access(voice_handle);
    auto* found = access.voice;
    if (found == nullptr) return SCE_NGS2_ERROR_INVALID_VOICE_HANDLE;
    auto& voice = *found;
    if (voice.rack->system == nullptr && !voice.pendingControls.empty()) voice.ApplyPendingControls();
    try {
        for (const auto* param = param_list;; param = reinterpret_cast<const Ngs2VoiceParamHeader*>(reinterpret_cast<const std::uint8_t*>(param) + param->next)) {
            const bool positioned = voice.rack->rackId == SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER || voice.rack->rackId == SCE_NGS2_RACK_ID_CUSTOM_SAMPLER;
            if (!PS4_LIBRARY && positioned && (param->id & 0xffff00e0u) == 0x40000000u) {
                const auto& modules = voice.rack->customModuleIds;
                const auto index = param->id & 0x1fu;
                if (index >= modules.size() || modules[index] != ((param->id >> 8) & 0xffu)) return SCE_NGS2_ERROR_INVALID_PARAM_ID;
            }
            if (voice.rack->rackId == SCE_NGS2_RACK_ID_CUSTOM_MASTERING &&
                (!PS4_LIBRARY || param->id == SCE_NGS2_CUSTOM_MASTERING_VOICE_PARAM_GAIN || Ngs2IsMasteringModuleParam(voice, param->id))) {
                const int result = Ngs2CheckMasteringParamId(*voice.rack, param->id);
                if (result != SCE_NGS2_OK) return result;
            }
            if ((param->id & ~0xffu) == SCE_NGS2_CUSTOM_VOICE_PARAM_PITCH_SHIFT) {
                const auto index = param->id & 0x1fu;
                if (index >= voice.customPitchShift.size() || voice.rack->customModuleIds[index] != SCE_NGS2_CUSTOM_MODULE_ID_PITCH_SHIFT) {
                    return SCE_NGS2_ERROR_INVALID_PARAM_ID;
                }
            }
            if ((param->id & ~0x1fu) == SCE_NGS2_CUSTOM_VOICE_PARAM_USER_FX2) {
                const auto index = param->id & 0x1fu;
                if (index < voice.userFx.size() && voice.rack->customModuleIds[index] == SCE_NGS2_CUSTOM_MODULE_ID_USER_FX2 && voice.rack->userFx[index].control_handler != nullptr) {
                    const int result = ControlUserFx2(voice, index, ParamAs<Ngs2CustomVoiceUserFx2Param>(*param));
                    if (result < 0) return result;
                    if (param->next == 0) break;
                    continue;
                }
            }
            if (param->id != SCE_NGS2_VOICE_PARAM_PORT_DELAY && DeferringControls(voice) && (param->id != SCE_NGS2_VOICE_PARAM_CALLBACK || SetupPending(voice))) {
                EnqueueControl(voice, CaptureParamControl(voice, *param));
                if (param->id == SCE_NGS2_CUSTOM_SUBMIXER_VOICE_PARAM_SETUP) {
                    for (auto& fx : voice.userFx) fx.configured = false;
                }
                if (param->next == 0) break;
                continue;
            }
            if (voice.channels != 0 && IsAddBlocks(voice, param->id)) {
                auto queue = CurrentShape(voice);
                if (!QueueBlocks(queue, ParamAs<Ngs2SamplerVoiceWaveformBlocksParam>(*param), voice.rack->maxWaveformBlocks)) return FULL_WAVEFORM_BLOCKS;
            }
            ApplyParam(voice, *param);
            if (param->next == 0) break;
        }
    } catch (const Ngs2ReturnCode& result) {
        return result.code;
    }
    return SCE_NGS2_OK;
}

int APS5_VABI sceNgs2VoiceRunCommands(uintptr_t voice_handle, const Ngs2VoiceCommand* commands, size_t num_commands) {
    const Ngs2Lock lock;
    const Ngs2VoiceAccess access(voice_handle);
    auto* found = access.voice;
    if (found == nullptr) return SCE_NGS2_ERROR_INVALID_VOICE_HANDLE;
    auto& voice = *found;
    if (voice.rack->system == nullptr && !voice.pendingControls.empty()) voice.ApplyPendingControls();
    try {
        if (num_commands == 0) return SCE_NGS2_OK;
        if (commands == nullptr) APS5_INVALID_ARG_EX;
        if (num_commands > std::numeric_limits<std::size_t>::max() / sizeof(Ngs2VoiceCommand)) {
            return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
        }
        std::vector<Ngs2VoiceCommand> localCommands(num_commands);
        const int savedErrno = errno;
        const bool copied = GuestCopyIn_nid_no_patch(localCommands.data(), commands, localCommands.size() * sizeof(Ngs2VoiceCommand));
        errno = savedErrno;
        if (!copied) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
        const auto isPort = [](const Ngs2VoiceCommand& command) {
            const auto id = command.id & 0xffffff;
            return id == COMMAND_PORT_VOLUME || id == COMMAND_PORT_MATRIX;
        };
        const auto badPort = [&](const Ngs2VoiceCommand& command) { return isPort(command) && (command.id >> 24) >= voice.ports.size(); };
        if (std::any_of(localCommands.begin(), localCommands.end(), badPort)) return SCE_NGS2_ERROR_INVALID_VOICE_OUTPUT_INDEX;
        if (DeferringControls(voice)) {
            if (num_commands > voice.pendingControls.max_size() - voice.pendingControls.size()) throw std::length_error("NGS2: too many buffered voice commands");
            std::vector<Ngs2PendingControl> captured;
            captured.reserve(num_commands);
            int result = SCE_NGS2_OK;
            for (const auto& command : localCommands) {
                try {
                    captured.push_back(CaptureCommandControl(voice, command));
                } catch (const Ngs2ReturnCode& code) {
                    result = code.code;
                    break;
                }
            }
            voice.pendingControls.reserve(voice.pendingControls.size() + captured.size());
            static_assert(std::is_nothrow_move_constructible_v<Ngs2PendingControl>);
            for (auto& control : captured) EnqueueControl(voice, std::move(control));
            return result;
        }
        for (const auto& command : localCommands) {
            const std::uint32_t index = command.id >> 24;
            const std::uint32_t id = command.id & 0xffffff;
            if (id == COMMAND_EVENT) {
                SendEvent(voice, command.value.u);
                continue;
            }
            const std::uint8_t expectedType = id == COMMAND_MATRIX_LEVELS ? COMMAND_TYPE_FLOAT_ARRAY
                                            : id == COMMAND_PORT_VOLUME ? COMMAND_TYPE_FLOAT
                                            : id == COMMAND_PORT_MATRIX ? COMMAND_TYPE_INT : 0;
            if (expectedType == 0) throw std::runtime_error("NGS2: voice command " + Ngs2Hex(command.id) + " is not implemented");
            if (id != COMMAND_PORT_VOLUME && command.type != expectedType) throw std::invalid_argument("NGS2: voice command " + Ngs2Hex(command.id) + " has value type " + Ngs2Hex(command.type));
            if (id == COMMAND_MATRIX_LEVELS) SetMatrixLevels(voice, index, command.value.levels, command.count);
            else if (id == COMMAND_PORT_VOLUME) PortAt(voice, index).volume = ClampPortVolume(command.value.f);
            else SetPortMatrix(voice, index, command.value.i);
        }
    } catch (const Ngs2ReturnCode& result) {
        return result.code;
    }
    return SCE_NGS2_OK;
}

static std::uint32_t QueriedStateFlags(const Ngs2Voice& voice) {
    return voice.pendingPlay ? SCE_NGS2_VOICE_STATE_FLAG_INUSE : voice.stateFlags;
}

int APS5_VABI sceNgs2VoiceGetState(uintptr_t voice_handle, Ngs2VoiceState* state, size_t state_size) {
    if (PS4_LIBRARY && state_size < sizeof(state->state_flags)) return SCE_NGS2_ERROR_PS4_INVALID_STATE_SIZE;
    const Ngs2Lock lock;
    const Ngs2VoiceAccess access(voice_handle);
    auto* found = access.voice;
    if (found == nullptr) return PS4_LIBRARY ? SCE_NGS2_ERROR_PS4_INVALID_VOICE_HANDLE : SCE_NGS2_ERROR_INVALID_VOICE_HANDLE;
    if (state_size < sizeof(Ngs2VoiceState)) return SCE_NGS2_ERROR_INVALID_OUT_SIZE;
    if (state == nullptr) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
    const auto& voice = *found;
    switch (voice.rack->rackId) {
        case SCE_NGS2_RACK_ID_SAMPLER: {
            const bool commonOnly = PS4_LIBRARY && state_size == sizeof(Ngs2VoiceState);
            const bool ps4State = PS4_LIBRARY && state_size == sizeof(Ngs2Ps4SamplerVoiceState);
            if (!commonOnly && !ps4State && state_size != sizeof(Ngs2SamplerVoiceState)) return SCE_NGS2_ERROR_INVALID_OUT_SIZE;
            Ngs2SamplerVoiceState sampler{};
            if (voice.pendingPlay) {
                sampler = {};
                sampler.voice_state.state_flags = SCE_NGS2_VOICE_STATE_FLAG_INUSE;
            } else if (voice.rack->system != nullptr && voice.rack->system->renderDepth != 0 && voice.rack->system->jobManagers[0].handle != 0) {
                sampler = voice.publishedSampler;
            } else {
                sampler = {};
                sampler.voice_state.state_flags = voice.stateFlags;
                if (voice.state != Ngs2PlayState::Empty) {
                    sampler.envelope_height = 1.0f;
                    sampler.peak_height = voice.peakHeight;
                    sampler.num_decoded_samples = voice.decodedSamples;
                    sampler.decoded_data_size = voice.decodedBytes;
                    sampler.user_data = voice.waveformUserData;
                    sampler.waveform_data = voice.WaveformData();
                }
            }
            if (commonOnly) {
                if (!WriteGuest(state, sampler.voice_state)) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
                return SCE_NGS2_OK;
            }
            if (ps4State) {
                Ngs2Ps4SamplerVoiceState ps4{};
                ps4.state_flags = sampler.voice_state.state_flags;
                ps4.envelope_height = sampler.envelope_height;
                ps4.peak_height = sampler.peak_height;
                ps4.num_decoded_samples = sampler.num_decoded_samples;
                ps4.decoded_data_size = sampler.decoded_data_size;
                ps4.user_data = sampler.user_data;
                ps4.waveform_data = sampler.waveform_data;
                if (!WriteGuestBytes(state, &ps4, sizeof(ps4))) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
                return SCE_NGS2_OK;
            }
            if (!WriteGuestBytes(state, &sampler, sizeof(sampler))) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
            return SCE_NGS2_OK;
        }
        case SCE_NGS2_RACK_ID_MASTERING:
            if (PS4_LIBRARY) throw std::runtime_error("NGS2: the legacy mastering voice state is not implemented");
            [[fallthrough]];
        case SCE_NGS2_RACK_ID_REVERB: {
            if (state_size != sizeof(Ngs2VoiceState)) return SCE_NGS2_ERROR_INVALID_OUT_SIZE;
            Ngs2VoiceState common{};
            common.state_flags = QueriedStateFlags(voice);
            if (!WriteGuest(state, common)) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
            return SCE_NGS2_OK;
        }
        case SCE_NGS2_RACK_ID_SUBMIXER: {
            if (state_size != sizeof(Ngs2SubmixerVoiceState)) return SCE_NGS2_ERROR_INVALID_OUT_SIZE;
            Ngs2SubmixerVoiceState submixer{};
            submixer.voice_state.state_flags = QueriedStateFlags(voice);
            submixer.peak_height = voice.peakHeight;
            if (!WriteGuestBytes(state, &submixer, sizeof(submixer))) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
            return SCE_NGS2_OK;
        }
        case SCE_NGS2_RACK_ID_CUSTOM_SAMPLER: {
            if (state_size != sizeof(Ngs2CustomSamplerVoiceState)) return SCE_NGS2_ERROR_INVALID_OUT_SIZE;
            Ngs2CustomSamplerVoiceState sampler{};
            if (voice.pendingPlay) {
                sampler.voice_state.state_flags = SCE_NGS2_VOICE_STATE_FLAG_INUSE;
            } else {
                sampler.voice_state.state_flags = voice.stateFlags;
                if (!((voice.rack->system == nullptr || voice.rack->system->renderDepth == 0) && voice.state == Ngs2PlayState::Empty)) {
                    sampler.num_decoded_samples = voice.rack->system != nullptr && voice.rack->system->renderDepth != 0 && voice.rack->system->jobManagers[0].handle != 0
                        ? voice.publishedSampler.num_decoded_samples : voice.decodedSamples;
                }
            }
            if (!WriteGuestBytes(state, &sampler, sizeof(sampler))) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
            return SCE_NGS2_OK;
        }
        case SCE_NGS2_RACK_ID_CUSTOM_MASTERING: {
            const auto& modules = voice.rack->customModules;
            const auto meter = std::find_if(modules.begin(), modules.end(), [](const auto& module) {
                return module.module_id == SCE_NGS2_CUSTOM_MODULE_ID_PEAK_METER;
            });
            Ngs2VoiceState common{};
            common.state_flags = QueriedStateFlags(voice);
            if (state_size == sizeof(common)) {
                return WriteGuest(state, common) ? SCE_NGS2_OK : SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
            }
            if (meter == modules.end() || state_size < SCE_NGS2_CUSTOM_PEAK_METER_VOICE_STATE_SIZE) return SCE_NGS2_ERROR_INVALID_OUT_SIZE;
            struct MeterState {
                std::array<float, 38> levels;
                std::uint32_t channelCount;
            };
            static_assert(sizeof(MeterState) == SCE_NGS2_CUSTOM_PEAK_METER_STATE_SIZE);
            const bool active = voice.peakMeterMode != 0;
            const auto offset = static_cast<std::size_t>(voice.rack->masteringMeterStateOffset);
            MeterState output{};
            if (active) {
                if (meter->state_size == 0) throw std::runtime_error("NGS2: active custom mastering meter has no state mapping");
                if (offset > state_size || state_size - offset < sizeof(output)) return SCE_NGS2_ERROR_INVALID_OUT_SIZE;
                const auto* system = voice.rack->system;
                const auto& levels = system != nullptr && system->jobsExecuting ? voice.publishedMasteringChannelPeaks : voice.masteringChannelPeaks;
                if (levels.size() >= output.levels.size()) {
                    throw std::runtime_error("NGS2: custom mastering peak meter state exceeds its channel capacity");
                }
                std::copy(levels.begin(), levels.end(), output.levels.begin());
                if (!levels.empty()) output.levels[levels.size()] = *std::max_element(levels.begin(), levels.end());
                output.channelCount = static_cast<std::uint32_t>(levels.size());
            }
            if (!WriteGuest(state, common)) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
            auto* bytes = reinterpret_cast<std::uint8_t*>(state);
            const auto zero = [&](std::size_t start, std::size_t end) {
                static constexpr std::array<std::uint8_t, 4096> zeros{};
                while (start < end) {
                    const auto chunk = std::min(end - start, zeros.size());
                    if (!WriteGuestBytes(bytes + start, zeros.data(), chunk)) return false;
                    start += chunk;
                }
                return true;
            };
            if (active) {
                if (!zero(sizeof(common), offset) || !WriteGuestBytes(bytes + offset, &output, sizeof(output)) ||
                    !zero(offset + sizeof(output), state_size)) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
            } else if (!zero(sizeof(common), state_size)) {
                return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
            }
            return SCE_NGS2_OK;
        }
        default: throw std::runtime_error("NGS2: voice state of rack " + Ngs2Hex(voice.rack->rackId) + " is not implemented");
    }
}

int APS5_VABI sceNgs2VoiceGetPortInfo(uintptr_t voice_handle, uint32_t port, Ngs2VoicePortInfo* info, size_t info_size) {
    if (info == nullptr) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
    if (info_size < sizeof(Ngs2VoicePortInfo)) return SCE_NGS2_ERROR_INVALID_OUT_SIZE;
    const Ngs2Lock lock;
    const Ngs2VoiceAccess access(voice_handle);
    auto* found = access.voice;
    if (found == nullptr) return SCE_NGS2_ERROR_INVALID_VOICE_HANDLE;
    auto& voice = *found;
    const auto& source = PortAt(voice, port);
    auto volume = source.volume;
    auto matrix = source.matrix;
    auto dest = source.dest == nullptr ? source.detachedDest : reinterpret_cast<Ngs2Handle>(source.dest);
    auto input = source.destInput;
    auto channels = voice.channels;
    for (const auto& control : voice.pendingControls) {
        if (const auto* value = std::get_if<Ngs2VoicePortVolumeParam>(&control); value && value->port == port) volume = value->level;
        if (const auto* value = std::get_if<Ngs2VoicePortMatrixParam>(&control); value && value->port == port) matrix = value->matrix_id;
        const auto* value = std::get_if<Ngs2ParamControl>(&control);
        if (value == nullptr) continue;
        const auto& param = PendingParam(*value);
        if (param.id == SCE_NGS2_VOICE_PARAM_PATCH && reinterpret_cast<const Ngs2VoicePatchParam&>(param).port == port) {
            const auto& patch = reinterpret_cast<const Ngs2VoicePatchParam&>(param);
            dest = PatchDestGone(*value) ? 0 : reinterpret_cast<Ngs2Handle>(PatchDest(voice, patch));
            input = patch.dest_input_id;
        } else if (AdvanceSetup(voice, param, channels)) {
            volume = 1.0f;
            matrix = -1;
            dest = 0;
            input = 0;
        }
    }
    Ngs2VoicePortInfo local{};
    local.matrix_id = matrix;
    local.volume = volume;
    local.dest_handle = dest;
    local.dest_input_id = input;
    if (!WriteGuest(info, local)) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
    return SCE_NGS2_OK;
}

int APS5_VABI sceNgs2VoiceQueryInfo(uintptr_t voice_handle, uint32_t info_id, void* info, size_t info_size) {
    if (info == nullptr) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
    const Ngs2Lock lock;
    const Ngs2VoiceAccess access(voice_handle);
    auto* found = access.voice;
    if (found == nullptr) {
        if (PS4_LIBRARY || voice_handle >= 0x10000) return SCE_NGS2_ERROR_INVALID_VOICE_HANDLE;
        GuestFault_nid_no_patch(__func__);
    }
    const auto& voice = *found;
    switch (info_id) {
        case SCE_NGS2_VOICE_INFO_CHANNELS: {
            if (info_size != sizeof(Ngs2VoiceChannelsInfo)) return SCE_NGS2_ERROR_INVALID_OUT_SIZE;
            if (!WriteGuest(static_cast<Ngs2VoiceChannelsInfo*>(info), Ngs2VoiceChannelsInfo{PendingChannels(voice), 0})) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
            return SCE_NGS2_OK;
        }
        default: throw std::runtime_error("NGS2: voice info " + Ngs2Hex(info_id) + " is not implemented");
    }
}

int APS5_VABI sceNgs2VoiceGetStateFlags(uintptr_t voice_handle, uint32_t* state_flags) {
    if (state_flags == nullptr) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
    const Ngs2Lock lock;
    const Ngs2VoiceAccess access(voice_handle);
    const auto* found = access.voice;
    if (found == nullptr && PS4_LIBRARY) {
        if (!WriteGuest(state_flags, std::uint32_t{0})) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
        return SCE_NGS2_ERROR_PS4_INVALID_VOICE_HANDLE;
    }
    if (found == nullptr) return SCE_NGS2_ERROR_INVALID_VOICE_HANDLE;
    const std::uint32_t flags = QueriedStateFlags(*found);
    if (!WriteGuest(state_flags, flags)) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
    return SCE_NGS2_OK;
}

int APS5_VABI sceNgs2VoiceGetOwner(uintptr_t voice_handle, uintptr_t* owner_rack, uint32_t* voice_index) {
    const Ngs2Lock lock;
    const Ngs2VoiceAccess access(voice_handle);
    const auto* found = access.voice;
    if (found == nullptr) return SCE_NGS2_ERROR_INVALID_VOICE_HANDLE;
    if (owner_rack == nullptr || voice_index == nullptr) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
    if (!WriteGuest(owner_rack, reinterpret_cast<Ngs2Handle>(found->rack))) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
    if (!WriteGuest(voice_index, static_cast<uint32_t>(found - found->rack->voices.data()))) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
    return SCE_NGS2_OK;
}

int APS5_VABI sceNgs2VoiceGetMatrixInfo(uintptr_t voice_handle, uint32_t matrix_id, Ngs2VoiceMatrixInfo* info, size_t info_size) {
    if (info == nullptr) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
    if (info_size < sizeof(Ngs2VoiceMatrixInfo)) return SCE_NGS2_ERROR_INVALID_OUT_SIZE;
    const Ngs2Lock lock;
    const Ngs2VoiceAccess access(voice_handle);
    const auto* found = access.voice;
    if (found == nullptr) return SCE_NGS2_ERROR_INVALID_VOICE_HANDLE;
    if (matrix_id >= found->matrices.size()) APS5_INVALID_ARG_EX;
    static const std::vector<float> noLevels;
    const auto* levels = &found->matrices[matrix_id];
    auto channels = found->channels;
    for (const auto& control : found->pendingControls) {
        if (const auto* value = std::get_if<Ngs2MatrixControl>(&control); value && value->index == matrix_id) levels = &value->levels;
        if (const auto* value = std::get_if<Ngs2ParamControl>(&control); value && AdvanceSetup(*found, PendingParam(*value), channels)) levels = &noLevels;
    }
    if (levels->empty()) {
        if (!WriteGuest(info, Ngs2VoiceMatrixInfo{})) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
        return SCE_NGS2_OK;
    }
    if (!WriteGuest(&info->num_levels, static_cast<std::uint32_t>(levels->size())) || !WriteGuestBytes(info->levels, levels->data(), levels->size() * sizeof(info->levels[0]))) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
    return SCE_NGS2_OK;
}

int APS5_VABI sceNgs2PanInit(Ngs2PanWork* work, const float* speaker_angles, float unit_angle, uint32_t num_speakers) {
    return Ngs2PanInit(work, speaker_angles, unit_angle, num_speakers);
}

int APS5_VABI sceNgs2PanGetVolumeMatrix(Ngs2PanWork* work, const Ngs2PanParam* params, uint32_t num_params, uint32_t matrix_format, float* out_volume_matrix) {
    return Ngs2PanGetVolumeMatrix(work, params, num_params, matrix_format, out_volume_matrix);
}

int APS5_VABI sceNgs2GeomApply(const Ngs2GeomListenerWork* listener, const Ngs2GeomSourceParam* source, Ngs2GeomAttribute* out_attrib, std::uint32_t flags) {
    return Ngs2GeomApply(listener, source, out_attrib, flags);
}

int APS5_VABI sceNgs2GeomResetListenerParam(Ngs2GeomListenerParam* out_listener_param) {
    return Ngs2GeomResetListenerParam(out_listener_param);
}

int APS5_VABI sceNgs2GeomCalcListener(const Ngs2GeomListenerParam* param, Ngs2GeomListenerWork* outWork, std::uint32_t flags) {
    return Ngs2GeomCalcListener(param, outWork, flags);
}

int APS5_VABI sceNgs2GeomResetSourceParam(Ngs2GeomSourceParam* out_source_param) {
    return Ngs2GeomResetSourceParam(out_source_param);
}

}

#pragma GCC visibility pop
