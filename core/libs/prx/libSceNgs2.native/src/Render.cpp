#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <numbers>
#include <stdexcept>
#include <string>
#include <vector>

#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/General.hpp"
#include "Ngs2Internal.hpp"

#ifdef APS5_NGS2_PS4_LIBRARY
static constexpr bool PS4_LIBRARY = true;
#else
static constexpr bool PS4_LIBRARY = false;
#endif


static void ReadPcm(const Ngs2Voice& voice, const std::uint8_t* frame, float* out) {
    Ngs2ReadPcmFrame(voice.waveformType, voice.channels, frame, out);
}

void Ngs2BindSamplerBlock(Ngs2Voice& voice, bool restartDecoder) {
    if (voice.blocks.empty()) return;
    auto& block = voice.blocks.front();
    if (block.started || block.info.num_samples == 0) return;
    voice.waveformUserData = block.info.user_data;
    if (voice.waveformType == SCE_NGS2_WAVEFORM_TYPE_ATRAC9) {
        voice.atrac9.remainingSamples = block.info.num_samples;
        voice.atrac9.skipSamples = block.info.num_skip_samples;
        if (restartDecoder) voice.atrac9.restartOnDrain = true;
    } else {
        voice.pcmRemaining = block.info.num_samples + block.info.num_skip_samples;
    }
    block.started = true;
}

static bool RepeatBlockData(Ngs2Block& block) {
    if (block.info.num_repeats <= 1) return false;
    if (block.info.num_repeats != UINT32_MAX) block.info.num_repeats--;
    block.numRepeated++;
    block.dataCursor = 0;
    return true;
}

bool Ngs2FinishBlock(Ngs2Voice& voice) {
    auto& block = voice.blocks.front();
    if (block.data != nullptr) {
        voice.decodedBytes += block.info.data_size > block.dataCursor ? block.info.data_size - block.dataCursor : 0;
    }
    const bool repeat = RepeatBlockData(block);
    if (repeat) {
        block.started = false;
        if (voice.waveformType == SCE_NGS2_WAVEFORM_TYPE_ATRAC9) {
            voice.atrac9.restartOnDrain = true;
        }
    }
    const Ngs2VoiceCallbackInfo info{
        0,
        reinterpret_cast<Ngs2Handle>(&voice),
        repeat ? SCE_NGS2_VOICE_CALLBACK_FLAG_BLOCK_REPEAT : SCE_NGS2_VOICE_CALLBACK_FLAG_BLOCK_END,
        0,
        block.info.user_data,
        block.data,
        static_cast<std::uint32_t>(block.info.data_size),
        0,
        0,
        0,
    };
    if (!repeat) {
        voice.blocks.pop_front();
        Ngs2PublishBlockCount(voice);
        Ngs2BindSamplerBlock(voice, true);
    }
    const auto revision = voice.waveformRevision;
    voice.pendingBlockCallbacks.push_back({info, voice.rack->system->callbackSequence.fetch_add(1, std::memory_order_relaxed)});
    return voice.waveformRevision == revision && (voice.state == Ngs2PlayState::Playing || voice.state == Ngs2PlayState::Paused || voice.outputTransition == Ngs2VoiceTransition::Stop);
}

std::uint32_t Ngs2ReadSamplerPcm(Ngs2Voice& voice, float* dest, std::uint32_t stride, std::uint32_t count) {
    std::uint32_t written = 0;
    const auto frameBytes = voice.channels * Ngs2PcmSampleBytes(voice.waveformType);
    while (written < count && !voice.blocks.empty()) {
        auto& block = voice.blocks.front();
        if (!block.started) {
            Ngs2BindSamplerBlock(voice, false);
            if (block.info.num_samples == 0) block.started = true;
        }
        if (voice.pcmRemaining == 0) {
            Ngs2FinishBlock(voice);
            continue;
        }
        if (block.data != nullptr && block.dataCursor >= block.info.data_size) {
            if (voice.blocks.size() == 1 && voice.acceptsBlocks) break;
            const auto samples = static_cast<std::uint64_t>(block.info.num_skip_samples) + block.info.num_samples;
            if (voice.blocks.size() > 1 && block.info.data_size != 0 && samples * frameBytes > block.info.data_size && RepeatBlockData(block)) continue;
            Ngs2FinishBlock(voice);
            continue;
        }
        if (block.data != nullptr && block.info.data_size - block.dataCursor < frameBytes) throw std::runtime_error("NGS2: a partial PCM frame is not implemented");
        float frame[NGS2_MAX_CHANNELS];
        ReadPcm(voice, block.data == nullptr ? nullptr : block.data + block.dataCursor, frame);
        for (std::uint32_t channel = 0; channel < voice.channels; ++channel) dest[static_cast<std::size_t>(channel) * stride + written] = frame[channel];
        ++written;
        const auto consumed = block.info.num_skip_samples + block.info.num_samples - voice.pcmRemaining;
        --voice.pcmRemaining;
        if (consumed >= block.info.num_skip_samples) ++voice.decodedSamples;
        voice.decodedBytes += frameBytes;
        block.dataCursor += frameBytes;
        if (voice.pcmRemaining != 0 && (written == count || block.dataCursor == block.info.data_size)) {
            voice.waveformData = block.data == nullptr ? nullptr : block.data + block.dataCursor;
        }
        if (voice.pcmRemaining == 0) Ngs2FinishBlock(voice);
    }
    if (!PS4_LIBRARY && voice.waveformType == SCE_NGS2_WAVEFORM_TYPE_PCM_I16L) {
        std::atomic_ref<bool>(voice.pcmCursorPossible).store(!voice.blocks.empty() && voice.blocks.front().started, std::memory_order_release);
    }
    return written;
}

static void RunFiltersOverSilence(Ngs2Voice& voice, std::uint32_t grain) {
    for (auto& filter : voice.filters) {
        if (filter.pending) {
            const auto parameter = filter.parameter;
            Ngs2SetFilter(voice, parameter);
        }
        if (filter.enabled) Ngs2ApplyFilter(voice, filter, grain);
    }
    std::fill(voice.samples.begin(), voice.samples.end(), 0.0f);
}

static void RenderSampler(Ngs2Voice& voice, std::uint32_t grain, std::uint32_t systemRate) {
    const auto channels = voice.channels;
    Ngs2ConsumeSampler(voice, grain, systemRate);
    if (voice.channels != channels) {
        voice.samples.assign(static_cast<std::size_t>(grain) * voice.channels, 0.0f);
        voice.hasSamples = false;
        return;
    }
    for (auto& filter : voice.filters) {
        if (filter.pending) {
            const auto parameter = filter.parameter;
            Ngs2SetFilter(voice, parameter);
        }
        if (!filter.enabled || (!voice.hasSamples && !Ngs2FilterHasHistory(filter))) continue;
        Ngs2ApplyFilter(voice, filter, grain);
        voice.hasSamples = true;
    }
    const bool buffered = voice.waveformType == SCE_NGS2_WAVEFORM_TYPE_ATRAC9 && voice.atrac9.windowCursor * voice.channels < voice.atrac9.window.size();
    if ((voice.state == Ngs2PlayState::Playing || voice.state == Ngs2PlayState::Paused) && voice.samplerEnded && !buffered) {
        voice.state = Ngs2PlayState::Empty;
    }
}

