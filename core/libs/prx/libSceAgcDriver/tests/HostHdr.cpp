#include "prx/libSceAgcDriver/Execution/include/DisplayBuffer.hpp"
#include "prx/libSceAgcDriver/Execution/include/DisplayFormat.hpp"
#include "prx/libSceAgcDriver/Execution/include/HostHdr.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DccMetadata.hpp"
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

int failures = 0;

void Expect(bool condition, const std::string& what) {
    if (condition) return;
    std::fprintf(stderr, "FAIL: %s\n", what.c_str());
    ++failures;
}

void resetHost() {
    AgcDriverSetHostDisplayHdr_nid_postfix({});
    AgcDriverSetSurfaceHdr10_nid_postfix(false);
    AgcDriverNoteReportedToneMapPeak_nid_postfix(0.0f);
}

void dynamicRangeChoice() {
    using AgcDriver::DynamicRangeSurfaceFormat;
    constexpr std::uint64_t rgbPq = 0x8100070422000000ull;
    constexpr std::uint64_t bgrPq = 0x8100070400000000ull;
    const std::array<VkSurfaceFormatKHR, 3> hdr{{{VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR}, {VK_FORMAT_A2B10G10R10_UNORM_PACK32, VK_COLOR_SPACE_HDR10_ST2084_EXT}, {VK_FORMAT_A2R10G10B10_UNORM_PACK32, VK_COLOR_SPACE_HDR10_ST2084_EXT}}};
    const auto sdr = [](VkSurfaceFormatKHR format) { return format.format == VK_FORMAT_B8G8R8A8_UNORM && format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR; };
    Expect(sdr(DynamicRangeSurfaceFormat(hdr, rgbPq, false)), "a PQ buffer without HDR output does not get the SDR swapchain");
    for (const auto pixelFormat : {0x8000000000000000ull, 0x8100000022000000ull, 0xc001000622000000ull}) Expect(sdr(DynamicRangeSurfaceFormat(hdr, pixelFormat, true)), "an SDR buffer with HDR output does not get the SDR swapchain");
    const auto red = DynamicRangeSurfaceFormat(hdr, rgbPq, true);
    const auto blue = DynamicRangeSurfaceFormat(hdr, bgrPq, true);
    Expect(red.format == VK_FORMAT_A2B10G10R10_UNORM_PACK32 && red.colorSpace == VK_COLOR_SPACE_HDR10_ST2084_EXT && blue.format == VK_FORMAT_A2R10G10B10_UNORM_PACK32 && blue.colorSpace == VK_COLOR_SPACE_HDR10_ST2084_EXT, "a PQ buffer with HDR output does not get the HDR10 swapchain in its own order");
    bool refused = false;
    try {
        static_cast<void>(DynamicRangeSurfaceFormat(std::span(hdr).first(1), rgbPq, true));
    } catch (const std::exception&) {
        refused = true;
    }
    Expect(refused, "HDR output without an HDR10 surface format is presented SDR silently");
    const std::uint32_t word = 600u | (500u << 10u) | (300u << 20u) | (3u << 30u);
    const auto low = AgcDriver::PqClearColor(word, true);
    const auto high = AgcDriver::PqClearColor(word, false);
    Expect(low == std::array<float, 4>{600.0f / 1023.0f, 500.0f / 1023.0f, 300.0f / 1023.0f, 1.0f} && high == std::array<float, 4>{300.0f / 1023.0f, 500.0f / 1023.0f, 600.0f / 1023.0f, 1.0f}, "a PQ clear texel does not give its 10-bit codes in RGBA order");
}

