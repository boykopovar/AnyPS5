#include "Decoder/Png.hpp"

#include <algorithm>
#include <array>
#include <climits>
#include <cstddef>
#include <cstdlib>
#include <limits>
#include <memory>
#include <stdexcept>
#include "zlib.h"

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#include "stb_image.h"

namespace Decoder::Png {

namespace {

constexpr std::array<std::uint8_t, 8> SIGNATURE = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};
constexpr std::size_t CHUNK_OVERHEAD = 12;
constexpr std::size_t IHDR_SIZE = 13;
constexpr std::uint32_t MAX_DIMENSION = 0x7FFFFFFF;
constexpr std::uint8_t FILTER_TYPE_COUNT = 5;
constexpr std::size_t FILTER_COST_BLOCK = 128;
constexpr std::array<std::uint8_t, 5> COLOR_TYPE_BY_CHANNELS = {0, 0, 4, 2, 6};

std::uint32_t readBigEndian32(const std::uint8_t* bytes) {
    return static_cast<std::uint32_t>(bytes[0]) << 24 | static_cast<std::uint32_t>(bytes[1]) << 16
        | static_cast<std::uint32_t>(bytes[2]) << 8 | static_cast<std::uint32_t>(bytes[3]);
}

bool isChunkType(const std::uint8_t* bytes, const char* type) {
    return std::equal(bytes, bytes + 4, type);
}

std::optional<std::uint16_t> readGrayscaleTransparencyKey(std::span<const std::uint8_t> png) {
    std::size_t offset = SIGNATURE.size();
    if (png.size() < offset || !std::equal(SIGNATURE.begin(), SIGNATURE.end(), png.begin())) return std::nullopt;
    std::optional<std::uint16_t> key;
    while (png.size() - offset >= CHUNK_OVERHEAD) {
        const std::uint32_t length = readBigEndian32(&png[offset]);
        const std::uint8_t* type = &png[offset + 4];
        if (length > png.size() - offset - CHUNK_OVERHEAD) return std::nullopt;
        if (isChunkType(type, "tRNS")) {
            if (length != 2) return std::nullopt;
            key = static_cast<std::uint16_t>(png[offset + 8] << 8 | png[offset + 9]);
        }
        if (isChunkType(type, "IDAT") || isChunkType(type, "IEND")) return key;
        offset += CHUNK_OVERHEAD + length;
    }
    return std::nullopt;
}

void repairGrayscaleTransparency(const Header& header, std::span<const std::uint8_t> png, Image& image) {
    if (header.colorType != ColorType::Grayscale || !header.hasTransparency) return;
    if (header.bitDepth != 1 && header.bitDepth != 2 && header.bitDepth != 4) return;
    const std::optional<std::uint16_t> key = readGrayscaleTransparencyKey(png);
    if (!key.has_value()) return;
    const std::uint16_t mask = static_cast<std::uint16_t>((1u << header.bitDepth) - 1);
    if ((*key & 0xFF) == (*key & mask)) return;
    const std::uint8_t transparent = static_cast<std::uint8_t>((*key & mask) * (255u / mask));
    for (std::size_t offset = 3; offset < image.pixels.size(); offset += 4) {
        image.pixels[offset] = static_cast<std::uint8_t>(image.pixels[offset - 3] == transparent ? 0 : 255);
    }
}

bool isValidFormat(std::uint8_t bitDepth, std::uint8_t colorType) {
    switch (colorType) {
    case 0:
        return bitDepth == 1 || bitDepth == 2 || bitDepth == 4 || bitDepth == 8 || bitDepth == 16;
    case 3:
        return bitDepth == 1 || bitDepth == 2 || bitDepth == 4 || bitDepth == 8;
    case 2:
    case 4:
    case 6:
        return bitDepth == 8 || bitDepth == 16;
    default:
        return false;
    }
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

std::uint32_t chunkCrc(std::span<const std::uint8_t> typeAndData) {
    return static_cast<std::uint32_t>(crc32_z(0u, typeAndData.data(), typeAndData.size()));
}

void appendChunk(std::vector<std::uint8_t>& output, const char* type, std::span<const std::uint8_t> data) {
    appendBigEndian32(output, static_cast<std::uint32_t>(data.size()));
    const std::size_t checkedFrom = output.size();
    output.insert(output.end(), type, type + 4);
    output.insert(output.end(), data.begin(), data.end());
    const auto crc = chunkCrc(std::span(output).subspan(checkedFrom));
    appendBigEndian32(output, crc);
}

std::uint8_t byteCost(std::uint8_t value) {
    const auto negated = static_cast<std::uint8_t>(0u - value);
    return value < negated ? value : negated;
}

int paethPredictor(int left, int up, int upLeft) {
    const int dLeft = up - upLeft;
    const int dUp = left - upLeft;
    const int pa = std::abs(dLeft);
    const int pb = std::abs(dUp);
    const int pc = std::abs(dLeft + dUp);
    if (pa <= pb && pa <= pc) return left;
    return pb <= pc ? up : upLeft;
}

std::uint8_t singleFilterType(std::uint8_t filters) {
    for (std::uint8_t filterType = 0; filterType < FILTER_TYPE_COUNT; ++filterType) {
        if ((filters & (1u << filterType)) != 0) return filterType;
    }
    return 0;
}

void writeFilterRow(const std::uint8_t* row, const std::uint8_t* previousRow, std::size_t rowSize, std::size_t pixelSize,
                    std::uint8_t filterType, std::uint8_t* dst) {
    const std::size_t prefix = std::min<std::size_t>(pixelSize, rowSize);
    switch (filterType) {
    case 0:
        std::copy_n(row, rowSize, dst);
        return;
    case 1:
        std::copy_n(row, prefix, dst);
        for (std::size_t i = prefix; i < rowSize; ++i) {
            dst[i] = static_cast<std::uint8_t>(row[i] - row[i - pixelSize]);
        }
        return;
    case 2:
        if (!previousRow) {
            std::copy_n(row, rowSize, dst);
            return;
        }
        for (std::size_t i = 0; i < rowSize; ++i) {
            dst[i] = static_cast<std::uint8_t>(row[i] - previousRow[i]);
        }
        return;
    case 3:
        if (!previousRow) {
            std::copy_n(row, prefix, dst);
            for (std::size_t i = prefix; i < rowSize; ++i) {
                dst[i] = static_cast<std::uint8_t>(row[i] - (row[i - pixelSize] >> 1));
            }
            return;
        }
        for (std::size_t i = 0; i < prefix; ++i) {
            dst[i] = static_cast<std::uint8_t>(row[i] - (previousRow[i] >> 1));
        }
        for (std::size_t i = prefix; i < rowSize; ++i) {
            dst[i] = static_cast<std::uint8_t>(row[i] - ((static_cast<unsigned>(row[i - pixelSize]) + previousRow[i]) >> 1));
        }
        return;
    case 4:
        if (!previousRow) {
            std::copy_n(row, prefix, dst);
            for (std::size_t i = prefix; i < rowSize; ++i) {
                dst[i] = static_cast<std::uint8_t>(row[i] - row[i - pixelSize]);
            }
            return;
        }
        for (std::size_t i = 0; i < prefix; ++i) {
            dst[i] = static_cast<std::uint8_t>(row[i] - previousRow[i]);
        }
        for (std::size_t i = prefix; i < rowSize; ++i) {
            dst[i] = static_cast<std::uint8_t>(row[i] - paethPredictor(row[i - pixelSize], previousRow[i], previousRow[i - pixelSize]));
        }
        return;
    default:
        return;
    }
}

template<typename ComputeRange>
std::uint64_t accumulateBlocked(std::size_t start, std::size_t end, std::uint64_t initialCost, std::uint64_t bestCost,
                                ComputeRange&& computeRange) {
    std::uint64_t cost = initialCost;
    if (cost >= bestCost) return UINT64_MAX;
    for (std::size_t blockStart = start; blockStart < end; blockStart += FILTER_COST_BLOCK) {
        const std::size_t blockEnd = std::min(blockStart + FILTER_COST_BLOCK, end);
        cost += computeRange(blockStart, blockEnd);
        if (cost >= bestCost) return UINT64_MAX;
    }
    return cost;
}

std::uint64_t filterRowWithCost(const std::uint8_t* row, const std::uint8_t* previousRow, std::size_t rowSize,
                                std::size_t pixelSize, std::uint8_t filterType, std::uint8_t* dst,
                                std::uint64_t bestCost) {
    const std::size_t prefix = std::min<std::size_t>(pixelSize, rowSize);
    auto scoreCopyRange = [&](std::size_t start, std::size_t end) {
        std::uint64_t sum = 0;
        for (std::size_t i = start; i < end; ++i) {
            const std::uint8_t value = row[i];
            dst[i] = value;
            sum += byteCost(value);
        }
        return sum;
    };
    auto scoreSubTail = [&](std::size_t start, std::size_t end) {
        std::uint64_t sum = 0;
        for (std::size_t i = start; i < end; ++i) {
            const auto value = static_cast<std::uint8_t>(row[i] - row[i - pixelSize]);
            dst[i] = value;
            sum += byteCost(value);
        }
        return sum;
    };
    auto scoreUpRange = [&](std::size_t start, std::size_t end) {
        std::uint64_t sum = 0;
        for (std::size_t i = start; i < end; ++i) {
            const auto value = static_cast<std::uint8_t>(row[i] - previousRow[i]);
            dst[i] = value;
            sum += byteCost(value);
        }
        return sum;
    };
    switch (filterType) {
    case 0:
        return accumulateBlocked(0, rowSize, 0, bestCost, scoreCopyRange);
    case 1:
        return accumulateBlocked(prefix, rowSize, scoreCopyRange(0, prefix), bestCost, scoreSubTail);
    case 2:
        if (!previousRow) return accumulateBlocked(0, rowSize, 0, bestCost, scoreCopyRange);
        return accumulateBlocked(0, rowSize, 0, bestCost, scoreUpRange);
    case 3:
        if (!previousRow) {
            return accumulateBlocked(prefix, rowSize, scoreCopyRange(0, prefix), bestCost, [&](std::size_t start, std::size_t end) {
                std::uint64_t sum = 0;
                for (std::size_t i = start; i < end; ++i) {
                    const auto value = static_cast<std::uint8_t>(row[i] - (row[i - pixelSize] >> 1));
                    dst[i] = value;
                    sum += byteCost(value);
                }
                return sum;
            });
        }
        {
            std::uint64_t prefixCost = 0;
            for (std::size_t i = 0; i < prefix; ++i) {
                const auto value = static_cast<std::uint8_t>(row[i] - (previousRow[i] >> 1));
                dst[i] = value;
                prefixCost += byteCost(value);
            }
            return accumulateBlocked(prefix, rowSize, prefixCost, bestCost, [&](std::size_t start, std::size_t end) {
                std::uint64_t sum = 0;
                for (std::size_t i = start; i < end; ++i) {
                    const auto value = static_cast<std::uint8_t>(row[i] - ((static_cast<unsigned>(row[i - pixelSize]) + previousRow[i]) >> 1));
                    dst[i] = value;
                    sum += byteCost(value);
                }
                return sum;
            });
        }
    case 4:
        if (!previousRow) {
            return accumulateBlocked(prefix, rowSize, scoreCopyRange(0, prefix), bestCost, scoreSubTail);
        }
        return accumulateBlocked(prefix, rowSize, scoreUpRange(0, prefix), bestCost, [&](std::size_t start, std::size_t end) {
            std::uint64_t sum = 0;
            for (std::size_t i = start; i < end; ++i) {
                const auto value = static_cast<std::uint8_t>(
                    row[i] - paethPredictor(row[i - pixelSize], previousRow[i], previousRow[i - pixelSize]));
                dst[i] = value;
                sum += byteCost(value);
            }
            return sum;
        });
    default:
        return UINT64_MAX;
    }
}

}  // namespace

std::optional<Header> ParseHeader(std::span<const std::uint8_t> png) {
    const std::size_t firstChunk = SIGNATURE.size();
    if (png.size() < firstChunk + CHUNK_OVERHEAD + IHDR_SIZE) return std::nullopt;
    if (!std::equal(SIGNATURE.begin(), SIGNATURE.end(), png.begin())) return std::nullopt;
    if (readBigEndian32(&png[firstChunk]) != IHDR_SIZE || !isChunkType(&png[firstChunk + 4], "IHDR")) return std::nullopt;

    const std::uint8_t* ihdr = &png[firstChunk + 8];
    Header header{};
    header.width = readBigEndian32(ihdr);
    header.height = readBigEndian32(ihdr + 4);
    header.bitDepth = ihdr[8];
    header.colorType = static_cast<ColorType>(ihdr[9]);
    header.interlaced = ihdr[12] == 1;
    if (header.width == 0 || header.height == 0 || header.width > MAX_DIMENSION || header.height > MAX_DIMENSION) return std::nullopt;
    if (!isValidFormat(ihdr[8], ihdr[9]) || ihdr[10] != 0 || ihdr[11] != 0 || ihdr[12] > 1) return std::nullopt;

    std::size_t offset = firstChunk + CHUNK_OVERHEAD + IHDR_SIZE;
    while (png.size() - offset >= CHUNK_OVERHEAD) {
        const std::uint32_t length = readBigEndian32(&png[offset]);
        const std::uint8_t* type = &png[offset + 4];
        if (length > png.size() - offset - CHUNK_OVERHEAD) break;
        if (isChunkType(type, "tRNS")) header.hasTransparency = true;
        if (isChunkType(type, "tRNS") || isChunkType(type, "IDAT") || isChunkType(type, "IEND")) break;
        offset += CHUNK_OVERHEAD + length;
    }
    return header;
}

std::optional<Image> Decode(std::span<const std::uint8_t> png) {
    if (png.empty() || png.size() > INT_MAX) return std::nullopt;

    int width = 0;
    int height = 0;
    int channels = 0;
    const std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> decoded(
        stbi_load_from_memory(png.data(), static_cast<int>(png.size()), &width, &height, &channels, 4), stbi_image_free);
    if (!decoded) return std::nullopt;

    Image image{static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height), {}};
    image.pixels.assign(decoded.get(), decoded.get() + static_cast<std::size_t>(image.width) * image.height * 4);
    const std::optional<Header> header = ParseHeader(png);
    if (header.has_value()) repairGrayscaleTransparency(*header, png, image);
    return image;
}

