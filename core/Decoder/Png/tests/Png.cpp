#include "Decoder/Png.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <source_location>
#include <stdexcept>
#include <utility>
#include <vector>

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#include "stb_image.h"

static void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "%s:%u: PNG assertion failed\n", location.file_name(), location.line());
    std::abort();
}

template<typename TFunction>
static bool ThrowsInvalidArgument(TFunction function) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

static const std::uint8_t PALETTE_TRNS[] = {
    0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52,
    0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x02, 0x02, 0x03, 0x00, 0x00, 0x00, 0x0F, 0xD8, 0xE5,
    0xB7, 0x00, 0x00, 0x00, 0x0C, 0x50, 0x4C, 0x54, 0x45, 0xFF, 0x00, 0x00, 0x00, 0xFF, 0x00, 0x00,
    0x00, 0xFF, 0xFF, 0xFF, 0x00, 0xD6, 0x02, 0x8F, 0x7B, 0x00, 0x00, 0x00, 0x04, 0x74, 0x52, 0x4E,
    0x53, 0xFF, 0x00, 0xFF, 0x80, 0x13, 0x0A, 0x1E, 0x39, 0x00, 0x00, 0x00, 0x0C, 0x49, 0x44, 0x41,
    0x54, 0x78, 0x9C, 0x63, 0x10, 0x60, 0xD8, 0x00, 0x00, 0x00, 0xE4, 0x00, 0xC1, 0x27, 0xA8, 0xE8,
    0x57, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82,
};

static const std::uint8_t GRAY16[] = {
    0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52,
    0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x01, 0x10, 0x00, 0x00, 0x00, 0x00, 0x81, 0xD9, 0xFC,
    0x15, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9C, 0x63, 0x10, 0x32, 0x59, 0x7D,
    0x16, 0x00, 0x03, 0x0C, 0x01, 0xBF, 0x6E, 0xB9, 0xC6, 0x5D, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45,
    0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82,
};

static const std::uint8_t GRAY1[] = {
    0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52,
    0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0xCB, 0x7B, 0xD2,
    0xEE, 0x00, 0x00, 0x00, 0x0A, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9C, 0x63, 0x88, 0x04, 0x00, 0x00,
    0x5B, 0x00, 0x5A, 0x7C, 0xA5, 0x93, 0x54, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE,
    0x42, 0x60, 0x82,
};

static const std::uint8_t GRAY1_TRNS[] = {
    0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52,
    0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0xDC, 0x59, 0x42,
    0x27, 0x00, 0x00, 0x00, 0x02, 0x74, 0x52, 0x4E, 0x53, 0x00, 0x02, 0x98, 0x9D, 0xAC, 0x14, 0x00,
    0x00, 0x00, 0x0A, 0x49, 0x44, 0x41, 0x54, 0x78, 0xDA, 0x63, 0x70, 0x00, 0x00, 0x00, 0x42, 0x00,
    0x41, 0x84, 0xBF, 0x8E, 0x62, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60,
    0x82,
};

static const std::uint8_t PNG_SIGNATURE[] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};

static void AppendBigEndian32(std::vector<std::uint8_t>& bytes, std::uint32_t value) {
    for (int shift = 24; shift >= 0; shift -= 8) bytes.push_back(static_cast<std::uint8_t>(value >> shift));
}

static std::vector<std::uint8_t> HeaderOnly(std::uint32_t width, std::uint32_t height, std::uint8_t bitDepth,
                                            std::uint8_t colorType, std::uint8_t interlace) {
    std::vector<std::uint8_t> bytes{0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0, 0, 0, 13, 'I', 'H', 'D', 'R'};
    AppendBigEndian32(bytes, width);
    AppendBigEndian32(bytes, height);
    bytes.insert(bytes.end(), {bitDepth, colorType, 0, 0, interlace, 0, 0, 0, 0});
    bytes.insert(bytes.end(), {0, 0, 0, 0, 'I', 'E', 'N', 'D', 0, 0, 0, 0});
    return bytes;
}

static std::uint32_t Crc32(std::span<const std::uint8_t> bytes) {
    std::uint32_t crc = 0xFFFFFFFFu;
    for (const std::uint8_t byte : bytes) {
        crc ^= byte;
        for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ ((crc & 1) != 0 ? 0xEDB88320u : 0u);
    }
    return ~crc;
}

static std::uint32_t Adler32(std::span<const std::uint8_t> bytes) {
    std::uint32_t low = 1;
    std::uint32_t high = 0;
    for (const std::uint8_t byte : bytes) {
        low = (low + byte) % 65521;
        high = (high + low) % 65521;
    }
    return high << 16 | low;
}

static void AppendTestChunk(std::vector<std::uint8_t>& png, const char* type, std::span<const std::uint8_t> data) {
    AppendBigEndian32(png, static_cast<std::uint32_t>(data.size()));
    const std::size_t start = png.size();
    png.insert(png.end(), type, type + 4);
    png.insert(png.end(), data.begin(), data.end());
    AppendBigEndian32(png, Crc32(std::span<const std::uint8_t>(png.data() + start, png.size() - start)));
}

