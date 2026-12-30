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

#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
#include <immintrin.h>
#endif

#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/General.hpp"
#include "Ngs2Internal.hpp"

#ifdef APS5_NGS2_PS4_LIBRARY
static constexpr bool PS4_LIBRARY = true;
#else
static constexpr bool PS4_LIBRARY = false;
#endif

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
    block.pcmCursor = 0;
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
    if (frameBytes == 0) return 0;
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
        std::uint32_t run = std::min(count - written, voice.pcmRemaining);
        if (block.data != nullptr) {
            const std::size_t availFrames = (block.info.data_size - block.dataCursor) / frameBytes;
            if (availFrames < run) run = static_cast<std::uint32_t>(availFrames);
        }
        Ngs2ReadPcmFrames(voice.waveformType, voice.channels,
            block.data == nullptr ? nullptr : block.data + block.dataCursor,
            dest + written, stride, run);
        const std::uint64_t totalBlockSamples = static_cast<std::uint64_t>(block.info.num_skip_samples) + block.info.num_samples;
        if (voice.pcmRemaining <= totalBlockSamples) {
            const std::uint64_t consumedStart = totalBlockSamples - voice.pcmRemaining;
            const std::uint64_t consumedEnd = consumedStart + run;
            const std::uint64_t skip = block.info.num_skip_samples;
            if (consumedEnd > skip) voice.decodedSamples += consumedEnd - std::max(consumedStart, skip);
        } else {
            const std::uint32_t total32 = block.info.num_skip_samples + block.info.num_samples;
            for (std::uint32_t s = 0; s < run; ++s) {
                const std::uint32_t blockSample = total32 - (voice.pcmRemaining - s);
                if (blockSample >= block.info.num_skip_samples) ++voice.decodedSamples;
            }
        }
        written += run;
        voice.pcmRemaining -= run;
        const std::size_t prevCursor = block.dataCursor;
        const std::size_t chunkBytes = static_cast<std::size_t>(run) * frameBytes;
        voice.decodedBytes += chunkBytes;
        block.dataCursor += chunkBytes;
        const bool crossedDataSize = block.data == nullptr && block.info.data_size != 0 &&
            block.info.data_size % frameBytes == 0 &&
            prevCursor < block.info.data_size && block.dataCursor > block.info.data_size;
        if ((voice.pcmRemaining != 0 && (written == count || block.dataCursor == block.info.data_size)) || crossedDataSize) {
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
        for (auto& buffer : voice.customBuffers) buffer.assign(voice.samples.size(), 0.0f);
        voice.hasSamples = false;
        return;
    }
    if (!voice.IsMultiBufferSampler()) {
        for (auto& filter : voice.filters) {
            if (filter.pending) {
                const auto parameter = filter.parameter;
                Ngs2SetFilter(voice, parameter);
            }
            if (!filter.enabled || (!voice.hasSamples && !Ngs2FilterHasHistory(filter))) continue;
            Ngs2ApplyFilter(voice, filter, grain);
            voice.hasSamples = true;
        }
    }
    const bool buffered = voice.waveformType == SCE_NGS2_WAVEFORM_TYPE_ATRAC9 && voice.atrac9.windowCursor * voice.channels < voice.atrac9.window.size();
    if ((voice.state == Ngs2PlayState::Playing || voice.state == Ngs2PlayState::Paused) && voice.samplerEnded && !buffered) {
        voice.state = Ngs2PlayState::Empty;
    }
}

struct Ngs2IncomingEdge {
    std::uint32_t sourceIndex;
    std::uint32_t portIndex;
};

struct Ngs2RenderGraph {
    std::uint64_t topologyGeneration = 0;
    std::vector<Ngs2Voice*> voices;
    std::vector<std::size_t> rackIndices;
    std::vector<std::uint32_t> incomingOffsets;
    std::vector<std::uint32_t> incomingCursor;
    std::vector<Ngs2IncomingEdge> incomingEdges;
};

struct Ngs2RenderJob {
    Ngs2Voice* voice;
    const Ngs2RenderGraph* graph;
    std::uint32_t grain;
    std::uint32_t sampleRate;
    std::exception_ptr error;
};

struct Ngs2RenderScratch {
    Ngs2RenderGraph graph;
    std::vector<std::uint32_t> depth;
    std::vector<std::uint8_t> visiting;
    std::vector<std::size_t> order;
    std::vector<Ngs2RenderJob> jobs;
    std::vector<std::vector<float>> mixes;
    std::vector<std::uint8_t> mixUsed;
    std::vector<float> mapped;
    std::vector<std::pair<Ngs2Voice*, Ngs2QueuedCallback>> events;
};

void Ngs2RenderScratchDeleter::operator()(Ngs2RenderScratch* scratch) const {
    delete scratch;
}

struct ScratchLease {
    Ngs2System& system;
    Ngs2RenderScratchPtr owned;
    bool borrowed = false;

    explicit ScratchLease(Ngs2System& value) : system(value) {
        if (!system.renderScratchInUse) {
            owned = system.renderScratch ? std::move(system.renderScratch) : Ngs2RenderScratchPtr(new Ngs2RenderScratch());
            system.renderScratchInUse = true;
            borrowed = true;
        } else {
            owned.reset(new Ngs2RenderScratch());
        }
    }

    ~ScratchLease() {
        if (borrowed) {
            owned->jobs.clear();
            owned->events.clear();
            system.renderScratch = std::move(owned);
            system.renderScratchInUse = false;
        }
    }

    Ngs2RenderScratch& Get() { return *owned; }
};

struct OutputByteList {
    static constexpr std::size_t InlineCapacity = 32;
    std::array<std::size_t, InlineCapacity> inlineData{};
    std::vector<std::size_t> heapData;

    explicit OutputByteList(std::size_t count) {
        if (count > InlineCapacity) heapData.assign(count, 0);
    }

    std::size_t& operator[](std::size_t index) { return heapData.empty() ? inlineData[index] : heapData[index]; }
    std::size_t operator[](std::size_t index) const { return heapData.empty() ? inlineData[index] : heapData[index]; }
};

