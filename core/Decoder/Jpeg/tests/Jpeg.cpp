#include "Decoder/Jpeg.hpp"

#include <algorithm>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <new>
#include <stdexcept>
#include <utility>
#include <vector>

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#include "stb_image.h"

static std::size_t allocationLimit = INT_MAX;
static std::size_t largestAllocation = 0;

void* operator new(std::size_t size) {
    largestAllocation = std::max(largestAllocation, size);
    if (size <= allocationLimit) {
        if (void* memory = std::malloc(size != 0 ? size : 1)) return memory;
    }
    throw std::bad_alloc();
}

void operator delete(void* memory) noexcept { std::free(memory); }

void operator delete(void* memory, std::size_t) noexcept { std::free(memory); }

static void Require(bool value) { if (!value) std::abort(); }

template<typename TFunction>
static bool ThrowsInvalidArgument(TFunction function) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

static bool IsJpeg(const std::vector<std::uint8_t>& data) {
    return data.size() > 4 && data[0] == 0xFF && data[1] == 0xD8 && data[data.size() - 2] == 0xFF && data.back() == 0xD9;
}

static int Difference(std::uint8_t left, std::uint8_t right) {
    return left > right ? left - right : right - left;
}

struct FrameInfo { int components; std::uint8_t sampling; };

static FrameInfo ReadFrame(const std::vector<std::uint8_t>& jpeg) {
    std::size_t offset = 2;
    while (offset + 3 < jpeg.size()) {
        Require(jpeg[offset++] == 0xFF);
        while (offset < jpeg.size() && jpeg[offset] == 0xFF) ++offset;
        Require(offset < jpeg.size());
        const std::uint8_t marker = jpeg[offset++];
        if (marker == 0xDA || marker == 0xD9) break;
        Require(offset + 1 < jpeg.size());
        const std::size_t length = (static_cast<std::size_t>(jpeg[offset]) << 8) | jpeg[offset + 1];
        Require(length >= 2 && offset + length <= jpeg.size());
        if (marker >= 0xC0 && marker <= 0xC3) return {jpeg[offset + 7], jpeg[offset + 9]};
        offset += length;
    }
    std::abort();
}

static std::size_t CompleteFrameEnd(const std::vector<std::uint8_t>& jpeg) {
    std::size_t offset = 2;
    while (offset + 3 < jpeg.size()) {
        Require(jpeg[offset++] == 0xFF);
        while (offset < jpeg.size() && jpeg[offset] == 0xFF) ++offset;
        Require(offset < jpeg.size());
        const std::uint8_t marker = jpeg[offset++];
        Require(marker != 0xDA && marker != 0xD9 && offset + 1 < jpeg.size());
        const std::size_t length = (static_cast<std::size_t>(jpeg[offset]) << 8) | jpeg[offset + 1];
        Require(length >= 2 && offset + length <= jpeg.size());
        if (marker == 0xC0 || marker == 0xC1 || marker == 0xC2) return offset + length;
        offset += length;
    }
    std::abort();
}

static void RequireFrameReadiness(const std::vector<std::uint8_t>& jpeg, std::uint32_t width,
                                  std::uint32_t height, std::uint32_t channels, bool progressive) {
    const std::size_t frameEnd = CompleteFrameEnd(jpeg);
    const std::vector<std::uint8_t> frameOnly(jpeg.begin(), jpeg.begin() + static_cast<std::ptrdiff_t>(frameEnd));
    const auto frameHeader = Decoder::Jpeg::ParseHeader(frameOnly);
    Require(frameHeader && frameHeader->width == width && frameHeader->height == height && frameHeader->channels == channels);
    Require(frameHeader->progressive == progressive);
    Require(!Decoder::Jpeg::HasScanHeader(frameOnly));
    const auto completeHeader = Decoder::Jpeg::ParseHeader(jpeg);
    Require(completeHeader && completeHeader->width == width && completeHeader->height == height && completeHeader->channels == channels);
    Require(completeHeader->progressive == progressive && Decoder::Jpeg::HasScanHeader(jpeg));
}

