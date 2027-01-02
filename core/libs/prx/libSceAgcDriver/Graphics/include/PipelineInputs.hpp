#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_PIPELINEINPUTS_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_PIPELINEINPUTS_HPP

#include "prx/libSceAgcDriver/Graphics/include/PipelineJournal.hpp"
#include "ControlFlow/RequestSerializer.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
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

using PipelineShaderSha256 = std::array<std::uint8_t, 32>;
using PipelineInputId = std::array<std::uint64_t, 2>;
using PipelineInputSwitches = std::vector<std::pair<std::string, std::string>>;
using PipelineInputSpecialization = std::vector<std::pair<std::uint32_t, std::uint32_t>>;
using PipelineInputTarget = std::vector<std::pair<std::string, std::uint64_t>>;

inline constexpr std::uint32_t PipelineInputsMagic = 0x4e495041u;
inline constexpr std::uint32_t PipelineInputsFormat = 4u;
inline constexpr std::uint32_t PipelineInputsMinimumFormat = 3u;
inline constexpr std::uint32_t PipelineInputsRecordVersion = 2u;
inline constexpr std::uint32_t PipelineInputsMinimumRecordVersion = 1u;
inline constexpr std::uint32_t PortableGraphicsMinimumRecordVersion = 2u;

inline constexpr std::uint32_t PipelineInputsRecipeVersion = PipelineJournalFileFormat;

enum class PipelineInputKind : std::uint32_t {
    Request = 1,
    Compute = 2,
    Graphics = 3,
    Gap = 5,
    PortableCompute = 16,
    PortableStage = 17,
    PortableGraphics = 18,
};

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
    ShaderSha256 = 32,
    GuestAbi = 33,
    EntryOffset = 34,
    GuestIsa = 35,
    ShaderSource = 36,
    LinkedShaders = 37,
    FixedPushSlots = 38,
    GraphicsStages = 39,
    GraphicsRecipe = 40,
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
    StereoGeometry = 5,
};

