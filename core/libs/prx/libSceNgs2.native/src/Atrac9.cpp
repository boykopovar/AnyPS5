#include "prx/libSceNgs2.native/tests/Ngs2Test.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "libatrac9.h"
#include "prx/libc/include/AppArchive.hpp"
#include "prx/libc/include/General.hpp"
#include "Ngs2Internal.hpp"

static constexpr std::uint16_t WAVE_FORMAT_PCM = 0x1;
static constexpr std::uint16_t WAVE_FORMAT_IEEE_FLOAT = 0x3;
static constexpr std::uint16_t WAVE_FORMAT_EXTENSIBLE = 0xfffe;
static constexpr std::uint8_t ATRAC9_GUID[16] = {0xd2, 0x42, 0xe1, 0x47, 0xba, 0x36, 0x8d, 0x4d, 0x88, 0xfc, 0x61, 0x65, 0x4f, 0x8c, 0x83, 0x6c};
static constexpr std::uint8_t PCM_GUID[16] = {0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71};
static constexpr std::uint8_t TYPE_43_GUID[16] = {0x1c, 0xe0, 0x10, 0x9e, 0xcc, 0x8b, 0xd9, 0x47, 0x8f, 0x3b, 0xe3, 0x0b, 0x8b, 0xdc, 0x35, 0x29};
static constexpr std::size_t FMT_ATRAC9_SIZE = 52;
static constexpr std::size_t FMT_EXTENSIBLE_SIZE = 40;
static constexpr std::size_t FMT_GUID_OFFSET = 24;
static constexpr std::size_t FMT_CONFIG_OFFSET = 44;
static constexpr std::size_t FACT_ATRAC9_SIZE = 12;
static constexpr std::size_t SAMPLER_LOOP_SIZE = 52;
static constexpr std::uint32_t MAX_SAMPLE_RATE = 192000;
static constexpr std::uint32_t WAVEFORM_TYPE_PCM_FIRST = 0x10;
static constexpr std::uint32_t WAVEFORM_TYPE_PCM_LAST = 0x1b;
static constexpr std::uint32_t VAG_FRAME_SAMPLES = 28;
static constexpr std::uint32_t VAG_FRAME_BYTES = 16;
static constexpr std::uint32_t VAG_HEADER_SIZE = 0x30;
static constexpr std::uint8_t VAG_FLAG_LOOP_END = 3;
static constexpr std::uint8_t VAG_FLAG_LOOP_START = 6;
static constexpr std::uint32_t ATRAC9_FRAME_SAMPLES[16] = {0, 64, 0, 0, 128, 0, 0, 256, 0, 0, 0, 0, 0, 0, 0, 0};
static constexpr std::uint32_t PCM_BYTES_PER_SAMPLE[] = {1, 1, 2, 2, 3, 3, 4, 4, 4, 4, 8, 8};

static bool IsPcmType(std::uint32_t type) {
    return type >= WAVEFORM_TYPE_PCM_FIRST && type <= WAVEFORM_TYPE_PCM_LAST;
}

static Ngs2WaveformBlock PcmBlock(std::uint32_t type, std::uint32_t channels, std::uint32_t pos, std::uint32_t count) {
    const std::uint64_t stride = static_cast<std::uint64_t>(channels) * PCM_BYTES_PER_SAMPLE[type - WAVEFORM_TYPE_PCM_FIRST];
    const auto offset = static_cast<std::uint32_t>(pos * stride);
    const auto end = (pos + count) * static_cast<std::uint32_t>(stride);
    Ngs2WaveformBlock block{};
    block.data_offset = offset;
    block.data_size = static_cast<std::uint32_t>(end - offset);
    block.num_samples = count;
    return block;
}

static Ngs2WaveformBlock VagBlock(std::uint32_t channels, std::uint32_t pos, std::uint32_t count) {
    const std::uint32_t frameBytes = VAG_FRAME_BYTES * channels;
    const std::uint32_t first = pos / VAG_FRAME_SAMPLES;
    const std::uint32_t past = (pos + count + VAG_FRAME_SAMPLES - 1u) / VAG_FRAME_SAMPLES;
    const auto offset = static_cast<std::uint32_t>(static_cast<std::uint64_t>(first) * frameBytes);
    Ngs2WaveformBlock block{};
    block.data_offset = offset;
    block.data_size = static_cast<std::uint32_t>(past * frameBytes - offset);
    block.num_samples = (past - first) * VAG_FRAME_SAMPLES;
    return block;
}

static Ngs2WaveformBlock Atrac9Block(std::uint32_t config, std::uint32_t pos, std::uint32_t count) {
    const std::uint32_t rateIndex = (config >> 20) & 0xfu;
    const std::uint32_t frameSamples = ATRAC9_FRAME_SAMPLES[rateIndex];
    if (frameSamples == 0) throw std::runtime_error("NGS2: ATRAC9 waveform blocks at sampling rate index " + std::to_string(rateIndex) + " are not implemented");
    const std::uint32_t superframeShift = (config >> 3) & 3u;
    const std::uint32_t superframeBytes = (((config >> 5) & 0x7ffu) + 1u) << superframeShift;
    const std::uint32_t superframeSamples = frameSamples << superframeShift;
    const std::uint32_t first = pos / superframeSamples;
    const std::uint32_t lead = frameSamples + pos;
    const std::uint32_t past = (count + lead + superframeSamples - 1u) / superframeSamples;
    const std::uint32_t offset = first * superframeBytes;
    Ngs2WaveformBlock block{};
    block.data_offset = offset;
    block.data_size = past * superframeBytes - offset;
    block.num_skip_samples = lead - first * superframeSamples;
    block.num_samples = count;
    return block;
}