static void RenderVoice(Ngs2Voice& voice, const Ngs2RenderGraph& graph, std::uint32_t grain, std::uint32_t systemRate);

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

static std::uint32_t PortOutputs(const Ngs2Voice& voice, const Ngs2Voice& source, const Ngs2Port& port) {
    const auto* matrix = port.matrix < 0 || source.matrices[port.matrix].empty() ? nullptr : &source.matrices[port.matrix];
    const auto channels = voice.InputChannels();
    return static_cast<std::uint32_t>(matrix == nullptr ? channels : std::min<std::size_t>(channels, matrix->size() / source.channels));
}

static bool HasMatchingGainHistory(const Ngs2Port& port, std::uint32_t sources, std::uint32_t outputs) {
    return port.mixed && port.mixedSources == sources && port.mixedOutputs == outputs;
}

static bool PortMixesAudio(const Ngs2Voice& voice, const Ngs2Voice& source, const Ngs2Port& port) {
    if (port.volume != 0.0f) return true;
    if (source.channels == 0 || !HasMatchingGainHistory(port, source.channels, PortOutputs(voice, source, port))) return false;
    return std::any_of(port.mixedGains.begin(), port.mixedGains.end(), [](float gain) { return gain != 0.0f; });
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

static void FillPortGains(const Ngs2Voice& voice, const Ngs2Voice& source, const Ngs2Port& port, std::uint32_t outputs, float* gains) {
    if (outputs == 0) return;
    const auto* matrix = port.matrix < 0 || source.matrices[port.matrix].empty() ? nullptr : &source.matrices[port.matrix];
    const auto channels = voice.InputChannels();
    const auto sourceChannels = source.channels;
    const float volume = PS4_LIBRARY && std::fpclassify(port.volume) == FP_SUBNORMAL ? 0.0f : port.volume;
    if (matrix != nullptr) {
        const auto count = static_cast<std::size_t>(outputs) * sourceChannels;
        const float* levels = matrix->data();
        for (std::size_t i = 0; i < count; ++i) gains[i] = levels[i] * volume;
        return;
    }
    RequireMappedChannels(sourceChannels, channels);
    if (PS4_LIBRARY || (HasDefaultMap(sourceChannels) && HasDefaultMap(channels))) {
        for (std::uint32_t dst = 0; dst < outputs; ++dst) {
            float* row = gains + static_cast<std::size_t>(dst) * sourceChannels;
            for (std::uint32_t src = 0; src < sourceChannels; ++src) {
                row[src] = RowLevel(DEFAULT_MAP[sourceChannels - 1][src], channels, dst) * volume;
            }
        }
        return;
    }
    for (std::uint32_t dst = 0; dst < outputs; ++dst) {
        float* row = gains + static_cast<std::size_t>(dst) * sourceChannels;
        for (std::uint32_t src = 0; src < sourceChannels; ++src) {
            row[src] = OddCountLevel(sourceChannels, src, channels, dst) * volume;
        }
    }
}

#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
static const bool kRenderCpuHasAvx2 = [] {
    __builtin_cpu_init();
    return __builtin_cpu_supports("avx2") != 0;
}();

static const bool kRenderCpuHasAvx2Fma = [] {
    __builtin_cpu_init();
    return __builtin_cpu_supports("avx2") != 0 && __builtin_cpu_supports("fma") != 0;
}();

static inline bool RenderCpuHasAvx2() { return kRenderCpuHasAvx2; }
static inline bool RenderCpuHasAvx2Fma() { return kRenderCpuHasAvx2Fma; }

[[gnu::target("avx2,fma")]]
static void MixAccumulateConstantAvx2Fma(float* out, const float* in, float gain, std::uint32_t grain) {
    const __m256 vgain = _mm256_set1_ps(gain);
    std::uint32_t i = 0;
    for (; i + 16 <= grain; i += 16) {
        const __m256 in0 = _mm256_loadu_ps(in + i);
        const __m256 in1 = _mm256_loadu_ps(in + i + 8);
        const __m256 out0 = _mm256_loadu_ps(out + i);
        const __m256 out1 = _mm256_loadu_ps(out + i + 8);
        _mm256_storeu_ps(out + i, _mm256_fmadd_ps(in0, vgain, out0));
        _mm256_storeu_ps(out + i + 8, _mm256_fmadd_ps(in1, vgain, out1));
    }
    for (; i + 8 <= grain; i += 8) {
        const __m256 vin = _mm256_loadu_ps(in + i);
        const __m256 vout = _mm256_loadu_ps(out + i);
        _mm256_storeu_ps(out + i, _mm256_fmadd_ps(vin, vgain, vout));
    }
    if (i < grain) {
        const __m128 sgain = _mm_set_ss(gain);
        for (; i < grain; ++i) {
            out[i] = _mm_cvtss_f32(_mm_fmadd_ss(_mm_set_ss(in[i]), sgain, _mm_set_ss(out[i])));
        }
    }
}

[[gnu::target("avx2,fma")]]
static void MixAccumulateRampAvx2Fma(float* out, const float* in, const float* initialLanes, float step8, std::uint32_t grain) {
    __m256 vlevel = _mm256_loadu_ps(initialLanes);
    const __m256 vstep8 = _mm256_set1_ps(step8);
    std::uint32_t i = 0;
    for (; i + 8 <= grain; i += 8) {
        const __m256 vin = _mm256_loadu_ps(in + i);
        const __m256 vout = _mm256_loadu_ps(out + i);
        _mm256_storeu_ps(out + i, _mm256_fmadd_ps(vin, vlevel, vout));
        vlevel = _mm256_add_ps(vlevel, vstep8);
    }
    if (i < grain) {
        alignas(32) float rem[8];
        _mm256_store_ps(rem, vlevel);
        for (std::uint32_t lane = 0; i < grain; ++i, ++lane) {
            out[i] = _mm_cvtss_f32(_mm_fmadd_ss(_mm_set_ss(in[i]), _mm_set_ss(rem[lane]), _mm_set_ss(out[i])));
        }
    }
}

[[gnu::target("avx2")]]
static float DetectPeakAvx2(const float* samples, std::uint32_t count) {
    const __m256 signMask = _mm256_set1_ps(-0.0f);
    __m256 vmax = _mm256_setzero_ps();
    std::uint32_t i = 0;
    for (; i + 8 <= count; i += 8) {
        const __m256 v = _mm256_andnot_ps(signMask, _mm256_loadu_ps(samples + i));
        vmax = _mm256_max_ps(v, vmax);
    }
    const __m128 hi = _mm256_extractf128_ps(vmax, 1);
    const __m128 lo = _mm256_castps256_ps128(vmax);
    __m128 m = _mm_max_ps(hi, lo);
    m = _mm_max_ps(_mm_movehl_ps(m, m), m);
    m = _mm_max_ss(_mm_shuffle_ps(m, m, 1), m);
    float value = _mm_cvtss_f32(m);
    for (; i < count; ++i) value = std::max(value, std::abs(samples[i]));
    return value;
}

[[gnu::target("avx2")]]
static void ScaleSamplesAvx2(float* samples, float scale, std::uint32_t count) {
    const __m256 vscale = _mm256_set1_ps(scale);
    std::uint32_t i = 0;
    for (; i + 8 <= count; i += 8) {
        _mm256_storeu_ps(samples + i, _mm256_mul_ps(_mm256_loadu_ps(samples + i), vscale));
    }
    for (; i < count; ++i) samples[i] *= scale;
}

[[gnu::target("avx2")]]
static void ScaleSamplesByTableAvx2(float* samples, const float* gains, std::uint32_t count) {
    std::uint32_t i = 0;
    for (; i + 8 <= count; i += 8) {
        _mm256_storeu_ps(samples + i, _mm256_mul_ps(_mm256_loadu_ps(samples + i), _mm256_loadu_ps(gains + i)));
    }
    for (; i < count; ++i) samples[i] *= gains[i];
}

[[gnu::target("avx2")]]
static std::size_t WriteOutputI16Avx2(std::int16_t* pcm, const float* mix, std::size_t count) {
    const __m256 vscale = _mm256_set1_ps(32767.0f);
    const __m256 vmin = _mm256_set1_ps(-32767.0f);
    const __m256 vmax = _mm256_set1_ps(32767.0f);
    std::size_t i = 0;
    for (; i + 16 <= count; i += 16) {
        const __m256 s0 = _mm256_mul_ps(_mm256_loadu_ps(mix + i), vscale);
        const __m256 s1 = _mm256_mul_ps(_mm256_loadu_ps(mix + i + 8), vscale);
        const __m256 o0 = _mm256_cmp_ps(s0, s0, _CMP_ORD_Q);
        const __m256 o1 = _mm256_cmp_ps(s1, s1, _CMP_ORD_Q);
        const __m256 c0 = _mm256_and_ps(_mm256_min_ps(_mm256_max_ps(s0, vmin), vmax), o0);
        const __m256 c1 = _mm256_and_ps(_mm256_min_ps(_mm256_max_ps(s1, vmin), vmax), o1);
        const __m256i i0 = _mm256_cvttps_epi32(c0);
        const __m256i i1 = _mm256_cvttps_epi32(c1);
        const __m256i packed = _mm256_permute4x64_epi64(_mm256_packs_epi32(i0, i1), 0xD8);
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(pcm + i), packed);
    }
    return i;
}
#endif