static std::vector<std::uint8_t> InsertChunkBeforeIdat(std::vector<std::uint8_t> png, const char* type,
                                                       std::span<const std::uint8_t> data) {
    std::size_t offset = sizeof(PNG_SIGNATURE);
    while (offset + 12 <= png.size()) {
        const std::size_t length = static_cast<std::size_t>(png[offset]) << 24 | static_cast<std::size_t>(png[offset + 1]) << 16
            | static_cast<std::size_t>(png[offset + 2]) << 8 | png[offset + 3];
        Require(length <= png.size() - offset - 12);
        if (std::equal(png.begin() + static_cast<std::ptrdiff_t>(offset + 4),
                       png.begin() + static_cast<std::ptrdiff_t>(offset + 8), "IDAT")) {
            std::vector<std::uint8_t> chunk;
            AppendTestChunk(chunk, type, data);
            png.insert(png.begin() + static_cast<std::ptrdiff_t>(offset), chunk.begin(), chunk.end());
            return png;
        }
        offset += length + 12;
    }
    std::abort();
}

static std::vector<std::uint8_t> ZlibStore(std::span<const std::uint8_t> bytes) {
    Require(bytes.size() <= 0xFFFF);
    const std::uint16_t length = static_cast<std::uint16_t>(bytes.size());
    const std::uint16_t inverse = static_cast<std::uint16_t>(~length);
    std::vector<std::uint8_t> output{0x78, 0x01, 0x01, static_cast<std::uint8_t>(length), static_cast<std::uint8_t>(length >> 8),
                                     static_cast<std::uint8_t>(inverse), static_cast<std::uint8_t>(inverse >> 8)};
    output.insert(output.end(), bytes.begin(), bytes.end());
    AppendBigEndian32(output, Adler32(bytes));
    return output;
}

static std::vector<std::uint8_t> GrayLowBitPng(std::uint8_t bitDepth, std::span<const std::uint8_t> samples,
                                               std::optional<std::uint16_t> transparency,
                                               std::optional<std::uint16_t> precedingTransparency = std::nullopt) {
    Require(bitDepth == 1 || bitDepth == 2 || bitDepth == 4);
    std::vector<std::uint8_t> rows(1 + (samples.size() * bitDepth + 7) / 8, 0);
    std::size_t bit = 0;
    for (const std::uint8_t sample : samples) {
        Require(sample < (1u << bitDepth));
        rows[1 + bit / 8] |= static_cast<std::uint8_t>(sample << (8 - bitDepth - bit % 8));
        bit += bitDepth;
    }

    std::vector<std::uint8_t> ihdr;
    AppendBigEndian32(ihdr, static_cast<std::uint32_t>(samples.size()));
    AppendBigEndian32(ihdr, 1);
    ihdr.insert(ihdr.end(), {bitDepth, 0, 0, 0, 0});

    std::vector<std::uint8_t> png(PNG_SIGNATURE, PNG_SIGNATURE + sizeof(PNG_SIGNATURE));
    AppendTestChunk(png, "IHDR", ihdr);
    if (precedingTransparency.has_value()) {
        const std::uint8_t key[2] = {static_cast<std::uint8_t>(*precedingTransparency >> 8), static_cast<std::uint8_t>(*precedingTransparency)};
        AppendTestChunk(png, "tRNS", key);
    }
    if (transparency.has_value()) {
        const std::uint8_t key[2] = {static_cast<std::uint8_t>(*transparency >> 8), static_cast<std::uint8_t>(*transparency)};
        AppendTestChunk(png, "tRNS", key);
    }
    AppendTestChunk(png, "IDAT", ZlibStore(rows));
    AppendTestChunk(png, "IEND", std::span<const std::uint8_t>());
    return png;
}

static std::uint8_t GrayScale(std::uint8_t bitDepth) {
    if (bitDepth == 1) return 255;
    if (bitDepth == 2) return 85;
    return 17;
}

static void RequireGrayTransparency(std::uint8_t bitDepth, std::span<const std::uint8_t> samples, std::uint16_t key,
                                    std::uint8_t transparentSample, std::optional<std::uint16_t> precedingKey = std::nullopt) {
    const std::vector<std::uint8_t> png = GrayLowBitPng(bitDepth, samples, key, precedingKey);
    const std::vector<std::uint8_t> original = png;
    const auto header = Decoder::Png::ParseHeader(png);
    Require(header.has_value());
    Require(header->width == static_cast<std::uint32_t>(samples.size()) && header->height == 1 && header->bitDepth == bitDepth);
    Require(header->colorType == Decoder::Png::ColorType::Grayscale && header->hasTransparency);

    const auto image = Decoder::Png::Decode(png);
    Require(image.has_value() && image->pixels.size() == samples.size() * 4);
    const std::uint8_t scale = GrayScale(bitDepth);
    for (std::size_t i = 0; i < samples.size(); ++i) {
        const std::uint8_t gray = static_cast<std::uint8_t>(samples[i] * scale);
        Require(image->pixels[i * 4] == gray && image->pixels[i * 4 + 1] == gray && image->pixels[i * 4 + 2] == gray);
        Require(image->pixels[i * 4 + 3] == (samples[i] == transparentSample ? 0 : 255));
    }
    Require(png == original);
}