void displayDescription() {
    using AgcDriver::DisplayHdrFromOutput;
    const auto hdr = DisplayHdrFromOutput(true, 1015.0f, 0.005f, 640.0f);
    Expect(hdr.hdr && hdr.maxLuminance == 1015.0f && hdr.minLuminance == 0.005f && hdr.maxFullFrameLuminance == 640.0f, "an HDR10 output's luminance is not kept");
    Expect(!DisplayHdrFromOutput(false, 1015.0f, 0.005f, 640.0f).hdr, "an SDR output is described as HDR");
    for (const float peak : {0.0f, 0.5f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()}) {
        const auto undescribed = DisplayHdrFromOutput(true, peak, 0.005f, 640.0f);
        Expect(undescribed.hdr && undescribed.maxLuminance == 1000.0f && undescribed.minLuminance == 0.0f && undescribed.maxFullFrameLuminance == 1000.0f, "an HDR10 output without a usable peak luminance does not get the default luminance");
    }
    const auto partial = DisplayHdrFromOutput(true, 600.0f, -1.0f, 0.0f);
    Expect(partial.hdr && partial.minLuminance == 0.0f && partial.maxFullFrameLuminance == 600.0f, "an unusable black level or full-frame peak is kept");
    const auto inverted = DisplayHdrFromOutput(true, 400.0f, 500.0f, 900.0f);
    Expect(inverted.hdr && inverted.minLuminance == 0.0f && inverted.maxFullFrameLuminance == 400.0f, "a black level or full-frame peak above the peak is kept");
}

void surfaceFormats() {
    using AgcDriver::Hdr10SurfaceFormat;
    const std::array<VkSurfaceFormatKHR, 2> sdr{{{VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR}, {VK_FORMAT_A2B10G10R10_UNORM_PACK32, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR}}};
    Expect(!Hdr10SurfaceFormat(sdr, VK_FORMAT_A2B10G10R10_UNORM_PACK32), "an SDR surface offers HDR10");
    const std::array<VkSurfaceFormatKHR, 1> floatOnly{{{VK_FORMAT_R16G16B16A16_SFLOAT, VK_COLOR_SPACE_HDR10_ST2084_EXT}}};
    Expect(!Hdr10SurfaceFormat(floatOnly, VK_FORMAT_UNDEFINED), "a float HDR10 surface offers a 10-bit HDR10 swapchain");
    const std::array<VkSurfaceFormatKHR, 3> both{{{VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR}, {VK_FORMAT_A2B10G10R10_UNORM_PACK32, VK_COLOR_SPACE_HDR10_ST2084_EXT}, {VK_FORMAT_A2R10G10B10_UNORM_PACK32, VK_COLOR_SPACE_HDR10_ST2084_EXT}}};
    for (const auto preferred : {VK_FORMAT_A2B10G10R10_UNORM_PACK32, VK_FORMAT_A2R10G10B10_UNORM_PACK32}) {
        const auto chosen = Hdr10SurfaceFormat(both, preferred);
        Expect(chosen && chosen->format == preferred && chosen->colorSpace == VK_COLOR_SPACE_HDR10_ST2084_EXT, "the display buffer's own 10-bit order is not preferred");
    }
    const auto first = Hdr10SurfaceFormat(both, VK_FORMAT_B8G8R8A8_UNORM);
    Expect(first && first->format == VK_FORMAT_A2B10G10R10_UNORM_PACK32, "a preferred format that is not 10-bit HDR10 is chosen");
    const std::array<VkSurfaceFormatKHR, 1> blueLow{{{VK_FORMAT_A2R10G10B10_UNORM_PACK32, VK_COLOR_SPACE_HDR10_ST2084_EXT}}};
    const auto only = Hdr10SurfaceFormat(blueLow, VK_FORMAT_A2B10G10R10_UNORM_PACK32);
    Expect(only && only->format == VK_FORMAT_A2R10G10B10_UNORM_PACK32, "the only 10-bit HDR10 format is not chosen");
}

