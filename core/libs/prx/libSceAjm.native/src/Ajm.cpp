#include "prx/libSceAjm.native/include/Api.hpp"
#include <cstdint>
#include <cstddef>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "libatrac9.h"
#include <opus.h>
#include <opus_multistream.h>
extern "C" {
#include "atrac9_dec.h"
#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
#include <libavutil/error.h>
#include <libavutil/log.h>
#include <libavutil/mem.h>
#include <libswresample/swresample.h>
}
#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>
#include <span>

// The batch buffer and its job records are private to this library: the guest only reserves the
// memory and reads the "used bytes" field of AjmBatchInfo. Sideband results written back to guest
// memory follow the SDK layouts.
namespace {

constexpr int SCE_AJM_ERROR_INVALID_CONTEXT = static_cast<int>(0x80930002);
constexpr int SCE_AJM_ERROR_INVALID_INSTANCE = static_cast<int>(0x80930003);
constexpr int SCE_AJM_ERROR_INVALID_BATCH = static_cast<int>(0x80930004);
constexpr int SCE_AJM_ERROR_INVALID_PARAMETER = static_cast<int>(0x80930005);
constexpr int SCE_AJM_ERROR_OUT_OF_RESOURCES = static_cast<int>(0x80930007);
constexpr int SCE_AJM_ERROR_CODEC_ALREADY_REGISTERED = static_cast<int>(0x80930009);
constexpr int SCE_AJM_ERROR_CODEC_NOT_REGISTERED = static_cast<int>(0x8093000A);
constexpr int SCE_AJM_ERROR_BUSY = static_cast<int>(0x8093000D);
constexpr int SCE_AJM_ERROR_INVALID_FLAGS = static_cast<int>(0x8093000C);
constexpr int SCE_AJM_ERROR_INVALID_PRIORITY = static_cast<int>(0x8093000E);
constexpr int SCE_AJM_ERROR_MALFORMED_BATCH = static_cast<int>(0x80930011);
constexpr int SCE_AJM_ERROR_JOB_CREATION = static_cast<int>(0x80930012);
constexpr int SCE_AJM_ERROR_INVALID_ADDRESS = static_cast<int>(0x80930016);

constexpr std::int32_t AJM_RESULT_NOT_INITIALIZED = 0x00000001;
constexpr std::int32_t AJM_RESULT_INVALID_DATA = 0x00000002;
constexpr std::int32_t AJM_RESULT_INVALID_PARAMETER = 0x00000004;
constexpr std::int32_t AJM_RESULT_PARTIAL_INPUT = 0x00000008;
constexpr std::int32_t AJM_RESULT_NOT_ENOUGH_ROOM = 0x00000010;
constexpr std::int32_t AJM_RESULT_CODEC_ERROR = 0x40000000;
constexpr std::int32_t AJM_RESULT_FATAL = static_cast<std::int32_t>(0x80000000u);

constexpr std::uint32_t CODEC_MP3 = 0;
constexpr std::uint32_t CODEC_AT9 = 1;
constexpr std::uint32_t CODEC_M4AAC = 2;
constexpr std::uint32_t CODEC_SRC = 19;
constexpr std::uint32_t CODEC_PCM = 23;
constexpr std::uint32_t CODEC_OPUS = 24;
constexpr std::uint32_t REGISTERABLE_CODECS = 0x1C0701F;
constexpr std::uint32_t SYSTEM_CODECS = (1u << CODEC_SRC) | (1u << AJM_CODEC_AC3_ENCODER) | (1u << AJM_CODEC_DTS_ENCODER);

constexpr std::uint32_t M4AAC_CONFIG_ADTS = 1;
constexpr std::uint32_t M4AAC_CONFIG_RAW = 2;
constexpr std::uint64_t M4AAC_ENABLE_SBR_DECODE = 1ull << 32;
constexpr std::uint64_t M4AAC_ENABLE_NONDELAY_OUTPUT = 1ull << 33;
constexpr std::uint64_t M4AAC_SURROUND_INTERLEAVE_ORDERS = 3ull << 34;
constexpr std::uint32_t M4AAC_DELAY_FRAMES = 2;

constexpr std::uint64_t INSTANCE_RESERVED_FLAGS = 0xF0000000FFFFC000ull;
constexpr std::uint64_t INSTANCE_AT9_PARSE_RIFF_HEADER = 0x100000000ull;

// APS5_TRACE_AJM=1 logs every job the title submits and what the library writes back.
bool TraceEnabled() {
    static const bool enabled = std::getenv("APS5_TRACE_AJM") != nullptr;
    return enabled;
}

#define AJM_TRACE(...) \
    do { \
        if (TraceEnabled()) { \
            const int traceErrno = errno; \
            std::fprintf(stderr, __VA_ARGS__); \
            errno = traceErrno; \
        } \
    } while (0)

constexpr std::uint64_t RUN_GET_CODEC_INFO = 1ull << 11;
constexpr std::uint64_t RUN_MULTIPLE_FRAMES = 1ull << 12;
constexpr std::uint64_t CONTROL_RESET = 1ull << 13;
constexpr std::uint64_t CONTROL_INITIALIZE = 1ull << 14;
constexpr std::uint64_t CONTROL_RESAMPLE = 1ull << 15;
constexpr std::uint64_t SIDEBAND_GAPLESS_DECODE = 1ull << 45;
constexpr std::uint64_t SIDEBAND_FORMAT = 1ull << 46;
constexpr std::uint64_t SIDEBAND_STREAM = 1ull << 47;

struct SidebandResult {
    std::int32_t result;
    std::int32_t internalResult;
};

struct SidebandStream {
    std::int32_t inputConsumed;
    std::int32_t outputWritten;
    std::uint64_t totalDecodedSamples;
};

struct SidebandFormat {
    std::uint32_t numChannels;
    std::uint32_t channelMask;
    std::uint32_t sampleRate;
    std::uint32_t sampleFormat;
    std::uint32_t bitrate;
    std::uint32_t reserved;
};

struct SidebandGaplessDecode {
    std::uint32_t totalSamples;
    std::uint16_t skipSamples;
    std::uint16_t skippedSamples;
};

struct SidebandMultipleFrames {
    std::uint32_t numFrames;
    std::uint32_t reserved;
};

struct SidebandAt9CodecInfo {
    std::uint32_t superframeSize;
    std::uint32_t framesInSuperframe;
    std::uint32_t nextFrameSize;
    std::uint32_t frameSamples;
};

struct SidebandM4aacCodecInfo {
    std::uint32_t heaac;
    std::uint32_t reserved;
};

struct SidebandResampleParameters {
    float ratio;
    std::uint32_t flags;
};

struct SidebandResampleInfo {
    float ratio;
    std::int32_t samples;
    std::uint32_t reserved[8];
};

struct Resampler {
    float ratio = 1.0f;
    float change = 0.0f;
    std::vector<double> frames;
    std::size_t head = 0;
    double position = 1.0;
};

struct Instance {
    std::uint32_t context = 0;
    std::uint32_t codec = 0;
    std::uint64_t flags = 0;
    void* decoder = nullptr;
    atrac9_handle_t* vibrationDecoder = nullptr;
    std::vector<void*> channelDecoders;
    std::vector<std::uint32_t> channelBytes;
    std::vector<std::uint8_t> blockPcm;
    Atrac9CodecInfo info{};
    bool initialized = false;
    std::uint32_t superframeRemaining = 0;
    std::uint32_t frameInSuperframe = 0;
    std::uint64_t totalDecodedSamples = 0;
    std::uint64_t segmentSamples = 0;
    SidebandGaplessDecode gapless{};
    bool gaplessFromHeader = false;
    bool flagsReported = false;
    AVCodecContext* mp3 = nullptr;
    std::uint32_t mp3Channels = 0;
    std::uint32_t mp3SampleRate = 0;
    std::uint32_t mp3Bitrate = 0;
    OpusMSDecoder* opus = nullptr;
    std::uint32_t opusChannels = 0;
    std::uint32_t opusMappingFamily = 0;
    std::uint32_t opusStreams = 0;
    std::uint32_t opusCoupled = 0;
    bool opusLayoutPending = false;
    std::uint32_t opusSampleRate = 0;
    std::vector<std::uint8_t> opusPending;
    std::vector<float> opusSoftClipMemory;
    AVCodecContext* aac = nullptr;
    AVCodecContext* ac3Encoder = nullptr;
    std::uint32_t aacConfig = 0;
    std::uint32_t aacFrequencyIndex = 0;
    std::uint32_t aacChannels = 0;
    std::uint32_t aacSampleRate = 0;
    std::uint32_t aacBitrate = 0;
    std::uint32_t aacFrameSamples = 0;
    std::uint32_t aacDelayFrames = 0;
    bool aacHeaac = false;
    std::uint32_t pcmChannels = 0;
    std::uint32_t pcmSampleRate = 0;
    bool pcmResampled = false;
    SwrContext* srcSwr = nullptr;
    std::uint32_t srcChannels = 0;
    std::uint32_t srcMode = 0;
    std::uint32_t srcInputRate = 0;
    std::uint32_t srcOutputRate = 0;
    Resampler resampler;
    AVPacket* packet = nullptr;
    AVFrame* decoded = nullptr;
    std::vector<std::uint8_t> pcmScratch;
    std::vector<std::uint8_t> bitstreamScratch;
    std::vector<double> resampleScratch;
    std::vector<float> opusDecodeScratch;

    ~Instance() {
        if (decoder) Atrac9ReleaseHandle(decoder);
        atrac9_free(vibrationDecoder);
        for (void* channelDecoder : channelDecoders) Atrac9ReleaseHandle(channelDecoder);
        if (mp3) avcodec_free_context(&mp3);
        if (opus) opus_multistream_decoder_destroy(opus);
        if (aac) avcodec_free_context(&aac);
        if (packet) av_packet_free(&packet);
        if (decoded) av_frame_free(&decoded);
        if (srcSwr) swr_free(&srcSwr);
        avcodec_free_context(&ac3Encoder);
    }
};

std::mutex& g_lock = *new std::mutex();
std::unordered_map<std::uint32_t, std::unique_ptr<Instance>>& g_instances = *new std::unordered_map<std::uint32_t, std::unique_ptr<Instance>>();
std::atomic<std::uint32_t> g_nextContext{1};
std::atomic<std::uint32_t> g_nextInstance{1};
std::map<std::uint32_t, std::uint32_t>& g_registeredCodecs = *new std::map<std::uint32_t, std::uint32_t>();

bool Registerable(std::uint32_t codec) {
    return codec < 32 && ((REGISTERABLE_CODECS >> codec) & 1u);
}

bool SystemCodec(std::uint32_t codec) {
    return codec < 32 && ((SYSTEM_CODECS >> codec) & 1u);
}

bool Registered(std::uint32_t context, std::uint32_t codec) {
    const auto found = g_registeredCodecs.find(context);
    return Registerable(codec) && found != g_registeredCodecs.end() && (found->second & (1u << codec));
}
std::atomic<std::uint32_t> g_nextBatch{1};
std::mutex& g_batchLock = *new std::mutex();
struct BatchEntry {
    std::uint32_t context = 0;
    bool completed = false;
    bool waiting = false;
};
std::condition_variable& g_batchCv = *new std::condition_variable();
std::map<std::uint32_t, BatchEntry>& g_batches = *new std::map<std::uint32_t, BatchEntry>();
std::atomic<void (*)(uint32_t)> g_batchWaitEnterHook{nullptr};

enum class JobKind : std::uint32_t {
    Initialize = 1,
    ClearContext = 2,
    SetGaplessDecode = 3,
    Run = 4,
    GetStatistics = 5,
    Control = 6,
    SetResampleParameters = 7,
    GetResampleInfo = 8,
    RunSingleFrame = 9,
};

struct JobHeader {
    JobKind kind;
    std::uint32_t bytes;
    std::uint32_t instance;
    std::uint32_t reserved;
    std::uint64_t flags;
    void* sideband;
    std::uint64_t sidebandSize;
    std::uint64_t parameterSize;
    std::uint32_t inputCount;
    std::uint32_t outputCount;
    std::uint8_t parameters[16];
    bool console;
};

struct PackedJob {
    std::uint8_t kind;
    std::uint8_t inputCount;
    std::uint8_t outputCount;
    std::uint8_t parameterSize;
    std::uint32_t instance;
    std::uint64_t flags;
    void* sideband;
    std::uint32_t sidebandSize;
    std::uint32_t bytes;
};
static_assert(sizeof(PackedJob) == 32);

bool CopyBatchGuestIn(void* destination, const void* source, std::size_t bytes) {
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    return copied;
}

bool CopyBatchGuestOut(void* destination, const void* source, std::size_t bytes) {
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    return copied;
}

int JobRejected(const AjmBatchInfo* info, const JobHeader& header, AjmBatchInfo& localInfo) {
    if (!info) return SCE_AJM_ERROR_INVALID_PARAMETER;
    if (!CopyBatchGuestIn(&localInfo, info, sizeof(localInfo))) return SCE_AJM_ERROR_INVALID_PARAMETER;
    if (!localInfo.p_buffer) return SCE_AJM_ERROR_INVALID_PARAMETER;
    if (header.inputCount > 0xffu || header.outputCount > 0xffu || header.parameterSize > sizeof(header.parameters) || header.sidebandSize > 0xffffffffu) return SCE_AJM_ERROR_INVALID_PARAMETER;
    return 0;
}

int AppendLoaded(AjmBatchInfo* info, AjmBatchInfo& localInfo, const JobHeader& header, std::span<const AjmBuffer> inputs, std::span<const AjmBuffer> outputs) {
    const std::size_t parameterBytes = (header.parameterSize + 7u) & ~std::size_t{7};
    const std::size_t bytes = sizeof(PackedJob) + (header.inputCount + header.outputCount) * sizeof(AjmBuffer) + parameterBytes;
    if (localInfo.offset > localInfo.size || bytes > localInfo.size - localInfo.offset) return SCE_AJM_ERROR_OUT_OF_RESOURCES;
    const auto base = reinterpret_cast<std::uintptr_t>(localInfo.p_buffer);
    if (localInfo.offset > std::numeric_limits<std::uintptr_t>::max() - base) return SCE_AJM_ERROR_INVALID_PARAMETER;
    const auto writeAddress = base + static_cast<std::uintptr_t>(localInfo.offset);
    if (bytes - 1 > std::numeric_limits<std::uintptr_t>::max() - writeAddress) return SCE_AJM_ERROR_INVALID_PARAMETER;
    if (!CopyBatchGuestOut(info, &localInfo, sizeof(localInfo))) return SCE_AJM_ERROR_INVALID_PARAMETER;
    std::vector<std::uint8_t> packed(bytes, 0);
    std::size_t cursor = 0;
    const PackedJob record{static_cast<std::uint8_t>(header.kind), static_cast<std::uint8_t>(header.inputCount), static_cast<std::uint8_t>(header.outputCount), static_cast<std::uint8_t>(header.parameterSize), header.instance, header.flags, header.sideband, static_cast<std::uint32_t>(header.sidebandSize), static_cast<std::uint32_t>(bytes)};
    std::memcpy(packed.data() + cursor, &record, sizeof(record));
    cursor += sizeof(record);
    if (!inputs.empty()) std::memcpy(packed.data() + cursor, inputs.data(), inputs.size_bytes());
    cursor += header.inputCount * sizeof(AjmBuffer);
    if (!outputs.empty()) std::memcpy(packed.data() + cursor, outputs.data(), outputs.size_bytes());
    cursor += header.outputCount * sizeof(AjmBuffer);
    if (header.parameterSize) std::memcpy(packed.data() + cursor, header.parameters, header.parameterSize);
    if (!CopyBatchGuestOut(reinterpret_cast<void*>(writeAddress), packed.data(), packed.size())) return SCE_AJM_ERROR_INVALID_PARAMETER;
    localInfo.offset += bytes;
    if (!CopyBatchGuestOut(info, &localInfo, sizeof(localInfo))) return SCE_AJM_ERROR_INVALID_PARAMETER;
    return 0;
}

int Append(AjmBatchInfo* info, const JobHeader& header, std::span<const AjmBuffer> inputs, std::span<const AjmBuffer> outputs) {
    AjmBatchInfo localInfo{};
    if (const int rejected = JobRejected(info, header, localInfo)) return rejected;
    return AppendLoaded(info, localInfo, header, inputs, outputs);
}

JobHeader MakeHeader(JobKind kind, std::uint32_t instance, void* sideband, std::uint64_t sidebandSize) {
    JobHeader header{};
    header.kind = kind;
    header.instance = instance;
    header.sideband = sideband;
    header.sidebandSize = sidebandSize;
    return header;
}

// The SDK's speaker masks (SCE_AJM_CHANNELMASK_*) for a decoded channel count.
std::uint32_t ChannelMask(std::size_t channels) {
    switch (channels) {
    case 1: return 0x4;
    case 2: return 0x3;
    case 4: return 0x33;
    case 6: return 0x3F;
    case 8: return 0x63F;
    default: return 0;
    }
}

void CopyBatchIn(void* destination, const void* source, std::size_t bytes, const char* message);
void CopyBatchOut(void* destination, const void* source, std::size_t bytes, const char* message);

void WriteResult(void* sideband, std::uint64_t size, std::int32_t result) {
    if (!sideband || size < sizeof(SidebandResult)) return;
    const SidebandResult value{result, 0};
    CopyBatchOut(sideband, &value, sizeof(value), "AJM job sideband is unwritable");
}

Instance* Find(std::uint32_t id) {
    const auto found = g_instances.find(id);
    return found == g_instances.end() ? nullptr : found->second.get();
}

constexpr std::uint8_t AT9_MULTICHANNEL_HEADER = 0x30;

struct At9MultichannelConfig {
    std::uint32_t channels;
    std::uint32_t frameBytes;
    std::uint32_t framesInSuperframe;
    unsigned char monoConfig[ATRAC9_CONFIG_DATA_SIZE];
};

bool ParseMultichannelConfig(const std::uint8_t* config, At9MultichannelConfig& parsed) {
    if (config[0] != AT9_MULTICHANNEL_HEADER) return false;
    const std::uint32_t bits = (std::uint32_t{config[1]} << 16) | (std::uint32_t{config[2]} << 8) | config[3];
    if ((bits >> 13) & 1u) return false;
    const std::uint32_t sampleRateIndex = (bits >> 20) & 0xFu;
    const std::uint32_t superframeIndex = bits & 3u;
    parsed.channels = ((bits >> 14) & 0x3Fu) + 1;
    parsed.frameBytes = ((bits >> 2) & 0x7FFu) + 1;
    parsed.framesInSuperframe = 1u << superframeIndex;
    const std::uint32_t mono = (0xFEu << 24) | (sampleRateIndex << 20) | ((parsed.frameBytes - 1) << 5) | (superframeIndex << 3);
    for (std::size_t i = 0; i < ATRAC9_CONFIG_DATA_SIZE; ++i) parsed.monoConfig[i] = static_cast<unsigned char>(mono >> (24 - 8 * i));
    return true;
}

bool IsAt9Vibration(const std::uint8_t* config) {
    return config[0] == 0xFE && ((config[1] >> 1u) & 7u) >= 6u;
}

bool DescribeAt9Config(const std::uint8_t* configData, Atrac9CodecInfo& info) {
    if (IsAt9Vibration(configData)) {
        atrac9_info_t vibration{};
        if (atrac9_get_config_info(configData, &vibration) != 0 || vibration.sample_rate <= 0) return false;
        info.channels = vibration.channels;
        info.channelConfigIndex = (configData[1] >> 1u) & 7u;
        info.samplingRate = vibration.sample_rate;
        info.superframeSize = vibration.superframe_size;
        info.framesInSuperframe = vibration.frames_per_superframe;
        info.frameSamples = vibration.frame_samples;
        std::memcpy(info.configData, configData, ATRAC9_CONFIG_DATA_SIZE);
        return true;
    }
    At9MultichannelConfig multichannel{};
    const bool isMultichannel = ParseMultichannelConfig(configData, multichannel);
    unsigned char config[ATRAC9_CONFIG_DATA_SIZE];
    std::memcpy(config, isMultichannel ? multichannel.monoConfig : configData, sizeof(config));
    void* decoder = Atrac9GetHandle();
    const bool valid = Atrac9InitDecoder(decoder, config) == 0;
    if (valid) Atrac9GetCodecInfo(decoder, &info);
    Atrac9ReleaseHandle(decoder);
    if (!valid) return false;
    if (isMultichannel) {
        info.channels = static_cast<int>(multichannel.channels);
        info.channelConfigIndex = -1;
        info.superframeSize = static_cast<int>(multichannel.channels * multichannel.frameBytes * multichannel.framesInSuperframe);
    }
    std::memcpy(info.configData, configData, ATRAC9_CONFIG_DATA_SIZE);
    return true;
}

// decoder handle keeps its position within the superframe, which a re-initialization does not clear.
bool ResetDecoder(Instance& instance) {
    if (instance.decoder) Atrac9ReleaseHandle(instance.decoder);
    instance.decoder = nullptr;
    atrac9_free(instance.vibrationDecoder);
    instance.vibrationDecoder = nullptr;
    for (void* channelDecoder : instance.channelDecoders) Atrac9ReleaseHandle(channelDecoder);
    instance.channelDecoders.clear();
    instance.superframeRemaining = 0;
    instance.frameInSuperframe = 0;
    unsigned char config[ATRAC9_CONFIG_DATA_SIZE];
    std::memcpy(config, instance.info.configData, sizeof(config));
    if (IsAt9Vibration(config)) {
        instance.vibrationDecoder = atrac9_init(config);
        return instance.vibrationDecoder != nullptr;
    }
    At9MultichannelConfig multichannel{};
    if (!ParseMultichannelConfig(config, multichannel)) {
        instance.decoder = Atrac9GetHandle();
        return Atrac9InitDecoder(instance.decoder, config) == 0;
    }
    instance.channelBytes.assign(multichannel.channels, 0);
    for (std::uint32_t channel = 0; channel < multichannel.channels; ++channel) {
        instance.channelDecoders.push_back(Atrac9GetHandle());
        if (Atrac9InitDecoder(instance.channelDecoders.back(), multichannel.monoConfig) != 0) return false;
    }
    return true;
}

bool HasAt9Decoder(const Instance& instance) {
    return instance.decoder || instance.vibrationDecoder || !instance.channelDecoders.empty();
}

int DecodeAt9Block(void* decoder, std::uint32_t encoding, const std::uint8_t* data, int size, std::uint8_t* pcm, int* used) {
    switch (encoding) {
    case 0: return Atrac9Decode(decoder, data, size, reinterpret_cast<short*>(pcm), used, 0);
    case 1: return Atrac9DecodeS32(decoder, data, size, reinterpret_cast<int*>(pcm), used, 0);
    default: return Atrac9DecodeF32(decoder, data, size, reinterpret_cast<float*>(pcm), used, 0);
    }
}

constexpr int AT9_MULTICHANNEL_BLOCK_OVERRUN = 0x7F000001;

int DecodeAt9Frame(Instance& instance, const std::uint8_t* data, int size, std::uint8_t* pcm, std::uint32_t encoding, std::size_t sampleBytes, int* used) {
    if (instance.vibrationDecoder) {
        if (encoding > 2) NotImplemented_nid_no_patch("AJM ATRAC9 vibration PCM encoding other than PCM16, PCM32 and float");
        int samples = 0;
        if (encoding == 0) samples = atrac9_decode_pcm16(instance.vibrationDecoder, data, size, reinterpret_cast<std::int16_t*>(pcm), used);
        else if (encoding == 2) samples = atrac9_decode_float(instance.vibrationDecoder, data, size, reinterpret_cast<float*>(pcm), used);
        else {
            std::array<float, 512> decoded{};
            samples = atrac9_decode(instance.vibrationDecoder, data, size, decoded.data(), used);
            if (samples > 0) {
                const auto count = static_cast<std::size_t>(samples) * instance.info.channels;
                if (count > decoded.size()) return AT9_MULTICHANNEL_BLOCK_OVERRUN;
                for (std::size_t index = 0; index < count; ++index) {
                    const auto value = static_cast<std::int32_t>(std::clamp(static_cast<double>(decoded[index]) * 65536.0, -2147483648.0, 2147483647.0));
                    std::memcpy(pcm + index * sizeof(value), &value, sizeof(value));
                }
            }
        }
        return samples < 0 ? samples : samples == instance.info.frameSamples ? 0 : AT9_MULTICHANNEL_BLOCK_OVERRUN;
    }
    if (instance.channelDecoders.empty()) return DecodeAt9Block(instance.decoder, encoding, data, size, pcm, used);
    const std::size_t channels = instance.channelDecoders.size();
    const auto frameSamples = static_cast<std::size_t>(instance.info.frameSamples);
    const auto framesInSuperframe = static_cast<std::uint32_t>(std::max(1, instance.info.framesInSuperframe));
    const auto budget = static_cast<std::uint32_t>(instance.info.superframeSize / static_cast<int>(channels));
    const bool lastFrame = instance.frameInSuperframe + 1 >= framesInSuperframe;
    if (instance.frameInSuperframe == 0) std::fill(instance.channelBytes.begin(), instance.channelBytes.end(), 0u);
    instance.blockPcm.resize(frameSamples * sampleBytes);
    int offset = 0;
    for (std::size_t channel = 0; channel < channels; ++channel) {
        const std::uint32_t left = budget - std::min(budget, instance.channelBytes[channel]);
        const int available = std::min(static_cast<int>(left), size - offset);
        if (available <= 0) return AT9_MULTICHANNEL_BLOCK_OVERRUN;
        int blockUsed = 0;
        const int status = DecodeAt9Block(instance.channelDecoders[channel], encoding, data + offset, available, instance.blockPcm.data(), &blockUsed);
        if (status != 0) return status;
        if (blockUsed <= 0 || blockUsed > available) return AT9_MULTICHANNEL_BLOCK_OVERRUN;
        const std::uint32_t blockBytes = lastFrame ? left : static_cast<std::uint32_t>(blockUsed);
        if (static_cast<int>(blockBytes) > size - offset) return AT9_MULTICHANNEL_BLOCK_OVERRUN;
        const std::uint8_t* blockSrc = instance.blockPcm.data();
        if (sampleBytes == 2) {
            for (std::size_t sample = 0; sample < frameSamples; ++sample) {
                std::memcpy(pcm + (sample * channels + channel) * 2, blockSrc + sample * 2, 2);
            }
        } else if (sampleBytes == 4) {
            for (std::size_t sample = 0; sample < frameSamples; ++sample) {
                std::memcpy(pcm + (sample * channels + channel) * 4, blockSrc + sample * 4, 4);
            }
        } else {
            for (std::size_t sample = 0; sample < frameSamples; ++sample) {
                std::memcpy(pcm + (sample * channels + channel) * sampleBytes, blockSrc + sample * sampleBytes, sampleBytes);
            }
        }
        instance.channelBytes[channel] += blockBytes;
        offset += static_cast<int>(blockBytes);
    }
    *used = offset;
    return 0;
}

void OpenOpus(Instance& instance);
std::int32_t InitializeAac(Instance& instance, const std::uint8_t* parameters, std::uint64_t size);
bool OpenSrc(Instance& instance);
std::int32_t InitializeSrc(Instance& instance, const std::uint8_t* parameters, std::uint64_t size);

void ClearResampler(Instance& instance) {
    instance.resampler.frames.clear();
    instance.resampler.head = 0;
    instance.resampler.position = 1.0;
}

bool ValidResampleRatio(float ratio) {
    return std::isfinite(ratio) && ratio > 0.0f;
}

void SetResampleRatio(Instance& instance, float ratio, float change) {
    instance.resampler.ratio = ratio;
    instance.resampler.change = change;
}

std::int32_t InitializePcm(Instance& instance, const std::uint8_t* parameters, std::uint64_t size) {
    if (size < 12) return AJM_RESULT_INVALID_PARAMETER;
    std::uint32_t words[3] = {};
    std::memcpy(words, parameters, sizeof(words));
    if (words[0] != 0) NotImplemented_nid_no_patch("sceAjmBatchJobInitialize (codec 23 input format other than 0, interleaved s16)");
    if (words[1] == 0 || words[1] > 8 || words[2] == 0) return AJM_RESULT_INVALID_PARAMETER;
    instance.pcmChannels = words[1];
    instance.pcmSampleRate = words[2];
    instance.pcmResampled = false;
    instance.initialized = true;
    instance.totalDecodedSamples = 0;
    instance.segmentSamples = 0;
    instance.gapless = {};
    return 0;
}

std::int32_t InitializeInstance(Instance& instance, const std::uint8_t* parameters, std::uint64_t size) {
    ClearResampler(instance);
    if (instance.codec == CODEC_SRC) return InitializeSrc(instance, parameters, size);
    if (instance.codec == CODEC_PCM) return InitializePcm(instance, parameters, size);
    if (instance.codec == CODEC_OPUS) {
        if (size < 8) return AJM_RESULT_INVALID_PARAMETER;
        std::uint32_t channels = 0;
        std::uint32_t sampleRate = 0;
        std::memcpy(&channels, parameters, sizeof(channels));
        std::memcpy(&sampleRate, parameters + 4, sizeof(sampleRate));
        if (channels == 0 || channels > 8 || sampleRate == 0) return AJM_RESULT_INVALID_PARAMETER;
        std::uint32_t mappingFamily = 0;
        if (size >= 12) std::memcpy(&mappingFamily, parameters + 8, sizeof(mappingFamily));
        if (sampleRate != 48000) NotImplemented_nid_no_patch("sceAjmBatchJobInitialize (Opus sample rate other than 48000)");
        if (mappingFamily > 1 && mappingFamily != 255) NotImplemented_nid_no_patch("sceAjmBatchJobInitialize (Opus mapping family other than 0, 1 or 255)");
        if (mappingFamily == 0 && channels > 2) return AJM_RESULT_INVALID_PARAMETER;
        instance.opusChannels = channels;
        instance.opusMappingFamily = mappingFamily;
        instance.opusSampleRate = sampleRate;
        instance.opusLayoutPending = mappingFamily == 255 && channels > 1;
        if (!instance.opusLayoutPending) OpenOpus(instance);
        instance.opusPending.clear();
        instance.opusSoftClipMemory.clear();
        instance.initialized = true;
        instance.totalDecodedSamples = 0;
        instance.segmentSamples = 0;
        instance.gapless = {};
        return 0;
    }
    if (instance.codec == CODEC_M4AAC) return InitializeAac(instance, parameters, size);
    if (instance.codec != CODEC_AT9) {
        if (instance.mp3) avcodec_flush_buffers(instance.mp3);
        instance.initialized = true;
        instance.totalDecodedSamples = 0;
        instance.segmentSamples = 0;
        instance.gapless.skippedSamples = 0;
        return 0;
    }
    if (size < ATRAC9_CONFIG_DATA_SIZE) return AJM_RESULT_INVALID_PARAMETER;
    std::memcpy(instance.info.configData, parameters, ATRAC9_CONFIG_DATA_SIZE);
    std::uint8_t config[ATRAC9_CONFIG_DATA_SIZE];
    std::memcpy(config, parameters, sizeof(config));
    if (!ResetDecoder(instance) || !DescribeAt9Config(config, instance.info)) {
        instance.initialized = false;
        return AJM_RESULT_INVALID_PARAMETER;
    }
    instance.initialized = true;
    instance.totalDecodedSamples = 0;
    instance.segmentSamples = 0;
    instance.gapless = {};
    return 0;
}

class JobInput {
public:
    JobInput(const JobHeader& job, const AjmBuffer* inputs) {
        if (job.inputCount == 1) {
            single = true;
            guest = reinterpret_cast<std::uintptr_t>(inputs[0].ptr);
            bytes = static_cast<std::size_t>(inputs[0].size);
            return;
        }
        for (std::uint32_t index = 0; index < job.inputCount; ++index) {
            const auto offset = joined.size();
            joined.resize(offset + static_cast<std::size_t>(inputs[index].size));
            if (inputs[index].size != 0) CopyBatchIn(joined.data() + offset, inputs[index].ptr, static_cast<std::size_t>(inputs[index].size), "AJM job input is unreadable");
        }
        bytes = joined.size();
    }
    JobInput(const JobInput&) = delete;
    JobInput& operator=(const JobInput&) = delete;
    std::size_t size() const { return bytes; }
    bool empty() const { return bytes == 0; }
    void Copy(std::size_t offset, void* destination, std::size_t length) const {
        if (length == 0) return;
        if (!single) {
            std::memcpy(destination, joined.data() + offset, length);
            return;
        }
        if (FromWindow(offset, destination, length)) return;
        CopyBatchIn(destination, reinterpret_cast<const void*>(guest + offset), length, "AJM job input is unreadable");
    }
    bool TryCopy(std::size_t offset, void* destination, std::size_t length) const {
        if (length == 0) return true;
        if (!single) {
            std::memcpy(destination, joined.data() + offset, length);
            return true;
        }
        return FromWindow(offset, destination, length) || CopyBatchGuestIn(destination, reinterpret_cast<const void*>(guest + offset), length);
    }

private:
    static constexpr std::size_t WindowBytes = 0x4000;

