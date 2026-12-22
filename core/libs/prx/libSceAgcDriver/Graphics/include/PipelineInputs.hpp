#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_PIPELINEINPUTS_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_PIPELINEINPUTS_HPP

#include "prx/libSceAgcDriver/Graphics/include/PipelineJournal.hpp"
#include "Recompiler.hpp"
#include <optional>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace AgcDriver::Graphics {

class Pipeline;
struct CompiledShader;
struct Context;
struct GraphicsPipelineRecipe;
struct State;

using PipelineInputId = std::array<std::uint64_t, 2>;
using PipelineInputSwitches = std::vector<std::pair<std::string, std::string>>;
using PipelineInputSpecialization = std::vector<std::pair<std::uint32_t, std::uint32_t>>;
using PipelineInputTarget = std::vector<std::pair<std::string, std::uint64_t>>;

inline constexpr std::uint32_t PipelineInputsMagic = 0x4e495041u;
inline constexpr std::uint32_t PipelineInputsFormat = 4u;
inline constexpr std::uint32_t PipelineInputsRecordVersion = 1u;
inline constexpr std::uint32_t PipelineInputsMinimumRecordVersion = 1u;

inline constexpr std::uint32_t PipelineInputsRecipeVersion = PipelineJournalFileFormat;

enum class PipelineInputKind : std::uint32_t { Request = 1, Compute = 2, Graphics = 3, Gap = 5 };

enum class PipelineInputField : std::uint32_t {
    Id = 1,
    Stage = 2,
    Switches = 3,
    Request = 4,
    Output = 5,
    Build = 6,
    RequestId = 7,
    PushConstants = 8,
    Stages = 9,
    Recipe = 10,
    RecipeFormat = 11,
    Target = 12,
    Context = 13,
    ImageViews = 14,
    Subject = 17,
    Reason = 18,
};

enum class PipelineInputSubstitution : std::uint8_t {
    None = 0,
    StandIn = 1,
    Copied = 2,
};

enum class PipelineInputGenerator : std::uint32_t {
    Guest = 0,
    RectList = 1,
    BarycentricGeometry = 2,
    BarycentricTessellation = 3,
    TessellationCaptureGeometry = 4,
};

enum class PipelineInputGeneratorParameter : std::uint32_t {
    GeometryLimits = 0,
    MaxGeometryInputComponents = 1,
    MaxGeometryOutputComponents = 2,
    MaxGeometryOutputVertices = 3,
    MaxGeometryTotalOutputComponents = 4,
    MaxFragmentInputComponents = 5,
    ProvokingVertexLast = 6,
    Count = 7,
};

struct PipelineInputImageView {
    std::array<std::uint32_t, 8> provenance{};
    std::array<std::uint32_t, 8> effective{};
    bool operator==(const PipelineInputImageView&) const = default;
};

struct PipelineInputRequest {
    PipelineInputId id{};
    ShaderRecompiler::ShaderStage stage = ShaderRecompiler::ShaderStage::Compute;
    PipelineInputSwitches switches;
    PipelineInputTarget target;
    PipelineInputTarget context;
    std::vector<PipelineInputImageView> imageViews;
    std::string request;
    ShaderRecompiler::PipelineIdentity output;
    std::uint64_t buildSourceVersion = 0;
    std::uint64_t sourceVersion = 0;
    std::uint64_t recordOffset = 0;
};

enum class PipelineInputReadMode { Full, Metadata };

struct PipelineInputCompute {
    PipelineInputId id{};
    PipelineInputId request{};
    bool pushConstants = false;
    ShaderRecompiler::PipelineIdentity output;
};

struct PipelineInputStage {
    ShaderRecompiler::ShaderStage stage = ShaderRecompiler::ShaderStage::Vertex;
    PipelineInputGenerator generator = PipelineInputGenerator::Guest;
    PipelineInputSubstitution substitution = PipelineInputSubstitution::None;
    std::uint32_t pushConstantOffset = 0;
    PipelineInputId request{};
    ShaderRecompiler::PipelineIdentity output;
    std::vector<std::uint32_t> parameters;
    PipelineInputSpecialization specialization;
    [[nodiscard]] bool Generated() const { return generator != PipelineInputGenerator::Guest; }
    [[nodiscard]] bool Substituted() const { return substitution != PipelineInputSubstitution::None; }
};

struct PipelineInputGraphics {
    PipelineInputId id{};
    std::vector<PipelineInputStage> stages;
    std::uint32_t recipeFormat = 0;
    std::vector<std::byte> recipe;
};

enum class PipelineInputGapSubject : std::uint32_t { Module = 1, Graphics = 2, Dispatch = 3, Store = 4 };

struct PipelineInputGap {
    PipelineInputId id{};
    PipelineInputGapSubject subject = PipelineInputGapSubject::Module;
    ShaderRecompiler::PipelineIdentity output;
    std::string reason;
};

struct PipelineInputsContents {
    bool present = false;
    bool headerValid = false;
    bool repairableHeader = false;
    bool recordErrors = false;
    std::uint32_t format = 0;
    std::uint64_t generation = 0;
    std::vector<PipelineInputRequest> requests;
    std::vector<PipelineInputCompute> compute;
    std::vector<PipelineInputGraphics> graphics;
    std::vector<PipelineInputGap> gaps;
    std::map<std::string, std::uint64_t> skipped;
    std::uint64_t records = 0;
    std::uint64_t validBytes = 0;
    std::uint64_t bytes = 0;
    std::uint64_t heldBytes = 0;
};