static void MixPort(Ngs2Voice& voice, const Ngs2Voice& source, const Ngs2Port& port, std::uint32_t sourceBuffer,
                    const float* gains, std::uint32_t outputs, std::vector<float>& destSamples, std::uint32_t grain) {
    const auto& sourceSamples = source.Samples(sourceBuffer);
    const auto sourceChannels = source.channels;
    if (sourceSamples.size() != static_cast<std::size_t>(grain) * sourceChannels ||
        destSamples.size() != static_cast<std::size_t>(grain) * voice.InputChannels()) {
        throw std::runtime_error("NGS2: channel layout changes during input rendering are not implemented");
    }
    const bool hadMixed = HasMatchingGainHistory(port, sourceChannels, outputs);
    const float* prevGains = hadMixed ? port.mixedGains.data() : nullptr;
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
    const bool avx2Fma = RenderCpuHasAvx2Fma();
#endif
    std::size_t entry = 0;
    for (std::uint32_t dst = 0; dst < outputs; ++dst) {
        float* out = destSamples.data() + static_cast<std::size_t>(dst) * grain;
        for (std::uint32_t src = 0; src < sourceChannels; ++src, ++entry) {
            const float now = gains[entry];
            const float before = hadMixed ? prevGains[entry] : now;
            if (before == now && now == 0.0f) continue;
            const float* in = sourceSamples.data() + static_cast<std::size_t>(src) * grain;
            if (before == now) {
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
                if (avx2Fma) {
                    MixAccumulateConstantAvx2Fma(out, in, now, grain);
                    continue;
                }
#endif
                for (std::uint32_t i = 0; i < grain; ++i) out[i] = std::fma(in[i], now, out[i]);
            } else {
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
                if (avx2Fma) {
                    const float step = (now - before) / static_cast<float>(grain);
                    alignas(32) float lanes[8];
                    for (std::size_t lane = 0; lane < 8; ++lane) lanes[lane] = before + static_cast<float>(lane) * step;
                    MixAccumulateRampAvx2Fma(out, in, lanes, 8.0f * step, grain);
                    continue;
                }
#endif
                ForEachGainFrame(before, now, grain, [&](std::uint32_t i, float level) {
                    out[i] = std::fma(in[i], level, out[i]);
                });
            }
        }
    }
}

