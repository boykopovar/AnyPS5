#include "prx/libSceJpegDec/include/Api.hpp"
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
#include "Decoder/Jpeg.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

static_assert(sizeof(JpegDecCreateParam) == 0xC);
static_assert(sizeof(JpegDecParseParam) == 0x10);
static_assert(sizeof(JpegDecDecodeParam) == 0x30);
static_assert(sizeof(JpegDecImageInfo) == 0x24);
static_assert(sizeof(JpegDecInputChunk) == 0x10);
static_assert(sizeof(JpegDecInputControlParam) == 0x38 && offsetof(JpegDecInputControlParam, operation) == 0x28 && offsetof(JpegDecInputControlParam, reserved) == 0x34);

namespace {

constexpr std::int32_t SCE_JPEG_DEC_ERROR_INVALID_ADDR = static_cast<std::int32_t>(0x80650001);
constexpr std::int32_t SCE_JPEG_DEC_ERROR_INVALID_SIZE = static_cast<std::int32_t>(0x80650002);
constexpr std::int32_t SCE_JPEG_DEC_ERROR_INVALID_PARAM = static_cast<std::int32_t>(0x80650003);
constexpr std::int32_t SCE_JPEG_DEC_ERROR_COEFFICIENT_MEMORY = static_cast<std::int32_t>(0x80650005);
constexpr std::int32_t SCE_JPEG_DEC_ERROR_INVALID_HANDLE = static_cast<std::int32_t>(0x80650004);
constexpr std::int32_t SCE_JPEG_DEC_ERROR_IMAGE_TOO_WIDE = static_cast<std::int32_t>(0x80650006);
constexpr std::int32_t SCE_JPEG_DEC_ERROR_INVALID_DATA = static_cast<std::int32_t>(0x80650010);
constexpr std::int32_t SCE_JPEG_DEC_ERROR_DECODE_ERROR = static_cast<std::int32_t>(0x80650012);

constexpr std::uint32_t ATTRIBUTE_CSC_ORDINARY = 1;
constexpr std::uint32_t ATTRIBUTE_CSC_FULL = 2;
constexpr std::uint32_t MEMORY_OVERHEAD = 29536;
constexpr std::uintptr_t HANDLE_ALIGNMENT = 32;

constexpr std::uint16_t DECODE_MODE_NORMAL = 0;
constexpr std::uint16_t DOWN_SCALE_NONE = 1;
constexpr std::uint16_t DOWN_SCALE_HALF = 2;
constexpr std::uint16_t DOWN_SCALE_QUARTER = 4;
constexpr std::uint16_t DOWN_SCALE_EIGHTH = 8;

constexpr std::uint16_t PIXEL_FORMAT_R8G8B8A8 = 0;
constexpr std::uint16_t PIXEL_FORMAT_B8G8R8A8 = 1;
constexpr std::uint16_t PIXEL_FORMAT_Y8U8Y8V8 = 10;
constexpr std::uint16_t PIXEL_FORMAT_Y8 = 11;

constexpr std::uint16_t COLOR_SPACE_UNKNOWN = 0;
constexpr std::uint16_t COLOR_SPACE_YCBCR = 1;
constexpr std::uint16_t COLOR_SPACE_GRAY = 2;

constexpr std::uint32_t BYTES_PER_PIXEL = 4;
constexpr std::uint32_t MAX_PACKED_DIMENSION = 32767;
constexpr std::uint32_t INPUT_BLOCK_SIZE = 0x800;
constexpr std::uint32_t INPUT_REFILL_REMAINING = 0x3F0;

constexpr std::uint16_t OPERATION_PARSE = 0x10;
constexpr std::uint16_t OPERATION_DECODE = 0x20;

struct Context {
    Context* self;
    std::uint32_t attribute;
    std::uint32_t maxImageWidth;
    std::uint32_t rowBufferCapacity;
};

static_assert(sizeof(Context) + HANDLE_ALIGNMENT - 1 <= MEMORY_OVERHEAD);

std::int32_t validateCreateParam(const JpegDecCreateParam* param, JpegDecCreateParam* outParam = nullptr) {
    if (!param) return SCE_JPEG_DEC_ERROR_INVALID_ADDR;
    JpegDecCreateParam local{};
    if (!GuestCopyIn_nid_no_patch(&local, param, sizeof(local))) return SCE_JPEG_DEC_ERROR_INVALID_ADDR;
    if (local.this_size != sizeof(JpegDecCreateParam)) return SCE_JPEG_DEC_ERROR_INVALID_SIZE;
    if (local.attribute != ATTRIBUTE_CSC_ORDINARY && local.attribute != ATTRIBUTE_CSC_FULL) return SCE_JPEG_DEC_ERROR_INVALID_PARAM;
    if (local.max_image_width == 0 || local.max_image_width > 65535) return SCE_JPEG_DEC_ERROR_INVALID_PARAM;
    if (outParam) *outParam = local;
    return 0;
}

std::uint32_t workMemorySize(const JpegDecCreateParam& param) {
    const std::uint32_t alignedWidth = (param.max_image_width + 31) & ~std::uint32_t{31};
    return MEMORY_OVERHEAD + (alignedWidth + 16) * (param.attribute == ATTRIBUTE_CSC_ORDINARY ? 54 : 166);
}

bool validDecodeOptions(std::uint16_t decodeMode, std::uint16_t downScale) {
    return decodeMode <= 1 && (downScale == DOWN_SCALE_NONE || downScale == DOWN_SCALE_HALF || downScale == DOWN_SCALE_QUARTER || downScale == DOWN_SCALE_EIGHTH);
}

void requireDecodeMode(const char* function, std::uint16_t decodeMode) {
    if (decodeMode != DECODE_MODE_NORMAL) throw std::runtime_error(std::string(function) + ": decode mode " + std::to_string(decodeMode) + " is not implemented");
}

Context* toContext(void* handle, Context* copied = nullptr) {
    const auto address = reinterpret_cast<std::uintptr_t>(handle);
    if (address == 0 || address % HANDLE_ALIGNMENT != 0) return nullptr;
    auto* context = reinterpret_cast<Context*>(handle);
    Context selfCheck{};
    if (!GuestCopyIn_nid_no_patch(&selfCheck, context, sizeof(selfCheck))) return nullptr;
    if (selfCheck.self != context) return nullptr;
    if (copied) *copied = selfCheck;
    return context;
}

bool fillImageInfo(const Decoder::Jpeg::Header& header, std::uint32_t downScale, JpegDecImageInfo* info) {
    *info = {};
    info->image_width = header.width;
    info->image_height = header.height;
    info->color_space = COLOR_SPACE_UNKNOWN;
    if (header.channels == 1) info->color_space = COLOR_SPACE_GRAY;
    if (header.channels == 3 && (header.app0BeforeFrame || (header.componentIds[0] == 1 && header.componentIds[1] == 2 && header.componentIds[2] == 3))) info->color_space = COLOR_SPACE_YCBCR;
    info->component_number = static_cast<std::uint16_t>(header.channels);
    std::uint32_t maxHorizontal = 1;
    std::uint32_t maxVertical = 1;
    std::uint32_t blocksPerMcu = 0;
    for (std::uint32_t i = 0; i < header.channels; ++i) {
        info->component_id[i] = header.componentIds[i];
        info->sampling_factor[i] = header.samplingFactors[i];
        const std::uint32_t horizontal = header.channels == 1 ? 1 : header.samplingFactors[i] >> 4;
        const std::uint32_t vertical = header.channels == 1 ? 1 : header.samplingFactors[i] & 15;
        if (horizontal > maxHorizontal) maxHorizontal = horizontal;
        if (vertical > maxVertical) maxVertical = vertical;
        blocksPerMcu += horizontal * vertical;
    }
    if (info->color_space == COLOR_SPACE_GRAY) info->suitable_csc_attribute = ATTRIBUTE_CSC_ORDINARY;
    if (info->color_space == COLOR_SPACE_YCBCR) info->suitable_csc_attribute = (12 / maxHorizontal) * blocksPerMcu < 37 ? ATTRIBUTE_CSC_ORDINARY : ATTRIBUTE_CSC_FULL;
    if (header.progressive) {
        const std::uint32_t mcuColumns = (header.width + 8 * maxHorizontal - 1) / (8 * maxHorizontal);
        const std::uint32_t mcuRows = (header.height + 8 * maxVertical - 1) / (8 * maxVertical);
        const std::uint64_t coefficientSize = std::uint64_t{mcuColumns} * mcuRows * blocksPerMcu * 128 + 64;
        if (coefficientSize > UINT32_MAX) return false;
        info->coefficient_mem_size = static_cast<std::uint32_t>(coefficientSize);
    }
    info->output_image_width = Decoder::Jpeg::ScaledDimension(header.width, downScale);
    info->output_image_height = Decoder::Jpeg::ScaledDimension(header.height, downScale);
    return true;
}

std::uint32_t rowBufferSize(const Decoder::Jpeg::Header& header, std::uint32_t downScale) {
    std::uint32_t maxHorizontal = 1;
    if (header.channels != 1) {
        for (std::uint32_t i = 0; i < header.channels; ++i) {
            const std::uint32_t horizontal = header.samplingFactors[i] >> 4;
            if (horizontal > maxHorizontal) maxHorizontal = horizontal;
        }
    }
    const std::uint32_t mcuColumns = (header.width + 8 * maxHorizontal - 1) / (8 * maxHorizontal);
    const std::uint32_t blockSize = 8 / downScale;
    std::uint32_t size = 0;
    for (std::uint32_t i = 0; i < header.channels; ++i) {
        const std::uint32_t horizontal = header.channels == 1 ? 1 : header.samplingFactors[i] >> 4;
        const std::uint32_t vertical = header.channels == 1 ? 1 : header.samplingFactors[i] & 15;
        const std::uint32_t stride = (mcuColumns * blockSize * horizontal + 7) & ~std::uint32_t{7};
        size += stride * vertical * blockSize;
    }
    return (size + 31) & ~std::uint32_t{31};
}

struct DecodeTarget {
    void* image;
    std::uint32_t imageSize;
    const void* coefficient;
    std::uint32_t coefficientSize;
    std::uint32_t downScale;
    std::uint16_t pixelFormat;
    std::uint16_t alpha;
    std::uint32_t pitch;
};

std::uint64_t imageRowSize(std::uint16_t pixelFormat, std::uint32_t outputWidth) {
    if (pixelFormat == PIXEL_FORMAT_Y8) return outputWidth;
    if (pixelFormat == PIXEL_FORMAT_Y8U8Y8V8) return (static_cast<std::uint64_t>(outputWidth) + 1) / 2 * 4;
    return static_cast<std::uint64_t>(outputWidth) * BYTES_PER_PIXEL;
}

std::uint64_t imagePitch(const DecodeTarget& target, std::uint32_t outputWidth) {
    return target.pitch == 0 ? imageRowSize(target.pixelFormat, outputWidth) : target.pitch;
}

bool copyOutRows(std::uint8_t* output, const std::uint8_t* src, std::size_t rowSize, std::uint64_t pitch, std::uint32_t height) {
    for (std::uint32_t y = 0; y < height; ++y) {
        if (!GuestCopyOut_nid_no_patch(output + y * pitch, src + y * rowSize, rowSize)) return false;
    }
    return true;
}

void packY8U8Y8V8Row(std::uint32_t outputWidth, bool gray, std::uint32_t horizontal, const std::uint8_t* luma,
                     const std::uint8_t* blue, const std::uint8_t* red, std::uint8_t* outRow) {
    const std::uint32_t fullPairs = outputWidth / 2;
    const bool hasTail = (outputWidth & 1) != 0;
    if (gray) {
        for (std::uint32_t pair = 0; pair < fullPairs; ++pair) {
            std::uint8_t* packed = outRow + static_cast<std::size_t>(pair) * 4;
            packed[0] = luma[pair * 2];
            packed[1] = 0x80;
            packed[2] = luma[pair * 2 + 1];
            packed[3] = 0x80;
        }
        if (hasTail) {
            std::uint8_t* packed = outRow + static_cast<std::size_t>(fullPairs) * 4;
            const std::uint8_t lum = luma[fullPairs * 2];
            packed[0] = lum;
            packed[1] = 0x80;
            packed[2] = lum;
            packed[3] = 0x80;
        }
        return;
    }
    if (horizontal == 1) {
        for (std::uint32_t pair = 0; pair < fullPairs; ++pair) {
            const std::uint32_t left = pair * 2;
            const std::uint32_t bias = pair & 1;
            std::uint8_t* packed = outRow + static_cast<std::size_t>(pair) * 4;
            packed[0] = luma[left];
            packed[1] = static_cast<std::uint8_t>((blue[left] + blue[left + 1] + bias) >> 1);
            packed[2] = luma[left + 1];
            packed[3] = static_cast<std::uint8_t>((red[left] + red[left + 1] + bias) >> 1);
        }
    } else if (horizontal == 2) {
        for (std::uint32_t pair = 0; pair < fullPairs; ++pair) {
            std::uint8_t* packed = outRow + static_cast<std::size_t>(pair) * 4;
            packed[0] = luma[pair * 2];
            packed[1] = blue[pair];
            packed[2] = luma[pair * 2 + 1];
            packed[3] = red[pair];
        }
    } else {
        for (std::uint32_t pair = 0; pair < fullPairs; ++pair) {
            const std::uint32_t left = pair * 2;
            std::uint8_t* packed = outRow + static_cast<std::size_t>(pair) * 4;
            packed[0] = luma[left];
            packed[1] = blue[left / horizontal];
            packed[2] = luma[left + 1];
            packed[3] = red[left / horizontal];
        }
    }
    if (hasTail) {
        const std::uint32_t left = fullPairs * 2;
        std::uint8_t* packed = outRow + static_cast<std::size_t>(fullPairs) * 4;
        packed[0] = luma[left];
        packed[1] = blue[left / horizontal];
        packed[2] = luma[left];
        packed[3] = red[left / horizontal];
    }
}

std::int32_t checkTarget(const Context& context, const Decoder::Jpeg::Header& header, const DecodeTarget& target) {
    const std::uint32_t downScale = target.downScale;
    JpegDecImageInfo parsedInfo{};
    if (!fillImageInfo(header, downScale, &parsedInfo)) return SCE_JPEG_DEC_ERROR_COEFFICIENT_MEMORY;
    if (parsedInfo.coefficient_mem_size != 0 && (!target.coefficient || target.coefficientSize < parsedInfo.coefficient_mem_size)) return SCE_JPEG_DEC_ERROR_COEFFICIENT_MEMORY;
    if (parsedInfo.color_space == COLOR_SPACE_UNKNOWN) return static_cast<std::int32_t>(0x80650011);
    const std::uint32_t outputWidth = Decoder::Jpeg::ScaledDimension(header.width, downScale);
    const std::uint32_t outputHeight = Decoder::Jpeg::ScaledDimension(header.height, downScale);

    const std::uint64_t rowSize = imageRowSize(target.pixelFormat, outputWidth);
    const std::uint64_t pitch = imagePitch(target, outputWidth);
    if (target.pitch != 0) {
        if (pitch < rowSize || (target.pixelFormat != PIXEL_FORMAT_Y8 && pitch % 4 != 0) || pitch * outputHeight >= 0x80000000 || pitch * outputHeight > target.imageSize) return SCE_JPEG_DEC_ERROR_INVALID_PARAM;
    } else if (pitch * outputHeight > target.imageSize) {
        return SCE_JPEG_DEC_ERROR_INVALID_SIZE;
    }
    if (((outputWidth + 31) & ~std::uint32_t{31}) > context.maxImageWidth || rowBufferSize(header, downScale) > context.rowBufferCapacity) return SCE_JPEG_DEC_ERROR_IMAGE_TOO_WIDE;
    return 0;
}

std::int32_t reportImage(const Decoder::Jpeg::Header& header, std::uint32_t downScale, std::uint32_t outputWidth, std::uint32_t outputHeight, JpegDecImageInfo* imageInfo) {
    if (imageInfo) {
        JpegDecImageInfo localInfo{};
        fillImageInfo(header, downScale, &localInfo);
        if (!GuestCopyOut_nid_no_patch(imageInfo, &localInfo, sizeof(localInfo))) return SCE_JPEG_DEC_ERROR_INVALID_ADDR;
    }
    if (outputWidth > MAX_PACKED_DIMENSION || outputHeight > MAX_PACKED_DIMENSION) return 0;
    return static_cast<std::int32_t>(outputWidth << 16 | outputHeight);
}

std::uint32_t chromaRatio(std::uint32_t lumaSize, std::uint32_t chromaSize) {
    if (chromaSize == 0 || lumaSize % chromaSize != 0) throw std::runtime_error("sceJpegDecDecode: the decoder returned chroma planes of an unexpected size");
    const std::uint32_t ratio = lumaSize / chromaSize;
    if (ratio != 1 && ratio != 2 && ratio != 4) throw std::runtime_error("sceJpegDecDecode: the decoder returned chroma planes of an unexpected size");
    return ratio;
}

std::int32_t writeY8U8Y8V8(const Decoder::Jpeg::Header& header, std::span<const std::uint8_t> jpeg, const DecodeTarget& target, JpegDecImageInfo* imageInfo) {
    const std::uint32_t downScale = target.downScale;
    const std::uint32_t outputWidth = Decoder::Jpeg::ScaledDimension(header.width, downScale);
    const std::uint32_t outputHeight = Decoder::Jpeg::ScaledDimension(header.height, downScale);
    const std::uint64_t pitch = imagePitch(target, outputWidth);

    const std::optional<Decoder::Jpeg::PlanarImage> image = Decoder::Jpeg::DecodePlanarYuv(jpeg, downScale);
    if (!image || image->width != outputWidth || image->height != outputHeight) return SCE_JPEG_DEC_ERROR_DECODE_ERROR;

    const bool gray = image->components == 1;
    const std::uint32_t lumaStride = image->planeWidths[0];
    const std::uint32_t horizontal = gray ? 1 : chromaRatio(image->planeWidths[0], image->planeWidths[1]);
    const std::uint32_t vertical = gray ? 1 : chromaRatio(image->planeHeights[0], image->planeHeights[1]);
    const std::uint32_t chromaStride = gray ? 0 : image->planeWidths[1];
    const std::uint32_t pairs = (outputWidth + 1) / 2;
    const std::size_t rowBytes = static_cast<std::size_t>(pairs) * 4;
    auto* output = static_cast<std::uint8_t*>(target.image);
    const auto row = std::make_unique_for_overwrite<std::uint8_t[]>(rowBytes);
    for (std::uint32_t y = 0; y < outputHeight; ++y) {
        const std::uint8_t* luma = image->planes[0].data() + static_cast<std::size_t>(y) * lumaStride;
        const std::uint8_t* blue = gray ? nullptr : image->planes[1].data() + static_cast<std::size_t>(y / vertical) * chromaStride;
        const std::uint8_t* red = gray ? nullptr : image->planes[2].data() + static_cast<std::size_t>(y / vertical) * chromaStride;
        packY8U8Y8V8Row(outputWidth, gray, horizontal, luma, blue, red, row.get());
        if (!GuestCopyOut_nid_no_patch(output + y * pitch, row.get(), rowBytes)) return SCE_JPEG_DEC_ERROR_INVALID_ADDR;
    }
    return reportImage(header, downScale, outputWidth, outputHeight, imageInfo);
}

std::int32_t writeImage(const Decoder::Jpeg::Header& header, std::span<const std::uint8_t> jpeg, const DecodeTarget& target, JpegDecImageInfo* imageInfo) {
    if (target.pixelFormat == PIXEL_FORMAT_Y8U8Y8V8) return writeY8U8Y8V8(header, jpeg, target, imageInfo);
    const std::uint32_t downScale = target.downScale;
    const std::uint32_t outputWidth = Decoder::Jpeg::ScaledDimension(header.width, downScale);
    const std::uint32_t outputHeight = Decoder::Jpeg::ScaledDimension(header.height, downScale);
    const std::uint64_t pitch = imagePitch(target, outputWidth);
    const std::size_t rowSize = static_cast<std::size_t>(imageRowSize(target.pixelFormat, outputWidth));
    const std::size_t pixelCount = static_cast<std::size_t>(outputWidth) * outputHeight;
    auto* output = static_cast<std::uint8_t*>(target.image);

    std::uint32_t decodedWidth = 0;
    std::uint32_t decodedHeight = 0;
    std::uint32_t sourceChannels = 0;

    if (target.pixelFormat == PIXEL_FORMAT_Y8) {
        const auto y8 = std::make_unique_for_overwrite<std::uint8_t[]>(pixelCount);
        if (downScale == DOWN_SCALE_NONE || header.channels == 1) {
            if (!Decoder::Jpeg::DecodeInto(jpeg, downScale, Decoder::Jpeg::PixelFormat::Gray, {y8.get(), pixelCount}, 0,
                                           decodedWidth, decodedHeight, sourceChannels) ||
                decodedWidth != outputWidth || decodedHeight != outputHeight) {
                return SCE_JPEG_DEC_ERROR_DECODE_ERROR;
            }
        } else {
            const auto rgb = std::make_unique_for_overwrite<std::uint8_t[]>(pixelCount * 3);
            if (!Decoder::Jpeg::DecodeInto(jpeg, downScale, Decoder::Jpeg::PixelFormat::Rgb, {rgb.get(), pixelCount * 3}, 0,
                                           decodedWidth, decodedHeight, sourceChannels) ||
                decodedWidth != outputWidth || decodedHeight != outputHeight) {
                return SCE_JPEG_DEC_ERROR_DECODE_ERROR;
            }
            const std::uint8_t* in = rgb.get();
            for (std::size_t i = 0; i < pixelCount; ++i, in += 3) {
                y8[i] = static_cast<std::uint8_t>((77u * in[0] + 150u * in[1] + 29u * in[2] + 128u) >> 8);
            }
        }
        if (!copyOutRows(output, y8.get(), rowSize, pitch, outputHeight)) return SCE_JPEG_DEC_ERROR_INVALID_ADDR;
        return reportImage(header, downScale, outputWidth, outputHeight, imageInfo);
    }

    const std::size_t totalBytes = rowSize * outputHeight;
    const auto pixels = std::make_unique_for_overwrite<std::uint8_t[]>(totalBytes);
    const Decoder::Jpeg::PixelFormat format = target.pixelFormat == PIXEL_FORMAT_B8G8R8A8 ? Decoder::Jpeg::PixelFormat::Bgra : Decoder::Jpeg::PixelFormat::Rgba;
    if (!Decoder::Jpeg::DecodeInto(jpeg, downScale, format, {pixels.get(), totalBytes}, 0,
                                   decodedWidth, decodedHeight, sourceChannels) ||
        decodedWidth != outputWidth || decodedHeight != outputHeight) {
        return SCE_JPEG_DEC_ERROR_DECODE_ERROR;
    }
    const auto alpha = static_cast<std::uint8_t>(target.alpha);
    if (alpha != 0xFF) {
        for (std::size_t i = 3; i < totalBytes; i += 4) pixels[i] = alpha;
    }
    if (!copyOutRows(output, pixels.get(), rowSize, pitch, outputHeight)) return SCE_JPEG_DEC_ERROR_INVALID_ADDR;
    return reportImage(header, downScale, outputWidth, outputHeight, imageInfo);
}

enum class FirstScan { Absent, Pending, Rejected, Complete };

struct InputStream {
    JpegDecInputCallback input = nullptr;
    void* argument = nullptr;
    const std::uint8_t* chunk = nullptr;
    std::uint32_t chunkSize = 0;
    std::int32_t status = 0;
    std::vector<std::uint8_t> data;
    std::optional<Decoder::Jpeg::Header> header;
    std::uint32_t downScale = 0;
    std::size_t scanOffset = 2;
    FirstScan firstScan = FirstScan::Absent;
    bool inScan = false;
    std::optional<std::size_t> end;
    std::atomic<bool> busy = false;
};

std::mutex streamMutex;
std::unordered_map<const Context*, std::shared_ptr<InputStream>> streams;

class StreamUse {
public:
    explicit StreamUse(std::shared_ptr<InputStream> stream) : stream(std::move(stream)) {
        if (this->stream->busy.exchange(true)) throw std::runtime_error("sceJpegDecDecodeWithInputControl: a call on a handle whose input stream another call is still reading is not implemented");
    }
    ~StreamUse() { stream->busy = false; }
    StreamUse(const StreamUse&) = delete;
    StreamUse& operator=(const StreamUse&) = delete;
    InputStream& operator*() const { return *stream; }

private:
    std::shared_ptr<InputStream> stream;
};

void forgetStream(const Context* context) {
    std::lock_guard lock(streamMutex);
    streams.erase(context);
}

enum class ReadUntil { Scan, End };

bool scanMarkers(InputStream& stream, ReadUntil until);
bool mayBecomeHeader(InputStream& stream);

void pull(InputStream& stream, std::uint32_t size, ReadUntil until) {
    while (size > 0 && stream.status == 0) {
        if (stream.chunkSize == 0) {
            JpegDecInputChunk chunk{};
            const std::int32_t result = stream.input(&chunk, stream.argument);
            if (result < 0 || !chunk.data || chunk.size == 0) {
                stream.status = result < 0 ? result : 1;
                return;
            }
            stream.chunk = static_cast<const std::uint8_t*>(chunk.data);
            stream.chunkSize = chunk.size;
        }
        const std::uint32_t count = std::min(size, stream.chunkSize);
        const std::size_t old = stream.data.size();
        stream.data.resize(old + count);
        if (!GuestCopyIn_nid_no_patch(stream.data.data() + old, stream.chunk, count)) {
            stream.data.resize(old);
            stream.status = SCE_JPEG_DEC_ERROR_INVALID_ADDR;
            return;
        }
        stream.chunk += count;
        stream.chunkSize -= count;
        size -= count;
        scanMarkers(stream, until);
        if (stream.end || (until == ReadUntil::Scan && stream.firstScan == FirstScan::Complete)) return;
    }
}

std::size_t unreadInput(const InputStream& stream) {
    return stream.data.size() > stream.scanOffset ? stream.data.size() - stream.scanOffset : 0;
}

bool inputComplete(const InputStream& stream, ReadUntil until) {
    return stream.end.has_value() || (until == ReadUntil::Scan && stream.firstScan == FirstScan::Complete);
}

void fillInput(InputStream& stream, ReadUntil until) {
    while (stream.status == 0 && !inputComplete(stream, until)) {
        scanMarkers(stream, until);
        if (inputComplete(stream, until) || stream.status != 0) return;
        if (until == ReadUntil::Scan && !mayBecomeHeader(stream)) return;
        const std::size_t remaining = unreadInput(stream);
        const std::size_t before = stream.data.size();
        if (remaining < INPUT_REFILL_REMAINING) {
            pull(stream, static_cast<std::uint32_t>(INPUT_BLOCK_SIZE - remaining), until);
        } else {
            pull(stream, 1, until);
        }
        if (stream.data.size() == before && stream.chunkSize == 0 && stream.status == 0) return;
    }
}

bool scanMarkers(InputStream& stream, ReadUntil until) {
    if (until == ReadUntil::Scan && stream.firstScan == FirstScan::Rejected) return true;
    const std::vector<std::uint8_t>& data = stream.data;
    std::size_t& at = stream.scanOffset;
    while (true) {
        if (stream.inScan) {
            const auto* base = data.data();
            while (at + 1 < data.size()) {
                const auto* found = static_cast<const std::uint8_t*>(std::memchr(base + at, 0xFF, data.size() - 1 - at));
                if (!found) {
                    at = data.size() - 1;
                    return false;
                }
                at = static_cast<std::size_t>(found - base);
                const std::uint8_t next = base[at + 1];
                if (next != 0x00 && next != 0xFF && (next < 0xD0 || next > 0xD7)) {
                    stream.inScan = false;
                    break;
                }
                at += next == 0xFF ? 1 : 2;
            }
            if (stream.inScan) {
                if (at >= data.size() && !data.empty()) at = data.size() - 1;
                return false;
            }
        }
        if (at + 1 >= data.size()) return false;
        if (data[at] != 0xFF) return true;
        const std::uint8_t marker = data[at + 1];
        if (marker == 0xFF) {
            ++at;
            continue;
        }
        if (marker == 0xD9) {
            stream.end = at + 2;
            return true;
        }
        if (marker == 0x01 || (marker >= 0xD0 && marker <= 0xD8)) {
            at += 2;
            continue;
        }
        const bool firstScan = marker == 0xDA && until == ReadUntil::Scan;
        if (firstScan) stream.firstScan = FirstScan::Pending;
        if (at + 3 >= data.size()) return false;
        const std::size_t length = (static_cast<std::size_t>(data[at + 2]) << 8) | data[at + 3];
        if (length < 2) {
            if (firstScan) stream.firstScan = FirstScan::Rejected;
            return true;
        }
        if (at + 2 + length > data.size()) return false;
        at += 2 + length;
        if (firstScan) {
            if (!Decoder::Jpeg::HasScanHeader(std::span(data).first(at))) {
                stream.firstScan = FirstScan::Rejected;
                return true;
            }
            stream.firstScan = FirstScan::Complete;
        }
        if (marker == 0xDA) {
            stream.inScan = true;
            if (until == ReadUntil::Scan) return true;
        }
    }
}

bool mayBecomeHeader(InputStream& stream) {
    if (stream.data.size() < 2) return true;
    if (stream.data[0] != 0xFF || stream.data[1] != 0xD8) return false;
    return !scanMarkers(stream, ReadUntil::Scan);
}

std::int32_t parseStream(const Context* context, const JpegDecInputControlParam* param, JpegDecImageInfo* imageInfo) {
    if (!imageInfo) return SCE_JPEG_DEC_ERROR_INVALID_ADDR;
    requireDecodeMode("sceJpegDecDecodeWithInputControl", param->operation & 1);
    if (!validDecodeOptions(0, param->down_scale)) throw std::runtime_error("sceJpegDecDecodeWithInputControl: the result for this down scale is not known");
    auto created = std::make_shared<InputStream>();
    const StreamUse use(created);
    {
        std::lock_guard lock(streamMutex);
        streams[context] = std::move(created);
    }
    InputStream& stream = *use;
    stream.input = param->input;
    stream.argument = param->input_argument;
    while (stream.firstScan != FirstScan::Complete && stream.status == 0 && mayBecomeHeader(stream)) fillInput(stream, ReadUntil::Scan);
    if (stream.status < 0) return stream.status;
    if (stream.firstScan == FirstScan::Pending || stream.firstScan == FirstScan::Rejected) return SCE_JPEG_DEC_ERROR_DECODE_ERROR;
    stream.header = Decoder::Jpeg::ParseHeader(stream.data);
    if (!stream.header) return SCE_JPEG_DEC_ERROR_DECODE_ERROR;
    stream.downScale = param->down_scale;
    JpegDecImageInfo localInfo{};
    if (!fillImageInfo(*stream.header, stream.downScale, &localInfo)) return SCE_JPEG_DEC_ERROR_COEFFICIENT_MEMORY;
    if (!GuestCopyOut_nid_no_patch(imageInfo, &localInfo, sizeof(localInfo))) return SCE_JPEG_DEC_ERROR_INVALID_ADDR;
    return 0;
}

std::int32_t decodeStream(const Context* context, const Context& localContext, const JpegDecInputControlParam* param) {
    if (!param->image_mem_addr) return SCE_JPEG_DEC_ERROR_INVALID_ADDR;
    const std::uint16_t format = param->pixel_format;
    if ((format == 0 || format == 1 || format == 9 || format == 10) && (reinterpret_cast<std::uintptr_t>(param->image_mem_addr) & 3) != 0) return SCE_JPEG_DEC_ERROR_INVALID_ADDR;
    if (param->image_mem_size == 0) return SCE_JPEG_DEC_ERROR_INVALID_SIZE;
    if (!validDecodeOptions(0, param->down_scale)) return SCE_JPEG_DEC_ERROR_INVALID_PARAM;
    if (format != 0 && format != 1 && format != 9 && format != 10 && format != 11) return SCE_JPEG_DEC_ERROR_INVALID_PARAM;
    if (param->alpha_value > 255) return SCE_JPEG_DEC_ERROR_INVALID_PARAM;
    requireDecodeMode("sceJpegDecDecodeWithInputControl", param->operation & 1);
    if (format != PIXEL_FORMAT_R8G8B8A8 && format != PIXEL_FORMAT_B8G8R8A8 && format != PIXEL_FORMAT_Y8U8Y8V8 && format != PIXEL_FORMAT_Y8) throw std::runtime_error("sceJpegDecDecodeWithInputControl: pixel format is not implemented");
    std::shared_ptr<InputStream> found;
    {
        std::lock_guard lock(streamMutex);
        const auto entry = streams.find(context);
        if (entry != streams.end()) found = entry->second;
    }
    if (!found) throw std::runtime_error("sceJpegDecDecodeWithInputControl: decoding without a parsed header is not implemented");
    const StreamUse use(std::move(found));
    InputStream& stream = *use;
    if (!stream.header) throw std::runtime_error("sceJpegDecDecodeWithInputControl: decoding without a parsed header is not implemented");
    if (param->down_scale != stream.downScale) throw std::runtime_error("sceJpegDecDecodeWithInputControl: decoding at another down scale than the parse is not implemented");
    stream.status = 0;
    stream.input = param->input;
    stream.argument = param->input_argument;
    const DecodeTarget target{param->image_mem_addr, param->image_mem_size, param->coefficient_mem_addr, param->coefficient_mem_size,
                              param->down_scale, format, param->alpha_value, param->image_pitch};
    const std::int32_t checked = checkTarget(localContext, *stream.header, target);
    if (checked != 0) return checked;
    while (!stream.end && !scanMarkers(stream, ReadUntil::End) && stream.status == 0) fillInput(stream, ReadUntil::End);
    if (stream.status < 0) return stream.status;
    const std::span<const std::uint8_t> jpeg(stream.data.data(), stream.end.value_or(stream.data.size()));
    return writeImage(*stream.header, jpeg, target, nullptr);
}

}  // namespace

