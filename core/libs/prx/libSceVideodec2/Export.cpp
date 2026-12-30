#include "prx/libSceVideodec2/include/Api.hpp"
#include "prx/libSceVideodec2/include/PictureMetadata.hpp"
#include <algorithm>
#include <array>
#include <span>
#include <cstdint>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <vector>
#include <cerrno>
#include <limits>
#include <stdexcept>
#include <string>
#include "prx/libc/include/General.hpp"
#include "prx/libkernel_sys/include/Api.hpp"
#include "AvcMetadata.hpp"
#include "HevcMetadata.hpp"
#include "prx/libc/include/GuestArena.hpp"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/frame.h>
#include <libavutil/pixdesc.h>
#include <libswscale/swscale.h>
}

namespace {

using namespace SceVideodec2;
using SceVideodec2::Internal::Crop;
using SceVideodec2::Internal::PictureHeader;

struct UnsupportedPictureInfo {
    std::string reason;
};

template<typename TValue>
bool CopyInGuest(TValue& destination, const TValue* source) {
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&destination, source, sizeof(TValue));
    errno = savedErrno;
    return copied;
}

template<typename TValue>
bool CopyOutGuest(TValue* destination, const TValue& source) {
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(destination, &source, sizeof(TValue));
    errno = savedErrno;
    return copied;
}

bool CopyInGuestBytes(void* destination, const void* source, std::size_t bytes) {
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    return copied;
}

bool CopyOutGuestBytes(void* destination, const void* source, std::size_t bytes) {
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    return copied;
}

bool CopyOutGuestRows(void* destination, std::size_t destinationPitch, const void* source, std::size_t sourcePitch, std::size_t rowBytes, std::size_t rows) {
    const int savedErrno = errno;
    const bool copied = GuestCopyOutRows_nid_no_patch(destination, destinationPitch, source, sourcePitch, rowBytes, rows);
    errno = savedErrno;
    return copied;
}

enum class SizedReadStatus {
    Ok,
    BadPointer,
    BadSize,
};

SizedReadStatus ReadOutputGuest(OutputInfo& destination, const OutputInfo* source) {
    if (!source) return SizedReadStatus::BadPointer;
    std::uint64_t thisSize = 0;
    if (!CopyInGuestBytes(&thisSize, source, sizeof(thisSize))) return SizedReadStatus::BadPointer;
    if (thisSize < offsetof(OutputInfo, frameFormat)) return SizedReadStatus::BadSize;
    const auto bytes = static_cast<std::size_t>(std::min<std::uint64_t>(thisSize, sizeof(OutputInfo)));
    return CopyInGuestBytes(&destination, source, bytes) ? SizedReadStatus::Ok : SizedReadStatus::BadPointer;
}

bool WriteOutputGuest(OutputInfo* destination, const OutputInfo& source) {
    if (!destination || source.thisSize < offsetof(OutputInfo, frameFormat)) return false;
    const auto bytes = static_cast<std::size_t>(std::min<std::uint64_t>(source.thisSize, sizeof(OutputInfo)));
    return CopyOutGuestBytes(destination, &source, bytes);
}

constexpr std::uint64_t WorkMemoryBytes = 1u << 20u;
constexpr std::uint32_t PitchAlignment = 256;
constexpr std::uint32_t Ps4PitchAlignment = 64;
constexpr std::uint32_t FrameBufferAlignment = 256;
constexpr std::uint32_t HeightAlignment = 32;
constexpr std::uint32_t CodecAvc = 1;
constexpr std::uint32_t CodecHevc = 974921;
constexpr std::uint32_t CodecVp9 = 2382845;
constexpr std::size_t MaxParameterSetsBytes = 2u * 1024u * 1024u;
constexpr int Videodec2ErrorAccessUnitSize = static_cast<int>(0x811D010Du);
constexpr int Videodec2ErrorAccessUnitPointer = static_cast<int>(0x811D010Eu);
constexpr int Videodec2ErrorStructureSize = static_cast<int>(0x811D0101u);
constexpr int Videodec2ErrorArgumentPointer = static_cast<int>(0x811D0102u);
constexpr int Videodec2ErrorFrameBufferSize = static_cast<int>(0x811D0106u);
constexpr int Videodec2ErrorFrameBufferPointer = static_cast<int>(0x811D0107u);
constexpr int Videodec2ErrorFrameBufferAlignment = static_cast<int>(0x811D0108u);
constexpr int Videodec2ErrorPictureCount = static_cast<int>(0x811D010Fu);
constexpr int Videodec2ErrorDecoderInstance = static_cast<int>(0x811D0103u);
constexpr int Videodec2ErrorMemorySize = static_cast<int>(0x811D0104u);
constexpr int Videodec2ErrorResourceType = static_cast<int>(0x811D0203u);
constexpr int Videodec2ErrorRefusedComputeQueue = static_cast<int>(0x811D0110u);

static_assert(sizeof(Vp9PictureInfo) == 88);
static_assert(offsetof(Vp9PictureInfo, colorSpace) == 60);
static_assert(sizeof(OutputInfo) == 0x38 && offsetof(OutputInfo, isDiscardedFrame) == 0xb && offsetof(OutputInfo, codecType) == 0xc && offsetof(OutputInfo, frameBuffer) == 0x20);

class Vp9Bits {
public:
    explicit Vp9Bits(std::span<const std::uint8_t> bytes) : bytes(bytes) {}
    std::uint32_t Read(unsigned count) {
        std::uint32_t result = 0;
        while (count-- != 0) {
            if (position / 8 >= bytes.size()) throw std::runtime_error("Videodec2: truncated VP9 header");
            result = (result << 1u) | ((bytes[position / 8] >> (7u - position % 8)) & 1u);
            ++position;
        }
        return result;
    }
private:
    std::span<const std::uint8_t> bytes;
    std::size_t position = 0;
};

struct Vp9Unit {
    std::span<const std::uint8_t> bytes;
    Vp9PictureInfo info{};
    bool shown = false;
};

Vp9Unit ParseVp9Unit(std::span<const std::uint8_t> bytes, std::array<Vp9PictureInfo, 8>& references, Vp9PictureInfo& colors, std::uint32_t count) {
    Vp9Bits bits(bytes);
    if (bits.Read(2) != 2) throw std::runtime_error("Videodec2: invalid VP9 frame marker");
    const auto low = bits.Read(1);
    const auto profile = low | (bits.Read(1) << 1u);
    if (profile == 3 && bits.Read(1) != 0) throw std::runtime_error("Videodec2: invalid VP9 reserved bit");
    Vp9Unit unit{bytes};
    auto& info = unit.info;
    if (bits.Read(1) != 0) {
        info = references[bits.Read(3)];
        if (!info.isValid) throw std::runtime_error("Videodec2: missing VP9 display reference");
        info.keyFrameFlag = 0;
        info.intraOnly = 0;
        info.profile = profile;
        info.numFrames = count;
        unit.shown = true;
        return unit;
    }
    const bool key = bits.Read(1) == 0;
    unit.shown = bits.Read(1) != 0;
    const bool resilient = bits.Read(1) != 0;
    const bool intra = !key && !unit.shown && bits.Read(1) != 0;
    if (!key && !resilient) bits.Read(2);
    const auto dimensions = [&] {
        info.frameWidth = bits.Read(16) + 1;
        info.frameHeight = bits.Read(16) + 1;
    };
    const auto render = [&] {
        const bool different = bits.Read(1) != 0;
        info.renderWidth = different ? bits.Read(16) + 1 : info.frameWidth;
        info.renderHeight = different ? bits.Read(16) + 1 : info.frameHeight;
    };
    std::uint32_t refresh = 0;
    if (key || intra) {
        if (bits.Read(24) != 0x498342) throw std::runtime_error("Videodec2: invalid VP9 sync code");
        info.bitDepth = 8;
        info.colorSpace = 1;
        if (key || profile != 0) {
            if (profile >= 2) info.bitDepth = bits.Read(1) != 0 ? 12 : 10;
            info.colorSpace = bits.Read(3);
            if (info.colorSpace != 7) {
                info.colorRange = static_cast<std::uint8_t>(bits.Read(1));
                if (profile == 1 || profile == 3) {
                    bits.Read(2);
                    if (bits.Read(1) != 0) throw std::runtime_error("Videodec2: invalid VP9 color reserved bit");
                }
            } else {
                info.colorRange = 1;
                if (profile == 1 || profile == 3) {
                    if (bits.Read(1) != 0) throw std::runtime_error("Videodec2: invalid VP9 RGB reserved bit");
                } else throw std::runtime_error("Videodec2: invalid VP9 RGB profile");
            }
        }
        refresh = key ? 255 : bits.Read(8);
        dimensions();
    } else {
        refresh = bits.Read(8);
        std::array<unsigned, 3> indexes{};
        for (auto& index : indexes) { index = bits.Read(3); bits.Read(1); }
        info = colors;
        if (!info.isValid) throw std::runtime_error("Videodec2: missing VP9 color configuration");
        bool inherited = false;
        for (const auto index : indexes) {
            if (bits.Read(1) != 0) {
                if (!references[index].isValid) throw std::runtime_error("Videodec2: missing VP9 size reference");
                info.frameWidth = references[index].frameWidth;
                info.frameHeight = references[index].frameHeight;
                inherited = true;
                break;
            }
        }
        if (!inherited) dimensions();
    }
    render();
    info.isValid = true;
    info.profile = profile;
    info.keyFrameFlag = key ? 1 : 0;
    info.intraOnly = intra ? 1 : 0;
    info.numFrames = count;
    if (key || intra) colors = info;
    for (unsigned index = 0; index < references.size(); ++index)
        if ((refresh & (1u << index)) != 0) references[index] = info;
    return unit;
}