static void MixInputs(Ngs2Voice& voice, const Ngs2RenderGraph& graph, std::uint32_t grain, std::uint32_t systemRate) {
    auto& key = voice.compressor.keySamples;
    const bool useKey = !PS4_LIBRARY && voice.rack->rackId == SCE_NGS2_RACK_ID_SUBMIXER &&
        voice.rack->maxInputs >= 2 && (voice.compressor.param.flags & 0x9u) == 0x8u;
    if (useKey) {
        key.resize(voice.samples.size());
        std::fill(key.begin(), key.end(), 0.0f);
    } else {
        key.clear();
    }
    const auto voiceIndex = voice.renderIndex;
    const auto edgeBegin = graph.incomingOffsets[voiceIndex];
    const auto edgeEnd = graph.incomingOffsets[voiceIndex + 1];
    std::array<float, NGS2_MAX_CHANNELS * NGS2_MAX_CHANNELS> stackGains;
    std::vector<float> heapGains;
    const auto mix = [&](const Ngs2IncomingEdge& edge, bool audible) {
        auto* source = graph.voices[edge.sourceIndex];
        auto& port = source->ports[edge.portIndex];
        const auto destInput = port.destInput;
        const std::uint32_t outputs = PortOutputs(voice, *source, port);
        const std::size_t entryCount = static_cast<std::size_t>(outputs) * source->channels;
        float* gainsData = stackGains.data();
        if (entryCount > stackGains.size()) {
            heapGains.resize(entryCount);
            gainsData = heapGains.data();
        }
        FillPortGains(voice, *source, port, outputs, gainsData);
        const bool secondaryInput = destInput != 0 && voice.rack->rackId == SCE_NGS2_RACK_ID_SUBMIXER;
        if (audible && (!secondaryInput || (useKey && destInput == 1))) {
            const auto sourceBuffer = source->rack->customPortBuffers.empty() ? 0u : source->rack->customPortBuffers[edge.portIndex];
            auto& samples = secondaryInput ? key : voice.Samples(destInput);
            MixPort(voice, *source, port, sourceBuffer, gainsData, outputs, samples, grain);
            if (!secondaryInput) voice.hasSamples = true;
        }
        port.mixedGains.resize(entryCount);
        if (entryCount != 0) std::memcpy(port.mixedGains.data(), gainsData, entryCount * sizeof(float));
        port.mixedOutputs = outputs;
        port.mixedSources = source->channels;
        port.mixed = true;
    };
    const Ngs2IncomingEdge* deferred = nullptr;
    for (std::uint32_t e = edgeBegin; e < edgeEnd; ++e) {
        const auto& edge = graph.incomingEdges[e];
        auto* source = graph.voices[edge.sourceIndex];
        auto& port = source->ports[edge.portIndex];
        if (port.dest != &voice) continue;
        if (!PortMixesAudio(voice, *source, port)) {
            if (source->channels != 0) {
                port.mixedOutputs = PortOutputs(voice, *source, port);
                port.mixedSources = source->channels;
                const auto entryCount = static_cast<std::size_t>(port.mixedOutputs) * source->channels;
                port.mixedGains.resize(entryCount);
                std::fill(port.mixedGains.begin(), port.mixedGains.end(), 0.0f);
                port.mixed = true;
            }
            continue;
        }
        const auto destInput = port.destInput;
        RenderVoice(*source, graph, grain, systemRate);
        if (port.dest != &voice || port.destInput != destInput) {
            throw std::runtime_error("NGS2: patch changes during source rendering are not implemented");
        }
        if (source->channels == 0) continue;
        const bool audible = source->hasSamples && !source->KilledForRender();
        if (!PS4_LIBRARY && audible && e == edgeBegin && edgeEnd - edgeBegin == 2) {
            const auto& next = graph.incomingEdges[e + 1];
            const auto* peer = graph.voices[next.sourceIndex];
            if (peer != source && peer->rack == source->rack && peer->ports[next.portIndex].destInput == destInput) {
                deferred = &edge;
                continue;
            }
        }
        mix(edge, audible);
    }
    if (deferred != nullptr) mix(*deferred, true);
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
    if (!compressor.cachedCoefficients || compressor.cachedSampleRate != sampleRate ||
        compressor.cachedAttackTime != param.attack_time || compressor.cachedReleaseTime != param.release_time) {
        compressor.cachedAttack = CompressorCoefficient(param.attack_time, sampleRate);
        compressor.cachedRelease = CompressorCoefficient(param.release_time, sampleRate);
        compressor.cachedAttackTime = param.attack_time;
        compressor.cachedReleaseTime = param.release_time;
        compressor.cachedSampleRate = sampleRate;
        compressor.cachedCoefficients = true;
    }
    const float attack = compressor.cachedAttack;
    const float release = compressor.cachedRelease;
    const bool knee = CompressorKnee(param.knee);
    const float kneeStart = knee ? param.threshold * (1.0f - param.knee * 0.5f) : param.threshold;
    const float kneeWidth = param.threshold - kneeStart;
    const bool rms = (param.flags & 2u) != 0;
    const bool linked = PS4_LIBRARY || (param.flags & 0x20u) == 0;
    const bool lfeApart = (param.flags & (PS4_LIBRARY ? 0x8u : 0x10u)) != 0;
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
    const bool avx2 = RenderCpuHasAvx2();
#endif
    std::array<float, NGS2_MAX_CHANNELS> level{};
    alignas(32) float gainCurve[32];
    for (std::uint32_t start = 0; start < grain; start += 32) {
        const auto count = std::min<std::uint32_t>(32, grain - start);
        for (std::uint32_t channel = 0; channel < channels; channel++) {
            const float* samples = detector.data() + static_cast<std::size_t>(channel) * grain + start;
            float value = 0.0f;
            if (rms) {
                for (std::uint32_t i = 0; i < count; i++) value += samples[i] * samples[i];
                value = std::sqrt(value / static_cast<float>(count));
            } else {
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
                if (avx2 && count >= 8) value = DetectPeakAvx2(samples, count);
                else
#endif
                for (std::uint32_t i = 0; i < count; i++) value = std::max(value, std::abs(samples[i]));
            }
            level[channel] = value;
        }
        if (linked) {
            float loudest = 0.0f;
            for (std::uint32_t channel = 0; channel < channels; channel++) {
                if (!lfeApart || channel != 3) loudest = std::max(loudest, level[channel]);
            }
            for (std::uint32_t channel = 0; channel < channels; channel++) {
                if (!lfeApart || channel != 3) level[channel] = loudest;
            }
        }
        bool hasCurve = false;
        float curveLevel = 0.0f;
        float curveStartGain = 0.0f;
        float curveEndGain = 0.0f;
        for (std::uint32_t channel = 0; channel < channels; channel++) {
            const float x = level[channel];
            float& gain = compressor.gain[channel];
            float* samples = voice.samples.data() + static_cast<std::size_t>(channel) * grain + start;
            if (hasCurve && x == curveLevel && gain == curveStartGain) {
                gain = curveEndGain;
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
                if (avx2 && count >= 8) ScaleSamplesByTableAvx2(samples, gainCurve, count);
                else
#endif
                for (std::uint32_t i = 0; i < count; i++) samples[i] *= gainCurve[i];
                continue;
            }
            float target = 1.0f;
            if (x > kneeStart && x - kneeStart <= kneeWidth) {
                const float d = x - kneeStart;
                target = (kneeStart + d * (1.0f + 0.5f * (d / kneeWidth) * (param.ratio - 1.0f))) / x;
            } else if (x > kneeStart) {
                target = mastering ? param.threshold / x : (param.threshold + (x - param.threshold) * param.ratio) / x;
            }
            const float coefficient = gain <= target ? release : attack;
            const float offset = (1.0f - coefficient) * target;
            const float next = coefficient * gain + offset;
            if (next == gain) {
                const float scale = gain * param.level;
                if (scale != 1.0f) {
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
                    if (avx2 && count >= 8) ScaleSamplesAvx2(samples, scale, count);
                    else
#endif
                    for (std::uint32_t i = 0; i < count; i++) samples[i] *= scale;
                }
                if (std::abs(target - gain) <= 0.01f) gain = target;
                continue;
            }
            const float startGain = gain;
            float g = gain;
            for (std::uint32_t i = 0; i < count; i++) {
                g = coefficient * g + offset;
                gainCurve[i] = g * param.level;
            }
            gain = g;
            if (std::abs(target - gain) <= 0.01f && (mastering || coefficient * gain + offset == gain)) gain = target;
            hasCurve = true;
            curveLevel = x;
            curveStartGain = startGain;
            curveEndGain = gain;
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
            if (avx2 && count >= 8) ScaleSamplesByTableAvx2(samples, gainCurve, count);
            else
#endif
            for (std::uint32_t i = 0; i < count; i++) samples[i] *= gainCurve[i];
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
        const float* channelSamples = voice.samples.data() + static_cast<std::size_t>(channel) * grain;
        float value = 0.0f;
        if (voice.peakMeterMode == 1) {
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
            if (RenderCpuHasAvx2() && grain >= 8) value = DetectPeakAvx2(channelSamples, grain);
            else
#endif
            for (std::uint32_t i = 0; i < grain; i++) value = std::max(value, std::abs(channelSamples[i]));
        } else {
            for (std::uint32_t i = 0; i < grain; i++) {
                const float sample = channelSamples[i];
                value += sample * sample;
            }
        }
        voice.peakMeterHistory[channel][voice.peakMeterCursor] = value;
    }
    voice.peakMeterCount = std::min<std::uint32_t>(voice.peakMeterCount + 1, blocks);
    std::uint32_t frames = 0;
    if (voice.peakMeterMode == 2) {
        voice.peakMeterFrames.resize(blocks);
        voice.peakMeterFrames[voice.peakMeterCursor] = grain;
        for (std::uint32_t block = 0; block < voice.peakMeterCount; block++) frames += voice.peakMeterFrames[block];
    }
    voice.peakMeterCursor = (voice.peakMeterCursor + 1) % blocks;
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
            channelPeak = std::sqrt(channelPeak / static_cast<float>(frames));
        }
        if (customMastering) voice.masteringChannelPeaks[channel] = channelPeak;
        height = std::max(height, channelPeak);
    }
    voice.peakHeight = height;
}

