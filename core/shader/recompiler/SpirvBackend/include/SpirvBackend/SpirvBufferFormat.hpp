#ifndef CORE_SHADER_RECOMPILIER_SPIRVBACKEND_INCLUDE_SPIRVBACKEND_SPIRVBUFFERFORMAT_HPP
#define CORE_SHADER_RECOMPILIER_SPIRVBACKEND_INCLUDE_SPIRVBACKEND_SPIRVBUFFERFORMAT_HPP

#include "IntermediateRepresentation/IrMetadata/BufferFormat.hpp"
#include "PipelineSpecialization.hpp"
#include "SpirvBackend/SpirvEmitterState.hpp"
#include <array>
#include <cstdint>

namespace ShaderRecompiler {

enum class SpirvFormattedSourceKind {
    Memory,
    Zero,
    One
};

struct SpirvFormattedSource {
    SpirvFormattedSourceKind kind = SpirvFormattedSourceKind::Zero;
    std::uint32_t component = 0;
};

inline constexpr std::uint32_t StoreChannelCountMask = 7u;
inline constexpr std::uint32_t StoreChannelInteger = 8u;

[[nodiscard]] IrBufferFormat DecodeTBufferFormat(std::uint32_t dataFormat, std::uint32_t numberFormat);
[[nodiscard]] SpirvFormatComponentType GetFormatComponentType(IrBufferFormat format);
[[nodiscard]] SpirvBufferFormatInfo GetFormatInfo(IrBufferFormat format);
[[nodiscard]] SpirvBufferFormatInfo GetImageFormatInfo(IrBufferFormat format);
[[nodiscard]] std::array<std::uint32_t, PipelineSpecialization::StoreQuantizeWords> StoreQuantizeValues(std::uint32_t code);
inline constexpr std::array StoreQuantizeFormats{IrBufferFormat::Format8UNorm, IrBufferFormat::Format8SNorm, IrBufferFormat::Format16UNorm, IrBufferFormat::Format16SNorm};
[[nodiscard]] std::uint32_t StoreQuantizeKind(std::uint32_t code);
[[nodiscard]] std::uint32_t FormattedSelector(IrBufferFormat format, std::uint32_t output, std::uint32_t selector);
[[nodiscard]] SpirvFormattedSource ResolveFormattedSource(const SpirvBufferFormatInfo& info, std::uint32_t selector);
[[nodiscard]] std::uint32_t FormattedConstantBits(const SpirvBufferFormatInfo& info, SpirvFormattedSourceKind kind);
[[nodiscard]] std::uint32_t GetFormatComponentByteOffset(const SpirvBufferFormatInfo& info, std::uint32_t component);
[[nodiscard]] std::uint32_t StoreChannelClass(std::uint32_t code);

}

#endif