static void RequireGrayOpaque(std::uint8_t bitDepth, std::span<const std::uint8_t> samples) {
    const std::vector<std::uint8_t> png = GrayLowBitPng(bitDepth, samples, std::nullopt);
    const std::vector<std::uint8_t> original = png;
    const auto header = Decoder::Png::ParseHeader(png);
    Require(header.has_value() && !header->hasTransparency);
    const auto image = Decoder::Png::Decode(png);
    Require(image.has_value() && image->pixels.size() == samples.size() * 4);
    const std::uint8_t scale = GrayScale(bitDepth);
    for (std::size_t i = 0; i < samples.size(); ++i) {
        const std::uint8_t gray = static_cast<std::uint8_t>(samples[i] * scale);
        Require(image->pixels[i * 4] == gray && image->pixels[i * 4 + 1] == gray && image->pixels[i * 4 + 2] == gray);
        Require(image->pixels[i * 4 + 3] == 255);
    }
    Require(png == original);
}

static void RequireTruncatedTransparency() {
    const std::uint8_t samples[] = {0, 1};
    const std::vector<std::uint8_t> png = GrayLowBitPng(1, samples, 0x0002);
    const std::size_t transparencyOffset = sizeof(PNG_SIGNATURE) + 25;
    const std::vector<std::uint8_t> truncated(png.begin(), png.begin() + transparencyOffset + 9);
    const auto header = Decoder::Png::ParseHeader(truncated);
    Require(header.has_value() && !header->hasTransparency);
    Require(!Decoder::Png::Decode(truncated).has_value());
}

static void RequireRoundTrip(std::uint32_t channels, Decoder::Png::ColorType colorType) {
    constexpr std::uint32_t width = 20;
    constexpr std::uint32_t height = 10;
    std::vector<std::uint8_t> pixels(width * height * channels);
    for (std::size_t i = 0; i < pixels.size(); ++i) pixels[i] = static_cast<std::uint8_t>(i * 37 + 11);

    const std::vector<std::uint8_t> png = Decoder::Png::Encode(pixels, width, height, channels);
    const auto header = Decoder::Png::ParseHeader(png);
    Require(header.has_value());
    Require(header->width == width && header->height == height && header->bitDepth == 8);
    Require(header->colorType == colorType && !header->interlaced && !header->hasTransparency);

    const auto image = Decoder::Png::Decode(png);
    Require(image.has_value());
    Require(image->width == width && image->height == height && image->pixels.size() == width * height * 4);
    for (std::size_t pixel = 0; pixel < width * height; ++pixel) {
        const std::uint8_t* in = &pixels[pixel * channels];
        const std::uint8_t* out = &image->pixels[pixel * 4];
        const bool gray = channels <= 2;
        Require(out[0] == in[0]);
        Require(out[1] == (gray ? in[0] : in[1]));
        Require(out[2] == (gray ? in[0] : in[2]));
        const bool hasAlpha = channels == 2 || channels == 4;
        Require(out[3] == (hasAlpha ? in[channels - 1] : 255));
    }
}

static std::vector<std::uint8_t> ImageData(const std::vector<std::uint8_t>& png) {
    std::vector<std::uint8_t> stream;
    for (std::size_t offset = 8; offset + 12 <= png.size();) {
        const std::size_t length = static_cast<std::size_t>(png[offset]) << 24 | static_cast<std::size_t>(png[offset + 1]) << 16
            | static_cast<std::size_t>(png[offset + 2]) << 8 | png[offset + 3];
        Require(length <= png.size() - offset - 12);
        const std::uint8_t* data = png.data() + offset + 8;
        if (std::equal(data - 4, data, "IDAT")) stream.insert(stream.end(), data, data + length);
        offset += 12 + length;
    }
    return stream;
}

static void RequireBackgroundChunk(const std::vector<std::uint8_t>& png, std::span<const std::uint8_t> expected) {
    for (std::size_t offset = 8; offset + 12 <= png.size();) {
        const std::size_t length = static_cast<std::size_t>(png[offset]) << 24 | static_cast<std::size_t>(png[offset + 1]) << 16
            | static_cast<std::size_t>(png[offset + 2]) << 8 | png[offset + 3];
        Require(length <= png.size() - offset - 12);
        const std::uint8_t* type = png.data() + offset + 4;
        if (std::equal(type, type + 4, "bKGD")) {
            Require(length == expected.size());
            Require(std::equal(expected.begin(), expected.end(), png.data() + offset + 8));
            return;
        }
        offset += length + 12;
    }
    Require(false);
}

static std::vector<std::uint8_t> RowFilters(const std::vector<std::uint8_t>& png, std::uint32_t height, std::uint32_t rowSize) {
    const std::vector<std::uint8_t> stream = ImageData(png);
    int size = 0;
    char* rows = stbi_zlib_decode_malloc(reinterpret_cast<const char*>(stream.data()), static_cast<int>(stream.size()), &size);
    Require(rows && static_cast<std::size_t>(size) == static_cast<std::size_t>(height) * (rowSize + 1));
    std::vector<std::uint8_t> filters;
    for (std::uint32_t y = 0; y < height; ++y) filters.push_back(static_cast<std::uint8_t>(rows[y * (rowSize + 1)]));
    stbi_image_free(rows);
    return filters;
}