static void RenderVoice(Ngs2Voice& voice, const std::vector<Ngs2Voice*>& voices, std::uint32_t grain, std::uint32_t systemRate);

struct Ngs2DefaultRow {
    float mono;
    float stereo[2];
    float surround51[6];
    float surround71[8];
};

static constexpr float HALF_POWER = std::numbers::sqrt2_v<float> / 2.0f;
static constexpr float QUARTER_POWER = std::numbers::sqrt2_v<float> / 4.0f;

static constexpr Ngs2DefaultRow MONO_CENTER{1.0f, {HALF_POWER, HALF_POWER}, {0, 0, 1, 0, 0, 0}, {0, 0, 1, 0, 0, 0, 0, 0}};
static constexpr Ngs2DefaultRow FRONT_LEFT{HALF_POWER, {1, 0}, {1, 0, 0, 0, 0, 0}, {1, 0, 0, 0, 0, 0, 0, 0}};
static constexpr Ngs2DefaultRow FRONT_RIGHT{HALF_POWER, {0, 1}, {0, 1, 0, 0, 0, 0}, {0, 1, 0, 0, 0, 0, 0, 0}};
static constexpr Ngs2DefaultRow LFE{0.0f, {0, 0}, {0, 0, 0, 1, 0, 0}, {0, 0, 0, 1, 0, 0, 0, 0}};
static constexpr Ngs2DefaultRow QUAD_LEFT{0.5f, {HALF_POWER, 0}, {0, 0, 0, 0, 1, 0}, {0, 0, 0, 0, 1, 0, 0, 0}};
static constexpr Ngs2DefaultRow QUAD_RIGHT{0.5f, {0, HALF_POWER}, {0, 0, 0, 0, 0, 1}, {0, 0, 0, 0, 0, 1, 0, 0}};
static constexpr Ngs2DefaultRow FIVE_SURROUND_LEFT{0.5f, {0, 0}, {0, 0, 0, 0, 1, 0}, {0, 0, 0, 0, 1, 0, 0, 0}};
static constexpr Ngs2DefaultRow FIVE_SURROUND_RIGHT{0.5f, {0, 0}, {0, 0, 0, 0, 0, 1}, {0, 0, 0, 0, 0, 1, 0, 0}};
static constexpr Ngs2DefaultRow BACK_CENTER{QUARTER_POWER, {QUARTER_POWER, QUARTER_POWER}, {0, 0, 0, 0, HALF_POWER, HALF_POWER}, {0, 0, 0, 0, 0, 0, HALF_POWER, HALF_POWER}};
static constexpr Ngs2DefaultRow SURROUND_LEFT{0.5f, {0.5f, 0}, {0, 0, 0, 0, 1, 0}, {0, 0, 0, 0, 1, 0, 0, 0}};
static constexpr Ngs2DefaultRow SURROUND_RIGHT{0.5f, {0, 0.5f}, {0, 0, 0, 0, 0, 1}, {0, 0, 0, 0, 0, 1, 0, 0}};
static constexpr Ngs2DefaultRow BACK_LEFT{0.5f, {0.5f, 0}, {0, 0, 0, 0, 1, 0}, {0, 0, 0, 0, 0, 0, 1, 0}};
static constexpr Ngs2DefaultRow BACK_RIGHT{0.5f, {0, 0.5f}, {0, 0, 0, 0, 0, 1}, {0, 0, 0, 0, 0, 0, 0, 1}};
static constexpr Ngs2DefaultRow SURROUND_LEFT_51{0.5f, {HALF_POWER, 0}, {0, 0, 0, 0, 1, 0}, {0, 0, 0, 0, 1, 0, 0, 0}};
static constexpr Ngs2DefaultRow SURROUND_RIGHT_51{0.5f, {0, HALF_POWER}, {0, 0, 0, 0, 0, 1}, {0, 0, 0, 0, 0, 1, 0, 0}};
static constexpr Ngs2DefaultRow SURROUND_LEFT_71{HALF_POWER, {HALF_POWER, 0}, {0, 0, 0, 0, 1, 0}, {0, 0, 0, 0, 1, 0, 0, 0}};
static constexpr Ngs2DefaultRow SURROUND_RIGHT_71{HALF_POWER, {0, HALF_POWER}, {0, 0, 0, 0, 0, 1}, {0, 0, 0, 0, 0, 1, 0, 0}};
static constexpr Ngs2DefaultRow BACK_LEFT_71{HALF_POWER, {HALF_POWER, 0}, {0, 0, 0, 0, 1, 0}, {0, 0, 0, 0, 0, 0, 1, 0}};
static constexpr Ngs2DefaultRow BACK_RIGHT_71{HALF_POWER, {0, HALF_POWER}, {0, 0, 0, 0, 0, 1}, {0, 0, 0, 0, 0, 0, 0, 1}};

static constexpr Ngs2DefaultRow DEFAULT_MAP[NGS2_MAX_CHANNELS][NGS2_MAX_CHANNELS] = {
    {MONO_CENTER},
    {FRONT_LEFT, FRONT_RIGHT},
    {FRONT_LEFT, FRONT_RIGHT, LFE},
    {FRONT_LEFT, FRONT_RIGHT, QUAD_LEFT, QUAD_RIGHT},
    {FRONT_LEFT, FRONT_RIGHT, MONO_CENTER, FIVE_SURROUND_LEFT, FIVE_SURROUND_RIGHT},
    {FRONT_LEFT, FRONT_RIGHT, MONO_CENTER, LFE, PS4_LIBRARY ? SURROUND_LEFT : SURROUND_LEFT_51, PS4_LIBRARY ? SURROUND_RIGHT : SURROUND_RIGHT_51},
    {FRONT_LEFT, FRONT_RIGHT, MONO_CENTER, LFE, SURROUND_LEFT, SURROUND_RIGHT, BACK_CENTER},
    {FRONT_LEFT, FRONT_RIGHT, MONO_CENTER, LFE, PS4_LIBRARY ? SURROUND_LEFT : SURROUND_LEFT_71, PS4_LIBRARY ? SURROUND_RIGHT : SURROUND_RIGHT_71, PS4_LIBRARY ? BACK_LEFT : BACK_LEFT_71, PS4_LIBRARY ? BACK_RIGHT : BACK_RIGHT_71},
};

static constexpr Ngs2DefaultRow FIXED_DOWNMIX_51[6] = {FRONT_LEFT, FRONT_RIGHT, MONO_CENTER, LFE, SURROUND_LEFT, SURROUND_RIGHT};
static constexpr Ngs2DefaultRow FIXED_DOWNMIX_71[8] = {FRONT_LEFT, FRONT_RIGHT, MONO_CENTER, LFE, SURROUND_LEFT, SURROUND_RIGHT, BACK_LEFT, BACK_RIGHT};