struct Vp9Packet {
    std::array<Vp9Unit, 8> units{};
    std::size_t count = 0;

    std::span<const Vp9Unit> Span() const { return {units.data(), count}; }
};

Vp9Packet ParseVp9Packet(std::span<const std::uint8_t> bytes, std::array<Vp9PictureInfo, 8>& references, Vp9PictureInfo& colors) {
    std::array<std::span<const std::uint8_t>, 8> frames{};
    std::size_t frameCount = 0;
    const auto marker = bytes.back();
    const unsigned count = (marker & 7u) + 1;
    const unsigned magnitude = ((marker >> 3u) & 3u) + 1;
    const std::size_t indexSize = 2 + count * magnitude;
    if ((marker & 0xe0u) == 0xc0u && bytes.size() >= indexSize && bytes[bytes.size() - indexSize] == marker) {
        const auto end = bytes.size() - indexSize;
        std::size_t offset = 0;
        for (unsigned frame = 0; frame < count; ++frame) {
            std::size_t size = 0;
            for (unsigned byte = 0; byte < magnitude; ++byte)
                size |= static_cast<std::size_t>(bytes[end + 1 + frame * magnitude + byte]) << (8u * byte);
            if (size == 0 || size > end - offset) throw std::runtime_error("Videodec2: invalid VP9 superframe size");
            frames[frameCount++] = bytes.subspan(offset, size);
            offset += size;
        }
        if (offset != end) throw std::runtime_error("Videodec2: VP9 superframe contains unindexed bytes");
    } else {
        frames[frameCount++] = bytes;
    }
    Vp9Packet result{};
    result.count = frameCount;
    for (std::size_t index = 0; index < frameCount; ++index)
        result.units[index] = ParseVp9Unit(frames[index], references, colors, static_cast<std::uint32_t>(frameCount));
    return result;
}

Crop FrameCrop(const AVFrame& frame) {
    const auto* descriptor = av_pix_fmt_desc_get(static_cast<AVPixelFormat>(frame.format));
    if (!descriptor) throw std::runtime_error("Videodec2: unknown decoded pixel format");
    return {static_cast<std::uint32_t>(frame.crop_left), static_cast<std::uint32_t>(frame.crop_right),
            static_cast<std::uint32_t>(frame.crop_top), static_cast<std::uint32_t>(frame.crop_bottom),
            descriptor->log2_chroma_w, descriptor->log2_chroma_h};
}

struct Picture {
    std::uint64_t pts = 0;
    std::uint64_t dts = 0;
    std::uint64_t attached = 0;
    bool idr = false;
    Vp9PictureInfo vp9{};
    Crop crop{};
    bool hevcIdr = false;
    std::uint8_t bitDepthMinus8 = 0;
    bool avcIdr = false;
    Videodec2Hevc::Metadata hevc;
    Videodec2Avc::Metadata avc;
};

struct FrameDeleter {
    void operator()(AVFrame* frame) const { av_frame_free(&frame); }
};
using FramePointer = std::unique_ptr<AVFrame, FrameDeleter>;

struct PacketDeleter {
    void operator()(AVPacket* packet) const { av_packet_free(&packet); }
};
using PacketPointer = std::unique_ptr<AVPacket, PacketDeleter>;

struct PacketUnrefGuard {
    AVPacket* packet;
    ~PacketUnrefGuard() { av_packet_unref(packet); }
};

struct Decoder {
    std::uint32_t codec = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t profile = 0;
    std::uint32_t level = 0;
    std::uint32_t sampleBytes = 1;
    std::map<const void*, Picture> pictures;
    std::uint64_t decoded = 0;
    std::mutex mutex;
    AVCodecContext* context = nullptr;
    SwsContext* scaler = nullptr;
    std::map<std::int64_t, Picture> inputs;
    std::int64_t nextKey = 0;
    std::deque<FramePointer> ready;
    std::vector<FramePointer> spareFrames;
    PacketPointer packet;
    std::vector<std::uint8_t> auBuffer;
    std::vector<std::uint8_t> parameterSets;
    std::vector<std::uint8_t> frameStaging;
    bool lengthPrefixed = false;
    bool shortStartCodes = false;
    bool flushing = false;
    std::array<Vp9PictureInfo, 8> vp9References{};
    Vp9PictureInfo vp9Colors{};
    Videodec2Hevc::State hevc;
    Videodec2Avc::State avc;

    ~Decoder() {
        sws_freeContext(scaler);
        avcodec_free_context(&context);
    }
};

std::mutex lock;
std::map<std::uint64_t, std::shared_ptr<Decoder>> decoders;
std::map<const void*, std::uint64_t> pictureOwners;
std::uint64_t nextDecoder = 1;
std::uint64_t nextQueue = 1;

bool Trace() {
    static const bool trace = std::getenv("APS5_TRACE_VIDEODEC") != nullptr;
    return trace;
}

std::uint32_t AlignUp(std::uint32_t value, std::uint32_t alignment) {
    return (value + alignment - 1) / alignment * alignment;
}

std::uint32_t PitchBytes(std::uint32_t width, std::uint32_t sampleBytes) {
    static const bool ps4 = [] {
        const int savedErrno = errno;
        const bool process = sceKernelIsPs4Process() != 0;
        errno = savedErrno;
        return process;
    }();
    return ps4 ? AlignUp(width, Ps4PitchAlignment) * sampleBytes : AlignUp(width * sampleBytes, PitchAlignment);
}

std::uint64_t ChromaOffset(std::uint32_t width, std::uint32_t height, std::uint32_t sampleBytes) {
    return static_cast<std::uint64_t>(PitchBytes(width, sampleBytes)) * height;
}

std::uint64_t LumaBytes(std::uint32_t width, std::uint32_t height, std::uint32_t sampleBytes) {
    return static_cast<std::uint64_t>(PitchBytes(width, sampleBytes)) * AlignUp(height, HeightAlignment);
}

