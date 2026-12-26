#ifndef DECODER_JPEG_HPP
#define DECODER_JPEG_HPP

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace Decoder::Jpeg {

struct Image {
    std::uint32_t width;
    std::uint32_t height;
    std::uint32_t channels;
    std::vector<std::uint8_t> pixels;
};

struct Header {
    std::uint32_t width;
    std::uint32_t height;
    std::uint32_t channels;
    std::uint8_t componentIds[4]{};
    std::uint8_t samplingFactors[4]{};
    bool progressive = false;
    bool app0BeforeFrame = false;
};

struct PlanarImage {
    std::uint32_t width;
    std::uint32_t height;
    std::uint32_t components;
    std::uint32_t planeWidths[3]{};
    std::uint32_t planeHeights[3]{};
    std::vector<std::uint8_t> planes[3];
};

enum class Sampling {
    Yuv444,
    Yuv422,
    Yuv420,
};

enum class PixelFormat {
    Gray,
    Rgb,
    Rgba,
    Bgra,
};

std::vector<std::uint8_t> Encode(std::span<const std::uint8_t> pixels, std::uint32_t width, std::uint32_t height,
                                 std::uint32_t channels, int quality, Sampling sampling = Sampling::Yuv444,
                                 std::uint32_t restartBlocks = 0, std::uint32_t restartRows = 0);

std::vector<std::uint8_t> Encode(std::span<const std::uint8_t> pixels, std::uint32_t width, std::uint32_t height,
                                 PixelFormat format, int quality, Sampling sampling = Sampling::Yuv444,
                                 std::uint32_t restartBlocks = 0, std::uint32_t restartRows = 0);

std::vector<std::uint8_t> EncodePlanarYuv(std::span<const std::uint8_t> pixels, std::uint32_t width, std::uint32_t height,
                                          int quality, Sampling sampling, std::uint32_t restartBlocks, std::uint32_t restartRows);

bool HasScanHeader(std::span<const std::uint8_t> jpeg);

std::optional<Header> ParseHeader(std::span<const std::uint8_t> jpeg);

std::optional<Image> Decode(std::span<const std::uint8_t> jpeg);

std::uint32_t ScaledDimension(std::uint32_t dimension, std::uint32_t denominator);

std::optional<Image> DecodeScaled(std::span<const std::uint8_t> jpeg, std::uint32_t denominator);

bool DecodeInto(std::span<const std::uint8_t> jpeg, std::uint32_t denominator, PixelFormat format,
                std::span<std::uint8_t> output, std::uint32_t pitch, std::uint32_t& outWidth,
                std::uint32_t& outHeight, std::uint32_t& outSourceChannels);

std::optional<PlanarImage> DecodePlanarYuv(std::span<const std::uint8_t> jpeg, std::uint32_t denominator);

}  // namespace Decoder::Jpeg

#endif  // DECODER_JPEG_HPP
