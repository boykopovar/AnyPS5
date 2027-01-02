#ifndef CORE_SHADER_RECOMPILIER_INTERMEDIATEREPRESENTATION_INCLUDE_INTERMEDIATEREPRESENTATION_IRMETADATA_STAGEIO_HPP
#define CORE_SHADER_RECOMPILIER_INTERMEDIATEREPRESENTATION_INCLUDE_INTERMEDIATEREPRESENTATION_IRMETADATA_STAGEIO_HPP

#include <cstdint>
#include <limits>
#include <string>

namespace ShaderRecompiler {

enum class TessellationAttribute {
    LocalOutput,
    ControlInput,
    ControlOutput,
    EvaluationInput,
    PatchOutput,
    Factor,
    PatchInput,
    InstanceOutput,
    InstanceInput,
    ControlShared,
    GeometryOutput,
    PatchInstanceOutput,
    PatchInstanceInput,
    Count
};

inline constexpr std::uint32_t PatchInstanceLocation = 29u;

enum class TessellationBaseKind {
    OffChip,
    Factor,
    RelativeIndex,
    PassthroughPrimitive
};

enum class StageInputKind {
    VertexIndex,
    InvocationId,
    PrimitiveId,
    TessCoord,
    InstanceIndex,
    FragCoord,
    FrontFacing,
    PackedAncillary,
    Layer,
    SampleId,
    BaryCoordSmooth,
    BaryCoordNoPerspective,
    WorkgroupId,
    LocalInvocationId,
    LocalInvocationIndex,
    GlobalInvocationId,
    DispatchThreadLimit,
    Parameter,
    HelperInvocation,
    RasterPrimitive,
    LayerExported,
    BaseInstance,
    BaryCoordSmoothCenter,
    BaryCoordNoPerspectiveCenter,
    BaryCoordSmoothSample,
    BaryCoordNoPerspectiveSample,
    SampleMask,
};

constexpr StageInputKind BarycentricInputOf(StageInputKind kind) {
    switch (kind) {
    case StageInputKind::BaryCoordSmoothCenter:
    case StageInputKind::BaryCoordSmoothSample:
        return StageInputKind::BaryCoordSmooth;
    case StageInputKind::BaryCoordNoPerspectiveCenter:
    case StageInputKind::BaryCoordNoPerspectiveSample:
        return StageInputKind::BaryCoordNoPerspective;
    default:
        return kind;
    }
}

constexpr bool IsBarycentricInput(StageInputKind kind) {
    const auto input = BarycentricInputOf(kind);
    return input == StageInputKind::BaryCoordSmooth || input == StageInputKind::BaryCoordNoPerspective;
}

enum class StageOutputKind {
    Position,
    Parameter,
    Mrt,
    Depth,
    SampleMask,
    StencilRef,
    PointSize,
    ClipDistance,
    CullDistance,
    Layer,
    ViewportIndex,
    StereoX
};

inline constexpr std::uint32_t MaxStereoXLocation = 27u;

struct PositionExportComponent {
    std::uint32_t clipDistance = std::numeric_limits<std::uint32_t>::max();
    std::uint32_t cullDistance = std::numeric_limits<std::uint32_t>::max();
    bool pointSize = false;
    bool layer = false;
    bool viewport = false;
    bool stereoX = false;
};

struct StageInput {
    StageInputKind kind = StageInputKind::VertexIndex;
    std::uint32_t location = 0;
    std::uint32_t componentCount = 1;
    std::string debugName;
    bool perVertex = false;

    bool operator==(const StageInput& other) const = default;
};

struct StageOutput {
    StageOutputKind kind = StageOutputKind::Parameter;
    std::uint32_t index = 0;
    std::uint32_t location = 0;
    std::string debugName;

    bool operator==(const StageOutput& other) const = default;
};

}

#endif