static float RowLevel(const Ngs2DefaultRow& row, std::uint32_t destChannels, std::uint32_t dest) {
    switch (destChannels) {
        case 1: return row.mono;
        case 2: return row.stereo[dest];
        case 6: return row.surround51[dest];
        case 8: return row.surround71[dest];
        default: throw std::runtime_error("NGS2: the default channel map into " + std::to_string(destChannels) + " channels is not implemented");
    }
}

static void RequireMappedChannels(std::uint32_t sourceChannels, std::uint32_t destChannels) {
    if (sourceChannels > NGS2_MAX_CHANNELS || destChannels > NGS2_MAX_CHANNELS) {
        throw std::runtime_error("NGS2: the default channel map from " + std::to_string(sourceChannels) +
                                 " into " + std::to_string(destChannels) + " channels is not implemented");
    }
}

struct Ngs2MapTerm {
    std::uint8_t dest;
    std::uint8_t source;
    float level;
};

struct Ngs2PairMap {
    std::uint32_t sourceChannels;
    std::uint32_t destChannelSet;
    Ngs2MapTerm terms[8];
};

template <typename... TCounts>
static constexpr std::uint32_t ChannelSet(TCounts... counts) {
    return ((1u << counts) | ...);
}

static constexpr Ngs2PairMap ODD_COUNT_MAPS[] = {
    {1, ChannelSet(3, 4), {{0, 0, HALF_POWER}, {1, 0, HALF_POWER}}},
    {1, ChannelSet(5, 7), {{2, 0, 1}}},
    {2, ChannelSet(3, 4, 5, 7), {{0, 0, 1}, {1, 1, 1}}},
    {3, ChannelSet(1), {{0, 0, HALF_POWER}, {0, 1, HALF_POWER}, {0, 2, 1}}},
    {3, ChannelSet(2, 3, 4), {{0, 0, 1}, {0, 2, HALF_POWER}, {1, 1, 1}, {1, 2, HALF_POWER}}},
    {3, ChannelSet(5, 6, 7, 8), {{0, 0, 1}, {1, 1, 1}, {2, 2, 1}}},
    {4, ChannelSet(1), {{0, 0, HALF_POWER}, {0, 1, HALF_POWER}, {0, 2, 0.5f}, {0, 3, 0.5f}}},
    {4, ChannelSet(2), {{0, 0, 1}, {0, 2, HALF_POWER}, {1, 1, 1}, {1, 3, HALF_POWER}}},
    {4, ChannelSet(3), {{0, 0, 1}, {1, 1, 1}, {2, 2, 1}}},
    {4, ChannelSet(4), {{0, 0, 1}, {1, 1, 1}, {2, 2, 1}, {3, 3, 1}}},
    {4, ChannelSet(5), {{0, 0, 1}, {1, 1, 1}, {4, 2, 1}}},
    {4, ChannelSet(6, 7, 8), {{0, 0, 1}, {1, 1, 1}, {4, 2, 1}, {5, 3, 1}}},
    {5, ChannelSet(1), {{0, 0, HALF_POWER}, {0, 1, HALF_POWER}, {0, 2, 1}, {0, 3, 0.5f}, {0, 4, 0.5f}}},
    {5, ChannelSet(2), {{0, 0, 1}, {0, 2, HALF_POWER}, {0, 3, HALF_POWER}, {1, 1, 1}, {1, 2, HALF_POWER}, {1, 4, HALF_POWER}}},
    {5, ChannelSet(3), {{0, 0, 1}, {0, 2, HALF_POWER}, {1, 1, 1}, {1, 2, HALF_POWER}, {2, 3, 1}}},
    {5, ChannelSet(4), {{0, 0, 1}, {0, 2, HALF_POWER}, {1, 1, 1}, {1, 2, HALF_POWER}, {2, 3, 1}, {3, 4, 1}}},
    {5, ChannelSet(5), {{0, 0, 1}, {1, 1, 1}, {2, 2, 1}, {4, 3, 1}}},
    {5, ChannelSet(6, 7, 8), {{0, 0, 1}, {1, 1, 1}, {2, 2, 1}, {4, 3, 1}, {5, 4, 1}}},
    {6, ChannelSet(3), {{0, 0, 1}, {0, 2, HALF_POWER}, {1, 1, 1}, {1, 2, HALF_POWER}, {2, 4, 1}}},
    {6, ChannelSet(4), {{0, 0, 1}, {0, 2, HALF_POWER}, {1, 1, 1}, {1, 2, HALF_POWER}, {2, 4, 1}, {3, 5, 1}}},
    {6, ChannelSet(5), {{0, 0, 1}, {1, 1, 1}, {2, 2, 1}, {3, 3, 1}, {4, 4, 1}}},
    {6, ChannelSet(7), {{0, 0, 1}, {1, 1, 1}, {2, 2, 1}, {3, 3, 1}, {4, 4, 1}, {5, 5, 1}}},
    {7, ChannelSet(1), {{0, 0, HALF_POWER}, {0, 1, HALF_POWER}, {0, 2, 1}, {0, 4, 0.5f}, {0, 5, 0.5f}, {0, 6, QUARTER_POWER}}},
    {7, ChannelSet(2), {{0, 0, 1}, {0, 2, HALF_POWER}, {0, 4, HALF_POWER}, {0, 6, 0.5f}, {1, 1, 1}, {1, 2, HALF_POWER}, {1, 5, HALF_POWER}, {1, 6, 0.5f}}},
    {7, ChannelSet(3), {{0, 0, 1}, {0, 2, HALF_POWER}, {1, 1, 1}, {1, 2, HALF_POWER}, {2, 4, 1}, {2, 6, HALF_POWER}}},
    {7, ChannelSet(4), {{0, 0, 1}, {0, 2, HALF_POWER}, {1, 1, 1}, {1, 2, HALF_POWER}, {2, 4, 1}, {2, 6, HALF_POWER}, {3, 5, 1}, {3, 6, HALF_POWER}}},
    {7, ChannelSet(5), {{0, 0, 1}, {1, 1, 1}, {2, 2, 1}, {3, 3, 1}, {4, 4, 1}, {4, 6, HALF_POWER}}},
    {7, ChannelSet(6), {{0, 0, 1}, {1, 1, 1}, {2, 2, 1}, {3, 3, 1}, {4, 4, 1}, {4, 6, HALF_POWER}, {5, 5, 1}, {5, 6, HALF_POWER}}},
    {7, ChannelSet(7), {{0, 0, 1}, {1, 1, 1}, {2, 2, 1}, {3, 3, 1}, {4, 4, 1}, {5, 5, 1}, {6, 6, HALF_POWER}}},
    {7, ChannelSet(8), {{0, 0, 1}, {1, 1, 1}, {2, 2, 1}, {3, 3, 1}, {4, 4, 1}, {5, 5, 1}, {6, 6, HALF_POWER}, {7, 6, HALF_POWER}}},
    {8, ChannelSet(3), {{0, 0, 1}, {1, 1, 1}, {2, 4, 1}, {2, 6, 1}}},
    {8, ChannelSet(4), {{0, 0, 1}, {1, 1, 1}, {2, 4, 1}, {2, 6, 1}, {3, 5, 1}, {3, 7, 1}}},
    {8, ChannelSet(5), {{0, 0, 1}, {1, 1, 1}, {2, 2, 1}, {3, 3, 1}, {4, 4, 1}, {4, 6, 1}}},
    {8, ChannelSet(7), {{0, 0, 1}, {1, 1, 1}, {2, 2, 1}, {3, 3, 1}, {4, 4, 1}, {5, 5, 1}, {6, 6, 1}}},
};