void whiteLevels() {
    AgcDriver::HostHdrStatus status{};
    Expect(AgcDriver::ToneMapPeakNits(status) == 100.0f && AgcDriver::PqToSdrWhiteNits(status) == 100.0f, "an SDR host does not use SDR reference white");
    status.available = true;
    status.display = AgcDriver::DisplayHdrFromOutput(true, 800.0f, 0.01f, 400.0f);
    Expect(AgcDriver::ToneMapPeakNits(status) == 800.0f && AgcDriver::PqToSdrWhiteNits(status) == 800.0f, "an HDR host that was never asked does not use the display's peak");
    status.available = false;
    status.reportedToneMapPeak = 800.0f;
    Expect(AgcDriver::ToneMapPeakNits(status) == 100.0f && AgcDriver::PqToSdrWhiteNits(status) == 800.0f, "the peak the title was told is not the white level after HDR went away");
}

void hostState() {
    resetHost();
    const auto initial = AgcDriver::CurrentHostHdr();
    Expect(!initial.available && !initial.display.hdr && !initial.surfaceHdr10 && initial.reportedToneMapPeak == 0.0f, "HDR output is available after the host was reset");
    AgcDriverSetSurfaceHdr10_nid_postfix(true);
    auto status = AgcDriver::CurrentHostHdr();
    Expect(!status.available && status.generation == initial.generation, "a surface offering HDR10 makes HDR output available on an SDR display");
    AgcDriverSetHostDisplayHdr_nid_postfix(AgcDriver::DisplayHdrFromOutput(true, 800.0f, 0.01f, 400.0f));
    status = AgcDriver::CurrentHostHdr();
    Expect(status.available && status.generation != initial.generation && status.displayGeneration != initial.displayGeneration, "an HDR10 display and surface do not make HDR output available");
    Expect(status.display.maxLuminance == 800.0f && status.display.minLuminance == 0.01f && status.display.maxFullFrameLuminance == 400.0f, "the display's luminance is not published");
    const auto available = status.generation;
    AgcDriverSetHostDisplayHdr_nid_postfix(AgcDriver::DisplayHdrFromOutput(true, 800.0f, 0.01f, 400.0f));
    Expect(AgcDriver::CurrentHostHdr().generation == available, "an unchanged display report changes the generation");
    AgcDriverSetHostDisplayHdr_nid_postfix(AgcDriver::DisplayHdrFromOutput(true, 1000.0f, 0.01f, 400.0f));
    status = AgcDriver::CurrentHostHdr();
    Expect(status.available && status.generation != available && status.display.maxLuminance == 1000.0f, "a new peak luminance is not announced");
    const auto moved = status.generation;
    AgcDriverSetSurfaceHdr10_nid_postfix(false);
    status = AgcDriver::CurrentHostHdr();
    Expect(!status.available && status.generation != moved, "a surface without HDR10 leaves HDR output available");
    const auto lost = status.generation;
    AgcDriverSetHostDisplayHdr_nid_postfix(AgcDriver::DisplayHdrFromOutput(true, 600.0f, 0.01f, 400.0f));
    status = AgcDriver::CurrentHostHdr();
    Expect(!status.available && status.generation == lost && status.displayGeneration != initial.displayGeneration, "a display change without HDR output is announced as an output change");
    AgcDriverSetSurfaceHdr10_nid_postfix(true);
    AgcDriverSetHostDisplayHdr_nid_postfix({});
    Expect(!AgcDriver::CurrentHostHdr().available, "a display switched to SDR leaves HDR output available");
}

void forceSdr() {
    resetHost();
#ifdef _WIN32
    _putenv_s("APS5_FORCE_SDR", "1");
#else
    setenv("APS5_FORCE_SDR", "1", 1);
#endif
    AgcDriverSetSurfaceHdr10_nid_postfix(true);
    AgcDriverSetHostDisplayHdr_nid_postfix(AgcDriver::DisplayHdrFromOutput(true, 800.0f, 0.01f, 400.0f));
    const auto forced = AgcDriver::CurrentHostHdr();
    Expect(!forced.available && forced.display.hdr && forced.surfaceHdr10, "forcing SDR does not suppress HDR availability while preserving host capabilities");
    Expect(AgcDriver::ToneMapPeakNits(forced) == 100.0f, "forcing SDR does not report SDR reference white");
#ifdef _WIN32
    _putenv_s("APS5_FORCE_SDR", "");
#else
    unsetenv("APS5_FORCE_SDR");
#endif
    AgcDriverSetSurfaceHdr10_nid_postfix(true);
    const auto restored = AgcDriver::CurrentHostHdr();
    Expect(restored.available && restored.generation != forced.generation, "removing the SDR override does not restore HDR availability");
    resetHost();
}

