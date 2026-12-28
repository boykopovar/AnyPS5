#include "prx/libScePngDec/include/Api.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <span>
#include <stdexcept>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>
#include "Decoder/Png.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "png.h"
#include "zlib.h"

static_assert(sizeof(PngDecCreateParam) == 0xC);
static_assert(sizeof(PngDecParseParam) == 0x10);
static_assert(sizeof(PngDecDecodeParam) == 0x20);
static_assert(sizeof(PngDecImageInfo) == 0x10);
static_assert(sizeof(PngDecInputChunk) == 0x10);
static_assert(sizeof(PngDecInputControlParam) == 0x28);
static_assert(offsetof(PngDecInputControlParam, operation) == 0x1c);
static_assert(offsetof(PngDecInputControlParam, reserved) == 0x22);

namespace {

bool CopyInPreservingErrno(void* destination, const void* source, std::size_t size) {
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(destination, source, size);
    errno = savedErrno;
    return copied;
}

bool CopyOutPreservingErrno(void* destination, const void* source, std::size_t size) {
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(destination, source, size);
    errno = savedErrno;
    return copied;
}

bool ReadablePreservingErrno(const void* source, std::size_t size) {
    const int savedErrno = errno;
    try {
        GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, size);
        const bool readable = GuestReadable_nid_no_patch(source, size);
        errno = savedErrno;
        return readable;
    } catch (...) {
        errno = savedErrno;
        throw;
    }
}

constexpr std::int32_t SCE_PNG_DEC_ERROR_INVALID_ADDR = static_cast<std::int32_t>(0x80690001);
constexpr std::int32_t SCE_PNG_DEC_ERROR_INVALID_SIZE = static_cast<std::int32_t>(0x80690002);
constexpr std::int32_t SCE_PNG_DEC_ERROR_INVALID_PARAM = static_cast<std::int32_t>(0x80690003);
constexpr std::int32_t SCE_PNG_DEC_ERROR_INVALID_HANDLE = static_cast<std::int32_t>(0x80690004);
constexpr std::int32_t SCE_PNG_DEC_ERROR_INVALID_WORK_MEMORY = static_cast<std::int32_t>(0x80690005);
constexpr std::int32_t SCE_PNG_DEC_ERROR_INVALID_DATA = static_cast<std::int32_t>(0x80690010);
constexpr std::int32_t SCE_PNG_DEC_ERROR_UNSUPPORTED_DATA = static_cast<std::int32_t>(0x80690011);
constexpr std::int32_t SCE_PNG_DEC_ERROR_DECODE_ERROR = static_cast<std::int32_t>(0x80690012);

constexpr std::uint32_t ATTRIBUTE_NONE = 0;
constexpr std::uint32_t ATTRIBUTE_BIT_DEPTH_16 = 1;
constexpr std::uint32_t MAX_IMAGE_WIDTH = 1000000;
constexpr std::uint32_t WORK_MEMORY_OVERHEAD = 53392;
constexpr std::uintptr_t HANDLE_ALIGNMENT = 16;

constexpr std::uint16_t PIXEL_FORMAT_R8G8B8A8 = 0;
constexpr std::uint16_t PIXEL_FORMAT_B8G8R8A8 = 1;
constexpr std::uint16_t PIXEL_FORMAT_CLUT = 132;

constexpr std::uint16_t COLOR_SPACE_GRAYSCALE = 2;
constexpr std::uint16_t COLOR_SPACE_RGB = 3;
constexpr std::uint16_t COLOR_SPACE_CLUT = 4;
constexpr std::uint16_t COLOR_SPACE_GRAYSCALE_ALPHA = 18;
constexpr std::uint16_t COLOR_SPACE_RGBA = 19;

constexpr std::uint32_t IMAGE_FLAG_ADAM7_INTERLACE = 1;
constexpr std::uint32_t IMAGE_FLAG_TRNS_CHUNK_EXIST = 2;

constexpr std::uint32_t BYTES_PER_PIXEL = 4;
constexpr int MAX_PALETTE_ENTRIES = 256;
constexpr std::size_t OUTPUT_PALETTE_SIZE = MAX_PALETTE_ENTRIES * BYTES_PER_PIXEL;
constexpr std::uint32_t MAX_PACKED_DIMENSION = 32767;

struct Context {
    Context* self;
    std::uint32_t size;
    std::uint32_t attribute;
    std::uint32_t maxImageWidth;
    std::uint32_t memorySize;
};

static_assert(sizeof(Context) == 24);

std::uint32_t requiredMemory(const PngDecCreateParam& param) {
    return (((param.max_image_width + 7u) & ~7u) + 64u) * (8u << param.attribute) + WORK_MEMORY_OVERHEAD;
}

std::int32_t validateCreateParam(const PngDecCreateParam* param, PngDecCreateParam* outParam = nullptr) {
    if (!param) return SCE_PNG_DEC_ERROR_INVALID_ADDR;
    PngDecCreateParam local{};
    if (!CopyInPreservingErrno(&local, param, sizeof(local))) return SCE_PNG_DEC_ERROR_INVALID_ADDR;
    if (local.this_size != sizeof(PngDecCreateParam)) return SCE_PNG_DEC_ERROR_INVALID_SIZE;
    if (local.attribute != ATTRIBUTE_NONE && local.attribute != ATTRIBUTE_BIT_DEPTH_16) return SCE_PNG_DEC_ERROR_INVALID_PARAM;
    if (local.max_image_width - 1 >= MAX_IMAGE_WIDTH) return SCE_PNG_DEC_ERROR_INVALID_PARAM;
    if (outParam) *outParam = local;
    return 0;
}

Context* toContext(void* handle, Context* copied = nullptr) {
    const auto address = reinterpret_cast<std::uintptr_t>(handle);
    if (address == 0 || address % HANDLE_ALIGNMENT != 0) return nullptr;
    auto* context = reinterpret_cast<Context*>(handle);
    Context selfCheck{};
    if (!CopyInPreservingErrno(&selfCheck, context, sizeof(selfCheck))) return nullptr;
    if (selfCheck.self != context) return nullptr;
    if (copied) *copied = selfCheck;
    return context;
}

