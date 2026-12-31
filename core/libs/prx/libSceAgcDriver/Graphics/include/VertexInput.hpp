#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_VERTEXINPUT_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_VERTEXINPUT_HPP

#include "prx/libSceAgcDriver/Graphics/include/Shaders.hpp"
#include <algorithm>
#include <atomic>
#include <list>
#include <mutex>
#include <unordered_map>
#include <cstring>
#include <cstdio>
#include <limits>
#include <optional>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
#include <immintrin.h>
#endif

namespace AgcDriver::Graphics {

struct VertexFormat {
    VkFormat format;
    std::uint32_t bytes;
    std::uint32_t alignment;
    const char* scalar;
};

inline bool NullVertexDescriptor(const ShaderRecompiler::VertexAttribute& attribute) {
    const auto& fields = attribute.resource.fields;
    return fields[0] == 0 && fields[1] == 0 && fields[2] == 0 && fields[3] == 0;
}

inline VertexFormat DecodeVertexFormat(const ShaderRecompiler::VertexAttribute& attribute, std::uint32_t minimumComponents = 0u) {
    Require(attribute.components >= 1 && attribute.components <= 4, "invalid vertex attribute component count");
    if (NullVertexDescriptor(attribute)) {
        const std::array formats{VK_FORMAT_R32_SFLOAT, VK_FORMAT_R32G32_SFLOAT, VK_FORMAT_R32G32B32_SFLOAT, VK_FORMAT_R32G32B32A32_SFLOAT};
        return {formats[attribute.components - 1], attribute.components * 4u, 4u, "f32"};
    }
    const auto components = std::max(attribute.formatComponents == 0u ? attribute.components : attribute.formatComponents, minimumComponents);
    Require(components >= 1u && components <= 4u, "invalid vertex format component count");
    const auto format = (attribute.resource.fields[3] >> 12u) & 0x7fu;
    switch (format) {
        case 1: { const std::array formats{VK_FORMAT_R8_UNORM}; const auto count = std::min(components, 1u); return {formats[count - 1], count * 1u, 1u, "f32"}; }
        case 2: { const std::array formats{VK_FORMAT_R8_SNORM}; const auto count = std::min(components, 1u); return {formats[count - 1], count * 1u, 1u, "f32"}; }
        case 3: { const std::array formats{VK_FORMAT_R8_USCALED}; const auto count = std::min(components, 1u); return {formats[count - 1], count * 1u, 1u, "f32"}; }
        case 4: { const std::array formats{VK_FORMAT_R8_SSCALED}; const auto count = std::min(components, 1u); return {formats[count - 1], count * 1u, 1u, "f32"}; }
        case 5: { const std::array formats{VK_FORMAT_R8_UINT}; const auto count = std::min(components, 1u); return {formats[count - 1], count * 1u, 1u, "u32"}; }
        case 6: { const std::array formats{VK_FORMAT_R8_SINT}; const auto count = std::min(components, 1u); return {formats[count - 1], count * 1u, 1u, "i32"}; }
        case 7: { const std::array formats{VK_FORMAT_R16_UNORM}; const auto count = std::min(components, 1u); return {formats[count - 1], count * 2u, 2u, "f32"}; }
        case 8: { const std::array formats{VK_FORMAT_R16_SNORM}; const auto count = std::min(components, 1u); return {formats[count - 1], count * 2u, 2u, "f32"}; }
        case 9: { const std::array formats{VK_FORMAT_R16_USCALED}; const auto count = std::min(components, 1u); return {formats[count - 1], count * 2u, 2u, "f32"}; }
        case 10: { const std::array formats{VK_FORMAT_R16_SSCALED}; const auto count = std::min(components, 1u); return {formats[count - 1], count * 2u, 2u, "f32"}; }
        case 11: { const std::array formats{VK_FORMAT_R16_UINT}; const auto count = std::min(components, 1u); return {formats[count - 1], count * 2u, 2u, "u32"}; }
        case 12: { const std::array formats{VK_FORMAT_R16_SINT}; const auto count = std::min(components, 1u); return {formats[count - 1], count * 2u, 2u, "i32"}; }
        case 13: { const std::array formats{VK_FORMAT_R16_SFLOAT}; const auto count = std::min(components, 1u); return {formats[count - 1], count * 2u, 2u, "f32"}; }
        case 14: { const std::array formats{VK_FORMAT_R8_UNORM, VK_FORMAT_R8G8_UNORM}; const auto count = std::min(components, 2u); return {formats[count - 1], count * 1u, 1u, "f32"}; }
        case 15: { const std::array formats{VK_FORMAT_R8_SNORM, VK_FORMAT_R8G8_SNORM}; const auto count = std::min(components, 2u); return {formats[count - 1], count * 1u, 1u, "f32"}; }
        case 16: { const std::array formats{VK_FORMAT_R8_USCALED, VK_FORMAT_R8G8_USCALED}; const auto count = std::min(components, 2u); return {formats[count - 1], count * 1u, 1u, "f32"}; }
        case 17: { const std::array formats{VK_FORMAT_R8_SSCALED, VK_FORMAT_R8G8_SSCALED}; const auto count = std::min(components, 2u); return {formats[count - 1], count * 1u, 1u, "f32"}; }
        case 18: { const std::array formats{VK_FORMAT_R8_UINT, VK_FORMAT_R8G8_UINT}; const auto count = std::min(components, 2u); return {formats[count - 1], count * 1u, 1u, "u32"}; }
        case 19: { const std::array formats{VK_FORMAT_R8_SINT, VK_FORMAT_R8G8_SINT}; const auto count = std::min(components, 2u); return {formats[count - 1], count * 1u, 1u, "i32"}; }
        case 20: { const std::array formats{VK_FORMAT_R32_UINT}; const auto count = std::min(components, 1u); return {formats[count - 1], count * 4u, 4u, "u32"}; }
        case 21: { const std::array formats{VK_FORMAT_R32_SINT}; const auto count = std::min(components, 1u); return {formats[count - 1], count * 4u, 4u, "i32"}; }
        case 22: { const std::array formats{VK_FORMAT_R32_SFLOAT}; const auto count = std::min(components, 1u); return {formats[count - 1], count * 4u, 4u, "f32"}; }
        case 23: { const std::array formats{VK_FORMAT_R16_UNORM, VK_FORMAT_R16G16_UNORM}; const auto count = std::min(components, 2u); return {formats[count - 1], count * 2u, 2u, "f32"}; }
        case 24: { const std::array formats{VK_FORMAT_R16_SNORM, VK_FORMAT_R16G16_SNORM}; const auto count = std::min(components, 2u); return {formats[count - 1], count * 2u, 2u, "f32"}; }
        case 25: { const std::array formats{VK_FORMAT_R16_USCALED, VK_FORMAT_R16G16_USCALED}; const auto count = std::min(components, 2u); return {formats[count - 1], count * 2u, 2u, "f32"}; }
        case 26: { const std::array formats{VK_FORMAT_R16_SSCALED, VK_FORMAT_R16G16_SSCALED}; const auto count = std::min(components, 2u); return {formats[count - 1], count * 2u, 2u, "f32"}; }
        case 27: { const std::array formats{VK_FORMAT_R16_UINT, VK_FORMAT_R16G16_UINT}; const auto count = std::min(components, 2u); return {formats[count - 1], count * 2u, 2u, "u32"}; }
        case 28: { const std::array formats{VK_FORMAT_R16_SINT, VK_FORMAT_R16G16_SINT}; const auto count = std::min(components, 2u); return {formats[count - 1], count * 2u, 2u, "i32"}; }
        case 29: { const std::array formats{VK_FORMAT_R16_SFLOAT, VK_FORMAT_R16G16_SFLOAT}; const auto count = std::min(components, 2u); return {formats[count - 1], count * 2u, 2u, "f32"}; }
        case 36: return {VK_FORMAT_B10G11R11_UFLOAT_PACK32, 4u, 4u, "f32"};
        case 50: return {VK_FORMAT_A2B10G10R10_UNORM_PACK32, 4u, 4u, "f32"};
        case 51: return {VK_FORMAT_A2B10G10R10_SNORM_PACK32, 4u, 4u, "f32"};
        case 52: return {VK_FORMAT_A2B10G10R10_USCALED_PACK32, 4u, 4u, "f32"};
        case 53: return {VK_FORMAT_A2B10G10R10_SSCALED_PACK32, 4u, 4u, "f32"};
        case 54: return {VK_FORMAT_A2B10G10R10_UINT_PACK32, 4u, 4u, "u32"};
        case 55: return {VK_FORMAT_A2B10G10R10_SINT_PACK32, 4u, 4u, "i32"};
        case 56: { const std::array formats{VK_FORMAT_R8_UNORM, VK_FORMAT_R8G8_UNORM, VK_FORMAT_R8G8B8_UNORM, VK_FORMAT_R8G8B8A8_UNORM}; const auto count = std::min(components, 4u); return {formats[count - 1], count * 1u, 1u, "f32"}; }
        case 57: { const std::array formats{VK_FORMAT_R8_SNORM, VK_FORMAT_R8G8_SNORM, VK_FORMAT_R8G8B8_SNORM, VK_FORMAT_R8G8B8A8_SNORM}; const auto count = std::min(components, 4u); return {formats[count - 1], count * 1u, 1u, "f32"}; }
        case 58: { const std::array formats{VK_FORMAT_R8_USCALED, VK_FORMAT_R8G8_USCALED, VK_FORMAT_R8G8B8_USCALED, VK_FORMAT_R8G8B8A8_USCALED}; const auto count = std::min(components, 4u); return {formats[count - 1], count * 1u, 1u, "f32"}; }
        case 59: { const std::array formats{VK_FORMAT_R8_SSCALED, VK_FORMAT_R8G8_SSCALED, VK_FORMAT_R8G8B8_SSCALED, VK_FORMAT_R8G8B8A8_SSCALED}; const auto count = std::min(components, 4u); return {formats[count - 1], count * 1u, 1u, "f32"}; }
        case 60: { const std::array formats{VK_FORMAT_R8_UINT, VK_FORMAT_R8G8_UINT, VK_FORMAT_R8G8B8_UINT, VK_FORMAT_R8G8B8A8_UINT}; const auto count = std::min(components, 4u); return {formats[count - 1], count * 1u, 1u, "u32"}; }
        case 61: { const std::array formats{VK_FORMAT_R8_SINT, VK_FORMAT_R8G8_SINT, VK_FORMAT_R8G8B8_SINT, VK_FORMAT_R8G8B8A8_SINT}; const auto count = std::min(components, 4u); return {formats[count - 1], count * 1u, 1u, "i32"}; }
        case 62: { const std::array formats{VK_FORMAT_R32_UINT, VK_FORMAT_R32G32_UINT}; const auto count = std::min(components, 2u); return {formats[count - 1], count * 4u, 4u, "u32"}; }
        case 63: { const std::array formats{VK_FORMAT_R32_SINT, VK_FORMAT_R32G32_SINT}; const auto count = std::min(components, 2u); return {formats[count - 1], count * 4u, 4u, "i32"}; }
        case 64: { const std::array formats{VK_FORMAT_R32_SFLOAT, VK_FORMAT_R32G32_SFLOAT}; const auto count = std::min(components, 2u); return {formats[count - 1], count * 4u, 4u, "f32"}; }
        case 65: { const std::array formats{VK_FORMAT_R16_UNORM, VK_FORMAT_R16G16_UNORM, VK_FORMAT_R16G16B16_UNORM, VK_FORMAT_R16G16B16A16_UNORM}; const auto count = std::min(components, 4u); return {formats[count - 1], count * 2u, 2u, "f32"}; }
        case 66: { const std::array formats{VK_FORMAT_R16_SNORM, VK_FORMAT_R16G16_SNORM, VK_FORMAT_R16G16B16_SNORM, VK_FORMAT_R16G16B16A16_SNORM}; const auto count = std::min(components, 4u); return {formats[count - 1], count * 2u, 2u, "f32"}; }
        case 67: { const std::array formats{VK_FORMAT_R16_USCALED, VK_FORMAT_R16G16_USCALED, VK_FORMAT_R16G16B16_USCALED, VK_FORMAT_R16G16B16A16_USCALED}; const auto count = std::min(components, 4u); return {formats[count - 1], count * 2u, 2u, "f32"}; }
        case 68: { const std::array formats{VK_FORMAT_R16_SSCALED, VK_FORMAT_R16G16_SSCALED, VK_FORMAT_R16G16B16_SSCALED, VK_FORMAT_R16G16B16A16_SSCALED}; const auto count = std::min(components, 4u); return {formats[count - 1], count * 2u, 2u, "f32"}; }
        case 69: { const std::array formats{VK_FORMAT_R16_UINT, VK_FORMAT_R16G16_UINT, VK_FORMAT_R16G16B16_UINT, VK_FORMAT_R16G16B16A16_UINT}; const auto count = std::min(components, 4u); return {formats[count - 1], count * 2u, 2u, "u32"}; }
        case 70: { const std::array formats{VK_FORMAT_R16_SINT, VK_FORMAT_R16G16_SINT, VK_FORMAT_R16G16B16_SINT, VK_FORMAT_R16G16B16A16_SINT}; const auto count = std::min(components, 4u); return {formats[count - 1], count * 2u, 2u, "i32"}; }
        case 71: { const std::array formats{VK_FORMAT_R16_SFLOAT, VK_FORMAT_R16G16_SFLOAT, VK_FORMAT_R16G16B16_SFLOAT, VK_FORMAT_R16G16B16A16_SFLOAT}; const auto count = std::min(components, 4u); return {formats[count - 1], count * 2u, 2u, "f32"}; }
        case 72: { const std::array formats{VK_FORMAT_R32_UINT, VK_FORMAT_R32G32_UINT, VK_FORMAT_R32G32B32_UINT}; const auto count = std::min(components, 3u); return {formats[count - 1], count * 4u, 4u, "u32"}; }
        case 73: { const std::array formats{VK_FORMAT_R32_SINT, VK_FORMAT_R32G32_SINT, VK_FORMAT_R32G32B32_SINT}; const auto count = std::min(components, 3u); return {formats[count - 1], count * 4u, 4u, "i32"}; }
        case 74: { const std::array formats{VK_FORMAT_R32_SFLOAT, VK_FORMAT_R32G32_SFLOAT, VK_FORMAT_R32G32B32_SFLOAT}; const auto count = std::min(components, 3u); return {formats[count - 1], count * 4u, 4u, "f32"}; }
        case 75: { const std::array formats{VK_FORMAT_R32_UINT, VK_FORMAT_R32G32_UINT, VK_FORMAT_R32G32B32_UINT, VK_FORMAT_R32G32B32A32_UINT}; const auto count = std::min(components, 4u); return {formats[count - 1], count * 4u, 4u, "u32"}; }
        case 76: { const std::array formats{VK_FORMAT_R32_SINT, VK_FORMAT_R32G32_SINT, VK_FORMAT_R32G32B32_SINT, VK_FORMAT_R32G32B32A32_SINT}; const auto count = std::min(components, 4u); return {formats[count - 1], count * 4u, 4u, "i32"}; }
        case 77: { const std::array formats{VK_FORMAT_R32_SFLOAT, VK_FORMAT_R32G32_SFLOAT, VK_FORMAT_R32G32B32_SFLOAT, VK_FORMAT_R32G32B32A32_SFLOAT}; const auto count = std::min(components, 4u); return {formats[count - 1], count * 4u, 4u, "f32"}; }
        default: throw std::runtime_error("AGC graphics: unsupported vertex format " + std::to_string(format));
    }
}

inline std::uint32_t VertexBufferOutOfBoundsSelect(const ShaderRecompiler::VertexAttribute& attribute) {
    return (attribute.resource.fields[3] >> 28u) & 3u;
}

inline bool ZeroStrideSelect1Fetch(const ShaderRecompiler::VertexAttribute& attribute) {
    return !NullVertexDescriptor(attribute) && attribute.fetchIndex == 0 && ((attribute.resource.fields[1] >> 16u) & 0x3fffu) == 0 && VertexBufferOutOfBoundsSelect(attribute) == 1u && attribute.resource.fields[2] != 0;
}

inline bool VertexFetchOutOfRange(const ShaderRecompiler::VertexAttribute& attribute, std::uint32_t minIndex = 0u) {
    const auto stride = (attribute.resource.fields[1] >> 16u) & 0x3fffu;
    if (NullVertexDescriptor(attribute)) return false;
    const auto select = VertexBufferOutOfBoundsSelect(attribute);
    const auto records = attribute.resource.fields[2];
    if (stride != 0) return (select == 2u && records == 0) || (select == 3u && records < DecodeVertexFormat(attribute).bytes);
    if (select == 0u) return true;
    if (select == 3u) return records < DecodeVertexFormat(attribute).bytes;
    if (select == 1u) return records == 0 || (ZeroStrideSelect1Fetch(attribute) && minIndex >= records);
    return records == 0;
}

inline bool VertexFetchUsesZeroBuffer(const ShaderRecompiler::VertexAttribute& attribute, std::uint32_t minIndex = 0u) {
    const auto stride = (attribute.resource.fields[1] >> 16u) & 0x3fffu;
    return VertexFetchOutOfRange(attribute, minIndex) || (!NullVertexDescriptor(attribute) && stride != 0 && attribute.resource.fields[2] == 0 && VertexBufferOutOfBoundsSelect(attribute) == 0u);
}

inline bool VertexFetchNeedsResolvedIndex(const ShaderRecompiler::VertexAttribute& attribute) {
    const auto stride = (attribute.resource.fields[1] >> 16u) & 0x3fffu;
    if (NullVertexDescriptor(attribute) || stride == 0) return false;
    const auto select = VertexBufferOutOfBoundsSelect(attribute);
    if (select == 1u) return attribute.resource.fields[2] == 0;
    return select >= 2u && !VertexFetchOutOfRange(attribute);
}

inline VertexFormat ZeroVertexFormat(const ShaderRecompiler::VertexAttribute& attribute) {
    const auto decoded = DecodeVertexFormat(attribute);
    const auto format = std::strcmp(decoded.scalar, "u32") == 0 ? VK_FORMAT_R32G32B32A32_UINT : std::strcmp(decoded.scalar, "i32") == 0 ? VK_FORMAT_R32G32B32A32_SINT : VK_FORMAT_R32G32B32A32_SFLOAT;
    return {format, 16u, 4u, decoded.scalar};
}

inline bool ZeroVertexChangesLayout(const ShaderRecompiler::VertexAttribute& attribute, std::uint32_t minIndex = 0u) {
    return VertexFetchUsesZeroBuffer(attribute, minIndex) && (((attribute.resource.fields[1] >> 16u) & 0x3fffu) != 0 || DecodeVertexFormat(attribute).format != ZeroVertexFormat(attribute).format);
}

inline bool VertexInputNeedsPerDrawLayout(std::span<const ShaderRecompiler::VertexAttribute> attributes, std::uint32_t minIndex) {
    return std::any_of(attributes.begin(), attributes.end(), [&](const auto& attribute) { return VertexFetchUsesZeroBuffer(attribute, minIndex) != VertexFetchUsesZeroBuffer(attribute); });
}

inline std::string VertexAttributeSignature(const ShaderRecompiler::VertexAttribute& attribute) {
    const auto format = DecodeVertexFormat(attribute);
    return std::string(format.scalar) + (attribute.components == 1 ? "" : "x" + std::to_string(attribute.components));
}

inline std::uint32_t VertexReadBytes(const ShaderRecompiler::VertexAttribute& attribute, VkFormat host) {
    for (auto components = 1u; components <= 4u; ++components) {
        const auto format = DecodeVertexFormat(attribute, components);
        if (format.format == host) return format.bytes;
    }
    throw std::runtime_error("AGC graphics: vertex format " + std::to_string(host) + " is not a form of the attribute's buffer format");
}

struct VertexInputLayout {
    std::vector<VkVertexInputBindingDescription> bindings;
    std::vector<VkVertexInputAttributeDescription> attributes;
    std::vector<std::uint32_t> zeroLayoutLocations;
};

inline bool ZeroVertexLayoutMatches(const VertexInputLayout& layout, std::span<const ShaderRecompiler::VertexAttribute> attributes) {
    std::size_t index = 0;
    for (const auto& attribute : attributes) {
        if (!ZeroVertexChangesLayout(attribute)) continue;
        if (index == layout.zeroLayoutLocations.size() || layout.zeroLayoutLocations[index++] != attribute.location) return false;
    }
    return index == layout.zeroLayoutLocations.size();
}

inline std::array<char, 160> VertexDescriptorFlagsMessage(const ShaderRecompiler::VertexAttribute& attribute) {
    std::array<char, 160> message{};
    const auto& fields = attribute.resource.fields;
    std::snprintf(message.data(), message.size(), "unsupported vertex buffer descriptor flags at location %u (V#=[%08x %08x %08x %08x])",
        attribute.location, fields[0], fields[1], fields[2], fields[3]);
    return message;
}

inline bool QueryVertexBufferFormat(const Context& context, VkFormat format) {
    VkFormatProperties properties{};
    context.formatProperties(context.physical, format, &properties);
    return (properties.bufferFeatures & VK_FORMAT_FEATURE_VERTEX_BUFFER_BIT) != 0;
}

class VertexBufferFormats {
public:
    bool Supported(const Context& context, VkFormat format) {
        const auto index = static_cast<std::size_t>(format);
        if (index >= known.size()) return QueryVertexBufferFormat(context, format);
        auto state = known[index].load(std::memory_order_relaxed);
        if (state == 0) {
            state = QueryVertexBufferFormat(context, format) ? 2 : 1;
            known[index].store(state, std::memory_order_relaxed);
        }
        return state == 2;
    }

private:
    std::array<std::atomic<std::uint8_t>, VK_FORMAT_ASTC_12x12_SRGB_BLOCK + 1> known{};
};

inline VertexInputLayout BuildVertexInputLayout(const Context& context, std::span<const ShaderRecompiler::VertexAttribute> attributes, std::uint32_t minIndex = 0u) {
    Require(attributes.size() <= context.limits.maxVertexInputBindings && attributes.size() <= context.limits.maxVertexInputAttributes, "vertex input count exceeds device limits");
    VertexInputLayout result;
    result.bindings.reserve(attributes.size());
    result.attributes.reserve(attributes.size());
    for (const auto& attribute : attributes) {
        const auto& fields = attribute.resource.fields;
        const auto zero = VertexFetchUsesZeroBuffer(attribute, minIndex);
        const auto format = zero ? ZeroVertexFormat(attribute) : DecodeVertexFormat(attribute);
        const auto duplicate = std::any_of(result.attributes.begin(), result.attributes.end(), [&](const auto& described) { return described.location == attribute.location; });
        Require(attribute.location < context.limits.maxVertexInputAttributes && !duplicate, "invalid or duplicate vertex attribute location");
        Require(attribute.fetchIndex <= 1, "unsupported vertex fetch index");
        if ((fields[1] & 0x80000000u) != 0 || (fields[3] & 0x00800000u) != 0 || (fields[3] >> 30u) != 0) {
            Require(false, VertexDescriptorFlagsMessage(attribute).data());
        }
        const auto stride = (fields[1] >> 16u) & 0x3fffu;
        const auto address = fields[0] | (static_cast<std::uint64_t>(fields[1] & 0xffffu) << 32u);
        Require(NullVertexDescriptor(attribute) || zero || ZeroStrideSelect1Fetch(attribute) || (address != 0 && address % format.alignment == 0 && stride % format.alignment == 0), "unaligned vertex buffer");
        Require(zero || stride <= context.limits.maxVertexInputBindingStride, "vertex stride exceeds device limits");
        Require(context.formatProperties != nullptr, "missing vertex format property query");
        const auto supported = [&](VkFormat candidate) {
            return context.vertexFormats != nullptr ? context.vertexFormats->Supported(context, candidate) : QueryVertexBufferFormat(context, candidate);
        };
        auto host = format.format;
        auto hostSupported = supported(host);
        for (auto components = 1u; !zero && !hostSupported && components <= 4u; ++components) {
            host = DecodeVertexFormat(attribute, components).format;
            hostSupported = supported(host);
        }
        if (!hostSupported) Require(false, "device does not support vertex format " + std::to_string(format.format));
        const auto binding = static_cast<std::uint32_t>(result.bindings.size());
        result.bindings.push_back({binding, zero ? 0u : stride, attribute.fetchIndex == 0 ? VK_VERTEX_INPUT_RATE_VERTEX : VK_VERTEX_INPUT_RATE_INSTANCE});
        result.attributes.push_back({attribute.location, binding, host, 0});
        if (ZeroVertexChangesLayout(attribute, minIndex)) result.zeroLayoutLocations.push_back(attribute.location);
    }
    return result;
}

inline void ValidateVertexAddresses(std::span<const ShaderRecompiler::VertexAttribute> attributes) {
    for (const auto& attribute : attributes) {
        if (NullVertexDescriptor(attribute) || VertexFetchUsesZeroBuffer(attribute) || ZeroStrideSelect1Fetch(attribute)) continue;
        const auto& fields = attribute.resource.fields;
        const auto address = fields[0] | (static_cast<std::uint64_t>(fields[1] & 0xffffu) << 32u);
        if (address == 0 || address % DecodeVertexFormat(attribute).alignment != 0) Require(false, "unaligned vertex buffer");
    }
}

inline void ValidateVertexAddressesAt(std::span<const ShaderRecompiler::VertexAttribute> attributes, std::uint32_t minIndex) {
    for (const auto& attribute : attributes) {
        if (NullVertexDescriptor(attribute) || VertexFetchUsesZeroBuffer(attribute, minIndex)) continue;
        const auto& fields = attribute.resource.fields;
        const auto address = fields[0] | (static_cast<std::uint64_t>(fields[1] & 0xffffu) << 32u);
        if (address == 0 || address % DecodeVertexFormat(attribute).alignment != 0) Require(false, "unaligned vertex buffer");
    }
}

class VertexInputCache {
public:
    explicit VertexInputCache(const Context& context, std::size_t capacity = 1024) : context(context), capacity(capacity) {
        Require(capacity != 0, "vertex input cache capacity is zero");
    }