void Ngs2Atrac9DecoderDeleter::operator()(void* handle) const {
    Atrac9ReleaseHandle(handle);
}

static void ConfigBytes(std::uint32_t configData, std::uint8_t* config) {
    for (int i = 0; i < 4; i++) config[i] = static_cast<std::uint8_t>(configData >> (24 - 8 * i));
}

static bool CodecInfo(const std::uint8_t* config, Atrac9CodecInfo& info) {
    std::unique_ptr<void, Ngs2Atrac9DecoderDeleter> decoder(Atrac9GetHandle());
    std::uint8_t copy[4];
    std::memcpy(copy, config, sizeof(copy));
    info = {};
    return decoder != nullptr && Atrac9InitDecoder(decoder.get(), copy) == 0 && Atrac9GetCodecInfo(decoder.get(), &info) == 0 && info.channels > 0 &&
           info.framesInSuperframe > 0 && info.frameSamples > 0 && info.superframeSize % info.framesInSuperframe == 0;
}

static bool MatchingCodecInfo(const Ngs2WaveformFormat& format, Atrac9CodecInfo& info) {
    std::uint8_t config[4];
    ConfigBytes(format.config_data, config);
    return CodecInfo(config, info) && static_cast<std::uint32_t>(info.channels) == format.num_channels && static_cast<std::uint32_t>(info.samplingRate) == format.sample_rate;
}

void Ngs2SetupAtrac9(Ngs2Voice& voice, const Ngs2WaveformFormat& format) {
    Atrac9CodecInfo info{};
    if (!MatchingCodecInfo(format, info)) throw std::invalid_argument("NGS2: the ATRAC9 config does not match the waveform format");
    ConfigBytes(format.config_data, voice.atrac9.config);
    voice.atrac9.frameSamples = static_cast<std::uint32_t>(info.frameSamples);
    voice.atrac9.framesInSuperframe = static_cast<std::uint32_t>(info.framesInSuperframe);
    voice.atrac9.superframeBytes = static_cast<std::uint32_t>(info.superframeSize);
    Ngs2RestartAtrac9(voice);
    voice.atrac9.input.reserve(info.superframeSize);
    voice.atrac9.window.reserve(static_cast<std::size_t>(info.frameSamples) * info.channels);
}

bool Ngs2Atrac9FrameInfo(const Ngs2WaveformFormat& format, Ngs2Atrac9Frame& frame) {
    Atrac9CodecInfo info{};
    if (!MatchingCodecInfo(format, info)) return false;
    frame = {static_cast<std::uint32_t>(info.frameSamples), static_cast<std::uint32_t>(info.framesInSuperframe), static_cast<std::uint32_t>(info.superframeSize)};
    return true;
}

std::size_t Ngs2Atrac9BlockBytes(const Ngs2Atrac9Frame& frame, const Ngs2WaveformBlock& block) {
    const std::uint64_t samples = static_cast<std::uint64_t>(block.num_skip_samples) + block.num_samples;
    const std::uint64_t superframeSamples = static_cast<std::uint64_t>(frame.frameSamples) * frame.framesInSuperframe;
    return static_cast<std::size_t>((samples + superframeSamples - 1) / superframeSamples * frame.superframeBytes);
}

std::size_t Ngs2Atrac9BlockBytes(const Ngs2Voice& voice, const Ngs2WaveformBlock& block) {
    return Ngs2Atrac9BlockBytes(Ngs2Atrac9Frame{voice.atrac9.frameSamples, voice.atrac9.framesInSuperframe, voice.atrac9.superframeBytes}, block);
}

void Ngs2RestartAtrac9(Ngs2Voice& voice) {
    auto& atrac9 = voice.atrac9;
    atrac9.decoder.reset(Atrac9GetHandle());
    if (atrac9.decoder == nullptr || Atrac9InitDecoder(atrac9.decoder.get(), atrac9.config) != 0) throw std::runtime_error("NGS2: ATRAC9 decoder init failed");
    atrac9.window.clear();
    atrac9.windowCursor = 0;
    atrac9.input.clear();
    atrac9.remainingSamples = 0;
    atrac9.skipSamples = 0;
    atrac9.inputCursor = 0;
    atrac9.frameIndex = 0;
    atrac9.restartOnDrain = false;
}

static std::size_t BufferedFrames(const Ngs2Voice& voice) {
    return voice.atrac9.window.size() / voice.channels - voice.atrac9.windowCursor;
}

static bool GatherSuperframe(Ngs2Voice& voice) {
    auto& codec = voice.atrac9;
    while (!voice.blocks.empty() && !voice.blocks.front().started && voice.blocks.front().info.num_samples == 0 && codec.remainingSamples == 0) {
        Ngs2FinishBlock(voice);
    }
    if (voice.blocks.empty()) {
        if (!voice.acceptsBlocks && codec.remainingSamples != 0) throw std::invalid_argument("NGS2: the ATRAC9 stream ends before its declared samples");
        return false;
    }
    auto& first = voice.blocks.front();
    if (!first.started) {
        Ngs2BindSamplerBlock(voice, false);
        first.started = true;
    }
    if (codec.restartOnDrain) {
        const auto remaining = codec.remainingSamples;
        const auto skipped = codec.skipSamples;
        Ngs2RestartAtrac9(voice);
        codec.remainingSamples = remaining;
        codec.skipSamples = skipped;
    }
    codec.input.clear();
    const auto needed = codec.superframeBytes - codec.inputCursor;
    for (const auto& block : voice.blocks) {
        if (&block != &first && block.info.num_samples != 0) throw std::invalid_argument("NGS2: a new ATRAC9 waveform interrupts a codec frame");
        if (block.dataCursor >= block.info.data_size) continue;
        const auto count = std::min<std::size_t>(needed - codec.input.size(), block.info.data_size - block.dataCursor);
        codec.input.insert(codec.input.end(), block.data + block.dataCursor, block.data + block.dataCursor + count);
        if (codec.input.size() == needed) return true;
    }
    if (!voice.acceptsBlocks) throw std::invalid_argument("NGS2: the ATRAC9 stream ends before a complete codec frame");
    return false;
}