std::uint32_t ConfiguredSampleBytes(std::uint32_t codec, std::uint32_t profile) {
    if (codec == CodecAvc && (profile == AV_PROFILE_H264_HIGH_10 || profile == AV_PROFILE_H264_HIGH_422 ||
                              profile == AV_PROFILE_H264_HIGH_444_PREDICTIVE || profile == AV_PROFILE_H264_CAVLC_444)) return 2;
    return (codec == CodecHevc || codec == CodecVp9) && profile == 2 ? 2 : 1;
}

template <typename TObject>
bool Fits(const TObject* object, std::size_t end) {
    return object->thisSize >= end;
}

std::shared_ptr<Decoder> FindDecoder(std::uint64_t handle) {
    std::lock_guard guard(lock);
    const auto found = decoders.find(handle);
    return found != decoders.end() ? found->second : nullptr;
}

AVCodecID CodecId(std::uint32_t codec) {
    switch (codec) {
        case CodecAvc: return AV_CODEC_ID_H264;
        case CodecHevc: return AV_CODEC_ID_HEVC;
        case CodecVp9: return AV_CODEC_ID_VP9;
        default: throw std::runtime_error("Videodec2: unsupported codec");
    }
}

void OpenCodec(Decoder& decoder) {
    const AVCodec* codec = avcodec_find_decoder(CodecId(decoder.codec));
    if (codec == nullptr) throw std::runtime_error("Videodec2: decoder is unavailable");
    decoder.context = avcodec_alloc_context3(codec);
    if (decoder.context == nullptr) throw std::runtime_error("Videodec2: cannot allocate codec context");
    decoder.context->err_recognition = AV_EF_EXPLODE;
    decoder.context->thread_count = 0;
    decoder.context->thread_type = FF_THREAD_SLICE;
    decoder.context->apply_cropping = 0;
    if (avcodec_open2(decoder.context, codec, nullptr) < 0) {
        avcodec_free_context(&decoder.context);
        throw std::runtime_error("Videodec2: cannot open decoder");
    }
}

bool TilesAsAvcc(const std::uint8_t* data, std::size_t size) {
    if (size < 4) return false;
    for (std::size_t index = 0; index < size;) {
        if (size - index < 4) return false;
        const std::size_t length = (static_cast<std::size_t>(data[index]) << 24u) | (static_cast<std::size_t>(data[index + 1]) << 16u) | (static_cast<std::size_t>(data[index + 2]) << 8u) | data[index + 3];
        if (length == 0 || length > size - index - 4) return false;
        index += 4 + length;
    }
    return true;
}

bool StartsWithStartCode(const std::uint8_t* data, std::size_t size) {
    return size >= 3 && data[0] == 0 && data[1] == 0 && (data[2] == 1 || (size >= 4 && data[2] == 0 && data[3] == 1));
}

AVPacket* AcquirePacket(Decoder& decoder, const char* message) {
    if (!decoder.packet) {
        decoder.packet.reset(av_packet_alloc());
        if (!decoder.packet) throw std::runtime_error(message);
    } else {
        av_packet_unref(decoder.packet.get());
    }
    return decoder.packet.get();
}

std::size_t FindStartCode(const std::uint8_t* data, std::size_t from, std::size_t searchEnd) {
    std::size_t cursor = from + 2;
    while (cursor < searchEnd) {
        const auto* hit = static_cast<const std::uint8_t*>(std::memchr(data + cursor, 1, searchEnd - cursor));
        if (!hit) break;
        const auto pos = static_cast<std::size_t>(hit - data);
        if (data[pos - 2] == 0 && data[pos - 1] == 0) return pos - 2;
        cursor = pos + 1;
    }
    return searchEnd;
}

std::span<const std::uint8_t> ToAnnexB(Decoder& decoder, std::span<std::uint8_t> bytes) {
    const bool tiles = TilesAsAvcc(bytes.data(), bytes.size());
    const bool opensWithStartCode = StartsWithStartCode(bytes.data(), bytes.size());
    if (!tiles && !opensWithStartCode) throw std::runtime_error("Videodec2: access unit is neither Annex-B nor length-prefixed");
    const bool shortStartCode = opensWithStartCode && bytes[2] == 1;
    bool lengthPrefixed = tiles;
    if (tiles && opensWithStartCode) {
        lengthPrefixed = shortStartCode ? !decoder.shortStartCodes : decoder.lengthPrefixed;
    } else {
        decoder.lengthPrefixed = tiles;
        if (tiles || shortStartCode) decoder.shortStartCodes = shortStartCode;
    }
    if (lengthPrefixed) {
        for (std::size_t index = 0; index < bytes.size();) {
            const std::size_t length = (static_cast<std::size_t>(bytes[index]) << 24u) |
                (static_cast<std::size_t>(bytes[index + 1]) << 16u) |
                (static_cast<std::size_t>(bytes[index + 2]) << 8u) |
                bytes[index + 3];
            bytes[index] = 0;
            bytes[index + 1] = 0;
            bytes[index + 2] = 0;
            bytes[index + 3] = 1;
            index += 4 + length;
        }
    }
    return bytes;
}

bool CarriesAvcSlice(std::span<const std::uint8_t> unit) {
    if (unit.size() < 4) return false;
    const std::size_t limit = unit.size() - 1;
    for (std::size_t index = FindStartCode(unit.data(), 0, limit); index < limit; index = FindStartCode(unit.data(), index + 3, limit)) {
        const auto type = unit[index + 3] & 0x1fu;
        if (type >= 1 && type <= 5) return true;
    }
    return false;
}

bool CarriesHevcSlice(std::span<const std::uint8_t> unit) {
    if (unit.size() < 4) return false;
    const std::size_t limit = unit.size() - 1;
    for (std::size_t index = FindStartCode(unit.data(), 0, limit); index < limit; index = FindStartCode(unit.data(), index + 3, limit)) {
        const auto type = (unit[index + 3] >> 1u) & 0x3fu;
        if (type < 32) return true;
    }
    return false;
}

bool StartsHevcIdr(std::span<const std::uint8_t> unit) {
    if (unit.size() < 4) return false;
    const std::size_t limit = unit.size() - 1;
    for (std::size_t index = FindStartCode(unit.data(), 0, limit); index < limit; index = FindStartCode(unit.data(), index + 3, limit)) {
        const auto type = (unit[index + 3] >> 1u) & 0x3fu;
        if (type < 32) return type == 19 || type == 20;
    }
    return false;
}

bool StartsAvcIdr(std::span<const std::uint8_t> unit) {
    if (unit.size() < 4) return false;
    const std::size_t limit = unit.size() - 1;
    for (std::size_t index = FindStartCode(unit.data(), 0, limit); index < limit; index = FindStartCode(unit.data(), index + 3, limit)) {
        const auto type = unit[index + 3] & 0x1fu;
        if (type >= 1 && type <= 5) return type == 5;
    }
    return false;
}

void RecycleFrame(Decoder& decoder, FramePointer frame) {
    if (!frame || decoder.spareFrames.size() >= 4) return;
    av_frame_unref(frame.get());
    decoder.spareFrames.push_back(std::move(frame));
}

void Receive(Decoder& decoder) {
    for (;;) {
        FramePointer frame;
        if (!decoder.spareFrames.empty()) {
            frame = std::move(decoder.spareFrames.back());
            decoder.spareFrames.pop_back();
        } else {
            frame.reset(av_frame_alloc());
            if (!frame) throw std::runtime_error("Videodec2: cannot allocate frame");
        }
        const int result = avcodec_receive_frame(decoder.context, frame.get());
        if (result == AVERROR(EAGAIN) || result == AVERROR_EOF) {
            RecycleFrame(decoder, std::move(frame));
            return;
        }
        if (result < 0 || frame->decode_error_flags != 0) {
            RecycleFrame(decoder, std::move(frame));
            throw std::runtime_error("Videodec2: frame decoding failed");
        }
        decoder.ready.push_back(std::move(frame));
    }
}