    std::shared_ptr<const VertexInputLayout> TryGet(std::uint64_t variant, std::span<const ShaderRecompiler::VertexAttribute> attributes) {
        if (attributes.empty() || variant == 0 || bypassed(variant)) return nullptr;
        return get(variant, attributes);
    }

    std::size_t Size() const {
        std::lock_guard lock(mutex);
        return entries.size();
    }

private:
    std::shared_ptr<const VertexInputLayout> get(std::uint64_t variant, std::span<const ShaderRecompiler::VertexAttribute> attributes) {
        std::lock_guard lock(mutex);
        const auto found = entries.find(variant);
        if (found != entries.end()) {
            if (!sameShape(attributes, found->second.shape)) {
                bypass(variant);
                order.erase(found->second.order);
                entries.erase(found);
                return nullptr;
            }
            ValidateVertexAddresses(attributes);
            order.splice(order.begin(), order, found->second.order);
            return found->second.layout;
        }
        if (bypassed(variant)) return nullptr;
        auto layout = std::make_shared<const VertexInputLayout>(BuildVertexInputLayout(context, attributes));
        std::vector<ShaderRecompiler::VertexAttribute> shape(attributes.begin(), attributes.end());
        order.push_front(variant);
        try {
            entries.emplace(variant, Entry{layout, std::move(shape), order.begin()});
        } catch (...) {
            order.pop_front();
            throw;
        }
        if (entries.size() > capacity) {
            bypass(order.back());
            entries.erase(order.back());
            order.pop_back();
        }
        return layout;
    }