static void ConsumeEncoded(Ngs2Voice& voice, std::uint32_t bytes) {
    while (bytes != 0 && !voice.blocks.empty()) {
        auto& block = voice.blocks.front();
        if (block.dataCursor >= block.info.data_size) {
            Ngs2FinishBlock(voice);
            continue;
        }
        const auto count = std::min<std::uint64_t>(bytes, block.info.data_size - block.dataCursor);
        block.dataCursor += count;
        if (voice.atrac9.remainingSamples != 0) voice.waveformData = block.data + block.dataCursor;
        voice.decodedBytes += count;
        bytes -= static_cast<std::uint32_t>(count);
        if (block.dataCursor == block.info.data_size && (bytes != 0 || !voice.acceptsBlocks || voice.blocks.size() > 1) && voice.atrac9.remainingSamples != 0) Ngs2FinishBlock(voice);
    }
}

static bool DecodeFrame(Ngs2Voice& voice) {
    if (!GatherSuperframe(voice)) return false;
    auto& codec = voice.atrac9;
    const auto values = static_cast<std::size_t>(codec.frameSamples) * voice.channels;
    codec.window.resize(values);
    codec.windowCursor = 0;
    int used = 0;
    const int status = Atrac9DecodeF32(codec.decoder.get(), codec.input.data(), static_cast<int>(codec.input.size()), codec.window.data(), &used, 0);
    if (status != 0 || used <= 0 || static_cast<std::size_t>(used) > codec.input.size()) {
        throw std::runtime_error("NGS2: ATRAC9 decode failed with " + Ngs2Hex(static_cast<std::uint32_t>(status)));
    }
    for (auto& sample : codec.window) sample = std::clamp(sample * (32767.0f / 32768.0f), -1.0f, 1.0f);
    codec.inputCursor += static_cast<std::uint32_t>(used);
    if (++codec.frameIndex == codec.framesInSuperframe) {
        if (!std::all_of(codec.input.begin() + used, codec.input.end(), [](std::uint8_t byte) { return byte == 1; })) {
            throw std::runtime_error("NGS2: ATRAC9 decode failed with invalid superframe padding");
        }
        used += static_cast<int>(codec.superframeBytes - codec.inputCursor);
        codec.inputCursor = 0;
        codec.frameIndex = 0;
    }
    const auto skipped = std::min(codec.skipSamples, codec.frameSamples);
    const auto samples = std::min(codec.remainingSamples, codec.frameSamples - skipped);
    codec.skipSamples -= skipped;
    codec.remainingSamples -= samples;
    voice.decodedSamples += samples;
    std::memmove(codec.window.data(), codec.window.data() + static_cast<std::size_t>(skipped) * voice.channels,
        static_cast<std::size_t>(samples) * voice.channels * sizeof(float));
    codec.window.resize(static_cast<std::size_t>(samples) * voice.channels);
    const bool waveformEnded = codec.remainingSamples == 0;
    ConsumeEncoded(voice, static_cast<std::uint32_t>(used));
    codec.input.clear();
    if (waveformEnded) {
        codec.restartOnDrain = true;
        if (!voice.blocks.empty()) Ngs2FinishBlock(voice);
    }
    return true;
}

static bool EnsureFrames(Ngs2Voice& voice, std::size_t count) {
    const bool decoding = voice.state == Ngs2PlayState::Playing || voice.state == Ngs2PlayState::Paused;
    while (decoding && BufferedFrames(voice) < count) {
        if (!DecodeFrame(voice)) return false;
    }
    return decoding || (voice.outputTransition == Ngs2VoiceTransition::Stop && BufferedFrames(voice) >= count);
}

std::uint32_t Ngs2ReadSamplerAtrac9(Ngs2Voice& voice, float* dest, std::uint32_t stride, std::uint32_t count) {
    const auto revision = voice.waveformRevision;
    std::uint32_t written = 0;
    while (written < count && (voice.state == Ngs2PlayState::Playing || voice.state == Ngs2PlayState::Paused || voice.outputTransition == Ngs2VoiceTransition::Stop) && voice.waveformRevision == revision) {
        if (!EnsureFrames(voice, 1) || voice.waveformRevision != revision) break;
        const auto available = std::min<std::size_t>(count - written, BufferedFrames(voice));
        const auto* source = voice.atrac9.window.data() + static_cast<std::size_t>(voice.atrac9.windowCursor) * voice.channels;
        for (std::size_t frame = 0; frame < available; ++frame) {
            for (std::uint32_t channel = 0; channel < voice.channels; ++channel) {
                dest[static_cast<std::size_t>(channel) * stride + written + frame] = source[frame * voice.channels + channel];
            }
        }
        written += static_cast<std::uint32_t>(available);
        voice.atrac9.windowCursor += static_cast<std::uint32_t>(available);
    }
    return written;
}