static bool HasDefaultMap(std::uint32_t channels) {
    return channels == 1 || channels == 2 || channels == 6 || channels == 8;
}

static float OddCountLevel(std::uint32_t sourceChannels, std::uint32_t source, std::uint32_t destChannels, std::uint32_t dest) {
    for (const auto& map : ODD_COUNT_MAPS) {
        if (map.sourceChannels != sourceChannels || (map.destChannelSet & ChannelSet(destChannels)) == 0) continue;
        for (const auto& term : map.terms) {
            if (term.dest == dest && term.source == source) return term.level;
        }
        return 0.0f;
    }
    throw std::runtime_error("NGS2: the default channel map from " + std::to_string(sourceChannels) + " into " + std::to_string(destChannels) + " channels is not implemented");
}

float Ngs2DefaultLevel(std::uint32_t sourceChannels, std::uint32_t source, std::uint32_t destChannels, std::uint32_t dest) {
    RequireMappedChannels(sourceChannels, destChannels);
    if (!PS4_LIBRARY && (!HasDefaultMap(sourceChannels) || !HasDefaultMap(destChannels))) return OddCountLevel(sourceChannels, source, destChannels, dest);
    return RowLevel(DEFAULT_MAP[sourceChannels - 1][source], destChannels, dest);
}

float Ngs2FixedDownmixLevel(std::uint32_t sourceChannels, std::uint32_t source, std::uint32_t destChannels, std::uint32_t dest) {
    RequireMappedChannels(sourceChannels, destChannels);
    const auto* rows = sourceChannels == 6 ? FIXED_DOWNMIX_51 : sourceChannels == 8 ? FIXED_DOWNMIX_71 : DEFAULT_MAP[sourceChannels - 1];
    return RowLevel(rows[source], destChannels, dest);
}

static bool PortMixesAudio(const Ngs2Port& port) {
    return port.volume != 0.0f || std::any_of(port.mixedGains.begin(), port.mixedGains.end(), [](float gain) { return gain != 0.0f; });
}

static std::uint32_t PortOutputs(const Ngs2Voice& voice, const Ngs2Voice& source, const Ngs2Port& port) {
    const auto* matrix = port.matrix < 0 || source.matrices[port.matrix].empty() ? nullptr : &source.matrices[port.matrix];
    const auto channels = voice.InputChannels();
    return static_cast<std::uint32_t>(matrix == nullptr ? channels : std::min<std::size_t>(channels, matrix->size() / source.channels));
}

static void ForEachGainFrame(float before, float now, std::uint32_t grain, const auto& consume) {
    if (before == now) {
        for (std::uint32_t i = 0; i < grain; i++) consume(i, now);
        return;
    }
    const float step = (now - before) / static_cast<float>(grain);
    std::array<float, 8> lanes;
    for (std::size_t lane = 0; lane < lanes.size(); lane++) lanes[lane] = before + static_cast<float>(lane) * step;
    for (std::uint32_t i = 0; i < grain; i++) {
        auto& level = lanes[i % lanes.size()];
        consume(i, level);
        level += 8.0f * step;
    }
}

static std::vector<float> PortGains(const Ngs2Voice& voice, const Ngs2Voice& source, const Ngs2Port& port, std::uint32_t& outputs) {
    const auto* matrix = port.matrix < 0 || source.matrices[port.matrix].empty() ? nullptr : &source.matrices[port.matrix];
    const auto channels = voice.InputChannels();
    outputs = PortOutputs(voice, source, port);
    std::vector<float> gains(static_cast<std::size_t>(outputs) * source.channels);
    for (std::uint32_t dst = 0; dst < outputs; dst++) {
        for (std::uint32_t src = 0; src < source.channels; src++) {
            const float level = matrix == nullptr ? Ngs2DefaultLevel(source.channels, src, channels, dst) : (*matrix)[dst * source.channels + src];
            gains[dst * source.channels + src] = level * port.volume;
        }
    }
    return gains;
}

static void MixPort(Ngs2Voice& voice, const Ngs2Voice& source, const Ngs2Port& port, std::uint32_t sourceBuffer, const std::vector<float>& gains, std::vector<float>& destSamples, std::uint32_t grain) {
    const auto& sourceSamples = source.Samples(sourceBuffer);
    if (sourceSamples.size() != static_cast<std::size_t>(grain) * source.channels ||
        destSamples.size() != static_cast<std::size_t>(grain) * voice.InputChannels()) {
        throw std::runtime_error("NGS2: channel layout changes during input rendering are not implemented");
    }
    for (std::size_t entry = 0; entry < gains.size(); entry++) {
        float* out = destSamples.data() + entry / source.channels * grain;
        const float* in = sourceSamples.data() + entry % source.channels * grain;
        const float now = gains[entry];
        const float before = port.mixed ? port.mixedGains[entry] : now;
        if (before == now && now == 0.0f) continue;
        ForEachGainFrame(before, now, grain, [&](std::uint32_t i, float level) {
            out[i] = std::fma(in[i], level, out[i]);
        });
    }
}

