#ifndef CORE_SHADER_RECOMPILIER_CONTROLFLOW_INCLUDE_CONTROLFLOW_REQUESTSERIALIZER_HPP
#define CORE_SHADER_RECOMPILIER_CONTROLFLOW_INCLUDE_CONTROLFLOW_REQUESTSERIALIZER_HPP

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "Recompiler.hpp"

namespace ShaderRecompiler {

    struct DeserializedLinkedProgram {
        std::vector<std::uint32_t> code;
        std::vector<std::byte> header;
        std::vector<std::uint32_t> userData;
    };

    struct DeserializedGraphicsCompileContext {
        std::vector<DeserializedLinkedProgram> linkedProgramStorage;
        std::vector<LinkedProgram> linkedPrograms;
        std::optional<MeshConfiguration> mesh;
        std::optional<TessellationConfiguration> tessellation;
        std::optional<GeometryConfiguration> geometry;
        GraphicsDrawParameters draw{};
    };

    struct DeserializedRequest {
        std::vector<std::uint32_t> shaderCode;
        std::vector<std::byte> shaderHeader;
        std::vector<std::uint32_t> userData;
        std::optional<ShaderComputeStageInfo> compute;
        std::optional<ShaderPixelStageInfo> pixel;
        std::optional<ShaderVertexStageInfo> vertex;
        std::vector<std::vector<std::byte>> memoryBytesStorage;
        std::vector<MemoryRegion> memory;
        std::vector<std::uint32_t> linkedCallFallbacks;
        std::vector<std::uint32_t> splitState;
        std::vector<std::uint32_t> liftedOffsets;
        std::vector<std::uint32_t> supportedCapabilities;
        std::vector<std::string> supportedExtensionStorage;
        std::vector<std::string_view> supportedExtensions;
        std::optional<MeshTargetLimits> mesh;
        std::optional<TessellationTargetLimits> tessellation;
        std::unique_ptr<DeserializedGraphicsCompileContext> graphicsStorage;
        std::optional<std::uint32_t> runtimeGraphicsFields;
        std::optional<bool> runtimeDescriptorFields;
        RecompileRequest request{};
    };

    inline constexpr std::uint32_t DescriptorLimitsRequestVersion = 83u;
    inline constexpr std::uint32_t SharedInt64AtomicsRequestVersion = 89u;
    inline constexpr std::uint32_t CoupledDenormsRequestVersion = 92u;
    inline constexpr std::uint32_t OnChipTessellationRequestVersion = 109u;
inline constexpr std::uint32_t TessellationConstantsRequestVersion = 110u;
inline constexpr std::uint32_t GeometryRequestVersion = 111u;
    inline constexpr std::uint32_t LiftedOffsetsRequestVersion = 112u;

    struct RequestTargetFlag {
        std::uint32_t bit;
        bool SpirvTarget::*member;
    };

    inline constexpr std::uint32_t GraphicsFieldsRequestVersion = 93u;
    inline constexpr std::array GraphicsFieldsTargetFlags{
        RequestTargetFlag{1u << 8u, &SpirvTarget::sharedInt64Atomics},
        RequestTargetFlag{1u << 9u, &SpirvTarget::coupledF16F64Denorms},
    };
    inline constexpr std::uint32_t GraphicsFieldsLiftedOffsets = 1u << 31u;
    inline constexpr std::uint32_t RuntimeGraphicsFieldsOff = 0u;
    inline constexpr std::uint32_t RuntimeGraphicsFieldsAll = 1u;
    inline constexpr std::uint32_t RuntimeGraphicsFieldsStride = 2u;

    class RequestSerializer {
    public:
        [[nodiscard]] std::string Serialize(const RecompileRequest& request) const;
        [[nodiscard]] DeserializedRequest Deserialize(std::string_view text) const;
        [[nodiscard]] static std::uint32_t Version(std::string_view text);
    };

}

#endif