    static bool sameShape(std::span<const ShaderRecompiler::VertexAttribute> a, std::span<const ShaderRecompiler::VertexAttribute> b) {
        return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const auto& x, const auto& y) {
            return x.location == y.location && x.components == y.components && x.formatComponents == y.formatComponents && x.fetchIndex == y.fetchIndex &&
                (x.resource.fields[1] & 0xffff0000u) == (y.resource.fields[1] & 0xffff0000u) && x.resource.fields[3] == y.resource.fields[3] && NullVertexDescriptor(x) == NullVertexDescriptor(y) && ZeroVertexChangesLayout(x) == ZeroVertexChangesLayout(y);
        });
    }
    static std::size_t bypassIndex(std::uint64_t variant) {
        return static_cast<std::size_t>((variant ^ (variant >> 32u)) & 65535u);
    }
    bool bypassed(std::uint64_t variant) const {
        const auto index = bypassIndex(variant);
        return (bypassBits[index / 64u].load(std::memory_order_relaxed) & (std::uint64_t{1} << (index % 64u))) != 0;
    }
    void bypass(std::uint64_t variant) {
        const auto index = bypassIndex(variant);
        bypassBits[index / 64u].fetch_or(std::uint64_t{1} << (index % 64u), std::memory_order_relaxed);
    }
    struct Entry {
        std::shared_ptr<const VertexInputLayout> layout;
        std::vector<ShaderRecompiler::VertexAttribute> shape;
        std::list<std::uint64_t>::iterator order;
    };
    Context context;
    std::size_t capacity;
    std::array<std::atomic<std::uint64_t>, 1024> bypassBits{};
    mutable std::mutex mutex;
    std::list<std::uint64_t> order;
    std::unordered_map<std::uint64_t, Entry> entries;
};