static void RenderVoice(Ngs2Voice& voice, const Ngs2RenderGraph& graph, std::uint32_t grain, std::uint32_t systemRate) {
    if (voice.rendered) return;
    if (voice.rendering) throw std::invalid_argument("NGS2: the voice patches form a cycle");
    voice.rendering = true;
    struct RenderingScope {
        bool& active;
        ~RenderingScope() { active = false; }
    } renderingScope{voice.rendering};
    const auto rackId = voice.rack->rackId;
    const bool isSampler = rackId == SCE_NGS2_RACK_ID_SAMPLER || rackId == SCE_NGS2_RACK_ID_CUSTOM_SAMPLER;
    const bool transitionOrPaused = voice.state == Ngs2PlayState::Paused ||
        voice.outputTransition == Ngs2VoiceTransition::Stop || voice.outputTransition == Ngs2VoiceTransition::Kill;
    const bool pitchShiftActive = transitionOrPaused &&
        (isSampler || voice.IsMixer() || (!voice.customPitchShift.empty() && Ngs2HasPitchShift(voice)));
    const bool frozenSampler = isSampler && voice.state == Ngs2PlayState::Paused && voice.pausedAfterDecode;
    const bool active = (voice.state == Ngs2PlayState::Playing || pitchShiftActive) && voice.channels != 0;
    const bool directSamplerRender = active && isSampler && !frozenSampler &&
        voice.outputTransition != Ngs2VoiceTransition::Kill && voice.InputChannels() == voice.channels;
    const auto inputSamples = static_cast<std::size_t>(grain) * voice.InputChannels();
    voice.samples.resize(inputSamples);
    if (!directSamplerRender) std::fill(voice.samples.begin(), voice.samples.end(), 0.0f);
    for (auto& buffer : voice.customBuffers) {
        buffer.resize(inputSamples);
        std::fill(buffer.begin(), buffer.end(), 0.0f);
    }
    voice.hasSamples = false;
    if (active) {
        if (isSampler) {
            if (voice.IsMultiBufferSampler() && (voice.outputTransition != Ngs2VoiceTransition::None || voice.state == Ngs2PlayState::Paused ||
                (voice.stateFlags & SCE_NGS2_VOICE_STATE_FLAG_PAUSED) != 0)) {
                throw std::runtime_error("NGS2: multi-buffer custom sampler transitions are not verified");
            }
            if (frozenSampler) RunFiltersOverSilence(voice, grain);
            else if (voice.outputTransition != Ngs2VoiceTransition::Kill) RenderSampler(voice, grain, systemRate);
        } else {
            MixInputs(voice, graph, grain, systemRate);
            if (voice.masteringLfe.enabled) Ngs2ApplyMasteringLfe(voice, grain, systemRate);
            if (rackId == SCE_NGS2_RACK_ID_SUBMIXER || (!PS4_LIBRARY && rackId == SCE_NGS2_RACK_ID_MASTERING)) {
                ProcessCompressor(voice, grain, systemRate);
            }
        }
        if (rackId == SCE_NGS2_RACK_ID_REVERB && voice.reverb) voice.hasSamples = Ngs2ProcessReverb(voice, grain, systemRate);
        if (voice.userFxHandler != nullptr) Ngs2ProcessLegacyUserFx(voice, grain, systemRate);
        if (!voice.userFx.empty() || !voice.customUserFx.empty()) Ngs2ProcessUserFx(voice, grain, systemRate);
        if (voice.outputTransition != Ngs2VoiceTransition::None || voice.state == Ngs2PlayState::Paused ||
            (voice.stateFlags & SCE_NGS2_VOICE_STATE_FLAG_PAUSED) != 0) {
            Ngs2ApplyVoiceGain(voice, grain);
        }
        if (rackId != SCE_NGS2_RACK_ID_CUSTOM_MASTERING) {
            if (voice.peakMeterMode != 0) Ngs2UpdatePeakMeter(voice, grain);
            else voice.peakHeight = 0.0f;
        }
    }
    const auto outputSamples = static_cast<std::size_t>(grain) * voice.channels;
    if (voice.samples.size() != outputSamples) {
        voice.samples.resize(outputSamples);
        std::fill(voice.samples.begin(), voice.samples.end(), 0.0f);
    }
    voice.rendered = true;
}