static std::vector<std::uint8_t> StoredRows(const std::vector<std::uint8_t>& stream) {
    Require(stream.size() >= 11 && (stream[0] & 15) == 8 && (stream[1] & 0x20) == 0);
    Require((static_cast<unsigned>(stream[0]) * 256 + stream[1]) % 31 == 0);
    std::vector<std::uint8_t> rows;
    std::size_t offset = 2;
    std::size_t blocks = 0;
    bool final = false;
    while (!final) {
        Require(offset + 5 <= stream.size() - 4);
        const std::uint8_t header = stream[offset++];
        Require((header & 6) == 0);
        final = (header & 1) != 0;
        const unsigned length = stream[offset] | static_cast<unsigned>(stream[offset + 1]) << 8;
        const unsigned inverse = stream[offset + 2] | static_cast<unsigned>(stream[offset + 3]) << 8;
        Require((length ^ inverse) == 0xFFFF);
        offset += 4;
        Require(length <= stream.size() - offset - 4);
        rows.insert(rows.end(), stream.begin() + offset, stream.begin() + offset + length);
        offset += length;
        ++blocks;
    }
    Require(offset + 4 == stream.size());
    const std::uint32_t checksum = static_cast<std::uint32_t>(stream[offset]) << 24 | static_cast<std::uint32_t>(stream[offset + 1]) << 16
        | static_cast<std::uint32_t>(stream[offset + 2]) << 8 | stream[offset + 3];
    Require(checksum == Adler32(rows));
    if (rows.size() > 0xFFFF) Require(blocks > 1);
    return rows;
}

static void RequireCompressionLevels(std::uint32_t channels) {
    constexpr std::uint32_t width = 256;
    constexpr std::uint32_t height = 65;
    const std::uint32_t rowSize = width * channels;
    std::vector<std::uint8_t> pixels(rowSize * height);
    for (std::size_t i = 0; i < pixels.size(); ++i) pixels[i] = static_cast<std::uint8_t>(i / channels % width);
    for (const std::uint8_t filters : {Decoder::Png::FILTER_NONE, Decoder::Png::FILTER_SUB}) {
        for (int level = 0; level <= 9; ++level) {
            const auto png = Decoder::Png::Encode(pixels, width, height, channels, {level, filters});
            if (level == 0) {
                const auto rows = StoredRows(ImageData(png));
                Require(rows.size() == static_cast<std::size_t>(rowSize + 1) * height);
                if (filters == Decoder::Png::FILTER_NONE) {
                    for (std::uint32_t y = 0; y < height; ++y) {
                        const auto row = rows.begin() + static_cast<std::size_t>(rowSize + 1) * y;
                        Require(*row == 0);
                        Require(std::equal(pixels.begin() + rowSize * y, pixels.begin() + rowSize * (y + 1), row + 1));
                    }
                }
            }
            for (const auto filter : RowFilters(png, height, rowSize)) Require(filter == (filters == Decoder::Png::FILTER_NONE ? 0 : 1));
            const auto image = Decoder::Png::Decode(png);
            Require(image && image->width == width && image->height == height);
            for (std::size_t pixel = 0; pixel < width * height; ++pixel) {
                const auto expected = pixels[pixel * channels];
                Require(image->pixels[pixel * 4] == expected && image->pixels[pixel * 4 + 1] == expected && image->pixels[pixel * 4 + 2] == expected);
                Require(image->pixels[pixel * 4 + 3] == (channels % 2 == 0 ? expected : 255));
            }
        }
    }
}

static void RequireFilterSets(std::uint32_t channels) {
    constexpr std::uint32_t width = 16;
    constexpr std::uint32_t height = 6;
    const std::uint32_t rowSize = width * channels;
    std::vector<std::uint8_t> pixels(rowSize * height);
    std::uint32_t noise = 12345;
    for (std::uint32_t y = 0; y < height; ++y) {
        for (std::uint32_t i = 0; i < rowSize; ++i) {
            noise = noise * 1103515245u + 12345u;
            pixels[y * rowSize + i] = y == 2 ? static_cast<std::uint8_t>(noise >> 16) : static_cast<std::uint8_t>(i / channels * 8);
        }
    }
    std::copy_n(pixels.begin() + 2 * rowSize, rowSize, pixels.begin() + 3 * rowSize);

    for (std::uint8_t filters = 1; filters <= Decoder::Png::FILTER_ALL; ++filters) {
        const std::vector<std::uint8_t> png = Decoder::Png::Encode(pixels, width, height, channels, {6, filters});
        for (const std::uint8_t filter : RowFilters(png, height, rowSize)) Require(filter < 5 && (filters >> filter & 1) != 0);

        const auto image = Decoder::Png::Decode(png);
        Require(image.has_value() && image->width == width && image->height == height);
        for (std::size_t pixel = 0; pixel < width * height; ++pixel) {
            Require(image->pixels[pixel * 4] == pixels[pixel * channels]);
            Require(image->pixels[pixel * 4 + 3] == (channels % 2 == 0 ? pixels[pixel * channels + channels - 1] : 255));
        }
    }

    const std::vector<std::uint8_t> subOrUp = RowFilters(
        Decoder::Png::Encode(pixels, width, height, channels, {6, Decoder::Png::FILTER_SUB | Decoder::Png::FILTER_UP}), height, rowSize);
    Require(subOrUp[0] == 1 && subOrUp[1] == 2 && subOrUp[3] == 2 && subOrUp[4] == 1 && subOrUp[5] == 2);
}

static int ReferencePaethPredictor(int left, int up, int upLeft) {
    const int estimate = left + up - upLeft;
    const int leftDistance = std::abs(estimate - left);
    const int upDistance = std::abs(estimate - up);
    const int upLeftDistance = std::abs(estimate - upLeft);
    if (leftDistance <= upDistance && leftDistance <= upLeftDistance) return left;
    return upDistance <= upLeftDistance ? up : upLeft;
}