std::uint16_t toColorSpace(Decoder::Png::ColorType colorType) {
    switch (colorType) {
    case Decoder::Png::ColorType::Grayscale:
        return COLOR_SPACE_GRAYSCALE;
    case Decoder::Png::ColorType::Rgb:
        return COLOR_SPACE_RGB;
    case Decoder::Png::ColorType::Palette:
        return COLOR_SPACE_CLUT;
    case Decoder::Png::ColorType::GrayscaleAlpha:
        return COLOR_SPACE_GRAYSCALE_ALPHA;
    case Decoder::Png::ColorType::Rgba:
        return COLOR_SPACE_RGBA;
    }
    throw std::runtime_error("libScePngDec: unknown PNG color type");
}

void fillImageInfo(const Decoder::Png::Header& header, PngDecImageInfo* info) {
    info->image_width = header.width;
    info->image_height = header.height;
    info->color_space = toColorSpace(header.colorType);
    info->bit_depth = header.bitDepth;
    info->image_flag = (header.interlaced ? IMAGE_FLAG_ADAM7_INTERLACE : 0) | (header.hasTransparency ? IMAGE_FLAG_TRNS_CHUNK_EXIST : 0);
}

bool hasAlpha(const Decoder::Png::Header& header) {
    return header.hasTransparency || header.colorType == Decoder::Png::ColorType::Palette || header.colorType == Decoder::Png::ColorType::GrayscaleAlpha
        || header.colorType == Decoder::Png::ColorType::Rgba;
}

constexpr std::array<std::uint8_t, 8> SIGNATURE = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};
constexpr std::size_t CHUNK_HEADER_SIZE = 8;
constexpr std::size_t CHUNK_CRC_SIZE = 4;
constexpr std::uint32_t IHDR_SIZE = 13;
constexpr std::uint32_t MAX_CHUNK_LENGTH = 0x7FFFFFFF;
constexpr std::uint32_t MAX_PALETTE_SIZE = MAX_PALETTE_ENTRIES * 3;
constexpr std::uint8_t ANCILLARY_BIT = 0x20;
constexpr std::size_t INPUT_BLOCK_SIZE = 0x400;
constexpr std::size_t PARSE_BLOCK_SIZE = 16;

std::uint32_t readBigEndian32(const std::uint8_t* bytes) {
    return static_cast<std::uint32_t>(bytes[0]) << 24 | static_cast<std::uint32_t>(bytes[1]) << 16
        | static_cast<std::uint32_t>(bytes[2]) << 8 | static_cast<std::uint32_t>(bytes[3]);
}

void appendBigEndian32(std::vector<std::uint8_t>& output, std::uint32_t value) {
    const std::array<std::uint8_t, 4> bytes = {
        static_cast<std::uint8_t>(value >> 24),
        static_cast<std::uint8_t>(value >> 16),
        static_cast<std::uint8_t>(value >> 8),
        static_cast<std::uint8_t>(value),
    };
    output.insert(output.end(), bytes.begin(), bytes.end());
}

std::uint32_t chunkCrc(const std::uint8_t* type, std::span<const std::uint8_t> data) {
    uLong crc = crc32_z(0u, type, 4);
    if (!data.empty()) crc = crc32_z(crc, data.data(), data.size());
    return static_cast<std::uint32_t>(crc);
}

void appendChunk(std::vector<std::uint8_t>& output, const char* type, std::span<const std::uint8_t> data, std::optional<std::uint32_t> knownCrc = std::nullopt) {
    const auto size = static_cast<std::uint32_t>(data.size());
    const auto* typeBytes = reinterpret_cast<const std::uint8_t*>(type);
    const std::uint32_t crc = knownCrc ? *knownCrc : chunkCrc(typeBytes, data);
    appendBigEndian32(output, size);
    output.insert(output.end(), typeBytes, typeBytes + 4);
    output.insert(output.end(), data.begin(), data.end());
    appendBigEndian32(output, crc);
}

struct Chunk {
    const std::uint8_t* type;
    std::uint32_t length;
    bool complete;
    std::span<const std::uint8_t> data;
    bool crcValid;
    std::uint32_t crc = 0;

    bool is(const char* name) const {
        return std::equal(type, type + 4, name);
    }

    bool critical() const {
        return (type[0] & ANCILLARY_BIT) == 0;
    }
};

enum class ChunkStatus {
    Incomplete,
    Invalid,
    Valid,
};

struct ChunkRead {
    ChunkStatus status = ChunkStatus::Incomplete;
    Chunk chunk{};
};

ChunkRead readChunk(std::span<const std::uint8_t> png, std::size_t offset) {
    if (offset > png.size() || png.size() - offset < CHUNK_HEADER_SIZE) {
        return {ChunkStatus::Incomplete, {}};
    }
    Chunk chunk{&png[offset + 4], readBigEndian32(&png[offset]), false, {}, false};
    for (std::size_t i = 0; i < 4; ++i) {
        const std::uint8_t letter = chunk.type[i] & static_cast<std::uint8_t>(~ANCILLARY_BIT);
        if (letter < 'A' || letter > 'Z') return {ChunkStatus::Invalid, {}};
    }
    if (chunk.length > MAX_CHUNK_LENGTH) return {ChunkStatus::Invalid, {}};
    const std::size_t available = png.size() - offset - CHUNK_HEADER_SIZE;
    if (chunk.length <= available) chunk.data = png.subspan(offset + CHUNK_HEADER_SIZE, chunk.length);
    if (static_cast<std::uint64_t>(chunk.length) + CHUNK_CRC_SIZE <= available) {
        chunk.complete = true;
        if (chunk.critical() || chunk.is("tRNS")) {
            chunk.crc = chunkCrc(chunk.type, chunk.data);
            chunk.crcValid = readBigEndian32(&png[offset + CHUNK_HEADER_SIZE + chunk.length]) == chunk.crc;
        }
    }
    return {ChunkStatus::Valid, chunk};
}

struct ChunkScan {
    std::int32_t headerResult = 0;
    std::int32_t imageResult = 0;
    std::vector<std::uint8_t> png;
    std::span<const std::uint8_t> shortIdat;
};

bool validPalette(std::uint32_t length, std::uint8_t colorType) {
    return length != 0 && length % 3 == 0 && length <= MAX_PALETTE_SIZE
        && colorType != static_cast<std::uint8_t>(Decoder::Png::ColorType::Grayscale)
        && colorType != static_cast<std::uint8_t>(Decoder::Png::ColorType::GrayscaleAlpha);
}