static void RequireFullScaleMatchesStbi(const std::vector<std::uint8_t>& jpeg, std::uint32_t width,
                                        std::uint32_t height, std::uint32_t channels) {
    int stbiWidth = 0;
    int stbiHeight = 0;
    int stbiChannels = 0;
    const std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> expected(
        stbi_load_from_memory(jpeg.data(), static_cast<int>(jpeg.size()), &stbiWidth, &stbiHeight, &stbiChannels, 0),
        stbi_image_free);
    Require(expected && stbiWidth == static_cast<int>(width) && stbiHeight == static_cast<int>(height) &&
            stbiChannels == static_cast<int>(channels));

    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(width) * height * channels);
    std::uint32_t decodedWidth = 0;
    std::uint32_t decodedHeight = 0;
    std::uint32_t decodedChannels = 0;
    const auto format = channels == 1 ? Decoder::Jpeg::PixelFormat::Gray : Decoder::Jpeg::PixelFormat::Rgb;
    Require(Decoder::Jpeg::DecodeInto(jpeg, 1, format, pixels, 0, decodedWidth, decodedHeight, decodedChannels));
    Require(decodedWidth == width && decodedHeight == height && decodedChannels == channels);
    Require(std::equal(pixels.begin(), pixels.end(), expected.get()));

    const auto image = Decoder::Jpeg::Decode(jpeg);
    Require(image && image->width == width && image->height == height && image->channels == channels);
    Require(image->pixels == pixels);
}

static void RequireOversizedHalfWidthChromaRefused(std::vector<std::uint8_t> jpeg) {
    constexpr std::uint8_t frame[]{0xFF, 0xC0, 0x00, 0x11, 0x08};
    const auto header = std::search(jpeg.begin(), jpeg.end(), std::begin(frame), std::end(frame));
    Require(jpeg.end() - header > 9);
    const std::uint8_t size[]{40000 >> 8, 40000 & 0xFF, 40000 >> 8, 40000 & 0xFF};
    std::copy(std::begin(size), std::end(size), header + std::size(frame));
    std::vector<std::uint8_t> output(4096);
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t channels = 0;
    largestAllocation = 0;
    Require(!Decoder::Jpeg::Decode(jpeg).has_value());
    Require(!Decoder::Jpeg::DecodeInto(jpeg, 1, Decoder::Jpeg::PixelFormat::Rgb, output, 0, width, height, channels));
    Require(largestAllocation <= INT_MAX);
}

static void RequireHalfWidthChromaWithoutMemoryMatchesStbi(const std::vector<std::uint8_t>& jpeg) {
    int stbiWidth = 0;
    int stbiHeight = 0;
    int stbiChannels = 0;
    const std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> expected(
        stbi_load_from_memory(jpeg.data(), static_cast<int>(jpeg.size()), &stbiWidth, &stbiHeight, &stbiChannels, 0),
        stbi_image_free);
    Require(expected && stbiChannels == 3);
    std::vector<std::uint8_t> output(static_cast<std::size_t>(stbiWidth) * stbiHeight * 3);
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t channels = 0;
    allocationLimit = output.size() - 1;
    const bool decoded = Decoder::Jpeg::DecodeInto(jpeg, 1, Decoder::Jpeg::PixelFormat::Rgb, output, 0, width, height, channels);
    allocationLimit = INT_MAX;
    Require(decoded && std::equal(output.begin(), output.end(), expected.get()));
}