[[nodiscard]] PipelineInputId PipelineRequestInputId(const PipelineInputRequest& request);
[[nodiscard]] PipelineInputTarget PipelineInputTargetFields(const ShaderRecompiler::SpirvTarget& target);
[[nodiscard]] PipelineInputTarget PipelineInputContextFields(const ShaderRecompiler::GuestContext& context);
[[nodiscard]] std::string ApplyPipelineInputTarget(const PipelineInputTarget& recorded, ShaderRecompiler::SpirvTarget& target, bool& gcnGuestShaders);
[[nodiscard]] std::string ApplyPipelineInputContext(const PipelineInputTarget& recorded, ShaderRecompiler::GuestContext& context);
[[nodiscard]] PipelineInputId ComputePipelineInputId(const PipelineInputId& request);
void SetPipelineInputsReadLimitForTest(std::size_t bytes);
[[nodiscard]] std::size_t PipelineInputsReadHoldLimit();
[[nodiscard]] std::size_t PipelineInputMetadataHeldBytes(const PipelineInputRequest& request);
[[nodiscard]] std::size_t PipelineInputMetadataHeldBytes(const PipelineInputCompute& compute);
[[nodiscard]] std::size_t PipelineInputMetadataHeldBytes(const PipelineInputGraphics& graphics);
[[nodiscard]] std::size_t PipelineInputMetadataHeldBytes(const PipelineInputGap& gap);
[[nodiscard]] std::uint64_t NewPipelineInputStoreGeneration();
[[nodiscard]] std::optional<std::uint64_t> ReadPipelineInputsGeneration(const std::filesystem::path& path);
[[nodiscard]] bool MarkPipelineInputsIncomplete(const std::filesystem::path& path, std::size_t pendingJobs,
                                                std::span<const std::uint64_t> lostGenerations, bool unresolvedGeneration = false);
[[nodiscard]] std::vector<std::byte> EncodePipelineInputsHeader(std::uint64_t generation = 0);
[[nodiscard]] std::vector<std::byte> EncodePipelineInputRecord(PipelineInputKind kind, std::uint32_t version, std::span<const std::pair<std::uint32_t, std::vector<std::byte>>> fields);
[[nodiscard]] std::vector<std::byte> EncodePipelineInputRequest(const PipelineInputRequest& request);
[[nodiscard]] std::vector<std::byte> EncodePipelineInputCompute(const PipelineInputCompute& compute);
[[nodiscard]] std::vector<std::byte> EncodePipelineInputRecipeKey(GraphicsPipelineRecipe recipe);
[[nodiscard]] PipelineInputId PipelineInputRecipeId(std::span<const std::byte> recipe);
[[nodiscard]] PipelineInputId GraphicsPipelineInputId(std::span<const PipelineInputStage> stages, std::span<const std::byte> canonicalRecipe);
[[nodiscard]] std::vector<std::byte> EncodePipelineInputGraphics(const PipelineInputGraphics& graphics);
[[nodiscard]] PipelineInputId PipelineInputGapId(PipelineInputGapSubject subject, const ShaderRecompiler::PipelineIdentity& output, std::string_view reason);
[[nodiscard]] ShaderRecompiler::PipelineIdentity PipelineInputRecipeSubject(std::span<const std::byte> recipe);
[[nodiscard]] std::vector<std::byte> EncodePipelineInputGap(const PipelineInputGap& gap);
[[nodiscard]] PipelineInputsContents ReadPipelineInputs(const std::filesystem::path& path,
    const std::function<void(const PipelineInputRequest&)>& visitRequest = {},
    const std::function<void(const PipelineInputGraphics&)>& visitGraphics = {},
    PipelineInputReadMode mode = PipelineInputReadMode::Full);
[[nodiscard]] std::string ReadPipelineInputRequestBody(const std::filesystem::path& path, const PipelineInputRequest& request);

[[nodiscard]] bool PipelineInputsEnabled();
[[nodiscard]] std::filesystem::path PipelineInputsPath();
[[nodiscard]] const PipelineInputSwitches& CurrentPipelineInputSwitches();
bool RecordComputePipelineInput(const ShaderRecompiler::RecompileRequest& translated, ShaderRecompiler::MemoryRegionView memory,
                                const ShaderRecompiler::RecompileResult& result, const ShaderRecompiler::ResourceCapture* capture);
[[nodiscard]] std::shared_ptr<const ShaderRecompiler::RecompileResult> RecordGraphicsPipelineStageInput(
    const ShaderRecompiler::RecompileRequest& translated, ShaderRecompiler::MemoryRegionView memory,
    const std::shared_ptr<const ShaderRecompiler::RecompileResult>& result, const ShaderRecompiler::ResourceCapture* capture);
[[nodiscard]] std::shared_ptr<const ShaderRecompiler::RecompileResult> RecordCopiedGraphicsPipelineStage(
    const ShaderRecompiler::RecompileResult& source, std::shared_ptr<const ShaderRecompiler::RecompileResult> copy);
[[nodiscard]] std::shared_ptr<const ShaderRecompiler::RecompileResult> RecordPatchedGraphicsPipelineStageInput(
    const ShaderRecompiler::RecompileResult& donor, ShaderRecompiler::RecompileResult&& patched);
[[nodiscard]] std::size_t GraphicsPipelineStageInputBytes(const ShaderRecompiler::RecompileResult& result);
void RecordGraphicsPipelineInputs(const Context& context, const State& state, const VertexInputLayout& vertexInput,
                                  const PipelineSetLayouts& layouts, std::span<const CompiledShader> shaders,
                                  VkImageLayout attachmentLayout, const std::shared_ptr<Pipeline>& pipeline);
[[nodiscard]] std::uint64_t PipelineInputLostDraws();
[[nodiscard]] std::size_t PipelineInputDrawRecordsForTest();
void FlushPipelineInputs();

}

#endif