bool validTransparency(const Chunk& chunk, std::uint8_t colorType, bool hasPalette, std::uint32_t paletteEntries) {
    switch (static_cast<Decoder::Png::ColorType>(colorType)) {
    case Decoder::Png::ColorType::Grayscale:
        return chunk.length == 2;
    case Decoder::Png::ColorType::Rgb:
        return chunk.length == 6;
    case Decoder::Png::ColorType::Palette:
        return hasPalette && chunk.length != 0 && chunk.length <= paletteEntries;
    default:
        return false;
    }
}

std::int32_t scanImageChunks(std::span<const std::uint8_t> png, std::size_t offset, ChunkScan& scan) {
    bool inImageData = true;
    std::int32_t result = 0;
    while (true) {
        const ChunkRead read = readChunk(png, offset);
        if (read.status != ChunkStatus::Valid) {
            result = SCE_PNG_DEC_ERROR_DECODE_ERROR;
            break;
        }
        const Chunk* chunk = &read.chunk;
        if (chunk->is("IDAT")) {
            if (!inImageData) {
                result = SCE_PNG_DEC_ERROR_DECODE_ERROR;
                break;
            }
            if (chunk->data.size() == chunk->length) {
                appendChunk(scan.png, "IDAT", chunk->data, chunk->complete ? std::optional<std::uint32_t>(chunk->crc) : std::nullopt);
            } else {
                scan.shortIdat = png.subspan(offset);
            }
            if (!chunk->complete || !chunk->crcValid) {
                result = SCE_PNG_DEC_ERROR_DECODE_ERROR;
                break;
            }
        } else {
            inImageData = false;
            if (chunk->is("IHDR") || chunk->is("PLTE")) {
                result = SCE_PNG_DEC_ERROR_INVALID_DATA;
                break;
            }
            const bool known = chunk->is("IEND");
            if ((chunk->critical() && !known) || !chunk->complete || (chunk->critical() && !chunk->crcValid)) {
                result = SCE_PNG_DEC_ERROR_DECODE_ERROR;
                break;
            }
            if (chunk->is("IEND")) break;
        }
        offset += CHUNK_HEADER_SIZE + chunk->length + CHUNK_CRC_SIZE;
    }
    appendChunk(scan.png, "IEND", {});
    return result;
}

ChunkScan scanChunks(std::span<const std::uint8_t> png, bool padPalette = true) {
    ChunkScan scan;
    if (png.size() < SIGNATURE.size() || !std::equal(SIGNATURE.begin(), SIGNATURE.end(), png.begin())) {
        scan.headerResult = SCE_PNG_DEC_ERROR_INVALID_DATA;
        return scan;
    }
    scan.png.assign(SIGNATURE.begin(), SIGNATURE.end());
    std::optional<std::uint8_t> colorType;
    bool paletteSeen = false;
    bool hasPalette = false;
    bool hasTransparency = false;
    std::uint8_t bitDepth = 0;
    std::uint32_t paletteEntries = 0;
    std::vector<std::uint8_t> palette;
    std::vector<std::uint8_t> transparency;
    std::size_t offset = SIGNATURE.size();
    while (true) {
        const ChunkRead read = readChunk(png, offset);
        if (read.status == ChunkStatus::Incomplete || read.status == ChunkStatus::Invalid) {
            scan.headerResult = SCE_PNG_DEC_ERROR_DECODE_ERROR;
            return scan;
        }
        const Chunk* chunk = &read.chunk;
        if (!colorType) {
            if (chunk->is("IDAT") || chunk->is("PLTE") || chunk->is("tRNS")) {
                scan.headerResult = SCE_PNG_DEC_ERROR_INVALID_DATA;
                return scan;
            }
            if (chunk->critical() && !chunk->is("IHDR")) {
                scan.headerResult = SCE_PNG_DEC_ERROR_DECODE_ERROR;
                return scan;
            }
        }
        if (chunk->is("IHDR")) {
            if (colorType || chunk->length != IHDR_SIZE) {
                scan.headerResult = SCE_PNG_DEC_ERROR_INVALID_DATA;
                return scan;
            }
        } else if (chunk->is("PLTE")) {
            if (paletteSeen || !validPalette(chunk->length, *colorType)) {
                scan.headerResult = SCE_PNG_DEC_ERROR_INVALID_DATA;
                return scan;
            }
        } else if (chunk->is("IDAT")) {
            if (*colorType == static_cast<std::uint8_t>(Decoder::Png::ColorType::Palette) && !hasPalette) {
                scan.headerResult = SCE_PNG_DEC_ERROR_INVALID_DATA;
                return scan;
            }
            break;
        } else if (chunk->critical() && !chunk->is("IEND")) {
            scan.headerResult = SCE_PNG_DEC_ERROR_DECODE_ERROR;
            return scan;
        }
        if (!chunk->complete || (chunk->critical() && !chunk->crcValid) || chunk->is("IEND")) {
            scan.headerResult = SCE_PNG_DEC_ERROR_DECODE_ERROR;
            return scan;
        }
        if (chunk->is("IHDR")) {
            std::vector<std::uint8_t> header(SIGNATURE.begin(), SIGNATURE.end());
            appendChunk(header, "IHDR", chunk->data);
            if (!Decoder::Png::ParseHeader(header)) {
                scan.headerResult = SCE_PNG_DEC_ERROR_INVALID_DATA;
                return scan;
            }
            scan.png.reserve(png.size() + MAX_PALETTE_SIZE);
            colorType = chunk->data[9];
            bitDepth = chunk->data[8];
            appendChunk(scan.png, "IHDR", chunk->data, chunk->crc);
        } else if (chunk->is("PLTE")) {
            paletteSeen = true;
            if (*colorType == static_cast<std::uint8_t>(Decoder::Png::ColorType::Palette)) {
                hasPalette = true;
                paletteEntries = chunk->length / 3;
                palette.assign(chunk->data.begin(), chunk->data.end());
                if (padPalette) palette.resize(MAX_PALETTE_SIZE);
            }
        } else if (chunk->is("tRNS") && chunk->crcValid && !hasTransparency
                   && validTransparency(*chunk, *colorType, hasPalette, paletteEntries)) {
            hasTransparency = true;
            transparency.assign(chunk->data.begin(), chunk->data.end());
        }
        offset += CHUNK_HEADER_SIZE + chunk->length + CHUNK_CRC_SIZE;
    }
    if (hasPalette && !padPalette) {
        const auto entries = std::min(paletteEntries, 1u << bitDepth);
        palette.resize(entries * 3);
        if (transparency.size() > entries) transparency.resize(entries);
    }
    if (hasPalette) appendChunk(scan.png, "PLTE", palette);
    if (hasTransparency) appendChunk(scan.png, "tRNS", transparency);
    scan.imageResult = scanImageChunks(png, offset, scan);
    return scan;
}