std::vector<std::uint16_t> DecodeRgba16(std::span<const std::uint8_t> png) {
    if (png.empty() || png.size() > INT_MAX) return {};
    const auto header = ParseHeader(png);
    if (!header || header->bitDepth != 16) return {};
    int width = 0;
    int height = 0;
    const std::unique_ptr<stbi_us, decltype(&stbi_image_free)> decoded(
        stbi_load_16_from_memory(png.data(), static_cast<int>(png.size()), &width, &height, nullptr, 4),
        stbi_image_free);
    if (!decoded || width != static_cast<int>(header->width) || height != static_cast<int>(header->height)) return {};
    return {decoded.get(), decoded.get() + static_cast<std::size_t>(width) * height * 4};
}

bool CheckChunkCrc(std::span<const std::uint8_t> typeAndData, std::uint32_t expected) {
    return chunkCrc(typeAndData) == expected;
}

std::vector<std::uint8_t> Encode(std::span<const std::uint8_t> pixels, std::uint32_t width, std::uint32_t height,
                                 std::uint32_t channels, EncodeOptions options) {
    if (channels < 1 || channels > 4) throw std::invalid_argument("Png::Encode: channels must be 1-4");
    if (options.compressionLevel < 0 || options.compressionLevel > 9 || options.filters == 0 || (options.filters & ~FILTER_ALL) != 0) {
        throw std::invalid_argument("Png::Encode: unsupported options");
    }
    if (options.bitDepth != 8 && options.bitDepth != 16)
        throw std::invalid_argument("Png::Encode: unsupported sample depth");
    if (options.bt2100Pq && channels < 3) throw std::invalid_argument("Png::Encode: BT.2100 PQ requires RGB samples");
    const std::uint32_t pixelSize = channels * (options.bitDepth / 8);
    const std::uint64_t rowSize = static_cast<std::uint64_t>(width) * pixelSize;
    if (width == 0 || height == 0 || rowSize > INT_MAX || (rowSize + 1) * height > INT_MAX) {
        throw std::invalid_argument("Png::Encode: unsupported image size");
    }
    const std::size_t rowSizeBytes = static_cast<std::size_t>(rowSize);
    const std::size_t rowStride = options.rowStride == 0 ? rowSizeBytes : options.rowStride;
    if (rowStride < rowSizeBytes ||
        (height > 1 && rowStride > (std::numeric_limits<std::size_t>::max() - rowSizeBytes) / (height - 1))) {
        throw std::invalid_argument("Png::Encode: input row stride is too small or overflows");
    }
    const std::size_t inputSize = rowStride * (height - 1) + rowSizeBytes;
    if (pixels.size() < inputSize) {
        throw std::invalid_argument("Png::Encode: pixel buffer is too small");
    }

    const std::size_t filteredSize = static_cast<std::size_t>((rowSize + 1) * height);
    const auto filtered = std::make_unique_for_overwrite<std::uint8_t[]>(filteredSize);
    if ((options.filters & (options.filters - 1u)) == 0) {
        const std::uint8_t filterType = singleFilterType(options.filters);
        for (std::uint32_t y = 0; y < height; ++y) {
            const std::uint8_t* row = pixels.data() + rowStride * y;
            const std::uint8_t* previousRow = y == 0 ? nullptr : row - rowStride;
            std::uint8_t* filteredRow = filtered.get() + (rowSize + 1) * y;
            filteredRow[0] = filterType;
            writeFilterRow(row, previousRow, rowSize, pixelSize, filterType, filteredRow + 1);
        }
    } else {
        const auto candidate = std::make_unique_for_overwrite<std::uint8_t[]>(static_cast<std::size_t>(rowSize));
        for (std::uint32_t y = 0; y < height; ++y) {
            const std::uint8_t* row = pixels.data() + rowStride * y;
            const std::uint8_t* previousRow = y == 0 ? nullptr : row - rowStride;
            std::uint8_t* filteredRow = filtered.get() + (rowSize + 1) * y;
            std::uint64_t bestCost = UINT64_MAX;
            for (std::uint8_t filterType = 0; filterType < FILTER_TYPE_COUNT; ++filterType) {
                if ((options.filters & (1u << filterType)) == 0) continue;
                std::uint8_t* target = bestCost == UINT64_MAX ? filteredRow + 1 : candidate.get();
                const std::uint64_t cost = filterRowWithCost(row, previousRow, rowSize, pixelSize, filterType, target, bestCost);
                if (cost >= bestCost) continue;
                bestCost = cost;
                filteredRow[0] = filterType;
                if (target != filteredRow + 1) std::copy_n(candidate.get(), static_cast<std::size_t>(rowSize), filteredRow + 1);
            }
        }
    }

    const auto inputSize = static_cast<uLong>(filteredSize);
    uLongf compressedSize = compressBound(inputSize);
    const auto compressed = std::make_unique_for_overwrite<std::uint8_t[]>(compressedSize);
    if (compress2(compressed.get(), &compressedSize, filtered.get(), inputSize, options.compressionLevel) != Z_OK) {
        throw std::runtime_error("Png::Encode: encoding failed");
    }
    if (compressedSize > INT_MAX) throw std::runtime_error("Png::Encode: PNG chunk is too large");

    const std::array<std::uint8_t, IHDR_SIZE> header = {
        static_cast<std::uint8_t>(width >> 24),
        static_cast<std::uint8_t>(width >> 16),
        static_cast<std::uint8_t>(width >> 8),
        static_cast<std::uint8_t>(width),
        static_cast<std::uint8_t>(height >> 24),
        static_cast<std::uint8_t>(height >> 16),
        static_cast<std::uint8_t>(height >> 8),
        static_cast<std::uint8_t>(height),
        options.bitDepth,
        COLOR_TYPE_BY_CHANNELS[channels],
        0,
        0,
        0,
    };

    const std::size_t bkgdSize = options.whiteBackground ? (CHUNK_OVERHEAD + (channels < 3 ? 2u : 6u)) : 0u;
    std::vector<std::uint8_t> output;
    output.reserve(SIGNATURE.size() + 3 * CHUNK_OVERHEAD + IHDR_SIZE + bkgdSize + static_cast<std::size_t>(compressedSize));
    output.insert(output.end(), SIGNATURE.begin(), SIGNATURE.end());
    appendChunk(output, "IHDR", header);
    if (options.bt2100Pq) {
        constexpr std::array<std::uint8_t, 4> bt2100Pq{9, 16, 0, 1};
        appendChunk(output, "cICP", bt2100Pq);
    }
    if (options.whiteBackground) {
        const auto high = static_cast<std::uint8_t>(options.bitDepth == 16 ? 255 : 0);
        const std::array<std::uint8_t, 6> background{high, 255, high, 255, high, 255};
        appendChunk(output, "bKGD", std::span(background).first(channels < 3 ? 2 : 6));
    }
    appendChunk(output, "IDAT", std::span<const std::uint8_t>(compressed.get(), static_cast<std::size_t>(compressedSize)));
    appendChunk(output, "IEND", {});
    return output;
}

}  // namespace Decoder::Png