static void APS5_VABI RunRenderJob(void* context, std::uint32_t index) {
    auto& job = static_cast<Ngs2RenderJob*>(context)[index];
    const bool previous = Ngs2SetJobWorker(true);
    struct WorkerScope {
        bool previous;
        ~WorkerScope() { Ngs2SetJobWorker(previous); }
    } workerScope{previous};
    try { RenderVoice(*job.voice, *job.graph, job.grain, job.sampleRate); }
    catch (...) {
        job.error = std::current_exception();
        std::fill(job.voice->samples.begin(), job.voice->samples.end(), 0.0f);
        job.voice->hasSamples = false;
        job.voice->rendered = true;
    }
}

static bool ScheduledVoice(const Ngs2Voice& voice) {
    if (voice.channels == 0) return false;
    if (voice.state == Ngs2PlayState::Playing) return true;
    const bool transitionOrPaused = voice.state == Ngs2PlayState::Paused ||
        voice.outputTransition == Ngs2VoiceTransition::Stop || voice.outputTransition == Ngs2VoiceTransition::Kill;
    return transitionOrPaused && (voice.IsSampler() || voice.IsMixer() || (!voice.customPitchShift.empty() && Ngs2HasPitchShift(voice)));
}

static void BuildRenderGraph(const Ngs2System& system, Ngs2RenderGraph& graph) {
    graph.topologyGeneration = 0;
    graph.voices.clear();
    graph.rackIndices.clear();
    for (std::size_t rackIndex = 0; rackIndex < system.racks.size(); ++rackIndex) {
        auto* rack = system.racks[rackIndex];
        for (auto& voice : rack->voices) {
            voice.renderIndex = static_cast<std::uint32_t>(graph.voices.size());
            graph.voices.push_back(&voice);
            graph.rackIndices.push_back(rackIndex);
        }
    }
    const std::size_t voiceCount = graph.voices.size();
    graph.incomingOffsets.assign(voiceCount + 1, 0);
    for (std::size_t sourceIndex = 0; sourceIndex < voiceCount; ++sourceIndex) {
        const auto* source = graph.voices[sourceIndex];
        for (const auto& port : source->ports) {
            const auto* dest = port.dest;
            if (dest == nullptr || dest->rack == nullptr || dest->rack->system != &system) continue;
            const auto destIndex = dest->renderIndex;
            if (destIndex < voiceCount && graph.voices[destIndex] == dest) ++graph.incomingOffsets[destIndex + 1];
        }
    }
    for (std::size_t i = 0; i < voiceCount; ++i) graph.incomingOffsets[i + 1] += graph.incomingOffsets[i];
    graph.incomingEdges.resize(graph.incomingOffsets[voiceCount]);
    graph.incomingCursor.resize(voiceCount);
    if (voiceCount != 0) std::memcpy(graph.incomingCursor.data(), graph.incomingOffsets.data(), voiceCount * sizeof(std::uint32_t));
    for (std::size_t sourceIndex = 0; sourceIndex < voiceCount; ++sourceIndex) {
        const auto* source = graph.voices[sourceIndex];
        for (std::size_t p = 0; p < source->ports.size(); ++p) {
            const auto* dest = source->ports[p].dest;
            if (dest == nullptr || dest->rack == nullptr || dest->rack->system != &system) continue;
            const auto destIndex = dest->renderIndex;
            if (destIndex < voiceCount && graph.voices[destIndex] == dest) {
                graph.incomingEdges[graph.incomingCursor[destIndex]++] = {
                    static_cast<std::uint32_t>(sourceIndex),
                    static_cast<std::uint32_t>(p),
                };
            }
        }
    }
    graph.topologyGeneration = system.topologyGeneration;
}