struct InputStream {
    struct HeaderState {
        bool signatureChecked = false;
        std::optional<std::uint8_t> colorType;
        bool paletteSeen = false;
        std::size_t offset = 0;
    };

    PngDecInputCallback input = nullptr;
    void* argument = nullptr;
    std::vector<std::uint8_t> data;
    const std::uint8_t* chunk = nullptr;
    std::uint32_t chunkSize = 0;
    std::int32_t status = 0;
    std::atomic<bool> busy = false;
    HeaderState header;
};

std::mutex streamMutex;
std::unordered_map<const Context*, std::shared_ptr<InputStream>> streams;

class StreamUse {
public:
    explicit StreamUse(std::shared_ptr<InputStream> stream) : stream(std::move(stream)) {}
    ~StreamUse() { stream->busy = false; }
    StreamUse(const StreamUse&) = delete;
    StreamUse& operator=(const StreamUse&) = delete;
    InputStream& operator*() const { return *stream; }

private:
    std::shared_ptr<InputStream> stream;
};

constexpr char BUSY_STREAM_ERROR[] = "scePngDecDecodeWithInputControl: a call on a handle whose input stream another call is still reading is not implemented";

std::shared_ptr<InputStream> acquireStream(const Context* context) {
    std::lock_guard lock(streamMutex);
    const auto found = streams.find(context);
    if (found == streams.end()) return nullptr;
    if (found->second->busy.exchange(true)) throw std::runtime_error(BUSY_STREAM_ERROR);
    return found->second;
}

void forgetStream(const Context* context) {
    std::lock_guard lock(streamMutex);
    streams.erase(context);
}

bool headerAvailable(InputStream& stream);

bool pull(InputStream& stream, std::size_t size, bool parsingHeader = false) {
    while (size > 0 && stream.status == 0) {
        if (stream.chunkSize == 0) {
            if (parsingHeader && headerAvailable(stream)) break;
            PngDecInputChunk chunk{};
            const std::int32_t result = stream.input(&chunk, stream.argument);
            if (result < 0) {
                stream.status = result;
                break;
            }
            if (!chunk.data || chunk.size == 0) {
                stream.status = 1;
                break;
            }
            stream.chunk = static_cast<const std::uint8_t*>(chunk.data);
            stream.chunkSize = chunk.size;
        }
        constexpr std::size_t MaxCopyStep = 64 * 1024;
        const std::size_t count = std::min({size, static_cast<std::size_t>(stream.chunkSize), MaxCopyStep});
        const std::size_t old = stream.data.size();
        stream.data.resize(old + count);
        if (!CopyInPreservingErrno(stream.data.data() + old, stream.chunk, count)) {
            stream.data.resize(old);
            stream.status = SCE_PNG_DEC_ERROR_INVALID_ADDR;
            break;
        }
        stream.chunk += count;
        stream.chunkSize -= static_cast<std::uint32_t>(count);
        size -= count;
    }
    return stream.status == 0;
}

void pullImage(InputStream& stream) {
    std::size_t offset = SIGNATURE.size();
    while (stream.status == 0) {
        const std::size_t headerEnd = offset + CHUNK_HEADER_SIZE;
        if (stream.data.size() < headerEnd && !pull(stream, headerEnd - stream.data.size())) return;
        const std::uint32_t length = readBigEndian32(stream.data.data() + offset);
        if (length > MAX_CHUNK_LENGTH) return;
        const bool isEnd = std::memcmp(stream.data.data() + offset + 4, "IEND", 4) == 0;
        const std::size_t chunkEnd = headerEnd + length + CHUNK_CRC_SIZE;
        while (stream.data.size() < chunkEnd && stream.status == 0) {
            pull(stream, std::min(INPUT_BLOCK_SIZE, chunkEnd - stream.data.size()));
        }
        if (stream.data.size() < chunkEnd || isEnd) return;
        offset = chunkEnd;
    }
}

bool headerAvailable(InputStream& stream) {
    const std::vector<std::uint8_t>& data = stream.data;
    InputStream::HeaderState& state = stream.header;
    if (!state.signatureChecked) {
        if (data.size() < SIGNATURE.size()) return false;
        if (!std::equal(SIGNATURE.begin(), SIGNATURE.end(), data.begin())) return true;
        state.signatureChecked = true;
        state.offset = SIGNATURE.size();
    }
    while (true) {
        const ChunkRead read = readChunk(data, state.offset);
        if (read.status == ChunkStatus::Incomplete) return false;
        if (read.status == ChunkStatus::Invalid) return true;
        const Chunk& chunk = read.chunk;
        if (!state.colorType) {
            if (chunk.is("IDAT") || chunk.is("PLTE") || chunk.is("tRNS") || chunk.is("IEND")) return true;
            if (chunk.critical() && !chunk.is("IHDR")) return true;
        }
        if (chunk.is("IHDR")) {
            if (state.colorType || chunk.length != IHDR_SIZE) return true;
            if (!chunk.complete) return false;
            if (!chunk.crcValid) return true;
            std::vector<std::uint8_t> ihdr(SIGNATURE.begin(), SIGNATURE.end());
            appendChunk(ihdr, "IHDR", chunk.data, chunk.crc);
            if (!Decoder::Png::ParseHeader(ihdr)) return true;
            state.colorType = chunk.data[9];
            state.offset += CHUNK_HEADER_SIZE + chunk.length + CHUNK_CRC_SIZE;
            continue;
        }
        if (chunk.is("IDAT")) return true;
        if (chunk.is("IEND") || (chunk.critical() && !chunk.is("PLTE"))) return true;
        if (chunk.is("PLTE") && (state.paletteSeen || !validPalette(chunk.length, *state.colorType))) return true;
        if (!chunk.complete) return false;
        if (chunk.critical() && !chunk.crcValid) return true;
        if (chunk.is("PLTE")) state.paletteSeen = true;
        state.offset += CHUNK_HEADER_SIZE + chunk.length + CHUNK_CRC_SIZE;
    }
}