inline std::uint64_t ZeroStrideAvailableBytes(const ShaderRecompiler::VertexAttribute& attribute) {
    return VertexFetchOutOfRange(attribute) ? 0u : DecodeVertexFormat(attribute).bytes;
}

inline std::size_t VertexBufferExtent(const ShaderRecompiler::VertexAttribute& attribute) {
    if (NullVertexDescriptor(attribute)) return DecodeVertexFormat(attribute).bytes;
    const auto stride = (attribute.resource.fields[1] >> 16u) & 0x3fffu;
    const auto records = attribute.resource.fields[2];
    Require(attribute.fetchIndex <= 1, "unsupported vertex fetch index");
    if (VertexFetchOutOfRange(attribute)) return ZeroVertexFormat(attribute).bytes;
    const auto bytes = stride == 0 ? ZeroStrideAvailableBytes(attribute) : records == 0 ? 0 : static_cast<std::uint64_t>(records - 1u) * stride + DecodeVertexFormat(attribute).bytes;
    Require(bytes != 0 && bytes <= std::numeric_limits<std::size_t>::max(), "empty or oversized vertex buffer descriptor");
    const auto address = attribute.resource.fields[0] | (static_cast<std::uint64_t>(attribute.resource.fields[1] & 0xffffu) << 32u);
    Require(address != 0 && bytes <= std::numeric_limits<std::uint64_t>::max() - address, "invalid vertex buffer address range");
    return static_cast<std::size_t>(bytes);
}

inline std::uint64_t VertexDescriptorEnd(const ShaderRecompiler::VertexAttribute& attribute, std::size_t widened) {
    const auto stride = (attribute.resource.fields[1] >> 16u) & 0x3fffu;
    const auto records = attribute.resource.fields[2];
    if (stride == 0 || records == 0 || NullVertexDescriptor(attribute)) return 0;
    const auto address = attribute.resource.fields[0] | (static_cast<std::uint64_t>(attribute.resource.fields[1] & 0xffffu) << 32u);
    const auto bytes = static_cast<std::uint64_t>(records - 1u) * stride + DecodeVertexFormat(attribute).bytes + widened;
    return bytes <= std::numeric_limits<std::uint64_t>::max() - address ? address + bytes : 0;
}