static void RenderScheduled(Ngs2System& system, Ngs2RenderScratch& scratch, std::uint32_t grain) {
    auto& manager = system.jobManagers[0];
    const auto& option = manager.option;
    if (option.submit_handler == nullptr || option.flush_handler == nullptr || option.join_handler == nullptr) {
        throw std::invalid_argument("NGS2: an active render job manager requires submit, flush and join handlers");
    }
    const auto& graph = scratch.graph;
    const auto& voices = graph.voices;
    auto& depth = scratch.depth;
    auto& visiting = scratch.visiting;
    depth.assign(voices.size(), 0);
    visiting.assign(voices.size(), 0);
    const auto rank = [&](auto&& self, std::size_t i) -> std::uint32_t {
        if (depth[i] != 0) return depth[i];
        if (visiting[i] != 0) throw std::invalid_argument("NGS2: the voice patches form a cycle");
        visiting[i] = 1;
        std::uint32_t value = 1;
        if (!voices[i]->IsSampler()) {
            const auto edgeBegin = graph.incomingOffsets[i];
            const auto edgeEnd = graph.incomingOffsets[i + 1];
            for (std::uint32_t e = edgeBegin; e < edgeEnd; ++e) {
                const auto edge = graph.incomingEdges[e];
                const auto* source = voices[edge.sourceIndex];
                if (!ScheduledVoice(*source)) continue;
                const auto& port = source->ports[edge.portIndex];
                if (port.dest == voices[i] && PortMixesAudio(*voices[i], *source, port)) value = std::max(value, self(self, edge.sourceIndex) + 1);
            }
        }
        visiting[i] = 0;
        return depth[i] = value;
    };
    auto& order = scratch.order;
    order.clear();
    for (std::size_t i = 0; i < voices.size(); ++i) {
        if (ScheduledVoice(*voices[i])) { rank(rank, i); order.push_back(i); }
        else RenderVoice(*voices[i], graph, grain, system.option.sample_rate);
    }
    const auto& rackIndices = graph.rackIndices;
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        if (depth[a] != depth[b]) return depth[a] < depth[b];
        return rackIndices[a] > rackIndices[b];
    });
    auto& jobs = scratch.jobs;
    jobs.clear();
    jobs.reserve(order.size());
    for (auto i : order) jobs.push_back({voices[i], &graph, grain, system.option.sample_rate, {}});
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
    if (customMastering && (PS4_LIBRARY || HasMasteringMap(channels, outputChannels))) return channel == dest ? 1.0f : 0.0f;
    if (channels == outputChannels) return PS4_LIBRARY || HasDefaultMap(channels) ? static_cast<float>(channel == dest) : OddCountLevel(channels, channel, channels, dest);
    if (channels == 1 && !PS4_LIBRARY) return dest == 0 ? 1.0f : 0.0f;
    return Ngs2DefaultLevel(channels, channel, outputChannels, dest);
}

static std::vector<float>& OutputMix(Ngs2RenderScratch& scratch, const Ngs2RenderBufferInfo* bufferInfo, std::uint32_t numBufferInfo,
                                     const Ngs2Voice& voice, std::uint32_t grain) {
    if (voice.outputId >= numBufferInfo) throw std::invalid_argument("NGS2: mastering output " + std::to_string(voice.outputId) + " has no render buffer");
    const auto& output = bufferInfo[voice.outputId];
    const auto sampleBytes = SampleBytes(output.waveform_type);
    if (output.num_channels != voice.channels && !HasMasteringMap(voice.channels, output.num_channels)) throw std::runtime_error("NGS2: mixing " + std::to_string(voice.channels) + " mastering channels into " + std::to_string(output.num_channels) + " is not implemented");
    const auto needed = static_cast<std::size_t>(grain) * output.num_channels;
    if (output.buffer == nullptr || output.buffer_size < needed * sampleBytes) {
        throw std::invalid_argument("NGS2: render buffer " + std::to_string(voice.outputId) + " is missing or too small");
    }
    auto& mix = scratch.mixes[voice.outputId];
    if (!scratch.mixUsed[voice.outputId]) {
        mix.resize(needed);
        std::fill(mix.begin(), mix.end(), 0.0f);
        scratch.mixUsed[voice.outputId] = 1;
    }
    return mix;
}

static void WriteOutput(const Ngs2RenderBufferInfo& output, const std::vector<float>& mix) {
    if (output.waveform_type == SCE_NGS2_WAVEFORM_TYPE_PCM_F32L) {
        std::memcpy(output.buffer, mix.data(), mix.size() * sizeof(float));
        return;
    }
    auto* pcm = static_cast<std::int16_t*>(output.buffer);
    const float* mixData = mix.data();
    const std::size_t count = mix.size();
    std::size_t i = 0;
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
    if (count >= 16 && RenderCpuHasAvx2()) i = WriteOutputI16Avx2(pcm, mixData, count);
#endif
    for (; i < count; i++) {
        const float scaled = mixData[i] * 32767.0f;
        pcm[i] = std::isnan(scaled) ? 0 : static_cast<std::int16_t>(std::clamp(scaled, -32767.0f, 32767.0f));
    }
}