extern "C" {

int32_t APS5_VABI sceJpegDecCreate(const JpegDecCreateParam* param, void* memoryAddress, uint32_t memorySize, void** handle) {
    JpegDecCreateParam localParam{};
    const std::int32_t result = validateCreateParam(param, &localParam);
    if (result != 0) return result;
    if (!memoryAddress) return SCE_JPEG_DEC_ERROR_INVALID_ADDR;
    if (memorySize < workMemorySize(localParam)) return SCE_JPEG_DEC_ERROR_INVALID_SIZE;
    if (!handle) return SCE_JPEG_DEC_ERROR_INVALID_ADDR;
    const auto address = reinterpret_cast<std::uintptr_t>(memoryAddress);
    if (address > UINTPTR_MAX - (HANDLE_ALIGNMENT - 1)) return SCE_JPEG_DEC_ERROR_INVALID_ADDR;
    const std::uintptr_t aligned = (address + HANDLE_ALIGNMENT - 1) & ~(HANDLE_ALIGNMENT - 1);
    auto* context = reinterpret_cast<Context*>(aligned);
    {
        const int savedErrno = errno;
        const GuestArena::HostWrite handleGuard(handle, sizeof(void*));
        const bool writable = handleGuard.Open() &&
            GuestWritable_nid_no_patch(handle, sizeof(void*)) &&
            GuestWritable_nid_no_patch(context, sizeof(Context));
        errno = savedErrno;
        if (!writable) return SCE_JPEG_DEC_ERROR_INVALID_ADDR;
    }
    Context prevContext{};
    const bool hadPrevContext = GuestCopyIn_nid_no_patch(&prevContext, context, sizeof(prevContext));
    Context localContext{};
    localContext.self = context;
    localContext.attribute = localParam.attribute;
    localContext.maxImageWidth = (localParam.max_image_width + 31) & ~std::uint32_t{31};
    localContext.rowBufferCapacity = (localContext.maxImageWidth + 16) * (localParam.attribute == ATTRIBUTE_CSC_ORDINARY ? 24 : 80);
    const auto rollbackContext = [context, hadPrevContext, &prevContext] {
        const Context& restore = hadPrevContext ? prevContext : Context{};
        if (GuestCopyOut_nid_no_patch(context, &restore, sizeof(restore)) && hadPrevContext) return;
        Context current{};
        if (hadPrevContext && GuestCopyIn_nid_no_patch(&current, context, sizeof(current)) &&
            std::memcmp(&current, &prevContext, sizeof(current)) == 0) {
            return;
        }
        forgetStream(context);
    };
    if (!GuestCopyOut_nid_no_patch(context, &localContext, sizeof(localContext))) {
        rollbackContext();
        return SCE_JPEG_DEC_ERROR_INVALID_ADDR;
    }
    if (!GuestCopyOut_nid_no_patch(handle, &context, sizeof(context))) {
        rollbackContext();
        return SCE_JPEG_DEC_ERROR_INVALID_ADDR;
    }
    forgetStream(context);
    return 0;
}

int32_t APS5_VABI sceJpegDecDecode(void* handle, const JpegDecDecodeParam* param, JpegDecImageInfo* imageInfo) {
    Context localContext{};
    if (!toContext(handle, &localContext)) return SCE_JPEG_DEC_ERROR_INVALID_HANDLE;
    if (!param) return SCE_JPEG_DEC_ERROR_INVALID_ADDR;
    JpegDecDecodeParam localParam{};
    if (!GuestCopyIn_nid_no_patch(&localParam, param, sizeof(localParam))) return SCE_JPEG_DEC_ERROR_INVALID_ADDR;
    if (!localParam.jpeg_mem_addr || !localParam.image_mem_addr) return SCE_JPEG_DEC_ERROR_INVALID_ADDR;
    if ((reinterpret_cast<std::uintptr_t>(localParam.image_mem_addr) & 3) != 0 && (localParam.pixel_format == 0 || localParam.pixel_format == 1 || localParam.pixel_format == 9 || localParam.pixel_format == 10)) return SCE_JPEG_DEC_ERROR_INVALID_ADDR;
    if (localParam.jpeg_mem_size == 0 || localParam.image_mem_size == 0) return SCE_JPEG_DEC_ERROR_INVALID_SIZE;
    if (!validDecodeOptions(localParam.decode_mode, localParam.down_scale)) return SCE_JPEG_DEC_ERROR_INVALID_PARAM;
    if (localParam.pixel_format != 0 && localParam.pixel_format != 1 && localParam.pixel_format != 9 && localParam.pixel_format != 10 && localParam.pixel_format != 11) return SCE_JPEG_DEC_ERROR_INVALID_PARAM;
    if (localParam.alpha_value > 255) return SCE_JPEG_DEC_ERROR_INVALID_PARAM;
    requireDecodeMode(__func__, localParam.decode_mode);
    if (localParam.pixel_format != PIXEL_FORMAT_R8G8B8A8 && localParam.pixel_format != PIXEL_FORMAT_B8G8R8A8 && localParam.pixel_format != PIXEL_FORMAT_Y8U8Y8V8 && localParam.pixel_format != PIXEL_FORMAT_Y8) throw std::runtime_error("sceJpegDecDecode: pixel format is not implemented");

    const auto jpegBytes = std::make_unique_for_overwrite<std::uint8_t[]>(localParam.jpeg_mem_size);
    if (!GuestCopyIn_nid_no_patch(jpegBytes.get(), localParam.jpeg_mem_addr, localParam.jpeg_mem_size)) return SCE_JPEG_DEC_ERROR_INVALID_ADDR;
    const std::span<const std::uint8_t> jpegView{jpegBytes.get(), localParam.jpeg_mem_size};
    const std::optional<Decoder::Jpeg::Header> header = Decoder::Jpeg::ParseHeader(jpegView);
    if (!header) return SCE_JPEG_DEC_ERROR_INVALID_DATA;
    const DecodeTarget target{localParam.image_mem_addr, localParam.image_mem_size, localParam.coefficient_mem_addr, localParam.coefficient_mem_size,
                              localParam.down_scale, localParam.pixel_format, localParam.alpha_value, localParam.image_pitch};
    const std::int32_t checked = checkTarget(localContext, *header, target);
    if (checked != 0) return checked;
    return writeImage(*header, jpegView, target, imageInfo);
}

int32_t APS5_VABI sceJpegDecDelete(void* handle) {
    Context* context = toContext(handle);
    if (!context) return SCE_JPEG_DEC_ERROR_INVALID_HANDLE;
    Context cleared{};
    if (!GuestCopyOut_nid_no_patch(context, &cleared, sizeof(cleared))) return SCE_JPEG_DEC_ERROR_INVALID_ADDR;
    forgetStream(context);
    return 0;
}

int32_t APS5_VABI sceJpegDecParseHeader(const JpegDecParseParam* param, JpegDecImageInfo* imageInfo) {
    return JpegDecParseHeader_nid_no_patch(param, imageInfo);
}

int32_t APS5_VABI JpegDecParseHeader_nid_no_patch(const JpegDecParseParam* param, JpegDecImageInfo* imageInfo) {
    if (!param) return SCE_JPEG_DEC_ERROR_INVALID_ADDR;
    JpegDecParseParam localParam{};
    if (!GuestCopyIn_nid_no_patch(&localParam, param, sizeof(localParam))) return SCE_JPEG_DEC_ERROR_INVALID_ADDR;
    if (!localParam.jpeg_mem_addr) return SCE_JPEG_DEC_ERROR_INVALID_ADDR;
    if (localParam.jpeg_mem_size == 0) return SCE_JPEG_DEC_ERROR_INVALID_SIZE;
    if (!validDecodeOptions(localParam.decode_mode, localParam.down_scale)) return SCE_JPEG_DEC_ERROR_INVALID_PARAM;
    if (!imageInfo) return SCE_JPEG_DEC_ERROR_INVALID_ADDR;
    requireDecodeMode("sceJpegDecParseHeader", localParam.decode_mode);
    const std::uint32_t downScale = localParam.down_scale;
    const auto jpegBytes = std::make_unique_for_overwrite<std::uint8_t[]>(localParam.jpeg_mem_size);
    if (!GuestCopyIn_nid_no_patch(jpegBytes.get(), localParam.jpeg_mem_addr, localParam.jpeg_mem_size)) return SCE_JPEG_DEC_ERROR_INVALID_ADDR;
    const std::optional<Decoder::Jpeg::Header> header = Decoder::Jpeg::ParseHeader({jpegBytes.get(), localParam.jpeg_mem_size});
    if (!header) return SCE_JPEG_DEC_ERROR_INVALID_DATA;
    JpegDecImageInfo localInfo{};
    if (!fillImageInfo(*header, downScale, &localInfo)) return SCE_JPEG_DEC_ERROR_COEFFICIENT_MEMORY;
    if (!GuestCopyOut_nid_no_patch(imageInfo, &localInfo, sizeof(localInfo))) return SCE_JPEG_DEC_ERROR_INVALID_ADDR;
    return 0;
}

int32_t APS5_VABI sceJpegDecQueryMemorySize(const JpegDecCreateParam* param) {
    JpegDecCreateParam localParam{};
    const std::int32_t result = validateCreateParam(param, &localParam);
    if (result != 0) return result;
    return static_cast<std::int32_t>(workMemorySize(localParam));
}

int32_t APS5_VABI sceJpegDecDecodeWithInputControl(void* handle, const JpegDecInputControlParam* param, JpegDecImageInfo* imageInfo) {
    Context localContext{};
    const Context* context = toContext(handle, &localContext);
    if (!context) return SCE_JPEG_DEC_ERROR_INVALID_HANDLE;
    if (!param) return SCE_JPEG_DEC_ERROR_INVALID_ADDR;
    JpegDecInputControlParam localParam{};
    if (!GuestCopyIn_nid_no_patch(&localParam, param, sizeof(localParam))) return SCE_JPEG_DEC_ERROR_INVALID_ADDR;
    if (!localParam.input) return SCE_JPEG_DEC_ERROR_INVALID_ADDR;
    const std::uint16_t operation = localParam.operation & ~std::uint16_t{1};
    if ((operation != OPERATION_PARSE && operation != OPERATION_DECODE) || localParam.reserved != 0) return SCE_JPEG_DEC_ERROR_INVALID_PARAM;
    return operation == OPERATION_PARSE ? parseStream(context, &localParam, imageInfo) : decodeStream(context, localContext, &localParam);
}

}