static std::uint16_t ReadLe16(const std::uint8_t* data) {
    return static_cast<std::uint16_t>(data[0] | data[1] << 8);
}

static std::uint32_t ReadLe32(const std::uint8_t* data) {
    return static_cast<std::uint32_t>(data[0]) | static_cast<std::uint32_t>(data[1]) << 8 | static_cast<std::uint32_t>(data[2]) << 16 | static_cast<std::uint32_t>(data[3]) << 24;
}

static std::uint32_t ReadBe32(const std::uint8_t* data) {
    return static_cast<std::uint32_t>(data[0]) << 24 | static_cast<std::uint32_t>(data[1]) << 16 | static_cast<std::uint32_t>(data[2]) << 8 | static_cast<std::uint32_t>(data[3]);
}

static bool IsVag(std::size_t size, const std::uint8_t* magic) {
    return size >= 4 && std::memcmp(magic, "VAGp", 4) == 0;
}

static void AddVagBlock(Ngs2WaveformInfo& info, std::uint32_t begin, std::uint32_t samples, std::uint32_t repeats) {
    auto block = VagBlock(info.format.num_channels, begin, samples);
    block.data_offset += info.data_offset;
    block.num_repeats = repeats;
    info.block[info.num_blocks++] = block;
}

template <class TRead>
static int ParseVag(std::size_t size, TRead&& read, Ngs2WaveformInfo& info) {
    if (size < VAG_HEADER_SIZE) return SCE_NGS2_ERROR_INVALID_WAVEFORM_DATA;
    const auto* header = read(0, VAG_HEADER_SIZE);
    const std::uint32_t channels = header[0x1e] != 0 ? header[0x1e] : 1u;
    const std::uint32_t frameBytes = VAG_FRAME_BYTES * channels;
    const std::uint32_t dataSize = ReadBe32(header + 0x0c);
    const std::uint32_t sampleRate = ReadBe32(header + 0x10);
    const std::size_t payload = size - VAG_HEADER_SIZE;
    if (dataSize > payload || payload < static_cast<std::size_t>(frameBytes) + VAG_FRAME_BYTES) return SCE_NGS2_ERROR_INVALID_WAVEFORM_DATA;
    const bool dropsFrame = (read(VAG_HEADER_SIZE + frameBytes, VAG_FRAME_BYTES)[1] & 2) == 0;
    const std::uint64_t lastFrame = dataSize != 0 ? (dataSize - 1u) / frameBytes : 0;
    const std::uint64_t scanBytes = lastFrame * frameBytes + VAG_FRAME_BYTES;
    if (!dropsFrame && dataSize != 0 && scanBytes > payload) return SCE_NGS2_ERROR_INVALID_WAVEFORM_DATA;
    info.format = {SCE_NGS2_WAVEFORM_TYPE_VAG, channels, sampleRate, 0, 0, 0};
    info.data_offset = VAG_HEADER_SIZE;
    info.data_size = dataSize;
    if (dataSize / frameBytes > UINT32_MAX / VAG_FRAME_SAMPLES) throw std::runtime_error("NGS2: a VAG waveform of more than 2^32 samples is not implemented");
    info.num_samples = dataSize / frameBytes * VAG_FRAME_SAMPLES;
    info.audio_unit_size = frameBytes;
    info.num_audio_unit_samples = VAG_FRAME_SAMPLES;
    info.num_audio_unit_per_frame = 1;
    info.audio_frame_size = frameBytes;
    info.num_audio_frame_samples = VAG_FRAME_SAMPLES;
    if (dropsFrame) {
        if (info.num_samples < VAG_FRAME_SAMPLES) throw std::runtime_error("NGS2: a VAG waveform shorter than one frame is not implemented");
        info.num_samples -= VAG_FRAME_SAMPLES;
    } else if (dataSize != 0) {
        const std::size_t frameCount = static_cast<std::size_t>(lastFrame) + 1;
        const std::size_t batchFrames = std::max<std::size_t>(1, 4096 / frameBytes);
        for (std::size_t first = 0; first < frameCount; first += batchFrames) {
            const std::size_t count = std::min(batchFrames, frameCount - first);
            const auto* frames = read(VAG_HEADER_SIZE + first * frameBytes, (count - 1) * frameBytes + VAG_FRAME_BYTES);
            for (std::size_t index = 0; index < count; ++index) {
                const std::uint64_t frame = first + index;
                const std::uint8_t flag = frames[index * frameBytes + 1] & 0xfu;
                if (flag == VAG_FLAG_LOOP_END) info.loop_end_position = static_cast<std::uint32_t>(frame + 1) * VAG_FRAME_SAMPLES;
                else if (flag == VAG_FLAG_LOOP_START) info.loop_begin_position = static_cast<std::uint32_t>(frame) * VAG_FRAME_SAMPLES;
            }
        }
    }
    const std::uint32_t begin = info.loop_begin_position;
    const std::uint32_t end = info.loop_end_position;
    if (end <= begin) {
        AddVagBlock(info, 0, info.num_samples, 0);
        return SCE_NGS2_OK;
    }
    if (end > info.num_samples) throw std::runtime_error("NGS2: a VAG loop ending past the last whole frame is not implemented");
    if (begin != 0) AddVagBlock(info, 0, begin, 0);
    AddVagBlock(info, begin, end - begin, UINT32_MAX);
    if (end != info.num_samples) AddVagBlock(info, end, info.num_samples - end, 0);
    return SCE_NGS2_OK;
}