void readPngMemory(png_structp reader, png_bytep output, png_size_t size) {
    auto& remaining = *static_cast<std::span<const std::uint8_t>*>(png_get_io_ptr(reader));
    if (size > remaining.size()) png_error(reader, "Incomplete PNG input");
    std::memcpy(output, remaining.data(), size);
    remaining = remaining.subspan(size);
}

void abortPngRead(png_structp reader, png_const_charp) {
    png_longjmp(reader, 1);
}

void checkImageDataWarning(png_structp reader, png_const_charp message) {
    const std::string_view warning{message};
    if (warning.starts_with("IDAT: ") && warning != "IDAT: Extra compressed data" && warning != "IDAT: Too much image data") {
        png_error(reader, message);
    }
}

std::int32_t decodeImageRows(ChunkScan& scan, const Decoder::Png::Header& header, const PngDecDecodeParam& param, std::size_t pitch) {
    if (!scan.shortIdat.empty()) {
        scan.png.resize(scan.png.size() - CHUNK_HEADER_SIZE - CHUNK_CRC_SIZE);
        appendChunk(scan.png, "IDAT", scan.shortIdat.subspan(CHUNK_HEADER_SIZE));
        appendChunk(scan.png, "IEND", {});
    }
    std::span<const std::uint8_t> data = scan.png;
    std::vector<std::uint8_t> row(static_cast<std::size_t>(header.width) * BYTES_PER_PIXEL);
    png_structp reader = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, abortPngRead, checkImageDataWarning);
    if (!reader) return SCE_PNG_DEC_ERROR_DECODE_ERROR;
    png_infop info = png_create_info_struct(reader);
    if (!info) {
        png_destroy_read_struct(&reader, nullptr, nullptr);
        return SCE_PNG_DEC_ERROR_DECODE_ERROR;
    }
    if (setjmp(png_jmpbuf(reader))) {
        png_destroy_read_struct(&reader, &info, nullptr);
        return SCE_PNG_DEC_ERROR_DECODE_ERROR;
    }
    png_set_user_limits(reader, header.width, header.height);
    png_set_read_fn(reader, &data, readPngMemory);
    png_read_info(reader, info);
    png_set_expand(reader);
    png_set_strip_16(reader);
    png_set_gray_to_rgb(reader);
    if (!header.hasTransparency && !(png_get_color_type(reader, info) & PNG_COLOR_MASK_ALPHA)) {
        png_set_add_alpha(reader, hasAlpha(header) ? 0xFF : param.alpha_value, PNG_FILLER_AFTER);
    }
    if (param.pixel_format == PIXEL_FORMAT_B8G8R8A8) png_set_bgr(reader);
    png_read_update_info(reader, info);
    if (png_get_rowbytes(reader, info) != row.size()) png_error(reader, "Unexpected PNG output row size");
    auto* output = static_cast<std::uint8_t*>(param.image_mem_addr);
    for (std::size_t y = 0; y < header.height; ++y) {
        png_read_row(reader, row.data(), nullptr);
        if (!CopyOutPreservingErrno(output + y * pitch, row.data(), row.size())) {
            png_destroy_read_struct(&reader, &info, nullptr);
            return SCE_PNG_DEC_ERROR_INVALID_ADDR;
        }
    }
    png_destroy_read_struct(&reader, &info, nullptr);
    return scan.imageResult;
}

int readIndexedImage(std::span<const std::uint8_t> png, const Decoder::Png::Header& header,
                     std::uint8_t* indices, std::uint8_t* palette) {
    const auto ignoreWarning = [](png_structp, png_const_charp) {};
    png_structp reader = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, abortPngRead, ignoreWarning);
    if (!reader) return 0;
    png_infop info = png_create_info_struct(reader);
    if (!info) {
        png_destroy_read_struct(&reader, nullptr, nullptr);
        return 0;
    }
    if (setjmp(png_jmpbuf(reader))) {
        png_destroy_read_struct(&reader, &info, nullptr);
        return 0;
    }
    png_set_read_fn(reader, &png, readPngMemory);
    png_read_info(reader, info);
    png_colorp colors = nullptr;
    int entries = 0;
    if (!png_get_PLTE(reader, info, &colors, &entries) || entries <= 0 || entries > MAX_PALETTE_ENTRIES) {
        png_error(reader, "Invalid PNG palette");
    }
    png_bytep transparency = nullptr;
    int alphaEntries = 0;
    png_get_tRNS(reader, info, &transparency, &alphaEntries, nullptr);
    for (int i = 0; i < entries; ++i) {
        auto* entry = palette + i * BYTES_PER_PIXEL;
        entry[0] = colors[i].red;
        entry[1] = colors[i].green;
        entry[2] = colors[i].blue;
        entry[3] = i < alphaEntries ? transparency[i] : 0xFF;
    }

    png_set_packing(reader);
    png_set_check_for_invalid_index(reader, 0);
    const int passes = png_set_interlace_handling(reader);
    png_read_update_info(reader, info);
    if (png_get_rowbytes(reader, info) != header.width || png_get_image_height(reader, info) != header.height) {
        png_error(reader, "Invalid indexed PNG dimensions");
    }
    for (int pass = 0; pass < passes; ++pass) {
        for (std::size_t y = 0; y < header.height; ++y) {
            png_read_row(reader, indices + y * header.width, nullptr);
        }
    }
    png_read_end(reader, nullptr);
    png_destroy_read_struct(&reader, &info, nullptr);
    return entries;
}

std::int32_t decodeIndexedImage(std::span<const std::uint8_t> png, const Decoder::Png::Header& header,
                                void* destination, std::size_t pitch) {
    std::array<std::uint8_t, OUTPUT_PALETTE_SIZE> palette{};
    const auto indices = std::make_unique_for_overwrite<std::uint8_t[]>(static_cast<std::size_t>(header.width) * header.height);
    const int entries = readIndexedImage(png, header, indices.get(), palette.data());
    if (entries == 0) return SCE_PNG_DEC_ERROR_DECODE_ERROR;
    auto* output = static_cast<std::uint8_t*>(destination);
    if (!CopyOutPreservingErrno(output, palette.data(), entries * BYTES_PER_PIXEL)) return SCE_PNG_DEC_ERROR_INVALID_ADDR;
    for (std::size_t y = 0; y < header.height; ++y) {
        if (!CopyOutPreservingErrno(output + palette.size() + y * pitch, indices.get() + y * header.width, header.width)) {
            return SCE_PNG_DEC_ERROR_INVALID_ADDR;
        }
    }
    return 0;
}