static void RequireHalfWidthChromaInterpolation() {
    using Decoder::Jpeg::PixelFormat;
    struct Case { std::vector<std::uint8_t> cr; std::vector<std::uint8_t> red; };
    const Case cases[]{{{128, 128, 228}, {128, 128, 128, 163, 233, 255}},
                       {{128, 128, 228}, {128, 128, 128, 163, 233}},
                       {{228, 128, 128}, {255, 233, 163, 128, 128, 128}},
                       {{128, 128, 128, 128, 128, 128, 128, 128, 228}, {128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 163, 233, 255}}};
    for (const Case& half : cases) {
        const std::size_t width = half.red.size();
        std::vector<std::uint8_t> planes(half.cr.size() * 3, 128);
        planes.insert(planes.end(), half.cr.begin(), half.cr.end());
        const auto jpeg = Decoder::Jpeg::EncodePlanarYuv(planes, static_cast<std::uint32_t>(width), 1, 100, Decoder::Jpeg::Sampling::Yuv422, 0, 0);
        const auto image = Decoder::Jpeg::Decode(jpeg);
        Require(image && image->width == width && image->height == 1 && image->channels == 3);
        const auto decode = [&](PixelFormat format, std::size_t bytesPerPixel) {
            std::vector<std::uint8_t> pixels(width * bytesPerPixel);
            std::uint32_t decodedWidth = 0;
            std::uint32_t decodedHeight = 0;
            std::uint32_t decodedChannels = 0;
            Require(Decoder::Jpeg::DecodeInto(jpeg, 1, format, pixels, 0, decodedWidth, decodedHeight, decodedChannels));
            Require(decodedWidth == width && decodedHeight == 1 && decodedChannels == 3);
            return pixels;
        };
        const auto rgb = decode(PixelFormat::Rgb, 3);
        const auto rgba = decode(PixelFormat::Rgba, 4);
        const auto bgra = decode(PixelFormat::Bgra, 4);
        const auto gray = decode(PixelFormat::Gray, 1);
        Require(image->pixels == rgb);
        for (std::size_t x = 0; x < width; ++x) {
            const std::uint8_t* pixel = &rgb[x * 3];
            Require(Difference(pixel[0], half.red[x]) <= 4);
            Require(rgba[x * 4] == pixel[0] && rgba[x * 4 + 1] == pixel[1] && rgba[x * 4 + 2] == pixel[2] && rgba[x * 4 + 3] == 0xFF);
            Require(bgra[x * 4] == pixel[2] && bgra[x * 4 + 1] == pixel[1] && bgra[x * 4 + 2] == pixel[0] && bgra[x * 4 + 3] == 0xFF);
            Require(gray[x] == (77 * pixel[0] + 150 * pixel[1] + 29 * pixel[2] + 128) >> 8);
        }
    }
}

static std::vector<std::uint8_t> ProgressiveGrayJpeg() {
    return {
        0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x10, 0x4A, 0x46, 0x49, 0x46, 0x00, 0x01, 0x01, 0x00, 0x00, 0x01,
        0x00, 0x01, 0x00, 0x00, 0xFF, 0xDB, 0x00, 0x43, 0x00, 0x06, 0x04, 0x05, 0x06, 0x05, 0x04, 0x06,
        0x06, 0x05, 0x06, 0x07, 0x07, 0x06, 0x08, 0x0A, 0x10, 0x0A, 0x0A, 0x09, 0x09, 0x0A, 0x14, 0x0E,
        0x0F, 0x0C, 0x10, 0x17, 0x14, 0x18, 0x18, 0x17, 0x14, 0x16, 0x16, 0x1A, 0x1D, 0x25, 0x1F, 0x1A,
        0x1B, 0x23, 0x1C, 0x16, 0x16, 0x20, 0x2C, 0x20, 0x23, 0x26, 0x27, 0x29, 0x2A, 0x29, 0x19, 0x1F,
        0x2D, 0x30, 0x2D, 0x28, 0x30, 0x25, 0x28, 0x29, 0x28, 0xFF, 0xC2, 0x00, 0x0B, 0x08, 0x00, 0x08,
        0x00, 0x08, 0x01, 0x01, 0x11, 0x00, 0xFF, 0xC4, 0x00, 0x14, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xDA, 0x00, 0x08,
        0x01, 0x01, 0x00, 0x00, 0x00, 0x01, 0x7F, 0xFF, 0xC4, 0x00, 0x15, 0x10, 0x01, 0x01, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04, 0x03, 0xFF, 0xDA,
        0x00, 0x08, 0x01, 0x01, 0x00, 0x01, 0x05, 0x02, 0x20, 0x66, 0x78, 0xFF, 0x00, 0xFF, 0xC4, 0x00,
        0x18, 0x10, 0x01, 0x00, 0x03, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x01, 0x00, 0x02, 0x03, 0x21, 0xFF, 0xDA, 0x00, 0x08, 0x01, 0x01, 0x00, 0x06, 0x3F,
        0x02, 0x75, 0xD9, 0x29, 0x9D, 0x7A, 0xAC, 0xFF, 0xC4, 0x00, 0x16, 0x10, 0x00, 0x03, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x51, 0xFF,
        0xDA, 0x00, 0x08, 0x01, 0x01, 0x00, 0x01, 0x3F, 0x21, 0x58, 0xE1, 0x8C, 0x7F, 0xFF, 0xDA, 0x00,
        0x08, 0x01, 0x01, 0x00, 0x00, 0x00, 0x10, 0x7F, 0xFF, 0xC4, 0x00, 0x18, 0x10, 0x01, 0x00, 0x03,
        0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x11,
        0x21, 0x31, 0xFF, 0xDA, 0x00, 0x08, 0x01, 0x01, 0x00, 0x01, 0x3F, 0x10, 0xA7, 0x85, 0xC3, 0x07,
        0x0C, 0x35, 0x55, 0x00, 0x2D, 0x54, 0x01, 0x52, 0x7F, 0xFF, 0xD9,
    };
}