static std::vector<std::uint8_t> ReferenceFilterRows(std::span<const std::uint8_t> pixels, std::uint32_t width,
                                                     std::uint32_t height, std::uint32_t channels, std::uint8_t bitDepth,
                                                     std::uint8_t filters) {
    const std::size_t pixelSize = static_cast<std::size_t>(channels) * (bitDepth / 8);
    const std::size_t rowSize = static_cast<std::size_t>(width) * pixelSize;
    std::vector<std::uint8_t> expected((rowSize + 1) * height);
    std::vector<std::uint8_t> candidate(rowSize);
    for (std::uint32_t y = 0; y < height; ++y) {
        const std::uint8_t* row = pixels.data() + rowSize * y;
        const std::uint8_t* previousRow = y == 0 ? nullptr : row - rowSize;
        std::uint8_t* outRow = expected.data() + (rowSize + 1) * y;
        std::uint64_t bestCost = UINT64_MAX;
        for (std::uint8_t filterType = 0; filterType < 5; ++filterType) {
            if ((filters & (1u << filterType)) == 0) continue;
            std::uint64_t cost = 0;
            for (std::size_t i = 0; i < rowSize; ++i) {
                const int left = i >= pixelSize ? row[i - pixelSize] : 0;
                const int up = previousRow ? previousRow[i] : 0;
                const int upLeft = previousRow && i >= pixelSize ? previousRow[i - pixelSize] : 0;
                int prediction = 0;
                switch (filterType) {
                case 1:
                    prediction = left;
                    break;
                case 2:
                    prediction = up;
                    break;
                case 3:
                    prediction = (left + up) >> 1;
                    break;
                case 4:
                    prediction = ReferencePaethPredictor(left, up, upLeft);
                    break;
                default:
                    break;
                }
                candidate[i] = static_cast<std::uint8_t>(row[i] - prediction);
                cost += candidate[i] < 0x80 ? candidate[i] : 0x100u - candidate[i];
            }
            if (cost < bestCost) {
                bestCost = cost;
                outRow[0] = filterType;
                std::copy(candidate.begin(), candidate.end(), outRow + 1);
            }
        }
    }
    return expected;
}

static void RequireAllChunkCrcsValid(const std::vector<std::uint8_t>& png) {
    Require(png.size() >= 8);
    std::size_t offset = 8;
    while (offset + 12 <= png.size()) {
        const std::size_t length = static_cast<std::size_t>(png[offset]) << 24 | static_cast<std::size_t>(png[offset + 1]) << 16
            | static_cast<std::size_t>(png[offset + 2]) << 8 | png[offset + 3];
        Require(length <= png.size() - offset - 12);
        const std::uint32_t expectedCrc = static_cast<std::uint32_t>(png[offset + 8 + length]) << 24
            | static_cast<std::uint32_t>(png[offset + 9 + length]) << 16
            | static_cast<std::uint32_t>(png[offset + 10 + length]) << 8 | png[offset + 11 + length];
        Require(Decoder::Png::CheckChunkCrc(std::span<const std::uint8_t>(png.data() + offset + 4, 4 + length), expectedCrc));
        offset += 12 + length;
    }
    Require(offset == png.size());
}

static std::vector<std::uint8_t> MakeFilterTestPixels(std::uint32_t width, std::uint32_t height, std::uint32_t channels,
                                                      std::uint8_t bitDepth) {
    const std::size_t pixelSize = static_cast<std::size_t>(channels) * (bitDepth / 8);
    const std::size_t rowSize = static_cast<std::size_t>(width) * pixelSize;
    std::vector<std::uint8_t> pixels(rowSize * height);
    std::uint32_t state = 0x12345678u ^ (channels << 8) ^ bitDepth ^ height;
    for (std::uint32_t y = 0; y < height; ++y) {
        std::uint8_t* row = pixels.data() + rowSize * y;
        if (y == 0 && height > 1) {
            for (std::size_t i = 0; i < rowSize; ++i) row[i] = static_cast<std::uint8_t>((i / pixelSize) * 7 + (i % pixelSize));
        } else if (y == 1) {
            std::fill_n(row, rowSize, static_cast<std::uint8_t>(0x5Au));
        } else if (y == 2) {
            for (std::size_t i = 0; i < rowSize; ++i) {
                state = state * 1664525u + 1013904223u;
                row[i] = static_cast<std::uint8_t>(state >> 24);
            }
        } else if (y == 3) {
            std::copy_n(pixels.data() + 2 * rowSize, rowSize, row);
        } else {
            for (std::size_t i = 0; i < rowSize; ++i) {
                row[i] = static_cast<std::uint8_t>((i * 5 + y * 29) & 0xFFu);
            }
        }
    }
    return pixels;
}

static void RequireRgba16MatchesSource(const std::vector<std::uint8_t>& pixels, std::uint32_t width,
                                       std::uint32_t height, std::uint32_t channels,
                                       const std::vector<std::uint16_t>& rgba16) {
    Require(rgba16.size() == static_cast<std::size_t>(width) * height * 4);
    const auto sourceSample = [](const std::uint8_t* sample) {
        return static_cast<std::uint16_t>(static_cast<std::uint16_t>(sample[0]) << 8 | sample[1]);
    };
    for (std::size_t pixel = 0; pixel < static_cast<std::size_t>(width) * height; ++pixel) {
        const std::uint8_t* source = pixels.data() + pixel * channels * 2;
        std::uint16_t expected[4]{};
        if (channels == 1 || channels == 2) {
            expected[0] = expected[1] = expected[2] = sourceSample(source);
            expected[3] = channels == 1 ? 0xFFFF : sourceSample(source + 2);
        } else {
            for (std::uint32_t channel = 0; channel < channels; ++channel) {
                expected[channel] = sourceSample(source + channel * 2);
            }
            if (channels == 3) expected[3] = 0xFFFF;
        }
        for (std::size_t channel = 0; channel < 4; ++channel) {
            Require(rgba16[pixel * 4 + channel] == expected[channel]);
        }
    }
}