template<bool SwapRedBlue, bool FillAlpha>
std::int32_t copyConvertedDecodedRows(const Decoder::Png::Image& image, std::uint8_t* output, std::size_t rowSize,
                                      std::size_t pitch, std::uint8_t alpha) {
    const auto rowBuffer = std::make_unique_for_overwrite<std::uint8_t[]>(rowSize);
    for (std::uint32_t y = 0; y < image.height; ++y) {
        const std::uint8_t* source = image.pixels.data() + y * rowSize;
        std::uint8_t* destination = rowBuffer.get();
        for (std::uint32_t x = 0; x < image.width; ++x) {
            const std::size_t offset = static_cast<std::size_t>(x) * BYTES_PER_PIXEL;
            if constexpr (SwapRedBlue) {
                destination[offset + 0] = source[offset + 2];
                destination[offset + 1] = source[offset + 1];
                destination[offset + 2] = source[offset + 0];
            } else {
                destination[offset + 0] = source[offset + 0];
                destination[offset + 1] = source[offset + 1];
                destination[offset + 2] = source[offset + 2];
            }
            destination[offset + 3] = FillAlpha ? alpha : source[offset + 3];
        }
        if (!CopyOutPreservingErrno(output + y * pitch, rowBuffer.get(), rowSize)) return SCE_PNG_DEC_ERROR_INVALID_ADDR;
    }
    return 0;
}

std::int32_t decodePngBytes(const Context& context, const PngDecDecodeParam& param, std::span<const std::uint8_t> pngBytes, PngDecImageInfo* imageInfo) {
    const bool indexed = param.pixel_format == PIXEL_FORMAT_CLUT;
    ChunkScan scan = scanChunks(pngBytes, !indexed);
    if (scan.headerResult != 0) return scan.headerResult;
    const std::span<const std::uint8_t> png = scan.png;
    const std::optional<Decoder::Png::Header> header = Decoder::Png::ParseHeader(png);
    if (!header) return SCE_PNG_DEC_ERROR_INVALID_DATA;
    if (imageInfo) {
        PngDecImageInfo localInfo{};
        fillImageInfo(*header, &localInfo);
        if (!CopyOutPreservingErrno(imageInfo, &localInfo, sizeof(localInfo))) return SCE_PNG_DEC_ERROR_INVALID_ADDR;
    }
    const bool packedDimensions = header->width <= MAX_PACKED_DIMENSION && header->height <= MAX_PACKED_DIMENSION;
    if (!imageInfo && !packedDimensions) return SCE_PNG_DEC_ERROR_INVALID_ADDR;
    const std::uint64_t rowSize = static_cast<std::uint64_t>(header->width) * (indexed ? 1 : BYTES_PER_PIXEL);
    const std::uint64_t pitch = param.image_pitch == 0 ? rowSize : param.image_pitch;
    const std::uint64_t outputSize = header->height * pitch + (indexed ? OUTPUT_PALETTE_SIZE : 0);
    if (param.image_pitch != 0 && (pitch < rowSize || (!indexed && (pitch & 3u) != 0))) return SCE_PNG_DEC_ERROR_INVALID_PARAM;
    if (param.image_pitch == 0) {
        if (outputSize > param.image_mem_size) return SCE_PNG_DEC_ERROR_INVALID_SIZE;
        if (indexed && outputSize >= 0x80000000ull) return SCE_PNG_DEC_ERROR_UNSUPPORTED_DATA;
    } else if (outputSize >= 0x80000000ull || outputSize > param.image_mem_size) {
        return SCE_PNG_DEC_ERROR_INVALID_PARAM;
    }
    const std::uint64_t alignedWidth = (static_cast<std::uint64_t>(header->width) + 7u) & ~std::uint64_t{7u};
    const std::uint64_t alignedMaxWidth = (static_cast<std::uint64_t>(context.maxImageWidth) + 7u) & ~std::uint64_t{7u};
    if (alignedWidth > alignedMaxWidth) return SCE_PNG_DEC_ERROR_INVALID_WORK_MEMORY;
    if (header->bitDepth > (8u << (context.attribute & 31u))) return SCE_PNG_DEC_ERROR_INVALID_WORK_MEMORY;

    const auto dimensions = packedDimensions ? static_cast<std::int32_t>(header->width << 16 | header->height) : 0;
    if (indexed) {
        if (header->colorType != Decoder::Png::ColorType::Palette) return SCE_PNG_DEC_ERROR_INVALID_PARAM;
        const auto result = decodeIndexedImage(png, *header, param.image_mem_addr, static_cast<std::size_t>(pitch));
        if (result != 0) return result;
        return scan.imageResult != 0 ? scan.imageResult : dimensions;
    }

    if (!header->interlaced) {
        const auto result = decodeImageRows(scan, *header, param, static_cast<std::size_t>(pitch));
        return result != 0 ? result : dimensions;
    }
    const std::optional<Decoder::Png::Image> image = Decoder::Png::Decode(png);
    if (!image) return SCE_PNG_DEC_ERROR_DECODE_ERROR;
    if (image->width != header->width || image->height != header->height) return SCE_PNG_DEC_ERROR_DECODE_ERROR;

    const bool swapRedBlue = param.pixel_format == PIXEL_FORMAT_B8G8R8A8;
    const bool fillAlpha = !hasAlpha(*header);
    const auto alpha = static_cast<std::uint8_t>(param.alpha_value);
    auto* output = static_cast<std::uint8_t*>(param.image_mem_addr);
    const auto rowStride = static_cast<std::size_t>(rowSize);
    const auto pitchStride = static_cast<std::size_t>(pitch);
    if (!swapRedBlue && !fillAlpha) {
        for (std::uint32_t y = 0; y < image->height; ++y) {
            if (!CopyOutPreservingErrno(output + y * pitchStride, image->pixels.data() + y * rowStride, rowStride)) {
                return SCE_PNG_DEC_ERROR_INVALID_ADDR;
            }
        }
    } else if (swapRedBlue && fillAlpha) {
        if (const auto copyResult = copyConvertedDecodedRows<true, true>(*image, output, rowStride, pitchStride, alpha); copyResult != 0) {
            return copyResult;
        }
    } else if (swapRedBlue) {
        if (const auto copyResult = copyConvertedDecodedRows<true, false>(*image, output, rowStride, pitchStride, alpha); copyResult != 0) {
            return copyResult;
        }
    } else {
        if (const auto copyResult = copyConvertedDecodedRows<false, true>(*image, output, rowStride, pitchStride, alpha); copyResult != 0) {
            return copyResult;
        }
    }

    if (scan.imageResult != 0) return scan.imageResult;
    return dimensions;
}

} // namespace