static void MixInputs(Ngs2Voice& voice, const std::vector<Ngs2Voice*>& voices, std::uint32_t grain, std::uint32_t systemRate) {
    auto& key = voice.compressor.keySamples;
    const bool useKey = !PS4_LIBRARY && voice.rack->rackId == SCE_NGS2_RACK_ID_SUBMIXER &&
        voice.rack->maxInputs >= 2 && (voice.compressor.param.flags & 0x9u) == 0x8u;
    if (useKey) key.assign(voice.samples.size(), 0.0f);
    else key.clear();
    for (auto* source : voices) {
        for (std::size_t p = 0; p < source->ports.size(); p++) {
            auto& port = source->ports[p];
            if (port.dest != &voice) continue;
            if (!PortMixesAudio(port)) {
                if (source->channels != 0) {
                    port.mixedOutputs = PortOutputs(voice, *source, port);
                    port.mixedSources = source->channels;
                    port.mixedGains.assign(static_cast<std::size_t>(port.mixedOutputs) * source->channels, 0.0f);
                    port.mixed = true;
                }
                continue;
            }
            const auto destInput = port.destInput;
            RenderVoice(*source, voices, grain, systemRate);
            if (port.dest != &voice || port.destInput != destInput) {
                throw std::runtime_error("NGS2: patch changes during source rendering are not implemented");
            }
            if (source->channels == 0) continue;
            std::uint32_t outputs = 0;
            auto gains = PortGains(voice, *source, port, outputs);
            if (port.mixed && (port.mixedOutputs != outputs || port.mixedSources != source->channels)) port.mixed = false;
            const bool secondaryInput = destInput != 0 && voice.rack->rackId == SCE_NGS2_RACK_ID_SUBMIXER;
            if (source->hasSamples && !source->KilledForRender() && (!secondaryInput || (useKey && destInput == 1))) {
                const auto sourceBuffer = source->rack->customPortBuffers.empty() ? 0u : source->rack->customPortBuffers[p];
                auto& samples = secondaryInput ? key : voice.Samples(destInput);
                MixPort(voice, *source, port, sourceBuffer, gains, samples, grain);
                if (!secondaryInput) voice.hasSamples = true;
            }
            port.mixedGains = std::move(gains);
            port.mixedOutputs = outputs;
            port.mixedSources = source->channels;
            port.mixed = true;
        }
    }
}

static float CompressorCoefficient(float seconds, std::uint32_t sampleRate) {
    const auto samples = static_cast<std::int32_t>(seconds * static_cast<float>(sampleRate));
    return samples == 0 ? 0.0f : std::exp(-1.0f / static_cast<float>(samples));
}

static bool CompressorKnee(float knee) {
    if (knee == 0.0f) return false;
    if (!PS4_LIBRARY) return true;
    return ApplicationCompiledSdkVersion() >= 0x1700000;
}

static void ProcessCompressor(Ngs2Voice& voice, std::uint32_t grain, std::uint32_t sampleRate) {
    auto& compressor = voice.compressor;
    if (!compressor.configured) return;
    const auto& param = compressor.param;
    const bool mastering = voice.rack->rackId == SCE_NGS2_RACK_ID_MASTERING;
    if ((param.flags & 1u) != 0) {
        compressor.gain.fill(1.0f);
        return;
    }
    if (voice.userFxHandler != nullptr) throw std::runtime_error("NGS2: a submixer compressor on a voice with a UserFx handler is not implemented");
    const auto channels = std::min<std::uint32_t>(voice.channels, NGS2_MAX_CHANNELS);
    const auto& detector = compressor.keySamples.empty() ? voice.samples : compressor.keySamples;
    const float attack = CompressorCoefficient(param.attack_time, sampleRate);
    const float release = CompressorCoefficient(param.release_time, sampleRate);
    const bool knee = CompressorKnee(param.knee);
    std::array<float, NGS2_MAX_CHANNELS> level{};
    for (std::uint32_t start = 0; start < grain; start += 32) {
        const auto count = std::min<std::uint32_t>(32, grain - start);
        for (std::uint32_t channel = 0; channel < channels; channel++) {
            const float* samples = detector.data() + static_cast<std::size_t>(channel) * grain + start;
            float value = 0.0f;
            if ((param.flags & 2u) != 0) {
                for (std::uint32_t i = 0; i < count; i++) value += samples[i] * samples[i];
                value = std::sqrt(value / static_cast<float>(count));
            } else {
                for (std::uint32_t i = 0; i < count; i++) value = std::max(value, std::abs(samples[i]));
            }
            level[channel] = value;
        }
        if (PS4_LIBRARY || (param.flags & 0x20u) == 0) {
            const bool lfeApart = (param.flags & (PS4_LIBRARY ? 0x8u : 0x10u)) != 0;
            float loudest = 0.0f;
            for (std::uint32_t channel = 0; channel < channels; channel++) {
                if (!lfeApart || channel != 3) loudest = std::max(loudest, level[channel]);
            }
            for (std::uint32_t channel = 0; channel < channels; channel++) {
                if (!lfeApart || channel != 3) level[channel] = loudest;
            }
        }
        const float kneeStart = knee ? param.threshold * (1.0f - param.knee * 0.5f) : param.threshold;
        const float kneeWidth = param.threshold - kneeStart;
        for (std::uint32_t channel = 0; channel < channels; channel++) {
            const float x = level[channel];
            float target = 1.0f;
            if (x > kneeStart && x - kneeStart <= kneeWidth) {
                const float d = x - kneeStart;
                target = (kneeStart + d * (1.0f + 0.5f * (d / kneeWidth) * (param.ratio - 1.0f))) / x;
            } else if (x > kneeStart) {
                target = mastering ? param.threshold / x : (param.threshold + (x - param.threshold) * param.ratio) / x;
            }
            float& gain = compressor.gain[channel];
            const float coefficient = gain <= target ? release : attack;
            float* samples = voice.samples.data() + static_cast<std::size_t>(channel) * grain + start;
            for (std::uint32_t i = 0; i < count; i++) {
                gain = coefficient * gain + (1.0f - coefficient) * target;
                samples[i] *= gain * param.level;
            }
            if (std::abs(target - gain) <= 0.01f && (mastering || coefficient * gain + (1.0f - coefficient) * target == gain)) gain = target;
        }
    }
}

void Ngs2UpdatePeakMeter(Ngs2Voice& voice, std::uint32_t grain) {
    if (voice.peakMeterMode == 0 || voice.channels == 0) {
        voice.peakHeight = 0.0f;
        return;
    }
    const auto blocks = std::clamp(voice.rack->peakMeterBlocks, 1u, 256u);
    if (voice.peakMeterHistory.size() != voice.channels ||
        (!voice.peakMeterHistory.empty() && voice.peakMeterHistory.front().size() != blocks)) {
        voice.peakMeterHistory.assign(voice.channels, std::vector<float>(blocks, 0.0f));
        voice.peakMeterCount = 0;
        voice.peakMeterCursor = 0;
    }
    for (std::uint32_t channel = 0; channel < voice.channels; channel++) {
        float value = 0.0f;
        if (voice.peakMeterMode == 1) {
            for (std::uint32_t i = 0; i < grain; i++) value = std::max(value, std::abs(voice.samples[channel * grain + i]));
        } else {
            for (std::uint32_t i = 0; i < grain; i++) {
                const float sample = voice.samples[channel * grain + i];
                value += sample * sample;
            }
        }
        voice.peakMeterHistory[channel][voice.peakMeterCursor] = value;
    }
    voice.peakMeterCursor = (voice.peakMeterCursor + 1) % blocks;
    voice.peakMeterCount = std::min<std::uint32_t>(voice.peakMeterCount + 1, blocks);
    float height = 0.0f;
    const bool customMastering = voice.rack->rackId == SCE_NGS2_RACK_ID_CUSTOM_MASTERING;
    if (customMastering) voice.masteringChannelPeaks.resize(voice.channels);
    for (std::uint32_t channel = 0; channel < voice.channels; channel++) {
        float channelPeak = 0.0f;
        if (voice.peakMeterMode == 1) {
            for (std::uint32_t block = 0; block < voice.peakMeterCount; block++) {
                channelPeak = std::max(channelPeak, voice.peakMeterHistory[channel][block]);
            }
        } else {
            for (std::uint32_t block = 0; block < voice.peakMeterCount; block++) channelPeak += voice.peakMeterHistory[channel][block];
            channelPeak = std::sqrt(channelPeak / static_cast<float>(voice.peakMeterCount * grain));
        }
        if (customMastering) voice.masteringChannelPeaks[channel] = channelPeak;
        height = std::max(height, channelPeak);
    }
    voice.peakHeight = height;
}