void reportedWhiteLevel() {
    resetHost();
    constexpr std::uint64_t rgbPq = 0x8100070422000000ull;
    const std::uint32_t word = 700u | (700u << 10u) | (700u << 20u) | (3u << 30u);
    std::array<std::byte, 4> source{};
    std::memcpy(source.data(), &word, 4);
    const AgcDriver::DisplayBuffer linear{65536, rgbPq, 1, 1, 1, 0};
    const auto sdr = AgcDriver::DecodeDisplayBuffer(linear, source);
    Expect(std::to_integer<unsigned>(sdr[0]) == 255, "a 537 nit grey is not white for a title told 100 nits");
    AgcDriverNoteReportedToneMapPeak_nid_postfix(1000.0f);
    const auto told = AgcDriver::DecodeDisplayBuffer(linear, source);
    const auto expected = AgcDriver::PqToSdrPixel(word, true, 1000.0f);
    Expect(std::memcmp(told.data(), expected.data(), 4) == 0 && std::to_integer<unsigned>(told[0]) == 252, "a linear PQ display buffer is not converted for the peak the title was told");
    const AgcDriver::DisplayBuffer cleared{65536, rgbPq, 128, 128, 0, 0, 0x20000, word};
    const auto clear = AgcDriver::DisplayBufferClearPixel(cleared, AgcDriver::Graphics::DccKeys::ClearRegister);
    Expect(std::memcmp(clear.data(), expected.data(), 4) == 0, "a PQ DCC clear value is not converted for the peak the title was told");
    const auto raw = AgcDriver::DisplayBufferClearTexel(cleared, AgcDriver::Graphics::DccKeys::ClearRegister);
    Expect(std::memcmp(raw.data(), &word, 4) == 0, "the raw PQ clear texel is not kept for the HDR10 swapchain");
    std::array<std::byte, 16> texels{};
    for (std::size_t i = 0; i < texels.size(); ++i) texels[i] = static_cast<std::byte>(i * 37u + 5u);
    const auto rows = AgcDriver::DisplayBufferTexels({65536, rgbPq, 1, 2, 1, 2}, texels);
    Expect(rows.size() == 8 && std::memcmp(rows.data(), texels.data(), 4) == 0 && std::memcmp(rows.data() + 4, texels.data() + 8, 4) == 0, "raw linear PQ texels are not read row by row unchanged");
}