void Send(Decoder& decoder, const AVPacket* packet) {
    const int result = avcodec_send_packet(decoder.context, packet);
    if (result < 0) throw std::runtime_error("Videodec2: packet submission failed");
    Receive(decoder);
}

void InterleaveChroma8(std::uint8_t* __restrict__ dst, const std::uint8_t* __restrict__ u, const std::uint8_t* __restrict__ v, std::uint32_t pairs) {
    for (std::uint32_t column = 0; column < pairs; ++column) {
        dst[column * 2] = u[column];
        dst[column * 2 + 1] = v[column];
    }
}

void InterleaveChroma10(std::uint8_t* __restrict__ dst, const std::uint8_t* __restrict__ u, const std::uint8_t* __restrict__ v, std::uint32_t pairs) {
    for (std::uint32_t column = 0; column < pairs; ++column) {
        std::memcpy(dst + column * 4, u + column * 2, 2);
        std::memcpy(dst + column * 4 + 2, v + column * 2, 2);
    }
}

bool CopyOutNv12Planes(std::uint8_t* target, const std::uint8_t* lumaSrc, const std::uint8_t* chromaSrc, std::uint64_t chromaOffset, std::uint32_t pitch, std::uint32_t rowBytes, std::uint32_t height) {
    if (rowBytes == pitch) {
        if (!CopyOutGuestBytes(target, lumaSrc, static_cast<std::size_t>(pitch) * height)) return false;
        return CopyOutGuestBytes(target + chromaOffset, chromaSrc, static_cast<std::size_t>(pitch) * (height / 2));
    }
    if (!CopyOutGuestRows(target, pitch, lumaSrc, pitch, rowBytes, height)) return false;
    return CopyOutGuestRows(target + chromaOffset, pitch, chromaSrc, pitch, rowBytes, height / 2);
}

bool WriteNv12(Decoder& decoder, const AVFrame& frame, std::uint8_t* target, std::uint64_t bytes) {
    if (frame.width <= 0 || frame.height <= 0 || frame.width % 2 != 0 || frame.height % 2 != 0) throw std::runtime_error("Videodec2: unsupported frame dimensions");
    const auto width = static_cast<std::uint32_t>(frame.width);
    const auto height = static_cast<std::uint32_t>(frame.height);
    const auto format = static_cast<AVPixelFormat>(frame.format);
    const AVPixFmtDescriptor* descriptor = av_pix_fmt_desc_get(format);
    if (descriptor == nullptr || descriptor->comp[0].depth > 10) throw std::runtime_error("Videodec2: output deeper than 10 bits is not implemented");
    const std::uint32_t sampleBytes = descriptor->comp[0].depth > 8 ? 2 : 1;
    if (sampleBytes == 2 && format != AV_PIX_FMT_YUV420P10LE) throw std::runtime_error("Videodec2: 10-bit output from a decoded format other than yuv420p10le is not implemented");
    decoder.sampleBytes = sampleBytes;
    const auto rowBytes = width * sampleBytes;
    const auto pitch = PitchBytes(width, sampleBytes);
    const auto luma = ChromaOffset(width, height, sampleBytes);
    const auto chromaRows = height / 2;
    const auto totalBytes = luma + static_cast<std::uint64_t>(pitch) * chromaRows;
    if (totalBytes > bytes) return false;
    if (sampleBytes == 2 || format == AV_PIX_FMT_YUV420P || format == AV_PIX_FMT_YUVJ420P) {
        const auto chromaBytes = static_cast<std::size_t>(rowBytes) * chromaRows;
        if (frame.linesize[0] >= 0) {
            const auto srcPitch = static_cast<std::size_t>(frame.linesize[0]);
            if (rowBytes == pitch && srcPitch == pitch) {
                if (!CopyOutGuestBytes(target, frame.data[0], static_cast<std::size_t>(pitch) * height)) throw std::runtime_error("Videodec2: invalid argument pointer");
            } else {
                if (!CopyOutGuestRows(target, pitch, frame.data[0], srcPitch, rowBytes, height)) throw std::runtime_error("Videodec2: invalid argument pointer");
            }
        } else {
            const auto lumaBytes = static_cast<std::size_t>(rowBytes) * height;
            if (decoder.frameStaging.size() < lumaBytes) decoder.frameStaging.resize(lumaBytes);
            for (std::uint32_t row = 0; row < height; ++row) {
                std::memcpy(decoder.frameStaging.data() + static_cast<std::size_t>(row) * rowBytes,
                    frame.data[0] + static_cast<std::ptrdiff_t>(row) * frame.linesize[0], rowBytes);
            }
            if (!CopyOutGuestRows(target, pitch, decoder.frameStaging.data(), rowBytes, rowBytes, height)) throw std::runtime_error("Videodec2: invalid argument pointer");
        }
        if (decoder.frameStaging.size() < chromaBytes) decoder.frameStaging.resize(chromaBytes);
        const auto pairs = width / 2;
        for (std::uint32_t row = 0; row < chromaRows; ++row) {
            const auto* u = frame.data[1] + static_cast<std::ptrdiff_t>(row) * frame.linesize[1];
            const auto* v = frame.data[2] + static_cast<std::ptrdiff_t>(row) * frame.linesize[2];
            auto* uv = decoder.frameStaging.data() + static_cast<std::size_t>(row) * rowBytes;
            if (sampleBytes == 2) InterleaveChroma10(uv, u, v, pairs);
            else InterleaveChroma8(uv, u, v, pairs);
        }
        if (rowBytes == pitch) {
            if (!CopyOutGuestBytes(target + luma, decoder.frameStaging.data(), chromaBytes)) throw std::runtime_error("Videodec2: invalid argument pointer");
        } else {
            if (!CopyOutGuestRows(target + luma, pitch, decoder.frameStaging.data(), rowBytes, rowBytes, chromaRows)) throw std::runtime_error("Videodec2: invalid argument pointer");
        }
        return true;
    }
    if (decoder.frameStaging.size() < static_cast<std::size_t>(totalBytes)) decoder.frameStaging.resize(static_cast<std::size_t>(totalBytes));
    std::uint8_t* planes[4] = {decoder.frameStaging.data(), decoder.frameStaging.data() + luma, nullptr, nullptr};
    const int strides[4] = {static_cast<int>(pitch), static_cast<int>(pitch), 0, 0};
    auto samples = format;
    if (samples == AV_PIX_FMT_YUVJ422P) samples = AV_PIX_FMT_YUV422P;
    else if (samples == AV_PIX_FMT_YUVJ444P) samples = AV_PIX_FMT_YUV444P;
    decoder.scaler = sws_getCachedContext(decoder.scaler, frame.width, frame.height, samples, frame.width, frame.height, AV_PIX_FMT_NV12, SWS_BILINEAR, nullptr, nullptr, nullptr);
    if (decoder.scaler == nullptr) return false;
    if (sws_scale(decoder.scaler, frame.data, frame.linesize, 0, frame.height, planes, strides) != frame.height) return false;
    if (!CopyOutNv12Planes(target, planes[0], planes[1], luma, pitch, rowBytes, height)) throw std::runtime_error("Videodec2: invalid argument pointer");
    return true;
}