struct RiffChunks {
    std::array<std::uint8_t, FMT_ATRAC9_SIZE> formatBytes{};
    const std::uint8_t* format = nullptr;
    std::size_t formatSize = 0;
    std::array<std::uint8_t, FACT_ATRAC9_SIZE> factBytes{};
    const std::uint8_t* fact = nullptr;
    std::size_t factSize = 0;
    std::array<std::uint8_t, SAMPLER_LOOP_SIZE> samplerBytes{};
    const std::uint8_t* sampler = nullptr;
    std::size_t samplerSize = 0;
    std::size_t dataOffset = 0;
    std::size_t dataSize = 0;
};

template <class TRead>
static int ReadChunks(std::size_t size, TRead&& read, RiffChunks& chunks) {
    if (size < 12) return SCE_NGS2_ERROR_INVALID_WAVEFORM_DATA;
    const auto* header = read(0, 12);
    if (std::memcmp(header, "RIFF", 4) != 0 || std::memcmp(header + 8, "WAVE", 4) != 0) return SCE_NGS2_ERROR_UNKNOWN_WAVEFORM_FORMAT;
    const std::size_t riffEnd = 8 + static_cast<std::size_t>(ReadLe32(header + 4));
    if (riffEnd < 12) return SCE_NGS2_ERROR_INVALID_WAVEFORM_DATA;
    const std::size_t end = std::min(size, riffEnd);
    for (std::size_t offset = 12; offset + 8 <= end;) {
        const auto* chunk = read(offset, 8);
        const std::size_t payload = offset + 8;
        const std::size_t chunkSize = ReadLe32(chunk + 4);
        if (chunkSize > riffEnd - payload) return SCE_NGS2_ERROR_INVALID_WAVEFORM_DATA;
        const bool data = std::memcmp(chunk, "data", 4) == 0;
        if (data) {
            chunks.dataOffset = payload;
            chunks.dataSize = chunkSize;
            if (chunkSize > end - payload) break;
        }
        if (chunkSize > end - payload) return SCE_NGS2_ERROR_INVALID_WAVEFORM_DATA;
        if (std::memcmp(chunk, "fmt ", 4) == 0) {
            const std::size_t copy = std::min(chunkSize, chunks.formatBytes.size());
            if (copy != 0) std::memcpy(chunks.formatBytes.data(), read(payload, copy), copy);
            chunks.format = chunks.formatBytes.data();
            chunks.formatSize = chunkSize;
        } else if (std::memcmp(chunk, "fact", 4) == 0) {
            const std::size_t copy = std::min(chunkSize, chunks.factBytes.size());
            if (copy != 0) std::memcpy(chunks.factBytes.data(), read(payload, copy), copy);
            chunks.fact = chunks.factBytes.data();
            chunks.factSize = chunkSize;
        } else if (std::memcmp(chunk, "smpl", 4) == 0) {
            const std::size_t copy = std::min(chunkSize, chunks.samplerBytes.size());
            if (copy != 0) std::memcpy(chunks.samplerBytes.data(), read(payload, copy), copy);
            chunks.sampler = chunks.samplerBytes.data();
            chunks.samplerSize = chunkSize;
        }
        offset = payload + chunkSize + (chunkSize & 1);
    }
    if (chunks.format == nullptr || chunks.dataOffset == 0 || chunks.dataOffset > std::numeric_limits<std::uint32_t>::max()) return SCE_NGS2_ERROR_INVALID_WAVEFORM_DATA;
    return SCE_NGS2_OK;
}

static void AddAtrac9Block(Ngs2WaveformInfo& info, std::uint32_t begin, std::uint32_t samples, std::uint32_t repeats) {
    auto block = Atrac9Block(info.format.config_data, begin, samples);
    if (block.data_offset > info.data_size || block.data_size > info.data_size - block.data_offset)
        throw std::runtime_error("NGS2: an ATRAC9 loop block reaching past the data chunk is not implemented");
    block.data_offset += info.data_offset;
    block.num_repeats = repeats;
    info.block[info.num_blocks++] = block;
}

static int ParseAtrac9Loop(const RiffChunks& chunks, Ngs2WaveformInfo& info) {
    if (chunks.sampler == nullptr) return SCE_NGS2_OK;
    if (chunks.samplerSize < 32) throw std::runtime_error("NGS2: a smpl chunk too short for its loop count is not implemented");
    if (ReadLe32(chunks.sampler + 28) == 0) return SCE_NGS2_OK;
    if (chunks.samplerSize < 52) throw std::runtime_error("NGS2: a smpl chunk too short for its first loop is not implemented");
    if (ReadLe32(chunks.sampler + 44) < info.num_delay_samples) throw std::runtime_error("NGS2: an ATRAC9 loop starting inside the decoder delay is not implemented");
    const std::uint32_t begin = ReadLe32(chunks.sampler + 44) - info.num_delay_samples;
    const std::uint32_t end = ReadLe32(chunks.sampler + 48) - info.num_delay_samples + 1u;
    info.loop_begin_position = begin;
    info.loop_end_position = end;
    if (end <= begin) return SCE_NGS2_OK;
    if (end > info.num_samples) throw std::runtime_error("NGS2: a waveform loop ending past the last sample is not implemented");
    info.num_blocks = 0;
    if (begin != 0) AddAtrac9Block(info, 0, begin, 0);
    AddAtrac9Block(info, begin, end - begin, UINT32_MAX);
    if (end != info.num_samples) AddAtrac9Block(info, end, info.num_samples - end, 0);
    return SCE_NGS2_OK;
}