int main() {
    constexpr std::uint32_t width = 32;
    constexpr std::uint32_t height = 24;

    std::vector<std::uint8_t> rgb(width * height * 3);
    for (std::uint32_t y = 0; y < height; ++y) {
        for (std::uint32_t x = 0; x < width; ++x) {
            std::uint8_t* pixel = &rgb[(y * width + x) * 3];
            pixel[0] = static_cast<std::uint8_t>(x * 8);
            pixel[1] = static_cast<std::uint8_t>(y * 10);
            pixel[2] = 128;
        }
    }

    const std::vector<std::uint8_t> rgbJpeg = Decoder::Jpeg::Encode(rgb, width, height, 3, 90);
    RequireFrameReadiness(rgbJpeg, width, height, 3, false);
    const auto progressiveJpeg = ProgressiveGrayJpeg();
    RequireFrameReadiness(progressiveJpeg, 8, 8, 1, true);
    Require(IsJpeg(rgbJpeg));
    Require(ReadFrame(rgbJpeg).components == 3 && ReadFrame(rgbJpeg).sampling == 0x11);
    const auto rgbImage = Decoder::Jpeg::Decode(rgbJpeg);
    Require(rgbImage.has_value());
    Require(rgbImage->width == width && rgbImage->height == height && rgbImage->channels == 3);
    Require(rgbImage->pixels.size() == rgb.size());
    long totalError = 0;
    for (std::size_t i = 0; i < rgb.size(); ++i) totalError += Difference(rgb[i], rgbImage->pixels[i]);
    Require(totalError / static_cast<long>(rgb.size()) < 4);

    std::vector<std::uint8_t> gray(width * height);
    for (std::uint32_t y = 0; y < height; ++y) {
        for (std::uint32_t x = 0; x < width; ++x) gray[y * width + x] = static_cast<std::uint8_t>((x + y) * 4);
    }
    const std::vector<std::uint8_t> grayJpeg = Decoder::Jpeg::Encode(gray, width, height, 1, 90);
    Require(IsJpeg(grayJpeg));
    Require(ReadFrame(grayJpeg).components == 1);
    const auto grayImage = Decoder::Jpeg::Decode(grayJpeg);
    Require(grayImage.has_value());
    Require(grayImage->width == width && grayImage->height == height);
    totalError = 0;
    for (std::size_t i = 0; i < gray.size(); ++i) totalError += Difference(gray[i], grayImage->pixels[i * grayImage->channels]);
    Require(totalError / static_cast<long>(gray.size()) < 4);

    Require(ThrowsInvalidArgument([&] { Decoder::Jpeg::Encode(rgb, width, height, 4, 90); }));
    Require(ThrowsInvalidArgument([&] { Decoder::Jpeg::Encode(rgb, width, height, 3, 0); }));
    Require(ThrowsInvalidArgument([&] { Decoder::Jpeg::Encode(rgb, width, height, 3, 101); }));
    Require(ThrowsInvalidArgument([&] { Decoder::Jpeg::Encode(rgb, 0, height, 3, 90); }));
    Require(ThrowsInvalidArgument([&] { Decoder::Jpeg::Encode(rgb, 0x10000, 1, 3, 90); }));
    Require(ThrowsInvalidArgument([&] { Decoder::Jpeg::Encode(rgb, width, height + 1, 3, 90); }));

    for (const auto [sampling, factor] : {std::pair{Decoder::Jpeg::Sampling::Yuv444, std::uint8_t{0x11}},
                                          std::pair{Decoder::Jpeg::Sampling::Yuv422, std::uint8_t{0x21}},
                                          std::pair{Decoder::Jpeg::Sampling::Yuv420, std::uint8_t{0x22}}}) {
        const auto encoded = Decoder::Jpeg::Encode(rgb, 31, 23, 3, 1, sampling);
        Require(ReadFrame(encoded).components == 3 && ReadFrame(encoded).sampling == factor);
        const auto highQuality = Decoder::Jpeg::Encode(rgb, 31, 23, 3, 100, sampling);
        Require(ReadFrame(highQuality).components == 3 && ReadFrame(highQuality).sampling == factor);
    }
    Require(ThrowsInvalidArgument([&] { Decoder::Jpeg::Encode(rgb, width, height, 3, 90, static_cast<Decoder::Jpeg::Sampling>(3)); }));
    Require(ThrowsInvalidArgument([&] { Decoder::Jpeg::Encode(rgb, width, height, 3, 90, Decoder::Jpeg::Sampling::Yuv444, 1, 1); }));
    Require(ThrowsInvalidArgument([&] { Decoder::Jpeg::Encode(rgb, width, height, 3, 90, Decoder::Jpeg::Sampling::Yuv444, 0x10000, 0); }));
    Require(ThrowsInvalidArgument([&] { Decoder::Jpeg::Encode(rgb, width, height, 3, 90, Decoder::Jpeg::Sampling::Yuv444, 0, 0x10000); }));

    Require(!Decoder::Jpeg::Decode({}).has_value());
    const std::vector<std::uint8_t> garbage{1, 2, 3, 4, 5, 6, 7, 8};
    Require(!Decoder::Jpeg::Decode(garbage).has_value());

    Require(Decoder::Jpeg::ScaledDimension(7, 1) == 7 && Decoder::Jpeg::ScaledDimension(7, 2) == 4);
    Require(Decoder::Jpeg::ScaledDimension(7, 4) == 2 && Decoder::Jpeg::ScaledDimension(7, 8) == 1);
    Require(Decoder::Jpeg::ScaledDimension(32, 8) == 4 && Decoder::Jpeg::ScaledDimension(33, 8) == 5 && Decoder::Jpeg::ScaledDimension(1, 8) == 1);
    Require(Decoder::Jpeg::ScaledDimension(0xFFFF, 2) == 0x8000);
    for (const std::uint32_t denominator : {0u, 3u, 16u}) {
        Require(ThrowsInvalidArgument([&] { Decoder::Jpeg::ScaledDimension(7, denominator); }));
        Require(ThrowsInvalidArgument([&] { Decoder::Jpeg::DecodeScaled(rgbJpeg, denominator); }));
    }

    const auto boxError = [](const std::vector<std::uint8_t>& source, std::uint32_t sourceWidth, std::uint32_t sourceHeight,
                             std::uint32_t channels, const Decoder::Jpeg::Image& scaled, std::uint32_t denominator) {
        long error = 0;
        for (std::uint32_t y = 0; y < scaled.height; ++y) {
            for (std::uint32_t x = 0; x < scaled.width; ++x) {
                for (std::uint32_t c = 0; c < channels; ++c) {
                    long sum = 0;
                    long count = 0;
                    for (std::uint32_t sy = y * denominator; sy < std::min(sourceHeight, (y + 1) * denominator); ++sy) {
                        for (std::uint32_t sx = x * denominator; sx < std::min(sourceWidth, (x + 1) * denominator); ++sx) {
                            sum += source[(static_cast<std::size_t>(sy) * sourceWidth + sx) * channels + c];
                            ++count;
                        }
                    }
                    const auto average = static_cast<std::uint8_t>((sum + count / 2) / count);
                    error += Difference(average, scaled.pixels[(static_cast<std::size_t>(y) * scaled.width + x) * channels + c]);
                }
            }
        }
        return error / static_cast<long>(static_cast<std::size_t>(scaled.width) * scaled.height * channels);
    };

    for (const std::uint32_t denominator : {1u, 2u, 4u, 8u}) {
        const auto scaled = Decoder::Jpeg::DecodeScaled(rgbJpeg, denominator);
        Require(scaled.has_value() && scaled->channels == 3);
        Require(scaled->width == width / denominator && scaled->height == height / denominator);
        Require(scaled->pixels.size() == static_cast<std::size_t>(scaled->width) * scaled->height * 3);
        Require(boxError(rgb, width, height, 3, *scaled, denominator) < 4);

        const auto grayScaled = Decoder::Jpeg::DecodeScaled(grayJpeg, denominator);
        Require(grayScaled.has_value() && grayScaled->channels == 1);
        Require(grayScaled->width == width / denominator && grayScaled->height == height / denominator);
        Require(boxError(gray, width, height, 1, *grayScaled, denominator) < 4);
    }

    std::vector<std::uint8_t> odd(31 * 23 * 3);
    for (std::uint32_t y = 0; y < 23; ++y) {
        for (std::uint32_t x = 0; x < 31; ++x) {
            std::uint8_t* pixel = &odd[(y * 31 + x) * 3];
            pixel[0] = static_cast<std::uint8_t>(x * 8);
            pixel[1] = static_cast<std::uint8_t>(y * 11);
            pixel[2] = static_cast<std::uint8_t>(200 - x * 2);
        }
    }
    const auto oddJpeg = Decoder::Jpeg::Encode(odd, 31, 23, 3, 95, Decoder::Jpeg::Sampling::Yuv420);
    for (const std::uint32_t denominator : {2u, 4u, 8u}) {
        const auto scaled = Decoder::Jpeg::DecodeScaled(oddJpeg, denominator);
        Require(scaled.has_value() && scaled->channels == 3);
        Require(scaled->width == Decoder::Jpeg::ScaledDimension(31, denominator) && scaled->height == Decoder::Jpeg::ScaledDimension(23, denominator));
        Require(boxError(odd, 31, 23, 3, *scaled, denominator) < 8);
    }

    RequireHalfWidthChromaInterpolation();
    auto jpeg422 = Decoder::Jpeg::Encode(odd, 31, 23, 3, 90, Decoder::Jpeg::Sampling::Yuv422);
    const auto image422 = Decoder::Jpeg::Decode(jpeg422);
    Require(image422 && image422->width == 31 && image422->height == 23 && image422->channels == 3);
    Require(boxError(odd, 31, 23, 3, *image422, 1) < 4);
    Require(IsJpeg(jpeg422));
    RequireOversizedHalfWidthChromaRefused(jpeg422);
    RequireHalfWidthChromaWithoutMemoryMatchesStbi(jpeg422);
    jpeg422.resize(jpeg422.size() - 2);
    RequireFullScaleMatchesStbi(jpeg422, 31, 23, 3);

    std::vector<std::uint8_t> grayTexture(width * height);
    for (std::uint32_t y = 0; y < height; ++y) {
        for (std::uint32_t x = 0; x < width; ++x) {
            grayTexture[y * width + x] = static_cast<std::uint8_t>(x * 29 + y * 43 + x * y * 7);
        }
    }
    const auto grayTextureJpeg = Decoder::Jpeg::Encode(grayTexture, width, height, 1, 90);
    RequireFullScaleMatchesStbi(grayTextureJpeg, width, height, 1);

    Require(!Decoder::Jpeg::DecodeScaled({}, 2).has_value());
    Require(!Decoder::Jpeg::DecodeScaled(garbage, 2).has_value());
    const std::vector<std::uint8_t> truncated(rgbJpeg.begin(), rgbJpeg.begin() + static_cast<std::ptrdiff_t>(rgbJpeg.size() / 2));
    Require(!Decoder::Jpeg::DecodeScaled(truncated, 2).has_value());

    struct PlanarCase { Decoder::Jpeg::Sampling sampling; std::uint32_t horizontal; std::uint32_t vertical; };
    for (const PlanarCase planar : {PlanarCase{Decoder::Jpeg::Sampling::Yuv444, 1, 1}, PlanarCase{Decoder::Jpeg::Sampling::Yuv422, 2, 1},
                                    PlanarCase{Decoder::Jpeg::Sampling::Yuv420, 2, 2}}) {
        constexpr std::uint32_t planarWidth = 31;
        constexpr std::uint32_t planarHeight = 23;
        const std::uint32_t lumaWidth = (planarWidth + planar.horizontal - 1) / planar.horizontal * planar.horizontal;
        const std::uint32_t lumaHeight = (planarHeight + planar.vertical - 1) / planar.vertical * planar.vertical;
        const std::uint32_t chromaWidth = lumaWidth / planar.horizontal;
        const std::uint32_t chromaHeight = lumaHeight / planar.vertical;
        const auto lumaAt = [](std::uint32_t x, std::uint32_t y) { return static_cast<std::uint8_t>(40 + 4 * x + 3 * y); };
        const auto chromaAt = [](std::uint32_t component, std::uint32_t x, std::uint32_t y) {
            return static_cast<std::uint8_t>(component == 1 ? 100 + 2 * x + y : 160 - x - 2 * y);
        };
        std::vector<std::uint8_t> planes(lumaWidth * lumaHeight + 2 * chromaWidth * chromaHeight);
        for (std::uint32_t y = 0; y < lumaHeight; ++y) {
            for (std::uint32_t x = 0; x < lumaWidth; ++x) planes[y * lumaWidth + x] = lumaAt(std::min(x, planarWidth - 1), std::min(y, planarHeight - 1));
        }
        for (std::uint32_t component = 1; component < 3; ++component) {
            std::uint8_t* plane = planes.data() + lumaWidth * lumaHeight + (component - 1) * chromaWidth * chromaHeight;
            for (std::uint32_t y = 0; y < chromaHeight; ++y) {
                for (std::uint32_t x = 0; x < chromaWidth; ++x) plane[y * chromaWidth + x] = chromaAt(component, x, y);
            }
        }
        const auto encoded = Decoder::Jpeg::EncodePlanarYuv(planes, planarWidth, planarHeight, 100, planar.sampling, 0, 0);
        const auto decoded = Decoder::Jpeg::DecodePlanarYuv(encoded, 1);
        Require(decoded.has_value() && decoded->components == 3 && decoded->width == planarWidth && decoded->height == planarHeight);
        Require(decoded->planeWidths[0] == lumaWidth && decoded->planeHeights[0] == lumaHeight);
        for (std::uint32_t component = 0; component < 3; ++component) {
            const std::uint32_t planeWidth = component == 0 ? lumaWidth : chromaWidth;
            const std::uint32_t planeHeight = component == 0 ? lumaHeight : chromaHeight;
            Require(decoded->planeWidths[component] == planeWidth && decoded->planeHeights[component] == planeHeight);
            Require(decoded->planes[component].size() == static_cast<std::size_t>(planeWidth) * planeHeight);
            const std::uint32_t visibleWidth = component == 0 ? planarWidth : (planarWidth + planar.horizontal - 1) / planar.horizontal;
            const std::uint32_t visibleHeight = component == 0 ? planarHeight : (planarHeight + planar.vertical - 1) / planar.vertical;
            for (std::uint32_t y = 0; y < visibleHeight; ++y) {
                for (std::uint32_t x = 0; x < visibleWidth; ++x) {
                    const std::uint8_t expected = component == 0 ? lumaAt(x, y) : chromaAt(component, x, y);
                    Require(Difference(expected, decoded->planes[component][y * planeWidth + x]) <= 3);
                }
            }
        }
        for (const std::uint32_t denominator : {2u, 4u, 8u}) {
            const auto scaled = Decoder::Jpeg::DecodePlanarYuv(encoded, denominator);
            Require(scaled.has_value() && scaled->components == 3);
            Require(scaled->width == Decoder::Jpeg::ScaledDimension(planarWidth, denominator) && scaled->height == Decoder::Jpeg::ScaledDimension(planarHeight, denominator));
            Require(scaled->planeWidths[0] >= scaled->width && scaled->planeHeights[0] >= scaled->height);
            Require(scaled->planeWidths[0] == scaled->planeWidths[1] * planar.horizontal && scaled->planeHeights[0] == scaled->planeHeights[1] * planar.vertical);
        }
    }

    const auto grayPlanar = Decoder::Jpeg::DecodePlanarYuv(grayJpeg, 1);
    Require(grayPlanar.has_value() && grayPlanar->components == 1 && grayPlanar->width == width && grayPlanar->height == height);
    Require(grayPlanar->planeWidths[1] == 0 && grayPlanar->planes[1].empty() && grayPlanar->planes[2].empty());
    Require(grayPlanar->planeWidths[0] == width && grayPlanar->planeHeights[0] == height);
    totalError = 0;
    for (std::size_t i = 0; i < gray.size(); ++i) totalError += Difference(gray[i], grayPlanar->planes[0][i]);
    Require(totalError / static_cast<long>(gray.size()) < 4);
    for (const std::uint32_t denominator : {0u, 3u, 16u}) {
        Require(ThrowsInvalidArgument([&] { Decoder::Jpeg::DecodePlanarYuv(rgbJpeg, denominator); }));
    }
    Require(!Decoder::Jpeg::DecodePlanarYuv({}, 1).has_value());
    Require(!Decoder::Jpeg::DecodePlanarYuv(garbage, 1).has_value());
    Require(!Decoder::Jpeg::DecodePlanarYuv(truncated, 1).has_value());

    std::vector<std::uint8_t> rgba(width * height * 4);
    std::vector<std::uint8_t> bgra(width * height * 4);
    for (std::size_t i = 0; i < static_cast<std::size_t>(width) * height; ++i) {
        rgba[i * 4 + 0] = rgb[i * 3 + 0];
        rgba[i * 4 + 1] = rgb[i * 3 + 1];
        rgba[i * 4 + 2] = rgb[i * 3 + 2];
        rgba[i * 4 + 3] = 0x7F;
        bgra[i * 4 + 0] = rgb[i * 3 + 2];
        bgra[i * 4 + 1] = rgb[i * 3 + 1];
        bgra[i * 4 + 2] = rgb[i * 3 + 0];
        bgra[i * 4 + 3] = 0x33;
    }
    const auto rgbaJpeg = Decoder::Jpeg::Encode(rgba, width, height, Decoder::Jpeg::PixelFormat::Rgba, 90);
    const auto bgraJpeg = Decoder::Jpeg::Encode(bgra, width, height, Decoder::Jpeg::PixelFormat::Bgra, 90);
    Require(rgbaJpeg == rgbJpeg);
    Require(bgraJpeg == rgbJpeg);

    const std::uint32_t customPitch = width * 4 + 16;
    std::vector<std::uint8_t> decodedRgba(static_cast<std::size_t>(customPitch) * height, 0x55);
    std::vector<std::uint8_t> decodedBgra(static_cast<std::size_t>(customPitch) * height, 0x55);
    std::uint32_t outW = 0;
    std::uint32_t outH = 0;
    std::uint32_t outC = 0;
    Require(Decoder::Jpeg::DecodeInto(rgbJpeg, 1, Decoder::Jpeg::PixelFormat::Rgba, decodedRgba, customPitch, outW, outH, outC));
    Require(outW == width && outH == height && outC == 3);
    Require(Decoder::Jpeg::DecodeInto(rgbJpeg, 1, Decoder::Jpeg::PixelFormat::Bgra, decodedBgra, customPitch, outW, outH, outC));
    Require(outW == width && outH == height && outC == 3);
    for (std::uint32_t y = 0; y < height; ++y) {
        for (std::uint32_t x = 0; x < width; ++x) {
            const std::size_t srcIdx = (static_cast<std::size_t>(y) * width + x) * 3;
            const std::size_t dstIdx = static_cast<std::size_t>(y) * customPitch + static_cast<std::size_t>(x) * 4;
            Require(decodedRgba[dstIdx + 0] == rgbImage->pixels[srcIdx + 0]);
            Require(decodedRgba[dstIdx + 1] == rgbImage->pixels[srcIdx + 1]);
            Require(decodedRgba[dstIdx + 2] == rgbImage->pixels[srcIdx + 2]);
            Require(decodedRgba[dstIdx + 3] == 0xFF);
            Require(decodedBgra[dstIdx + 0] == rgbImage->pixels[srcIdx + 2]);
            Require(decodedBgra[dstIdx + 1] == rgbImage->pixels[srcIdx + 1]);
            Require(decodedBgra[dstIdx + 2] == rgbImage->pixels[srcIdx + 0]);
            Require(decodedBgra[dstIdx + 3] == 0xFF);
        }
        for (std::uint32_t pad = width * 4; pad < customPitch; ++pad) {
            Require(decodedRgba[static_cast<std::size_t>(y) * customPitch + pad] == 0x55);
            Require(decodedBgra[static_cast<std::size_t>(y) * customPitch + pad] == 0x55);
        }
    }

    std::vector<std::uint8_t> decodedGray(static_cast<std::size_t>(width) * height);
    Require(Decoder::Jpeg::DecodeInto(grayJpeg, 1, Decoder::Jpeg::PixelFormat::Gray, decodedGray, 0, outW, outH, outC));
    Require(outW == width && outH == height && outC == 1);
    Require(decodedGray == grayImage->pixels);

    return 0;
}