void tableDecodeMatchesTexelOffsets() {
    resetHost();
    struct Shape {
        std::uint64_t format;
        std::uint32_t width;
        std::uint32_t height;
        std::uint32_t tiling;
        std::uint32_t pitch;
        std::uint32_t alignment;
    };
    const std::array<Shape, 8> shapes{{
        {0x8000000000000000ull, 259, 137, 0, 0, 65536},
        {0x8100000022000000ull, 131, 70, 1, 160, 65536},
        {0x8000000022000000ull, 300, 90, AgcDriver::DisplayTilingGcn, 384, 4096},
        {0x8100070422000000ull, 141, 33, AgcDriver::DisplayTilingGcn, 256, 4096},
        {0xc001000622000000ull, 200, 67, 0, 0, 65536},
        {0xc001000600000000ull, 97, 41, 1, 128, 65536},
        {0x8000000000000000ull, 300, 90, AgcDriver::DisplayTilingGcn, 384, 4096},
        {0x8000000000000000ull, 259, 137, 0, 0, 65536},
    }};
    for (const auto& shape : shapes) {
        AgcDriver::DisplayBuffer buffer{65536, shape.format, shape.width, shape.height, shape.tiling, shape.pitch};
        buffer.alignment = shape.alignment;
        const auto texelBytes = AgcDriver::DisplayTexelBytes(shape.format);
        std::vector<std::byte> source(AgcDriver::DisplayBufferSize(buffer));
        for (std::size_t i = 0; i < source.size(); ++i) source[i] = static_cast<std::byte>((i * 2654435761u) >> 13u);
        const auto pixels = AgcDriver::DecodeDisplayBuffer(buffer, source);
        const AgcDriver::DisplayBuffer single{65536, shape.format, 1, 1, 1, 0};
        bool same = pixels.size() == static_cast<std::size_t>(shape.width) * shape.height * 4u;
        for (std::uint32_t y = 0; same && y < shape.height; ++y) {
            for (std::uint32_t x = 0; same && x < shape.width; ++x) {
                const auto offset = AgcDriver::DisplayBufferOffset(buffer, x, y);
                const auto expected = AgcDriver::DecodeDisplayBuffer(single, std::span(source).subspan(offset, texelBytes));
                same = std::memcmp(pixels.data() + (static_cast<std::size_t>(y) * shape.width + x) * 4u, expected.data(), 4) == 0;
            }
        }
        Expect(same, "a display buffer decode does not read every texel from its texel offset");
        if (texelBytes == 4u) {
            const auto raw = AgcDriver::DisplayBufferTexels(buffer, source);
            bool rawSame = true;
            for (std::uint32_t y = 0; rawSame && y < shape.height; ++y) {
                for (std::uint32_t x = 0; rawSame && x < shape.width; ++x) rawSame = std::memcmp(raw.data() + (static_cast<std::size_t>(y) * shape.width + x) * 4u, source.data() + AgcDriver::DisplayBufferOffset(buffer, x, y), 4) == 0;
            }
            Expect(rawSame, "raw display texels are not read from their texel offsets");
        }
    }
}