static int ParseAtrac9(const RiffChunks& chunks, std::size_t size, Ngs2WaveformInfo& info) {
    const auto* format = chunks.format;
    if (chunks.formatSize < FMT_ATRAC9_SIZE || chunks.fact == nullptr || chunks.factSize < FACT_ATRAC9_SIZE) return SCE_NGS2_ERROR_INVALID_WAVEFORM_FORMAT;
    if (chunks.dataSize > size - chunks.dataOffset) return SCE_NGS2_ERROR_INVALID_WAVEFORM_DATA;
    std::uint8_t config[4];
    std::memcpy(config, format + FMT_CONFIG_OFFSET, sizeof(config));
    Atrac9CodecInfo codec{};
    if (!CodecInfo(config, codec) || ReadLe16(format + 2) != codec.channels || ReadLe32(format + 4) != static_cast<std::uint32_t>(codec.samplingRate) ||
        ReadLe16(format + 12) != codec.superframeSize || ReadLe16(format + 18) != static_cast<std::uint32_t>(codec.frameSamples * codec.framesInSuperframe)) {
        return SCE_NGS2_ERROR_INVALID_WAVEFORM_FORMAT;
    }
    info.format = {SCE_NGS2_WAVEFORM_TYPE_ATRAC9, static_cast<std::uint32_t>(codec.channels), static_cast<std::uint32_t>(codec.samplingRate),
                   static_cast<std::uint32_t>(config[0]) << 24 | static_cast<std::uint32_t>(config[1]) << 16 | static_cast<std::uint32_t>(config[2]) << 8 | config[3], 0, 0};
    info.data_offset = static_cast<std::uint32_t>(chunks.dataOffset);
    info.data_size = static_cast<std::uint32_t>(chunks.dataSize);
    info.num_samples = ReadLe32(chunks.fact);
    info.audio_unit_size = static_cast<std::uint32_t>(codec.superframeSize / codec.framesInSuperframe);
    info.num_audio_unit_samples = static_cast<std::uint32_t>(codec.frameSamples);
    info.num_audio_unit_per_frame = static_cast<std::uint32_t>(codec.framesInSuperframe);
    info.audio_frame_size = static_cast<std::uint32_t>(codec.superframeSize);
    info.num_audio_frame_samples = static_cast<std::uint32_t>(codec.frameSamples * codec.framesInSuperframe);
    info.num_delay_samples = static_cast<std::uint32_t>(codec.frameSamples);
    info.num_blocks = 1;
    info.block[0].data_offset = chunks.dataOffset;
    info.block[0].data_size = chunks.dataSize;
    info.block[0].num_skip_samples = ReadLe32(chunks.fact + 8);
    info.block[0].num_samples = info.num_samples;
    return ParseAtrac9Loop(chunks, info);
}

static void AddPcmBlock(Ngs2WaveformInfo& info, std::uint32_t begin, std::uint32_t samples, std::uint32_t repeats) {
    auto& block = info.block[info.num_blocks++];
    block = {info.data_offset + static_cast<std::uint64_t>(begin) * info.audio_frame_size, static_cast<std::uint64_t>(samples) * info.audio_frame_size, repeats, 0, samples, 0, 0};
}

static int ParsePcmLoop(const RiffChunks& chunks, Ngs2WaveformInfo& info) {
    if (chunks.sampler == nullptr) return SCE_NGS2_OK;
    if (chunks.samplerSize < 32) throw std::runtime_error("NGS2: a smpl chunk too short for its loop count is not implemented");
    if (ReadLe32(chunks.sampler + 28) == 0) return SCE_NGS2_OK;
    if (chunks.samplerSize < 52) throw std::runtime_error("NGS2: a smpl chunk too short for its first loop is not implemented");
    const std::uint32_t begin = ReadLe32(chunks.sampler + 44);
    const std::uint32_t end = ReadLe32(chunks.sampler + 48) + 1u;
    info.loop_begin_position = begin;
    info.loop_end_position = end;
    if (end <= begin) return SCE_NGS2_OK;
    if (end > info.num_samples) throw std::runtime_error("NGS2: a waveform loop ending past the last sample is not implemented");
    info.num_blocks = 0;
    if (begin != 0) AddPcmBlock(info, 0, begin, 0);
    AddPcmBlock(info, begin, end - begin, UINT32_MAX);
    if (end != info.num_samples) AddPcmBlock(info, end, info.num_samples - end, 0);
    return SCE_NGS2_OK;
}

static std::uint32_t PcmWaveformType(std::uint32_t bits, bool floating) {
    if (floating) return bits == 32 ? 0x18 : bits == 64 ? 0x1a : 0;
    return bits == 8 ? 0x11 : bits == 16 ? SCE_NGS2_WAVEFORM_TYPE_PCM_I16L : bits == 24 ? 0x14 : bits == 32 ? 0x16 : 0;
}