    bool FromWindow(std::size_t offset, void* destination, std::size_t length) const {
        if (offset > bytes || length > bytes - offset) return false;
        if (offset < windowStart || offset - windowStart > window.size() || length > window.size() - (offset - windowStart)) {
            const std::size_t span = std::min(bytes - offset, std::max(length, WindowBytes));
            if (!windowed || span <= length) return false;
            window.resize(span);
            if (!CopyBatchGuestIn(window.data(), reinterpret_cast<const void*>(guest + offset), span)) {
                window.clear();
                windowed = false;
                return false;
            }
            windowStart = offset;
        }
        std::memcpy(destination, window.data() + (offset - windowStart), length);
        return true;
    }

    mutable std::vector<std::uint8_t> window;
    mutable std::size_t windowStart = 0;
    mutable bool windowed = true;
    std::vector<std::uint8_t> joined;
    std::uintptr_t guest = 0;
    bool single = false;
    std::size_t bytes = 0;
};

// Titles may hand the decoder a whole .at9 file. Like the console's decoder, a RIFF/WAVE header at a
// frame boundary is skipped up to the data chunk's payload and counted as consumed input. Returns the
// payload offset, or 0 when the bytes do not start a complete RIFF header.
std::size_t RiffDataOffset(const JobInput& input, std::size_t start) {
    const std::size_t size = input.size() - start;
    std::array<std::uint8_t, 12> riff{};
    if (size < riff.size()) return 0;
    input.Copy(start, riff.data(), riff.size());
    if (std::memcmp(riff.data(), "RIFF", 4) != 0 || std::memcmp(riff.data() + 8, "WAVE", 4) != 0) return 0;
    std::size_t cursor = 12;
    while (cursor + 8 <= size) {
        std::array<std::uint8_t, 8> chunk{};
        input.Copy(start + cursor, chunk.data(), chunk.size());
        std::uint32_t chunkBytes = 0;
        std::memcpy(&chunkBytes, chunk.data() + 4, sizeof(chunkBytes));
        if (std::memcmp(chunk.data(), "data", 4) == 0) return cursor + 8;
        cursor += 8 + static_cast<std::size_t>(chunkBytes) + (chunkBytes & 1u);
    }
    return 0;
}

struct At9RiffHeader {
    std::array<std::uint8_t, ATRAC9_CONFIG_DATA_SIZE> config{};
    Atrac9CodecInfo info{};
    std::optional<SidebandGaplessDecode> gapless;
    std::unique_ptr<Instance> opened;
    std::size_t bytes = 0;
};

std::optional<At9RiffHeader> ReadAt9RiffHeader(const Instance& instance, const JobInput& input, std::size_t start) {
    if ((instance.flags & INSTANCE_AT9_PARSE_RIFF_HEADER) == 0) return std::nullopt;
    static constexpr std::array<std::uint8_t, 16> At9Guid{0xD2, 0x42, 0xE1, 0x47, 0xBA, 0x36, 0x8D, 0x4D, 0x88, 0xFC, 0x61, 0x65, 0x4F, 0x8C, 0x83, 0x6C};
    std::array<std::uint8_t, 12> riff{};
    if (input.size() - start < riff.size()) return std::nullopt;
    input.Copy(start, riff.data(), riff.size());
    if (std::memcmp(riff.data(), "RIFF", 4) != 0 || std::memcmp(riff.data() + 8, "WAVE", 4) != 0) return std::nullopt;
    At9RiffHeader header;
    bool configured = false;
    for (std::size_t cursor = start + riff.size();;) {
        std::array<std::uint8_t, 8> chunk{};
        if (cursor > input.size() || input.size() - cursor < chunk.size()) return std::nullopt;
        input.Copy(cursor, chunk.data(), chunk.size());
        std::uint32_t chunkBytes = 0;
        std::memcpy(&chunkBytes, chunk.data() + 4, sizeof(chunkBytes));
        const std::size_t body = cursor + chunk.size();
        if (std::memcmp(chunk.data(), "data", 4) == 0) {
            header.bytes = body - start;
            break;
        }
        if (chunkBytes > input.size() - body) return std::nullopt;
        if (std::memcmp(chunk.data(), "fmt ", 4) == 0 && chunkBytes >= 48) {
            std::array<std::uint8_t, 48> format{};
            input.Copy(body, format.data(), format.size());
            configured = format[0] == 0xFE && format[1] == 0xFF && std::memcmp(format.data() + 24, At9Guid.data(), At9Guid.size()) == 0;
            std::memcpy(header.config.data(), format.data() + 44, header.config.size());
        } else if (std::memcmp(chunk.data(), "fact", 4) == 0 && chunkBytes >= 12) {
            std::array<std::uint32_t, 3> samples{};
            input.Copy(body, samples.data(), sizeof(samples));
            header.gapless = SidebandGaplessDecode{samples[0], static_cast<std::uint16_t>(samples[2]), 0};
        }
        cursor = body + static_cast<std::size_t>(chunkBytes) + (chunkBytes & 1u);
    }
    if (!configured || !DescribeAt9Config(header.config.data(), header.info)) return std::nullopt;
    header.opened = std::make_unique<Instance>();
    header.opened->info = header.info;
    if (!ResetDecoder(*header.opened)) return std::nullopt;
    return header;
}

bool SameAt9Format(const Instance& instance, const At9RiffHeader& header) {
    return instance.info.channels == header.info.channels && instance.info.samplingRate == header.info.samplingRate;
}

void InitializeFromRiff(Instance& instance, const At9RiffHeader& header) {
    if (!SameAt9Format(instance, header)) ClearResampler(instance);
    std::swap(instance.decoder, header.opened->decoder);
    std::swap(instance.vibrationDecoder, header.opened->vibrationDecoder);
    std::swap(instance.channelDecoders, header.opened->channelDecoders);
    std::swap(instance.channelBytes, header.opened->channelBytes);
    instance.info = header.info;
    instance.superframeRemaining = 0;
    instance.frameInSuperframe = 0;
    instance.initialized = true;
    instance.totalDecodedSamples = 0;
    if (header.gapless || instance.gaplessFromHeader) {
        instance.gapless = header.gapless.value_or(SidebandGaplessDecode{});
        instance.gaplessFromHeader = header.gapless.has_value();
        instance.segmentSamples = 0;
    }
    AJM_TRACE("[ajm] ATRAC9 RIFF header: config %02x %02x %02x %02x, %d channels, %d Hz, gapless total %u skip %u\n", header.config[0], header.config[1], header.config[2], header.config[3], instance.info.channels, instance.info.samplingRate, instance.gapless.totalSamples, instance.gapless.skipSamples);
}

// Whether this is the instance's first run since it was (re)initialized; used to report its flags once.
bool consumedFirstRun(Instance& instance) {
    if (instance.flagsReported) return false;
    instance.flagsReported = true;
    return true;
}

struct PcmOutputs {
    const AjmBuffer* buffers;
    std::uint32_t count;
    std::size_t capacity = 0;
    std::size_t produced = 0;
    std::size_t written = 0;
    std::uint32_t index = 0;
    std::size_t offset = 0;