void ClearOutput(const Decoder& decoder, FrameBuffer* frame, FrameBuffer* localFrame, OutputInfo* output, OutputInfo& localOutput) {
    const auto writableGuest = [](void* destination, std::size_t bytes) {
        const int savedErrno = errno;
        bool writable = false;
        {
            const GuestArena::HostWrite write(destination, bytes);
            writable = write.Open() && GuestWritable_nid_no_patch(destination, bytes);
        }
        errno = savedErrno;
        return writable;
    };
    if (frame && (!localFrame || !writableGuest(frame, sizeof(FrameBuffer)))) {
        throw std::runtime_error("Videodec2: invalid argument pointer");
    }
    if (!output || localOutput.thisSize < offsetof(OutputInfo, frameFormat)) {
        throw std::runtime_error("Videodec2: invalid argument pointer");
    }
    const auto outputBytes = static_cast<std::size_t>(std::min<std::uint64_t>(localOutput.thisSize, sizeof(OutputInfo)));
    if (!writableGuest(output, outputBytes)) {
        throw std::runtime_error("Videodec2: invalid argument pointer");
    }
    localOutput.isValid = false;
    localOutput.isErrorFrame = false;
    localOutput.pictureCount = 0;
    localOutput.codecType = decoder.codec;
    if (!WriteOutputGuest(output, localOutput)) throw std::runtime_error("Videodec2: invalid argument pointer");
    if (frame && localFrame) {
        localFrame->isAccepted = false;
        if (!CopyOutGuest(frame, *localFrame)) throw std::runtime_error("Videodec2: invalid argument pointer");
    }
}

void EmitDecoded(std::uint64_t handle, Decoder& decoder, FrameBuffer* frame, FrameBuffer* localFrame, OutputInfo* output, OutputInfo& localOutput) {
    ClearOutput(decoder, frame, localFrame, output, localOutput);
    if (decoder.ready.empty()) return;
    if (!frame || !localFrame || !localFrame->frameBuffer) throw std::runtime_error("Videodec2: missing output buffer");
    auto picture = std::move(decoder.ready.front());
    decoder.ready.pop_front();
    const auto key = picture->pts;
    const auto found = decoder.inputs.find(key);
    if (found == decoder.inputs.end()) throw std::runtime_error("Videodec2: missing picture timestamps");
    auto timestamps = found->second;
    decoder.inputs.erase(found);
    timestamps.idr = (picture->flags & AV_FRAME_FLAG_KEY) != 0;
    timestamps.crop = FrameCrop(*picture);
    decoder.width = static_cast<std::uint32_t>(picture->width);
    decoder.height = static_cast<std::uint32_t>(picture->height);
    if (decoder.context->profile > 0) decoder.profile = static_cast<std::uint32_t>(decoder.context->profile) & 0xffu;
    if (decoder.context->level > 0) decoder.level = static_cast<std::uint32_t>(decoder.context->level);
    if (!WriteNv12(decoder, *picture, static_cast<std::uint8_t*>(localFrame->frameBuffer), localFrame->frameBufferSize)) throw std::runtime_error("Videodec2: NV12 conversion failed");
    RecycleFrame(decoder, std::move(picture));
    timestamps.bitDepthMinus8 = decoder.sampleBytes == 2 ? 2 : 0;
    const auto pitch = PitchBytes(decoder.width, decoder.sampleBytes);
    localFrame->isAccepted = true;
    localOutput.isValid = true;
    localOutput.isErrorFrame = false;
    localOutput.pictureCount = 1;
    localOutput.isDiscardedFrame = false;
    localOutput.frameWidth = decoder.width;
    localOutput.framePitch = pitch / decoder.sampleBytes;
    localOutput.frameHeight = decoder.height;
    localOutput.frameBuffer = localFrame->frameBuffer;
    localOutput.frameBufferSize = localFrame->frameBufferSize;
    if (Fits(&localOutput, offsetof(OutputInfo, framePitchInBytes) + 4)) {
        localOutput.frameFormat = 0;
        localOutput.framePitchInBytes = pitch;
    }
    if (!CopyOutGuest(frame, *localFrame) || !WriteOutputGuest(output, localOutput)) {
        throw std::runtime_error("Videodec2: invalid argument pointer");
    }
    decoder.pictures[localFrame->frameBuffer] = timestamps;
    std::lock_guard guard(lock);
    if (decoders.contains(handle)) pictureOwners[localFrame->frameBuffer] = handle;
}

}