static int ParsePcm(const RiffChunks& chunks, std::size_t size, Ngs2WaveformInfo& info, bool floating) {
    const auto* format = chunks.format;
    if (chunks.formatSize < 16) return SCE_NGS2_ERROR_INVALID_WAVEFORM_FORMAT;
    const std::uint32_t bits = ReadLe16(format + 14);
    const std::uint32_t type = PcmWaveformType(bits, floating);
    if (type == 0) return SCE_NGS2_ERROR_UNKNOWN_WAVEFORM_FORMAT;
    const std::uint32_t channels = ReadLe16(format + 2);
    const std::uint32_t sampleRate = ReadLe32(format + 4);
    const std::uint32_t bytesPerFrame = channels * (bits / 8);
    if (channels == 0 || channels > NGS2_MAX_CHANNELS || sampleRate == 0 || sampleRate > MAX_SAMPLE_RATE || ReadLe16(format + 12) != bytesPerFrame) {
        return SCE_NGS2_ERROR_INVALID_WAVEFORM_FORMAT;
    }
    if (chunks.dataSize > size - chunks.dataOffset || chunks.dataSize % bytesPerFrame != 0) return SCE_NGS2_ERROR_INVALID_WAVEFORM_DATA;
    const std::size_t dataSize = chunks.dataSize;
    info.format = {type, channels, sampleRate, 0, 0, 0};
    info.data_offset = static_cast<std::uint32_t>(chunks.dataOffset);
    info.data_size = static_cast<std::uint32_t>(dataSize);
    info.num_samples = static_cast<std::uint32_t>(dataSize / bytesPerFrame);
    info.audio_unit_size = bytesPerFrame;
    info.num_audio_unit_samples = 1;
    info.num_audio_unit_per_frame = 1;
    info.audio_frame_size = bytesPerFrame;
    info.num_audio_frame_samples = 1;
    info.num_blocks = 1;
    info.block[0].data_offset = chunks.dataOffset;
    info.block[0].data_size = dataSize;
    info.block[0].num_samples = info.num_samples;
    return ParsePcmLoop(chunks, info);
}

static int ParseWaveform(const RiffChunks& chunks, std::size_t size, Ngs2WaveformInfo& info) {
    if (chunks.formatSize < 2) return SCE_NGS2_ERROR_INVALID_WAVEFORM_FORMAT;
    const std::uint16_t tag = ReadLe16(chunks.format);
    if (tag == WAVE_FORMAT_EXTENSIBLE) {
        if (chunks.formatSize < FMT_EXTENSIBLE_SIZE) return SCE_NGS2_ERROR_UNKNOWN_WAVEFORM_FORMAT;
        const auto* guid = chunks.format + FMT_GUID_OFFSET;
        if (std::memcmp(guid, PCM_GUID, sizeof(PCM_GUID)) == 0) return ParsePcm(chunks, size, info, false);
        if (std::memcmp(guid, ATRAC9_GUID, sizeof(ATRAC9_GUID)) == 0) return ParseAtrac9(chunks, size, info);
        if (chunks.formatSize == FMT_ATRAC9_SIZE) throw std::runtime_error("NGS2: parsing an extensible waveform of format size 0x34 without the ATRAC9 GUID is not implemented");
        if (std::memcmp(guid, TYPE_43_GUID, sizeof(TYPE_43_GUID)) == 0) throw std::runtime_error("NGS2: parsing waveform type 0x43 is not implemented");
        return SCE_NGS2_ERROR_UNKNOWN_WAVEFORM_FORMAT;
    }
    if (tag == WAVE_FORMAT_PCM) return ParsePcm(chunks, size, info, false);
    if (tag == WAVE_FORMAT_IEEE_FLOAT) return ParsePcm(chunks, size, info, true);
    return SCE_NGS2_ERROR_UNKNOWN_WAVEFORM_FORMAT;
}

#pragma GCC visibility push(default)