static void RenderVoice(Ngs2Voice& voice, const std::vector<Ngs2Voice*>& voices, std::uint32_t grain, std::uint32_t systemRate) {
    if (voice.rendered) return;
    if (voice.rendering) throw std::invalid_argument("NGS2: the voice patches form a cycle");
    voice.rendering = true;
    struct RenderingScope {
        bool& active;
        ~RenderingScope() { active = false; }
    } renderingScope{voice.rendering};
    voice.samples.assign(static_cast<std::size_t>(grain) * voice.InputChannels(), 0.0f);
    for (auto& buffer : voice.customBuffers) buffer.assign(static_cast<std::size_t>(grain) * voice.InputChannels(), 0.0f);
    voice.hasSamples = false;
    const bool pitchShiftActive = (Ngs2HasPitchShift(voice) || voice.IsSampler() || voice.IsMixer()) &&
        (voice.state == Ngs2PlayState::Paused || voice.outputTransition == Ngs2VoiceTransition::Stop || voice.outputTransition == Ngs2VoiceTransition::Kill);
    const bool frozenSampler = voice.IsSampler() && voice.state == Ngs2PlayState::Paused && voice.pausedAfterDecode;
    if ((voice.state == Ngs2PlayState::Playing || pitchShiftActive) && voice.channels != 0) {
        if (voice.rack->rackId == SCE_NGS2_RACK_ID_SAMPLER || voice.rack->rackId == SCE_NGS2_RACK_ID_CUSTOM_SAMPLER) {
            if (frozenSampler) RunFiltersOverSilence(voice, grain);
            else if (voice.outputTransition != Ngs2VoiceTransition::Kill) RenderSampler(voice, grain, systemRate);
        } else {
            MixInputs(voice, voices, grain, systemRate);
            if (voice.masteringLfe.enabled) Ngs2ApplyMasteringLfe(voice, grain, systemRate);
            if (voice.rack->rackId == SCE_NGS2_RACK_ID_SUBMIXER ||
                (!PS4_LIBRARY && voice.rack->rackId == SCE_NGS2_RACK_ID_MASTERING)) {
                ProcessCompressor(voice, grain, systemRate);
            }
        }
        if (voice.rack->rackId == SCE_NGS2_RACK_ID_REVERB && voice.reverb) voice.hasSamples = Ngs2ProcessReverb(voice, grain, systemRate);
        Ngs2ProcessLegacyUserFx(voice, grain, systemRate);
        Ngs2ProcessUserFx(voice, grain, systemRate);
        Ngs2ApplyVoiceGain(voice, grain);
        if (voice.rack->rackId != SCE_NGS2_RACK_ID_CUSTOM_MASTERING) Ngs2UpdatePeakMeter(voice, grain);
    }
    if (voice.samples.size() != static_cast<std::size_t>(grain) * voice.channels) voice.samples.assign(static_cast<std::size_t>(grain) * voice.channels, 0.0f);
    voice.rendered = true;
}

struct Ngs2RenderJob {
    Ngs2Voice* voice;
    const std::vector<Ngs2Voice*>* voices;
    std::uint32_t grain;
    std::uint32_t sampleRate;
    std::exception_ptr error;
};

static void APS5_VABI RunRenderJob(void* context, std::uint32_t index) {
    auto& job = static_cast<Ngs2RenderJob*>(context)[index];
    const bool previous = Ngs2SetJobWorker(true);
    struct WorkerScope {
        bool previous;
        ~WorkerScope() { Ngs2SetJobWorker(previous); }
    } workerScope{previous};
    try { RenderVoice(*job.voice, *job.voices, job.grain, job.sampleRate); }
    catch (...) {
        job.error = std::current_exception();
        std::fill(job.voice->samples.begin(), job.voice->samples.end(), 0.0f);
        job.voice->hasSamples = false;
        job.voice->rendered = true;
    }
}

static bool ScheduledVoice(const Ngs2Voice& voice) {
    return voice.channels != 0 && (voice.state == Ngs2PlayState::Playing ||
        ((voice.IsSampler() || voice.IsMixer() || Ngs2HasPitchShift(voice)) && (voice.state == Ngs2PlayState::Paused || voice.outputTransition == Ngs2VoiceTransition::Stop || voice.outputTransition == Ngs2VoiceTransition::Kill)));
}

static void RenderScheduled(Ngs2System& system, const std::vector<Ngs2Voice*>& voices, std::uint32_t grain) {
    auto& manager = system.jobManagers[0];
    const auto& option = manager.option;
    if (option.submit_handler == nullptr || option.flush_handler == nullptr || option.join_handler == nullptr) {
        throw std::invalid_argument("NGS2: an active render job manager requires submit, flush and join handlers");
    }
    std::vector<std::uint32_t> depth(voices.size());
    std::vector<std::uint8_t> visiting(voices.size());
    const auto rank = [&](auto&& self, std::size_t i) -> std::uint32_t {
        if (depth[i] != 0) return depth[i];
        if (visiting[i] != 0) throw std::invalid_argument("NGS2: the voice patches form a cycle");
        visiting[i] = 1;
        std::uint32_t value = 1;
        if (!voices[i]->IsSampler()) {
            for (std::size_t j = 0; j < voices.size(); ++j) {
                if (!ScheduledVoice(*voices[j])) continue;
                for (const auto& port : voices[j]->ports) {
                    if (port.dest == voices[i] && PortMixesAudio(port)) value = std::max(value, self(self, j) + 1);
                }
            }
        }
        visiting[i] = 0;
        return depth[i] = value;
    };
    std::vector<std::size_t> order;
    for (std::size_t i = 0; i < voices.size(); ++i) {
        if (ScheduledVoice(*voices[i])) { rank(rank, i); order.push_back(i); }
        else RenderVoice(*voices[i], voices, grain, system.option.sample_rate);
    }
    const auto rackIndex = [&](const Ngs2Voice* voice) { return std::find(system.racks.begin(), system.racks.end(), voice->rack) - system.racks.begin(); };
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        if (depth[a] != depth[b]) return depth[a] < depth[b];
        return rackIndex(voices[a]) > rackIndex(voices[b]);
    });
    std::vector<Ngs2RenderJob> jobs;
    jobs.reserve(order.size());
    for (auto i : order) jobs.push_back({voices[i], &voices, grain, system.option.sample_rate, {}});
    system.jobsExecuting = true;
    struct JobScope {
        Ngs2System& system;
        ~JobScope() { system.jobsExecuting = false; }
    } jobScope{system};
    bool submitted = false;
    struct Completion {
        const Ngs2JobManager& manager;
        bool& submitted;
        ~Completion() {
            if (submitted) {
                const Ngs2Unlocked unlocked;
                manager.option.join_handler(manager.handle);
            }
        }
    } completion{manager, submitted};
    std::size_t start = 0;
    while (start < jobs.size()) {
        auto end = start + 1;
        while (end < jobs.size() && depth[order[end]] == depth[order[start]]) ++end;
        for (auto batch = start; batch < end;) {
            const auto count = static_cast<std::uint32_t>(std::min<std::size_t>(end - batch, option.max_jobs));
            submitted = true;
            const Ngs2Unlocked unlocked;
            option.submit_handler(manager.handle, RunRenderJob, jobs.data() + batch, count);
            batch += count;
        }
        {
            const Ngs2Unlocked unlocked;
            if (end == jobs.size()) { option.join_handler(manager.handle); submitted = false; }
            else option.flush_handler(manager.handle);
        }
        start = end;
    }
    for (const auto& job : jobs) if (job.error) std::rethrow_exception(job.error);
    if (jobs.empty()) {
        const Ngs2Unlocked unlocked;
        option.join_handler(manager.handle);
    }
}

