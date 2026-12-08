#include "SpirvBackend/SpirvBufferFormat.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>
#include <string_view>

namespace {

using namespace ShaderRecompiler;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "SpirvBufferFormat check failed at line %u\n", static_cast<unsigned>(location.line()));
    std::abort();
}

template <typename TFn>
void ExpectThrows(TFn&& fn, std::string_view part, std::source_location location = std::source_location::current()) {
    try {
        fn();
    } catch (const std::runtime_error& error) {
        if (std::string_view(error.what()).find(part) != std::string_view::npos) return;
        std::fprintf(stderr, "Unexpected error at line %u: %s\n", static_cast<unsigned>(location.line()), error.what());
        std::abort();
    }
    std::fprintf(stderr, "Expected throw containing '%.*s' at line %u\n", static_cast<int>(part.size()), part.data(), static_cast<unsigned>(location.line()));
    std::abort();
}

bool SameLayout(const SpirvBufferFormatInfo& a, const SpirvBufferFormatInfo& b) {
    return a.type == b.type && a.componentCount == b.componentCount && a.byteSize == b.byteSize &&
        std::equal(std::begin(a.componentBits), std::end(a.componentBits), std::begin(b.componentBits)) &&
        std::equal(std::begin(a.componentBitOffset), std::end(a.componentBitOffset), std::begin(b.componentBitOffset)) &&
        a.packedBitfield == b.packedBitfield;
}

bool SameInfo(const SpirvBufferFormatInfo& a, const SpirvBufferFormatInfo& b) {
    return a.format == b.format && SameLayout(a, b);
}

}