    PcmOutputs(const AjmBuffer* buffers, std::uint32_t count) : buffers(buffers), count(count) {
        for (std::uint32_t i = 0; i < count; ++i) capacity += buffers[i].size;
    }
    std::size_t Room() const { return capacity - produced; }
    void Emit(const std::uint8_t* source, std::size_t bytes) {
        const std::size_t fits = std::min(bytes, Room());
        staged.insert(staged.end(), source, source + fits);
        produced += fits;
    }
    void Flush() {
        const std::uint8_t* source = staged.data();
        std::size_t bytes = staged.size();
        while (bytes > 0 && index < count) {
            const std::size_t chunk = std::min(buffers[index].size - offset, bytes);
            CopyBatchOut(static_cast<std::uint8_t*>(buffers[index].ptr) + offset, source, chunk, "AJM job output buffer is unwritable");
            written += chunk;
            source += chunk;
            bytes -= chunk;
            offset += chunk;
            if (offset == buffers[index].size) {
                ++index;
                offset = 0;
            }
        }
        staged.clear();
    }

private:
    std::vector<std::uint8_t> staged;
};

std::uint32_t PcmEncoding(const Instance& instance) {
    return static_cast<std::uint32_t>((instance.flags >> 7u) & 7u);
}

double PcmValue(const std::uint8_t* at, std::uint32_t encoding) {
    if (encoding == 0) {
        std::int16_t value = 0;
        std::memcpy(&value, at, sizeof(value));
        return value / 32768.0;
    }
    if (encoding == 1) {
        std::int32_t value = 0;
        std::memcpy(&value, at, sizeof(value));
        return value / 2147483648.0;
    }
    float value = 0;
    std::memcpy(&value, at, sizeof(value));
    return value;
}

void StorePcm(double value, std::uint8_t* out, std::uint32_t encoding) {
    if (encoding == 0) {
        const auto converted = static_cast<std::int16_t>(std::clamp(std::lrint(value * 32768.0), -32768L, 32767L));
        std::memcpy(out, &converted, sizeof(converted));
    } else if (encoding == 1) {
        const auto converted = static_cast<std::int32_t>(std::clamp(std::llrint(value * 2147483648.0), -2147483648LL, 2147483647LL));
        std::memcpy(out, &converted, sizeof(converted));
    } else {
        const auto converted = static_cast<float>(value);
        std::memcpy(out, &converted, sizeof(converted));
    }
}

bool Resampling(const Instance& instance) {
    return instance.resampler.ratio != 1.0f || instance.resampler.change != 0.0f || instance.resampler.head < instance.resampler.frames.size();
}

std::size_t ResamplerHeld(const Instance& instance, std::size_t channels) {
    const auto& resampler = instance.resampler;
    if (resampler.head >= resampler.frames.size() || channels == 0) return 0;
    const std::size_t frames = (resampler.frames.size() - resampler.head) / channels;
    if (resampler.position >= static_cast<double>(frames)) return 0;
    const auto next = static_cast<std::size_t>(resampler.position);
    return frames > next ? frames - next : 0;
}

bool ResamplerReady(const Instance& instance, std::size_t channels) {
    const auto& resampler = instance.resampler;
    if (resampler.head >= resampler.frames.size() || channels == 0) return false;
    const std::size_t available = (resampler.frames.size() - resampler.head) / channels;
    return available > 2 && resampler.position < static_cast<double>(available - 2);
}

void ResamplerPush(Instance& instance, const double* samples, std::size_t frames, std::size_t channels) {
    auto& resampler = instance.resampler;
    auto& stored = resampler.frames;
    if (frames == 0) return;
    if (resampler.head >= stored.size()) {
        stored.clear();
        resampler.head = 0;
        stored.insert(stored.end(), samples, samples + channels);
    } else if (resampler.head > 0 && resampler.head >= stored.size() / 2) {
        const std::size_t remaining = stored.size() - resampler.head;
        std::memmove(stored.data(), stored.data() + resampler.head, remaining * sizeof(double));
        stored.resize(remaining);
        resampler.head = 0;
    }
    stored.insert(stored.end(), samples, samples + frames * channels);
}

double CatmullRom(double p0, double p1, double p2, double p3, double t) {
    return p1 + 0.5 * t * (p2 - p0 + t * (2.0 * p0 - 5.0 * p1 + 4.0 * p2 - p3 + t * (3.0 * (p1 - p2) + p3 - p0)));
}

template <std::uint32_t Encoding>
void StorePcmEncoded(double value, std::uint8_t* out) {
    if constexpr (Encoding == 0) {
        const auto converted = static_cast<std::int16_t>(std::clamp(std::lrint(value * 32768.0), -32768L, 32767L));
        std::memcpy(out, &converted, sizeof(converted));
    } else if constexpr (Encoding == 1) {
        const auto converted = static_cast<std::int32_t>(std::clamp(std::llrint(value * 2147483648.0), -2147483648LL, 2147483647LL));
        std::memcpy(out, &converted, sizeof(converted));
    } else {
        const auto converted = static_cast<float>(value);
        std::memcpy(out, &converted, sizeof(converted));
    }
}

template <std::uint32_t Encoding>
void ResamplerProduceLoop(Resampler& resampler, PcmOutputs& outputs, std::size_t channels, std::size_t sampleBytes,
                          std::size_t available, bool writeBeforeConsuming, std::vector<std::pair<double, float>>& steps,
                          double& position, float& ratio) {
    const std::size_t frameBytes = channels * sampleBytes;
    const double* base = resampler.frames.data() + resampler.head;
    std::array<std::uint8_t, 2048> stackChunk{};
    std::vector<std::uint8_t> overflow;
    std::uint8_t* chunkPtr = stackChunk.data();
    std::size_t chunkCapacity = (stackChunk.size() / frameBytes) * frameBytes;
    if (chunkCapacity == 0) {
        overflow.resize(frameBytes);
        chunkPtr = overflow.data();
        chunkCapacity = frameBytes;
    }
    std::size_t buffered = 0;
    while (outputs.Room() - buffered >= frameBytes) {
        if (available <= 2 || position >= static_cast<double>(available - 2)) break;
        const auto index = static_cast<std::size_t>(position);
        const double t = position - static_cast<double>(index);
        std::uint8_t* frameOut = chunkPtr + buffered;
        for (std::size_t channel = 0; channel < channels; ++channel) {
            const double p0 = base[(index - 1) * channels + channel];
            const double p1 = base[index * channels + channel];
            const double p2 = base[(index + 1) * channels + channel];
            const double p3 = base[(index + 2) * channels + channel];
            StorePcmEncoded<Encoding>(CatmullRom(p0, p1, p2, p3, t), frameOut + channel * sampleBytes);
        }
        buffered += frameBytes;
        if (buffered >= chunkCapacity) {
            outputs.Emit(chunkPtr, buffered);
            buffered = 0;
        }
        position += ratio;
        if (resampler.change != 0.0f) {
            ratio = std::max(0.0f, ratio + resampler.change);
        }
        if (writeBeforeConsuming) steps.emplace_back(position, ratio);
    }
    if (buffered > 0) outputs.Emit(chunkPtr, buffered);
}

void ResamplerProduce(Instance& instance, PcmOutputs& outputs, std::size_t channels, std::uint32_t encoding,
                      std::size_t sampleBytes, bool writeBeforeConsuming = false) {
    auto& resampler = instance.resampler;
    if (resampler.head >= resampler.frames.size() || channels == 0) return;
    const std::size_t frameBytes = channels * sampleBytes;
    const std::size_t available = (resampler.frames.size() - resampler.head) / channels;
    double position = resampler.position;
    float ratio = resampler.ratio;
    std::vector<std::pair<double, float>> steps;
    const std::size_t writtenBefore = outputs.written;
    if (encoding == 0) {
        ResamplerProduceLoop<0>(resampler, outputs, channels, sampleBytes, available, writeBeforeConsuming, steps, position, ratio);
    } else if (encoding == 1) {
        ResamplerProduceLoop<1>(resampler, outputs, channels, sampleBytes, available, writeBeforeConsuming, steps, position, ratio);
    } else {
        ResamplerProduceLoop<2>(resampler, outputs, channels, sampleBytes, available, writeBeforeConsuming, steps, position, ratio);
    }
    const auto commit = [&](double committedPosition, float committedRatio) {
        resampler.position = committedPosition;
        resampler.ratio = committedRatio;
        const auto index = resampler.position >= static_cast<double>(available) ? available : static_cast<std::size_t>(resampler.position);
        if (index > 1) {
            resampler.head += (index - 1) * channels;
            resampler.position -= static_cast<double>(index - 1);
            if (resampler.head >= resampler.frames.size()) {
                resampler.frames.clear();
                resampler.head = 0;
            }
        }
    };
    if (writeBeforeConsuming) {
        try {
            outputs.Flush();
        } catch (...) {
            const std::size_t done = (outputs.written - writtenBefore) / frameBytes;
            if (done != 0) commit(steps[done - 1].first, steps[done - 1].second);
            throw;
        }
    }
    commit(position, ratio);
}

std::size_t EmittedSamples(const Instance& instance, std::size_t samples) {
    if (instance.gapless.skippedSamples < instance.gapless.skipSamples) samples -= std::min<std::size_t>(samples, instance.gapless.skipSamples - instance.gapless.skippedSamples);
    if (instance.gapless.totalSamples != 0) {
        const std::uint64_t remaining = instance.gapless.totalSamples > instance.segmentSamples ? instance.gapless.totalSamples - instance.segmentSamples : 0;
        samples = static_cast<std::size_t>(std::min<std::uint64_t>(samples, remaining));
    }
    return samples;
}

void EmitFrame(Instance& instance, PcmOutputs& outputs, const std::uint8_t* pcm, std::size_t samples, std::size_t channels, std::size_t sampleBytes) {
    std::size_t first = 0;
    std::size_t count = samples;
    if (instance.gapless.skippedSamples < instance.gapless.skipSamples) {
        const std::size_t skip = std::min<std::size_t>(count, instance.gapless.skipSamples - instance.gapless.skippedSamples);
        instance.gapless.skippedSamples = static_cast<std::uint16_t>(instance.gapless.skippedSamples + skip);
        first += skip;
        count -= skip;
    }
    if (instance.gapless.totalSamples != 0) {
        const std::uint64_t remaining = instance.gapless.totalSamples > instance.segmentSamples ? instance.gapless.totalSamples - instance.segmentSamples : 0;
        count = static_cast<std::size_t>(std::min<std::uint64_t>(count, remaining));
    }
    instance.segmentSamples += count;
    instance.totalDecodedSamples += count;
    if (!Resampling(instance)) {
        outputs.Emit(pcm + first * channels * sampleBytes, count * channels * sampleBytes);
        return;
    }
    const auto encoding = PcmEncoding(instance);
    const std::size_t totalValues = count * channels;
    instance.resampleScratch.resize(totalValues);
    double* values = instance.resampleScratch.data();
    const std::uint8_t* src = pcm + first * channels * sampleBytes;
    if (encoding == 0) {
        for (std::size_t index = 0; index < totalValues; ++index) {
            std::int16_t v = 0;
            std::memcpy(&v, src + index * 2, 2);
            values[index] = v / 32768.0;
        }
    } else if (encoding == 1) {
        for (std::size_t index = 0; index < totalValues; ++index) {
            std::int32_t v = 0;
            std::memcpy(&v, src + index * 4, 4);
            values[index] = v / 2147483648.0;
        }
    } else {
        for (std::size_t index = 0; index < totalValues; ++index) {
            float v = 0;
            std::memcpy(&v, src + index * 4, 4);
            values[index] = v;
        }
    }
    ResamplerPush(instance, values, count, channels);
    ResamplerProduce(instance, outputs, channels, encoding, sampleBytes);
}

struct PacketViewGuard {
    AVPacket* packet;
    ~PacketViewGuard() {
        if (packet) {
            packet->data = nullptr;
            packet->size = 0;
        }
    }
};

void EnsureFfmpegScratch(Instance& instance) {
    if (!instance.packet) {
        instance.packet = av_packet_alloc();
        if (!instance.packet) throw std::bad_alloc();
    } else {
        av_packet_unref(instance.packet);
    }
    if (!instance.decoded) {
        instance.decoded = av_frame_alloc();
        if (!instance.decoded) throw std::bad_alloc();
    } else {
        av_frame_unref(instance.decoded);
    }
}

template <std::uint32_t Encoding>
void ConvertPlanarFltp(std::uint8_t* const* extendedData, std::size_t samples, std::size_t channels, std::uint8_t* out) {
    const std::size_t sampleBytes = Encoding == 0 ? sizeof(std::int16_t) : sizeof(std::int32_t);
    for (std::size_t sample = 0; sample < samples; ++sample) {
        for (std::size_t channel = 0; channel < channels; ++channel) {
            const float value = reinterpret_cast<const float*>(extendedData[channel])[sample];
            if constexpr (Encoding == 0) {
                const auto converted = static_cast<std::int16_t>(std::clamp(std::lrint(value * 32768.0), -32768L, 32767L));
                std::memcpy(out, &converted, sizeof(converted));
            } else if constexpr (Encoding == 1) {
                const auto converted = static_cast<std::int32_t>(std::clamp(std::llrint(value * 2147483648.0), -2147483648LL, 2147483647LL));
                std::memcpy(out, &converted, sizeof(converted));
            } else {
                std::memcpy(out, &value, sizeof(value));
            }
            out += sampleBytes;
        }
    }
}

template <std::uint32_t Encoding>
void ConvertPlanarS16p(std::uint8_t* const* extendedData, std::size_t samples, std::size_t channels, std::uint8_t* out) {
    const std::size_t sampleBytes = Encoding == 0 ? sizeof(std::int16_t) : sizeof(std::int32_t);
    for (std::size_t sample = 0; sample < samples; ++sample) {
        for (std::size_t channel = 0; channel < channels; ++channel) {
            const float value = reinterpret_cast<const std::int16_t*>(extendedData[channel])[sample] / 32768.0f;
            if constexpr (Encoding == 0) {
                const auto converted = static_cast<std::int16_t>(std::clamp(std::lrint(value * 32768.0), -32768L, 32767L));
                std::memcpy(out, &converted, sizeof(converted));
            } else if constexpr (Encoding == 1) {
                const auto converted = static_cast<std::int32_t>(std::clamp(std::llrint(value * 2147483648.0), -2147483648LL, 2147483647LL));
                std::memcpy(out, &converted, sizeof(converted));
            } else {
                std::memcpy(out, &value, sizeof(value));
            }
            out += sampleBytes;
        }
    }
}

void ConvertPlanarToInterleaved(std::uint8_t* const* extendedData, AVSampleFormat format, std::size_t samples, std::size_t channels, std::uint32_t encoding, std::uint8_t* out) {
    if (format == AV_SAMPLE_FMT_FLTP) {
        if (encoding == 0) ConvertPlanarFltp<0>(extendedData, samples, channels, out);
        else if (encoding == 1) ConvertPlanarFltp<1>(extendedData, samples, channels, out);
        else ConvertPlanarFltp<2>(extendedData, samples, channels, out);
    } else {
        if (encoding == 0) ConvertPlanarS16p<0>(extendedData, samples, channels, out);
        else if (encoding == 1) ConvertPlanarS16p<1>(extendedData, samples, channels, out);
        else ConvertPlanarS16p<2>(extendedData, samples, channels, out);
    }
}

// A PS4 reports an ATRAC9 stream's bitrate from its superframe: 448-byte superframes of 4 frames of 256
// samples at 48 kHz gave 168000 (Knowledge is Power: Decades, every run job's format sideband).
std::uint32_t At9Bitrate(const Instance& instance) {
    const auto samples = static_cast<std::uint64_t>(instance.info.framesInSuperframe) * static_cast<std::uint64_t>(instance.info.frameSamples);
    if (samples == 0) return 0;
    return static_cast<std::uint32_t>(static_cast<std::uint64_t>(instance.info.superframeSize) * 8u * static_cast<std::uint64_t>(instance.info.samplingRate) / samples);
}

SidebandFormat CurrentFormat(const Instance& instance) {
    switch (instance.codec) {
    case CODEC_AT9: return {static_cast<std::uint32_t>(instance.info.channels), ChannelMask(static_cast<std::size_t>(instance.info.channels)), static_cast<std::uint32_t>(instance.info.samplingRate), PcmEncoding(instance), At9Bitrate(instance), 0};
    case CODEC_MP3: return {instance.mp3Channels, ChannelMask(instance.mp3Channels), instance.mp3SampleRate, PcmEncoding(instance), instance.mp3Bitrate, 0};
    case CODEC_OPUS: return {instance.opusChannels, ChannelMask(instance.opusChannels), instance.opusSampleRate, PcmEncoding(instance), 0, 0};
    case CODEC_M4AAC:
        if (instance.aacChannels == 3 || instance.aacChannels == 5) NotImplemented_nid_no_patch("AJM M4AAC format with an unknown three- or five-channel speaker mask");
        return {instance.aacChannels, ChannelMask(instance.aacChannels), instance.aacSampleRate, PcmEncoding(instance), instance.aacBitrate, 0};
    case CODEC_PCM: return {instance.pcmChannels, ChannelMask(instance.pcmChannels), instance.pcmSampleRate, PcmEncoding(instance), 0, 0};
    case CODEC_SRC: return {instance.srcChannels, ChannelMask(instance.srcChannels), instance.srcOutputRate, PcmEncoding(instance), 0, 0};
    default: throw std::runtime_error("AJM: the format of codec " + std::to_string(instance.codec) + " is not implemented");
    }
}

SidebandAt9CodecInfo At9CodecInfo(const Instance& instance) {
    const auto superframeSize = static_cast<std::uint32_t>(instance.info.superframeSize);
    return {superframeSize, static_cast<std::uint32_t>(instance.info.framesInSuperframe), instance.superframeRemaining == 0 ? superframeSize : instance.superframeRemaining, static_cast<std::uint32_t>(instance.info.frameSamples)};
}

void WriteRunSideband(const JobHeader& job, const Instance& instance, std::int32_t result, std::size_t consumed, std::size_t produced, std::uint32_t frames, const SidebandFormat& format) {
    auto* sideband = static_cast<std::uint8_t*>(job.sideband);
    std::vector<std::uint8_t> staged;
    bool stopped = false;
    const auto write = [&](const void* value, std::size_t size) {
        if (stopped || !sideband) return;
        if (staged.size() + size > job.sidebandSize) {
            stopped = true;
            return;
        }
        const auto* bytes = static_cast<const std::uint8_t*>(value);
        staged.insert(staged.end(), bytes, bytes + size);
    };
    const SidebandResult status{result, 0};
    write(&status, sizeof(status));
    if (job.flags & SIDEBAND_STREAM) {
        const SidebandStream stream{static_cast<std::int32_t>(consumed), static_cast<std::int32_t>(produced), instance.totalDecodedSamples};
        write(&stream, sizeof(stream));
    }
    if (job.flags & SIDEBAND_FORMAT) write(&format, sizeof(format));
    if (job.flags & SIDEBAND_GAPLESS_DECODE) write(&instance.gapless, sizeof(instance.gapless));
    if ((job.flags & RUN_GET_CODEC_INFO) && instance.codec == CODEC_M4AAC) {
        const SidebandM4aacCodecInfo codecInfo{instance.aacHeaac ? 1u : 0u, 0};
        write(&codecInfo, sizeof(codecInfo));
    } else if (job.flags & RUN_GET_CODEC_INFO) {
        const SidebandAt9CodecInfo codecInfo = At9CodecInfo(instance);
        write(&codecInfo, sizeof(codecInfo));
    }
    if (job.flags & RUN_MULTIPLE_FRAMES) {
        const SidebandMultipleFrames multiple{frames, 0};
        write(&multiple, sizeof(multiple));
    }
    if (!staged.empty()) CopyBatchOut(sideband, staged.data(), staged.size(), "AJM job sideband is unwritable");
}

void RunAt9(Instance& instance, const JobHeader& job, const AjmBuffer* inputs, const AjmBuffer* outputs) {
    const JobInput input(job, inputs);
    PcmOutputs pcmOutputs(outputs, job.outputCount);

    const auto encoding = PcmEncoding(instance);
    const std::size_t sampleBytes = encoding == 0 ? sizeof(std::int16_t) : sizeof(std::int32_t);
    std::size_t channels = 0;
    std::size_t frameSamples = 0;
    std::size_t superframeSize = 0;
    std::uint32_t framesInSuperframe = 0;
    std::vector<std::uint8_t>& pcm = instance.pcmScratch;
    const auto readConfiguration = [&] {
        channels = static_cast<std::size_t>(instance.info.channels);
        frameSamples = static_cast<std::size_t>(instance.info.frameSamples);
        superframeSize = static_cast<std::size_t>(instance.info.superframeSize);
        framesInSuperframe = static_cast<std::uint32_t>(std::max(1, instance.info.framesInSuperframe));
        pcm.resize(frameSamples * channels * sampleBytes);
    };
    readConfiguration();
    std::vector<std::uint8_t>& superframe = instance.bitstreamScratch;
    static const bool traceFlags = std::getenv("APS5_TRACE_AJM") != nullptr;
    if (traceFlags && instance.totalDecodedSamples == 0 && consumedFirstRun(instance)) std::fprintf(stderr, "[ajm] instance %u flags 0x%llx (encoding %u)\n", job.instance, static_cast<unsigned long long>(instance.flags), encoding);

    std::int32_t result = 0;
    int decodeStatus = 0;
    std::size_t consumed = 0;
    std::uint32_t frames = 0;

    // A superframe is a fixed superframeSize bytes holding framesInSuperframe frames packed back to back,
    // each byte aligned but of its own size (the encoder moves bits between the frames of a superframe),
    // with padding after the last one. The decoder reports each frame's size, so frames are walked with
    // it and the padding is skipped after the last frame. Like the console's decoder, a superframe is
    // decoded only once it is wholly present: a trailing partial superframe stays unconsumed and is
    // reported as partial input, and the title resubmits it from the consumed offset.
    if (Resampling(instance)) ResamplerProduce(instance, pcmOutputs, channels, encoding, sampleBytes, true);
    const auto segmentEnded = [&] { return instance.gapless.totalSamples != 0 && instance.segmentSamples >= instance.gapless.totalSamples; };
    for (;;) {
        const auto header = instance.superframeRemaining == 0 || consumed == 0 ? ReadAt9RiffHeader(instance, input, consumed) : std::nullopt;
        if (header) {
            if (!SameAt9Format(instance, *header) && (pcmOutputs.produced != 0 || ResamplerReady(instance, channels))) {
                if (pcmOutputs.produced == 0) result |= AJM_RESULT_NOT_ENOUGH_ROOM;
                break;
            }
            InitializeFromRiff(instance, *header);
            readConfiguration();
            consumed += header->bytes;
        } else if (instance.superframeRemaining == 0) {
            consumed += RiffDataOffset(input, consumed);
        }
        const std::size_t needed = instance.superframeRemaining == 0 ? superframeSize : instance.superframeRemaining;
        const bool roomForFrame = segmentEnded() || (Resampling(instance) ? pcmOutputs.Room() >= channels * sampleBytes : pcmOutputs.Room() >= EmittedSamples(instance, frameSamples) * channels * sampleBytes);
        // A PS4 reports which side ran out (probe runs of a title's ATRAC9 stream through libSceAjm's
        // builders): PARTIAL_INPUT when the input ran out, on a superframe boundary or not, with room
        // left; NOT_ENOUGH_ROOM when the room ran out with input left, after however many frames (and
        // with none decoded for a zero room); both (0x18) when the input ended just as the output
        // filled, which is every Wwise run job. A run without input (a format query) reports 0.
        // Resampled runs were not measured and keep the earlier rule: a trailing partial superframe is
        // partial input, a zero-output run is out of room.
        const bool measured = !Resampling(instance);
        if (input.size() - consumed < needed) {
            if (input.size() != consumed || (measured && !input.empty())) result |= AJM_RESULT_PARTIAL_INPUT;
            if (measured && !input.empty() && !roomForFrame) result |= AJM_RESULT_NOT_ENOUGH_ROOM;
            break;
        }
        if (!roomForFrame) {
            if (measured || (frames == 0 && pcmOutputs.produced == 0)) result |= AJM_RESULT_NOT_ENOUGH_ROOM;
            break;
        }
        if (instance.superframeRemaining == 0) {
            instance.superframeRemaining = static_cast<std::uint32_t>(superframeSize);
            instance.frameInSuperframe = 0;
        }
        int used = 0;
        superframe.resize(instance.superframeRemaining);
        input.Copy(consumed, superframe.data(), superframe.size());
        decodeStatus = DecodeAt9Frame(instance, superframe.data(), static_cast<int>(instance.superframeRemaining), pcm.data(), encoding, sampleBytes, &used);
        if (decodeStatus != 0 || used <= 0 || static_cast<std::uint32_t>(used) > instance.superframeRemaining) {
            result |= AJM_RESULT_INVALID_DATA;
            // The decoder tracks its position in the superframe; a fresh one starts the next superframe.
            ResetDecoder(instance);
            break;
        }
        consumed += static_cast<std::size_t>(used);
        instance.superframeRemaining -= static_cast<std::uint32_t>(used);
        if (++instance.frameInSuperframe == framesInSuperframe) {
            consumed += instance.superframeRemaining;
            instance.superframeRemaining = 0;
        }
        ++frames;

        EmitFrame(instance, pcmOutputs, pcm.data(), frameSamples, channels, sampleBytes);
        if (job.console && (job.flags & RUN_MULTIPLE_FRAMES) == 0) break;
        const bool nativeGapless = !job.console && (job.flags & RUN_MULTIPLE_FRAMES) != 0 && instance.gapless.totalSamples != 0;
        if (measured && nativeGapless && consumed == input.size() && instance.frameInSuperframe == framesInSuperframe && pcmOutputs.Room() >= frameSamples * channels * sampleBytes) break;
    }

    if (TraceEnabled()) {
        std::fprintf(stderr, "[ajm] instance %u run flags 0x%llx: %zu input bytes in %u buffers, %zu output bytes in %u buffers, sideband %llu bytes; superframe %d (%d frames), %d channels, %d samples/frame, %d Hz, config %02x %02x %02x %02x -> result 0x%x, decoder status 0x%x, %u frames, consumed %zu, produced %zu, total samples %llu, gapless total %u skip %u skipped %u, input",
                     job.instance, static_cast<unsigned long long>(job.flags), input.size(), job.inputCount, pcmOutputs.capacity, job.outputCount, static_cast<unsigned long long>(job.sidebandSize), instance.info.superframeSize, instance.info.framesInSuperframe, instance.info.channels, instance.info.frameSamples, instance.info.samplingRate,
                     instance.info.configData[0], instance.info.configData[1], instance.info.configData[2], instance.info.configData[3], static_cast<unsigned>(result), static_cast<unsigned>(decodeStatus), frames, consumed, pcmOutputs.produced, static_cast<unsigned long long>(instance.totalDecodedSamples), instance.gapless.totalSamples, instance.gapless.skipSamples, instance.gapless.skippedSamples);
        std::array<std::uint8_t, 16> first{};
        const std::size_t shown = std::min(consumed, first.size());
        input.Copy(0, first.data(), shown);
        for (std::size_t i = 0; i < shown; ++i) std::fprintf(stderr, " %02x", first[i]);
        std::fprintf(stderr, "\n");
    }
    pcmOutputs.Flush();
    WriteRunSideband(job, instance, result, consumed, pcmOutputs.produced, frames, CurrentFormat(instance));
}

struct Mp3Frame {
    std::size_t bytes;
    std::uint32_t channels;
    std::uint32_t samples;
    std::uint32_t sampleRate;
    std::uint32_t bitrate;
};

bool ParseMp3Frame(const std::uint8_t* data, std::size_t size, Mp3Frame& frame) {
    if (size < 4) return false;
    const std::uint32_t header = (std::uint32_t{data[0]} << 24u) | (std::uint32_t{data[1]} << 16u) | (std::uint32_t{data[2]} << 8u) | data[3];
    const auto version = (header >> 19u) & 3u;
    const auto layer = (header >> 17u) & 3u;
    const auto bitrateIndex = (header >> 12u) & 15u;
    const auto rateIndex = (header >> 10u) & 3u;
    if ((header & 0xFFE00000u) != 0xFFE00000u || version == 1 || layer != 1 || bitrateIndex == 0 || bitrateIndex == 15 || rateIndex == 3) return false;
    static constexpr std::uint32_t rates[4][3] = {{11025, 12000, 8000}, {0, 0, 0}, {22050, 24000, 16000}, {44100, 48000, 32000}};
    static constexpr std::uint32_t mpeg1Kbps[16] = {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0};
    static constexpr std::uint32_t mpeg2Kbps[16] = {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0};
    const bool mpeg1 = version == 3;
    frame.sampleRate = rates[version][rateIndex];
    frame.bitrate = (mpeg1 ? mpeg1Kbps : mpeg2Kbps)[bitrateIndex] * 1000u;
    frame.samples = mpeg1 ? 1152u : 576u;
    frame.channels = ((header >> 6u) & 3u) == 3u ? 1u : 2u;
    frame.bytes = (mpeg1 ? 144u : 72u) * frame.bitrate / frame.sampleRate + ((header >> 9u) & 1u);
    return true;
}

constexpr std::uint32_t MP3_OFL_NONE = 0;
constexpr std::uint32_t MP3_OFL_LAME = 1;
constexpr std::uint32_t MP3_OFL_VBRI = 2;
constexpr std::uint32_t MP3_OFL_FGH = 3;
constexpr std::uint32_t MP3_OFL_VBRI_AND_FGH = 4;

std::uint32_t ReadBigEndian(const std::uint8_t* data, std::size_t bytes) {
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < bytes; ++i) value = (value << 8u) | data[i];
    return value;
}

int ParseMp3Header(const std::uint8_t* stream, std::uint32_t streamSize, int parseOfl, AjmDecMp3ParseFrame* frame);

void ParseMp3Ofl(const std::uint8_t* stream, std::uint32_t streamSize, std::uint32_t header, AjmDecMp3ParseFrame* frame, int parseOfl) {
    const std::size_t end = std::min<std::size_t>(streamSize, frame->frame_size);
    const std::size_t sideInfoStart = 4 + (((header >> 16u) & 1u) == 0 ? 2u : 0u);
    if (end <= sideInfoStart) return;
    const std::size_t available = end - sideInfoStart;
    std::size_t bit = 0;
    const auto readBits = [&](std::uint32_t count) {
        std::uint32_t value = 0;
        for (std::uint32_t i = 0; i < count; ++i, ++bit) value = (value << 1u) | (bit / 8 < available ? (stream[sideInfoStart + bit / 8] >> (7 - bit % 8)) & 1u : 0u);
        return value;
    };
    const bool mpeg1 = ((header >> 19u) & 3u) == 3u;
    const bool mono = ((header >> 6u) & 3u) == 3u;
    bit += mpeg1 ? (mono ? 18 : 20) : (mono ? 9 : 10);
    std::uint32_t mainDataBits = 0;
    for (std::uint32_t granule = 0; granule < (mpeg1 ? 2u : 1u); ++granule) {
        for (std::uint32_t channel = 0; channel < frame->num_channels; ++channel) {
            mainDataBits += readBits(12);
            bit += mpeg1 ? 47 : 51;
        }
    }
    bit += mainDataBits;
    std::size_t at = sideInfoStart + std::min<std::size_t>((bit + 7) / 8, available);

    std::size_t tagAt = at;
    if (tagAt + 8 > end || (std::memcmp(stream + tagAt, "Xing", 4) != 0 && std::memcmp(stream + tagAt, "Info", 4) != 0)) {
        const std::size_t fixedOffset = mpeg1 ? (mono ? 21u : 36u) : (mono ? 13u : 21u);
        tagAt = 0;
        if (fixedOffset + 8 <= end && (std::memcmp(stream + fixedOffset, "Xing", 4) == 0 || std::memcmp(stream + fixedOffset, "Info", 4) == 0)) {
            tagAt = fixedOffset;
        }
    }

    if (tagAt != 0) {
        const std::uint8_t flags = stream[tagAt + 7];
        std::size_t field = tagAt + 8;
        std::uint32_t frames = 0;
        if (flags & 0x01u) {
            if (field + 4 > end) return;
            frames = ReadBigEndian(stream + field, 4);
            frame->num_frames = frames;
            field += 4;
        }
        if (flags & 0x02u) {
            field += 4;
            if (field > end) return;
        }
        if (flags & 0x04u) {
            field += 100;
            if (field > end) return;
        }
        if (flags & 0x08u) {
            field += 4;
            if (field > end) return;
        }
        if (field + 0x18 <= end && std::memcmp(stream + field, "LAME", 4) == 0) {
            const std::uint32_t delay = (std::uint32_t{stream[field + 0x15]} << 4u) | (stream[field + 0x16] >> 4u);
            const std::uint32_t padding = ((std::uint32_t{stream[field + 0x16]} & 0x0Fu) << 8u) | stream[field + 0x17];
            if ((flags & 0x01u) && frames > 0) {
                const std::uint64_t samples = std::uint64_t{frames} * frame->samples_per_channel;
                const std::uint64_t trimmed = std::uint64_t{delay} + padding;
                const std::uint64_t total = samples > trimmed ? samples - trimmed : 0;
                frame->total_samples = static_cast<std::uint32_t>(std::min<std::uint64_t>(total, UINT32_MAX));
            }
            frame->encoder_delay = frame->samples_per_channel + delay + 529;
            frame->ofl_type = MP3_OFL_LAME;
        }
        return;
    }

    const std::size_t vbriAt = end >= 40 && std::memcmp(stream + 36, "VBRI", 4) == 0 ? 36 : at;
    if (vbriAt + 26 <= end && std::memcmp(stream + vbriAt, "VBRI", 4) == 0) {
        frame->encoder_delay = ReadBigEndian(stream + vbriAt + 6, 2);
        frame->ofl_type = MP3_OFL_VBRI;
        if (parseOfl == 1 && frame->frame_size <= streamSize) {
            AjmDecMp3ParseFrame next{};
            if (ParseMp3Header(stream + frame->frame_size, streamSize - static_cast<std::uint32_t>(frame->frame_size), 2, &next) == 0 && next.ofl_type == MP3_OFL_FGH) {
                frame->encoder_delay += next.encoder_delay;
                frame->total_samples = next.total_samples;
                frame->ofl_type = MP3_OFL_VBRI_AND_FGH;
            }
        }
        return;
    }

    while (at + 9 < end && stream[at] != 0xB4u) ++at;
    if (at + 9 >= end) return;
    std::uint8_t crc = 0xFF;
    for (std::size_t i = 0; i < 9; ++i) {
        for (int shift = 7; shift >= 0; --shift) {
            const bool same = ((crc >> 7u) & 1u) == ((stream[at + i] >> shift) & 1u);
            crc = static_cast<std::uint8_t>(same ? (crc << 1u) ^ 0x45u : crc << 1u);
        }
    }
    if (stream[at + 9] == crc) {
        frame->encoder_delay = ReadBigEndian(stream + at + 1, 2);
        frame->total_samples = ReadBigEndian(stream + at + 3, 4);
        frame->ofl_type = MP3_OFL_FGH;
    }
}