static std::size_t SampleBytes(std::uint32_t waveformType) {
    if (waveformType == SCE_NGS2_WAVEFORM_TYPE_PCM_I16L) return sizeof(std::int16_t);
    if (waveformType == SCE_NGS2_WAVEFORM_TYPE_PCM_F32L) return sizeof(float);
    throw std::runtime_error("NGS2: render waveform type " + Ngs2Hex(waveformType) + " is not implemented");
}

static bool HasMasteringMap(std::uint32_t channels, std::uint32_t outputChannels) {
    return HasDefaultMap(channels) && HasDefaultMap(outputChannels);
}

static float MasteringOutputLevel(std::uint32_t channels, std::uint32_t channel, std::uint32_t outputChannels, std::uint32_t dest, bool customMastering) {
    if (PS4_LIBRARY && customMastering) return channel == dest ? 1.0f : 0.0f;
    if (channels == outputChannels) return PS4_LIBRARY || HasDefaultMap(channels) ? static_cast<float>(channel == dest) : OddCountLevel(channels, channel, channels, dest);
    if (channels == 1 && !PS4_LIBRARY) return dest == 0 ? 1.0f : 0.0f;
    return Ngs2DefaultLevel(channels, channel, outputChannels, dest);
}

static std::vector<float>& OutputMix(std::vector<std::vector<float>>& mixes, const Ngs2RenderBufferInfo* bufferInfo, std::uint32_t numBufferInfo,
                                     const Ngs2Voice& voice, std::uint32_t grain) {
    if (voice.outputId >= numBufferInfo) throw std::invalid_argument("NGS2: mastering output " + std::to_string(voice.outputId) + " has no render buffer");
    const auto& output = bufferInfo[voice.outputId];
    const auto sampleBytes = SampleBytes(output.waveform_type);
    if (output.num_channels != voice.channels && !HasMasteringMap(voice.channels, output.num_channels)) throw std::runtime_error("NGS2: mixing " + std::to_string(voice.channels) + " mastering channels into " + std::to_string(output.num_channels) + " is not implemented");
    if (output.buffer == nullptr || output.buffer_size < static_cast<std::size_t>(grain) * output.num_channels * sampleBytes) {
        throw std::invalid_argument("NGS2: render buffer " + std::to_string(voice.outputId) + " is missing or too small");
    }
    auto& mix = mixes[voice.outputId];
    if (mix.empty()) mix.resize(static_cast<std::size_t>(grain) * output.num_channels);
    return mix;
}

static void WriteOutput(const Ngs2RenderBufferInfo& output, const std::vector<float>& mix) {
    if (output.waveform_type == SCE_NGS2_WAVEFORM_TYPE_PCM_F32L) {
        std::memcpy(output.buffer, mix.data(), mix.size() * sizeof(float));
        return;
    }
    auto* pcm = static_cast<std::int16_t*>(output.buffer);
    for (std::size_t i = 0; i < mix.size(); i++) {
        const float scaled = mix[i] * 32767.0f;
        pcm[i] = std::isnan(scaled) ? 0 : static_cast<std::int16_t>(std::clamp(scaled, -32767.0f, 32767.0f));
    }
}

static std::vector<std::size_t> OutputBytes(const Ngs2System& system, const Ngs2RenderBufferInfo* bufferInfo, std::uint32_t numBufferInfo) {
    const auto grain = system.option.num_grain_samples;
    std::vector<std::size_t> outputBytes(numBufferInfo);
    for (std::uint32_t i = 0; i < numBufferInfo; i++) {
        const auto& output = bufferInfo[i];
        if (output.buffer == nullptr) continue;
        if (output.num_channels == 0 || output.num_channels > NGS2_MAX_CHANNELS) {
            throw std::invalid_argument("NGS2: render channel count is invalid");
        }
        outputBytes[i] = static_cast<std::size_t>(grain) * output.num_channels * SampleBytes(output.waveform_type);
        if (output.buffer_size < outputBytes[i]) throw std::invalid_argument("NGS2: render buffer " + std::to_string(i) + " is too small");
    }
    return outputBytes;
}

void Ngs2RenderRefused(const Ngs2System& system, const Ngs2RenderBufferInfo* bufferInfo, std::uint32_t numBufferInfo) {
    const std::size_t grain = system.option.num_grain_samples;
    for (std::uint32_t i = 0; i < numBufferInfo; i++) {
        const auto& output = bufferInfo[i];
        const std::size_t bytes = grain * output.num_channels * SampleBytes(output.waveform_type);
        if (output.buffer_size < bytes) throw std::invalid_argument("NGS2: render buffer " + std::to_string(i) + " is too small");
        if (output.buffer != nullptr) std::memset(output.buffer, 0, bytes);
    }
}

void Ngs2RenderSilence(const Ngs2System& system, const Ngs2RenderBufferInfo* bufferInfo, std::uint32_t numBufferInfo) {
    const auto outputBytes = OutputBytes(system, bufferInfo, numBufferInfo);
    for (std::uint32_t i = 0; i < numBufferInfo; i++) {
        if (outputBytes[i] != 0) std::memset(bufferInfo[i].buffer, 0, outputBytes[i]);
    }
}