int main() {
    std::array<IrBufferFormat, 88> formats{};
    std::size_t count = 0;
    for (std::uint32_t code = 1u; code <= 77u; ++code) formats[count++] = static_cast<IrBufferFormat>(code);
    for (std::uint32_t code = 128u; code <= 137u; ++code) formats[count++] = static_cast<IrBufferFormat>(code);
    formats[count++] = IrBufferFormat::Format8_24UNorm;
    Require(count == formats.size());

    for (const auto format : formats) {
        const auto type = GetFormatComponentType(format);
        Require(type != SpirvFormatComponentType::Unknown);
        const auto imageInfo = GetImageFormatInfo(format);
        Require(imageInfo.format == format && imageInfo.type == type && imageInfo.byteSize > 0u && imageInfo.componentCount >= 1u && imageInfo.componentCount <= 4u);
        if (format == IrBufferFormat::Format1_5_5_5UNorm) {
            ExpectThrows([&] { static_cast<void>(GetFormatInfo(format)); }, "unsupported buffer format 135");
        } else {
            Require(SameInfo(GetFormatInfo(format), imageInfo));
        }
    }

    Require(SameInfo(GetFormatInfo(IrBufferFormat::Format8Srgb), {IrBufferFormat::Format8Srgb, SpirvFormatComponentType::Unorm, 1u, 1u, {8u, 0u, 0u, 0u}, {0u, 0u, 0u, 0u}, false}));
    Require(SameLayout(GetFormatInfo(IrBufferFormat::Format8Srgb), GetFormatInfo(IrBufferFormat::Format8UNorm)));
    Require(SameInfo(GetFormatInfo(IrBufferFormat::Format8_8Srgb), {IrBufferFormat::Format8_8Srgb, SpirvFormatComponentType::Unorm, 2u, 2u, {8u, 8u, 0u, 0u}, {0u, 8u, 0u, 0u}, false}));
    Require(SameLayout(GetFormatInfo(IrBufferFormat::Format8_8Srgb), GetFormatInfo(IrBufferFormat::Format8_8UNorm)));
    Require(SameInfo(GetFormatInfo(IrBufferFormat::Format8_8_8_8Srgb), {IrBufferFormat::Format8_8_8_8Srgb, SpirvFormatComponentType::Unorm, 4u, 4u, {8u, 8u, 8u, 8u}, {0u, 8u, 16u, 24u}, false}));
    Require(SameLayout(GetFormatInfo(IrBufferFormat::Format8_8_8_8Srgb), GetFormatInfo(IrBufferFormat::Format8_8_8_8UNorm)));

    const auto float9995 = GetFormatInfo(IrBufferFormat::Format9_9_9_5Float);
    Require(SameInfo(float9995, {IrBufferFormat::Format9_9_9_5Float, SpirvFormatComponentType::Float, 3u, 4u, {9u, 9u, 9u, 5u}, {0u, 9u, 18u, 27u}, true}));
    Require(GetFormatComponentByteOffset(float9995, 0u) == 0u && GetFormatComponentByteOffset(float9995, 1u) == 0u && GetFormatComponentByteOffset(float9995, 2u) == 0u);
    ExpectThrows([&] { static_cast<void>(GetFormatComponentByteOffset(float9995, 3u)); }, "out of range");

    for (const auto threeComp : {IrBufferFormat::Format9_9_9_5Float, IrBufferFormat::Format5_6_5UNorm, IrBufferFormat::Format32_32_32Float}) {
        const auto info = GetFormatInfo(threeComp);
        const auto zero = ResolveFormattedSource(info, 0u);
        const auto one = ResolveFormattedSource(info, 1u);
        Require(zero.kind == SpirvFormattedSourceKind::Zero && zero.component == 0u);
        Require(one.kind == SpirvFormattedSourceKind::One && one.component == 0u);
        Require(FormattedConstantBits(info, SpirvFormattedSourceKind::Zero) == 0u);
        Require(FormattedConstantBits(info, SpirvFormattedSourceKind::One) == 0x3f800000u);
        for (std::uint32_t channel = 0u; channel < 3u; ++channel) {
            const auto src = ResolveFormattedSource(info, 4u + channel);
            Require(src.kind == SpirvFormattedSourceKind::Memory && src.component == channel);
        }
        const auto alpha = ResolveFormattedSource(info, 7u);
        Require(alpha.kind == SpirvFormattedSourceKind::Memory && alpha.component == 0u);
        for (const auto reserved : {2u, 3u, 8u}) {
            ExpectThrows([&] { static_cast<void>(ResolveFormattedSource(info, reserved)); }, "reserved dst_sel");
        }
    }

    const std::array<std::uint32_t, 4> unquantized{0u, 0x3f800000u, 0x3f800000u, 0u};
    for (const auto code : {30u, 128u, 132u, 135u}) Require(StoreQuantizeValues(code) == unquantized);
    Require(StoreQuantizeValues(1u)[0] == 1u);

    Require(SameInfo(GetImageFormatInfo(IrBufferFormat::Format1_5_5_5UNorm), {IrBufferFormat::Format1_5_5_5UNorm, SpirvFormatComponentType::Unorm, 4u, 2u, {1u, 5u, 5u, 5u}, {0u, 1u, 6u, 11u}, true}));
    Require(GetFormatComponentType(IrBufferFormat::Invalid) == SpirvFormatComponentType::Unknown);
    Require(SameInfo(GetFormatInfo(IrBufferFormat::Invalid), {}));
    Require(SameInfo(GetImageFormatInfo(IrBufferFormat::Invalid), {}));

    for (const auto unsupported : {static_cast<IrBufferFormat>(78u), static_cast<IrBufferFormat>(138u), static_cast<IrBufferFormat>(255u), IrBufferFormat::Fmask8_S2_F1, IrBufferFormat::Bc1UNorm}) {
        ExpectThrows([&] { static_cast<void>(GetFormatComponentType(unsupported)); }, "unsupported buffer format");
        ExpectThrows([&] { static_cast<void>(GetFormatInfo(unsupported)); }, "unsupported buffer format");
    }

    ExpectThrows([] { static_cast<void>(DecodeTBufferFormat(16u, 0u)); }, "invalid tbuffer format");
    ExpectThrows([] { static_cast<void>(DecodeTBufferFormat(0u, 8u)); }, "invalid tbuffer format");

    std::puts("SpirvBufferFormat tests passed");
    return 0;
}