void srgbEncodeLutMatchesReference() {
    const auto reference = [](float linear) -> std::uint8_t {
        if (!(linear > 0.0f)) return 0u;
        const float v = std::min(linear, 1.0f);
        const float encoded = v <= 0.0031308f ? 12.92f * v : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f;
        return static_cast<std::uint8_t>(std::floor(encoded * 255.0f + 0.5f));
    };
    const auto& lut = AgcDriver::SrgbEncodeLut();
    const auto close = [](std::uint8_t left, std::uint8_t right) {
#if defined(ANYPS5_ENABLE_ASAN)
        return left > right ? left - right <= 1u : right - left <= 1u;
#else
        return left == right;
#endif
    };
    const auto same = [&](const std::array<std::uint8_t, 4>& left, const std::array<std::uint8_t, 4>& right) {
        return left[3] == right[3] && close(left[0], right[0]) && close(left[1], right[1]) && close(left[2], right[2]);
    };
    bool edgesExact = true;
    for (const float edge : {-std::numeric_limits<float>::infinity(), -1.0f, -0.0f, 0.0f, std::numeric_limits<float>::denorm_min(), 0.0031308f, 1.0f, 2.0f, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()}) {
        edgesExact = edgesExact && AgcDriver::SrgbEncode8(edge) == reference(edge);
    }
    bool thresholdsClose = true;
    for (const auto bits : lut.threshold) {
        for (int delta = -2; delta <= 2; ++delta) {
            const auto candidate = static_cast<std::uint32_t>(static_cast<std::int64_t>(bits) + delta);
            const float value = std::bit_cast<float>(candidate);
            thresholdsClose = thresholdsClose && close(AgcDriver::SrgbEncode8(value), reference(value));
        }
    }
    Expect(edgesExact && thresholdsClose, "the sRGB encode LUT differs from the reference transfer function");
    const auto directPqToSdr = [&](std::uint32_t word, bool redLow, float whiteNits) -> std::array<std::uint8_t, 4> {
        const auto& nits = AgcDriver::PqEotfNits();
        const float referenceWhite = AgcDriver::PqReferenceWhite(whiteNits);
        const float low = nits[word & 0x3ffu] / referenceWhite;
        const float green = nits[(word >> 10u) & 0x3ffu] / referenceWhite;
        const float high = nits[(word >> 20u) & 0x3ffu] / referenceWhite;
        const float r2020 = redLow ? low : high;
        const float b2020 = redLow ? high : low;
        std::array<float, 3> rgb{
            std::max(1.6604910f * r2020 - 0.5876411f * green - 0.0728499f * b2020, 0.0f),
            std::max(-0.1245505f * r2020 + 1.1328999f * green - 0.0083494f * b2020, 0.0f),
            std::max(-0.0181508f * r2020 - 0.1005789f * green + 1.1187297f * b2020, 0.0f)};
        const float luminance = 0.2126f * rgb[0] + 0.7152f * rgb[1] + 0.0722f * rgb[2];
        if (luminance > 0.0f) {
            float mapped = luminance;
            if (luminance > AgcDriver::PqToneMapKnee) {
                const float t = (luminance - AgcDriver::PqToneMapKnee) / (1.0f - AgcDriver::PqToneMapKnee);
                const float w = (whiteNits / referenceWhite - AgcDriver::PqToneMapKnee) / (1.0f - AgcDriver::PqToneMapKnee);
                mapped = AgcDriver::PqToneMapKnee + (1.0f - AgcDriver::PqToneMapKnee) * t * (1.0f + t / (w * w)) / (1.0f + t);
            }
            const float scale = mapped / luminance;
            for (auto& channel : rgb) channel = std::min(channel * scale, 1.0f);
        }
        return {reference(rgb[2]), reference(rgb[1]), reference(rgb[0]), 0xff};
    };
    for (const float whiteNits : {100.0f, 203.0f, 800.0f, 1000.0f, 4000.0f}) {
        const AgcDriver::PqToSdrConverter converter(whiteNits);
        bool pqSame = true;
        for (std::uint32_t code = 0; pqSame && code < 1024u; ++code) {
            const std::uint32_t word = code | (code << 10u) | (code << 20u) | (3u << 30u);
            pqSame = same(converter.Convert(word, true), directPqToSdr(word, true, whiteNits))
                && same(converter.Convert(word, false), directPqToSdr(word, false, whiteNits));
        }
        for (std::uint32_t r = 500u; pqSame && r < 1024u; r += 11u) {
            for (std::uint32_t g = 500u; pqSame && g < 1024u; g += 13u) {
                for (std::uint32_t b = 500u; pqSame && b < 1024u; b += 17u) {
                    const std::uint32_t word = r | (g << 10u) | (b << 20u) | (3u << 30u);
                    pqSame = same(converter.Convert(word, true), directPqToSdr(word, true, whiteNits))
                        && same(converter.Convert(word, false), directPqToSdr(word, false, whiteNits));
                }
            }
        }
        Expect(pqSame, "the PQ to SDR converter differs from direct t / (w * w) reference on highlights");
    }
}