inline std::size_t VertexBufferReadSize(const ShaderRecompiler::VertexAttribute& attribute, std::uint32_t maxIndex, std::uint32_t instances, std::uint32_t firstInstance = 0, std::uint32_t minIndex = 0u) {
    Require(instances != 0, "vertex input requires nonzero instance count");
    Require(firstInstance <= std::numeric_limits<std::uint32_t>::max() - (instances - 1u), "vertex input instance range overflow");
    if (NullVertexDescriptor(attribute)) return DecodeVertexFormat(attribute).bytes;
    const auto stride = (attribute.resource.fields[1] >> 16u) & 0x3fffu;
    const auto records = attribute.resource.fields[2];
    Require(attribute.fetchIndex <= 1, "unsupported vertex fetch index");
    if (VertexFetchOutOfRange(attribute, minIndex)) return ZeroVertexFormat(attribute).bytes;
    const auto index = attribute.fetchIndex == 0 ? maxIndex : firstInstance + instances - 1u;
    const auto bytes = DecodeVertexFormat(attribute).bytes;
    const auto select = VertexBufferOutOfBoundsSelect(attribute);
    const auto indexChecked = stride == 0 && select == 1u;
    if (indexChecked && index >= records) {
        Require(false, "vertex fetch exceeds descriptor record count: OOB_SELECT " + std::to_string(select) + ", stride " + std::to_string(stride) + ", NUM_RECORDS " + std::to_string(records) + (attribute.fetchIndex == 0 ? ", vertex index " : ", instance index ") + std::to_string(index));
    }
    const auto required = static_cast<std::uint64_t>(stride) * index + bytes;
    Require(stride != 0 || required <= ZeroStrideAvailableBytes(attribute), "vertex fetch exceeds descriptor byte range");
    Require(required <= std::numeric_limits<std::size_t>::max(), "vertex fetch exceeds addressable byte range");
    const auto address = attribute.resource.fields[0] | (static_cast<std::uint64_t>(attribute.resource.fields[1] & 0xffffu) << 32u);
    Require(address != 0 && required <= std::numeric_limits<std::uint64_t>::max() - address, "invalid vertex buffer address range");
    return static_cast<std::size_t>(required);
}

inline std::size_t VertexBufferReadOffset(const ShaderRecompiler::VertexAttribute& attribute, std::uint32_t firstVertex, std::uint32_t firstInstance) {
    Require(attribute.fetchIndex <= 1, "unsupported vertex fetch index");
    const auto stride = (attribute.resource.fields[1] >> 16u) & 0x3fffu;
    const auto index = attribute.fetchIndex == 0 ? firstVertex : firstInstance;
    return static_cast<std::size_t>(static_cast<std::uint64_t>(stride) * index);
}

struct VertexFetch {
    std::uint64_t begin;
    std::uint64_t end;
    std::uint32_t stride;
    std::uint32_t fetchIndex;
    std::uint32_t alignment;
};

struct VertexCopyPlan {
    std::vector<std::pair<std::uint64_t, std::uint64_t>> copies;
    std::vector<std::size_t> copyOf;
    std::vector<std::uint64_t> offsets;
    std::vector<std::uint32_t> alignments;
};

inline std::vector<std::size_t> VertexCopyStarts(const VertexCopyPlan& plan, std::span<const VertexFetch> fetches, std::uint32_t minIndex, std::uint32_t firstInstance) {
    Require(plan.copyOf.size() == fetches.size(), "vertex copy plan does not match its fetches");
    std::vector<std::size_t> starts(plan.copies.size(), 0);
    for (std::size_t i = 0; i < fetches.size(); ++i) {
        const auto& fetch = fetches[i];
        Require(fetch.fetchIndex <= 1, "unsupported vertex fetch index");
        starts[plan.copyOf[i]] = static_cast<std::size_t>(static_cast<std::uint64_t>(fetch.stride) * (fetch.fetchIndex == 0 ? minIndex : firstInstance));
    }
    for (std::size_t range = 0; range < starts.size(); ++range) Require(starts[range] < plan.copies[range].second - plan.copies[range].first, "vertex copy starts past its range");
    return starts;
}

inline VertexCopyPlan PlanVertexCopies(std::span<const VertexFetch> fetches) {
    VertexCopyPlan plan;
    plan.copyOf.assign(fetches.size(), 0);
    plan.offsets.assign(fetches.size(), 0);
    std::vector<std::size_t> order(fetches.size());
    for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        const auto& x = fetches[a];
        const auto& y = fetches[b];
        if (x.stride != y.stride) return x.stride < y.stride;
        if (x.fetchIndex != y.fetchIndex) return x.fetchIndex < y.fetchIndex;
        return x.begin < y.begin;
    });
    std::size_t lead = fetches.size();
    for (const auto i : order) {
        const auto& fetch = fetches[i];
        Require(fetch.begin < fetch.end && fetch.alignment != 0, "empty vertex fetch range");
        const bool joins = lead != fetches.size() && fetch.stride != 0 && fetches[lead].stride == fetch.stride && fetches[lead].fetchIndex == fetch.fetchIndex && fetch.begin - fetches[lead].begin < fetch.stride && (fetch.begin - fetches[lead].begin) % fetch.alignment == 0;
        if (!joins) {
            lead = i;
            plan.copies.emplace_back(fetch.begin, fetch.end);
            plan.alignments.push_back(fetch.alignment);
        }
        plan.alignments.back() = std::max(plan.alignments.back(), fetch.alignment);
        auto& copy = plan.copies.back();
        copy.second = std::max(copy.second, fetch.end);
        plan.copyOf[i] = plan.copies.size() - 1;
        plan.offsets[i] = fetch.begin - copy.first;
    }
    return plan;
}

inline std::optional<std::uint32_t> ZeroFetchVertex(std::span<const ShaderRecompiler::VertexAttribute> attributes) {
    std::optional<std::uint32_t> strided;
    std::uint32_t constant = 0;
    for (const auto& attribute : attributes) {
        if (NullVertexDescriptor(attribute) || attribute.fetchIndex != 0) continue;
        const auto stride = (attribute.resource.fields[1] >> 16u) & 0x3fffu;
        const auto select = VertexBufferOutOfBoundsSelect(attribute);
        if (stride == 0) {
            if (select == 1u) constant = std::max(constant, attribute.resource.fields[2]);
            continue;
        }
        if (select > 1u) return std::nullopt;
        strided = std::max(strided.value_or(0u), attribute.resource.fields[2]);
    }
    return strided.value_or(constant);
}

inline bool ZeroFetchAllZeroPadded(std::span<const ShaderRecompiler::VertexAttribute> attributes) {
    for (const auto& attribute : attributes) {
        if (NullVertexDescriptor(attribute) || attribute.fetchIndex != 0) continue;
        const auto stride = (attribute.resource.fields[1] >> 16u) & 0x3fffu;
        const auto select = VertexBufferOutOfBoundsSelect(attribute);
        if (stride == 0) {
            if (select == 1u) return false;
            continue;
        }
        if (select != 0u) return false;
    }
    return true;
}

struct ZeroFetchClamp {
    std::uint32_t limit;
    std::uint32_t vertexOffset;
    bool baseRecord = false;
};

inline std::optional<std::uint32_t> ZeroFetchBaseRecord(std::optional<std::uint32_t> zeroFrom, std::uint32_t lowest, std::uint32_t firstVertex) {
    if (!zeroFrom || *zeroFrom == 0u || *zeroFrom > static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max())) return std::nullopt;
    const auto base = static_cast<std::int64_t>(static_cast<std::int32_t>(firstVertex));
    if (static_cast<std::int64_t>(lowest) + base < static_cast<std::int64_t>(*zeroFrom)) return std::nullopt;
    return *zeroFrom;
}

