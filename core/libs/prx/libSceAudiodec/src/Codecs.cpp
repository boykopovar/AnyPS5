#include "prx/libSceAudiodec/src/Codecs.hpp"
#include "prx/libc/include/General.hpp"

#include "libatrac9.h"
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/log.h>
}

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace Audiodec {

namespace {

constexpr std::uint32_t AAC_SAMPLE_RATES[13] = {96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000, 7350};

void convertFltpToS16(const float* const* src, std::size_t channels, std::size_t samples, std::uint8_t* out) {
    const auto toS16 = [](float v) {
        return static_cast<std::int16_t>(std::clamp<long>(std::lrint(static_cast<double>(v) * 32768.0), -32768L, 32767L));
    };
    if (channels == 1) {
        const float* ch0 = src[0];
        for (std::size_t s = 0; s < samples; ++s) {
            const std::int16_t sample = toS16(ch0[s]);
            std::memcpy(out + s * sizeof(sample), &sample, sizeof(sample));
        }
        return;
    }
    if (channels == 2) {
        const float* ch0 = src[0];
        const float* ch1 = src[1];
        for (std::size_t s = 0; s < samples; ++s) {
            const std::int16_t s0 = toS16(ch0[s]);
            const std::int16_t s1 = toS16(ch1[s]);
            std::memcpy(out + (s * 2) * sizeof(s0), &s0, sizeof(s0));
            std::memcpy(out + (s * 2 + 1) * sizeof(s1), &s1, sizeof(s1));
        }
        return;
    }
    for (std::size_t s = 0; s < samples; ++s) {
        for (std::size_t c = 0; c < channels; ++c) {
            const std::int16_t sample = toS16(src[c][s]);
            std::memcpy(out, &sample, sizeof(sample));
            out += sizeof(sample);
        }
    }
}

void convertS16pToF32(const std::int16_t* const* src, std::size_t channels, std::size_t samples, std::uint8_t* out) {
    constexpr float invScale = 1.0f / 32768.0f;
    if (channels == 1) {
        const std::int16_t* ch0 = src[0];
        for (std::size_t s = 0; s < samples; ++s) {
            const float sample = static_cast<float>(ch0[s]) * invScale;
            std::memcpy(out + s * sizeof(sample), &sample, sizeof(sample));
        }
        return;
    }
    if (channels == 2) {
        const std::int16_t* ch0 = src[0];
        const std::int16_t* ch1 = src[1];
        for (std::size_t s = 0; s < samples; ++s) {
            const float s0 = static_cast<float>(ch0[s]) * invScale;
            const float s1 = static_cast<float>(ch1[s]) * invScale;
            std::memcpy(out + (s * 2) * sizeof(s0), &s0, sizeof(s0));
            std::memcpy(out + (s * 2 + 1) * sizeof(s1), &s1, sizeof(s1));
        }
        return;
    }
    for (std::size_t s = 0; s < samples; ++s) {
        for (std::size_t c = 0; c < channels; ++c) {
            const float sample = static_cast<float>(src[c][s]) * invScale;
            std::memcpy(out, &sample, sizeof(sample));
            out += sizeof(sample);
        }
    }
}

template<typename T>
void interleavePlanarSameWidth(const T* const* src, std::size_t channels, std::size_t samples, std::uint8_t* out) {
    if (channels == 1) {
        std::memcpy(out, src[0], samples * sizeof(T));
        return;
    }
    if (channels == 2) {
        const T* ch0 = src[0];
        const T* ch1 = src[1];
        for (std::size_t s = 0; s < samples; ++s) {
            std::memcpy(out + (s * 2) * sizeof(T), &ch0[s], sizeof(T));
            std::memcpy(out + (s * 2 + 1) * sizeof(T), &ch1[s], sizeof(T));
        }
        return;
    }
    for (std::size_t s = 0; s < samples; ++s) {
        for (std::size_t c = 0; c < channels; ++c) {
            std::memcpy(out, &src[c][s], sizeof(T));
            out += sizeof(T);
        }
    }
}

void convertFrameSamples(const AVFrame* frame, AVSampleFormat format, std::size_t channels, std::size_t samples,
                         std::int32_t wordSize, std::uint8_t* out) {
    if (format == AV_SAMPLE_FMT_FLTP) {
        const auto* const* src = reinterpret_cast<const float* const*>(frame->extended_data);
        if (wordSize == WORD_SIZE_FLOAT) interleavePlanarSameWidth(src, channels, samples, out);
        else convertFltpToS16(src, channels, samples, out);
        return;
    }
    const auto* const* src = reinterpret_cast<const std::int16_t* const*>(frame->extended_data);
    if (wordSize == WORD_SIZE_FLOAT) convertS16pToF32(src, channels, samples, out);
    else interleavePlanarSameWidth(src, channels, samples, out);
}

struct PacketDeleter {
    void operator()(AVPacket* packet) const { av_packet_free(&packet); }
};

struct FrameDeleter {
    void operator()(AVFrame* frame) const { av_frame_free(&frame); }
};

struct DecodeScratchGuard {
    AVPacket* packet;
    AVFrame* frame;
    ~DecodeScratchGuard() {
        av_packet_unref(packet);
        av_frame_unref(frame);
    }
};

class FfmpegDecoder : public Decoder {
public:
    FfmpegDecoder(AVCodecID id, std::int32_t wordSize, std::vector<std::uint8_t> extradata = {}) : wordSize(wordSize), extradata(std::move(extradata)), id(id) {
        static const bool quiet = (av_log_set_level(AV_LOG_QUIET), true);
        (void)quiet;
        packet.reset(av_packet_alloc());
        frame.reset(av_frame_alloc());
        if (!packet || !frame) throw std::bad_alloc();
        open();
    }

    ~FfmpegDecoder() override { avcodec_free_context(&context); }

    void Reset() override {
        if (context) avcodec_flush_buffers(context);
    }

protected:
    DecodeResult decodePacket(const std::uint8_t* data, std::size_t size, std::vector<std::uint8_t>& pcm, std::size_t pcmSize) {
        if (!context || !std::in_range<int>(size)) return {DecodeStatus::InvalidData};
        DecodeScratchGuard scratchGuard{packet.get(), frame.get()};
        packet->data = const_cast<std::uint8_t*>(data);
        packet->size = static_cast<int>(size);
        DecodeResult result{};
        result.consumed = size;
        if (avcodec_send_packet(context, packet.get()) < 0) result.status = DecodeStatus::InvalidData;
        while (result.status == DecodeStatus::Ok && avcodec_receive_frame(context, frame.get()) == 0) {
            const auto format = static_cast<AVSampleFormat>(frame->format);
            if (format != AV_SAMPLE_FMT_FLTP && format != AV_SAMPLE_FMT_S16P) throw std::runtime_error("libSceAudiodec: FFmpeg sample format " + std::to_string(frame->format) + " is not converted");
            const auto channels = static_cast<std::size_t>(frame->ch_layout.nb_channels);
            const auto samples = static_cast<std::size_t>(frame->nb_samples);
            const std::size_t sampleBytes = wordSize == WORD_SIZE_FLOAT ? 4 : 2;
            if (channels != 0 && samples > (pcmSize - result.produced) / channels / sampleBytes) {
                result.status = DecodeStatus::NotEnoughRoom;
            } else {
                const std::size_t frameBytes = samples * channels * sampleBytes;
                pcm.resize(result.produced + frameBytes);
                convertFrameSamples(frame.get(), format, channels, samples, wordSize, pcm.data() + result.produced);
                result.produced += frameBytes;
            }
            result.channels = static_cast<std::uint32_t>(channels);
            result.sampleRate = static_cast<std::uint32_t>(frame->sample_rate);
            result.highEfficiency = context->profile == AV_PROFILE_AAC_HE || context->profile == AV_PROFILE_AAC_HE_V2;
            av_frame_unref(frame.get());
        }
        return result;
    }

    bool hasOpenContext() const { return context && avcodec_is_open(context); }

    void reopen(std::vector<std::uint8_t> replacement) {
        avcodec_free_context(&context);
        extradata = std::move(replacement);
        open();
    }

    bool tryReopen(std::vector<std::uint8_t> replacement) {
        try {
            reopen(std::move(replacement));
            return true;
        } catch (const std::runtime_error& error) {
            APS5_LOG_ERR("%s", error.what());
            return false;
        }
    }

private:
    void open() {
        const AVCodec* codec = avcodec_find_decoder(id);
        context = codec ? avcodec_alloc_context3(codec) : nullptr;
        if (!context) throw std::runtime_error("libSceAudiodec: cannot allocate an FFmpeg decoder");
        if (!extradata.empty()) {
            context->extradata = static_cast<std::uint8_t*>(av_mallocz(extradata.size() + AV_INPUT_BUFFER_PADDING_SIZE));
            if (!context->extradata) throw std::bad_alloc();
            std::memcpy(context->extradata, extradata.data(), extradata.size());
            context->extradata_size = static_cast<int>(extradata.size());
        }
        if (const int status = avcodec_open2(context, codec, nullptr); status < 0) {
            avcodec_free_context(&context);
            char reason[AV_ERROR_MAX_STRING_SIZE]{};
            av_strerror(status, reason, sizeof(reason));
            std::string config;
            for (const auto byte : extradata) {
                char hex[4];
                std::snprintf(hex, sizeof(hex), "%02x", byte);
                config += hex;
            }
            throw std::runtime_error("libSceAudiodec: cannot open the FFmpeg " + std::string(avcodec_get_name(id)) + " decoder" + (config.empty() ? "" : " (config " + config + ")") + ": " + reason);
        }
    }

    std::int32_t wordSize;
    std::vector<std::uint8_t> extradata;
    AVCodecID id;
    AVCodecContext* context = nullptr;
    std::unique_ptr<AVPacket, PacketDeleter> packet;
    std::unique_ptr<AVFrame, FrameDeleter> frame;
};

class Mp3Decoder final : public FfmpegDecoder {
public:
    explicit Mp3Decoder(std::int32_t wordSize) : FfmpegDecoder(AV_CODEC_ID_MP3, wordSize) {}

    DecodeResult Decode(const std::uint8_t* data, std::size_t size, std::vector<std::uint8_t>& pcm, std::size_t pcmSize) override {
        Mp3Header header{};
        if (!ParseMp3Header(data, size, header)) return {DecodeStatus::InvalidData};
        if (header.frameBytes > size) return {DecodeStatus::PartialInput};
        DecodeResult result = decodePacket(data, header.frameBytes, pcm, pcmSize);
        result.mp3 = header;
        return result;
    }

    bool HasFrameHeader() const override { return true; }

    std::size_t InputBytes(const std::uint8_t* data, std::size_t size, std::size_t declared) const override {
        if (size < 4) return std::min<std::size_t>(declared, 4);
        Mp3Header header{};
        return ParseMp3Header(data, size, header) ? std::min(declared, std::max(size, header.frameBytes)) : size;
    }
};

class BitReader {
public:
    BitReader(const std::uint8_t* data, std::size_t size) : data(data), bits(size * 8) {}

    std::uint32_t Get(std::size_t width) {
        if (width > bits - position) {
            exhausted = true;
            position = bits;
            return 0;
        }
        std::uint32_t value = 0;
        for (; width > 0; --width, ++position) value = value << 1 | (data[position / 8] >> (7 - position % 8) & 1u);
        return value;
    }

    void Align() { position = (position + 7) / 8 * 8; }
    std::size_t Bytes() const { return position / 8; }
    bool Exhausted() const { return exhausted; }

private:
    const std::uint8_t* data;
    std::size_t bits;
    std::size_t position = 0;
    bool exhausted = false;
};

class BitWriter {
public:
    void Put(std::uint32_t value, int width) {
        for (int bit = width - 1; bit >= 0; --bit, ++bits) {
            if (bits % 8 == 0) bytes.push_back(0);
            bytes.back() |= static_cast<std::uint8_t>((value >> bit & 1) << (7 - bits % 8));
        }
    }

    void Align() { bits = bytes.size() * 8; }
    std::vector<std::uint8_t> Take() { return std::move(bytes); }

private:
    std::vector<std::uint8_t> bytes;
    std::size_t bits = 0;
};

constexpr std::uint32_t AAC_DATA_STREAM_ELEMENT = 4;
constexpr std::uint32_t AAC_PROGRAM_CONFIG_ELEMENT = 5;
constexpr std::uint32_t AAC_FILL_ELEMENT = 6;

struct AacProgramConfig {
    std::uint32_t channels = 0;
    std::vector<std::uint8_t> element;
};

bool seekProgramConfigElement(BitReader& reader) {
    while (!reader.Exhausted()) {
        const std::uint32_t type = reader.Get(3);
        if (type == AAC_PROGRAM_CONFIG_ELEMENT) return true;
        if (type == AAC_DATA_STREAM_ELEMENT) {
            reader.Get(4);
            const bool aligned = reader.Get(1) != 0;
            std::uint32_t count = reader.Get(8);
            if (count == 255) count += reader.Get(8);
            if (aligned) reader.Align();
            reader.Get(std::size_t{count} * 8);
        } else if (type == AAC_FILL_ELEMENT) {
            std::uint32_t count = reader.Get(4);
            if (count == 15) count += reader.Get(8) - 1;
            reader.Get(std::size_t{count} * 8);
        } else {
            return false;
        }
    }
    return false;
}

bool parseProgramConfigElement(BitReader& reader, AacProgramConfig& program) {
    BitWriter writer;
    const auto copy = [&](int width) {
        const std::uint32_t value = reader.Get(static_cast<std::size_t>(width));
        writer.Put(value, width);
        return value;
    };
    writer.Put(AAC_PROGRAM_CONFIG_ELEMENT, 3);
    copy(4 + 2 + 4);
    const std::uint32_t front = copy(4);
    const std::uint32_t side = copy(4);
    const std::uint32_t back = copy(4);
    const std::uint32_t lowFrequency = copy(2);
    const std::uint32_t associatedData = reader.Get(3);
    writer.Put(0, 3);
    const std::uint32_t coupling = copy(4);
    for (const std::size_t mixdownBits : {4, 4, 3}) {
        if (reader.Get(1) != 0) reader.Get(mixdownBits);
        writer.Put(0, 1);
    }
    program.channels = lowFrequency;
    for (std::uint32_t index = 0; index < front + side + back; ++index) program.channels += 1 + (copy(5) >> 4);
    for (std::uint32_t index = 0; index < lowFrequency; ++index) copy(4);
    reader.Get(associatedData * 4);
    for (std::uint32_t index = 0; index < coupling; ++index) copy(5);
    reader.Align();
    writer.Align();
    const std::uint32_t commentBytes = reader.Get(8);
    writer.Put(0, 8);
    for (std::uint32_t index = 0; index < commentBytes; ++index) reader.Get(8);
    if (reader.Exhausted() || program.channels == 0) return false;
    program.element = writer.Take();
    return true;
}

struct AacLayout {
    std::uint32_t objectType;
    std::uint32_t samplingIndex;
    std::uint32_t channelConfiguration;
    std::vector<std::uint8_t> programConfigElement;
    bool operator==(const AacLayout&) const = default;
};

enum class Sbr {
    Implicit,
    Absent,
    WithoutParametricStereo,
};

std::vector<std::uint8_t> audioSpecificConfig(const AacLayout& layout, Sbr sbr, std::uint32_t sbrSampleRate) {
    BitWriter writer;
    const auto put = [&](std::uint32_t value, int width) { writer.Put(value, width); };
    put(layout.objectType, 5);
    put(layout.samplingIndex, 4);
    put(layout.channelConfiguration, 4);
    put(0, 3);
    if (sbr == Sbr::Implicit) return writer.Take();
    put(0x2B7, 11);
    put(5, 5);
    put(sbr == Sbr::WithoutParametricStereo, 1);
    if (sbr == Sbr::WithoutParametricStereo) {
        const auto* rate = std::find(std::begin(AAC_SAMPLE_RATES), std::end(AAC_SAMPLE_RATES), sbrSampleRate);
        if (rate == std::end(AAC_SAMPLE_RATES)) {
            put(15, 4);
            put(sbrSampleRate, 24);
        } else {
            put(static_cast<std::uint32_t>(rate - std::begin(AAC_SAMPLE_RATES)), 4);
        }
        put(0x548, 11);
        put(0, 1);
    }
    return writer.Take();
}

class AacDecoder final : public FfmpegDecoder {
public:
    AacDecoder(std::int32_t wordSize, bool adts, bool highEfficiency, std::vector<AacLayout> layouts)
        : FfmpegDecoder(AV_CODEC_ID_AAC, wordSize, layouts.empty() ? std::vector<std::uint8_t>{} : audioSpecificConfig(layouts.front(), highEfficiency ? Sbr::Implicit : Sbr::Absent, 0)),
          adts(adts), highEfficiency(highEfficiency), sbr(highEfficiency ? Sbr::Implicit : Sbr::Absent), createdLayouts(layouts), layouts(std::move(layouts)) {}

    void Reset() override {
        if (layoutUncertain && hasOpenContext()) return FfmpegDecoder::Reset();
        const Sbr createdSbr = highEfficiency ? Sbr::Implicit : Sbr::Absent;
        if (adts && layouts == createdLayouts && sbr == createdSbr && hasOpenContext()) return FfmpegDecoder::Reset();
        layouts = createdLayouts;
        sbr = createdSbr;
        reopen(layouts.empty() ? std::vector<std::uint8_t>{} : audioSpecificConfig(layouts.front(), sbr, 0));
    }

    DecodeResult Decode(const std::uint8_t* data, std::size_t size, std::vector<std::uint8_t>& pcm, std::size_t pcmSize) override {
        if (!adts) return decodeAccessUnit(data, size, pcm, pcmSize);
        if (size < 7 || !adtsSync(data)) return {DecodeStatus::InvalidData};
        const std::size_t frameBytes = adtsFrameBytes(data);
        const std::size_t headerBytes = (data[1] & 1) != 0 ? 7 : 9;
        if (frameBytes <= headerBytes) return {DecodeStatus::InvalidData};
        if (frameBytes > size) return {DecodeStatus::PartialInput};
        if (headerBytes == 9 && (data[6] & 3) != 0) {
            const std::vector<std::uint8_t> unprotected = withoutBlockChecks(data, frameBytes);
            if (unprotected.empty()) return {DecodeStatus::InvalidData};
            DecodeResult result = Decode(unprotected.data(), unprotected.size(), pcm, pcmSize);
            result.consumed = frameBytes;
            return result;
        }
        const std::uint8_t* block = data + headerBytes;
        std::size_t blockBytes = frameBytes - headerBytes;
        AacLayout layout{(data[2] >> 6) + 1u, data[2] >> 2 & 15u, (data[2] & 1u) << 2 | data[3] >> 6, {}};
        if (layout.channelConfiguration == 0) {
            if (!takeProgramConfig(block, blockBytes)) return {DecodeStatus::InvalidData};
            layout.channelConfiguration = programConfig.channels == 1 ? 1 : 2;
            layout.programConfigElement = programConfig.element;
        } else {
            programConfig = {};
        }
        if (layouts.empty() || layouts.front() != layout) {
            layouts = {layout};
            sbr = highEfficiency ? Sbr::Implicit : Sbr::Absent;
            programConfigPending = !layout.programConfigElement.empty();
            layoutUncertain = false;
            if (!tryReopen(audioSpecificConfig(layout, sbr, 0))) return {DecodeStatus::InvalidData};
        }
        const bool carriesProgramConfig = block != data + headerBytes;
        const bool sendProgramConfig = programConfigPending || (layoutUncertain && carriesProgramConfig);
        std::vector<std::uint8_t> configured;
        if (sendProgramConfig) {
            configured = programConfig.element;
            configured.insert(configured.end(), block, block + blockBytes);
            block = configured.data();
            blockBytes = configured.size();
        }
        DecodeResult result = decodeAccessUnit(block, blockBytes, pcm, pcmSize);
        if (result.channels != 0 && !layout.programConfigElement.empty()) {
            const bool severalBlocks = (data[6] & 3) != 0;
            const bool layoutChanged = severalBlocks || result.channels != programConfig.channels;
            layoutUncertain = layoutChanged || (layoutUncertain && !sendProgramConfig);
            programConfigPending = false;
        }
        result.consumed = frameBytes;
        return result;
    }

    bool HasFrameHeader() const override { return adts; }

    std::size_t InputBytes(const std::uint8_t* data, std::size_t size, std::size_t declared) const override {
        if (!adts) return declared;
        if (size < 7) return std::min<std::size_t>(declared, 7);
        return adtsSync(data) ? std::min(declared, std::max(size, adtsFrameBytes(data))) : size;
    }

private:
    static bool adtsSync(const std::uint8_t* data) { return data[0] == 0xFF && (data[1] & 0xF6) == 0xF0; }
    static std::size_t adtsFrameBytes(const std::uint8_t* data) { return static_cast<std::size_t>((data[3] & 3) << 11 | data[4] << 3 | data[5] >> 5); }

    bool takeProgramConfig(const std::uint8_t*& block, std::size_t& blockBytes) {
        AacProgramConfig first;
        for (BitReader reader(block, blockBytes); seekProgramConfigElement(reader); reader = BitReader(block, blockBytes)) {
            AacProgramConfig next;
            if (!parseProgramConfigElement(reader, next)) return false;
            if (first.channels == 0) first = std::move(next);
            block += reader.Bytes();
            blockBytes -= reader.Bytes();
        }
        if (blockBytes == 0) return false;
        if (first.channels != 0) programConfig = std::move(first);
        return programConfig.channels != 0;
    }

    static std::vector<std::uint8_t> withoutBlockChecks(const std::uint8_t* data, std::size_t frameBytes) {
        const std::size_t extraBlocks = data[6] & 3;
        const std::size_t firstBlock = 9 + extraBlocks * 2;
        if (frameBytes <= firstBlock) return {};
        std::vector<std::uint8_t> frame(data, data + 7);
        std::size_t begin = firstBlock;
        for (std::size_t block = 0; block <= extraBlocks; ++block) {
            const std::uint8_t* position = data + 7 + block * 2;
            const std::size_t end = block == extraBlocks ? frameBytes : firstBlock + (position[0] << 8 | position[1]);
            if (end > frameBytes || end < begin + 3) return {};
            frame.insert(frame.end(), data + begin, data + end - 2);
            begin = end;
        }
        frame[1] |= 1;
        frame[3] = static_cast<std::uint8_t>((frame[3] & 0xFC) | frame.size() >> 11);
        frame[4] = static_cast<std::uint8_t>(frame.size() >> 3);
        frame[5] = static_cast<std::uint8_t>((frame[5] & 0x1F) | frame.size() << 5);
        return frame;
    }

    DecodeResult decodeAccessUnit(const std::uint8_t* data, std::size_t size, std::vector<std::uint8_t>& pcm, std::size_t pcmSize) {
        for (std::size_t index = 0; index < layouts.size(); ++index) {
            if (index != 0 && !tryReopen(audioSpecificConfig(layouts[index], sbr, 0))) continue;
            DecodeResult result = decodePacket(data, size, pcm, pcmSize);
            if (result.status == DecodeStatus::InvalidData) continue;
            layouts = {layouts[index]};
            if (sbr == Sbr::Implicit && layouts.front().channelConfiguration == 1 && result.channels > 1) {
                sbr = Sbr::WithoutParametricStereo;
                if (!tryReopen(audioSpecificConfig(layouts.front(), sbr, result.sampleRate))) return {DecodeStatus::InvalidData};
                result = decodePacket(data, size, pcm, pcmSize);
            }
            return result;
        }
        if (layouts.size() > 1) tryReopen(audioSpecificConfig(layouts.front(), sbr, 0));
        return {DecodeStatus::InvalidData};
    }

    bool adts;
    bool highEfficiency;
    Sbr sbr;
    std::vector<AacLayout> createdLayouts;
    std::vector<AacLayout> layouts;
    AacProgramConfig programConfig;
    bool programConfigPending = false;
    bool layoutUncertain = false;
};

class At9Decoder final : public Decoder {
public:
    At9Decoder(std::int32_t wordSize, const std::uint8_t (&config)[4]) : wordSize(wordSize) {
        std::memcpy(this->config, config, sizeof(this->config));
        Reset();
        Atrac9GetCodecInfo(handle, &info);
    }

    ~At9Decoder() override { Atrac9ReleaseHandle(handle); }

    void Reset() override {
        if (handle) Atrac9ReleaseHandle(handle);
        handle = Atrac9GetHandle();
        if (!handle || Atrac9InitDecoder(handle, config) != 0) throw std::runtime_error("libSceAudiodec: cannot initialize the ATRAC9 decoder");
    }

    DecodeResult Decode(const std::uint8_t* data, std::size_t size, std::vector<std::uint8_t>& pcm, std::size_t pcmSize) override {
        const auto superframeSize = static_cast<std::size_t>(info.superframeSize);
        if (size < superframeSize) return {DecodeStatus::PartialInput};
        const std::size_t sampleBytes = wordSize == WORD_SIZE_FLOAT ? 4 : 2;
        const std::size_t frameBytes = static_cast<std::size_t>(info.frameSamples) * info.channels * sampleBytes;
        const std::size_t frames = static_cast<std::size_t>(info.framesInSuperframe);
        if (frames != 0 && frameBytes > pcmSize / frames) return {DecodeStatus::NotEnoughRoom};
        const std::size_t superframeBytes = frameBytes * frames;
        pcm.resize(superframeBytes);
        DecodeResult result{};
        std::size_t offset = 0;
        for (int frame = 0; frame < info.framesInSuperframe; ++frame) {
            int used = 0;
            const int status = wordSize == WORD_SIZE_FLOAT
                ? Atrac9DecodeF32(handle, data + offset, static_cast<int>(superframeSize - offset), reinterpret_cast<float*>(pcm.data() + result.produced), &used, 0)
                : Atrac9Decode(handle, data + offset, static_cast<int>(superframeSize - offset), reinterpret_cast<short*>(pcm.data() + result.produced), &used, 0);
            if (status != 0 || used <= 0 || offset + static_cast<std::size_t>(used) > superframeSize) {
                Reset();
                return {DecodeStatus::InvalidData};
            }
            offset += static_cast<std::size_t>(used);
            result.produced += frameBytes;
        }
        result.consumed = superframeSize;
        result.channels = static_cast<std::uint32_t>(info.channels);
        result.sampleRate = static_cast<std::uint32_t>(info.samplingRate);
        return result;
    }

    std::size_t InputBytes(const std::uint8_t*, std::size_t, std::size_t declared) const override {
        return std::min(declared, static_cast<std::size_t>(info.superframeSize));
    }

    const Atrac9CodecInfo& Info() const { return info; }

private:
    std::int32_t wordSize;
    std::uint8_t config[4];
    void* handle = nullptr;
    Atrac9CodecInfo info{};
};

}

bool ParseMp3Header(const std::uint8_t* data, std::size_t size, Mp3Header& header) {
    if (size < 4) return false;
    const std::uint32_t word = std::uint32_t{data[0]} << 24 | std::uint32_t{data[1]} << 16 | std::uint32_t{data[2]} << 8 | data[3];
    const auto version = word >> 19 & 3;
    const auto layer = word >> 17 & 3;
    const auto bitrateIndex = word >> 12 & 15;
    const auto rateIndex = word >> 10 & 3;
    if ((word & 0xFFE00000u) != 0xFFE00000u || version == 1 || layer != 1 || bitrateIndex == 0 || bitrateIndex == 15 || rateIndex == 3) return false;
    static constexpr std::uint32_t rates[4][3] = {{11025, 12000, 8000}, {0, 0, 0}, {22050, 24000, 16000}, {44100, 48000, 32000}};
    static constexpr std::uint32_t mpeg1Kbps[16] = {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0};
    static constexpr std::uint32_t mpeg2Kbps[16] = {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0};
    const bool mpeg1 = version == 3;
    const std::uint32_t sampleRate = rates[version][rateIndex];
    const std::uint32_t bitrate = (mpeg1 ? mpeg1Kbps : mpeg2Kbps)[bitrateIndex] * 1000;
    header.word = word;
    header.frameBytes = (mpeg1 ? 144 : 72) * bitrate / sampleRate + (word >> 9 & 1);
    header.crc = (word >> 16 & 1) == 0;
    header.mode = static_cast<std::uint8_t>(word >> 6 & 3);
    header.modeExtension = static_cast<std::uint8_t>(word >> 4 & 3);
    header.copyright = static_cast<std::uint8_t>(word >> 3 & 1);
    header.original = static_cast<std::uint8_t>(word >> 2 & 1);
    header.emphasis = static_cast<std::uint8_t>(word & 3);
    return true;
}

std::uint32_t AacSampleRate(std::uint32_t index) {
    return index < 13 ? AAC_SAMPLE_RATES[index] : 0;
}

std::unique_ptr<Decoder> CreateMp3(std::int32_t wordSize) {
    return std::make_unique<Mp3Decoder>(wordSize);
}

std::unique_ptr<Decoder> CreateAac(std::int32_t wordSize, bool adts, std::uint32_t samplingFreqIndex, std::uint32_t channels, bool highEfficiency) {
    std::vector<AacLayout> layouts;
    if (!adts) {
        const std::uint32_t lowComplexity = 2;
        layouts.push_back({lowComplexity, samplingFreqIndex, channels < 2 ? 1u : 2u, {}});
        for (std::uint32_t channelConfiguration = 3; channelConfiguration <= 7; ++channelConfiguration) {
            if ((channelConfiguration == 7 ? 8 : channelConfiguration) <= channels) layouts.push_back({lowComplexity, samplingFreqIndex, channelConfiguration, {}});
        }
    }
    return std::make_unique<AacDecoder>(wordSize, adts, highEfficiency, std::move(layouts));
}

std::unique_ptr<Decoder> CreateAt9(std::int32_t wordSize, const std::uint8_t (&config)[4], At9Format& format) {
    if (!ValidAt9Config(config)) return nullptr;
    auto decoder = std::make_unique<At9Decoder>(wordSize, config);
    const auto& info = decoder->Info();
    format = {static_cast<std::uint32_t>(info.channels), static_cast<std::uint32_t>(info.samplingRate), static_cast<std::uint32_t>(info.superframeSize),
              static_cast<std::uint32_t>(info.framesInSuperframe), static_cast<std::uint32_t>(info.frameSamples)};
    return decoder;
}

bool ValidAt9Config(const std::uint8_t (&config)[4]) {
    void* handle = Atrac9GetHandle();
    std::uint8_t copy[4];
    std::memcpy(copy, config, sizeof(copy));
    const bool valid = handle && Atrac9InitDecoder(handle, copy) == 0;
    if (handle) Atrac9ReleaseHandle(handle);
    return valid;
}

DecodeResult CapacityRetry::Decode(Decoder& decoder, const std::uint8_t* au, std::size_t auSize, std::vector<std::uint8_t>& pcm, std::size_t pcmSize) {
    if (!pendingAu.empty()) {
        if (auSize < pendingAu.size()) return {DecodeStatus::PartialInput};
        if (!std::equal(pendingAu.begin(), pendingAu.end(), au)) return {DecodeStatus::InvalidData};
        if (pendingPcm.size() > pcmSize) return {DecodeStatus::NotEnoughRoom};
        pcm = std::move(pendingPcm);
        pendingAu.clear();
        return pendingResult;
    }
    auto result = decoder.Decode(au, auSize, pcm, std::numeric_limits<std::size_t>::max());
    if (result.status != DecodeStatus::Ok || result.produced <= pcmSize) return result;
    pendingAu.assign(au, au + result.consumed);
    pendingPcm = std::move(pcm);
    pendingResult = result;
    return {DecodeStatus::NotEnoughRoom};
}

void CapacityRetry::Clear() {
    pendingAu.clear();
    pendingPcm.clear();
}

DecodeResult CapacityRetry::DecodeReplacing(Decoder& decoder, const std::uint8_t* au, std::size_t auSize, std::vector<std::uint8_t>& pcm, std::size_t pcmSize) {
    if (!pendingAu.empty()) {
        if (auSize < pendingAu.size() && decoder.HasFrameHeader() && std::equal(au, au + auSize, pendingAu.begin())) {
            return decoder.Decode(au, auSize, pcm, pcmSize);
        }
        if (auSize < pendingAu.size() || !std::equal(pendingAu.begin(), pendingAu.end(), au)) Clear();
    }
    return Decode(decoder, au, auSize, pcm, pcmSize);
}
}