void Ngs2RenderSystem(Ngs2System& system, const Ngs2RenderBufferInfo* bufferInfo, std::uint32_t numBufferInfo) {
    const auto grain = system.option.num_grain_samples;
    const auto outputBytes = OutputBytes(system, bufferInfo, numBufferInfo);
    std::vector<Ngs2Voice*> voices;
    for (auto* rack : system.racks) {
        for (auto& voice : rack->voices) {
            voice.ApplyPendingControls();
            voice.decodePendingAtGrain = Ngs2DecodePending(voice);
            if (!PS4_LIBRARY && voice.IsSampler() && voice.waveformType == SCE_NGS2_WAVEFORM_TYPE_PCM_I16L) {
                const bool frozen = voice.state == Ngs2PlayState::Paused && voice.pausedAfterDecode;
                const bool mayStart = ScheduledVoice(voice) && !frozen && voice.outputTransition != Ngs2VoiceTransition::Kill;
                voice.pcmCursorPossible = !voice.blocks.empty() && (voice.blocks.front().started || mayStart);
            }
            voice.rendered = false;
            Ngs2PublishSamplerState(voice);
            if (voice.rack->rackId == SCE_NGS2_RACK_ID_CUSTOM_MASTERING) voice.publishedMasteringChannelPeaks = voice.masteringChannelPeaks;
            voices.push_back(&voice);
        }
    }
    {
        struct ProcessingScope {
            Ngs2System& system;
            bool previous;
            explicit ProcessingScope(Ngs2System& value) : system(value), previous(value.processingVoices) { system.processingVoices = true; }
            ~ProcessingScope() { system.processingVoices = previous; }
        } processing(system);
        if (system.jobManagers[0].handle != 0) RenderScheduled(system, voices, grain);
        std::vector<std::vector<float>> mixes(numBufferInfo);
        for (auto* voice : voices) {
            RenderVoice(*voice, voices, grain, system.option.sample_rate);
            if ((voice->rack->rackId != SCE_NGS2_RACK_ID_MASTERING && voice->rack->rackId != SCE_NGS2_RACK_ID_CUSTOM_MASTERING) || !voice->hasSamples || voice->KilledForRender() || Ngs2MasteringOutputUnbound(*voice, numBufferInfo)) continue;
            auto& mix = OutputMix(mixes, bufferInfo, numBufferInfo, *voice, grain);
            const std::uint32_t outputChannels = bufferInfo[voice->outputId].num_channels;
            const auto gain = voice->masteringGain.value_or(Ngs2MasteringGain{});
            if (!PS4_LIBRARY && voice->rack->rackId == SCE_NGS2_RACK_ID_MASTERING) {
                const auto previous = voice->renderedMasteringGain.value_or(gain);
                std::vector<float> mapped(grain);
                for (std::uint32_t dest = 0; dest < outputChannels; dest++) {
                    std::fill(mapped.begin(), mapped.end(), 0.0f);
                    for (std::uint32_t channel = 0; channel < voice->channels; channel++) {
                        const float map = MasteringOutputLevel(voice->channels, channel, outputChannels, dest, false);
                        if (map == 0.0f) continue;
                        for (std::uint32_t i = 0; i < grain; i++) mapped[i] += voice->samples[channel * grain + i] * map;
                    }
                    const bool lfe = dest == 3 && voice->channels >= 4 && outputChannels >= 4;
                    ForEachGainFrame(lfe ? previous.lfe : previous.fbw, lfe ? gain.lfe : gain.fbw, grain, [&](std::uint32_t i, float level) {
                        mix[i * outputChannels + dest] += mapped[i] * level;
                    });
                }
                continue;
            }
            for (std::uint32_t channel = 0; channel < voice->channels; channel++) {
                const bool lfe = channel == 3 && (voice->channels == 6 || voice->channels == 8);
                const float level = lfe ? gain.lfe : gain.fbw;
                for (std::uint32_t dest = 0; dest < outputChannels; dest++) {
                    const float map = MasteringOutputLevel(voice->channels, channel, outputChannels, dest, voice->rack->rackId == SCE_NGS2_RACK_ID_CUSTOM_MASTERING);
                    if (map == 0.0f) continue;
                    for (std::uint32_t i = 0; i < grain; i++) mix[i * outputChannels + dest] += voice->samples[channel * grain + i] * level * map;
                }
            }
        }
        for (std::uint32_t i = 0; i < numBufferInfo; i++) {
            if (!mixes[i].empty()) WriteOutput(bufferInfo[i], mixes[i]);
            else if (outputBytes[i] != 0) std::memset(bufferInfo[i].buffer, 0, outputBytes[i]);
        }
    }
    if (!PS4_LIBRARY) {
        for (auto* rack : system.racks) {
            if (rack->rackId != SCE_NGS2_RACK_ID_MASTERING) continue;
            for (auto& voice : rack->voices) voice.renderedMasteringGain = voice.masteringGain;
        }
    }
    for (auto* rack : system.racks) {
        for (auto& value : rack->voices) {
            auto* voice = &value;
            if (voice->state == Ngs2PlayState::Stopped) voice->state = Ngs2PlayState::Empty;
            const bool wasPaused = (voice->stateFlags & SCE_NGS2_VOICE_STATE_FLAG_PAUSED) != 0;
            voice->stateFlags = static_cast<std::uint32_t>(voice->state);
            voice->pausedAfterDecode = wasPaused && voice->state == Ngs2PlayState::Paused && voice->IsSampler();
            if (voice->pausedAfterDecode && !PS4_LIBRARY) voice->stateFlags |= SCE_NGS2_VOICE_STATE_FLAG_PLAYING;
            if (voice->state == Ngs2PlayState::Playing && voice->IsSampler() && voice->samplerStarved && voice->acceptsBlocks) {
                voice->stateFlags = PS4_LIBRARY
                    ? static_cast<std::uint32_t>(SCE_NGS2_VOICE_STATE_FLAG_INUSE | SCE_NGS2_VOICE_STATE_FLAG_EMPTY)
                    : static_cast<std::uint32_t>(voice->stateFlags | SCE_NGS2_VOICE_STATE_FLAG_EMPTY);
            }
            Ngs2PublishSamplerState(*voice);
        }
        std::vector<std::pair<Ngs2Voice*, Ngs2QueuedCallback>> events;
        for (auto& voice : rack->voices) {
            voice.dispatchBlockCallbacks.swap(voice.pendingBlockCallbacks);
            for (const auto& event : voice.dispatchBlockCallbacks) events.emplace_back(&voice, event);
        }
        struct CallbackScope {
            Ngs2Rack& rack;
            ~CallbackScope() { for (auto& voice : rack.voices) voice.dispatchBlockCallbacks.clear(); }
        } callbackScope{*rack};
        if (system.jobManagers[0].handle != 0) {
            std::stable_sort(events.begin(), events.end(), [](const auto& a, const auto& b) { return a.second.sequence < b.second.sequence; });
        }
        for (const auto& event : events) {
            auto* voice = event.first;
            auto info = event.second.info;
            if (voice->callback == nullptr || (voice->callbackFlags & info.flag) == 0) continue;
            info.callback_data = voice->callbackData;
            const Ngs2Unlocked unlocked;
            voice->callback(&info);
        }
    }
    for (auto* rack : system.racks) ++rack->renderCount;
    system.renderCount++;
}