static void RequireFilterParity() {
    const std::uint8_t filterMasks[] = {
        Decoder::Png::FILTER_NONE,
        Decoder::Png::FILTER_SUB,
        Decoder::Png::FILTER_UP,
        Decoder::Png::FILTER_AVERAGE,
        Decoder::Png::FILTER_PAETH,
        static_cast<std::uint8_t>(Decoder::Png::FILTER_NONE | Decoder::Png::FILTER_UP),
        static_cast<std::uint8_t>(Decoder::Png::FILTER_SUB | Decoder::Png::FILTER_PAETH),
        static_cast<std::uint8_t>(Decoder::Png::FILTER_UP | Decoder::Png::FILTER_AVERAGE),
        static_cast<std::uint8_t>(Decoder::Png::FILTER_AVERAGE | Decoder::Png::FILTER_PAETH),
        Decoder::Png::FILTER_ALL,
    };
    const struct {
        std::uint32_t width;
        std::uint32_t height;
    } shapes[] = {{1, 1}, {1, 3}, {2, 1}, {2, 3}, {193, 1}, {193, 5}};

    for (const std::uint8_t bitDepth : {std::uint8_t{8}, std::uint8_t{16}}) {
        for (const std::uint32_t channels : {1u, 2u, 3u, 4u}) {
            for (const auto& shape : shapes) {
                auto pixels = MakeFilterTestPixels(shape.width, shape.height, channels, bitDepth);
                if (bitDepth == 16) {
                    const std::uint16_t samples[]{0x1234, 0xABCD, 0x5678, 0xABCD};
                    for (std::uint32_t channel = 0; channel < channels; ++channel) {
                        pixels[channel * 2] = static_cast<std::uint8_t>(samples[channel] >> 8);
                        pixels[channel * 2 + 1] = static_cast<std::uint8_t>(samples[channel]);
                    }
                }
                for (const std::uint8_t mask : filterMasks) {
                    const bool whiteBg = (mask == Decoder::Png::FILTER_ALL && shape.height == 5);
                    const auto png = Decoder::Png::Encode(pixels, shape.width, shape.height, channels, {0, mask, bitDepth, whiteBg});
                    RequireAllChunkCrcsValid(png);
                    const auto actualRows = StoredRows(ImageData(png));
                    const auto expectedRows = ReferenceFilterRows(pixels, shape.width, shape.height, channels, bitDepth, mask);
                    Require(actualRows == expectedRows);
                    if (bitDepth == 16) {
                        const auto rgba16 = Decoder::Png::DecodeRgba16(png);
                        RequireRgba16MatchesSource(pixels, shape.width, shape.height, channels, rgba16);
                    } else {
                        Require(Decoder::Png::DecodeRgba16(png).empty());
                        const auto decoded = Decoder::Png::Decode(png);
                        Require(decoded.has_value() && decoded->width == shape.width && decoded->height == shape.height);
                    }
                }
            }
        }
    }
}

static void RequireLargeChunkCrc() {
    std::uint32_t state = 0xCAFEBABEu;
    for (const std::size_t size : {0u, 1u, 7u, 63u, 64u, 1024u, 65537u}) {
        std::vector<std::uint8_t> buffer(size);
        for (std::uint8_t& byte : buffer) {
            state = state * 1664525u + 1013904223u;
            byte = static_cast<std::uint8_t>(state >> 24);
        }
        const std::uint32_t expected = Crc32(buffer);
        Require(Decoder::Png::CheckChunkCrc(buffer, expected));
        Require(!Decoder::Png::CheckChunkCrc(buffer, expected ^ 1u));
    }
}