inline bool ZeroFetchBasePastSlack(std::uint32_t zeroFrom, std::uint32_t highest, std::uint32_t firstVertex, std::uint32_t slack = 0x10000u) {
    const auto base = static_cast<std::int64_t>(static_cast<std::int32_t>(firstVertex));
    return static_cast<std::int64_t>(highest) + base >= static_cast<std::int64_t>(zeroFrom) + static_cast<std::int64_t>(slack);
}

inline std::optional<ZeroFetchClamp> ZeroFetchClampFor(std::optional<std::uint32_t> zeroFrom, std::uint32_t lowest, std::uint32_t highest, std::uint32_t firstVertex, std::uint32_t slack = 0x10000u, bool allowBaseClamp = true) {
    if (!zeroFrom) return std::nullopt;
    const auto base = static_cast<std::int64_t>(static_cast<std::int32_t>(firstVertex));
    if (allowBaseClamp) {
        if (const auto record = ZeroFetchBaseRecord(zeroFrom, lowest, firstVertex); record && ZeroFetchBasePastSlack(*record, highest, firstVertex, slack)) return ZeroFetchClamp{0u, *record, true};
    }
    const auto limit = static_cast<std::uint32_t>(std::clamp<std::int64_t>(static_cast<std::int64_t>(*zeroFrom) - base, 0, std::numeric_limits<std::uint32_t>::max()));
    if (highest >= limit && highest - limit >= slack) return ZeroFetchClamp{limit, firstVertex};
    return std::nullopt;
}

inline bool VertexFetchAliasesTarget(std::uint64_t address, std::uint64_t bytes, std::uint64_t firstByte, bool zeroPaddedVertex, bool hasColorTarget, std::uint64_t targetAddress, std::uint64_t targetBytes) {
    if (!hasColorTarget || zeroPaddedVertex) return false;
    return address + bytes > targetAddress && targetAddress + targetBytes > address + firstByte;
}

inline bool IndexedVertexRangeFits(std::uint32_t lowest, std::uint32_t highest, std::uint32_t firstVertex) {
    const auto offset = static_cast<std::int64_t>(static_cast<std::int32_t>(firstVertex));
    return static_cast<std::int64_t>(lowest) + offset >= 0 && static_cast<std::int64_t>(highest) + offset <= static_cast<std::int64_t>(std::numeric_limits<std::uint32_t>::max());
}

struct DrawIndexBounds {
    std::uint32_t lowest;
    std::uint32_t highest;
};

inline std::optional<DrawIndexBounds> ClampDrawIndices(std::span<std::byte> indices, std::uint32_t indexSize, bool skipRestart, std::uint32_t limit) {
    Require(indexSize == 2 || indexSize == 4, "unsupported index size");
    const auto restartIndex = indexSize == 2 ? 0xffffu : 0xffffffffu;
    std::optional<DrawIndexBounds> bounds;
    for (std::size_t offset = 0; offset + indexSize <= indices.size(); offset += indexSize) {
        std::uint32_t index = 0;
        if (indexSize == 2) {
            std::uint16_t value = 0;
            std::memcpy(&value, indices.data() + offset, sizeof(value));
            index = value;
        } else {
            std::memcpy(&index, indices.data() + offset, sizeof(index));
        }
        if (skipRestart && index == restartIndex) continue;
        if (index > limit) {
            index = limit;
            if (indexSize == 2) {
                const auto value = static_cast<std::uint16_t>(index);
                std::memcpy(indices.data() + offset, &value, sizeof(value));
            } else {
                std::memcpy(indices.data() + offset, &index, sizeof(index));
            }
        }
        bounds = bounds ? DrawIndexBounds{std::min(bounds->lowest, index), std::max(bounds->highest, index)} : DrawIndexBounds{index, index};
    }
    return bounds;
}

template <typename TIndex>
std::optional<DrawIndexBounds> DrawIndexBoundsScalar(std::span<const std::byte> indices, bool skipRestart) {
    constexpr auto restartIndex = std::numeric_limits<TIndex>::max();
    const auto count = indices.size() / sizeof(TIndex);
    const auto* data = indices.data();
    TIndex lowest = restartIndex;
    TIndex highest = 0;
    if (!skipRestart) {
        for (std::size_t i = 0; i < count; ++i) {
            TIndex index;
            std::memcpy(&index, data + i * sizeof(TIndex), sizeof(TIndex));
            lowest = std::min(lowest, index);
            highest = std::max(highest, index);
        }
        if (count == 0) return std::nullopt;
        return DrawIndexBounds{lowest, highest};
    }
    TIndex kept = 0;
    for (std::size_t i = 0; i < count; ++i) {
        TIndex index;
        std::memcpy(&index, data + i * sizeof(TIndex), sizeof(TIndex));
        const TIndex valid = index == restartIndex ? TIndex{0} : TIndex(~TIndex{0});
        lowest = std::min(lowest, index);
        highest = std::max(highest, static_cast<TIndex>(index & valid));
        kept |= valid;
    }
    if (kept == 0) return std::nullopt;
    return DrawIndexBounds{lowest, highest};
}

#if (defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)) && (defined(__GNUC__) || defined(__clang__))

inline bool HasAvx2() {
    static const bool supported = [] {
        __builtin_cpu_init();
        return __builtin_cpu_supports("avx2") != 0;
    }();
    return supported;
}

inline bool HasSse41() {
    static const bool supported = [] {
        __builtin_cpu_init();
        return __builtin_cpu_supports("sse4.1") != 0;
    }();
    return supported;
}

[[gnu::target("avx2")]] inline std::optional<DrawIndexBounds> DrawIndexBoundsAvx2_16(std::span<const std::byte> indices, bool skipRestart) {
    const auto count = indices.size() / sizeof(std::uint16_t);
    if (count == 0) return std::nullopt;
    const auto* data = indices.data();
    const auto chunks = count / 16;
    std::uint16_t lowest = 0xffff;
    std::uint16_t highest = 0;
    bool anyKept = !skipRestart;
    if (chunks > 0) {
        __m256i lowestVec = _mm256_set1_epi16(static_cast<short>(0xffff));
        __m256i highestVec = _mm256_setzero_si256();
        __m256i keptVec = _mm256_setzero_si256();
        const __m256i restart = _mm256_set1_epi16(static_cast<short>(0xffff));
        for (std::size_t c = 0; c < chunks; ++c) {
            const __m256i v = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(data + c * 32));
            if (!skipRestart) {
                lowestVec = _mm256_min_epu16(lowestVec, v);
                highestVec = _mm256_max_epu16(highestVec, v);
            } else {
                const __m256i isRestart = _mm256_cmpeq_epi16(v, restart);
                const __m256i valid = _mm256_andnot_si256(isRestart, restart);
                keptVec = _mm256_or_si256(keptVec, valid);
                lowestVec = _mm256_min_epu16(lowestVec, v);
                const __m256i vValid = _mm256_and_si256(v, valid);
                highestVec = _mm256_max_epu16(highestVec, vValid);
            }
        }
        __m128i lo = _mm256_castsi256_si128(lowestVec);
        __m128i hi = _mm256_extracti128_si256(lowestVec, 1);
        __m128i min128 = _mm_min_epu16(lo, hi);
        min128 = _mm_min_epu16(min128, _mm_srli_si128(min128, 8));
        min128 = _mm_min_epu16(min128, _mm_srli_si128(min128, 4));
        min128 = _mm_min_epu16(min128, _mm_srli_si128(min128, 2));
        lowest = static_cast<std::uint16_t>(_mm_extract_epi16(min128, 0));

        lo = _mm256_castsi256_si128(highestVec);
        hi = _mm256_extracti128_si256(highestVec, 1);
        __m128i max128 = _mm_max_epu16(lo, hi);
        max128 = _mm_max_epu16(max128, _mm_srli_si128(max128, 8));
        max128 = _mm_max_epu16(max128, _mm_srli_si128(max128, 4));
        max128 = _mm_max_epu16(max128, _mm_srli_si128(max128, 2));
        highest = static_cast<std::uint16_t>(_mm_extract_epi16(max128, 0));

        if (skipRestart && _mm256_testz_si256(keptVec, keptVec) == 0) anyKept = true;
    }
    for (std::size_t i = chunks * 16; i < count; ++i) {
        std::uint16_t index;
        std::memcpy(&index, data + i * sizeof(std::uint16_t), sizeof(std::uint16_t));
        if (!skipRestart) {
            lowest = std::min(lowest, index);
            highest = std::max(highest, index);
        } else if (index != 0xffff) {
            lowest = std::min(lowest, index);
            highest = std::max(highest, index);
            anyKept = true;
        }
    }
    if (!anyKept) return std::nullopt;
    return DrawIndexBounds{lowest, highest};
}