extern "C" {

int APS5_VABI sceVideodec2QueryComputeMemoryInfo_nid_postfix(ComputeMemoryInfo* info) {
    ComputeMemoryInfo localInfo{};
    if (!info || !CopyInGuest(localInfo, info)) return Videodec2ErrorArgumentPointer;
    if (localInfo.thisSize != sizeof(ComputeMemoryInfo)) return Videodec2ErrorStructureSize;
    if (Trace()) std::fprintf(stderr, "[videodec2] QueryComputeMemoryInfo size=%llu\n", static_cast<unsigned long long>(localInfo.thisSize));
    localInfo.cpuGpuMemorySize = WorkMemoryBytes;
    if (!CopyOutGuest(info, localInfo)) return Videodec2ErrorArgumentPointer;
    return 0;
}

int APS5_VABI sceVideodec2AllocateComputeQueue_nid_postfix(const ComputeConfigInfo* config, const ComputeMemoryInfo* memory, std::uint64_t* queue) {
    ComputeConfigInfo localConfig{};
    ComputeMemoryInfo localMemory{};
    if (!config || !memory || !queue || !CopyInGuest(localConfig, config) || !CopyInGuest(localMemory, memory)) {
        throw std::runtime_error("Videodec2: invalid argument pointer");
    }
    if (Trace()) std::fprintf(stderr, "[videodec2] AllocateComputeQueue config=%llu memory=%llu\n", static_cast<unsigned long long>(localConfig.thisSize), static_cast<unsigned long long>(localMemory.thisSize));
    std::lock_guard guard(lock);
    const std::uint64_t allocated = nextQueue;
    if (!CopyOutGuest(queue, allocated)) throw std::runtime_error("Videodec2: invalid argument pointer");
    ++nextQueue;
    return 0;
}

int APS5_VABI sceVideodec2ReleaseComputeQueue_nid_postfix(std::uint64_t queue) {
    if (queue == 0) return Videodec2ErrorRefusedComputeQueue;
    return 0;
}

int APS5_VABI sceVideodec2QueryDecoderMemoryInfo_nid_postfix(const DecoderConfigInfo* config, DecoderMemoryInfo* memory) {
    DecoderConfigInfo localConfig{};
    DecoderMemoryInfo localMemory{};
    if (!config || !memory || !CopyInGuest(localConfig, config) || !CopyInGuest(localMemory, memory)) {
        throw std::runtime_error("Videodec2: invalid argument pointer");
    }
    if (Trace()) std::fprintf(stderr, "[videodec2] QueryDecoderMemoryInfo config=%llu memory=%llu codec=%u profile=%u %dx%d dpb=%d\n", static_cast<unsigned long long>(localConfig.thisSize), static_cast<unsigned long long>(localMemory.thisSize), localConfig.codecType, localConfig.profile, localConfig.maxFrameWidth, localConfig.maxFrameHeight, localConfig.maxDpbFrameCount);
    localMemory.cpuMemorySize = WorkMemoryBytes;
    localMemory.gpuMemorySize = WorkMemoryBytes;
    localMemory.cpuGpuMemorySize = WorkMemoryBytes;
    if (localConfig.maxFrameWidth <= 0 || localConfig.maxFrameHeight <= 0) {
        if (!CopyOutGuest(memory, localMemory)) throw std::runtime_error("Videodec2: invalid argument pointer");
        throw std::runtime_error("Videodec2: invalid frame dimensions");
    }
    const auto width = static_cast<std::uint32_t>(localConfig.maxFrameWidth);
    const auto height = static_cast<std::uint32_t>(localConfig.maxFrameHeight);
    localMemory.maxFrameBufferSize = LumaBytes(width, height, ConfiguredSampleBytes(localConfig.codecType, localConfig.profile)) * 3 / 2;
    localMemory.frameBufferAlignment = FrameBufferAlignment;
    if (!CopyOutGuest(memory, localMemory)) throw std::runtime_error("Videodec2: invalid argument pointer");
    return 0;
}

static int CreateDecoderInternal(const DecoderConfigInfo& localConfig, const DecoderMemoryInfo& localMemory, std::uint64_t* handle) {
    static_cast<void>(localMemory);
    CodecId(localConfig.codecType);
    auto decoder = std::make_shared<Decoder>();
    decoder->codec = localConfig.codecType;
    OpenCodec(*decoder);
    std::lock_guard guard(lock);
    const std::uint64_t allocated = nextDecoder;
    if (!CopyOutGuest(handle, allocated)) throw std::runtime_error("Videodec2: invalid argument pointer");
    ++nextDecoder;
    decoders.emplace(allocated, decoder);
    std::fprintf(stderr, "[videodec2] decoder %llu: codec=%u max %dx%d (%s)\n", static_cast<unsigned long long>(allocated), localConfig.codecType, localConfig.maxFrameWidth, localConfig.maxFrameHeight, decoder->context->codec->long_name);
    return 0;
}

int APS5_VABI sceVideodec2CreateDecoder_nid_postfix(const DecoderConfigInfo* config, const DecoderMemoryInfo* memory, std::uint64_t* handle) {
    DecoderConfigInfo localConfig{};
    DecoderMemoryInfo localMemory{};
    if (!config || !memory || !handle || !CopyInGuest(localConfig, config) || !CopyInGuest(localMemory, memory)) {
        throw std::runtime_error("Videodec2: invalid argument pointer");
    }
    return CreateDecoderInternal(localConfig, localMemory, handle);
}

int APS5_VABI sceVideodec2CreateDecoderBid(std::uint32_t bid, const DecoderConfigInfo* config, const DecoderMemoryInfo* memory, std::uint64_t* handle) {
    if (!config) throw std::runtime_error("Videodec2: invalid argument pointer");
    DecoderConfigInfo localConfig{};
    if (!CopyInGuest(localConfig, config)) throw std::runtime_error("Videodec2: invalid argument pointer");
    if (localConfig.resourceType == 1) return Videodec2ErrorResourceType;
    if (!memory || !handle) throw std::runtime_error("Videodec2: invalid argument pointer");
    DecoderMemoryInfo localMemory{};
    if (!CopyInGuest(localMemory, memory)) throw std::runtime_error("Videodec2: invalid argument pointer");
    if (bid != 1) NotImplemented_nid_no_patch(__func__);
    return CreateDecoderInternal(localConfig, localMemory, handle);
}

int APS5_VABI sceVideodec2MapMemory(std::uint64_t handle, void* memory, std::uint64_t size) {
    if (handle == 0) return Videodec2ErrorDecoderInstance;
    std::lock_guard guard(lock);
    if (!decoders.contains(handle)) return Videodec2ErrorDecoderInstance;
    if (!memory) return Videodec2ErrorArgumentPointer;
    if (size == 0) return Videodec2ErrorMemorySize;
    return 0;
}

int APS5_VABI sceVideodec2CreateHevcDecoder(const DecoderConfigInfo* config, const DecoderMemoryInfo* memory, std::uint64_t* handle) {
    return sceVideodec2CreateDecoder_nid_postfix(config, memory, handle);
}

int APS5_VABI sceVideodec2QueryHevcDecoderMemoryInfo(const DecoderConfigInfo* config, DecoderMemoryInfo* memory) {
    return sceVideodec2QueryDecoderMemoryInfo_nid_postfix(config, memory);
}

int APS5_VABI sceVideodec2DeleteDecoder_nid_postfix(std::uint64_t handle) {
    std::lock_guard guard(lock);
    if (decoders.erase(handle) == 0) throw std::runtime_error("Videodec2: invalid decoder handle");
    std::erase_if(pictureOwners, [handle](const auto& owner) { return owner.second == handle; });
    return 0;
}

int APS5_VABI sceVideodec2Decode_nid_postfix(std::uint64_t handle, const InputData* input, FrameBuffer* frame, OutputInfo* output) {
    InputData localInput{};
    OutputInfo localOutput{};
    FrameBuffer localFrame{};
    if (!input || !output || !CopyInGuest(localInput, input)) {
        throw std::runtime_error("Videodec2: invalid argument pointer");
    }
    const auto outputStatus = ReadOutputGuest(localOutput, output);
    if (outputStatus == SizedReadStatus::BadPointer) throw std::runtime_error("Videodec2: invalid argument pointer");
    if (outputStatus == SizedReadStatus::BadSize) return Videodec2ErrorStructureSize;
    if (frame && !CopyInGuest(localFrame, frame)) {
        throw std::runtime_error("Videodec2: invalid argument pointer");
    }
    const auto found = FindDecoder(handle);
    if (!found) throw std::runtime_error("Videodec2: invalid decoder handle");
    auto& decoder = *found;
    std::lock_guard guard(decoder.mutex);
    if (!localInput.auData || localInput.auSize == 0) {
        ClearOutput(decoder, frame, frame ? &localFrame : nullptr, output, localOutput);
        return localInput.auData ? Videodec2ErrorAccessUnitSize : Videodec2ErrorAccessUnitPointer;
    }
    if (Trace() && decoder.decoded < 3) std::fprintf(stderr, "[videodec2] Decode input=%llu frame=%llu output=%llu au=%llu pts=%llu size=%ux%u fb=%p/%llu\n", static_cast<unsigned long long>(localInput.thisSize), static_cast<unsigned long long>(frame ? localFrame.thisSize : 0), static_cast<unsigned long long>(localOutput.thisSize), static_cast<unsigned long long>(localInput.auSize), static_cast<unsigned long long>(localInput.ptsData), decoder.width, decoder.height, frame ? localFrame.frameBuffer : nullptr, static_cast<unsigned long long>(frame ? localFrame.frameBufferSize : 0));
    ++decoder.decoded;
    const Picture picture{localInput.ptsData, localInput.dtsData, localInput.attachedData};
    if (decoder.flushing) {
        avcodec_flush_buffers(decoder.context);
        decoder.hevc.afterEnd = true;
        decoder.flushing = false;
    }
    if (localInput.auSize > static_cast<std::uint64_t>(std::numeric_limits<int>::max())) throw std::runtime_error("Videodec2: invalid access unit");
    const auto auSize = static_cast<std::size_t>(localInput.auSize);
    if (decoder.auBuffer.size() < auSize) decoder.auBuffer.resize(auSize);
    if (!CopyInGuestBytes(decoder.auBuffer.data(), localInput.auData, auSize)) {
        throw std::runtime_error("Videodec2: invalid argument pointer");
    }
    const std::span<std::uint8_t> auSpan(decoder.auBuffer.data(), auSize);
    if (decoder.codec == CodecVp9) {
        auto references = decoder.vp9References;
        auto colors = decoder.vp9Colors;
        const auto parsed = ParseVp9Packet(auSpan, references, colors);
        for (const auto& unit : parsed.Span()) {
            AVPacket* packet = AcquirePacket(decoder, "Videodec2: cannot allocate VP9 packet");
            PacketUnrefGuard packetGuard{packet};
            if (av_new_packet(packet, static_cast<int>(unit.bytes.size())) < 0) throw std::runtime_error("Videodec2: cannot allocate VP9 packet data");
            std::memcpy(packet->data, unit.bytes.data(), unit.bytes.size());
            packet->pts = decoder.nextKey;
            auto tagged = picture;
            tagged.vp9 = unit.info;
            tagged.vp9.ptsData = picture.pts;
            tagged.vp9.dtsData = picture.dts;
            tagged.vp9.attachedData = picture.attached;
            const auto key = decoder.nextKey++;
            decoder.inputs.emplace(key, tagged);
            Send(decoder, packet);
            if (!unit.shown) decoder.inputs.erase(key);
        }
        decoder.vp9References = references;
        decoder.vp9Colors = colors;
        EmitDecoded(handle, decoder, frame, frame ? &localFrame : nullptr, output, localOutput);
        return 0;
    }
    const auto unit = ToAnnexB(decoder, auSpan);
    if ((decoder.codec == CodecAvc && !CarriesAvcSlice(unit)) || (decoder.codec == CodecHevc && !CarriesHevcSlice(unit))) {
        if (decoder.parameterSets.size() + unit.size() > MaxParameterSetsBytes) throw std::runtime_error("Videodec2: invalid access unit");
        if (decoder.codec == CodecAvc) Videodec2Avc::Parse_nid_no_patch(decoder.avc, unit);
        else Videodec2Hevc::Parse_nid_no_patch(decoder.hevc, unit);
        decoder.parameterSets.insert(decoder.parameterSets.end(), unit.begin(), unit.end());
        EmitDecoded(handle, decoder, frame, frame ? &localFrame : nullptr, output, localOutput);
        return 0;
    }
    AVPacket* packet = AcquirePacket(decoder, "Videodec2: cannot allocate packet");
    PacketUnrefGuard packetGuard{packet};
    if (decoder.parameterSets.size() + unit.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) throw std::runtime_error("Videodec2: invalid access unit");
    if (av_new_packet(packet, static_cast<int>(decoder.parameterSets.size() + unit.size())) < 0) throw std::runtime_error("Videodec2: cannot allocate packet data");
    if (!decoder.parameterSets.empty()) std::memcpy(packet->data, decoder.parameterSets.data(), decoder.parameterSets.size());
    std::memcpy(packet->data + decoder.parameterSets.size(), unit.data(), unit.size());
    decoder.parameterSets.clear();
    packet->pts = decoder.nextKey;
    auto tagged = picture;
    tagged.hevcIdr = decoder.codec == CodecHevc && StartsHevcIdr(unit);
    tagged.avcIdr = decoder.codec == CodecAvc && StartsAvcIdr(unit);
    if (decoder.codec == CodecHevc) {
        tagged.hevc = Videodec2Hevc::Parse_nid_no_patch(decoder.hevc, unit);
        tagged.hevc.info.ptsData = picture.pts;
        tagged.hevc.info.dtsData = picture.dts;
        tagged.hevc.info.attachedData = picture.attached;
    }
    if (decoder.codec == CodecAvc) {
        tagged.avc = Videodec2Avc::Parse_nid_no_patch(decoder.avc, unit);
        tagged.avc.info.ptsData = picture.pts;
        tagged.avc.info.dtsData = picture.dts;
        tagged.avc.info.attachedData = picture.attached;
    }
    decoder.inputs.emplace(decoder.nextKey++, tagged);
    Send(decoder, packet);
    EmitDecoded(handle, decoder, frame, frame ? &localFrame : nullptr, output, localOutput);
    return 0;
}

int APS5_VABI sceVideodec2Flush_nid_postfix(std::uint64_t handle, FrameBuffer* frame, OutputInfo* output) {
    OutputInfo localOutput{};
    FrameBuffer localFrame{};
    const auto outputStatus = ReadOutputGuest(localOutput, output);
    if (outputStatus == SizedReadStatus::BadPointer) throw std::runtime_error("Videodec2: invalid argument pointer");
    if (outputStatus == SizedReadStatus::BadSize) return Videodec2ErrorStructureSize;
    if (frame && !CopyInGuest(localFrame, frame)) throw std::runtime_error("Videodec2: invalid argument pointer");
    const auto found = FindDecoder(handle);
    if (!found) throw std::runtime_error("Videodec2: invalid decoder handle");
    auto& decoder = *found;
    std::lock_guard guard(decoder.mutex);
    if (!decoder.flushing && decoder.ready.empty() && !decoder.inputs.empty()) {
        Send(decoder, nullptr);
        decoder.flushing = true;
    }
    EmitDecoded(handle, decoder, frame, frame ? &localFrame : nullptr, output, localOutput);
    return 0;
}

int APS5_VABI sceVideodec2Reset_nid_postfix(std::uint64_t handle) {
    const auto found = FindDecoder(handle);
    if (!found) throw std::runtime_error("Videodec2: invalid decoder handle");
    auto& decoder = *found;
    std::lock_guard guard(decoder.mutex);
    decoder.pictures.clear();
    decoder.vp9References = {};
    decoder.vp9Colors = {};
    {
        std::lock_guard ownersGuard(lock);
        std::erase_if(pictureOwners, [handle](const auto& owner) { return owner.second == handle; });
    }
    avcodec_flush_buffers(decoder.context);
    decoder.hevc.afterEnd = true;
    decoder.ready.clear();
    decoder.inputs.clear();
    decoder.flushing = false;
    return 0;
}

static std::uint64_t PictureInfoSize(const void* info, const char* function) {
    std::uint64_t size = 0;
    if (!CopyInGuestBytes(&size, info, sizeof(size))) GuestFault_nid_no_patch(function);
    return size;
}

static bool PictureInfoSizeSupported(std::uint64_t size) {
    switch (size) {
    case 0x58:
    case 0x68:
    case 0x78:
    case 0x88:
    case 0xa8:
    case 0xb8: return true;
    default: return false;
    }
}

static void ClearPictureValidity(void* info, const char* function) {
    const std::uint32_t cleared = 0;
    if (!CopyOutGuestBytes(static_cast<std::uint8_t*>(info) + 8, &cleared, sizeof(cleared))) GuestFault_nid_no_patch(function);
}

static void RequirePictureValidityWritable(void* info, const char* function) {
    auto* validity = static_cast<std::uint8_t*>(info) + 8;
    std::uint32_t value = 0;
    if (!CopyInGuestBytes(&value, validity, sizeof(value)) || !CopyOutGuestBytes(validity, &value, sizeof(value))) GuestFault_nid_no_patch(function);
}

static void WritePictureInfoRecord(void* destination, void* record, std::size_t bytes, const char* function) {
    auto* raw = static_cast<std::uint8_t*>(record);
    std::uint32_t validity = 0;
    std::memcpy(&validity, raw + 8, sizeof(validity));
    const std::uint32_t cleared = 0;
    std::memcpy(raw + 8, &cleared, sizeof(cleared));
    if (!CopyOutGuestBytes(destination, record, bytes)) GuestFault_nid_no_patch(function);
    if (validity != 0 && !CopyOutGuestBytes(static_cast<std::uint8_t*>(destination) + 8, &validity, sizeof(validity))) {
        GuestFault_nid_no_patch(function);
    }
}

static int PictureArguments(const OutputInfo* output, void* first, void* second, OutputInfo& localOutput, const char* function) {
    if (!first) return Videodec2ErrorArgumentPointer;
    if (second) RequirePictureValidityWritable(second, function);
    ClearPictureValidity(first, function);
    if (second) ClearPictureValidity(second, function);
    if (!output) return Videodec2ErrorArgumentPointer;
    std::uint64_t thisSize = 0;
    if (!CopyInGuestBytes(&thisSize, output, sizeof(thisSize))) GuestFault_nid_no_patch(function);
    if (thisSize != 0x30 && thisSize != 0x38) return Videodec2ErrorStructureSize;
    localOutput = {};
    localOutput.thisSize = thisSize;
    if (!CopyInGuestBytes(&localOutput.frameBuffer, reinterpret_cast<const std::uint8_t*>(output) + offsetof(OutputInfo, frameBuffer), sizeof(localOutput.frameBuffer))) {
        GuestFault_nid_no_patch(function);
    }
    if ((reinterpret_cast<std::uintptr_t>(localOutput.frameBuffer) & 0xffu) != 0) return Videodec2ErrorFrameBufferAlignment;
    if (!localOutput.frameBuffer) return Videodec2ErrorFrameBufferPointer;
    if (!CopyInGuestBytes(&localOutput.pictureCount, reinterpret_cast<const std::uint8_t*>(output) + offsetof(OutputInfo, pictureCount), sizeof(localOutput.pictureCount))) {
        GuestFault_nid_no_patch(function);
    }
    if (localOutput.pictureCount != 1 && localOutput.pictureCount != 2) return Videodec2ErrorPictureCount;
    if (!CopyInGuestBytes(&localOutput.frameBufferSize, reinterpret_cast<const std::uint8_t*>(output) + offsetof(OutputInfo, frameBufferSize), sizeof(localOutput.frameBufferSize))) {
        GuestFault_nid_no_patch(function);
    }
    if (localOutput.frameBufferSize <= std::uint64_t{localOutput.pictureCount} * 0x400u) return Videodec2ErrorFrameBufferSize;
    if (!PictureInfoSizeSupported(PictureInfoSize(first, function)) || (localOutput.pictureCount == 2 && second && !PictureInfoSizeSupported(PictureInfoSize(second, function)))) return Videodec2ErrorStructureSize;
    return 0;
}

constexpr std::uint64_t AvcShortPictureInfoSize = 0x68;
static_assert(AvcShortPictureInfoSize == offsetof(Videodec2Avc::PictureInfo, pictureParameterSetPresentFlag));

static int GetPictureInfo(const OutputInfo* output, void* first, void* second, const char* function) {
    OutputInfo localOutput{};
    const int result = PictureArguments(output, first, second, localOutput, function);
    if (result != 0) return result;
    if (localOutput.pictureCount != 1) throw UnsupportedPictureInfo{"a query for two pictures"};
    const auto owner = [frameBuffer = localOutput.frameBuffer]() -> std::uint64_t {
        std::lock_guard guard(lock);
        const auto found = pictureOwners.find(frameBuffer);
        return found != pictureOwners.end() ? found->second : 0;
    };
    for (auto handle = owner(); handle != 0; handle = owner()) {
        const auto decoder = FindDecoder(handle);
        if (!decoder) continue;
        std::lock_guard guard(decoder->mutex);
        if (owner() != handle) continue;
        const auto found = decoder->pictures.find(localOutput.frameBuffer);
        if (found == decoder->pictures.end()) throw UnsupportedPictureInfo{"a frame buffer its decoder holds no picture for"};
        const auto size = PictureInfoSize(first, function);
        if (decoder->codec == CodecVp9 && size == sizeof(Vp9PictureInfo)) {
            auto info = found->second.vp9;
            info.thisSize = size;
            WritePictureInfoRecord(first, &info, sizeof(info), function);
            return 0;
        }
        if (decoder->codec == CodecHevc && size == sizeof(Videodec2Hevc::PictureInfo)) {
            if (!found->second.hevc.unsupported.empty()) throw UnsupportedPictureInfo{found->second.hevc.unsupported};
            auto info = found->second.hevc.info;
            info.thisSize = size;
            WritePictureInfoRecord(first, &info, sizeof(info), function);
            return 0;
        }
        if (decoder->codec == CodecAvc && (size == sizeof(Videodec2Avc::PictureInfo) || size == AvcShortPictureInfoSize)) {
            if (!found->second.avc.unsupported.empty()) throw UnsupportedPictureInfo{found->second.avc.unsupported};
            auto info = found->second.avc.info;
            info.thisSize = size;
            WritePictureInfoRecord(first, &info, static_cast<std::size_t>(size), function);
            return 0;
        }
        throw UnsupportedPictureInfo{"a picture info size this decoder's codec doesn't use"};
    }
    throw UnsupportedPictureInfo{"a frame buffer no decoder owns"};
}

int APS5_VABI sceVideodec2GetPictureInfo_nid_postfix(const OutputInfo* output, AvcPictureInfo* first, void* second) {
    try { return GetPictureInfo(output, first, second, __func__); }
    catch (const UnsupportedPictureInfo& error) { NotImplemented_nid_no_patch((std::string(__func__) + " (" + error.reason + ")").c_str()); }
}

int APS5_VABI sceVideodec2GetAvcPictureInfo_nid_postfix(const OutputInfo* output, AvcPictureInfo* first, AvcPictureInfo* second) {
    try { return GetPictureInfo(output, first, second, __func__); }
    catch (const UnsupportedPictureInfo& error) { NotImplemented_nid_no_patch((std::string(__func__) + " (" + error.reason + ")").c_str()); }
}

int APS5_VABI sceVideodec2GetHevcPictureInfo_nid_postfix(const OutputInfo* output, Videodec2Hevc::PictureInfo* info) {
    try { return GetPictureInfo(output, info, nullptr, __func__); }
    catch (const UnsupportedPictureInfo& error) { NotImplemented_nid_no_patch((std::string(__func__) + " (" + error.reason + ")").c_str()); }
}

int APS5_VABI sceVideodec2GetVp9PictureInfo_nid_postfix(const OutputInfo* output, Vp9PictureInfo* info) {
    try { return GetPictureInfo(output, info, nullptr, __func__); }
    catch (const UnsupportedPictureInfo& error) { NotImplemented_nid_no_patch((std::string(__func__) + " (" + error.reason + ")").c_str()); }
}

bool Videodec2CopyParsedPictureInfo_nid_no_patch(std::uint64_t handle, const void* frameBuffer, void* info, std::size_t size) {
    const auto decoder = FindDecoder(handle);
    if (!decoder) throw std::runtime_error("Videodec2: invalid decoder handle");
    std::lock_guard guard(decoder->mutex);
    const auto picture = decoder->pictures.find(frameBuffer);
    if (picture == decoder->pictures.end()) throw std::runtime_error("Videodec2: unknown frame buffer");
    const auto copy = [&](const auto& metadata) {
        if (size != sizeof(metadata.info)) throw std::runtime_error("Videodec2: invalid picture info size");
        if (!metadata.unsupported.empty() || !metadata.info.isValid) return false;
        if (!CopyOutGuest(static_cast<decltype(metadata.info)*>(info), metadata.info)) throw std::runtime_error("Videodec2: invalid argument pointer");
        return true;
    };
    if (decoder->codec == CodecAvc) return copy(picture->second.avc);
    if (decoder->codec == CodecHevc) return copy(picture->second.hevc);
    throw std::runtime_error("Videodec2: expected an AVC or HEVC picture");
}

bool Videodec2DecoderExists_nid_no_patch(std::uint64_t handle) {
    return FindDecoder(handle) != nullptr;
}

void Videodec2PictureHeader_nid_no_patch(std::uint64_t handle, const void* frameBuffer, PictureHeader* header) {
    if (!header) throw std::runtime_error("Videodec2: invalid argument pointer");
    const auto found = FindDecoder(handle);
    if (!found) throw std::runtime_error("Videodec2: invalid decoder handle");
    auto& decoder = *found;
    std::lock_guard guard(decoder.mutex);
    const auto picture = decoder.pictures.find(frameBuffer);
    if (picture == decoder.pictures.end()) throw std::runtime_error("Videodec2: unknown frame buffer");
    const auto& stored = picture->second;
    const PictureHeader localHeader{stored.pts, stored.dts, stored.attached, stored.idr, stored.hevcIdr, decoder.profile, decoder.level, stored.crop, stored.bitDepthMinus8, stored.avcIdr};
    if (!CopyOutGuest(header, localHeader)) throw std::runtime_error("Videodec2: invalid argument pointer");
}

void Videodec2Vp9PictureInfo_nid_no_patch(std::uint64_t handle, const void* frameBuffer, Vp9PictureInfo* info) {
    if (!info) throw std::runtime_error("Videodec2: invalid argument pointer");
    const auto found = FindDecoder(handle);
    if (!found) throw std::runtime_error("Videodec2: invalid decoder handle");
    auto& decoder = *found;
    std::lock_guard guard(decoder.mutex);
    if (decoder.codec != CodecVp9) throw std::runtime_error("Videodec2: VP9 picture info requested for another codec");
    const auto picture = decoder.pictures.find(frameBuffer);
    if (picture == decoder.pictures.end()) throw std::runtime_error("Videodec2: unknown frame buffer");
    auto snapshot = picture->second.vp9;
    snapshot.thisSize = sizeof(*info);
    if (!CopyOutGuest(info, snapshot)) throw std::runtime_error("Videodec2: invalid argument pointer");
}

}