extern "C" {

int APS5_VABI sceNgs2ParseWaveformData(const void* data, size_t data_size, Ngs2WaveformInfo* info) {
    if (info == nullptr) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
    Ngs2WaveformInfo local{};
    if (!WriteGuest(info, local)) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
    if (data == nullptr) return SCE_NGS2_ERROR_INVALID_WAVEFORM_DATA;
    struct GuestWaveformReadError {};
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    std::array<std::uint8_t, 4096> stage {};
    const auto readBytes = [&](std::size_t at, std::size_t count) -> const std::uint8_t* {
        if (at > data_size || count > data_size - at || count > stage.size()) throw GuestWaveformReadError{};
        if (count != 0 && !ReadGuestBytes(stage.data(), bytes + at, count)) throw GuestWaveformReadError{};
        return stage.data();
    };
    int result;
    try {
        if (IsVag(data_size, data_size >= 4 ? readBytes(0, 4) : nullptr)) {
            result = ParseVag(data_size, readBytes, local);
        } else {
            RiffChunks chunks;
            result = ReadChunks(data_size, readBytes, chunks);
            if (result == SCE_NGS2_OK) result = ParseWaveform(chunks, data_size, local);
        }
    } catch (const GuestWaveformReadError&) {
        return SCE_NGS2_ERROR_INVALID_WAVEFORM_DATA;
    }
    return WriteGuest(info, local) ? result : SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
}

int APS5_VABI sceNgs2ParseWaveformFile(const char* path, uint32_t offset, Ngs2WaveformInfo* info) {
    if (info == nullptr) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
    Ngs2WaveformInfo local{};
    if (!WriteGuest(info, local)) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
    if (path == nullptr) return SCE_NGS2_ERROR_INVALID_WAVEFORM_DATA;
    const auto host = ResolveArchivedPath_nid_no_patch(path);
    AppArchiveNode archived{};
    const bool fromArchive = AppArchiveOnly_nid_no_patch(host);
    if (fromArchive && !AppArchiveLookup_nid_no_patch(host, &archived)) throw std::logic_error(std::string(__func__) + ": " + host.string() + " left app0.zar while opening");
    if (fromArchive && archived.Directory) throw std::runtime_error(std::string(__func__) + ": cannot open " + host.string());
    std::ifstream file;
    if (!fromArchive) {
        file.open(host, std::ios::binary | std::ios::ate);
        if (!file) throw std::runtime_error(std::string(__func__) + ": cannot open " + host.string());
    }
    const auto fileSize = fromArchive ? archived.Size : static_cast<std::uint64_t>(file.tellg());
    if (offset > fileSize) return SCE_NGS2_ERROR_INVALID_WAVEFORM_DATA;
    const auto length = static_cast<std::size_t>(fileSize - offset);
    const std::string function = __func__;
    std::array<std::uint8_t, 4096> stage {};
    const auto readBytes = [&](std::size_t at, std::size_t count) {
        if (count > stage.size()) throw std::runtime_error(function + ": read exceeds the waveform staging block for " + host.string());
        if (fromArchive) {
            if (AppArchiveRead_nid_no_patch(archived.Handle, offset + at, stage.data(), count) != count) throw std::runtime_error(function + ": read failed for " + host.string());
            return static_cast<const std::uint8_t*>(stage.data());
        }
        file.seekg(static_cast<std::streamoff>(offset + at));
        if (!file.read(reinterpret_cast<char*>(stage.data()), static_cast<std::streamsize>(count))) throw std::runtime_error(function + ": read failed for " + host.string());
        return static_cast<const std::uint8_t*>(stage.data());
    };
    int result;
    if (IsVag(length, length >= 4 ? readBytes(0, 4) : nullptr)) {
        result = ParseVag(length, readBytes, local);
    } else {
        RiffChunks chunks;
        result = ReadChunks(length, readBytes, chunks);
        if (result == SCE_NGS2_OK) result = ParseWaveform(chunks, length, local);
    }
    if (result == SCE_NGS2_OK) {
        local.data_offset += offset;
        for (std::uint32_t i = 0; i < local.num_blocks; i++) local.block[i].data_offset += offset;
    }
    return WriteGuest(info, local) ? result : SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
}

int APS5_VABI sceNgs2CalcWaveformBlock(const Ngs2WaveformFormat* format, uint32_t sample_pos, uint32_t num_samples, Ngs2WaveformBlock* block) {
    if (block == nullptr) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
    Ngs2WaveformFormat formatLocal{};
    Ngs2WaveformBlock local{};
    int result = SCE_NGS2_OK;
    if (!ReadGuest(format, formatLocal)) {
        result = SCE_NGS2_ERROR_INVALID_WAVEFORM_FORMAT;
    } else if (IsPcmType(formatLocal.waveform_type)) {
        local = PcmBlock(formatLocal.waveform_type, formatLocal.num_channels, sample_pos, num_samples);
    } else if (formatLocal.waveform_type == SCE_NGS2_WAVEFORM_TYPE_VAG) {
        local = VagBlock(formatLocal.num_channels, sample_pos, num_samples);
    } else if (formatLocal.waveform_type != SCE_NGS2_WAVEFORM_TYPE_ATRAC9) {
        result = SCE_NGS2_ERROR_UNKNOWN_WAVEFORM_FORMAT;
    } else {
        local = Atrac9Block(formatLocal.config_data, sample_pos, num_samples);
    }
    if (!WriteGuest(block, local)) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
    return result;
}

int APS5_VABI sceNgs2GetWaveformFrameInfo(const Ngs2WaveformFormat* format, uint32_t* out_frame_size, uint32_t* out_num_frame_samples, uint32_t* out_units_per_frame, uint32_t* out_num_delay_samples) {
    if (out_frame_size == nullptr || out_num_frame_samples == nullptr || out_units_per_frame == nullptr || out_num_delay_samples == nullptr) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
    Ngs2WaveformFormat formatLocal{};
    if (!ReadGuest(format, formatLocal) || formatLocal.num_channels == 0 || formatLocal.num_channels > NGS2_MAX_CHANNELS || formatLocal.sample_rate == 0 ||
        formatLocal.sample_rate > MAX_SAMPLE_RATE) {
        return SCE_NGS2_ERROR_INVALID_WAVEFORM_FORMAT;
    }
    std::uint32_t frameSize, frameSamples, unitsPerFrame, delaySamples;
    if (formatLocal.waveform_type != SCE_NGS2_WAVEFORM_TYPE_ATRAC9) {
        frameSize = static_cast<std::uint32_t>(formatLocal.num_channels * Ngs2PcmSampleBytes(formatLocal.waveform_type));
        frameSamples = 1;
        unitsPerFrame = 1;
        delaySamples = 0;
    } else {
        Atrac9CodecInfo codec{};
        if (!MatchingCodecInfo(formatLocal, codec)) return SCE_NGS2_ERROR_INVALID_WAVEFORM_FORMAT;
        frameSize = static_cast<std::uint32_t>(codec.superframeSize);
        frameSamples = static_cast<std::uint32_t>(codec.frameSamples * codec.framesInSuperframe);
        unitsPerFrame = static_cast<std::uint32_t>(codec.framesInSuperframe);
        delaySamples = static_cast<std::uint32_t>(codec.frameSamples);
    }
    if (!WriteGuest(out_frame_size, frameSize) || !WriteGuest(out_num_frame_samples, frameSamples) || !WriteGuest(out_units_per_frame, unitsPerFrame) ||
        !WriteGuest(out_num_delay_samples, delaySamples)) {
        return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
    }
    return SCE_NGS2_OK;
}

}

#pragma GCC visibility pop