[[gnu::target("sse4.1")]] inline std::optional<DrawIndexBounds> DrawIndexBoundsSse41_16(std::span<const std::byte> indices, bool skipRestart) {
    const auto count = indices.size() / sizeof(std::uint16_t);
    if (count == 0) return std::nullopt;
    const auto* data = indices.data();
    const auto chunks = count / 8;
    std::uint16_t lowest = 0xffff;
    std::uint16_t highest = 0;
    bool anyKept = !skipRestart;
    if (chunks > 0) {
        __m128i lowestVec = _mm_set1_epi16(static_cast<short>(0xffff));
        __m128i highestVec = _mm_setzero_si128();
        __m128i keptVec = _mm_setzero_si128();
        const __m128i restart = _mm_set1_epi16(static_cast<short>(0xffff));
        for (std::size_t c = 0; c < chunks; ++c) {
            const __m128i v = _mm_loadu_si128(reinterpret_cast<const __m128i*>(data + c * 16));
            if (!skipRestart) {
                lowestVec = _mm_min_epu16(lowestVec, v);
                highestVec = _mm_max_epu16(highestVec, v);
            } else {
                const __m128i isRestart = _mm_cmpeq_epi16(v, restart);
                const __m128i valid = _mm_andnot_si128(isRestart, restart);
                keptVec = _mm_or_si128(keptVec, valid);
                lowestVec = _mm_min_epu16(lowestVec, v);
                const __m128i vValid = _mm_and_si128(v, valid);
                highestVec = _mm_max_epu16(highestVec, vValid);
            }
        }
        __m128i min128 = lowestVec;
        min128 = _mm_min_epu16(min128, _mm_srli_si128(min128, 8));
        min128 = _mm_min_epu16(min128, _mm_srli_si128(min128, 4));
        min128 = _mm_min_epu16(min128, _mm_srli_si128(min128, 2));
        lowest = static_cast<std::uint16_t>(_mm_extract_epi16(min128, 0));

        __m128i max128 = highestVec;
        max128 = _mm_max_epu16(max128, _mm_srli_si128(max128, 8));
        max128 = _mm_max_epu16(max128, _mm_srli_si128(max128, 4));
        max128 = _mm_max_epu16(max128, _mm_srli_si128(max128, 2));
        highest = static_cast<std::uint16_t>(_mm_extract_epi16(max128, 0));

        if (skipRestart && _mm_testz_si128(keptVec, keptVec) == 0) anyKept = true;
    }
    for (std::size_t i = chunks * 8; i < count; ++i) {
        std::uint16_t index;
        std::memcpy(&index, data + i * sizeof(std::uint16_t), sizeof(std::uint16_t));
        if (!skipRestart) {
            lowest = std::min(lowest, index);
            highest = std::max(highest, index);
        } else if (index != 0xffff) {
            lowest = std::min(lowest, index);
            highest = std::max(highest, index);
            anyKept = true;
        }
    }
    if (!anyKept) return std::nullopt;
    return DrawIndexBounds{lowest, highest};
}

[[gnu::target("avx2")]] inline std::optional<DrawIndexBounds> DrawIndexBoundsAvx2_32(std::span<const std::byte> indices, bool skipRestart) {
    const auto count = indices.size() / sizeof(std::uint32_t);
    if (count == 0) return std::nullopt;
    const auto* data = indices.data();
    const auto chunks = count / 8;
    std::uint32_t lowest = 0xffffffffu;
    std::uint32_t highest = 0;
    bool anyKept = !skipRestart;
    if (chunks > 0) {
        __m256i lowestVec = _mm256_set1_epi32(static_cast<int>(0xffffffffu));
        __m256i highestVec = _mm256_setzero_si256();
        __m256i keptVec = _mm256_setzero_si256();
        const __m256i restart = _mm256_set1_epi32(static_cast<int>(0xffffffffu));
        for (std::size_t c = 0; c < chunks; ++c) {
            const __m256i v = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(data + c * 32));
            if (!skipRestart) {
                lowestVec = _mm256_min_epu32(lowestVec, v);
                highestVec = _mm256_max_epu32(highestVec, v);
            } else {
                const __m256i isRestart = _mm256_cmpeq_epi32(v, restart);
                const __m256i valid = _mm256_andnot_si256(isRestart, restart);
                keptVec = _mm256_or_si256(keptVec, valid);
                lowestVec = _mm256_min_epu32(lowestVec, v);
                const __m256i vValid = _mm256_and_si256(v, valid);
                highestVec = _mm256_max_epu32(highestVec, vValid);
            }
        }
        __m128i lo = _mm256_castsi256_si128(lowestVec);
        __m128i hi = _mm256_extracti128_si256(lowestVec, 1);
        __m128i min128 = _mm_min_epu32(lo, hi);
        min128 = _mm_min_epu32(min128, _mm_srli_si128(min128, 8));
        min128 = _mm_min_epu32(min128, _mm_srli_si128(min128, 4));
        lowest = static_cast<std::uint32_t>(_mm_cvtsi128_si32(min128));

        lo = _mm256_castsi256_si128(highestVec);
        hi = _mm256_extracti128_si256(highestVec, 1);
        __m128i max128 = _mm_max_epu32(lo, hi);
        max128 = _mm_max_epu32(max128, _mm_srli_si128(max128, 8));
        max128 = _mm_max_epu32(max128, _mm_srli_si128(max128, 4));
        highest = static_cast<std::uint32_t>(_mm_cvtsi128_si32(max128));

        if (skipRestart && _mm256_testz_si256(keptVec, keptVec) == 0) anyKept = true;
    }
    for (std::size_t i = chunks * 8; i < count; ++i) {
        std::uint32_t index;
        std::memcpy(&index, data + i * sizeof(std::uint32_t), sizeof(std::uint32_t));
        if (!skipRestart) {
            lowest = std::min(lowest, index);
            highest = std::max(highest, index);
        } else if (index != 0xffffffffu) {
            lowest = std::min(lowest, index);
            highest = std::max(highest, index);
            anyKept = true;
        }
    }
    if (!anyKept) return std::nullopt;
    return DrawIndexBounds{lowest, highest};
}