int ParseMp3Header(const std::uint8_t* stream, std::uint32_t streamSize, int parseOfl, AjmDecMp3ParseFrame* frame) {
    if (!stream || streamSize < 4 || !frame) return SCE_AJM_ERROR_INVALID_PARAMETER;
    static constexpr std::uint32_t sampleRates[4][4] = {{11025, 12000, 8000, 0}, {0, 0, 0, 0}, {22050, 24000, 16000, 0}, {44100, 48000, 32000, 0}};
    static constexpr std::uint32_t kbps[4][16] = {
        {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 0, 0, 0, 0, 0, 0},
        {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
        {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0},
        {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0},
    };
    const std::uint32_t header = (std::uint32_t{stream[0]} << 24u) | (std::uint32_t{stream[1]} << 16u) | (std::uint32_t{stream[2]} << 8u) | stream[3];
    const std::uint32_t version = (header >> 19u) & 3u;
    const std::uint32_t layer = (header >> 17u) & 3u;
    const std::uint32_t sampleRate = sampleRates[version][(header >> 10u) & 3u];
    const std::uint32_t bitrate = kbps[version][(header >> 12u) & 15u] * 1000u;
    const bool valid = (header >> 21u) == 0x7FFu && layer == 1u && sampleRate != 0 && bitrate != 0;
    AJM_TRACE("[ajm] parse mp3 frame %02x %02x %02x %02x (%u bytes, parse ofl %d) -> %s, %u Hz, %u bps\n", stream[0], stream[1], stream[2], stream[3], streamSize, parseOfl, valid ? "ok" : "invalid", sampleRate, bitrate);
    if (!valid) return SCE_AJM_ERROR_INVALID_PARAMETER;
    const bool mpeg1 = version == 3;
    frame->frame_size = (mpeg1 ? 144u : 72u) * bitrate / sampleRate + ((header >> 9u) & 1u);
    frame->num_channels = ((header >> 6u) & 3u) == 3u ? 1u : 2u;
    frame->samples_per_channel = mpeg1 ? 1152u : 576u;
    frame->bitrate = bitrate;
    frame->sample_rate = sampleRate;
    frame->encoder_delay = 0;
    frame->num_frames = 0;
    frame->total_samples = 0;
    frame->ofl_type = MP3_OFL_NONE;
    if (parseOfl) ParseMp3Ofl(stream, streamSize, header, frame, parseOfl);
    return 0;
}

void OpenMp3(Instance& instance) {
    static const bool quiet = (av_log_set_level(TraceEnabled() ? AV_LOG_WARNING : AV_LOG_QUIET), true);
    (void)quiet;
    const AVCodec* codec = avcodec_find_decoder(AV_CODEC_ID_MP3);
    if (instance.mp3) avcodec_free_context(&instance.mp3);
    instance.mp3 = codec ? avcodec_alloc_context3(codec) : nullptr;
    if (!instance.mp3 || avcodec_open2(instance.mp3, codec, nullptr) < 0) throw std::runtime_error("AJM: cannot open the FFmpeg MP3 decoder");
}

void RunMp3(Instance& instance, const JobHeader& job, const AjmBuffer* inputs, const AjmBuffer* outputs) {
    const JobInput input(job, inputs);
    PcmOutputs pcmOutputs(outputs, job.outputCount);
    const auto encoding = PcmEncoding(instance);
    if (encoding > 2) throw std::runtime_error("AJM MP3: PCM encoding " + std::to_string(encoding) + " is not implemented");
    const std::size_t sampleBytes = encoding == 0 ? sizeof(std::int16_t) : sizeof(std::int32_t);
    EnsureFfmpegScratch(instance);
    PacketViewGuard packetGuard{instance.packet};
    std::vector<std::uint8_t>& pcm = instance.pcmScratch;
    std::vector<std::uint8_t>& frameBytes = instance.bitstreamScratch;

    std::int32_t result = 0;
    std::size_t consumed = 0;
    std::uint32_t frames = 0;
    if (Resampling(instance)) ResamplerProduce(instance, pcmOutputs, instance.mp3Channels, encoding, sampleBytes, true);
    while (consumed < input.size()) {
        const bool progressed = frames != 0 || pcmOutputs.produced != 0;
        if (progressed && pcmOutputs.Room() < sampleBytes) break;
        Mp3Frame frame{};
        std::array<std::uint8_t, 4> header{};
        const std::size_t headerBytes = std::min(header.size(), input.size() - consumed);
        if (headerBytes < header.size()) {
            result |= AJM_RESULT_PARTIAL_INPUT;
            break;
        }
        if (!input.TryCopy(consumed, header.data(), headerBytes)) {
            if (!progressed) throw std::runtime_error("AJM job input is unreadable");
            break;
        }
        if (!ParseMp3Frame(header.data(), headerBytes, frame)) {
            result |= AJM_RESULT_INVALID_DATA;
            break;
        }
        if (input.size() - consumed < frame.bytes) {
            result |= AJM_RESULT_PARTIAL_INPUT;
            break;
        }
        if (pcmOutputs.produced != 0 && (instance.mp3Channels != frame.channels || instance.mp3SampleRate != frame.sampleRate)) break;
        if (instance.resampler.head < instance.resampler.frames.size() && instance.mp3Channels != frame.channels) {
            if (ResamplerReady(instance, instance.mp3Channels)) {
                if (frames == 0 && pcmOutputs.produced == 0) result |= AJM_RESULT_NOT_ENOUGH_ROOM;
                break;
            }
            ClearResampler(instance);
        }
        const auto outputSamples = Resampling(instance) ? 1 : EmittedSamples(instance, frame.samples);
        if (pcmOutputs.Room() < outputSamples * frame.channels * sampleBytes) {
            if (frames == 0 && pcmOutputs.produced == 0) result |= AJM_RESULT_NOT_ENOUGH_ROOM;
            break;
        }
        frameBytes.resize(frame.bytes);
        if (!input.TryCopy(consumed, frameBytes.data(), frameBytes.size())) {
            if (!progressed) throw std::runtime_error("AJM job input is unreadable");
            break;
        }
        instance.packet->data = frameBytes.data();
        instance.packet->size = static_cast<int>(frame.bytes);
        if (avcodec_send_packet(instance.mp3, instance.packet) < 0) {
            result |= AJM_RESULT_INVALID_DATA;
            break;
        }
        consumed += frame.bytes;
        ++frames;
        instance.mp3Channels = frame.channels;
        instance.mp3SampleRate = frame.sampleRate;
        instance.mp3Bitrate = frame.bitrate;
        int status = 0;
        while ((status = avcodec_receive_frame(instance.mp3, instance.decoded)) == 0) {
            const auto format = static_cast<AVSampleFormat>(instance.decoded->format);
            if (format != AV_SAMPLE_FMT_FLTP && format != AV_SAMPLE_FMT_S16P) throw std::runtime_error("AJM MP3: FFmpeg sample format " + std::to_string(instance.decoded->format) + " is not converted");
            const auto channels = static_cast<std::size_t>(instance.decoded->ch_layout.nb_channels);
            const auto samples = static_cast<std::size_t>(instance.decoded->nb_samples);
            pcm.resize(samples * channels * sampleBytes);
            ConvertPlanarToInterleaved(instance.decoded->extended_data, format, samples, channels, encoding, pcm.data());
            EmitFrame(instance, pcmOutputs, pcm.data(), samples, channels, sampleBytes);
            av_frame_unref(instance.decoded);
        }
        if (status != AVERROR(EAGAIN)) {
            result |= AJM_RESULT_INVALID_DATA;
            break;
        }
        if ((job.console || job.kind == JobKind::RunSingleFrame) && (job.flags & RUN_MULTIPLE_FRAMES) == 0) break;
    }
    if (consumed == input.size() && frames == 0 && pcmOutputs.produced == 0 && result == 0) result |= AJM_RESULT_PARTIAL_INPUT;

    AJM_TRACE("[ajm] instance %u mp3 run flags 0x%llx: %zu input bytes, %zu output bytes -> result 0x%x, %u frames, consumed %zu, produced %zu, %u channels, %u Hz, %u bps, total samples %llu\n", job.instance, static_cast<unsigned long long>(job.flags), input.size(), pcmOutputs.capacity, static_cast<unsigned>(result), frames, consumed, pcmOutputs.produced,
              instance.mp3Channels, instance.mp3SampleRate, instance.mp3Bitrate, static_cast<unsigned long long>(instance.totalDecodedSamples));
    pcmOutputs.Flush();
    WriteRunSideband(job, instance, result, consumed, pcmOutputs.produced, frames, CurrentFormat(instance));
}
void OpenOpus(Instance& instance) {
    static constexpr std::uint8_t surroundStreams[8] = {1, 1, 2, 2, 3, 4, 4, 5};
    static constexpr std::uint8_t surroundCoupled[8] = {0, 1, 1, 2, 2, 2, 3, 3};
    static constexpr std::uint8_t surroundMapping[8][8] = {
        {0}, {0, 1}, {0, 1, 2}, {0, 1, 2, 3},
        {0, 1, 4, 2, 3}, {0, 1, 4, 5, 2, 3},
        {0, 1, 4, 6, 5, 2, 3}, {0, 1, 6, 7, 4, 5, 2, 3}
    };
    static constexpr std::uint8_t identityMapping[8] = {0, 1, 2, 3, 4, 5, 6, 7};
    const std::uint32_t channels = instance.opusChannels;
    std::uint32_t streams = 1;
    std::uint32_t coupled = channels - 1;
    const std::uint8_t* mapping = identityMapping;
    if (instance.opusMappingFamily == 255 && channels > 1) {
        streams = instance.opusStreams;
        coupled = instance.opusCoupled;
    } else if (instance.opusMappingFamily == 1) {
        streams = surroundStreams[channels - 1];
        coupled = surroundCoupled[channels - 1];
        mapping = surroundMapping[channels - 1];
    }
    if (instance.opus) opus_multistream_decoder_destroy(instance.opus);
    int error = OPUS_OK;
    instance.opus = opus_multistream_decoder_create(48000, static_cast<int>(channels), static_cast<int>(streams), static_cast<int>(coupled), mapping, &error);
    if (!instance.opus) throw std::runtime_error(std::string("AJM: cannot create the libopus decoder: ") + opus_strerror(error));
}
std::size_t OpusPacketSamples(const std::uint8_t* packet, std::size_t size) {
    if (size < 1) return 0;
    const std::uint32_t config = packet[0] >> 3u;
    std::size_t frameSamples = 0;
    if (config < 12) frameSamples = (config & 3u) == 0 ? 480 : (config & 3u) == 1 ? 960 : (config & 3u) == 2 ? 1920 : 2880;
    else if (config < 16) frameSamples = (config & 1u) == 0 ? 480 : 960;
    else frameSamples = std::size_t{120} << (config & 3u);
    std::size_t frames = 0;
    switch (packet[0] & 3u) {
    case 0: frames = 1; break;
    case 1:
    case 2: frames = 2; break;
    default:
        if (size < 2) return 0;
        frames = packet[1] & 0x3fu;
        break;
    }
    return frames * frameSamples;
}

std::size_t OpusLength(const std::uint8_t* data, std::size_t size, std::size_t& at) {
    if (at >= size) return SIZE_MAX;
    const std::size_t first = data[at++];
    if (first < 252) return first;
    if (at >= size) return SIZE_MAX;
    return first + 4u * data[at++];
}

std::size_t OpusSelfDelimitedBytes(const std::uint8_t* data, std::size_t size) {
    if (size < 1) return SIZE_MAX;
    const std::uint32_t code = data[0] & 3u;
    std::size_t at = 1;
    if (code == 0) {
        const std::size_t frame = OpusLength(data, size, at);
        return frame == SIZE_MAX ? SIZE_MAX : at + frame;
    }
    if (code == 1) {
        const std::size_t frame = OpusLength(data, size, at);
        return frame == SIZE_MAX ? SIZE_MAX : at + 2 * frame;
    }
    if (code == 2) {
        const std::size_t first = OpusLength(data, size, at);
        const std::size_t second = OpusLength(data, size, at);
        return first == SIZE_MAX || second == SIZE_MAX ? SIZE_MAX : at + first + second;
    }
    if (at >= size) return SIZE_MAX;
    const std::uint8_t count = data[at++];
    const std::size_t frames = count & 0x3fu;
    if (frames == 0) return SIZE_MAX;
    std::size_t padding = 0;
    if ((count & 0x40u) != 0) {
        for (;;) {
            if (at >= size) return SIZE_MAX;
            const std::uint8_t value = data[at++];
            padding += value == 255 ? 254 : value;
            if (value != 255) break;
        }
    }
    std::size_t total = 0;
    if ((count & 0x80u) != 0) {
        for (std::size_t frame = 0; frame < frames; ++frame) {
            const std::size_t bytes = OpusLength(data, size, at);
            if (bytes == SIZE_MAX) return SIZE_MAX;
            total += bytes;
        }
    } else {
        const std::size_t bytes = OpusLength(data, size, at);
        if (bytes == SIZE_MAX) return SIZE_MAX;
        total = bytes * frames;
    }
    return at + total + padding;
}

std::optional<std::uint32_t> UniqueOpusStreamCount(const std::uint8_t* data, std::size_t size, std::uint32_t channels) {
    const std::size_t samples = OpusPacketSamples(data, size);
    if (samples == 0 || samples > 5760) return std::nullopt;
    std::optional<std::uint32_t> count;
    for (std::uint32_t streams = 1; streams <= channels; ++streams) {
        if (OpusPacketSamples(data, size) != samples) break;
        if (streams * 2 >= channels) {
            opus_int16 lengths[48];
            if (opus_packet_parse(data, static_cast<opus_int32>(size), nullptr, nullptr, lengths, nullptr) > 0) {
                if (count) return std::nullopt;
                count = streams;
            }
        }
        const std::size_t bytes = OpusSelfDelimitedBytes(data, size);
        if (bytes >= size) break;
        data += bytes;
        size -= bytes;
    }
    return count;
}

void OpenOpusFromPacket(Instance& instance, const std::uint8_t* data, std::size_t size) {
    std::uint32_t streams = 0;
    std::uint32_t coupled = 0;
    std::size_t offset = 0;
    while (offset < size) {
        if ((data[offset] & 0x04u) != 0) ++coupled;
        ++streams;
        const std::uint32_t channels = coupled * 2 + (streams - coupled);
        if (channels >= instance.opusChannels) break;
        const std::size_t bytes = OpusSelfDelimitedBytes(data + offset, size - offset);
        if (bytes == SIZE_MAX || bytes >= size - offset) break;
        offset += bytes;
    }
    if (const auto count = UniqueOpusStreamCount(data, size, instance.opusChannels)) {
        streams = *count;
        coupled = instance.opusChannels - streams;
    }
    if (coupled * 2 + (streams - coupled) != instance.opusChannels) throw std::runtime_error("AJM Opus: a mapping family 255 packet's " + std::to_string(streams) + " streams (" + std::to_string(coupled) + " stereo) do not make its " + std::to_string(instance.opusChannels) + " channels");
    instance.opusStreams = streams;
    instance.opusCoupled = coupled;
    instance.opusLayoutPending = false;
    OpenOpus(instance);
}

template <std::uint32_t Encoding>
void ResamplePcmInput(const std::uint8_t* inputData, std::size_t frames, std::size_t channels, double ratio, std::size_t outputFrames, std::size_t sampleBytes, PcmOutputs& pcmOutputs) {
    const std::size_t frameBytes = channels * sampleBytes;
    std::array<std::uint8_t, 4096> stackChunk{};
    std::vector<std::uint8_t> overflow;
    std::uint8_t* chunkPtr = stackChunk.data();
    std::size_t chunkCapacity = (stackChunk.size() / frameBytes) * frameBytes;
    if (chunkCapacity == 0) {
        overflow.resize(frameBytes);
        chunkPtr = overflow.data();
        chunkCapacity = frameBytes;
    }
    const auto sample = [&](std::size_t index, std::size_t channel) {
        std::int16_t v = 0;
        std::memcpy(&v, inputData + (std::min(index, frames - 1) * channels + channel) * sizeof(std::int16_t), sizeof(v));
        return v / 32768.0;
    };
    std::size_t buffered = 0;
    for (std::size_t output = 0; output < outputFrames; ++output) {
        const double position = static_cast<double>(output) * ratio;
        const auto index = static_cast<std::size_t>(position);
        const double t = position - static_cast<double>(index);
        std::uint8_t* frameOut = chunkPtr + buffered;
        for (std::size_t channel = 0; channel < channels; ++channel) {
            const double value = CatmullRom(sample(index == 0 ? 0 : index - 1, channel), sample(index, channel), sample(index + 1, channel), sample(index + 2, channel), t);
            StorePcmEncoded<Encoding>(value, frameOut + channel * sampleBytes);
        }
        buffered += frameBytes;
        if (buffered >= chunkCapacity) {
            pcmOutputs.Emit(chunkPtr, buffered);
            buffered = 0;
        }
    }
    if (buffered > 0) pcmOutputs.Emit(chunkPtr, buffered);
}

void RunPcm(Instance& instance, const JobHeader& job, const AjmBuffer* inputs, const AjmBuffer* outputs) {
    if (job.flags & ~SIDEBAND_STREAM) NotImplemented_nid_no_patch("AJM codec 23 run with flags other than SIDEBAND_STREAM");
    const auto encoding = PcmEncoding(instance);
    if (encoding > 2) throw std::runtime_error("AJM codec 23: PCM encoding " + std::to_string(encoding) + " is not implemented");
    if (instance.resampler.change != 0.0f) NotImplemented_nid_no_patch("AJM codec 23 run with a resample ratio change per sample");
    if (instance.gapless.totalSamples != 0 || instance.gapless.skipSamples != 0) NotImplemented_nid_no_patch("AJM codec 23 run with gapless decode counts");
    if (instance.pcmResampled) NotImplemented_nid_no_patch("AJM codec 23 run after a resampled run without an initialize or context clear in between");
    const JobInput input(job, inputs);
    PcmOutputs pcmOutputs(outputs, job.outputCount);
    const std::size_t channels = instance.pcmChannels;
    const std::size_t inputFrameBytes = channels * sizeof(std::int16_t);
    const std::size_t sampleBytes = encoding == 0 ? sizeof(std::int16_t) : sizeof(std::int32_t);
    if (input.empty()) NotImplemented_nid_no_patch("AJM codec 23 run with an empty input");
    if (input.size() % inputFrameBytes != 0) NotImplemented_nid_no_patch("AJM codec 23 run with an input that is not a whole number of frames");
    const std::size_t frames = input.size() / inputFrameBytes;
    const double ratio = instance.resampler.ratio;
    const std::size_t room = pcmOutputs.Room() / (channels * sampleBytes);
    std::size_t outputFrames = 0;
    if (ratio == 1.0) {
        if (room < frames) NotImplemented_nid_no_patch("AJM codec 23 run whose output cannot hold the whole resampled input");
    } else {
        while (outputFrames < room && static_cast<double>(outputFrames) * ratio < static_cast<double>(frames)) ++outputFrames;
        if (static_cast<double>(outputFrames) * ratio < static_cast<double>(frames)) NotImplemented_nid_no_patch("AJM codec 23 run whose output cannot hold the whole resampled input");
    }
    instance.bitstreamScratch.resize(input.size());
    input.Copy(0, instance.bitstreamScratch.data(), instance.bitstreamScratch.size());
    const std::uint8_t* inputData = instance.bitstreamScratch.data();
    if (ratio == 1.0) {
        if (encoding == 0) {
            pcmOutputs.Emit(inputData, frames * inputFrameBytes);
        } else {
            const std::size_t totalSamples = frames * channels;
            instance.pcmScratch.resize(totalSamples * sampleBytes);
            auto* out = instance.pcmScratch.data();
            if (encoding == 1) {
                for (std::size_t i = 0; i < totalSamples; ++i) {
                    std::int16_t v = 0;
                    std::memcpy(&v, inputData + i * sizeof(std::int16_t), sizeof(v));
                    const auto converted = static_cast<std::int32_t>(static_cast<std::int64_t>(v) * 65536);
                    std::memcpy(out + i * sizeof(std::int32_t), &converted, sizeof(converted));
                }
            } else {
                for (std::size_t i = 0; i < totalSamples; ++i) {
                    std::int16_t v = 0;
                    std::memcpy(&v, inputData + i * sizeof(std::int16_t), sizeof(v));
                    const float converted = static_cast<float>(v / 32768.0);
                    std::memcpy(out + i * sizeof(float), &converted, sizeof(converted));
                }
            }
            pcmOutputs.Emit(out, totalSamples * sampleBytes);
        }
    } else {
        if (encoding == 0) {
            ResamplePcmInput<0>(inputData, frames, channels, ratio, outputFrames, sampleBytes, pcmOutputs);
        } else if (encoding == 1) {
            ResamplePcmInput<1>(inputData, frames, channels, ratio, outputFrames, sampleBytes, pcmOutputs);
        } else {
            ResamplePcmInput<2>(inputData, frames, channels, ratio, outputFrames, sampleBytes, pcmOutputs);
        }
    }
    pcmOutputs.Flush();
    if (ratio != 1.0) instance.pcmResampled = true;
    instance.totalDecodedSamples += frames;
    AJM_TRACE("[ajm] instance %u pcm run flags 0x%llx: %zu input bytes consumed, %zu output bytes, ratio %f -> produced %zu, %zu channels, total samples %llu\n", job.instance, static_cast<unsigned long long>(job.flags), input.size(), pcmOutputs.capacity, ratio, pcmOutputs.produced, channels, static_cast<unsigned long long>(instance.totalDecodedSamples));
    WriteRunSideband(job, instance, 0, input.size(), pcmOutputs.produced, 1, CurrentFormat(instance));
}

template <std::uint32_t Encoding>
void StoreInterleavedFloatPcmLoop(const float* src, std::size_t totalValues, std::uint8_t* pcm) {
    const std::size_t sampleBytes = Encoding == 0 ? sizeof(std::int16_t) : sizeof(std::int32_t);
    for (std::size_t index = 0; index < totalValues; ++index) {
        StorePcmEncoded<Encoding>(src[index], pcm);
        pcm += sampleBytes;
    }
}

void StoreInterleavedFloatPcm(const float* src, std::size_t totalValues, std::uint32_t encoding, std::uint8_t* pcm) {
    if (encoding == 0) StoreInterleavedFloatPcmLoop<0>(src, totalValues, pcm);
    else if (encoding == 1) StoreInterleavedFloatPcmLoop<1>(src, totalValues, pcm);
    else StoreInterleavedFloatPcmLoop<2>(src, totalValues, pcm);
}

void RunOpus(Instance& instance, const JobHeader& job, const AjmBuffer* inputs, const AjmBuffer* outputs) {
    const JobInput input(job, inputs);
    PcmOutputs pcmOutputs(outputs, job.outputCount);
    const auto encoding = PcmEncoding(instance);
    if (encoding > 2) throw std::runtime_error("AJM Opus: PCM encoding " + std::to_string(encoding) + " is not implemented");
    const std::size_t sampleBytes = encoding == 0 ? sizeof(std::int16_t) : sizeof(std::int32_t);
    std::vector<std::uint8_t>& packetBytes = instance.bitstreamScratch;
    std::vector<float>& decoded = instance.opusDecodeScratch;
    std::vector<std::uint8_t>& pcm = instance.pcmScratch;
    const std::size_t channels = instance.opusChannels;

    std::int32_t result = 0;
    std::size_t consumed = 0;
    std::uint32_t frames = 0;
    const std::size_t frameBytes = channels * sampleBytes;
    if (Resampling(instance) && !instance.opusPending.empty()) {
        const std::size_t valueCount = instance.opusPending.size() / sampleBytes;
        instance.resampleScratch.resize(valueCount);
        for (std::size_t index = 0; index < valueCount; ++index) instance.resampleScratch[index] = PcmValue(instance.opusPending.data() + index * sampleBytes, encoding);
        ResamplerPush(instance, instance.resampleScratch.data(), valueCount / channels, channels);
        instance.opusPending.clear();
    }
    if (Resampling(instance)) ResamplerProduce(instance, pcmOutputs, channels, encoding, sampleBytes, true);
    if (!instance.opusPending.empty()) {
        const std::size_t bytes = std::min(instance.opusPending.size(), pcmOutputs.Room() / frameBytes * frameBytes);
        const std::size_t writtenBefore = pcmOutputs.written;
        pcmOutputs.Emit(instance.opusPending.data(), bytes);
        const auto dropWritten = [&] { instance.opusPending.erase(instance.opusPending.begin(), instance.opusPending.begin() + static_cast<std::ptrdiff_t>(pcmOutputs.written - writtenBefore)); };
        try {
            pcmOutputs.Flush();
        } catch (...) {
            dropWritten();
            throw;
        }
        dropWritten();
        if (pcmOutputs.produced == 0 && !input.empty()) result |= AJM_RESULT_NOT_ENOUGH_ROOM;
    }
    while (consumed < input.size() && instance.opusPending.empty()) {
        const bool progressed = frames != 0 || pcmOutputs.produced != 0;
        if (progressed && pcmOutputs.Room() < frameBytes) break;
        if (input.size() - consumed < 2) {
            result |= AJM_RESULT_PARTIAL_INPUT;
            break;
        }
        std::array<std::uint8_t, 2> length{};
        input.Copy(consumed, length.data(), length.size());
        const std::size_t bytes = length[0] | (std::size_t{length[1]} << 8u);
        if (input.size() - consumed - 2 < bytes) {
            result |= AJM_RESULT_PARTIAL_INPUT;
            break;
        }
        packetBytes.resize(bytes);
        if (!input.TryCopy(consumed + 2, packetBytes.data(), bytes)) {
            result |= AJM_RESULT_INVALID_DATA;
            break;
        }
        const auto* data = packetBytes.data();
        const std::size_t samples = OpusPacketSamples(data, bytes);
        if (bytes == 0 || samples == 0 || samples > 5760) {
            result |= AJM_RESULT_INVALID_DATA;
            break;
        }
        if (pcmOutputs.Room() < frameBytes) {
            result |= AJM_RESULT_NOT_ENOUGH_ROOM;
            break;
        }
        if (instance.opusLayoutPending) OpenOpusFromPacket(instance, data, bytes);
        decoded.resize(samples * channels);
        const int decodedSamples = opus_multistream_decode_float(instance.opus, data, static_cast<opus_int32>(bytes), decoded.data(), static_cast<int>(samples), 0);
        if (decodedSamples < 0) {
            result |= AJM_RESULT_INVALID_DATA;
            break;
        }
        consumed += 2 + bytes;
        ++frames;
        if (encoding == 0) {
            instance.opusSoftClipMemory.resize(channels);
            opus_pcm_soft_clip(decoded.data(), decodedSamples, static_cast<int>(channels), instance.opusSoftClipMemory.data());
        }
        std::size_t first = 0;
        std::size_t count = static_cast<std::size_t>(decodedSamples);
        if (instance.gapless.skippedSamples < instance.gapless.skipSamples) {
            const std::size_t skip = std::min<std::size_t>(count, instance.gapless.skipSamples - instance.gapless.skippedSamples);
            instance.gapless.skippedSamples = static_cast<std::uint16_t>(instance.gapless.skippedSamples + skip);
            first += skip;
            count -= skip;
        }
        if (instance.gapless.totalSamples != 0) {
            const std::uint64_t remaining = instance.gapless.totalSamples > instance.segmentSamples ? instance.gapless.totalSamples - instance.segmentSamples : 0;
            count = static_cast<std::size_t>(std::min<std::uint64_t>(count, remaining));
        }
        instance.segmentSamples += count;
        instance.totalDecodedSamples += count;
        const float* active = decoded.data() + first * channels;
        const std::size_t totalValues = count * channels;
        if (Resampling(instance)) {
            instance.resampleScratch.resize(totalValues);
            double* values = instance.resampleScratch.data();
            for (std::size_t index = 0; index < totalValues; ++index) values[index] = active[index];
            ResamplerPush(instance, values, count, channels);
            ResamplerProduce(instance, pcmOutputs, channels, encoding, sampleBytes);
        } else {
            pcm.resize(count * frameBytes);
            StoreInterleavedFloatPcm(active, totalValues, encoding, pcm.data());
            const std::size_t fits = std::min(pcm.size(), pcmOutputs.Room() / frameBytes * frameBytes);
            pcmOutputs.Emit(pcm.data(), fits);
            instance.opusPending.insert(instance.opusPending.end(), pcm.begin() + static_cast<std::ptrdiff_t>(fits), pcm.end());
        }
        if ((job.console || job.kind == JobKind::RunSingleFrame || Resampling(instance)) && (job.flags & RUN_MULTIPLE_FRAMES) == 0) break;
    }
    if (consumed == input.size() && frames == 0 && pcmOutputs.produced == 0 && result == 0) result |= AJM_RESULT_PARTIAL_INPUT;

    AJM_TRACE("[ajm] instance %u opus run flags 0x%llx: %zu input bytes, %zu output bytes -> result 0x%x, %u frames, consumed %zu, produced %zu, total samples %llu\n", job.instance, static_cast<unsigned long long>(job.flags), input.size(), pcmOutputs.capacity, static_cast<unsigned>(result), frames, consumed, pcmOutputs.produced, static_cast<unsigned long long>(instance.totalDecodedSamples));
    pcmOutputs.Flush();
    WriteRunSideband(job, instance, result, consumed, pcmOutputs.produced, frames, CurrentFormat(instance));
}

std::uint32_t InstanceChannels(const Instance& instance) {
    return static_cast<std::uint32_t>((instance.flags >> 3u) & 0xFu);
}

std::uint32_t AacRawChannels(const Instance& instance) {
    const std::uint32_t channels = InstanceChannels(instance);
    return channels == 0 ? 2 : channels;
}

std::uint32_t AacDelayFrames(const Instance& instance) {
    return (instance.flags & M4AAC_ENABLE_NONDELAY_OUTPUT) ? 0 : M4AAC_DELAY_FRAMES;
}

void OpenAac(Instance& instance) {
    static const bool quiet = (av_log_set_level(TraceEnabled() ? AV_LOG_WARNING : AV_LOG_QUIET), true);
    (void)quiet;
    const AVCodec* codec = avcodec_find_decoder(AV_CODEC_ID_AAC);
    std::unique_ptr<AVCodecContext, void (*)(AVCodecContext*)> context(codec ? avcodec_alloc_context3(codec) : nullptr, [](AVCodecContext* c) { avcodec_free_context(&c); });
    if (!context) throw std::runtime_error("AJM: cannot allocate the FFmpeg AAC decoder");
    if (instance.aacConfig == M4AAC_CONFIG_RAW) {
        const std::uint32_t config = (2u << 11u) | (instance.aacFrequencyIndex << 7u) | (AacRawChannels(instance) << 3u);
        context->extradata = static_cast<std::uint8_t*>(av_mallocz(2 + AV_INPUT_BUFFER_PADDING_SIZE));
        if (!context->extradata) throw std::bad_alloc();
        context->extradata[0] = static_cast<std::uint8_t>(config >> 8u);
        context->extradata[1] = static_cast<std::uint8_t>(config);
        context->extradata_size = 2;
    }
    if (avcodec_open2(context.get(), codec, nullptr) < 0) throw std::runtime_error("AJM: cannot open the FFmpeg AAC decoder");
    if (instance.aac) avcodec_free_context(&instance.aac);
    instance.aac = context.release();
}

std::int32_t InitializeAac(Instance& instance, const std::uint8_t* parameters, std::uint64_t size) {
    if (size < 8) return AJM_RESULT_INVALID_PARAMETER;
    std::uint32_t config = 0;
    std::uint32_t frequencyIndex = 0;
    std::memcpy(&config, parameters, sizeof(config));
    std::memcpy(&frequencyIndex, parameters + 4, sizeof(frequencyIndex));
    if (config != M4AAC_CONFIG_ADTS && config != M4AAC_CONFIG_RAW) return AJM_RESULT_INVALID_PARAMETER;
    if (config == M4AAC_CONFIG_RAW && frequencyIndex >= 12) return AJM_RESULT_INVALID_PARAMETER;
    const std::uint32_t rawChannels = AacRawChannels(instance);
    if (config == M4AAC_CONFIG_RAW && (rawChannels < 1 || rawChannels > 6)) throw std::runtime_error("AJM M4AAC: raw initialization of an instance created for " + std::to_string(rawChannels) + " channels is not implemented (only 1 through 6)");
    instance.aacConfig = config;
    instance.aacFrequencyIndex = frequencyIndex;
    OpenAac(instance);
    instance.aacChannels = 0;
    instance.aacSampleRate = 0;
    instance.aacBitrate = 0;
    instance.aacFrameSamples = 0;
    instance.aacHeaac = false;
    instance.aacDelayFrames = AacDelayFrames(instance);
    instance.initialized = true;
    instance.totalDecodedSamples = 0;
    instance.segmentSamples = 0;
    instance.gapless = {};
    return 0;
}

struct AdtsHeader {
    std::size_t frameBytes;
    std::uint32_t profile;
    std::uint32_t frequencyIndex;
    std::uint32_t channelConfig;
    std::uint32_t rawBlocks;
};

constexpr std::size_t ADTS_HEADER_BYTES = 7;

bool ParseAdtsHeader(const std::uint8_t* data, AdtsHeader& header) {
    if (data[0] != 0xFFu || (data[1] & 0xF6u) != 0xF0u) return false;
    header.profile = data[2] >> 6u;
    header.frequencyIndex = (data[2] >> 2u) & 0xFu;
    header.channelConfig = ((data[2] & 1u) << 2u) | (data[3] >> 6u);
    header.frameBytes = ((std::size_t{data[3]} & 3u) << 11u) | (std::size_t{data[4]} << 3u) | (data[5] >> 5u);
    header.rawBlocks = data[6] & 3u;
    return header.frameBytes >= ((data[1] & 1u) ? ADTS_HEADER_BYTES : ADTS_HEADER_BYTES + 2);
}

bool AacLayoutImplemented(const AVChannelLayout& layout) {
    const AVChannelLayout mono = AV_CHANNEL_LAYOUT_MONO;
    const AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
    const AVChannelLayout three = AV_CHANNEL_LAYOUT_SURROUND;
    const AVChannelLayout four = AV_CHANNEL_LAYOUT_4POINT0;
    const AVChannelLayout five = AV_CHANNEL_LAYOUT_5POINT0_BACK;
    const AVChannelLayout surround = AV_CHANNEL_LAYOUT_5POINT1_BACK;
    return av_channel_layout_compare(&layout, &mono) == 0 || av_channel_layout_compare(&layout, &stereo) == 0 || av_channel_layout_compare(&layout, &three) == 0 || av_channel_layout_compare(&layout, &four) == 0 || av_channel_layout_compare(&layout, &five) == 0 || av_channel_layout_compare(&layout, &surround) == 0;
}

std::size_t AdtsFrameBytes(const Instance& instance, const std::uint8_t* data) {
    AdtsHeader header{};
    if (!ParseAdtsHeader(data, header)) throw std::runtime_error("AJM M4AAC: the input at the consumed offset is not an ADTS frame header (resynchronization is not implemented)");
    if (header.profile != 1) throw std::runtime_error("AJM M4AAC: ADTS profile " + std::to_string(header.profile) + " is not implemented (only AAC LC)");
    if (header.rawBlocks != 0) throw std::runtime_error("AJM M4AAC: ADTS frames with more than one raw data block are not implemented");
    if (header.frequencyIndex >= 12) throw std::runtime_error("AJM M4AAC: ADTS sampling frequency index " + std::to_string(header.frequencyIndex) + " is not implemented");
    if (header.channelConfig < 1 || header.channelConfig > 6) throw std::runtime_error("AJM M4AAC: ADTS channel configuration " + std::to_string(header.channelConfig) + " is not implemented (only 1 through 6)");
    const std::uint32_t limit = InstanceChannels(instance);
    if (limit != 0 && header.channelConfig > limit) throw std::runtime_error("AJM M4AAC: an ADTS stream of " + std::to_string(header.channelConfig) + " channels on an instance created for " + std::to_string(limit) + " is not implemented");
    return header.frameBytes;
}

void RunAac(Instance& instance, const JobHeader& job, const AjmBuffer* inputs, const AjmBuffer* outputs) {
    const bool raw = instance.aacConfig == M4AAC_CONFIG_RAW;
    if (raw && (job.flags & RUN_MULTIPLE_FRAMES)) throw std::runtime_error("AJM M4AAC: RUN_MULTIPLE_FRAMES on raw input is not implemented (a raw access unit carries no length)");
    const JobInput input(job, inputs);
    PcmOutputs pcmOutputs(outputs, job.outputCount);
    const auto encoding = PcmEncoding(instance);
    if (encoding > 2) throw std::runtime_error("AJM M4AAC: PCM encoding " + std::to_string(encoding) + " is not implemented");
    if (job.flags & SIDEBAND_FORMAT) {
        static_cast<void>(CurrentFormat(instance));
        if (raw && !input.empty() && (AacRawChannels(instance) == 3 || AacRawChannels(instance) == 5)) NotImplemented_nid_no_patch("AJM M4AAC format with an unknown three- or five-channel speaker mask");
        for (std::size_t offset = 0; !raw && input.size() - offset >= ADTS_HEADER_BYTES;) {
            AdtsHeader header{};
            std::array<std::uint8_t, ADTS_HEADER_BYTES> headerBytes{};
            input.Copy(offset, headerBytes.data(), headerBytes.size());
            if (!ParseAdtsHeader(headerBytes.data(), header) || header.frameBytes > input.size() - offset) break;
            if (header.channelConfig == 3 || header.channelConfig == 5) NotImplemented_nid_no_patch("AJM M4AAC format with an unknown three- or five-channel speaker mask");
            if ((job.flags & RUN_MULTIPLE_FRAMES) == 0) break;
            offset += header.frameBytes;
        }
    }
    const std::size_t sampleBytes = encoding == 0 ? sizeof(std::int16_t) : sizeof(std::int32_t);
    EnsureFfmpegScratch(instance);
    PacketViewGuard packetGuard{instance.packet};
    std::vector<std::uint8_t>& bitstream = instance.bitstreamScratch;
    std::vector<std::uint8_t>& pcm = instance.pcmScratch;

    std::int32_t result = 0;
    std::size_t consumed = 0;
    std::uint32_t frames = 0;
    if (Resampling(instance)) ResamplerProduce(instance, pcmOutputs, instance.aacChannels, encoding, sampleBytes, true);
    while (consumed < input.size()) {
        const std::size_t available = input.size() - consumed;
        if (!raw && available < ADTS_HEADER_BYTES) {
            result |= AJM_RESULT_PARTIAL_INPUT;
            break;
        }
        std::array<std::uint8_t, ADTS_HEADER_BYTES> header{};
        if (!raw) input.Copy(consumed, header.data(), header.size());
        const std::size_t frameBytes = raw ? available : AdtsFrameBytes(instance, header.data());
        if (available < frameBytes) {
            result |= AJM_RESULT_PARTIAL_INPUT;
            break;
        }
        const std::size_t frameChannelBytes = instance.aacChannels * sampleBytes;
        const bool lengthUnknown = instance.aacFrameSamples == 0;
        if (!lengthUnknown && pcmOutputs.Room() < (Resampling(instance) ? frameChannelBytes : EmittedSamples(instance, instance.aacFrameSamples) * frameChannelBytes)) {
            if (frames == 0 && pcmOutputs.produced == 0) result |= AJM_RESULT_NOT_ENOUGH_ROOM;
            break;
        }
        bitstream.resize(frameBytes + AV_INPUT_BUFFER_PADDING_SIZE);
        std::memset(bitstream.data() + frameBytes, 0, AV_INPUT_BUFFER_PADDING_SIZE);
        input.Copy(consumed, bitstream.data(), frameBytes);
        instance.packet->data = bitstream.data();
        instance.packet->size = static_cast<int>(frameBytes);
        int status = avcodec_send_packet(instance.aac, instance.packet);
        std::size_t received = 0;
        bool noRoomForFirstFrame = false;
        while (status >= 0 && (status = avcodec_receive_frame(instance.aac, instance.decoded)) == 0) {
            if (++received > 1) throw std::runtime_error("AJM M4AAC: one input frame decoded to more than one output frame (raw input holding several access units is not implemented)");
            const auto format = static_cast<AVSampleFormat>(instance.decoded->format);
            if (format != AV_SAMPLE_FMT_FLTP) throw std::runtime_error("AJM M4AAC: FFmpeg sample format " + std::to_string(instance.decoded->format) + " is not converted");
            if (!AacLayoutImplemented(instance.decoded->ch_layout)) throw std::runtime_error("AJM M4AAC: decoded channel layout is not implemented");
            const bool heaac = instance.aac->profile == AV_PROFILE_AAC_HE || instance.aac->profile == AV_PROFILE_AAC_HE_V2;
            if (heaac && (instance.flags & M4AAC_ENABLE_SBR_DECODE) == 0) throw std::runtime_error("AJM M4AAC: an HE-AAC (SBR or PS) stream on an instance without ENABLE_SBR_DECODE is not implemented");
            const auto channels = static_cast<std::size_t>(instance.decoded->ch_layout.nb_channels);
            const auto samples = static_cast<std::size_t>(instance.decoded->nb_samples);
            instance.aacChannels = static_cast<std::uint32_t>(channels);
            instance.aacSampleRate = static_cast<std::uint32_t>(instance.decoded->sample_rate);
            instance.aacFrameSamples = static_cast<std::uint32_t>(samples);
            instance.aacHeaac = heaac;
            instance.aacBitrate = samples == 0 ? 0 : static_cast<std::uint32_t>(std::uint64_t{frameBytes} * 8u * instance.aacSampleRate / samples);
            if (instance.aacDelayFrames == 0) {
                pcm.resize(samples * channels * sampleBytes);
                ConvertPlanarToInterleaved(instance.decoded->extended_data, AV_SAMPLE_FMT_FLTP, samples, channels, encoding, pcm.data());
                noRoomForFirstFrame = !Resampling(instance) && EmittedSamples(instance, samples) * channels * sampleBytes > pcmOutputs.Room();
                if (noRoomForFirstFrame && !lengthUnknown) throw std::runtime_error("AJM M4AAC: a decoded frame of " + std::to_string(samples) + " samples does not fit the " + std::to_string(pcmOutputs.Room()) + " output bytes left (a change of the frame length is not implemented)");
                if (noRoomForFirstFrame) {
                    av_frame_unref(instance.decoded);
                    break;
                }
                EmitFrame(instance, pcmOutputs, pcm.data(), samples, channels, sampleBytes);
            }
            av_frame_unref(instance.decoded);
        }
        if (noRoomForFirstFrame) {
            OpenAac(instance);
            instance.aacFrameSamples = 0;
            result |= AJM_RESULT_NOT_ENOUGH_ROOM;
            break;
        }
        if (status != AVERROR(EAGAIN)) {
            avcodec_flush_buffers(instance.aac);
            result |= AJM_RESULT_CODEC_ERROR | AJM_RESULT_FATAL;
            break;
        }
        if (instance.aacDelayFrames > 0) --instance.aacDelayFrames;
        consumed += frameBytes;
        ++frames;
        if ((job.flags & RUN_MULTIPLE_FRAMES) == 0) break;
    }
    if (consumed == input.size() && frames == 0 && pcmOutputs.produced == 0 && result == 0) result |= AJM_RESULT_PARTIAL_INPUT;

    AJM_TRACE("[ajm] instance %u m4aac run flags 0x%llx: %zu input bytes, %zu output bytes -> result 0x%x, %u frames, consumed %zu, produced %zu, %u channels, %u Hz, %u bps, heaac %d, total samples %llu\n", job.instance, static_cast<unsigned long long>(job.flags), input.size(), pcmOutputs.capacity, static_cast<unsigned>(result), frames, consumed, pcmOutputs.produced,
              instance.aacChannels, instance.aacSampleRate, instance.aacBitrate, instance.aacHeaac ? 1 : 0, static_cast<unsigned long long>(instance.totalDecodedSamples));
    pcmOutputs.Flush();
    WriteRunSideband(job, instance, result, consumed, pcmOutputs.produced, frames, (job.flags & SIDEBAND_FORMAT) ? CurrentFormat(instance) : SidebandFormat{});
}

AVSampleFormat SrcSampleFormat(std::uint32_t encoding) {
    if (encoding == 0) return AV_SAMPLE_FMT_S16;
    if (encoding == 1) return AV_SAMPLE_FMT_S32;
    if (encoding == 2) return AV_SAMPLE_FMT_FLT;
    NotImplemented_nid_no_patch("AJM codec 19 PCM encoding other than PCM16, PCM32 and float");
    return AV_SAMPLE_FMT_FLT;
}

bool OpenSrc(Instance& instance) {
    if (instance.srcSwr) swr_free(&instance.srcSwr);
    if (instance.srcChannels == 0 || instance.srcChannels > 8 || instance.srcInputRate == 0 || instance.srcOutputRate == 0) return false;
    const AVSampleFormat format = SrcSampleFormat(PcmEncoding(instance));
    AVChannelLayout layout{};
    av_channel_layout_default(&layout, static_cast<int>(instance.srcChannels));
    const int allocStatus = swr_alloc_set_opts2(&instance.srcSwr, &layout, format, static_cast<int>(instance.srcOutputRate), &layout, format, static_cast<int>(instance.srcInputRate), 0, nullptr);
    av_channel_layout_uninit(&layout);
    if (allocStatus < 0 || !instance.srcSwr) {
        if (instance.srcSwr) swr_free(&instance.srcSwr);
        return false;
    }
    if (swr_init(instance.srcSwr) < 0) {
        swr_free(&instance.srcSwr);
        return false;
    }
    return true;
}

std::int32_t InitializeSrc(Instance& instance, const std::uint8_t* parameters, std::uint64_t size) {
    if (size < 16) return AJM_RESULT_INVALID_PARAMETER;
    std::uint32_t words[4] = {};
    std::memcpy(words, parameters, sizeof(words));
    if (words[0] == 0 || words[0] > 8 || words[1] > 2 || words[2] == 0 || words[3] == 0) return AJM_RESULT_INVALID_PARAMETER;
    instance.srcChannels = words[0];
    instance.srcMode = words[1];
    instance.srcInputRate = words[2];
    instance.srcOutputRate = words[3];
    if (!OpenSrc(instance)) {
        instance.initialized = false;
        return AJM_RESULT_INVALID_PARAMETER;
    }
    instance.initialized = true;
    instance.totalDecodedSamples = 0;
    instance.segmentSamples = 0;
    instance.gapless = {};
    return 0;
}

void RunSrc(Instance& instance, const JobHeader& job, const AjmBuffer* inputs, const AjmBuffer* outputs) {
    const auto encoding = PcmEncoding(instance);
    const std::size_t sampleBytes = encoding == 0 ? sizeof(std::int16_t) : sizeof(std::int32_t);
    const std::size_t channels = instance.srcChannels;
    const std::size_t frameBytes = channels * sampleBytes;
    const JobInput input(job, inputs);
    PcmOutputs pcmOutputs(outputs, job.outputCount);
    if (!instance.srcSwr || frameBytes == 0) {
        WriteRunSideband(job, instance, AJM_RESULT_NOT_INITIALIZED, 0, 0, 0, CurrentFormat(instance));
        return;
    }
    if (!input.empty() && input.size() % frameBytes != 0) {
        WriteRunSideband(job, instance, AJM_RESULT_INVALID_PARAMETER, 0, 0, 0, CurrentFormat(instance));
        return;
    }
    const std::size_t inFrames = input.size() / frameBytes;
    const std::size_t outCapacity = pcmOutputs.Room() / frameBytes;
    std::int32_t result = 0;
    std::size_t consumed = 0;
    if (outCapacity > 0) {
        std::vector<std::uint8_t> inBuf(inFrames * frameBytes);
        if (!inBuf.empty()) input.Copy(0, inBuf.data(), inBuf.size());
        std::vector<std::uint8_t> outBuf(outCapacity * frameBytes);
        std::uint8_t* outPtr = outBuf.data();
        const std::uint8_t empty = 0;
        const std::uint8_t* inPtr = inBuf.empty() ? &empty : inBuf.data();
        const int converted = swr_convert(instance.srcSwr, &outPtr, static_cast<int>(outCapacity), job.inputCount == 0 ? nullptr : &inPtr, static_cast<int>(inFrames));
        if (converted < 0) {
            result |= AJM_RESULT_CODEC_ERROR;
        } else {
            consumed = inFrames * frameBytes;
            if (converted > 0) {
                pcmOutputs.Emit(outBuf.data(), static_cast<std::size_t>(converted) * frameBytes);
                pcmOutputs.Flush();
                instance.totalDecodedSamples += static_cast<std::uint64_t>(converted);
            }
        }
    } else if (inFrames > 0) {
        result |= AJM_RESULT_NOT_ENOUGH_ROOM;
    }
    AJM_TRACE("[ajm] instance %u src run flags 0x%llx: %zu input bytes, %zu output bytes -> result 0x%x, consumed %zu, produced %zu, %u ch, %u -> %u Hz\n", job.instance, static_cast<unsigned long long>(job.flags), input.size(), pcmOutputs.capacity, static_cast<unsigned>(result), consumed, pcmOutputs.produced, instance.srcChannels, instance.srcInputRate, instance.srcOutputRate);
    WriteRunSideband(job, instance, result, consumed, pcmOutputs.produced, 1, CurrentFormat(instance));
}

std::int32_t ClearContext(Instance& instance) {
    if (instance.aac) {
        OpenAac(instance);
        instance.aacFrameSamples = 0;
        instance.aacDelayFrames = AacDelayFrames(instance);
    }
    instance.totalDecodedSamples = 0;
    instance.segmentSamples = 0;
    instance.gapless.skippedSamples = 0;
    if (HasAt9Decoder(instance) && instance.initialized) ResetDecoder(instance);
    if (instance.mp3) avcodec_flush_buffers(instance.mp3);
    if (instance.opus) opus_multistream_decoder_ctl(instance.opus, OPUS_RESET_STATE);
    std::int32_t result = 0;
    if (instance.codec == CODEC_SRC && instance.initialized) {
        instance.initialized = false;
        instance.initialized = OpenSrc(instance);
        if (!instance.initialized) result = AJM_RESULT_CODEC_ERROR;
    }
    instance.opusPending.clear();
    instance.opusSoftClipMemory.clear();
    instance.pcmResampled = false;
    ClearResampler(instance);
    return result;
}

void CheckAacFlags(std::uint64_t flags) {
    if ((flags >> 32u) & ~((M4AAC_ENABLE_SBR_DECODE | M4AAC_ENABLE_NONDELAY_OUTPUT | M4AAC_SURROUND_INTERLEAVE_ORDERS) >> 32u)) NotImplemented_nid_no_patch("sceAjmInstanceCreate (M4AAC codec flags other than ENABLE_SBR_DECODE, ENABLE_NONDELAY_OUTPUT and the surround interleave orders)");
}

void CheckControlInitialize(std::uint32_t codec) {
    switch (codec) {
    case CODEC_MP3:
    case CODEC_AT9:
    case CODEC_M4AAC:
    case CODEC_SRC:
    case CODEC_PCM:
    case CODEC_OPUS: return;
    default: NotImplemented_nid_no_patch("sceAjmBatchJobControl (INITIALIZE for a codec other than MP3, ATRAC9, M4AAC, SRC, PCM and Opus)");
    }
}

SidebandResult SetupAc3Encoder(Instance& instance, const JobHeader& job, const AjmBuffer* inputs) {
    if (job.flags != AJM_AC3_ENCODER_SETUP_FLAGS || job.inputCount != 1 ||
        inputs[0].size != sizeof(AjmAc3EncoderSetup) || job.sidebandSize != sizeof(SidebandResult)) {
        NotImplemented_nid_no_patch("AJM AC-3 encoder control job other than the setup job");
    }

    AjmAc3EncoderSetup setup{};
    CopyBatchIn(&setup, inputs[0].ptr, sizeof(setup), "AJM AC-3 setup record is unreadable");
    if (setup.channels != 6 || setup.sampleRate != 48000 || setup.bitrate != 640000 ||
        (setup.mode != 0 && setup.mode != 2) || instance.flags != (0x31u | (setup.mode << 7)) ||
        std::to_array(setup.options) != std::array{0u, 1u, 1u, 0u, 0u}) {
        NotImplemented_nid_no_patch("AJM AC-3 encoder setup parameters");
    }

    constexpr auto Failed = AJM_RESULT_CODEC_ERROR | AJM_RESULT_FATAL;
    const AVCodec* codec = avcodec_find_encoder_by_name("ac3");
    if (!codec) return {Failed, AVERROR_ENCODER_NOT_FOUND};
    AVCodecContext* encoder = avcodec_alloc_context3(codec);
    if (!encoder) return {Failed, AVERROR(ENOMEM)};

    encoder->ch_layout = AV_CHANNEL_LAYOUT_5POINT1;
    encoder->sample_rate = static_cast<int>(setup.sampleRate);
    encoder->bit_rate = setup.bitrate;
    encoder->sample_fmt = AV_SAMPLE_FMT_FLTP;
    encoder->time_base = {1, encoder->sample_rate};
    const int opened = avcodec_open2(encoder, codec, nullptr);
    if (opened < 0) {
        avcodec_free_context(&encoder);
        return {Failed, opened};
    }

    avcodec_free_context(&instance.ac3Encoder);
    instance.ac3Encoder = encoder;
    instance.initialized = true;
    return {};
}

SidebandResult SetupDtsEncoder(Instance& instance, const JobHeader& job, const AjmBuffer* inputs) {
    if (job.flags != AJM_DTS_ENCODER_SETUP_FLAGS || job.inputCount != 1 ||
        inputs[0].size != sizeof(AjmDtsEncoderSetup) || job.sidebandSize != sizeof(SidebandResult)) {
        NotImplemented_nid_no_patch("AJM DTS encoder control job other than the setup job");
    }

    AjmDtsEncoderSetup setup{};
    CopyBatchIn(&setup, inputs[0].ptr, sizeof(setup), "AJM DTS setup record is unreadable");
    if (setup.channels != 6 || setup.sampleRate != 48000 || (setup.mode != 0 && setup.mode != 2) ||
        setup.reserved != 0 || instance.flags != (0x31u | (setup.mode << 7))) {
        NotImplemented_nid_no_patch("AJM DTS encoder setup parameters");
    }

    constexpr auto Failed = AJM_RESULT_CODEC_ERROR | AJM_RESULT_FATAL;
    return {Failed, AVERROR_ENCODER_NOT_FOUND};
}

void WriteControlSideband(const JobHeader& job, const Instance& instance, std::int32_t result) {
    auto* sideband = static_cast<std::uint8_t*>(job.sideband);
    std::vector<std::uint8_t> staged;
    bool stopped = false;
    const auto fits = [&](std::size_t bytes) {
        if (stopped || !sideband) return false;
        if (staged.size() + bytes > job.sidebandSize) {
            stopped = true;
            return false;
        }
        return true;
    };
    const auto append = [&](const void* value, std::size_t bytes) {
        const auto* bytesValue = static_cast<const std::uint8_t*>(value);
        staged.insert(staged.end(), bytesValue, bytesValue + bytes);
    };
    if (fits(sizeof(SidebandResult))) {
        const SidebandResult status{result, 0};
        append(&status, sizeof(status));
    }
    if (job.flags & SIDEBAND_FORMAT) {
        if (fits(sizeof(SidebandFormat))) {
            const SidebandFormat format = CurrentFormat(instance);
            append(&format, sizeof(format));
        }
    }
    if (job.flags & SIDEBAND_GAPLESS_DECODE) {
        if (fits(sizeof(instance.gapless))) append(&instance.gapless, sizeof(instance.gapless));
    }
    if (!staged.empty()) CopyBatchOut(sideband, staged.data(), staged.size(), "AJM job sideband is unwritable");
}

void ApplyControlGapless(Instance& instance, const SidebandGaplessDecode& params, std::int32_t& result) {
    const std::uint32_t processed = instance.gapless.totalSamples != 0 ? static_cast<std::uint32_t>(std::min<std::uint64_t>(instance.segmentSamples, instance.gapless.totalSamples)) : 0;
    bool accepted = false;
    if (params.totalSamples != 0 || params.skipSamples == 0) {
        if (params.totalSamples >= processed) {
            instance.gapless.totalSamples = params.totalSamples;
            instance.segmentSamples = processed;
            accepted = true;
        } else {
            result |= AJM_RESULT_INVALID_PARAMETER;
        }
    }
    if (params.skipSamples != 0 || params.totalSamples == 0) {
        if (params.skipSamples >= instance.gapless.skippedSamples) {
            instance.gapless.skipSamples = params.skipSamples;
            accepted = true;
        } else {
            result |= AJM_RESULT_INVALID_PARAMETER;
        }
    }
    if (accepted) instance.gaplessFromHeader = false;
}

void Control(Instance& instance, const JobHeader& job, const AjmBuffer* inputs) {
    if (instance.codec == AJM_CODEC_AC3_ENCODER) {
        const SidebandResult status = SetupAc3Encoder(instance, job, inputs);
        AJM_TRACE("[ajm] instance %u AC-3 setup: result 0x%x, codec result %d\n", job.instance, static_cast<unsigned>(status.result), status.internalResult);
        CopyBatchOut(job.sideband, &status, sizeof(status), "AJM AC-3 setup status is unwritable");
        return;
    }
    if (instance.codec == AJM_CODEC_DTS_ENCODER) {
        const SidebandResult status = SetupDtsEncoder(instance, job, inputs);
        AJM_TRACE("[ajm] instance %u DTS setup: result 0x%x, codec result %d\n", job.instance, static_cast<unsigned>(status.result), status.internalResult);
        CopyBatchOut(job.sideband, &status, sizeof(status), "AJM DTS setup status is unwritable");
        return;
    }
    const std::size_t inputSize = job.inputCount ? inputs[0].size : 0;
    const auto source = job.inputCount ? reinterpret_cast<std::uintptr_t>(inputs[0].ptr) : std::uintptr_t{0};
    std::size_t offset = 0;
    bool complete = true;
    const auto read = [&](void* destination, std::size_t bytes) {
        if (!complete) return;
        if (offset > inputSize || inputSize - offset < bytes) {
            complete = false;
            return;
        }
        if (bytes != 0) {
            if (source == 0 || offset > std::numeric_limits<std::uintptr_t>::max() - source) throw std::runtime_error("AJM control job input is unreadable");
            CopyBatchIn(destination, reinterpret_cast<const void*>(source + offset), bytes, "AJM control job input is unreadable");
        }
        offset += bytes;
    };
    SidebandFormat format{};
    const bool formatInput = (job.flags & SIDEBAND_FORMAT) != 0 && inputSize != 0;
    if (formatInput) read(&format, sizeof(format));
    SidebandGaplessDecode gapless{};
    if (job.flags & SIDEBAND_GAPLESS_DECODE) read(&gapless, sizeof(gapless));
    SidebandResampleParameters resample{1.0f, 0};
    if (job.flags & CONTROL_RESAMPLE) read(&resample, sizeof(resample));
    if (!complete) {
        WriteControlSideband(job, instance, AJM_RESULT_INVALID_PARAMETER);
        return;
    }
    if (job.flags & CONTROL_RESAMPLE) {
        AJM_TRACE("[ajm] instance %u control flags 0x%llx: resample flags 0x%x ratio %.9g\n", job.instance, static_cast<unsigned long long>(job.flags), resample.flags, static_cast<double>(resample.ratio));
        if (!ValidResampleRatio(resample.ratio)) {
            AJM_TRACE("[ajm] instance %u control flags 0x%llx: resample ratio %f refused\n", job.instance, static_cast<unsigned long long>(job.flags), static_cast<double>(resample.ratio));
            WriteControlSideband(job, instance, AJM_RESULT_INVALID_PARAMETER);
            return;
        }
    }
    std::array<std::uint8_t, 64> initialize{};
    std::size_t initializeSize = 0;
    if (job.flags & CONTROL_INITIALIZE) {
        initializeSize = std::min<std::size_t>(inputSize - offset, initialize.size());
        if (initializeSize != 0) read(initialize.data(), initializeSize);
    }
    if (formatInput) AJM_TRACE("[ajm] instance %u control flags 0x%llx: sideband format input %u channels, channel mask 0x%x, %u Hz, format %u, bitrate %u\n", job.instance, static_cast<unsigned long long>(job.flags), format.numChannels, format.channelMask, format.sampleRate, format.sampleFormat, format.bitrate);
    std::int32_t result = 0;
    if (job.flags & CONTROL_RESET) result = ClearContext(instance);
    if (result == 0 && (job.flags & CONTROL_INITIALIZE)) {
        CheckControlInitialize(instance.codec);
        result = InitializeInstance(instance, initialize.data(), initializeSize);
    }
    if (job.flags & CONTROL_RESAMPLE) SetResampleRatio(instance, resample.ratio, 0.0f);
    if (job.flags & SIDEBAND_GAPLESS_DECODE) {
        if (job.flags & CONTROL_RESET) {
            instance.gapless.totalSamples = gapless.totalSamples;
            instance.gapless.skipSamples = gapless.skipSamples;
            instance.gaplessFromHeader = false;
        } else {
            ApplyControlGapless(instance, gapless, result);
        }
    }
    AJM_TRACE("[ajm] instance %u control flags 0x%llx: %zu sideband input bytes -> result 0x%x, gapless total %u skip %u skipped %u\n", job.instance, static_cast<unsigned long long>(job.flags), inputSize, static_cast<unsigned>(result), instance.gapless.totalSamples, instance.gapless.skipSamples, instance.gapless.skippedSamples);
    WriteControlSideband(job, instance, result);
}

std::size_t HeldSamples(const Instance& instance) {
    if (instance.codec == CODEC_SRC) {
        if (!instance.srcSwr || instance.srcOutputRate == 0) return 0;
        const std::int64_t delay = swr_get_delay(instance.srcSwr, static_cast<std::int64_t>(instance.srcOutputRate));
        return delay > 0 ? static_cast<std::size_t>(delay) : 0;
    }
    const std::size_t channels = instance.codec == CODEC_PCM ? instance.pcmChannels : instance.codec == CODEC_OPUS ? instance.opusChannels : instance.codec == CODEC_MP3 ? instance.mp3Channels : instance.codec == CODEC_M4AAC ? instance.aacChannels : static_cast<std::size_t>(std::max(0, instance.info.channels));
    const auto held = ResamplerHeld(instance, channels);
    if (instance.opusPending.empty() || channels == 0) return held;
    const std::size_t sampleBytes = PcmEncoding(instance) == 0 ? sizeof(std::int16_t) : sizeof(std::int32_t);
    return held + instance.opusPending.size() / (channels * sampleBytes);
}

void Execute(const JobHeader& job, const AjmBuffer* inputs, const AjmBuffer* outputs) {
    if (job.kind == JobKind::GetStatistics) {
        AJM_TRACE("[ajm] statistics job: sideband %llu bytes\n", static_cast<unsigned long long>(job.sidebandSize));
        if (job.sideband && job.sidebandSize) {
            const std::array<std::uint8_t, 24> zeros{};
            CopyBatchOut(job.sideband, zeros.data(), static_cast<std::size_t>(std::min<std::uint64_t>(job.sidebandSize, zeros.size())), "AJM job sideband is unwritable");
        }
        return;
    }
    std::lock_guard lock(g_lock);
    auto* instance = Find(job.instance);
    if (!instance) {
        AJM_TRACE("[ajm] job kind %u on unknown instance %u\n", static_cast<unsigned>(job.kind), job.instance);
        WriteResult(job.sideband, job.sidebandSize, AJM_RESULT_INVALID_PARAMETER);
        return;
    }
    if ((instance->codec == AJM_CODEC_AC3_ENCODER || instance->codec == AJM_CODEC_DTS_ENCODER) && job.kind != JobKind::Control) {
        NotImplemented_nid_no_patch("AJM encoder job other than setup");
    }

    switch (job.kind) {
    case JobKind::Initialize: {
        const std::int32_t result = InitializeInstance(*instance, job.parameters, job.parameterSize);
        AJM_TRACE("[ajm] instance %u initialize: %llu parameter bytes (%02x %02x %02x %02x %02x %02x %02x %02x), sideband %llu bytes -> result 0x%x, %d channels, %d Hz, superframe %d bytes (%d frames of %d samples)\n", job.instance, static_cast<unsigned long long>(job.parameterSize), job.parameters[0], job.parameters[1], job.parameters[2], job.parameters[3], job.parameters[4], job.parameters[5], job.parameters[6], job.parameters[7], static_cast<unsigned long long>(job.sidebandSize), static_cast<unsigned>(result), instance->info.channels, instance->info.samplingRate, instance->info.superframeSize, instance->info.framesInSuperframe, instance->info.frameSamples);
        WriteResult(job.sideband, job.sidebandSize, result);
        break;
    }
    case JobKind::ClearContext:
        AJM_TRACE("[ajm] instance %u clear context (sideband %llu bytes)\n", job.instance, static_cast<unsigned long long>(job.sidebandSize));
        WriteResult(job.sideband, job.sidebandSize, ClearContext(*instance));
        break;
    case JobKind::SetGaplessDecode: {
        SidebandGaplessDecode gapless{};
        std::memcpy(&gapless, job.parameters, sizeof(gapless));
        AJM_TRACE("[ajm] instance %u set gapless decode: total %u, skip %u, reset %llu (sideband %llu bytes)\n", job.instance, gapless.totalSamples, gapless.skipSamples, static_cast<unsigned long long>(job.flags), static_cast<unsigned long long>(job.sidebandSize));
        instance->gapless.totalSamples = gapless.totalSamples;
        instance->gapless.skipSamples = gapless.skipSamples;
        instance->gaplessFromHeader = false;
        if (job.flags) {
            instance->gapless.skippedSamples = 0;
            instance->segmentSamples = 0;
            instance->totalDecodedSamples = 0;
        }
        WriteResult(job.sideband, job.sidebandSize, 0);
        break;
    }
    case JobKind::Control:
        Control(*instance, job, inputs);
        break;
    case JobKind::SetResampleParameters: {
        float params[2] = {1.0f, 0.0f};
        std::memcpy(params, job.parameters, std::min<std::size_t>(job.parameterSize, sizeof(params)));
        SetResampleRatio(*instance, params[0], job.parameterSize >= sizeof(float) * 2 ? params[1] : 0.0f);
        AJM_TRACE("[ajm] instance %u set resample ratio %f change %f\n", job.instance, static_cast<double>(instance->resampler.ratio), static_cast<double>(instance->resampler.change));
        WriteResult(job.sideband, job.sidebandSize, 0);
        break;
    }
    case JobKind::GetResampleInfo: {
        const SidebandResampleInfo resample{instance->resampler.ratio, static_cast<std::int32_t>(HeldSamples(*instance)), {}};
        WriteResult(job.sideband, job.sidebandSize, 0);
        if (job.sideband && job.sidebandSize >= sizeof(SidebandResult) + sizeof(resample)) CopyBatchOut(static_cast<std::uint8_t*>(job.sideband) + sizeof(SidebandResult), &resample, sizeof(resample), "AJM job sideband is unwritable");
        break;
    }
    case JobKind::RunSingleFrame:
    case JobKind::Run:
        if (instance->codec == CODEC_AT9 && !instance->initialized && (instance->flags & INSTANCE_AT9_PARSE_RIFF_HEADER) != 0 && job.inputCount != 0) {
            if (const auto header = ReadAt9RiffHeader(*instance, JobInput(job, inputs), 0)) InitializeFromRiff(*instance, *header);
        }
        if (!instance->initialized) {
            AJM_TRACE("[ajm] instance %u run before initialize\n", job.instance);
            WriteResult(job.sideband, job.sidebandSize, AJM_RESULT_NOT_INITIALIZED);
        } else if (instance->codec != CODEC_AT9 && instance->codec != CODEC_MP3 && instance->codec != CODEC_M4AAC && instance->codec != CODEC_SRC && instance->codec != CODEC_PCM && instance->codec != CODEC_OPUS) {
            throw std::runtime_error("AJM: decoding codec " + std::to_string(instance->codec) + " is not implemented");
        } else if ((job.flags & RUN_GET_CODEC_INFO) && (job.flags & RUN_MULTIPLE_FRAMES)) {
            NotImplemented_nid_no_patch("AJM run job with both RUN_GET_CODEC_INFO and RUN_MULTIPLE_FRAMES (sideband order)");
        } else if ((job.flags & RUN_GET_CODEC_INFO) && instance->codec != CODEC_AT9 && instance->codec != CODEC_M4AAC) {
            NotImplemented_nid_no_patch("AJM RUN_GET_CODEC_INFO for a codec other than ATRAC9 and M4AAC");
        } else if (job.inputCount == 0 && job.outputCount == 0) {
            AJM_TRACE("[ajm] instance %u run flags 0x%llx without buffers, sideband %llu bytes\n", job.instance, static_cast<unsigned long long>(job.flags), static_cast<unsigned long long>(job.sidebandSize));
            WriteRunSideband(job, *instance, 0, 0, 0, 0, (job.flags & SIDEBAND_FORMAT) ? CurrentFormat(*instance) : SidebandFormat{});
        } else if (instance->codec == CODEC_AT9) {
            RunAt9(*instance, job, inputs, outputs);
        } else if (instance->codec == CODEC_MP3) {
            RunMp3(*instance, job, inputs, outputs);
        } else if (instance->codec == CODEC_M4AAC) {
            RunAac(*instance, job, inputs, outputs);
        } else if (instance->codec == CODEC_SRC) {
            RunSrc(*instance, job, inputs, outputs);
        } else if (instance->codec == CODEC_PCM) {
            RunPcm(*instance, job, inputs, outputs);
        } else {
            RunOpus(*instance, job, inputs, outputs);
        }
        break;
    default:
        AJM_TRACE("[ajm] instance %u unknown job kind %u\n", job.instance, static_cast<unsigned>(job.kind));
        WriteResult(job.sideband, job.sidebandSize, AJM_RESULT_INVALID_PARAMETER);
        break;
    }
}

bool CopyGuestIn(void* destination, const void* source, std::size_t bytes) {
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    return copied;
}

bool CopyGuestOut(void* destination, const void* source, std::size_t bytes) {
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    return copied;
}

bool CopyGuestInChunked(std::vector<std::uint8_t>& destination, const void* source, std::size_t bytes) {
    destination.clear();
    if (bytes == 0) return true;
    const auto start = reinterpret_cast<std::uintptr_t>(source);
    if (start == 0 || bytes - 1 > std::numeric_limits<std::uintptr_t>::max() - start) return false;
    std::array<std::uint8_t, 4096> chunk{};
    for (std::size_t copied = 0; copied < bytes;) {
        const std::size_t step = std::min(chunk.size(), bytes - copied);
        if (!CopyGuestIn(chunk.data(), reinterpret_cast<const void*>(start + copied), step)) {
            destination.clear();
            return false;
        }
        destination.insert(destination.end(), chunk.data(), chunk.data() + step);
        copied += step;
    }
    return true;
}

bool ValidateGuestWritable(void* address, std::size_t bytes) {
    if (bytes == 0) return true;
    const auto start = reinterpret_cast<std::uintptr_t>(address);
    if (start == 0 || bytes - 1 > std::numeric_limits<std::uintptr_t>::max() - start) return false;
    std::array<std::uint8_t, 4096> chunk{};
    for (std::size_t checked = 0; checked < bytes;) {
        const std::size_t step = std::min(chunk.size(), bytes - checked);
        void* const current = reinterpret_cast<void*>(start + checked);
        if (!CopyGuestIn(chunk.data(), current, step) || !CopyGuestOut(current, chunk.data(), step)) {
            return false;
        }
        checked += step;
    }
    return true;
}

bool ValidateBatchOutputs(AjmBatchError* error, std::uint32_t* batch) {
    if (!batch || !ValidateGuestWritable(batch, sizeof(*batch))) return false;
    if (error && !ValidateGuestWritable(error, sizeof(*error))) return false;
    return true;
}

bool RangesOverlap(const void* a, std::size_t aBytes, const void* b, std::size_t bBytes) {
    if (!a || !b || aBytes == 0 || bBytes == 0) return false;
    const auto aStart = reinterpret_cast<std::uintptr_t>(a);
    const auto bStart = reinterpret_cast<std::uintptr_t>(b);
    const auto aEnd = aBytes - 1 <= std::numeric_limits<std::uintptr_t>::max() - aStart ? aStart + (aBytes - 1) : std::numeric_limits<std::uintptr_t>::max();
    const auto bEnd = bBytes - 1 <= std::numeric_limits<std::uintptr_t>::max() - bStart ? bStart + (bBytes - 1) : std::numeric_limits<std::uintptr_t>::max();
    return aStart <= bEnd && bStart <= aEnd;
}

template <typename JobRange>
bool OutputOverlapsJobs(const JobRange& jobs, const void* target, std::size_t bytes) {
    if (!target || bytes == 0) return false;
    for (const auto& item : jobs) {
        if (item.header.sideband && item.header.sidebandSize != 0) {
            const auto sidebandBytes = static_cast<std::size_t>(std::min<std::uint64_t>(item.header.sidebandSize, std::numeric_limits<std::size_t>::max()));
            if (RangesOverlap(target, bytes, item.header.sideband, sidebandBytes)) return true;
        }
        for (std::size_t i = item.header.inputCount; i < item.buffers.size(); ++i) {
            if (RangesOverlap(target, bytes, item.buffers[i].ptr, item.buffers[i].size)) return true;
        }
    }
    return false;
}

struct RegisteredBatchGuard {
    std::uint32_t id = 0;
    bool active = false;
    ~RegisteredBatchGuard() {
        if (!active) return;
        {
            std::lock_guard lock(g_batchLock);
            g_batches.erase(id);
        }
        g_batchCv.notify_all();
    }
};

int RegisterBatch(std::uint32_t context, AjmBatchError* error, std::uint32_t* batch, bool writeError, bool writeBatch, RegisteredBatchGuard& guard) {
    if (!ValidateBatchOutputs(error, batch)) return SCE_AJM_ERROR_INVALID_PARAMETER;
    if (error && writeError) {
        constexpr AjmBatchError cleared{};
        if (!CopyGuestOut(error, &cleared, sizeof(cleared))) return SCE_AJM_ERROR_INVALID_PARAMETER;
    }
    std::uint32_t id = 0;
    {
        std::lock_guard lock(g_batchLock);
        const std::uint32_t start = g_nextBatch.load(std::memory_order_relaxed);
        std::uint32_t probe = start;
        do {
            const std::uint32_t candidate = probe++;
            if (candidate != 0 && g_batches.emplace(candidate, BatchEntry{context, false}).second) {
                id = candidate;
                g_nextBatch.store(probe, std::memory_order_relaxed);
                break;
            }
        } while (probe != start);
    }
    if (id == 0) return SCE_AJM_ERROR_OUT_OF_RESOURCES;
    guard.id = id;
    guard.active = true;
    if (writeBatch && !CopyGuestOut(batch, &id, sizeof(id))) return SCE_AJM_ERROR_INVALID_PARAMETER;
    return 0;
}

template <typename JobRange>
int RunRegisteredBatch(std::uint32_t context, AjmBatchError* error, std::uint32_t* batch, const JobRange& jobs) {
    const bool overlapError = error && OutputOverlapsJobs(jobs, error, sizeof(*error));
    const bool overlapBatch = OutputOverlapsJobs(jobs, batch, sizeof(*batch));
    RegisteredBatchGuard guard{};
    const int registered = RegisterBatch(context, error, batch, !overlapError, !overlapBatch, guard);
    if (registered != 0) return registered;
    for (const auto& item : jobs) {
        Execute(item.header, item.buffers.data(), item.buffers.data() + item.header.inputCount);
    }
    if (overlapError) {
        constexpr AjmBatchError cleared{};
        if (!CopyGuestOut(error, &cleared, sizeof(cleared))) return SCE_AJM_ERROR_INVALID_PARAMETER;
    }
    if (overlapBatch && !CopyGuestOut(batch, &guard.id, sizeof(guard.id))) {
        return SCE_AJM_ERROR_INVALID_PARAMETER;
    }
    {
        std::lock_guard lock(g_batchLock);
        if (const auto found = g_batches.find(guard.id); found != g_batches.end()) found->second.completed = true;
    }
    guard.active = false;
    g_batchCv.notify_all();
    return 0;
}

// The PS4 batch buffer (sceAjmBatchStartBuffer) is not private: the PS4 SDK builds it with inline code
// in the title, so it has the console's layout, taken from shadPS4's reimplementation of the PS4
// library. It is a run of chunks, each starting with a 32-bit word that holds the chunk kind in bits
// 0-5 and a payload in bits 6-25. A job chunk has the instance as payload and, in a second word, the
// byte count of the chunks after it that describe the job; an inline chunk holds that many bytes of data
// a job's control buffer may point to. A job's flags chunk has flags bits 32-51 as payload and bits 0-31
// in its second word; its buffer chunks have a 32-bit size and a 64-bit address.
enum class ConsoleChunk : std::uint32_t {
    Job = 0,
    InputRunBuffer = 1,
    InputControlBuffer = 2,
    ControlFlags = 3,
    RunFlags = 4,
    ReturnAddress = 6,
    InlineBuffer = 7,
    OutputRunBuffer = 17,
    OutputControlBuffer = 18,
};

constexpr std::uint32_t CONSOLE_STATISTICS_INSTANCE = 0x80000;
constexpr std::uint64_t CONSOLE_FLAGS_VERSION_AND_CODEC = 0x7FF;

// The low header word as the PS4's libSceAjm builders write it (a trace of 32 545 batches a Wwise title
// started on a PS4): bits 0-3 the kind, bit 4 the output direction of a buffer chunk
// (0x11 output run, 0x12 output control), bits 6-25 the job's instance or the flags' bits 32-51. The
// builders leave bits 5, 26, 27 and 31 as they were, and a title that reuses its batch memory (Wwise
// does) carries the previous batch's bytes there: a 6-bit kind read job headers as 16, 32 or 48 and run
// flags as 20, 36 or 52, and a 26-bit payload read flags bit 52 set.
ConsoleChunk ConsoleChunkKind(std::uint32_t word) {
    const std::uint32_t kind = word & 0xFu;
    return static_cast<ConsoleChunk>(kind == 1 || kind == 2 ? kind | (word & 0x10u) : kind);
}

std::uint32_t ConsoleChunkPayload(std::uint32_t word) {
    return (word >> 6) & 0xFFFFFu;
}

constexpr std::uint64_t CONSOLE_RUN_FLAGS = 0x0000E00000001FFF;
constexpr std::uint64_t CONSOLE_CONTROL_FLAGS = 0x000060000000E7FF;

std::uint8_t* KeepConsoleWords(std::uint8_t* at, std::uint32_t keep, std::uint32_t low, std::uint32_t word) {
    std::uint32_t words[2];
    std::memcpy(words, at, sizeof(words));
    words[0] = (words[0] & keep) | low;
    words[1] = word;
    std::memcpy(at, words, sizeof(words));
    return at + sizeof(words);
}

std::uint8_t* KeepConsoleBuffer(std::uint8_t* at, ConsoleChunk kind, const void* address, std::size_t size) {
    at = KeepConsoleWords(at, 0xFFFFFFE0u, static_cast<std::uint32_t>(kind), static_cast<std::uint32_t>(size));
    std::memcpy(at, &address, sizeof(address));
    return at + sizeof(address);
}

std::uint8_t* KeepConsoleFlags(std::uint8_t* at, ConsoleChunk kind, std::uint64_t flags) {
    return KeepConsoleWords(at, 0xFC000000u, static_cast<std::uint32_t>(kind) | ((static_cast<std::uint32_t>(flags >> 32) & 0xFFFFFu) << 6), static_cast<std::uint32_t>(flags));
}

std::uint8_t* BeginConsoleJob(std::uint8_t* job, const void* returnAddress) {
    std::uint8_t* at = job + 2 * sizeof(std::uint32_t);
    return returnAddress ? KeepConsoleBuffer(at, ConsoleChunk::ReturnAddress, returnAddress, 0) : at;
}

void* EndConsoleJob(std::uint8_t* job, std::uint8_t* end, std::uint32_t instance) {
    KeepConsoleWords(job, 0xFC000000u, (instance & 0xFFFFFu) << 6, static_cast<std::uint32_t>(end - job) - 2 * sizeof(std::uint32_t));
    return end;
}

constexpr std::size_t CONSOLE_WORDS_BYTES = 2 * sizeof(std::uint32_t);
constexpr std::size_t CONSOLE_BUFFER_BYTES = CONSOLE_WORDS_BYTES + sizeof(const void*);

void CopyBatchIn(void* destination, const void* source, std::size_t bytes, const char* message) {
    const bool copied = GuestCopyIn_nid_no_patch(destination, source, bytes);
    if (!copied) throw std::runtime_error(message);
}

void CopyBatchOut(void* destination, const void* source, std::size_t bytes, const char* message) {
    const bool copied = GuestCopyOut_nid_no_patch(destination, source, bytes);
    if (!copied) throw std::runtime_error(message);
}

std::vector<std::uint8_t> LoadConsoleJob(const void* position, std::size_t bytes) {
    std::vector<std::uint8_t> job(bytes);
    CopyBatchIn(job.data(), position, bytes, "AJM batch job buffer is unreadable");
    return job;
}

void* StoreConsoleJob(void* position, const std::vector<std::uint8_t>& job) {
    CopyBatchOut(position, job.data(), job.size(), "AJM batch job buffer is unwritable");
    return static_cast<std::uint8_t*>(position) + job.size();
}

std::vector<AjmBuffer> LoadBufferList(const AjmBuffer* buffers, std::size_t count, const char* message) {
    if (count > SIZE_MAX / sizeof(AjmBuffer)) throw std::runtime_error(message);
    std::vector<AjmBuffer> list(count);
    CopyBatchIn(list.data(), buffers, count * sizeof(AjmBuffer), message);
    return list;
}

void* BuildRunJob(void* position, uint32_t instance, uint64_t flags, const AjmBuffer* input_buffers, size_t input_buffers_num, const AjmBuffer* output_buffers, size_t output_buffers_num, void* sideband_output, size_t sideband_output_size, void* return_address) {
    const std::vector<AjmBuffer> inputs = LoadBufferList(input_buffers, input_buffers_num, "AJM batch input buffer list is unreadable");
    const std::vector<AjmBuffer> outputs = LoadBufferList(output_buffers, output_buffers_num, "AJM batch output buffer list is unreadable");
    const std::size_t fixedBytes = 2 * CONSOLE_WORDS_BYTES + (return_address ? CONSOLE_BUFFER_BYTES : 0) + CONSOLE_BUFFER_BYTES;
    std::vector<std::uint8_t> job = LoadConsoleJob(position, fixedBytes + (inputs.size() + outputs.size()) * CONSOLE_BUFFER_BYTES);
    auto* at = BeginConsoleJob(job.data(), return_address);
    for (const AjmBuffer& input : inputs) at = KeepConsoleBuffer(at, ConsoleChunk::InputRunBuffer, input.ptr, input.size);
    at = KeepConsoleFlags(at, ConsoleChunk::RunFlags, flags & CONSOLE_RUN_FLAGS);
    for (const AjmBuffer& output : outputs) at = KeepConsoleBuffer(at, ConsoleChunk::OutputRunBuffer, output.ptr, output.size);
    at = KeepConsoleBuffer(at, ConsoleChunk::OutputControlBuffer, sideband_output, sideband_output_size);
    EndConsoleJob(job.data(), at, instance);
    return StoreConsoleJob(position, job);
}

struct ConsoleJob {
    JobHeader header;
    std::vector<AjmBuffer> buffers;
};

// What sceAjmBatchStartBuffer reports in the AjmBatchError when it refuses a batch: the error, the job
// chunk, the offending chunk's offset in the job and the job's return address, as a PS4 fills them for a
// buffer chunk with a null address and a nonzero size (INVALID_ADDRESS, nothing of the batch run). The
// other refusals here report MALFORMED_BATCH the same way; they were not measured.
struct ConsoleRefusal {
    std::int32_t code = SCE_AJM_ERROR_MALFORMED_BATCH;
    const std::uint8_t* job = nullptr;
    std::uint32_t offset = 0;
    const void* returnAddress = nullptr;
};

// Reads one console job: the chunks between the job header at `job` and `end`. A buffer chunk of size
// zero is dropped whatever its address, as a PS4 does. Returns false with the refusal filled for a null
// address with a nonzero size, for chunks that overrun the job and for a job without flags.
bool ReadConsoleJob(std::uint32_t instance, const std::uint8_t* guestJob, const std::uint8_t* body, const std::uint8_t* end, ConsoleJob& out, ConsoleRefusal& refusal) {
    out.header = JobHeader{};
    out.header.instance = instance;
    out.header.console = true;
    std::vector<AjmBuffer> inputs;
    std::vector<AjmBuffer> outputs;
    AjmBuffer controlInput{};
    AjmBuffer controlOutput{};
    ConsoleChunk flagsKind = ConsoleChunk::Job;
    refusal = ConsoleRefusal{};
    refusal.job = guestJob;
    const std::uint8_t* at = body;
    while (at < end) {
        refusal.offset = static_cast<std::uint32_t>(at - body + 2 * sizeof(std::uint32_t));
        if (end - at < 8) return false;
        std::uint32_t words[2];
        std::memcpy(words, at, sizeof(words));
        const auto kind = ConsoleChunkKind(words[0]);
        if (kind == ConsoleChunk::ControlFlags || kind == ConsoleChunk::RunFlags) {
            if (flagsKind != ConsoleChunk::Job) return false;
            flagsKind = kind;
            out.header.flags = (std::uint64_t{ConsoleChunkPayload(words[0])} << 32) | words[1];
            at += sizeof(words);
            continue;
        }
        if (kind != ConsoleChunk::InputRunBuffer && kind != ConsoleChunk::InputControlBuffer && kind != ConsoleChunk::ReturnAddress && kind != ConsoleChunk::OutputRunBuffer && kind != ConsoleChunk::OutputControlBuffer) {
            NotImplemented_nid_no_patch(("sceAjmBatchStartBuffer (job chunk kind " + std::to_string(static_cast<unsigned>(kind)) + ")").c_str());
        }
        if (end - at < 16) return false;
        AjmBuffer buffer{nullptr, words[1]};
        std::memcpy(&buffer.ptr, at + sizeof(words), sizeof(buffer.ptr));
        at += 16;
        if (kind == ConsoleChunk::ReturnAddress) {
            refusal.returnAddress = buffer.ptr;
            continue;
        }
        if (buffer.size == 0) continue;
        if (!buffer.ptr) {
            refusal.code = SCE_AJM_ERROR_INVALID_ADDRESS;
            return false;
        }
        if (kind == ConsoleChunk::InputRunBuffer) inputs.push_back(buffer);
        if (kind == ConsoleChunk::OutputRunBuffer) outputs.push_back(buffer);
        if (kind == ConsoleChunk::InputControlBuffer) controlInput = buffer;
        if (kind == ConsoleChunk::OutputControlBuffer) controlOutput = buffer;
    }
    refusal.offset = static_cast<std::uint32_t>(end - body + 2 * sizeof(std::uint32_t));
    if (flagsKind == ConsoleChunk::Job) return false;
    JobHeader& header = out.header;
    header.sideband = controlOutput.ptr;
    header.sidebandSize = controlOutput.size;
    if (instance == CONSOLE_STATISTICS_INSTANCE) {
        header.kind = JobKind::GetStatistics;
    } else if (flagsKind == ConsoleChunk::ControlFlags) {
        constexpr std::uint64_t implemented = CONSOLE_FLAGS_VERSION_AND_CODEC | CONTROL_RESET | CONTROL_INITIALIZE | CONTROL_RESAMPLE | SIDEBAND_GAPLESS_DECODE | SIDEBAND_FORMAT;
        if ((header.flags & ~implemented) != 0) NotImplemented_nid_no_patch("sceAjmBatchStartBuffer (control job flags other than RESET, INITIALIZE, RESAMPLE, SIDEBAND_GAPLESS_DECODE and SIDEBAND_FORMAT)");
        if (!inputs.empty() || !outputs.empty()) NotImplemented_nid_no_patch("sceAjmBatchStartBuffer (control job with run buffers)");
        header.kind = JobKind::Control;
        if (controlInput.size) inputs.push_back(controlInput);
    } else {
        if (controlInput.size) NotImplemented_nid_no_patch("sceAjmBatchStartBuffer (run job with an input control buffer)");
        header.kind = JobKind::Run;
    }
    header.inputCount = static_cast<std::uint32_t>(inputs.size());
    header.outputCount = static_cast<std::uint32_t>(outputs.size());
    AJM_TRACE("[ajm] console job: instance %u, %s flags 0x%llx, %u input and %u output buffers, control input %llu and output %llu bytes\n", instance, flagsKind == ConsoleChunk::ControlFlags ? "control" : "run", static_cast<unsigned long long>(header.flags), header.inputCount, header.outputCount, static_cast<unsigned long long>(controlInput.size), static_cast<unsigned long long>(controlOutput.size));
    out.buffers = std::move(inputs);
    out.buffers.insert(out.buffers.end(), outputs.begin(), outputs.end());
    return true;
}
}