static OutputByteList OutputBytes(const Ngs2System& system, const Ngs2RenderBufferInfo* bufferInfo, std::uint32_t numBufferInfo) {
    const auto grain = system.option.num_grain_samples;
    OutputByteList outputBytes(numBufferInfo);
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
    ScratchLease lease(system);
    auto& scratch = lease.Get();
    auto& graph = scratch.graph;
    for (auto* rack : system.racks) {
        const bool isCustomMastering = rack->rackId == SCE_NGS2_RACK_ID_CUSTOM_MASTERING;
        const bool isSamplerRack = rack->rackId == SCE_NGS2_RACK_ID_SAMPLER || rack->rackId == SCE_NGS2_RACK_ID_CUSTOM_SAMPLER;
        for (auto& voice : rack->voices) {
            if (!voice.pendingControls.empty()) voice.ApplyPendingControls();
            else {
                voice.pendingPlay = false;
                voice.KillForRender(false);
            }
            voice.decodePendingAtGrain = Ngs2DecodePending(voice);
            if (!PS4_LIBRARY && isSamplerRack && voice.waveformType == SCE_NGS2_WAVEFORM_TYPE_PCM_I16L) {
                const bool frozen = voice.state == Ngs2PlayState::Paused && voice.pausedAfterDecode;
                const bool mayStart = ScheduledVoice(voice) && !frozen && voice.outputTransition != Ngs2VoiceTransition::Kill;
                voice.pcmCursorPossible = !voice.blocks.empty() && (voice.blocks.front().started || mayStart);
            }
            voice.rendered = false;
            Ngs2PublishSamplerState(voice);
            if (isCustomMastering) voice.publishedMasteringChannelPeaks = voice.masteringChannelPeaks;
        }
    }
    if (graph.topologyGeneration != system.topologyGeneration) BuildRenderGraph(system, graph);
    const auto& voices = graph.voices;
    {
        struct ProcessingScope {
            Ngs2System& system;
            bool previous;
            explicit ProcessingScope(Ngs2System& value) : system(value), previous(value.processingVoices) { system.processingVoices = true; }
            ~ProcessingScope() { system.processingVoices = previous; }
        } processing(system);
        if (system.jobManagers[0].handle != 0) RenderScheduled(system, scratch, grain);
        if (scratch.mixes.size() < numBufferInfo) scratch.mixes.resize(numBufferInfo);
        scratch.mixUsed.assign(numBufferInfo, 0);
        for (auto* voice : voices) {
            RenderVoice(*voice, graph, grain, system.option.sample_rate);
            if ((voice->rack->rackId != SCE_NGS2_RACK_ID_MASTERING && voice->rack->rackId != SCE_NGS2_RACK_ID_CUSTOM_MASTERING) || !voice->hasSamples || voice->KilledForRender() || Ngs2MasteringOutputUnbound(*voice, numBufferInfo)) continue;
            auto& mix = OutputMix(scratch, bufferInfo, numBufferInfo, *voice, grain);
            float* mixData = mix.data();
            const std::uint32_t outputChannels = bufferInfo[voice->outputId].num_channels;
            const auto gain = voice->masteringGain.value_or(Ngs2MasteringGain{});
            if (!PS4_LIBRARY && voice->rack->rackId == SCE_NGS2_RACK_ID_MASTERING) {
                const auto previous = voice->renderedMasteringGain.value_or(gain);
                scratch.mapped.resize(grain);
                float* mapped = scratch.mapped.data();
                const auto mappedChannels = std::min(voice->channels, outputChannels);
                for (std::uint32_t dest = 0; dest < mappedChannels; dest++) {
                    std::fill(mapped, mapped + grain, 0.0f);
                    for (std::uint32_t channel = 0; channel < voice->channels; channel++) {
                        const float map = MasteringOutputLevel(voice->channels, channel, outputChannels, dest, false);
                        if (map == 0.0f) continue;
                        const float* src = voice->samples.data() + static_cast<std::size_t>(channel) * grain;
                        for (std::uint32_t i = 0; i < grain; i++) mapped[i] += src[i] * map;
                    }
                    const bool lfe = dest == 3;
                    const float before = lfe ? previous.lfe : previous.fbw;
                    const float now = lfe ? gain.lfe : gain.fbw;
                    if (before == now) {
                        for (std::uint32_t i = 0; i < grain; i++) mixData[static_cast<std::size_t>(i) * outputChannels + dest] += mapped[i] * now;
                    } else {
                        ForEachGainFrame(before, now, grain, [&](std::uint32_t i, float level) {
                            mixData[static_cast<std::size_t>(i) * outputChannels + dest] += mapped[i] * level;
                        });
                    }
                }
                continue;
            }
            for (std::uint32_t channel = 0; channel < voice->channels; channel++) {
                const bool lfe = channel == 3 && (voice->channels == 6 || voice->channels == 8);
                const float level = lfe ? gain.lfe : gain.fbw;
                const float* src = voice->samples.data() + static_cast<std::size_t>(channel) * grain;
                for (std::uint32_t dest = 0; dest < outputChannels; dest++) {
                    const float map = MasteringOutputLevel(voice->channels, channel, outputChannels, dest, voice->rack->rackId == SCE_NGS2_RACK_ID_CUSTOM_MASTERING);
                    if (map == 0.0f) continue;
                    for (std::uint32_t i = 0; i < grain; i++) mixData[static_cast<std::size_t>(i) * outputChannels + dest] += src[i] * level * map;
                }
            }
        }
        for (std::uint32_t i = 0; i < numBufferInfo; i++) {
            if (scratch.mixUsed[i]) WriteOutput(bufferInfo[i], scratch.mixes[i]);
            else if (outputBytes[i] != 0) std::memset(bufferInfo[i].buffer, 0, outputBytes[i]);
        }
    }
    if (!PS4_LIBRARY) {
        for (auto* rack : system.racks) {
            if (rack->rackId != SCE_NGS2_RACK_ID_MASTERING) continue;
            for (auto& voice : rack->voices) voice.renderedMasteringGain = voice.masteringGain;
        }
    }
    const auto rackCount = system.racks.size();
    for (std::size_t rackIndex = 0; rackIndex < rackCount; ++rackIndex) {
        auto* rack = system.racks[rackIndex];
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
        auto& events = scratch.events;
        events.clear();
        for (auto& voice : rack->voices) {
            voice.dispatchBlockCallbacks.swap(voice.pendingBlockCallbacks);
            for (const auto& event : voice.dispatchBlockCallbacks) events.emplace_back(&voice, event);
        }
        if (events.empty()) continue;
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
