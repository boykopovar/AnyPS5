#include "RdnaDecoder/RdnaDescriptorFormat.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <span>
#include <string>

using namespace ShaderRecompiler;

namespace {

int failures = 0;

void Check(bool condition, const std::string& what) {
    if (condition) return;
    std::fprintf(stderr, "%s\n", what.c_str());
    ++failures;
}

constexpr std::uint32_t Unorm = 0u;
constexpr std::uint32_t Snorm = 1u;
constexpr std::uint32_t Float = 7u;
constexpr std::uint32_t Srgb = 9u;

struct ImageFormatCase {
    const char* name;
    std::uint32_t dataFormat;
    std::uint32_t numberFormat;
    IrBufferFormat format;
};

constexpr std::array<ImageFormatCase, 22> ImageOnlyFormats{{
    {"8 SRGB", 1u, Srgb, IrBufferFormat::Format8Srgb},
    {"8_8 SRGB", 3u, Srgb, IrBufferFormat::Format8_8Srgb},
    {"8_8_8_8 SRGB", 10u, Srgb, IrBufferFormat::Format8_8_8_8Srgb},
    {"5_6_5 UNORM", 16u, Unorm, IrBufferFormat::Format5_6_5UNorm},
    {"1_5_5_5 UNORM", 17u, Unorm, IrBufferFormat::Format5_5_5_1UNorm},
    {"5_5_5_1 UNORM", 18u, Unorm, IrBufferFormat::Format1_5_5_5UNorm},
    {"4_4_4_4 UNORM", 19u, Unorm, IrBufferFormat::Format4_4_4_4UNorm},
    {"5_9_9_9 FLOAT", 34u, Float, IrBufferFormat::Format9_9_9_5Float},
    {"BC1 UNORM", 35u, Unorm, IrBufferFormat::Bc1UNorm},
    {"BC1 SRGB", 35u, Srgb, IrBufferFormat::Bc1Srgb},
    {"BC2 UNORM", 36u, Unorm, IrBufferFormat::Bc2UNorm},
    {"BC2 SRGB", 36u, Srgb, IrBufferFormat::Bc2Srgb},
    {"BC3 UNORM", 37u, Unorm, IrBufferFormat::Bc3UNorm},
    {"BC3 SRGB", 37u, Srgb, IrBufferFormat::Bc3Srgb},
    {"BC4 UNORM", 38u, Unorm, IrBufferFormat::Bc4UNorm},
    {"BC4 SNORM", 38u, Snorm, IrBufferFormat::Bc4SNorm},
    {"BC5 UNORM", 39u, Unorm, IrBufferFormat::Bc5UNorm},
    {"BC5 SNORM", 39u, Snorm, IrBufferFormat::Bc5SNorm},
    {"BC6 UNORM", 40u, Unorm, IrBufferFormat::Bc6UFloat},
    {"BC6 SNORM", 40u, Snorm, IrBufferFormat::Bc6SFloat},
    {"BC7 UNORM", 41u, Unorm, IrBufferFormat::Bc7UNorm},
    {"BC7 SRGB", 41u, Srgb, IrBufferFormat::Bc7Srgb},
}};

void ImageOnlyFormatsConvert() {
    for (const auto& item : ImageOnlyFormats) {
        Check(GcnImageFormat(item.dataFormat, item.numberFormat) == static_cast<std::uint32_t>(item.format), std::string("GCN ") + item.name + " did not become its RDNA image format");
    }
}

void ConvertedDescriptorsCarryTheFormat() {
    for (const auto& item : ImageOnlyFormats) {
        std::array<std::uint32_t, 8> gcn{};
        gcn[1] = (item.dataFormat << 20u) | (item.numberFormat << 26u);
        gcn[3] = static_cast<std::uint32_t>(ImageType::Color2D) << 28u;
        const auto words = GcnImageWords(std::span<const std::uint32_t, 8>(gcn));
        Check(((words[1] >> 20u) & 0x1ffu) == static_cast<std::uint32_t>(item.format), std::string("a GCN ") + item.name + " image descriptor did not carry its RDNA format");
    }
}

}

int main() {
    try {
        ImageOnlyFormatsConvert();
        ConvertedDescriptorsCarryTheFormat();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    if (failures == 0) std::puts("GCN image format tests passed");
    return failures == 0 ? 0 : 1;
}