extern "C" {

int32_t APS5_VABI scePngDecCreate(const PngDecCreateParam* param, void* memoryAddress, uint32_t memorySize, void** handle) {
    PngDecCreateParam localParam{};
    const std::int32_t result = validateCreateParam(param, &localParam);
    if (result != 0) return result;
    if (!memoryAddress) return SCE_PNG_DEC_ERROR_INVALID_ADDR;
    if (memorySize < requiredMemory(localParam)) return SCE_PNG_DEC_ERROR_INVALID_SIZE;
    if (!handle) return SCE_PNG_DEC_ERROR_INVALID_ADDR;
    const auto address = reinterpret_cast<std::uintptr_t>(memoryAddress);
    if (address > UINTPTR_MAX - (HANDLE_ALIGNMENT - 1)) return SCE_PNG_DEC_ERROR_INVALID_ADDR;
    const std::uintptr_t aligned = (address + HANDLE_ALIGNMENT - 1) & ~(HANDLE_ALIGNMENT - 1);
    auto* context = reinterpret_cast<Context*>(aligned);
    if (!GuestWritable_nid_no_patch(handle, sizeof(void*)) || !GuestWritable_nid_no_patch(context, sizeof(Context))) {
        return SCE_PNG_DEC_ERROR_INVALID_ADDR;
    }
    Context prevContext{};
    const bool hadPrevContext = CopyInPreservingErrno(&prevContext, context, sizeof(prevContext));
    Context localContext{};
    localContext.self = context;
    localContext.size = sizeof(PngDecCreateParam);
    localContext.attribute = localParam.attribute;
    localContext.maxImageWidth = (localParam.max_image_width + 7u) & ~7u;
    localContext.memorySize = requiredMemory(localParam) - 144u;
    const auto rollbackContext = [context, hadPrevContext, &prevContext] {
        const Context& restore = hadPrevContext ? prevContext : Context{};
        if (!CopyOutPreservingErrno(context, &restore, sizeof(restore)) || !hadPrevContext) {
            forgetStream(context);
        }
    };
    if (!CopyOutPreservingErrno(context, &localContext, sizeof(localContext))) {
        rollbackContext();
        return SCE_PNG_DEC_ERROR_INVALID_ADDR;
    }
    if (!CopyOutPreservingErrno(handle, &context, sizeof(context))) {
        rollbackContext();
        return SCE_PNG_DEC_ERROR_INVALID_ADDR;
    }
    forgetStream(context);
    return 0;
}

int32_t APS5_VABI scePngDecDecode(void* handle, const PngDecDecodeParam* param, PngDecImageInfo* imageInfo) {
    Context localContext{};
    if (!toContext(handle, &localContext)) return SCE_PNG_DEC_ERROR_INVALID_HANDLE;
    if (!param) return SCE_PNG_DEC_ERROR_INVALID_ADDR;
    PngDecDecodeParam localParam{};
    if (!CopyInPreservingErrno(&localParam, param, sizeof(localParam))) return SCE_PNG_DEC_ERROR_INVALID_ADDR;
    if (!localParam.png_mem_addr || !localParam.image_mem_addr || (reinterpret_cast<std::uintptr_t>(localParam.image_mem_addr) & 3u) != 0) return SCE_PNG_DEC_ERROR_INVALID_ADDR;
    if (localParam.png_mem_size == 0 || localParam.image_mem_size == 0) return SCE_PNG_DEC_ERROR_INVALID_SIZE;
    if (localParam.pixel_format != PIXEL_FORMAT_R8G8B8A8 && localParam.pixel_format != PIXEL_FORMAT_B8G8R8A8
        && localParam.pixel_format != PIXEL_FORMAT_CLUT) return SCE_PNG_DEC_ERROR_INVALID_PARAM;
    if (localParam.alpha_value > 0xFF) return SCE_PNG_DEC_ERROR_INVALID_PARAM;

    try {
        if (!ReadablePreservingErrno(localParam.png_mem_addr, localParam.png_mem_size)) return SCE_PNG_DEC_ERROR_INVALID_ADDR;
        const auto pngBytes = std::make_unique_for_overwrite<std::uint8_t[]>(localParam.png_mem_size);
        if (!CopyInPreservingErrno(pngBytes.get(), localParam.png_mem_addr, localParam.png_mem_size)) return SCE_PNG_DEC_ERROR_INVALID_ADDR;
        return decodePngBytes(localContext, localParam, std::span<const std::uint8_t>(pngBytes.get(), localParam.png_mem_size), imageInfo);
    } catch (const std::bad_alloc&) {
        return SCE_PNG_DEC_ERROR_DECODE_ERROR;
    } catch (const std::runtime_error&) {
        return SCE_PNG_DEC_ERROR_DECODE_ERROR;
    }
}

int32_t APS5_VABI scePngDecDelete(void* handle) {
    Context* context = toContext(handle);
    if (!context) return SCE_PNG_DEC_ERROR_INVALID_HANDLE;
    Context cleared{};
    if (!CopyOutPreservingErrno(context, &cleared, sizeof(cleared))) return SCE_PNG_DEC_ERROR_INVALID_ADDR;
    forgetStream(context);
    return 0;
}

int32_t APS5_VABI scePngDecParseHeader(const PngDecParseParam* param, PngDecImageInfo* imageInfo) {
    if (!param) return SCE_PNG_DEC_ERROR_INVALID_ADDR;
    PngDecParseParam localParam{};
    if (!CopyInPreservingErrno(&localParam, param, sizeof(localParam))) return SCE_PNG_DEC_ERROR_INVALID_ADDR;
    if (!localParam.png_mem_addr) return SCE_PNG_DEC_ERROR_INVALID_ADDR;
    if (localParam.png_mem_size == 0) return SCE_PNG_DEC_ERROR_INVALID_SIZE;
    if (localParam.reserved0 != 0) return SCE_PNG_DEC_ERROR_INVALID_PARAM;
    if (!imageInfo) return SCE_PNG_DEC_ERROR_INVALID_ADDR;
    try {
        if (!ReadablePreservingErrno(localParam.png_mem_addr, localParam.png_mem_size)) return SCE_PNG_DEC_ERROR_INVALID_ADDR;
        std::vector<std::uint8_t> pngBytes(localParam.png_mem_size);
        if (!CopyInPreservingErrno(pngBytes.data(), localParam.png_mem_addr, pngBytes.size())) return SCE_PNG_DEC_ERROR_INVALID_ADDR;
        const ChunkScan scan = scanChunks(pngBytes);
        if (scan.headerResult != 0) return scan.headerResult;
        const std::optional<Decoder::Png::Header> header = Decoder::Png::ParseHeader(scan.png);
        if (!header) return SCE_PNG_DEC_ERROR_INVALID_DATA;
        PngDecImageInfo localInfo{};
        fillImageInfo(*header, &localInfo);
        if (!CopyOutPreservingErrno(imageInfo, &localInfo, sizeof(localInfo))) return SCE_PNG_DEC_ERROR_INVALID_ADDR;
        return 0;
    } catch (const std::bad_alloc&) {
        return SCE_PNG_DEC_ERROR_DECODE_ERROR;
    } catch (const std::runtime_error&) {
        return SCE_PNG_DEC_ERROR_DECODE_ERROR;
    }
}

int32_t APS5_VABI scePngDecQueryMemorySize(const PngDecCreateParam* param) {
    PngDecCreateParam localParam{};
    const std::int32_t result = validateCreateParam(param, &localParam);
    if (result != 0) return result;
    return static_cast<std::int32_t>(requiredMemory(localParam));
}

int32_t APS5_VABI scePngDecDecodeWithInputControl(void* handle, const PngDecInputControlParam* param, PngDecImageInfo* imageInfo) {
    Context localContext{};
    const Context* context = toContext(handle, &localContext);
    if (!context) return SCE_PNG_DEC_ERROR_INVALID_HANDLE;
    if (!param) return SCE_PNG_DEC_ERROR_INVALID_ADDR;
    PngDecInputControlParam localParam{};
    if (!CopyInPreservingErrno(&localParam, param, sizeof(localParam))) return SCE_PNG_DEC_ERROR_INVALID_ADDR;
    if (!localParam.input) return SCE_PNG_DEC_ERROR_INVALID_ADDR;
    if (localParam.reserved != 0) return SCE_PNG_DEC_ERROR_INVALID_PARAM;
    if (localParam.operation == 0x10) {
        if (!imageInfo) return SCE_PNG_DEC_ERROR_INVALID_ADDR;
        auto stream = std::make_shared<InputStream>();
        stream->input = localParam.input;
        stream->argument = localParam.input_argument;
        stream->busy = true;
        {
            std::lock_guard lock(streamMutex);
            const auto found = streams.find(context);
            if (found != streams.end()) {
                if (found->second->busy.load()) throw std::runtime_error(BUSY_STREAM_ERROR);
                found->second = stream;
            } else {
                streams.emplace(context, stream);
            }
        }
        const StreamUse use(stream);
        struct ParseCleanup {
            const Context* context;
            std::shared_ptr<InputStream> stream;
            bool active = true;
            ~ParseCleanup() {
                if (!active) return;
                std::lock_guard lock(streamMutex);
                const auto found = streams.find(context);
                if (found != streams.end() && found->second == stream) streams.erase(found);
            }
        } cleanup{context, stream};
        while (!headerAvailable(*stream) && stream->status == 0) pull(*stream, PARSE_BLOCK_SIZE, true);
        if (stream->status < 0) return stream->status;
        const ChunkScan scan = scanChunks(stream->data);
        if (scan.headerResult != 0) return SCE_PNG_DEC_ERROR_INVALID_DATA;
        const std::optional<Decoder::Png::Header> header = Decoder::Png::ParseHeader(scan.png);
        if (!header) return SCE_PNG_DEC_ERROR_INVALID_DATA;
        PngDecImageInfo localInfo{};
        fillImageInfo(*header, &localInfo);
        if (!CopyOutPreservingErrno(imageInfo, &localInfo, sizeof(localInfo))) return SCE_PNG_DEC_ERROR_INVALID_ADDR;
        cleanup.active = false;
        return 0;
    }
    if (localParam.operation != 0x20) return SCE_PNG_DEC_ERROR_INVALID_PARAM;
    if (!localParam.image_mem_addr || (reinterpret_cast<std::uintptr_t>(localParam.image_mem_addr) & 3u) != 0) return SCE_PNG_DEC_ERROR_INVALID_ADDR;
    if (localParam.image_mem_size == 0) return SCE_PNG_DEC_ERROR_INVALID_SIZE;
    if (localParam.pixel_format != PIXEL_FORMAT_R8G8B8A8 && localParam.pixel_format != PIXEL_FORMAT_B8G8R8A8
        && localParam.pixel_format != PIXEL_FORMAT_CLUT) return SCE_PNG_DEC_ERROR_INVALID_PARAM;
    if (localParam.alpha_value > 0xFF) return SCE_PNG_DEC_ERROR_INVALID_PARAM;
    const std::shared_ptr<InputStream> stream = acquireStream(context);
    if (!stream) throw std::runtime_error("scePngDecDecodeWithInputControl: decoding without a parsed header is not implemented");
    const StreamUse use(stream);
    if ((*use).status < 0) return (*use).status;
    (*use).input = localParam.input;
    (*use).argument = localParam.input_argument;
    pullImage(*use);
    if ((*use).status < 0) {
        if ((*use).chunkSize == 0) return std::exchange((*use).status, 0);
        return (*use).status;
    }
    if ((*use).data.empty()) return SCE_PNG_DEC_ERROR_INVALID_SIZE;
    PngDecDecodeParam decode{};
    decode.image_mem_addr = localParam.image_mem_addr;
    decode.image_mem_size = localParam.image_mem_size;
    decode.pixel_format = localParam.pixel_format;
    decode.alpha_value = localParam.alpha_value;
    decode.image_pitch = localParam.image_pitch;
    return decodePngBytes(localContext, decode, (*use).data, imageInfo);
}

}