enum class PipelineInputGeneratorParameter : std::uint32_t {
    GeometryLimits = 0,
    MaxGeometryInputComponents = 1,
    MaxGeometryOutputComponents = 2,
    MaxGeometryOutputVertices = 3,
    MaxGeometryTotalOutputComponents = 4,
    MaxFragmentInputComponents = 5,
    ProvokingVertexLast = 6,
    StereoViewport = 7,
    Count = 8,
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

struct PortableComputeInput {
    PipelineInputId id{};
    ShaderRecompiler::ShaderStage stage = ShaderRecompiler::ShaderStage::Compute;
    PipelineShaderSha256 shaderSha256{};
    PipelineShaderSha256 guestAbi{};
    std::uint32_t entryOffset = 0;
    bool pushConstants = false;
    bool gcnGuest = false;
    std::string request;
    ShaderRecompiler::PipelineIdentity output{};
};

enum class PortableShaderSource : std::uint8_t {
    Registered = 0,
    NullPixel = 1,
    DepthCopy = 2,
    DepthCopyMsaa = 3,
    StencilCopy = 4,
    StencilCopyMsaa = 5,
};

struct PortableLinkedShaderRef {
    PortableShaderSource shaderSource{};
    PipelineShaderSha256 shaderSha256{};
    std::uint32_t entryOffset = 0;
    std::uint32_t wordCount = 0;
    PipelineShaderSha256 guestAbi{};
    bool operator==(const PortableLinkedShaderRef&) const = default;
};

struct PortableStageInput {
    PipelineInputId id{};
    ShaderRecompiler::ShaderStage stage{};
    PortableShaderSource shaderSource{};
    PipelineShaderSha256 shaderSha256{};
    PipelineShaderSha256 guestAbi{};
    std::uint32_t entryOffset = 0;
    bool gcnGuest = false;
    bool fixedPushSlots = false;
    std::vector<PortableLinkedShaderRef> linkedShaders;
    std::string request;
    ShaderRecompiler::PipelineIdentity output{};
};

struct PortableGraphicsStageRef {
    ShaderRecompiler::ShaderStage stage{};
    PipelineInputId stageInputId{};
    std::uint32_t pushConstantOffset = 0;
    bool operator==(const PortableGraphicsStageRef&) const = default;
};

struct PortableGraphicsRecipe {
    PipelineInputId id{};
    std::vector<PortableGraphicsStageRef> stages;
    std::vector<std::byte> recipeBytes;
};

struct PortableLocalShader {
    ShaderRecompiler::ShaderBinary binary;
    PortableShaderSource source{};
    PipelineShaderSha256 digest{};
    PipelineShaderSha256 guestAbi{};
};

enum class PortableResolveStatus : std::uint8_t {
    Resolved = 0,
    MissingShader = 1,
    AbiMismatch = 2,
    IsaMismatch = 3,
    TargetMismatch = 4,
    ShaderMismatch = 5,
    InvalidRecord = 6,
};

struct PortableResolveResult {
    PortableResolveStatus status = PortableResolveStatus::InvalidRecord;
    std::optional<ShaderRecompiler::DeserializedRequest> request;
    [[nodiscard]] bool Ok() const { return status == PortableResolveStatus::Resolved && request.has_value(); }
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
    std::vector<PortableComputeInput> portableCompute;
    std::vector<PortableStageInput> portableStages;
    std::vector<PortableGraphicsRecipe> portableGraphics;
    std::map<std::string, std::uint64_t> skipped;
    std::uint64_t records = 0;
    std::uint64_t validBytes = 0;
    std::uint64_t bytes = 0;
    std::uint64_t heldBytes = 0;
};

[[nodiscard]] PipelineShaderSha256 ShaderCodeSha256(std::span<const std::uint32_t> code);
[[nodiscard]] ShaderRecompiler::DeserializedRequest DecodePipelineInputForTarget(
    const PipelineInputRequest& input, const ShaderRecompiler::SpirvTarget& target);
[[nodiscard]] PortableComputeInput MakePortableComputeInput(const ShaderRecompiler::RecompileRequest& request,
    const ShaderRecompiler::ShaderBinary& registered, const PipelineShaderSha256& guestAbi, bool pushConstants, bool gcnGuest,
    ShaderRecompiler::PipelineIdentity output = {});
[[nodiscard]] PortableResolveResult ResolvePortableComputeInput(const PortableComputeInput& input,
    const PortableLocalShader* local, const ShaderRecompiler::SpirvTarget& target, bool gcnGuest);
[[nodiscard]] std::vector<std::byte> EncodePortableComputeInput(const PortableComputeInput& input);
[[nodiscard]] bool AppendPortableComputeInput(const std::filesystem::path& path, const PortableComputeInput& input);

[[nodiscard]] PortableStageInput MakePortableStageInput(const ShaderRecompiler::RecompileRequest& request,
    const PortableLocalShader& primary, std::span<const PortableLocalShader> linked, bool gcnGuest,
    ShaderRecompiler::PipelineIdentity output = {});
[[nodiscard]] PortableResolveResult ResolvePortableStageInput(const PortableStageInput& input,
    const PortableLocalShader* primary, std::span<const PortableLocalShader* const> linked,
    const ShaderRecompiler::SpirvTarget& target, bool gcnGuest);
[[nodiscard]] std::vector<std::byte> EncodePortableStageInput(const PortableStageInput& input);
[[nodiscard]] bool AppendPortableStageInput(const std::filesystem::path& path, const PortableStageInput& input);

[[nodiscard]] PortableGraphicsRecipe MakePortableGraphicsRecipe(GraphicsPipelineRecipe recipe,
    std::span<const PortableGraphicsStageRef> stages);
[[nodiscard]] std::optional<GraphicsPipelineRecipe> ResolvePortableGraphicsRecipe(const PortableGraphicsRecipe& input);
[[nodiscard]] PipelineInputId PortableComputeInputId(const PortableComputeInput& input);
[[nodiscard]] PipelineInputId PortableStageInputId(const PortableStageInput& input);
[[nodiscard]] PipelineInputId PortableGraphicsRecipeId(const PortableGraphicsRecipe& input);
[[nodiscard]] std::vector<std::byte> EncodePortableGraphicsRecipe(const PortableGraphicsRecipe& input);
[[nodiscard]] bool AppendPortableGraphicsRecipe(const std::filesystem::path& path, const PortableGraphicsRecipe& input);
[[nodiscard]] std::size_t AppendPortableInputs(const std::filesystem::path& path,
    std::span<const PortableComputeInput> compute,
    std::span<const PortableStageInput> stages = {},
    std::span<const PortableGraphicsRecipe> graphics = {}, std::size_t* refused = nullptr);

struct PortableCarryResult {
    std::size_t carried = 0;
    std::size_t alreadyStored = 0;
    std::size_t lost = 0;
};

[[nodiscard]] PortableCarryResult CarryPortableInputs(const std::filesystem::path& source, const std::filesystem::path& target);

[[nodiscard]] PipelineInputId PipelineRequestInputId(const PipelineInputRequest& request);
[[nodiscard]] PipelineInputTarget PipelineInputTargetFields(const ShaderRecompiler::SpirvTarget& target);
[[nodiscard]] PipelineInputTarget PipelineInputContextFields(const ShaderRecompiler::GuestContext& context);
[[nodiscard]] std::string ApplyPipelineInputTarget(const PipelineInputTarget& recorded, ShaderRecompiler::SpirvTarget& target, bool& gcnGuestShaders);
[[nodiscard]] std::string ApplyPipelineInputContext(const PipelineInputTarget& recorded, ShaderRecompiler::GuestContext& context);
[[nodiscard]] PipelineInputId ComputePipelineInputId(const PipelineInputId& request);
void SetPipelineInputsReadLimitForTest(std::size_t bytes);
[[nodiscard]] std::uint64_t NewPipelineInputStoreGeneration();
[[nodiscard]] std::optional<std::uint64_t> ReadPipelineInputsGeneration(const std::filesystem::path& path);
[[nodiscard]] bool MarkPipelineInputsIncomplete(const std::filesystem::path& path, std::size_t pendingJobs,
                                                std::span<const std::uint64_t> lostGenerations, bool unresolvedGeneration = false);
[[nodiscard]] bool SkipsOnlyPortableInputs(const PipelineInputsContents& contents, std::string_view reason);
[[nodiscard]] std::uint64_t PipelineInputsMaxBytes();
[[nodiscard]] std::uint64_t PipelineInputsPerPipeline();
[[nodiscard]] std::filesystem::path PipelineInputsLockPath(const std::filesystem::path& path);
bool UpgradeLockedPipelineInputs(const std::filesystem::path& path);
bool UpgradePipelineInputs(const std::filesystem::path& path);
[[nodiscard]] std::size_t PipelineInputsReadHoldLimit();
[[nodiscard]] std::size_t PipelineInputMetadataHeldBytes(const PipelineInputRequest& request);
[[nodiscard]] std::size_t PipelineInputMetadataHeldBytes(const PipelineInputCompute& compute);
[[nodiscard]] std::size_t PipelineInputMetadataHeldBytes(const PipelineInputGraphics& graphics);
[[nodiscard]] std::size_t PipelineInputMetadataHeldBytes(const PipelineInputGap& gap);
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
[[nodiscard]] std::filesystem::path PipelineInputsFile(const std::filesystem::path& directory);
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