extern "C" {

int APS5_VABI sceAjmInitialize(int64_t reserved, uint32_t* context) {
    (void)reserved;
    if (!context) return SCE_AJM_ERROR_INVALID_PARAMETER;
    std::lock_guard<std::mutex> lock(g_lock);
    const uint32_t id = g_nextContext.fetch_add(1, std::memory_order_relaxed);
    const bool copied = GuestCopyOut_nid_no_patch(context, &id, sizeof(id));
    if (!copied) {
        g_nextContext.fetch_sub(1, std::memory_order_relaxed);
        return SCE_AJM_ERROR_INVALID_PARAMETER;
    }
    return 0;
}

int APS5_VABI sceAjmFinalize(uint32_t context) {
    (void)context;
    return 0;
}

int APS5_VABI sceAjmModuleRegister(uint32_t context, uint32_t codec, int64_t reserved) {
    if (reserved != 0) return SCE_AJM_ERROR_INVALID_PARAMETER;
    std::lock_guard lock(g_lock);
    if (context == 0 || context >= g_nextContext.load(std::memory_order_relaxed)) return SCE_AJM_ERROR_INVALID_CONTEXT;
    if (!Registerable(codec)) return SCE_AJM_ERROR_INVALID_PARAMETER;
    if (Registered(context, codec)) return SCE_AJM_ERROR_CODEC_ALREADY_REGISTERED;
    g_registeredCodecs[context] |= 1u << codec;
    return 0;
}

int APS5_VABI sceAjmModuleUnregister(uint32_t context, uint32_t codec) {
    std::lock_guard lock(g_lock);
    if (context == 0 || context >= g_nextContext.load(std::memory_order_relaxed)) return SCE_AJM_ERROR_INVALID_CONTEXT;
    if (!Registerable(codec)) return SCE_AJM_ERROR_INVALID_PARAMETER;
    if (!Registered(context, codec)) return SCE_AJM_ERROR_CODEC_NOT_REGISTERED;
    for (const auto& [id, instance] : g_instances)
        if (instance->context == context && instance->codec == codec) return SCE_AJM_ERROR_BUSY;
    g_registeredCodecs[context] &= ~(1u << codec);
    return 0;
}

int APS5_VABI sceAjmMemoryRegister(uint32_t context, void* ptr, size_t pages) {
    (void)context;
    (void)ptr;
    (void)pages;
    return 0;
}

int APS5_VABI sceAjmMemoryUnregister(uint32_t context, void* ptr) {
    (void)context;
    (void)ptr;
    return 0;
}

int APS5_VABI sceAjmInstanceCreate(uint32_t context, uint32_t codec, uint64_t flags, uint32_t* instance) {
    if (!instance) return SCE_AJM_ERROR_INVALID_PARAMETER;
    if ((flags & 0x380u) >= 0x180u || (flags & 0x2400u) == 0x2000u || (flags & INSTANCE_RESERVED_FLAGS) != 0) return SCE_AJM_ERROR_INVALID_FLAGS;
    std::lock_guard lock(g_lock);
    if (context == 0 || context >= g_nextContext.load(std::memory_order_relaxed)) return SCE_AJM_ERROR_INVALID_CONTEXT;
    if (!Registerable(codec) && !SystemCodec(codec)) NotImplemented_nid_no_patch("sceAjmInstanceCreate (a codec id sceAjmModuleRegister refuses)");
    if (!SystemCodec(codec) && !Registered(context, codec)) return SCE_AJM_ERROR_CODEC_NOT_REGISTERED;
    auto created = std::make_unique<Instance>();
    created->context = context;
    created->codec = codec;
    created->flags = flags;
    if (codec == CODEC_MP3) {
        OpenMp3(*created);
        created->initialized = true;
    }
    if (codec == CODEC_M4AAC) CheckAacFlags(flags);
    const std::uint32_t start = g_nextInstance.load(std::memory_order_relaxed);
    for (std::uint32_t attempt = 0; attempt < 0x4000; ++attempt) {
        const std::uint32_t id = (codec << 14) | ((start + attempt) & 0x3FFF);
        if (g_instances.contains(id)) continue;
        const bool copied = GuestCopyOut_nid_no_patch(instance, &id, sizeof(id));
        if (!copied) return SCE_AJM_ERROR_INVALID_PARAMETER;
        g_instances.emplace(id, std::move(created));
        g_nextInstance.store(start + attempt + 1, std::memory_order_relaxed);
        AJM_TRACE("[ajm] instance create: context %u, codec %u, flags 0x%llx -> instance %u\n", context, codec, static_cast<unsigned long long>(flags), id);
        return 0;
    }
    return SCE_AJM_ERROR_OUT_OF_RESOURCES;
}

int APS5_VABI sceAjmInstanceDestroy(uint32_t context, uint32_t instance) {
    std::lock_guard lock(g_lock);
    if (context == 0 || context >= g_nextContext.load(std::memory_order_relaxed)) return SCE_AJM_ERROR_INVALID_CONTEXT;
    AJM_TRACE("[ajm] instance %u destroy\n", instance);
    const auto found = g_instances.find(instance);
    if (found == g_instances.end() || found->second->context != context) return SCE_AJM_ERROR_INVALID_INSTANCE;
    g_instances.erase(found);
    return 0;
}

int APS5_VABI sceAjmDecAt9ParseConfigData(const void* config_data, AjmDecAt9ConfigDataInfo* config_info) {
    if (!config_data || !config_info) return SCE_AJM_ERROR_INVALID_PARAMETER;
    std::uint8_t config[ATRAC9_CONFIG_DATA_SIZE];
    const int savedErrno = errno;
    if (!GuestCopyIn_nid_no_patch(config, config_data, sizeof(config))) {
        errno = savedErrno;
        return SCE_AJM_ERROR_INVALID_PARAMETER;
    }
    Atrac9CodecInfo info{};
    const unsigned rateIndex = config[1] >> 4u;
    const bool vibrationProfile = ((config[1] >> 1u) & 7u) >= 6u && (rateIndex == 1u || rateIndex == 4u || rateIndex == 7u);
    const bool rejectedFields = config[0] == 0xFEu && !vibrationProfile && (rateIndex >= 8u || ((config[1] >> 1u) & 7u) >= 6u || (((config[3] >> 3u) & 3u) & 1u) != 0u || (config[3] & 7u) != 0u);
    const bool valid = !rejectedFields && DescribeAt9Config(config, info);
    AJM_TRACE("[ajm] parse config %02x %02x %02x %02x -> %s, %d channels, %d Hz, superframe %d bytes (%d frames of %d samples)\n", config[0], config[1], config[2], config[3], valid ? "ok" : "invalid", info.channels, info.samplingRate, info.superframeSize, info.framesInSuperframe, info.frameSamples);
    if (!valid) {
        errno = savedErrno;
        return SCE_AJM_ERROR_INVALID_PARAMETER;
    }
    AjmDecAt9ConfigDataInfo localConfigInfo{};
    localConfigInfo.channels = static_cast<std::uint32_t>(info.channels);
    localConfigInfo.sample_rate = static_cast<std::uint32_t>(info.samplingRate);
    localConfigInfo.frame_samples_per_channel = static_cast<std::uint32_t>(info.frameSamples);
    localConfigInfo.superframe_samples_per_channel = static_cast<std::uint32_t>(info.frameSamples * info.framesInSuperframe);
    localConfigInfo.superframe_size = static_cast<std::uint32_t>(info.superframeSize);
    const bool copied = GuestCopyOut_nid_no_patch(config_info, &localConfigInfo, sizeof(localConfigInfo));
    errno = savedErrno;
    if (!copied) {
        return SCE_AJM_ERROR_INVALID_PARAMETER;
    }
    return 0;
}

int APS5_VABI sceAjmDecMp3ParseFrame(const uint8_t* stream, uint32_t streamSize, int parseOfl, AjmDecMp3ParseFrame* frame) {
    if (!stream || streamSize < 4 || !frame) return SCE_AJM_ERROR_INVALID_PARAMETER;
    const auto copyIn = [](void* dst, const void* src, std::size_t bytes) {
        const int savedErrno = errno;
        const bool copied = GuestCopyIn_nid_no_patch(dst, src, bytes);
        errno = savedErrno;
        return copied;
    };
    std::array<std::uint8_t, 4> header{};
    if (!copyIn(header.data(), stream, header.size())) return SCE_AJM_ERROR_INVALID_PARAMETER;
    AjmDecMp3ParseFrame localFrame{};
    const int parsed = ParseMp3Header(header.data(), static_cast<std::uint32_t>(header.size()), 0, &localFrame);
    if (parsed != 0) return parsed;
    if (parseOfl != 0) {
        const std::size_t firstBytes = std::min<std::size_t>(streamSize, localFrame.frame_size);
        std::vector<std::uint8_t> localStream(firstBytes);
        if (!copyIn(localStream.data(), stream, firstBytes)) return SCE_AJM_ERROR_INVALID_PARAMETER;
        if (parseOfl == 1 && localFrame.frame_size < streamSize && streamSize - localFrame.frame_size >= 4) {
            std::array<std::uint8_t, 4> nextHeader{};
            AjmDecMp3ParseFrame nextFrame{};
            if (copyIn(nextHeader.data(), stream + localFrame.frame_size, nextHeader.size()) &&
                ParseMp3Header(nextHeader.data(), static_cast<std::uint32_t>(nextHeader.size()), 0, &nextFrame) == 0) {
                const std::size_t secondBytes = std::min<std::size_t>(streamSize - localFrame.frame_size, nextFrame.frame_size);
                localStream.resize(localFrame.frame_size + secondBytes);
                if (!copyIn(localStream.data() + localFrame.frame_size, stream + localFrame.frame_size, secondBytes)) {
                    localStream.resize(firstBytes);
                }
            }
        }
        ParseMp3Header(localStream.data(), static_cast<std::uint32_t>(localStream.size()), parseOfl, &localFrame);
    }
    const int savedErrno = errno;
    const bool copiedOut = GuestCopyOut_nid_no_patch(frame, &localFrame, sizeof(localFrame));
    errno = savedErrno;
    if (!copiedOut) return SCE_AJM_ERROR_INVALID_PARAMETER;
    return 0;
}

int APS5_VABI sceAjmBatchInitialize(void* buffer, size_t size, AjmBatchInfo* info) {
    if (!buffer || !info) return SCE_AJM_ERROR_INVALID_PARAMETER;
    AjmBatchInfo local{};
    local.p_buffer = buffer;
    local.offset = 0;
    local.size = size;
    const bool copied = GuestCopyOut_nid_no_patch(info, &local, sizeof(local));
    if (!copied) return SCE_AJM_ERROR_INVALID_PARAMETER;
    return 0;
}

int APS5_VABI sceAjmBatchJobInitialize(AjmBatchInfo* info, uint32_t instance, const void* codec_parameters, size_t codec_parameters_size, void* result) {
    auto header = MakeHeader(JobKind::Initialize, instance, result, sizeof(SidebandResult));
    header.parameterSize = std::min<std::size_t>(codec_parameters_size, sizeof(header.parameters));
    if (codec_parameters && header.parameterSize) {
        if (!CopyBatchGuestIn(header.parameters, codec_parameters, header.parameterSize)) return SCE_AJM_ERROR_INVALID_PARAMETER;
    }
    return Append(info, header, {}, {});
}

int APS5_VABI sceAjmBatchJobClearContext(AjmBatchInfo* info, uint32_t instance, void* result) {
    return Append(info, MakeHeader(JobKind::ClearContext, instance, result, sizeof(SidebandResult)), {}, {});
}

int APS5_VABI sceAjmBatchJobSetGaplessDecode(AjmBatchInfo* info, uint32_t instance, const void* gapless_decode, int reset, void* result) {
    auto header = MakeHeader(JobKind::SetGaplessDecode, instance, result, sizeof(SidebandResult));
    if (gapless_decode) {
        if (!CopyBatchGuestIn(header.parameters, gapless_decode, sizeof(SidebandGaplessDecode))) return SCE_AJM_ERROR_INVALID_PARAMETER;
    }
    header.parameterSize = gapless_decode ? sizeof(SidebandGaplessDecode) : 0;
    header.flags = reset ? 1 : 0;
    return Append(info, header, {}, {});
}

int APS5_VABI sceAjmBatchJobControl(AjmBatchInfo* info, uint32_t instance, uint64_t flags, const void* sideband_input, size_t sideband_input_size, void* sideband_output, size_t sideband_output_size) {
    auto header = MakeHeader(JobKind::Control, instance, sideband_output, sideband_output_size);
    header.flags = flags;
    header.inputCount = sideband_input_size != 0 ? 1 : 0;
    const AjmBuffer input{const_cast<void*>(sideband_input), sideband_input_size};
    const std::span<const AjmBuffer> inputs = header.inputCount ? std::span<const AjmBuffer>(&input, 1) : std::span<const AjmBuffer>{};
    return Append(info, header, inputs, {});
}

int AppendRun(AjmBatchInfo* info, std::uint32_t instance, std::uint64_t flags, const AjmBuffer* input_buffers, std::size_t input_buffers_num, const AjmBuffer* output_buffers, std::size_t output_buffers_num, void* sideband_output, std::size_t sideband_output_size, bool guestBufferLists, JobKind kind = JobKind::Run) {
    if (input_buffers_num > 0xffu || output_buffers_num > 0xffu) return SCE_AJM_ERROR_INVALID_PARAMETER;
    auto header = MakeHeader(kind, instance, sideband_output, sideband_output_size);
    header.flags = flags;
    header.inputCount = static_cast<std::uint32_t>(input_buffers_num);
    header.outputCount = static_cast<std::uint32_t>(output_buffers_num);
    AjmBatchInfo localInfo{};
    if (const int rejected = JobRejected(info, header, localInfo)) return rejected;
    if ((input_buffers_num && !input_buffers) || (output_buffers_num && !output_buffers)) throw std::runtime_error("AJM batch job with a null buffer list and a nonzero buffer count is not implemented");
    std::vector<AjmBuffer> copiedInputs;
    std::vector<AjmBuffer> copiedOutputs;
    std::span<const AjmBuffer> inputSpan(input_buffers, input_buffers_num);
    std::span<const AjmBuffer> outputSpan(output_buffers, output_buffers_num);
    if (guestBufferLists) {
        if (input_buffers_num) {
            copiedInputs.resize(input_buffers_num);
            if (!CopyBatchGuestIn(copiedInputs.data(), input_buffers, input_buffers_num * sizeof(AjmBuffer))) return SCE_AJM_ERROR_INVALID_PARAMETER;
            inputSpan = copiedInputs;
        }
        if (output_buffers_num) {
            copiedOutputs.resize(output_buffers_num);
            if (!CopyBatchGuestIn(copiedOutputs.data(), output_buffers, output_buffers_num * sizeof(AjmBuffer))) return SCE_AJM_ERROR_INVALID_PARAMETER;
            outputSpan = copiedOutputs;
        }
    }
    return AppendLoaded(info, localInfo, header, inputSpan, outputSpan);
}

int APS5_VABI sceAjmBatchJobRunSplit(AjmBatchInfo* info, uint32_t instance, uint64_t flags, const AjmBuffer* input_buffers, size_t input_buffers_num, const AjmBuffer* output_buffers, size_t output_buffers_num, void* sideband_output, size_t sideband_output_size) {
    if (!info || sideband_output_size < sizeof(SidebandResult)) return SCE_AJM_ERROR_INVALID_PARAMETER;
    if (input_buffers_num != 0 && !input_buffers) return SCE_AJM_ERROR_INVALID_PARAMETER;
    if (output_buffers_num != 0 && !output_buffers) return SCE_AJM_ERROR_INVALID_PARAMETER;
    AjmBatchInfo localInfo{};
    if (!CopyBatchGuestIn(&localInfo, info, sizeof(localInfo))) return SCE_AJM_ERROR_INVALID_PARAMETER;
    const std::uint64_t buffers = static_cast<std::uint64_t>(input_buffers_num) + output_buffers_num;
    const std::uint64_t limit = UINT64_MAX - sizeof(PackedJob);
    if (buffers < input_buffers_num || localInfo.offset > limit || buffers > (limit - localInfo.offset) / sizeof(AjmBuffer)) NotImplemented_nid_no_patch("sceAjmBatchJobRunSplit (a job size past 64 bits)");
    const std::uint64_t end = localInfo.offset + sizeof(PackedJob) + buffers * sizeof(AjmBuffer);
    if (end > localInfo.size) {
        localInfo.offset = end;
        if (!CopyBatchGuestOut(info, &localInfo, sizeof(localInfo))) return SCE_AJM_ERROR_INVALID_PARAMETER;
        return SCE_AJM_ERROR_JOB_CREATION;
    }
    if (input_buffers_num > 0xffu || output_buffers_num > 0xffu) NotImplemented_nid_no_patch("sceAjmBatchJobRunSplit (more than 255 input or output buffers in one job)");
    return AppendRun(info, instance, flags, input_buffers, input_buffers_num, output_buffers, output_buffers_num, sideband_output, sideband_output_size, true);
}

int APS5_VABI sceAjmBatchJobRun(AjmBatchInfo* info, uint32_t instance, uint64_t flags, const void* data_input, size_t data_input_size, void* data_output, size_t data_output_size, void* sideband_output, size_t sideband_output_size) {
    const AjmBuffer input{const_cast<void*>(data_input), data_input_size};
    const AjmBuffer output{data_output, data_output_size};
    return AppendRun(info, instance, flags, &input, 1, &output, 1, sideband_output, sideband_output_size, false);
}

int APS5_VABI sceAjmBatchJobSetResampleParameters(AjmBatchInfo* info, uint32_t instance, float ratio, uint32_t flags, void* result) {
    AJM_TRACE("[ajm] instance %u call %s: resample flags 0x%x ratio %.9g\n", instance, __func__, flags, static_cast<double>(ratio));
    if (!ValidResampleRatio(ratio)) return SCE_AJM_ERROR_INVALID_PARAMETER;
    auto header = MakeHeader(JobKind::SetResampleParameters, instance, result, sizeof(SidebandResult));
    std::memcpy(header.parameters, &ratio, sizeof(ratio));
    header.parameterSize = sizeof(ratio);
    return Append(info, header, {}, {});
}

int APS5_VABI sceAjmBatchJobSetResampleParametersEx(AjmBatchInfo* info, uint32_t instance, float ratio_start, float ratio_change_per_sample, uint32_t flags, void* result) {
    AJM_TRACE("[ajm] instance %u call %s: resample flags 0x%x ratio %.9g change %.9g\n", instance, __func__, flags, static_cast<double>(ratio_start), static_cast<double>(ratio_change_per_sample));
    if (!ValidResampleRatio(ratio_start) || !std::isfinite(ratio_change_per_sample)) return SCE_AJM_ERROR_INVALID_PARAMETER;
    auto header = MakeHeader(JobKind::SetResampleParameters, instance, result, sizeof(SidebandResult));
    const float parameters[2] = {ratio_start, ratio_change_per_sample};
    std::memcpy(header.parameters, parameters, sizeof(parameters));
    header.parameterSize = sizeof(parameters);
    return Append(info, header, {}, {});
}

int APS5_VABI sceAjmBatchJobGetResampleInfo(AjmBatchInfo* info, uint32_t instance, void* result) {
    return Append(info, MakeHeader(JobKind::GetResampleInfo, instance, result, sizeof(SidebandResult) + sizeof(SidebandResampleInfo)), {}, {});
}

int APS5_VABI sceAjmBatchJobDecode(AjmBatchInfo* info, uint32_t instance, const void* bitstream_input, size_t bitstream_input_size, void* pcm_output, size_t pcm_output_size, void* result) {
    return sceAjmBatchJobRun(info, instance, SIDEBAND_STREAM, bitstream_input, bitstream_input_size, pcm_output, pcm_output_size, result, sizeof(SidebandResult) + sizeof(SidebandStream));
}

int APS5_VABI sceAjmBatchJobDecodeSplit(AjmBatchInfo* info, uint32_t instance, const AjmBuffer* input_buffers, size_t input_buffers_num, const AjmBuffer* output_buffers, size_t output_buffers_num, void* result) {
    return AppendRun(info, instance, SIDEBAND_STREAM, input_buffers, input_buffers_num, output_buffers, output_buffers_num, result, sizeof(SidebandResult) + sizeof(SidebandStream), true);
}

int APS5_VABI sceAjmBatchJobDecodeSingle(AjmBatchInfo* info, uint32_t instance, const void* bitstream_input, size_t bitstream_input_size, void* pcm_output, size_t pcm_output_size, void* result) {
    const AjmBuffer input{const_cast<void*>(bitstream_input), bitstream_input_size};
    const AjmBuffer output{pcm_output, pcm_output_size};
    return AppendRun(info, instance, SIDEBAND_STREAM, &input, 1, &output, 1, result, sizeof(SidebandResult) + sizeof(SidebandStream), false, JobKind::RunSingleFrame);
}

int APS5_VABI sceAjmBatchJobGetGaplessDecode(AjmBatchInfo* info, uint32_t instance, void* result) {
    return AppendRun(info, instance, SIDEBAND_GAPLESS_DECODE, nullptr, 0, nullptr, 0, result, sizeof(SidebandResult) + sizeof(SidebandGaplessDecode), false);
}

int APS5_VABI sceAjmBatchJobGetInfo(AjmBatchInfo* info, uint32_t instance, void* result) {
    return AppendRun(info, instance, SIDEBAND_FORMAT, nullptr, 0, nullptr, 0, result, sizeof(SidebandResult) + sizeof(SidebandFormat), false);
}

int APS5_VABI sceAjmBatchJobGetCodecInfo(AjmBatchInfo* info, uint32_t instance, void* result, size_t result_size) {
    return AppendRun(info, instance, RUN_GET_CODEC_INFO, nullptr, 0, nullptr, 0, result, result_size, false);
}

int APS5_VABI sceAjmBatchJobGetStatistics(AjmBatchInfo* info, float interval, void* result) {
    (void)interval;
    return Append(info, MakeHeader(JobKind::GetStatistics, 0, result, 24), {}, {});
}

int APS5_VABI sceAjmBatchStart(uint32_t context, const AjmBatchInfo* info, int priority, AjmBatchError* error, uint32_t* batch) {
    if (context == 0 || context >= g_nextContext.load(std::memory_order_relaxed)) return SCE_AJM_ERROR_INVALID_CONTEXT;
    if (!info || !batch) return SCE_AJM_ERROR_INVALID_PARAMETER;
    AjmBatchInfo localInfo{};
    if (!CopyGuestIn(&localInfo, info, sizeof(localInfo))) return SCE_AJM_ERROR_INVALID_PARAMETER;
    if (!localInfo.p_buffer || localInfo.offset > localInfo.size || localInfo.offset == 0) return SCE_AJM_ERROR_INVALID_PARAMETER;
    if (priority < SCE_AJM_PRIORITY_MIN || priority > SCE_AJM_PRIORITY_MAX) return SCE_AJM_ERROR_INVALID_PRIORITY;
    AJM_TRACE("[ajm] batch start: context %u, priority %d, %llu of %llu buffer bytes used\n", context, priority, static_cast<unsigned long long>(localInfo.offset), static_cast<unsigned long long>(localInfo.size));
    const auto batchAddress = reinterpret_cast<std::uintptr_t>(localInfo.p_buffer);
    if (localInfo.offset > std::numeric_limits<std::uintptr_t>::max() - batchAddress) return SCE_AJM_ERROR_INVALID_PARAMETER;
    const auto* cursor = static_cast<const std::uint8_t*>(localInfo.p_buffer);
    auto remaining = localInfo.offset;
    struct ParsedJob {
        JobHeader header;
        std::vector<AjmBuffer> buffers;
    };
    std::vector<ParsedJob> jobs;
    while (remaining != 0) {
        if (remaining < sizeof(PackedJob)) NotImplemented_nid_no_patch("AJM batch contains a truncated private job header");
        PackedJob record{};
        if (!CopyGuestIn(&record, cursor, sizeof(record))) return SCE_AJM_ERROR_INVALID_PARAMETER;
        const std::size_t bufferCount = static_cast<std::size_t>(record.inputCount) + record.outputCount;
        const std::size_t parameterBytes = (static_cast<std::size_t>(record.parameterSize) + 7u) & ~std::size_t{7};
        const std::size_t requiredBytes = sizeof(PackedJob) + bufferCount * sizeof(AjmBuffer) + parameterBytes;
        if (record.parameterSize > sizeof(JobHeader::parameters) || record.bytes < requiredBytes || record.bytes > remaining) NotImplemented_nid_no_patch("AJM batch contains an invalid private job size");
        const auto baseAddress = reinterpret_cast<std::uintptr_t>(cursor);
        if (record.bytes - 1 > std::numeric_limits<std::uintptr_t>::max() - baseAddress) return SCE_AJM_ERROR_INVALID_PARAMETER;
        ParsedJob& parsed = jobs.emplace_back();
        JobHeader& job = parsed.header;
        job.kind = static_cast<JobKind>(record.kind);
        job.bytes = record.bytes;
        job.instance = record.instance;
        job.flags = record.flags;
        job.sideband = record.sideband;
        job.sidebandSize = record.sidebandSize;
        job.inputCount = record.inputCount;
        job.outputCount = record.outputCount;
        job.parameterSize = record.parameterSize;
        parsed.buffers.resize(bufferCount);
        if (!parsed.buffers.empty() && !CopyGuestIn(parsed.buffers.data(), cursor + sizeof(record), parsed.buffers.size() * sizeof(AjmBuffer))) return SCE_AJM_ERROR_INVALID_PARAMETER;
        if (record.parameterSize && !CopyGuestIn(job.parameters, cursor + sizeof(record) + parsed.buffers.size() * sizeof(AjmBuffer), record.parameterSize)) return SCE_AJM_ERROR_INVALID_PARAMETER;
        remaining -= record.bytes;
        if (remaining != 0) cursor += record.bytes;
    }
    return RunRegisteredBatch(context, error, batch, jobs);
}

std::map<std::uint32_t, BatchEntry>::iterator WaitCompletedBatch(std::unique_lock<std::mutex>& lock, std::uint32_t context, std::uint32_t batch, bool waitForReservation) {
    const auto pending = [&](const auto it) {
        return it != g_batches.end() && it->second.context == context && (!it->second.completed || (waitForReservation && it->second.waiting));
    };
    if (const auto hook = g_batchWaitEnterHook.load(std::memory_order_acquire); hook && pending(g_batches.find(batch))) {
        hook(batch);
    }
    g_batchCv.wait(lock, [&]() {
        return !pending(g_batches.find(batch));
    });
    const auto found = g_batches.find(batch);
    if (found == g_batches.end() || found->second.context != context) return g_batches.end();
    return found;
}

int APS5_VABI sceAjmBatchWait(uint32_t context, uint32_t batch, uint32_t timeout, AjmBatchError* error) {
    if (context == 0 || context >= g_nextContext.load(std::memory_order_relaxed)) return SCE_AJM_ERROR_INVALID_CONTEXT;
    (void)timeout;
    std::unique_lock lock(g_batchLock);
    const auto found = WaitCompletedBatch(lock, context, batch, true);
    if (found == g_batches.end()) return SCE_AJM_ERROR_INVALID_BATCH;
    if (!error) {
        g_batches.erase(found);
        lock.unlock();
        g_batchCv.notify_all();
        return 0;
    }
    struct WaitReservationGuard {
        std::uint32_t batchId = 0;
        bool reserved = false;
        ~WaitReservationGuard() {
            if (!reserved) return;
            {
                std::lock_guard guardLock(g_batchLock);
                if (const auto it = g_batches.find(batchId); it != g_batches.end()) it->second.waiting = false;
            }
            g_batchCv.notify_all();
        }
    } reservation{batch, true};
    found->second.waiting = true;
    lock.unlock();
    constexpr AjmBatchError cleared{};
    const bool copied = CopyGuestOut(error, &cleared, sizeof(cleared));
    lock.lock();
    reservation.reserved = false;
    if (!copied) {
        if (const auto it = g_batches.find(batch); it != g_batches.end()) it->second.waiting = false;
        lock.unlock();
        g_batchCv.notify_all();
        return SCE_AJM_ERROR_INVALID_PARAMETER;
    }
    g_batches.erase(batch);
    lock.unlock();
    g_batchCv.notify_all();
    return 0;
}

int APS5_VABI sceAjmBatchCancel(uint32_t context, uint32_t batch) {
    if (context == 0 || context >= g_nextContext.load(std::memory_order_relaxed)) return SCE_AJM_ERROR_INVALID_CONTEXT;
    std::unique_lock lock(g_batchLock);
    const auto found = WaitCompletedBatch(lock, context, batch, false);
    return found != g_batches.end() ? 0 : SCE_AJM_ERROR_INVALID_BATCH;
}

int APS5_VABI sceAjmBatchErrorDump(const AjmBatchInfo* info, AjmBatchError* error) {
    (void)info;
    if (error) {
        constexpr AjmBatchError localError{};
        const bool copied = GuestCopyOut_nid_no_patch(error, &localError, sizeof(localError));
        if (!copied) return SCE_AJM_ERROR_INVALID_PARAMETER;
    }
    return 0;
}

void* APS5_VABI sceAjmBatchJobControlBufferRa(void* position, uint32_t instance, uint64_t flags, const void* sideband_input, size_t sideband_input_size, void* sideband_output, size_t sideband_output_size, void* return_address) {
    std::vector<std::uint8_t> job = LoadConsoleJob(position, 2 * CONSOLE_WORDS_BYTES + (return_address ? CONSOLE_BUFFER_BYTES : 0) + 2 * CONSOLE_BUFFER_BYTES);
    auto* at = BeginConsoleJob(job.data(), return_address);
    at = KeepConsoleBuffer(at, ConsoleChunk::InputControlBuffer, sideband_input, sideband_input_size);
    at = KeepConsoleFlags(at, ConsoleChunk::ControlFlags, flags & CONSOLE_CONTROL_FLAGS);
    at = KeepConsoleBuffer(at, ConsoleChunk::OutputControlBuffer, sideband_output, sideband_output_size);
    EndConsoleJob(job.data(), at, instance);
    return StoreConsoleJob(position, job);
}

void* APS5_VABI sceAjmBatchJobRunSplitBufferRa(void* position, uint32_t instance, uint64_t flags, const AjmBuffer* input_buffers, size_t input_buffers_num, const AjmBuffer* output_buffers, size_t output_buffers_num, void* sideband_output, size_t sideband_output_size, void* return_address) {
    if ((input_buffers_num && !input_buffers) || (output_buffers_num && !output_buffers)) NotImplemented_nid_no_patch("AJM batch job with a null buffer list and a nonzero buffer count");
    return BuildRunJob(position, instance, flags, input_buffers, input_buffers_num, output_buffers, output_buffers_num, sideband_output, sideband_output_size, return_address);
}

void* APS5_VABI sceAjmBatchJobRunBufferRa(void* position, uint32_t instance, uint64_t flags, const void* data_input, size_t data_input_size, void* data_output, size_t data_output_size, void* sideband_output, size_t sideband_output_size, void* return_address) {
    const AjmBuffer input{const_cast<void*>(data_input), data_input_size};
    const AjmBuffer output{data_output, data_output_size};
    return BuildRunJob(position, instance, flags, &input, 1, &output, 1, sideband_output, sideband_output_size, return_address);
}

void* APS5_VABI sceAjmBatchJobInlineBuffer(void* position, const void* data_input, size_t data_input_size, const void** batch_address) {
    const std::size_t size = (data_input_size + 7) & ~std::size_t{7};
    std::vector<std::uint8_t> header = LoadConsoleJob(position, CONSOLE_WORDS_BYTES);
    KeepConsoleWords(header.data(), ~0x1Fu, static_cast<std::uint32_t>(ConsoleChunk::InlineBuffer), static_cast<std::uint32_t>(size));
    auto* at = static_cast<std::uint8_t*>(StoreConsoleJob(position, header));
    const auto source = reinterpret_cast<std::uintptr_t>(data_input);
    const auto destination = reinterpret_cast<std::uintptr_t>(at);
    std::array<std::uint8_t, 4096> staging;
    for (std::size_t offset = 0; offset < data_input_size;) {
        const std::size_t count = std::min(staging.size(), data_input_size - offset);
        CopyBatchIn(staging.data(), reinterpret_cast<const void*>(source + offset), count, "AJM inline buffer input is unreadable");
        CopyBatchOut(reinterpret_cast<void*>(destination + offset), staging.data(), count, "AJM inline buffer data is unwritable");
        offset += count;
    }
    const void* address = at;
    if (batch_address) CopyBatchOut(batch_address, &address, sizeof(address), "AJM inline buffer address output is unwritable");
    return at + size;
}

int APS5_VABI sceAjmBatchStartBuffer(uint32_t context, const uint8_t* batch, uint32_t batch_size, int priority, AjmBatchError* error, uint32_t* batch_id) {
    if (context == 0 || context >= g_nextContext.load(std::memory_order_relaxed)) return SCE_AJM_ERROR_INVALID_CONTEXT;
    if (!batch_id || !batch) return SCE_AJM_ERROR_INVALID_PARAMETER;
    AJM_TRACE("[ajm] batch start buffer: context %u, priority %d, %u bytes\n", context, priority, batch_size);
    std::vector<ConsoleJob> jobs;
    std::vector<std::uint8_t> jobStorage;
    ConsoleRefusal refusal;
    const auto batchAddress = reinterpret_cast<std::uintptr_t>(batch);
    if (batch_size > std::numeric_limits<std::uintptr_t>::max() - batchAddress) return SCE_AJM_ERROR_INVALID_PARAMETER;
    std::size_t offset = 0;
    bool accepted = batch_size % 8 == 0;
    while (accepted && offset < batch_size) {
        const std::uint8_t* guestJob = batch + offset;
        refusal = ConsoleRefusal{};
        refusal.job = guestJob;
        if (batch_size - offset < 8) {
            accepted = false;
            break;
        }
        std::uint32_t words[2];
        if (!CopyGuestIn(words, guestJob, sizeof(words))) return SCE_AJM_ERROR_INVALID_PARAMETER;
        const std::size_t bodyOffset = offset + sizeof(words);
        if (words[1] > batch_size - bodyOffset) {
            accepted = false;
            break;
        }
        const auto kind = ConsoleChunkKind(words[0]);
        if (kind == ConsoleChunk::Job) {
            if (words[1] == 0) {
                refusal.offset = sizeof(words);
                accepted = false;
                break;
            }
            if (!CopyGuestInChunked(jobStorage, batch + bodyOffset, words[1])) {
                return SCE_AJM_ERROR_INVALID_PARAMETER;
            }
            accepted = ReadConsoleJob(ConsoleChunkPayload(words[0]), guestJob, jobStorage.data(), jobStorage.data() + jobStorage.size(), jobs.emplace_back(), refusal);
        } else if (kind != ConsoleChunk::InlineBuffer) {
            NotImplemented_nid_no_patch(("sceAjmBatchStartBuffer (batch chunk kind " + std::to_string(static_cast<unsigned>(kind)) + ")").c_str());
        }
        offset = bodyOffset + words[1];
    }
    if (!accepted) {
        if (error) {
            const AjmBatchError failure{refusal.code, refusal.job, refusal.offset, refusal.returnAddress};
            if (!CopyGuestOut(error, &failure, sizeof(failure))) return SCE_AJM_ERROR_INVALID_PARAMETER;
        }
        return SCE_AJM_ERROR_MALFORMED_BATCH;
    }
    return RunRegisteredBatch(context, error, batch_id, jobs);
}

}

void AjmSetBatchWaitEnterHook_nid_no_patch(void (*hook)(uint32_t batch)) {
    g_batchWaitEnterHook.store(hook, std::memory_order_release);
}