[[gnu::target("sse4.1")]] inline std::optional<DrawIndexBounds> DrawIndexBoundsSse41_32(std::span<const std::byte> indices, bool skipRestart) {
    const auto count = indices.size() / sizeof(std::uint32_t);
    if (count == 0) return std::nullopt;
    const auto* data = indices.data();
    const auto chunks = count / 4;
    std::uint32_t lowest = 0xffffffffu;
    std::uint32_t highest = 0;
    bool anyKept = !skipRestart;
    if (chunks > 0) {
        __m128i lowestVec = _mm_set1_epi32(static_cast<int>(0xffffffffu));
        __m128i highestVec = _mm_setzero_si128();
        __m128i keptVec = _mm_setzero_si128();
        const __m128i restart = _mm_set1_epi32(static_cast<int>(0xffffffffu));
        for (std::size_t c = 0; c < chunks; ++c) {
            const __m128i v = _mm_loadu_si128(reinterpret_cast<const __m128i*>(data + c * 16));
            if (!skipRestart) {
                lowestVec = _mm_min_epu32(lowestVec, v);
                highestVec = _mm_max_epu32(highestVec, v);
            } else {
                const __m128i isRestart = _mm_cmpeq_epi32(v, restart);
                const __m128i valid = _mm_andnot_si128(isRestart, restart);
                keptVec = _mm_or_si128(keptVec, valid);
                lowestVec = _mm_min_epu32(lowestVec, v);
                const __m128i vValid = _mm_and_si128(v, valid);
                highestVec = _mm_max_epu32(highestVec, vValid);
            }
        }
        __m128i min128 = lowestVec;
        min128 = _mm_min_epu32(min128, _mm_srli_si128(min128, 8));
        min128 = _mm_min_epu32(min128, _mm_srli_si128(min128, 4));
        lowest = static_cast<std::uint32_t>(_mm_cvtsi128_si32(min128));

        __m128i max128 = highestVec;
        max128 = _mm_max_epu32(max128, _mm_srli_si128(max128, 8));
        max128 = _mm_max_epu32(max128, _mm_srli_si128(max128, 4));
        highest = static_cast<std::uint32_t>(_mm_cvtsi128_si32(max128));

        if (skipRestart && _mm_testz_si128(keptVec, keptVec) == 0) anyKept = true;
    }
    for (std::size_t i = chunks * 4; i < count; ++i) {
        std::uint32_t index;
        std::memcpy(&index, data + i * sizeof(std::uint32_t), sizeof(std::uint32_t));
        if (!skipRestart) {
            lowest = std::min(lowest, index);
            highest = std::max(highest, index);
        } else if (index != 0xffffffffu) {
            lowest = std::min(lowest, index);
            highest = std::max(highest, index);
            anyKept = true;
        }
    }
    if (!anyKept) return std::nullopt;
    return DrawIndexBounds{lowest, highest};
}

#endif

template <typename TIndex>
std::optional<DrawIndexBounds> DrawIndexBoundsOf(std::span<const std::byte> indices, bool skipRestart) {
#if (defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)) && (defined(__GNUC__) || defined(__clang__))
    constexpr std::size_t minimumSimdBytes = 256;
    if (indices.size() >= minimumSimdBytes) {
        if constexpr (std::is_same_v<TIndex, std::uint16_t>) {
            if (HasAvx2()) return DrawIndexBoundsAvx2_16(indices, skipRestart);
            if (HasSse41()) return DrawIndexBoundsSse41_16(indices, skipRestart);
        } else if constexpr (std::is_same_v<TIndex, std::uint32_t>) {
            if (HasAvx2()) return DrawIndexBoundsAvx2_32(indices, skipRestart);
            if (HasSse41()) return DrawIndexBoundsSse41_32(indices, skipRestart);
        }
    }
#endif
    return DrawIndexBoundsScalar<TIndex>(indices, skipRestart);
}

inline std::optional<DrawIndexBounds> DrawIndexRange(std::span<const std::byte> indices, std::uint32_t indexSize, bool skipRestart) {
    Require(indexSize == 2 || indexSize == 4, "unsupported index size");
    return indexSize == 2 ? DrawIndexBoundsOf<std::uint16_t>(indices, skipRestart) : DrawIndexBoundsOf<std::uint32_t>(indices, skipRestart);
}

inline std::uint32_t CompactListRestart(std::span<std::byte> indices, std::uint32_t indexSize, std::uint32_t primitiveSize) {
    Require(indexSize == 2 || indexSize == 4, "unsupported index size");
    Require(primitiveSize != 0, "invalid list primitive size");
    const auto restartIndex = indexSize == 2 ? 0xffffu : 0xffffffffu;
    std::size_t written = 0;
    std::size_t primitiveStart = 0;
    for (std::size_t offset = 0; offset + indexSize <= indices.size(); offset += indexSize) {
        std::uint32_t index = 0;
        if (indexSize == 2) {
            std::uint16_t value = 0;
            std::memcpy(&value, indices.data() + offset, sizeof(value));
            index = value;
        } else {
            std::memcpy(&index, indices.data() + offset, sizeof(index));
        }
        if (index == restartIndex) {
            written = primitiveStart;
            continue;
        }
        std::memmove(indices.data() + written * indexSize, indices.data() + offset, indexSize);
        ++written;
        if (written - primitiveStart == primitiveSize) primitiveStart = written;
    }
    return static_cast<std::uint32_t>(primitiveStart);
}

inline std::vector<std::uint32_t> RestartPositions(std::span<const std::byte> indices, std::uint32_t indexSize) {
    Require(indexSize == 2 || indexSize == 4, "unsupported index size");
    std::vector<std::uint32_t> restarts;
    for (std::size_t offset = 0; offset + indexSize <= indices.size(); offset += indexSize) {
        std::uint32_t index = indexSize == 2 ? 0xffff0000u : 0u;
        std::memcpy(&index, indices.data() + offset, indexSize);
        if (index == 0xffffffffu) restarts.push_back(static_cast<std::uint32_t>(offset / indexSize));
    }
    return restarts;
}

inline std::vector<std::uint32_t> MeshStripRestartTable(std::span<const std::byte> indices, std::uint32_t indexSize, std::uint32_t primitiveSize) {
    auto restarts = RestartPositions(indices, indexSize);
    if (restarts.empty()) return {};
    const auto length = static_cast<std::uint32_t>(indices.size() / indexSize);
    std::vector<std::uint32_t> table(1u + 2u * static_cast<std::size_t>(length));
    table[0] = length;
    restarts.push_back(length);
    std::uint32_t begin = 0;
    std::uint32_t primitives = 0;
    for (const auto end : restarts) {
        const auto complete = std::max(end - begin, primitiveSize - 1u) - (primitiveSize - 1u);
        for (auto position = begin; position < end; ++position) {
            table[1u + position] = begin;
            table[1u + length + position] = primitives + std::min(position - begin, complete);
        }
        primitives += complete;
        begin = end + 1u;
        if (end == length) break;
        table[1u + end] = begin;
        table[1u + length + end] = primitives;
    }
    return table;
}

inline std::vector<std::uint32_t> MeshListRestartTable(std::span<const std::byte> indices, std::uint32_t indexSize, std::uint32_t primitiveSize) {
    auto restarts = RestartPositions(indices, indexSize);
    if (restarts.empty()) return {};
    restarts.push_back(static_cast<std::uint32_t>(indices.size() / indexSize));
    std::vector<std::uint32_t> table(1u);
    std::uint32_t begin = 0;
    for (const auto end : restarts) {
        const auto kept = begin + (end - begin) / primitiveSize * primitiveSize;
        for (auto position = begin; position < kept; ++position) table.push_back(position);
        begin = end + 1u;
    }
    table[0] = static_cast<std::uint32_t>(table.size() - 1u);
    return table;
}

inline std::vector<std::size_t> SoloZeroPaddedFetchIndices(const std::vector<VertexFetch>& fetches, const std::vector<std::size_t>& fetchValid, const std::vector<std::uint64_t>& fetchBindingEnd) {
    Require(fetchValid.size() == fetches.size() && fetchBindingEnd.size() == fetches.size(), "fetch validity and binding ends must match the fetch count");
    const auto plan = PlanVertexCopies(fetches);
    std::vector<std::size_t> solo;
    for (std::size_t i = 0; i < fetches.size(); ++i) {
        const auto& fetch = fetches[i];
        const auto bindingEnd = fetchBindingEnd[i];
        Require(bindingEnd >= fetch.end, "a vertex binding ends before its fetch extent");
        const auto fetchBytes = static_cast<std::size_t>(fetch.end - fetch.begin);
        const auto mergedEnd = plan.copies[plan.copyOf[i]].second;
        if (fetchValid[i] < fetchBytes || mergedEnd > bindingEnd) solo.push_back(i);
    }
    return solo;
}

}

#endif