int main() {
    for (const std::uint32_t channels : {1, 2, 3, 4}) RequireCompressionLevels(channels);
    RequireRoundTrip(1, Decoder::Png::ColorType::Grayscale);
    RequireRoundTrip(2, Decoder::Png::ColorType::GrayscaleAlpha);
    RequireRoundTrip(3, Decoder::Png::ColorType::Rgb);
    RequireRoundTrip(4, Decoder::Png::ColorType::Rgba);
    for (const std::uint32_t channels : {1, 2, 3, 4}) RequireFilterSets(channels);
    RequireFilterParity();
    RequireLargeChunkCrc();

    const auto paletteHeader = Decoder::Png::ParseHeader(PALETTE_TRNS);
    Require(paletteHeader.has_value());
    Require(paletteHeader->width == 2 && paletteHeader->height == 2 && paletteHeader->bitDepth == 2);
    Require(paletteHeader->colorType == Decoder::Png::ColorType::Palette && paletteHeader->hasTransparency);
    for (const std::size_t size : {std::size_t{69}, std::size_t{71}}) {
        const auto truncated = Decoder::Png::ParseHeader(std::span<const std::uint8_t>(PALETTE_TRNS, size));
        Require(truncated.has_value() && !truncated->hasTransparency);
    }
    const auto completeTransparency = Decoder::Png::ParseHeader(std::span<const std::uint8_t>(PALETTE_TRNS, 73));
    Require(completeTransparency.has_value() && completeTransparency->hasTransparency);
    const auto palette = Decoder::Png::Decode(PALETTE_TRNS);
    Require(palette.has_value());
    Require(palette->pixels == std::vector<std::uint8_t>({255, 0, 0, 255, 0, 255, 0, 0, 0, 0, 255, 255, 255, 255, 0, 128}));

    const auto gray16Header = Decoder::Png::ParseHeader(GRAY16);
    Require(gray16Header.has_value() && gray16Header->bitDepth == 16 && gray16Header->colorType == Decoder::Png::ColorType::Grayscale);
    const auto gray16 = Decoder::Png::Decode(GRAY16);
    Require(gray16.has_value());
    Require(gray16->pixels == std::vector<std::uint8_t>({0x12, 0x12, 0x12, 255, 0xAB, 0xAB, 0xAB, 255}));

    const auto gray1Header = Decoder::Png::ParseHeader(GRAY1);
    Require(gray1Header.has_value() && gray1Header->bitDepth == 1 && gray1Header->width == 8);
    const auto gray1 = Decoder::Png::Decode(GRAY1);
    Require(gray1.has_value());
    const std::uint8_t levels[8] = {0, 255, 0, 255, 255, 0, 0, 255};
    for (int i = 0; i < 8; ++i) Require(gray1->pixels[i * 4] == levels[i] && gray1->pixels[i * 4 + 3] == 255);

    const auto gray1TrnsHeader = Decoder::Png::ParseHeader(GRAY1_TRNS);
    Require(gray1TrnsHeader.has_value());
    Require(gray1TrnsHeader->width == 2 && gray1TrnsHeader->height == 1 && gray1TrnsHeader->bitDepth == 1);
    Require(gray1TrnsHeader->colorType == Decoder::Png::ColorType::Grayscale && gray1TrnsHeader->hasTransparency);
    const auto gray1Trns = Decoder::Png::Decode(GRAY1_TRNS);
    Require(gray1Trns.has_value());
    Require(gray1Trns->pixels == std::vector<std::uint8_t>({0, 0, 0, 0, 255, 255, 255, 255}));

    const std::uint8_t gray1Samples[] = {0, 1, 0, 1, 1, 0, 0, 1};
    RequireGrayTransparency(1, gray1Samples, 0x0000, 0);
    RequireGrayTransparency(1, gray1Samples, 0x0002, 0);
    RequireGrayTransparency(1, gray1Samples, 0x0100, 0);
    RequireGrayTransparency(1, gray1Samples, 0xFF02, 0);
    RequireGrayTransparency(1, gray1Samples, 0xFFFF, 1);
    RequireGrayTransparency(1, gray1Samples, 0x0001, 1, 0x0002);
    RequireGrayOpaque(1, gray1Samples);

    const std::uint8_t gray2Samples[] = {0, 1, 2, 3};
    RequireGrayTransparency(2, gray2Samples, 0x0001, 1);
    RequireGrayTransparency(2, gray2Samples, 0x0005, 1);
    RequireGrayTransparency(2, gray2Samples, 0x0100, 0);
    RequireGrayTransparency(2, gray2Samples, 0x0101, 1);
    RequireGrayTransparency(2, gray2Samples, 0xFF05, 1);
    RequireGrayTransparency(2, gray2Samples, 0xFFFF, 3);
    RequireGrayOpaque(2, gray2Samples);

    const std::uint8_t gray4Samples[] = {0, 3, 10, 15, 1};
    RequireGrayTransparency(4, gray4Samples, 0x0003, 3);
    RequireGrayTransparency(4, gray4Samples, 0x0013, 3);
    RequireGrayTransparency(4, gray4Samples, 0x0100, 0);
    RequireGrayTransparency(4, gray4Samples, 0x0103, 3);
    RequireGrayTransparency(4, gray4Samples, 0xFF13, 3);
    RequireGrayTransparency(4, gray4Samples, 0xFFFF, 15);
    RequireGrayOpaque(4, gray4Samples);
    RequireTruncatedTransparency();

    const auto interlaced = Decoder::Png::ParseHeader(HeaderOnly(3, 4, 8, 6, 1));
    Require(interlaced.has_value() && interlaced->interlaced && !interlaced->hasTransparency);
    Require(!Decoder::Png::ParseHeader(HeaderOnly(0, 4, 8, 6, 0)).has_value());
    Require(!Decoder::Png::ParseHeader(HeaderOnly(3, 4, 8, 5, 0)).has_value());
    Require(!Decoder::Png::ParseHeader(HeaderOnly(3, 4, 16, 3, 0)).has_value());
    Require(!Decoder::Png::ParseHeader(HeaderOnly(3, 4, 8, 6, 2)).has_value());
    std::vector<std::uint8_t> badSignature = HeaderOnly(3, 4, 8, 6, 0);
    badSignature[1] = 'X';
    Require(!Decoder::Png::ParseHeader(badSignature).has_value());
    std::vector<std::uint8_t> hugeChunk = HeaderOnly(3, 4, 8, 6, 0);
    hugeChunk[33] = 0xFF;
    hugeChunk[37] = 't';
    hugeChunk[38] = 'E';
    hugeChunk[39] = 'X';
    hugeChunk[40] = 't';
    const auto hugeChunkHeader = Decoder::Png::ParseHeader(hugeChunk);
    Require(hugeChunkHeader.has_value() && !hugeChunkHeader->hasTransparency);
    Require(!Decoder::Png::ParseHeader(std::span<const std::uint8_t>(PALETTE_TRNS, 32)).has_value());

    Require(!Decoder::Png::Decode({}).has_value());
    Require(!Decoder::Png::Decode(std::span<const std::uint8_t>(PALETTE_TRNS, 60)).has_value());
    const std::vector<std::uint8_t> garbage{1, 2, 3, 4, 5, 6, 7, 8};
    Require(!Decoder::Png::Decode(garbage).has_value());

    const std::vector<std::uint8_t> pixels(16 * 4);
    Require(ThrowsInvalidArgument([&] { Decoder::Png::Encode(pixels, 4, 4, 0); }));
    Require(ThrowsInvalidArgument([&] { Decoder::Png::Encode(pixels, 4, 4, 5); }));
    Require(ThrowsInvalidArgument([&] { Decoder::Png::Encode(pixels, 0, 4, 4); }));
    Require(ThrowsInvalidArgument([&] { Decoder::Png::Encode(pixels, 4, 5, 4); }));
    Require(ThrowsInvalidArgument([&] { Decoder::Png::Encode(pixels, 4, 4, 4, {10, Decoder::Png::FILTER_ALL}); }));
    Require(ThrowsInvalidArgument([&] { Decoder::Png::Encode(pixels, 4, 4, 4, {8, 0}); }));
    Require(ThrowsInvalidArgument([&] { Decoder::Png::Encode(pixels, 4, 4, 4, {8, Decoder::Png::FILTER_ALL + 1}); }));

    const std::uint8_t grayBackground[] = {0, 255};
    RequireBackgroundChunk(Decoder::Png::Encode(pixels, 4, 4, 1, {8, Decoder::Png::FILTER_ALL, 8, true}), grayBackground);
    const std::uint8_t colorBackground[] = {0, 255, 0, 255, 0, 255};
    RequireBackgroundChunk(Decoder::Png::Encode(pixels, 4, 4, 4, {8, Decoder::Png::FILTER_ALL, 8, true}), colorBackground);

    std::vector<std::uint8_t> gradient(64 * 64 * 3);
    for (std::size_t i = 0; i < gradient.size(); ++i) gradient[i] = static_cast<std::uint8_t>(i / 3 % 64 * 4);
    const auto stored = Decoder::Png::Encode(gradient, 64, 64, 3, {0, Decoder::Png::FILTER_NONE});
    const auto compressed = Decoder::Png::Encode(gradient, 64, 64, 3, {9, Decoder::Png::FILTER_SUB});
    Require(compressed.size() < stored.size());
    for (const auto& png : {stored, compressed}) {
        const auto image = Decoder::Png::Decode(png);
        Require(image.has_value() && image->width == 64 && image->height == 64);
        for (std::size_t pixel = 0; pixel < 64 * 64; ++pixel) Require(image->pixels[pixel * 4] == gradient[pixel * 3]);
    }

    std::vector<std::uint8_t> rgbScreenshot(2 * 2 * 3);
    for (std::size_t i = 0; i < rgbScreenshot.size(); ++i) rgbScreenshot[i] = static_cast<std::uint8_t>(i * 31);
    const auto ordinaryPng = Decoder::Png::Encode(rgbScreenshot, 2, 2, 3);
    const auto ordinaryHeader = Decoder::Png::ParseHeader(ordinaryPng);
    Require(ordinaryHeader.has_value() && !ordinaryHeader->colorInformation.has_value());

    const auto pqPng = Decoder::Png::Encode(rgbScreenshot, 2, 2, 3, {8, Decoder::Png::FILTER_ALL, 8, false, true});
    const auto pqHeader = Decoder::Png::ParseHeader(pqPng);
    Require(pqHeader.has_value() && pqHeader->colorInformation.has_value());
    Require(pqHeader->colorInformation->primaries == 9 && pqHeader->colorInformation->transfer == 16 &&
            pqHeader->colorInformation->matrix == 0 && pqHeader->colorInformation->fullRange);

    const std::uint8_t grayScreenshot[]{0, 64, 128, 255};
    const std::uint8_t transparentGray[]{0, 0};
    const std::uint8_t colorInformation[]{9, 16, 0, 1};
    auto transparencyThenColor = Decoder::Png::Encode(grayScreenshot, 2, 2, 1);
    transparencyThenColor = InsertChunkBeforeIdat(std::move(transparencyThenColor), "tRNS", transparentGray);
    transparencyThenColor = InsertChunkBeforeIdat(std::move(transparencyThenColor), "cICP", colorInformation);
    const auto transparencyThenColorHeader = Decoder::Png::ParseHeader(transparencyThenColor);
    Require(transparencyThenColorHeader.has_value() && transparencyThenColorHeader->hasTransparency);
    Require(transparencyThenColorHeader->colorInformation.has_value());
    Require(transparencyThenColorHeader->colorInformation->primaries == 9 &&
            transparencyThenColorHeader->colorInformation->transfer == 16 &&
            transparencyThenColorHeader->colorInformation->matrix == 0 &&
            transparencyThenColorHeader->colorInformation->fullRange);

    return 0;
}