void goldenDecodeValues() {
    resetHost();
    const auto checkPixel = [](const std::vector<std::byte>& decoded, std::uint32_t width, std::uint32_t x, std::uint32_t y, std::array<std::uint8_t, 4> expected) {
        const auto base = (static_cast<std::size_t>(y) * width + x) * 4u;
        return std::to_integer<std::uint8_t>(decoded[base]) == expected[0]
            && std::to_integer<std::uint8_t>(decoded[base + 1u]) == expected[1]
            && std::to_integer<std::uint8_t>(decoded[base + 2u]) == expected[2]
            && std::to_integer<std::uint8_t>(decoded[base + 3u]) == expected[3];
    };
    const auto verifyFormat = [&](std::uint64_t format, std::uint32_t tiling, std::uint32_t width, std::uint32_t height, std::uint32_t pitch, std::uint32_t alignment, const void* texelA, const void* texelB, std::size_t texelBytes, std::array<std::uint8_t, 4> expectedA, std::array<std::uint8_t, 4> expectedB) {
        AgcDriver::DisplayBuffer buffer{65536, format, width, height, tiling, pitch};
        buffer.alignment = alignment;
        std::vector<std::byte> source(AgcDriver::DisplayBufferSize(buffer), std::byte{0});
        const std::uint32_t ax = width > 1u ? 1u : 0u;
        const std::uint32_t ay = height > 1u ? 1u : 0u;
        const std::uint32_t bx = width - 1u;
        const std::uint32_t by = height - 1u;
        std::memcpy(source.data() + AgcDriver::DisplayBufferOffset(buffer, ax, ay), texelA, texelBytes);
        std::memcpy(source.data() + AgcDriver::DisplayBufferOffset(buffer, bx, by), texelB, texelBytes);
        const auto decoded = AgcDriver::DecodeDisplayBuffer(buffer, source);
        return checkPixel(decoded, width, ax, ay, expectedA) && checkPixel(decoded, width, bx, by, expectedB);
    };

    const std::array<std::uint8_t, 4> unormA{0x12u, 0x34u, 0x56u, 0x78u};
    const std::array<std::uint8_t, 4> unormB{0xfeu, 0xdcu, 0xbau, 0x98u};
    for (const auto [tiling, pitch, align] : {std::array{1u, 160u, 65536u}, std::array{0u, 0u, 65536u}, std::array{AgcDriver::DisplayTilingGcn, 256u, 4096u}}) {
        Expect(verifyFormat(0x8000000000000000ull, tiling, 131u, 67u, pitch, align, unormA.data(), unormB.data(), 4u, {0x12u, 0x34u, 0x56u, 0x78u}, {0xfeu, 0xdcu, 0xbau, 0x98u}), "golden Bgra8Unorm decode mismatch");
        Expect(verifyFormat(0x8000000022000000ull, tiling, 131u, 67u, pitch, align, unormA.data(), unormB.data(), 4u, {0x56u, 0x34u, 0x12u, 0x78u}, {0xbau, 0xdcu, 0xfeu, 0x98u}), "golden Rgba8Unorm decode mismatch");
    }

    const std::uint32_t tenBitA = 0x3acu | (0x255u << 10u) | (0x17bu << 20u) | (0x1u << 30u);
    const std::uint32_t tenBitB = 0x004u | (0x3ffu << 10u) | (0x200u << 20u) | (0x2u << 30u);
    for (const auto [tiling, pitch, align] : {std::array{1u, 160u, 65536u}, std::array{0u, 0u, 65536u}, std::array{AgcDriver::DisplayTilingGcn, 256u, 4096u}}) {
        Expect(verifyFormat(0x8100000022000000ull, tiling, 131u, 67u, pitch, align, &tenBitA, &tenBitB, 4u, {0x5eu, 0x95u, 0xebu, 0xffu}, {0x80u, 0xffu, 0x01u, 0xffu}), "golden Rgb10A2Unorm decode mismatch");
        Expect(verifyFormat(0x8100000000000000ull, tiling, 131u, 67u, pitch, align, &tenBitA, &tenBitB, 4u, {0xebu, 0x95u, 0x5eu, 0xffu}, {0x01u, 0xffu, 0x80u, 0xffu}), "golden Bgr10A2Unorm decode mismatch");
    }

    const std::array<std::uint16_t, 4> halfA{0x3400u, 0x3800u, 0x3c00u, 0x3800u};
    const std::array<std::uint16_t, 4> halfB{0x0000u, 0x3400u, 0x3800u, 0x3c00u};
    for (const auto [tiling, pitch, align] : {std::array{1u, 160u, 65536u}, std::array{0u, 0u, 65536u}}) {
        Expect(verifyFormat(0xc001000622000000ull, tiling, 131u, 67u, pitch, align, halfA.data(), halfB.data(), 8u, {0xffu, 0xbcu, 0x89u, 0x80u}, {0xbcu, 0x89u, 0x00u, 0xffu}), "golden Rgba16Float decode mismatch");
        Expect(verifyFormat(0xc001000600000000ull, tiling, 131u, 67u, pitch, align, halfA.data(), halfB.data(), 8u, {0x89u, 0xbcu, 0xffu, 0x80u}, {0x00u, 0x89u, 0xbcu, 0xffu}), "golden Bgra16Float decode mismatch");
    }
}

void displayBufferCacheAndBoundaries() {
    resetHost();
    const auto rejectBuffer = [](const AgcDriver::DisplayBuffer& buffer) {
        try {
            static_cast<void>(AgcDriver::DisplayBufferSize(buffer));
            return false;
        } catch (const std::exception&) {
            return true;
        }
    };
    Expect(rejectBuffer({65536, 0x8000000000000000ull, 0, 16, 0, 0}), "zero display width was accepted");
    Expect(rejectBuffer({65536, 0x8000000000000000ull, 16, 0, 0, 0}), "zero display height was accepted");
    Expect(rejectBuffer({65536, 0x8000000000000000ull, 128, 16, 1, 64}), "linear pitch smaller than width was accepted");
    Expect(rejectBuffer({65536, 0x8000000000000000ull, 256, 16, AgcDriver::DisplayTilingGcn, 128, 0, 0, 4096}), "GCN pitch smaller than width was accepted");

    struct Shape {
        std::uint64_t format;
        std::uint32_t width;
        std::uint32_t height;
        std::uint32_t tiling;
        std::uint32_t pitch;
        std::uint32_t alignment;
    };
    const std::array<Shape, 7> drsShapes{{
        {0x8000000000000000ull, 131, 67, 0, 0, 65536},
        {0x8000000022000000ull, 133, 69, 0, 0, 65536},
        {0x8100070422000000ull, 137, 71, 0, 0, 65536},
        {0x8000000000000000ull, 139, 73, AgcDriver::DisplayTilingGcn, 256, 4096},
        {0x8000000022000000ull, 141, 75, AgcDriver::DisplayTilingGcn, 256, 4096},
        {0x8000000000000000ull, 143, 77, 1, 160, 65536},
        {0x8000000000000000ull, 131, 67, 0, 0, 65536},
    }};
    bool threadOk = true;
    std::thread worker([&] {
        for (int pass = 0; pass < 2 && threadOk; ++pass) {
            for (const auto& shape : drsShapes) {
                AgcDriver::DisplayBuffer buffer{65536, shape.format, shape.width, shape.height, shape.tiling, shape.pitch};
                buffer.alignment = shape.alignment;
                std::vector<std::byte> source(AgcDriver::DisplayBufferSize(buffer));
                for (std::size_t i = 0; i < source.size(); ++i) source[i] = static_cast<std::byte>((i * 2246822519u) >> 17u);
                const auto raw = AgcDriver::DisplayBufferTexels(buffer, source);
                for (std::uint32_t y = 0; threadOk && y < shape.height; y += 7u) {
                    for (std::uint32_t x = 0; threadOk && x < shape.width; x += 11u) {
                        threadOk = std::memcmp(raw.data() + (static_cast<std::size_t>(y) * shape.width + x) * 4u, source.data() + AgcDriver::DisplayBufferOffset(buffer, x, y), 4) == 0;
                    }
                }
            }
        }
    });
    worker.join();
    Expect(threadOk, "worker thread DRS cache cycling produced mismatched display texels");
}

}

int main() {
    dynamicRangeChoice();
    displayDescription();
    surfaceFormats();
    whiteLevels();
    hostState();
    reportedWhiteLevel();
    forceSdr();
    tableDecodeMatchesTexelOffsets();
    srgbEncodeLutMatchesReference();
    goldenDecodeValues();
    displayBufferCacheAndBoundaries();
    if (failures != 0) return 1;
    std::puts("host HDR tests passed");
    return 0;
}
